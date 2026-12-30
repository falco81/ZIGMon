// ZIGMon ESP32 Gateway - the I2C sensors module (firmware 1.3, PROTOCOL.md 16).
//
// One I2C bus (Wire) on two GPIOs (the DevKitC's suggestion: SDA 8, SCL 9; set by hand on a board
// without a free header). Several devices on it, each a `sensor` entity i2c.<id>: its value is the
// device's main quantity (temperature, illuminance, CO2, VOC, voltage), its attrs every quantity it
// measures; each device has its interval, offsets (temperature, humidity, pressure) and a calibration
// factor for its main quantity. The drivers are drv_*.cpp (datasheet maths, no library).
//
// The bus is the loop task's alone: loop() measures one device step at a time without blocking (start,
// wait, read), copying the device out of the table and back under the gateway lock, so the web UI and
// ZIGMon never wait for the bus. A scan (the web UI, x/scan) probes every address and suggests a kind.
// NVS (namespace m_i2c): "cfg" (on, pins, speed), "d0".."d11" the devices.
#include "mod_i2c.h"

#include <Preferences.h>
#include <Wire.h>
#include "gw_config.h"
#if GW_IS_PICO
#  include "zgw_i2c.h"
#  define Wire ZgwWire   // (Pico) Wire or Wire1, as the chosen pins say (esp32/pico/ZigmonPico/src/zgw_i2c.h)
#endif

#include "core_board.h"
#include "gw_config.h"
#if GW_IS_LINUX
#include "linux_platform.h"
#endif
#include "core_events.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_util.h"
#include "drv_i2c.h"
#include "gen_util.h"
#include "gpio_logic.h"
#include "led_logic.h"

namespace gw {
namespace {

using namespace gen;

const char* const MOD = "i2c";
const char* const NVS = "m_i2c";
const uint32_t RETRY_MS = 30000;   // a device that did not start is tried again this often
const uint8_t FAILS_UNAVAILABLE = 3;

struct CfgRec {
  uint8_t ver;          // 1
  uint8_t enabled;
  int8_t sda, scl;
  uint16_t khz;
};

struct DevCfg {
  char id[gpio::ID_LEN];
  char name[gpio::NAME_LEN];
  uint8_t kind;
  uint8_t addr;
  uint16_t intervalS;
  float tOff, hOff, pOff;   // °C, %, hPa
  float factor;             // the main quantity x this
  float shuntMohm, maxA;    // INA2xx
};

struct DevRun {
  drv::Dev d;
  uint8_t phase;            // 0 idle, 1 measuring
  uint32_t dueMs, readMs, retryMs;
  float v[drv::N_Q];
  uint16_t have;            // the quantities read at least once
  uint8_t fails;
  uint32_t seenAt;          // Unix s of the last good reading
  char problem[40];
};

struct ScanHit {
  uint8_t addr;
  uint8_t suggest;
  uint8_t cand[4];
  uint8_t nCand;
};

bool devOk(const DevCfg& c, const char** why) {
  if (!gpio::idOk(c.id)) { *why = "id: a-z, 0-9 and _, at most 16"; return false; }
  if (!*c.name || !isCleanText(c.name, gpio::NAME_LEN - 1)) { *why = "name: 1-32 characters"; return false; }
  if (c.kind == drv::K_NONE || c.kind >= drv::N_KINDS) { *why = "kind: a sensor kind"; return false; }
  if (c.addr < 0x08 || c.addr > 0x77) { *why = "address: 0x08 to 0x77"; return false; }
  if (c.intervalS < 1 || c.intervalS > 3600) { *why = "interval_s: 1 to 3600"; return false; }
  if (!isfinite(c.tOff) || fabsf(c.tOff) > 20 || !isfinite(c.hOff) || fabsf(c.hOff) > 50 || !isfinite(c.pOff) || fabsf(c.pOff) > 100) {
    *why = "offsets: temperature ±20, humidity ±50, pressure ±100";
    return false;
  }
  if (!isfinite(c.factor) || c.factor <= 0 || c.factor > 100) { *why = "factor: above 0, at most 100"; return false; }
  if (!isfinite(c.shuntMohm) || c.shuntMohm < 0.1f || c.shuntMohm > 100000) { *why = "shunt_mohm: 0.1 to 100000 mΩ"; return false; }
  if (!isfinite(c.maxA) || c.maxA <= 0 || c.maxA > 100) { *why = "max_a: above 0, at most 100 A"; return false; }
  return true;
}

// The bus for the drivers (the loop task only).
class WireBus : public drv::Bus {
 public:
  bool write(uint8_t addr, const uint8_t* data, size_t n, bool stop) override {
    Wire.beginTransmission(addr);
    if (n && Wire.write(data, n) != n) { Wire.endTransmission(true); return false; }
    return Wire.endTransmission(stop) == 0;
  }
  bool read(uint8_t addr, uint8_t* data, size_t n) override {
    if (Wire.requestFrom(addr, n, true) != n) return false;
    for (size_t i = 0; i < n; i++) {
      int c = Wire.read();
      if (c < 0) return false;
      data[i] = (uint8_t)c;
    }
    return true;
  }
  bool probe(uint8_t addr) override {
    Wire.beginTransmission(addr);
    return Wire.endTransmission(true) == 0;
  }
  void delayMs(uint32_t ms) override { delay(ms); }
};

class I2c : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "I2C sensors"; }
  const char* version() const override { return "1.0.3"; }
  const char* icon() const override { return "thermo"; }
  bool enabled() const override { return enabled_; }
  bool ownsSwitch() const override { return true; }
  const char* description() const override {
    static char d[160];
    if (!d[0]) snprintf(d, sizeof d, "Temperature, humidity, pressure, light, CO2, VOC and power sensors on an I2C bus%s", board::gpioNote());
    return d;
  }

  void begin() override {
    max_ = board::scaled(12, 8);
    // the DevKitC's free pins, the Core2's Port A (32 / 33); a board without a header has none until they are set
    int ds, dc;
    board::i2cDefaultPins(board::current(), &ds, &dc);
    sda_ = (int8_t)ds;
    scl_ = (int8_t)dc;
    loadCfg();
#if GW_IS_LINUX
    sda_ = 2;   // (Pi) the header's I2C: GPIO 2 (pin 3) and GPIO 3 (pin 5), /dev/i2c-1
    scl_ = 3;
#endif
    if (enabled_ && !bringUp(false)) enabled_ = false;
    LOGI(MOD, "%s; SDA %d, SCL %d, %u kHz, %u device(s)", enabled_ ? "on" : "off (the default)", sda_, scl_, khz_, (unsigned)n_);
  }

  void loop() override {
    if (busDirty_) applyBus();
    if (!busUp_) return;
    uint32_t now = (uint32_t)millis();
    if (scanWanted_) runScan();
    // one device step per call, round robin
    DevRun work;
    DevCfg cfg;
    uint32_t gen;
    size_t i;
    {
      Guard g;
      if (!enabled_ || !n_) return;
      i = next_++ % n_;
      work = run_[i];
      cfg = cfg_[i];
      gen = gen_;
    }
    bool changed = step(cfg, work, now);
    Guard g;
    if (gen != gen_ || i >= n_) return;   // the list changed meanwhile
    run_[i] = work;
    if (changed) {
      char eid[32];
      events::emitEntity(entId(cfg_[i].id, eid), "state");
    }
  }

  // ---- entities ------------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    if (!enabled_) return;
    char eid[32];
    for (size_t i = 0; i < n_; i++) {
      const DevCfg& c = cfg_[i];
      const drv::KindInfo& k = drv::kind(c.kind);
      JsonObject o = entityOut(out, entId(c.id, eid), MOD, "sensor", c.name);
      o["actions"].to<JsonArray>();
      const drv::QInfo& pq = drv::qinfo(k.primary);
      if (*pq.unit) o["unit"] = pq.unit;
      o["value_attr"] = pq.key;   // (1.3, PROTOCOL.md 16.4) the value is that attr
      o["kind"] = k.key;
      o["chip"] = k.name;
      char a[8];
      snprintf(a, sizeof a, "0x%02x", c.addr);
      o["address"] = a;
      JsonArray at = o["attrs"].to<JsonArray>();
      for (uint8_t q = 0; q < drv::N_Q; q++)
        if (k.qmask & (1u << q)) attrOut(at, drv::qinfo(q).key, drv::qinfo(q).label, "number", *drv::qinfo(q).unit ? drv::qinfo(q).unit : nullptr);
      o["confirm"].to<JsonArray>();
    }
  }

  void state(JsonObject out) override {
    if (!enabled_) return;
    char eid[32];
    for (size_t i = 0; i < n_; i++) entState(i, out[entId(cfg_[i].id, eid)].to<JsonObject>());
  }

  bool stateOf(const char* eid, JsonObject out) override {
    int i = entOf(eid);
    if (i < 0) return false;
    entState((size_t)i, out);
    return true;
  }

  CommandResult command(const char* eid, const char* action, JsonObjectConst args) override {
    if (entOf(eid) < 0) return CommandResult::fail(404, "unknown entity");
    return CommandResult::fail(400, "a sensor has no actions");
  }

  void overview(JsonObject out) override {
    if (!enabled_) { out["text"] = "Off"; out["level"] = "info"; return; }
    size_t ok = 0;
    for (size_t i = 0; i < n_; i++) ok += run_[i].d.ready && run_[i].fails < FAILS_UNAVAILABLE && run_[i].have;
    char t[80];
    if (busProblem_[0]) snprintf(t, sizeof t, "%s", busProblem_);
    else snprintf(t, sizeof t, "SDA %d, SCL %d: %u of %u device%s answering", sda_, scl_, (unsigned)ok, (unsigned)n_, n_ == 1 ? "" : "s");
    out["text"] = t;
    out["level"] = busProblem_[0] ? "crit" : ok < n_ ? "warn" : "ok";
  }

  // ---- settings ------------------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    fieldOut(f, "enabled", "Enabled", "bool", "Off by default. Off: the pins are not touched, no entities.");
#if GW_IS_LINUX
    JsonObject x = fieldOut(f, "sda", "SDA", "number", "On the Raspberry Pi: GPIO 2 (header pin 3), fixed; switched on, the module turns I2C on in config.txt (a reboot once)");
#else
    JsonObject x = fieldOut(f, "sda", "SDA", "number", "The bus's data line. On an ESP32-S3 DevKitC: 8. -1 = none");
#endif
    numRange(x, -1, 48);
    x = fieldOut(f, "scl", "SCL", "number", "The bus's clock line. On an ESP32-S3 DevKitC: 9. -1 = none");
    numRange(x, -1, 48);
    x = fieldOut(f, "khz", "Bus speed", "select", "100 kHz works with long wires; 400 kHz is faster");
    JsonArray ko = x["options"].to<JsonArray>();
    optionOut(ko, "100", "100 kHz");
    optionOut(ko, "400", "400 kHz");
    JsonObject o = fieldOut(f, "devices", "Devices", "objects",
                            "The sensors on the bus, each with its address (Scan finds them). Offsets correct temperature, "
                            "humidity and pressure; the factor calibrates the main value (lux, CO2, VOC, voltage).");
    o["item_label"] = "device";
    o["max_items"] = (int)max_;
    o["can_add"] = true;
    o["web"] = false;
    JsonArray it = o["item_fields"].to<JsonArray>();
    x = itemField(it, "id", "ID", "text");
    x["readonly"] = true;
    x = itemField(it, "name", "Name", "text");
    x["max_len"] = (int)gpio::NAME_LEN - 1;
    x = itemField(it, "kind", "Sensor", "select");
    x["default"] = "bme280";
    JsonArray kk = x["options"].to<JsonArray>();
    for (uint8_t k = 1; k < drv::N_KINDS; k++) {
      char l[64];
      snprintf(l, sizeof l, "%s (%s)", drv::kind(k).name, drv::kind(k).what);
      optionOut(kk, drv::kind(k).key, l);
    }
    x = itemField(it, "address", "Address", "text", "In hex: 0x76");
    x["max_len"] = 4;
    x = itemField(it, "interval_s", "Every", "number", "How often it is read (an SCD4x measures every 5 s)");
    numRange(x, 1, 3600, "s");
    x["default"] = 30;
    x = itemField(it, "t_offset", "Temperature offset", "number", "Added to the temperature", "bme280,bmp280,bme680,sht3x,sht4x,aht20,scd4x");
    numRange(x, -20, 20, "\xC2\xB0" "C", 0.1);
    x = itemField(it, "h_offset", "Humidity offset", "number", nullptr, "bme280,bme680,sht3x,sht4x,aht20,scd4x");
    numRange(x, -50, 50, "%", 0.1);
    x = itemField(it, "p_offset", "Pressure offset", "number", "To sea level, or a correction", "bme280,bmp280,bme680");
    numRange(x, -100, 100, "hPa", 0.1);
    x = itemField(it, "factor", "Calibration factor", "number", "The main value (lux, CO2, VOC, voltage) x this; 1 = as measured");
    numRange(x, 0.01, 100, nullptr, 0.001);
    x["default"] = 1;
    x = itemField(it, "shunt_mohm", "Shunt", "number", "The shunt resistor (100 = the usual 0.1 Ω boards)", "ina219,ina226");
    numRange(x, 0.1, 100000, "m\xCE\xA9", 0.1);
    x["default"] = 100;
    x = itemField(it, "max_a", "Largest current", "number", "Sets the current's resolution", "ina219,ina226");
    numRange(x, 0.01, 100, "A", 0.01);
  }

  void settingsGet(JsonObject v) override {
    v["enabled"] = enabled_;
    v["sda"] = sda_;
    v["scl"] = scl_;
    char k[6];
    snprintf(k, sizeof k, "%u", khz_);
    v["khz"] = k;
    JsonArray a = v["devices"].to<JsonArray>();
    withDevs([&](const DevCfg* c, size_t n) {
      for (size_t i = 0; i < n; i++) devOut(c[i], a.add<JsonObject>());
    });
    v["bus_ok"] = busUp_;
    v["bus_problem"] = busProblem_;
    v["max_items"] = (int)max_;
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    bool want = enabled_;
    int8_t sda = sda_, scl = scl_;
    uint16_t khz = khz_;
    bool bv;
    long x;
    if (!in["enabled"].isNull()) {
      if (!jsonBool(in["enabled"], &bv)) { err = "enabled: true or false"; return false; }
      want = bv;
    }
    if (!in["sda"].isNull()) { if (!jsonLong(in["sda"], &x) || x < -1 || x > 48) { err = "sda: -1 to 48"; return false; } sda = (int8_t)x; }
    if (!in["scl"].isNull()) { if (!jsonLong(in["scl"], &x) || x < -1 || x > 48) { err = "scl: -1 to 48"; return false; } scl = (int8_t)x; }
#if GW_IS_LINUX
    if ((!in["sda"].isNull() && sda != 2) || (!in["scl"].isNull() && scl != 3)) {
      err = "on the Raspberry Pi the I2C bus is GPIO 2 (SDA) and GPIO 3 (SCL)";
      return false;
    }
    sda = 2;
    scl = 3;
#endif
    if (!in["khz"].isNull()) {
      if (!jsonLong(in["khz"], &x) || (x != 100 && x != 400)) { err = "khz: 100 or 400"; return false; }
      khz = (uint16_t)x;
    }
    if (sda >= 0 && sda == scl) { err = "scl: the same GPIO as SDA"; return false; }
    if (want) {
      if (sda < 0 || scl < 0) { err = "sda: set SDA and SCL first"; return false; }
      char buf[96];
      const char* why = pins::problem(sda, false, MOD, buf, sizeof buf);
      if (why) { err = String("sda: ") + why; return false; }
      why = pins::problem(scl, false, MOD, buf, sizeof buf);
      if (why) { err = String("scl: ") + why; return false; }
      if (!enabled_ && (why = board::gpioProblem(true))) { err = String("enabled: ") + why; return false; }
    }
    DevCfg* list = (DevCfg*)bigAlloc(sizeof(DevCfg) * max_);
    if (!list) { err = "no memory"; return false; }
    size_t n = 0;
    bool haveList = !in["devices"].isNull();
    if (haveList && !devsFrom(in["devices"].as<JsonArrayConst>(), list, &n, err)) { bigFree(list); return false; }
    if (haveList && !saveDevs(list, n, err)) { bigFree(list); return false; }
    bigFree(list);
    bool was = enabled_;
    bool pinsChanged = sda != sda_ || scl != scl_ || khz != khz_;
    if (was) takeDown();
    enabled_ = want;
    sda_ = sda;
    scl_ = scl;
    khz_ = khz;
    saveCfg();
    if (want) {
      bringUp(true);
      if (pinsChanged || !was) busDirty_ = true;
    } else {
      busDirty_ = true;
    }
    if (was != want) LOGI(MOD, "switched %s", want ? "on" : "off");
    return true;
  }

  // ---- web calls -------------------------------------------------------------------------------------------
  // GET x/pins; POST x/scan (start), GET x/scan {"running","found":[{"addr","hex","suggest","name","candidates","known"}]}
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "pins")) { pinsOut(out); return 200; }
    if (!strcmp(nm, "scan")) {
      if (post) {
        if (!enabled_ || !busUp_) { err = "switch the module on (with SDA and SCL set) first"; return 409; }
        scanWanted_ = true;
        scanRunning_ = true;
        out["running"] = true;
        return 202;
      }
      scanOut(out);
      return 200;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI -------------------------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("i2c info                        on/off, the bus, each device and its last values");
    p.println("i2c on|off                      switch the module on or off (off is the default)");
    p.println("i2c pins <sda> <scl>            the bus's GPIOs (DevKitC: 8 9)");
    p.println("i2c scan                        list the addresses that answer, and what each may be");
    p.println("i2c add <kind> <0xaddr> <name>  add a device (kinds: bme280 bmp280 bme680 sht3x sht4x aht20");
    p.println("                                bh1750 veml7700 scd4x sgp40 ina219 ina226)");
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argc >= 2 ? argv[1] : "info";
    if (!strcmp(sub, "info")) {
      p.printf("i2c: %s, SDA %d SCL %d, %u kHz%s%s\n", enabled_ ? "on" : "off", sda_, scl_, khz_, busProblem_[0] ? ", " : "", busProblem_);
      for (size_t i = 0; enabled_ && i < n_; i++) {
        const DevCfg& c = cfg_[i];
        const DevRun& r = run_[i];
        p.printf("  %-14s %-10s 0x%02x every %us  %s", c.id, drv::kind(c.kind).name, c.addr, c.intervalS,
                 r.problem[0] ? r.problem : r.have ? "" : "no reading yet");
        for (uint8_t q = 0; q < drv::N_Q; q++)
          if (r.have & (1u << q)) p.printf(" %s=%.*f%s", drv::qinfo(q).key, drv::qinfo(q).decimals, r.v[q], drv::qinfo(q).unit);
        p.println();
      }
      return true;
    }
    if ((!strcmp(sub, "on") || !strcmp(sub, "off")) && argc == 2) {
      JsonDocument d(jsonAlloc());
      d["enabled"] = !strcmp(sub, "on");
      String err;
      if (!settingsSet(d.as<JsonObjectConst>(), err)) p.println(err);
      else cliCommand(p, 1, argv);
      return true;
    }
    if (!strcmp(sub, "pins") && argc == 4) {
      JsonDocument d(jsonAlloc());
      d["sda"] = atoi(argv[2]);
      d["scl"] = atoi(argv[3]);
      String err;
      p.println(settingsSet(d.as<JsonObjectConst>(), err) ? "saved" : err.c_str());
      return true;
    }
    if (!strcmp(sub, "scan")) {
      if (!enabled_ || !busUp_) { p.println("switch it on with SDA and SCL set first: i2c pins 8 9, i2c on"); return true; }
      scanWanted_ = true;
      scanRunning_ = true;
      cliScan_ = true;
      p.println("scanning 0x08-0x77...");
      return true;
    }
    if (!strcmp(sub, "add") && argc >= 5) {
      JsonDocument d(jsonAlloc());
      JsonArray a = d["devices"].to<JsonArray>();
      withDevs([&](const DevCfg* c, size_t n) {
        for (size_t i = 0; i < n; i++) devOut(c[i], a.add<JsonObject>());
      });
      JsonObject o = a.add<JsonObject>();
      o["kind"] = argv[2];
      o["address"] = argv[3];
      String nm;
      for (int i = 4; i < argc; i++) { if (i > 4) nm += " "; nm += argv[i]; }
      o["name"] = nm;
      String err;
      p.println(settingsSet(d.as<JsonObjectConst>(), err) ? "added" : err.c_str());
      return true;
    }
    return false;
  }

 private:
  bool enabled_ = false;
  int8_t sda_ = -1, scl_ = -1;
  uint16_t khz_ = 100;
  size_t max_ = 12;
  DevCfg* cfg_ = nullptr;
  DevRun* run_ = nullptr;
  size_t n_ = 0;
  uint32_t gen_ = 0;
  size_t next_ = 0;
  // the bus (loop task)
  volatile bool busDirty_ = true;
  bool busUp_ = false;
  int8_t busSda_ = -1, busScl_ = -1;
  char busProblem_[64] = "";
  WireBus bus_;
  // the scan
  volatile bool scanWanted_ = false;
  bool scanRunning_ = false, cliScan_ = false;
  ScanHit hits_[24];
  size_t nHits_ = 0;
  uint32_t scanAt_ = 0;

  static const char* entId(const char* item, char out[32]) {
    snprintf(out, 32, "i2c.%s", item);
    return out;
  }
  int entOf(const char* eid) const {
    if (!enabled_ || !eid || strncmp(eid, "i2c.", 4) != 0) return -1;
    for (size_t i = 0; i < n_; i++)
      if (!strcmp(cfg_[i].id, eid + 4)) return (int)i;
    return -1;
  }

  // The device's value of q after its offsets and factor.
  static float corrected(const DevCfg& c, uint8_t q, float v) {
    if (q == drv::Q_TEMP) v += c.tOff;
    else if (q == drv::Q_HUM) { v += c.hOff; v = v < 0 ? 0 : v > 100 ? 100 : v; }
    else if (q == drv::Q_PRESS) v += c.pOff;
    if (q == drv::kind(c.kind).primary && q != drv::Q_TEMP && q != drv::Q_HUM && q != drv::Q_PRESS) v *= c.factor;
    return v;
  }

  void entState(size_t i, JsonObject st) {
    const DevCfg& c = cfg_[i];
    const DevRun& r = run_[i];
    const drv::KindInfo& k = drv::kind(c.kind);
    bool avail = busUp_ && r.d.ready && r.fails < FAILS_UNAVAILABLE && r.have;
    st["available"] = avail;
    st["busy"] = false;
    if (r.have & (1u << k.primary)) st["value"] = rounded(r.v[k.primary], drv::qinfo(k.primary).decimals);
    else st["value"] = nullptr;
    JsonObject a = st["attrs"].to<JsonObject>();
    for (uint8_t q = 0; q < drv::N_Q; q++) {
      if (!(k.qmask & (1u << q))) continue;
      if (r.have & (1u << q)) a[drv::qinfo(q).key] = rounded(r.v[q], drv::qinfo(q).decimals);
      else a[drv::qinfo(q).key] = nullptr;
    }
    a["last_seen"] = r.seenAt;
    if (r.problem[0]) st["problem_text"] = r.problem;
  }

  // One step of one device (the loop task, without the lock, on copies). True when its state changed.
  bool step(const DevCfg& c, DevRun& r, uint32_t now) {
    const char* why = "";
    if (!r.d.ready) {
      if ((int32_t)(now - r.retryMs) < 0) return false;
      r.retryMs = now + RETRY_MS;
      r.d.kind = c.kind;
      r.d.addr = c.addr;
      r.d.shuntOhm = c.shuntMohm / 1000.0f;
      r.d.maxAmp = c.maxA;
      if (!drv::init(bus_, r.d, &why)) {
        bool had = r.problem[0] != 0;
        snprintf(r.problem, sizeof r.problem, "0x%02x: %s", c.addr, why);
        return !had;
      }
      r.problem[0] = 0;
      r.phase = 0;
      r.dueMs = now;
      return true;
    }
    if (r.phase == 0) {
      if ((int32_t)(now - r.dueMs) < 0) return false;
      uint32_t iv = (uint32_t)c.intervalS * 1000u;
      if (iv < drv::kind(c.kind).minIntervalMs) iv = drv::kind(c.kind).minIntervalMs;
      r.dueMs = now + iv;
      if (c.kind == drv::K_SGP40) compensate(r);
      int32_t wait = drv::start(bus_, r.d);
      if (wait < 0) return failed(c, r, "no answer");
      r.phase = 1;
      r.readMs = now + (uint32_t)wait;
      return false;
    }
    if ((int32_t)(now - r.readMs) < 0) return false;
    r.phase = 0;
    float v[drv::N_Q];
    uint16_t mask = 0;
    if (!drv::read(bus_, r.d, v, &mask, &why)) return failed(c, r, why);
    if (!mask) return false;   // nothing new (an SCD4x between its measurements)
    bool changed = r.fails >= FAILS_UNAVAILABLE || r.problem[0] || (mask & ~r.have);
    for (uint8_t q = 0; q < drv::N_Q; q++) {
      if (!(mask & (1u << q))) continue;
      float x = corrected(c, q, v[q]);
      uint8_t dec = drv::qinfo(q).decimals;
      if (!(r.have & (1u << q)) || rounded(x, dec) != rounded(r.v[q], dec)) changed = true;
      r.v[q] = x;
    }
    r.have |= mask;
    r.fails = 0;
    r.problem[0] = 0;
    r.seenAt = nowUnix();
    return changed;
  }

  bool failed(const DevCfg& c, DevRun& r, const char* why) {
    if (r.fails < 250) r.fails++;
    snprintf(r.problem, sizeof r.problem, "%s", why);
    if (r.fails >= 10) {   // gone for a while: start it again from scratch (it may have been replugged)
      r.d.ready = false;
      r.retryMs = (uint32_t)millis();
    }
    return r.fails == FAILS_UNAVAILABLE;
  }

  // SGP40: the humidity and temperature of the first device on the bus that has both
  void compensate(DevRun& r) {
    Guard g;
    r.d.comp = false;
    for (size_t i = 0; i < n_; i++) {
      const DevRun& o = run_[i];
      uint16_t th = (uint16_t)((1u << drv::Q_TEMP) | (1u << drv::Q_HUM));
      if ((o.have & th) == th && o.fails < FAILS_UNAVAILABLE) {
        r.d.comp = true;
        r.d.compRh = o.v[drv::Q_HUM];
        r.d.compT = o.v[drv::Q_TEMP];
        return;
      }
    }
  }

  // ---- the bus (loop task) -------------------------------------------------------------------------------------
  void applyBus() {
    int8_t sda, scl;
    uint16_t khz;
    bool on;
    {
      Guard g;
      busDirty_ = false;
      sda = sda_;
      scl = scl_;
      khz = khz_;
      on = enabled_;
    }
    if (busUp_) {
      Wire.end();
      if (busSda_ >= 0) pinMode((uint8_t)busSda_, INPUT);
      if (busScl_ >= 0) pinMode((uint8_t)busScl_, INPUT);
      busUp_ = false;
    }
    char problem[64] = "";
    if (on && sda >= 0 && scl >= 0) {
      if (Wire.begin(sda, scl, (uint32_t)khz * 1000u)) {
        Wire.setTimeOut(50);
        busUp_ = true;
        busSda_ = sda;
        busScl_ = scl;
        LOGI(MOD, "bus up: SDA %d, SCL %d, %u kHz", sda, scl, khz);
      } else {
#if GW_IS_LINUX
        // (Pi) no /dev/i2c-1 yet: the bus in config.txt through the root helper (dtoverlay=i2c1), then a reboot
        JsonDocument a(jsonAlloc());
        a["on"] = true;
        bool rb = false;
        char why[120];
        if (gwLinuxHelper("i2c", a.as<JsonObjectConst>(), &rb, why, sizeof why))
          snprintf(problem, sizeof problem, "%s", rb ? "reboot the Pi once: I2C is now on in config.txt" : "no /dev/i2c-1 (is i2c-dev loaded?)");
        else
          snprintf(problem, sizeof problem, "no /dev/i2c-1: %.40s", why);
#else
        snprintf(problem, sizeof problem, "the I2C bus did not start on SDA %d, SCL %d", sda, scl);
#endif
        LOGW(MOD, "%s", problem);
      }
    }
    Guard g;
    copyStr(busProblem_, sizeof busProblem_, problem);
    for (size_t i = 0; i < n_; i++) {
      run_[i].d.ready = false;
      run_[i].retryMs = (uint32_t)millis();
    }
    gen_++;
  }

  void runScan() {
    scanWanted_ = false;
    ScanHit hits[24];
    size_t n = 0;
    for (uint8_t a = 0x08; a <= 0x77 && n < 24; a++) {
      if (!bus_.probe(a)) continue;
      ScanHit& h = hits[n++];
      h.addr = a;
      h.nCand = (uint8_t)drv::candidates(a, h.cand, 4);
      h.suggest = drv::suggest(bus_, a);
    }
    Guard g;
    memcpy(hits_, hits, sizeof(ScanHit) * n);
    nHits_ = n;
    scanRunning_ = false;
    scanAt_ = nowUnix();
    LOGI(MOD, "scan: %u address(es) answer", (unsigned)n);
    if (cliScan_) {
      cliScan_ = false;
      if (!n) Serial.println("i2c scan: nothing answers (check SDA/SCL, 3.3 V and the pull-ups)");
      for (size_t i = 0; i < n; i++)
        Serial.printf("  0x%02x  %s\n", hits[i].addr, hits[i].suggest ? drv::kind(hits[i].suggest).name : "(not a sensor this firmware knows)");
    }
  }

  void scanOut(JsonObject out) {
    out["running"] = scanRunning_;
    out["at"] = scanAt_;
    JsonArray a = out["found"].to<JsonArray>();
    for (size_t i = 0; i < nHits_; i++) {
      const ScanHit& h = hits_[i];
      JsonObject o = a.add<JsonObject>();
      char hex[8];
      snprintf(hex, sizeof hex, "0x%02x", h.addr);
      o["addr"] = h.addr;
      o["hex"] = hex;
      o["suggest"] = h.suggest ? drv::kind(h.suggest).key : "";
      o["name"] = h.suggest ? drv::kind(h.suggest).name : "";
      o["what"] = h.suggest ? drv::kind(h.suggest).what : "";
      JsonArray c = o["candidates"].to<JsonArray>();
      for (uint8_t k = 0; k < h.nCand; k++) c.add(drv::kind(h.cand[k]).key);
      bool known = false;
      for (size_t d = 0; enabled_ && d < n_; d++) known = known || cfg_[d].addr == h.addr;
      o["known"] = known;
    }
  }

  // ---- on / off --------------------------------------------------------------------------------------------------
  bool bringUp(bool announce) {
    // (1.0.3) never on the classic ESP32's SPI flash pins (6-11): driving them hangs the chip
    if (board::flashPin((uint8_t)led::buildTarget(), sda_) || board::flashPin((uint8_t)led::buildTarget(), scl_)) {
      LOGE(MOD, "SDA %d / SCL %d: GPIO 6-11 belong to the SPI flash; set other pins", sda_, scl_);
      return false;
    }
    cfg_ = (DevCfg*)bigAlloc(sizeof(DevCfg) * max_);
    run_ = (DevRun*)bigAlloc(sizeof(DevRun) * max_);
    if (!cfg_ || !run_) {
      LOGE(MOD, "no memory");
      freeAll();
      return false;
    }
    n_ = loadDevs(cfg_);
    for (size_t i = 0; i < n_; i++) run_[i].d.lastT = 25;
    pins::Claim c[2] = {{sda_, false, "SDA", false}, {scl_, false, "SCL", false}};
    pins::set(MOD, c, 2);
    gen_++;
    busDirty_ = true;
    if (announce) emitAll("added");
    return true;
  }

  void takeDown() {
    emitAll("removed");
    pins::clear(MOD);
    freeAll();
    gen_++;
  }

  void freeAll() {
    bigFree(cfg_);
    bigFree(run_);
    cfg_ = nullptr;
    run_ = nullptr;
    n_ = 0;
  }

  void emitAll(const char* what) {
    char eid[32];
    for (size_t i = 0; cfg_ && i < n_; i++) events::emitEntity(entId(cfg_[i].id, eid), what);
  }

  // ---- the devices as JSON -----------------------------------------------------------------------------------------
  static void devOut(const DevCfg& c, JsonObject o) {
    o["id"] = c.id;
    o["name"] = c.name;
    o["kind"] = drv::kind(c.kind).key;
    char a[8];
    snprintf(a, sizeof a, "0x%02x", c.addr);
    o["address"] = a;
    o["interval_s"] = c.intervalS;
    o["t_offset"] = rounded(c.tOff, 2);
    o["h_offset"] = rounded(c.hOff, 2);
    o["p_offset"] = rounded(c.pOff, 2);
    o["factor"] = rounded(c.factor, 4);
    o["shunt_mohm"] = rounded(c.shuntMohm, 2);
    o["max_a"] = rounded(c.maxA, 3);
  }

  static bool parseAddr(JsonVariantConst v, uint8_t* out) {
    long x;
    if (v.is<const char*>()) {
      const char* s = v.as<const char*>();
      char* end = nullptr;
      x = strtol(s, &end, (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) ? 16 : 10);
      if (!*s || *end) return false;
    } else if (!jsonLong(v, &x)) {
      return false;
    }
    if (x < 0x08 || x > 0x77) return false;
    *out = (uint8_t)x;
    return true;
  }

  bool devsFrom(JsonArrayConst a, DevCfg* out, size_t* n, String& err) {
    if (a.isNull()) { err = "devices: a list of objects"; return false; }
    if (a.size() > max_) { err = String("devices: at most ") + (unsigned)max_; return false; }
    *n = 0;
    for (JsonVariantConst v : a) {
      String pre = String("devices: item ") + (unsigned)(*n + 1) + ": ";
      if (!v.is<JsonObjectConst>()) { err = pre + "an object"; return false; }
      DevCfg c;
      memset(&c, 0, sizeof c);
      int k = drv::parseKind(v["kind"] | "");
      if (k < 0) { err = pre + "kind: bme280, bmp280, bme680, sht3x, sht4x, aht20, bh1750, veml7700, scd4x, sgp40, ina219 or ina226"; return false; }
      c.kind = (uint8_t)k;
      const char* nm = v["name"] | "";
      copyStr(c.name, sizeof c.name, nm);
      if (!v["address"].isNull()) {
        if (!parseAddr(v["address"], &c.addr)) { err = pre + "address: 0x08 to 0x77"; return false; }
      } else {
        c.addr = drv::kind(c.kind).addrs[0];
      }
      const char* id = v["id"] | "";
      if (*id) copyStr(c.id, sizeof c.id, id);
      else {
        gpio::makeId(*nm ? nm : drv::kind(c.kind).key, c.id);
        for (int q = 2; q < 100; q++) {
          bool taken = false;
          for (size_t i = 0; i < *n; i++) taken = taken || !strcmp(out[i].id, c.id);
          if (!taken) break;
          char t[gpio::ID_LEN], base[gpio::ID_LEN];
          gpio::makeId(*nm ? nm : drv::kind(c.kind).key, base);
          snprintf(t, sizeof t, "%.12s_%d", base, q);
          copyStr(c.id, sizeof c.id, t);
        }
      }
      long x;
      c.intervalS = 30;
      if (!v["interval_s"].isNull()) {
        if (!jsonLong(v["interval_s"], &x) || x < 1 || x > 3600) { err = pre + "interval_s: 1 to 3600"; return false; }
        c.intervalS = (uint16_t)x;
      }
      c.factor = 1;
      c.shuntMohm = 100;
      c.maxA = c.kind == drv::K_INA226 ? 8.0f : 3.2f;
      struct { const char* key; float* dst; } fs[] = {{"t_offset", &c.tOff}, {"h_offset", &c.hOff}, {"p_offset", &c.pOff},
                                                      {"factor", &c.factor}, {"shunt_mohm", &c.shuntMohm}, {"max_a", &c.maxA}};
      for (auto& f : fs)
        if (!v[f.key].isNull() && !jsonFloat(v[f.key], f.dst)) { err = pre + f.key + ": a number"; return false; }
      const char* why = nullptr;
      if (!devOk(c, &why)) { err = pre + why; return false; }
      for (size_t i = 0; i < *n; i++) {
        if (!strcmp(out[i].id, c.id)) { err = pre + "id: the same id twice"; return false; }
        if (out[i].addr == c.addr) { err = pre + "address: " + out[i].name + " has it already"; return false; }
      }
      out[(*n)++] = c;
    }
    return true;
  }

  // ---- NVS ----------------------------------------------------------------------------------------------------------
  void loadCfg() {
    Preferences p;
    if (!p.begin(NVS, true)) return;
    CfgRec r;
    if (p.getBytesLength("cfg") == sizeof r && p.getBytes("cfg", &r, sizeof r) == sizeof r && r.ver == 1) {
      enabled_ = r.enabled == 1;
      sda_ = r.sda;
      scl_ = r.scl;
      khz_ = r.khz == 400 ? 400 : 100;
    }
    p.end();
    char buf[96];
    if (enabled_ && (sda_ < 0 || scl_ < 0 || pins::problem(sda_, false, MOD, buf, sizeof buf) ||
                     pins::problem(scl_, false, MOD, buf, sizeof buf))) {
      LOGW(MOD, "not started: SDA %d / SCL %d not usable", sda_, scl_);
      enabled_ = false;
    }
  }

  void saveCfg() {
    CfgRec r{1, (uint8_t)(enabled_ ? 1 : 0), sda_, scl_, khz_};
    Preferences p;
    if (!p.begin(NVS, false)) return;
    p.putBytes("cfg", &r, sizeof r);
    p.end();
  }

  size_t loadDevs(DevCfg* out) const {
    Preferences p;
    if (!p.begin(NVS, true)) return 0;
    size_t n = 0;
    for (size_t i = 0; i < max_; i++) {
      char key[12];
      snprintf(key, sizeof key, "d%u", (unsigned)i);
      uint8_t buf[sizeof(DevCfg) + 2];
      if (p.getBytesLength(key) != sizeof buf || p.getBytes(key, buf, sizeof buf) != sizeof buf) continue;
      if (buf[0] != 1 || buf[1] != (uint8_t)sizeof(DevCfg)) continue;
      memcpy(&out[n], buf + 2, sizeof(DevCfg));
      out[n].id[gpio::ID_LEN - 1] = out[n].name[gpio::NAME_LEN - 1] = 0;
      const char* why;
      if (devOk(out[n], &why)) n++;
    }
    p.end();
    return n;
  }

  bool saveDevs(const DevCfg* list, size_t n, String& err) {
    Preferences p;
    if (!p.begin(NVS, false)) { err = "NVS open failed"; return false; }
    bool ok = true;
    for (size_t i = 0; i < 12; i++) {
      char key[12];
      snprintf(key, sizeof key, "d%u", (unsigned)i);
      if (i < n) {
        uint8_t buf[sizeof(DevCfg) + 2];
        buf[0] = 1;
        buf[1] = (uint8_t)sizeof(DevCfg);
        memcpy(buf + 2, &list[i], sizeof(DevCfg));
        if (p.putBytes(key, buf, sizeof buf) != sizeof buf) ok = false;
      } else if (p.isKey(key)) {
        p.remove(key);
      }
    }
    p.end();
    if (!ok) err = "NVS full: not saved";
    return ok;
  }

  template <typename F>
  void withDevs(F fn) {
    if (enabled_ && cfg_) { fn(cfg_, n_); return; }
    DevCfg* tmp = (DevCfg*)bigAlloc(sizeof(DevCfg) * max_);
    if (!tmp) return;
    size_t n = loadDevs(tmp);
    fn(tmp, n);
    bigFree(tmp);
  }
};

I2c& i2cMod() {   // (1.3.0, RAM) in PSRAM, made on first use (was a static in internal RAM)
  static I2c* p = bigNew<I2c>();
  return *p;
}

}  // namespace

Module* i2cModule() { return &i2cMod(); }

}  // namespace gw
