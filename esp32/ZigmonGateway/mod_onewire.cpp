// ZIGMon ESP32 Gateway - the 1-Wire module (firmware 1.3, PROTOCOL.md 16).
//
// DS18B20 (and DS1822, DS1825) thermometers on one GPIO with a 4.7 kΩ pull-up to 3.3 V, powered from
// VDD (parasite power is not supported). Each sensor is a `sensor` entity onewire.<id> with its name,
// resolution (9-12 bits) and offset, known by its ROM id ("28-0000a1b2c3d4"); a scan lists the ROM ids
// on the wire. Every interval one Convert T goes to all of them, then each is read by its ROM id.
//
// The bit timing is Maxim's standard speed, each bit in a short critical section (about 70 µs) so an
// interrupt cannot stretch it; a whole read of eight sensors takes a few ms, done from loop().
// NVS (namespace m_onewire): "cfg" (on, pin, interval), "s0".."s11" the sensors.
#include "mod_onewire.h"

#include <Preferences.h>

#include "core_board.h"
#include "gw_config.h"
#if GW_IS_LINUX
#include <dirent.h>
#include <unistd.h>

#include <atomic>
#include <cmath>
#include <string>
#include <thread>

#include "linux_platform.h"
#endif
#include "core_events.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_util.h"
#include "drv_onewire.h"
#include "gen_util.h"
#include "gpio_logic.h"

namespace gw {
namespace {

using namespace gen;

const char* const MOD = "onewire";
const char* const NVS = "m_onewire";
const uint8_t FAILS_UNAVAILABLE = 3;

struct CfgRec {
  uint8_t ver;   // 1
  uint8_t enabled;
  int8_t pin;
  uint16_t intervalS;
};

struct SensCfg {
  char id[gpio::ID_LEN];
  char name[gpio::NAME_LEN];
  uint8_t rom[8];
  uint8_t bits;        // 9-12
  float offset;        // °C
};

struct SensRun {
  float t;
  bool have;
  uint8_t fails;
  uint32_t seenAt;
  uint8_t bitsSet;     // the resolution written to it (0: not yet)
};

portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;

// The line (the loop task only): open drain, released = pulled up by the resistor.
class Line : public drv::OneWireBus {
 public:
  int8_t pin = -1;
  void attach(int8_t p) {
    pin = p;
#if GW_IS_LINUX
    return;   // (Pi) the kernel's w1-gpio has the pin
#endif
    if (p < 0) return;
    digitalWrite((uint8_t)p, HIGH);
    pinMode((uint8_t)p, OUTPUT_OPEN_DRAIN);
  }
  void detach() {
#if !GW_IS_LINUX
    if (pin >= 0) pinMode((uint8_t)pin, INPUT);
#endif
    pin = -1;
  }
  bool reset() override {
    if (pin < 0) return false;
    uint8_t p = (uint8_t)pin;
    if (digitalRead(p) == LOW) return false;   // held low: shorted, or no pull-up
    digitalWrite(p, LOW);
    delayMicroseconds(480);
    portENTER_CRITICAL(&g_mux);
    digitalWrite(p, HIGH);
    delayMicroseconds(70);
    bool presence = digitalRead(p) == LOW;
    portEXIT_CRITICAL(&g_mux);
    delayMicroseconds(410);
    return presence;
  }
  void writeBit(bool b) override {
    uint8_t p = (uint8_t)pin;
    portENTER_CRITICAL(&g_mux);
    digitalWrite(p, LOW);
    delayMicroseconds(b ? 6 : 60);
    digitalWrite(p, HIGH);
    portEXIT_CRITICAL(&g_mux);
    delayMicroseconds(b ? 64 : 10);
  }
  bool readBit() override {
    uint8_t p = (uint8_t)pin;
    portENTER_CRITICAL(&g_mux);
    digitalWrite(p, LOW);
    delayMicroseconds(6);
    digitalWrite(p, HIGH);
    delayMicroseconds(9);
    bool b = digitalRead(p) == HIGH;
    portEXIT_CRITICAL(&g_mux);
    delayMicroseconds(55);
    return b;
  }
};

class OneWire : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "1-Wire"; }
  const char* version() const override { return "1.0.1"; }
  const char* icon() const override { return "thermo"; }
  bool enabled() const override { return enabled_; }
  bool ownsSwitch() const override { return true; }
  const char* description() const override {
    static char d[160];
    if (!d[0]) snprintf(d, sizeof d, "DS18B20 thermometers on one pin, each by its ROM id%s", board::gpioNote());
    return d;
  }

  void begin() override {
    max_ = board::scaled(12, 8);
    pin_ = board::current().gpioHeader ? 14 : -1;
#if GW_IS_LINUX
    pin_ = 4;   // (Pi) the w1-gpio overlay's own default: GPIO 4 (header pin 7)
#endif
    loadCfg();
    if (enabled_ && !bringUp(false)) enabled_ = false;
    LOGI(MOD, "%s; GPIO %d, %u sensor(s)", enabled_ ? "on" : "off (the default)", pin_, (unsigned)n_);
  }

  void loop() override {
    if (lineDirty_) applyLine();
    if (line_.pin < 0) return;
    uint32_t now = (uint32_t)millis();
    if (scanWanted_) { runScan(); return; }
#if GW_IS_LINUX
    linuxLoop(now);
    return;
#endif
    SensCfg cfg[12];
    size_t n;
    uint32_t gen;
    uint16_t iv;
    {
      Guard g;
      if (!enabled_) return;
      n = n_;
      memcpy(cfg, cfg_, sizeof(SensCfg) * n);
      gen = gen_;
      iv = intervalS_;
    }
    if (phase_ == 0) {
      if ((int32_t)(now - dueMs_) < 0 || !n) return;
      dueMs_ = now + (uint32_t)iv * 1000u;
      // the resolutions first (once each), then Convert T to all
      uint8_t maxBits = 9;
      for (size_t i = 0; i < n; i++) {
        if (cfg[i].bits > maxBits) maxBits = cfg[i].bits;
        if (bitsSet_[i] != cfg[i].bits && drv::writeResolution(line_, cfg[i].rom, cfg[i].bits)) bitsSet_[i] = cfg[i].bits;
      }
      if (!drv::select(line_, nullptr)) {
        setProblem("no sensor answers on the wire (check the 4.7 kΩ pull-up)");
        markAllFailed(gen);
        return;
      }
      line_.writeByte(drv::DS_CONVERT);
      phase_ = 1;
      readMs_ = now + drv::conversionMs(maxBits) + 10;
      return;
    }
    if ((int32_t)(now - readMs_) < 0) return;
    phase_ = 0;
    setProblem("");
    SensRun got[12];
    bool ok[12];
    for (size_t i = 0; i < n; i++) {
      uint8_t sp[9];
      ok[i] = drv::readScratchpad(line_, cfg[i].rom, sp) && drv::ds18b20Plausible(sp[0], sp[1]);
      if (ok[i]) got[i].t = drv::ds18b20Temp(sp[0], sp[1], cfg[i].bits) + cfg[i].offset;
    }
    Guard g;
    if (gen != gen_) return;
    char eid[32];
    for (size_t i = 0; i < n && i < n_; i++) {
      SensRun& r = run_[i];
      bool changed = false;
      if (ok[i]) {
        changed = !r.have || r.fails >= FAILS_UNAVAILABLE || rounded(r.t, 2) != rounded(got[i].t, 2);
        r.t = got[i].t;
        r.have = true;
        r.fails = 0;
        r.seenAt = nowUnix();
      } else {
        if (r.fails < 250) r.fails++;
        changed = r.fails == FAILS_UNAVAILABLE;
        if (r.fails >= FAILS_UNAVAILABLE) bitsSet_[i] = 0;   // written again when it is back
      }
      if (changed) events::emitEntity(entId(cfg_[i].id, eid), "state");
    }
  }

  // ---- entities ------------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    if (!enabled_) return;
    char eid[32], rom[20];
    for (size_t i = 0; i < n_; i++) {
      JsonObject o = entityOut(out, entId(cfg_[i].id, eid), MOD, "sensor", cfg_[i].name);
      o["actions"].to<JsonArray>();
      o["unit"] = "\xC2\xB0" "C";
      o["value_attr"] = "temperature";
      drv::romText(cfg_[i].rom, rom);
      o["rom"] = rom;
      JsonArray at = o["attrs"].to<JsonArray>();
      attrOut(at, "temperature", "Temperature", "number", "\xC2\xB0" "C");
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
    for (size_t i = 0; i < n_; i++) ok += run_[i].have && run_[i].fails < FAILS_UNAVAILABLE;
    char t[96];
    if (problem_[0]) snprintf(t, sizeof t, "%s", problem_);
    else snprintf(t, sizeof t, "GPIO %d: %u of %u sensor%s answering", pin_, (unsigned)ok, (unsigned)n_, n_ == 1 ? "" : "s");
    out["text"] = t;
    out["level"] = problem_[0] ? "crit" : ok < n_ ? "warn" : "ok";
  }

  // ---- settings ------------------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    fieldOut(f, "enabled", "Enabled", "bool", "Off by default. Off: the pin is not touched, no entities.");
#if GW_IS_LINUX
    JsonObject x = fieldOut(f, "pin", "Data GPIO", "number", "The DQ line, with a 4.7 kΩ resistor to 3.3 V. On the Raspberry Pi GPIO 4 (header pin 7) by default; the kernel's w1-gpio drives it (set in config.txt: a reboot once)");
#else
    JsonObject x = fieldOut(f, "pin", "Data GPIO", "number", "The DQ line, with a 4.7 kΩ resistor to 3.3 V. On an ESP32-S3 DevKitC: 14. -1 = none");
#endif
    numRange(x, -1, 48);
    x = fieldOut(f, "interval_s", "Every", "number", "How often all sensors are read");
    numRange(x, 5, 3600, "s");
    JsonObject o = fieldOut(f, "sensors", "Sensors", "objects",
                            "Each DS18B20 by its ROM id (Scan lists them): its name, resolution and an offset.");
    o["item_label"] = "sensor";
    o["max_items"] = (int)max_;
    o["can_add"] = true;
    o["web"] = false;
    JsonArray it = o["item_fields"].to<JsonArray>();
    x = itemField(it, "id", "ID", "text");
    x["readonly"] = true;
    x = itemField(it, "name", "Name", "text");
    x["max_len"] = (int)gpio::NAME_LEN - 1;
    x = itemField(it, "rom", "ROM id", "text", "28-0000a1b2c3d4 (from a scan) or 16 hex digits");
    x["max_len"] = 16;
    x = itemField(it, "resolution", "Resolution", "select", "12 bits: 0.0625 °C, a reading takes 750 ms; 9 bits: 0.5 °C, 94 ms");
    x["default"] = "12";
    JsonArray ro = x["options"].to<JsonArray>();
    optionOut(ro, "9", "9 bits (0.5 \xC2\xB0" "C)");
    optionOut(ro, "10", "10 bits (0.25 \xC2\xB0" "C)");
    optionOut(ro, "11", "11 bits (0.125 \xC2\xB0" "C)");
    optionOut(ro, "12", "12 bits (0.0625 \xC2\xB0" "C)");
    x = itemField(it, "offset", "Offset", "number", "Added to the temperature");
    numRange(x, -20, 20, "\xC2\xB0" "C", 0.1);
  }

  void settingsGet(JsonObject v) override {
    v["enabled"] = enabled_;
    v["pin"] = pin_;
    v["interval_s"] = intervalS_;
    JsonArray a = v["sensors"].to<JsonArray>();
    withSens([&](const SensCfg* c, size_t n) {
      for (size_t i = 0; i < n; i++) sensOut(c[i], a.add<JsonObject>());
    });
    v["problem"] = problem_;
    v["max_items"] = (int)max_;
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    bool want = enabled_;
    int8_t pin = pin_;
    uint16_t iv = intervalS_;
    bool bv;
    long x;
    if (!in["enabled"].isNull()) {
      if (!jsonBool(in["enabled"], &bv)) { err = "enabled: true or false"; return false; }
      want = bv;
    }
    if (!in["pin"].isNull()) { if (!jsonLong(in["pin"], &x) || x < -1 || x > 48) { err = "pin: -1 to 48"; return false; } pin = (int8_t)x; }
    if (!in["interval_s"].isNull()) { if (!jsonLong(in["interval_s"], &x) || x < 5 || x > 3600) { err = "interval_s: 5 to 3600"; return false; } iv = (uint16_t)x; }
    if (want) {
      if (pin < 0) { err = "pin: set the data GPIO first"; return false; }
      char buf[96];
      const char* why = pins::problem(pin, false, MOD, buf, sizeof buf);
      if (why) { err = String("pin: ") + why; return false; }
      if (!enabled_ && (why = board::gpioProblem(true))) { err = String("enabled: ") + why; return false; }
    }
    SensCfg list[12];
    size_t n = 0;
    bool haveList = !in["sensors"].isNull();
    if (haveList && !sensFrom(in["sensors"].as<JsonArrayConst>(), list, &n, err)) return false;
    if (haveList && !saveSens(list, n, err)) return false;
    bool was = enabled_;
    if (was) takeDown();
    enabled_ = want;
    pin_ = pin;
    intervalS_ = iv;
    saveCfg();
    if (want) bringUp(true);
    lineDirty_ = true;
    if (was != want) LOGI(MOD, "switched %s", want ? "on" : "off");
    return true;
  }

  // ---- web calls ----------------------------------------------------------------------------------------------
  // GET x/pins; POST x/scan; GET x/scan {"running","found":[{"rom","family","known","name"}]}
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "pins")) { pinsOut(out); return 200; }
    if (!strcmp(nm, "scan")) {
      if (post) {
        if (!enabled_ || pin_ < 0) { err = "switch the module on (with its GPIO set) first"; return 409; }
        scanWanted_ = true;
        scanRunning_ = true;
        out["running"] = true;
        return 202;
      }
      out["running"] = scanRunning_;
      out["at"] = scanAt_;
      JsonArray a = out["found"].to<JsonArray>();
      char rom[20];
      for (size_t i = 0; i < nFound_; i++) {
        JsonObject o = a.add<JsonObject>();
        drv::romText(found_[i], rom);
        o["rom"] = rom;
        o["family"] = found_[i][0];
        o["ds18b20"] = drv::isDs18b20(found_[i][0]);
        int k = indexOfRom(found_[i]);
        o["known"] = k >= 0;
        if (k >= 0) o["name"] = cfg_[k].name;
      }
      return 200;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI -------------------------------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("onewire info                    on/off, the pin, each sensor and its temperature");
    p.println("onewire on|off                  switch the module on or off (off is the default)");
    p.println("onewire pin <gpio>              the data line (DevKitC: 14; 4.7 kOhm to 3.3 V)");
    p.println("onewire scan                    list the ROM ids on the wire");
    p.println("onewire add <rom> <name>        add a sensor by its ROM id");
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argc >= 2 ? argv[1] : "info";
    if (!strcmp(sub, "info")) {
      p.printf("onewire: %s, GPIO %d, every %u s%s%s\n", enabled_ ? "on" : "off", pin_, intervalS_, problem_[0] ? ", " : "", problem_);
      char rom[20];
      for (size_t i = 0; enabled_ && i < n_; i++) {
        drv::romText(cfg_[i].rom, rom);
        if (run_[i].have) p.printf("  %-14s %s %u bits  %.2f C%s  (%s)\n", cfg_[i].id, rom, cfg_[i].bits, run_[i].t,
                                   run_[i].fails >= FAILS_UNAVAILABLE ? " (not answering)" : "", cfg_[i].name);
        else p.printf("  %-14s %s %u bits  no reading yet  (%s)\n", cfg_[i].id, rom, cfg_[i].bits, cfg_[i].name);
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
    if (!strcmp(sub, "pin") && argc == 3) {
      JsonDocument d(jsonAlloc());
      d["pin"] = atoi(argv[2]);
      String err;
      p.println(settingsSet(d.as<JsonObjectConst>(), err) ? "saved" : err.c_str());
      return true;
    }
    if (!strcmp(sub, "scan")) {
      if (!enabled_ || pin_ < 0) { p.println("switch it on with its pin set first: onewire pin 14, onewire on"); return true; }
      scanWanted_ = true;
      scanRunning_ = true;
      cliScan_ = true;
      p.println("searching the wire...");
      return true;
    }
    if (!strcmp(sub, "add") && argc >= 4) {
      JsonDocument d(jsonAlloc());
      JsonArray a = d["sensors"].to<JsonArray>();
      withSens([&](const SensCfg* c, size_t n) {
        for (size_t i = 0; i < n; i++) sensOut(c[i], a.add<JsonObject>());
      });
      JsonObject o = a.add<JsonObject>();
      o["rom"] = argv[2];
      String nm;
      for (int i = 3; i < argc; i++) { if (i > 3) nm += " "; nm += argv[i]; }
      o["name"] = nm;
      String err;
      p.println(settingsSet(d.as<JsonObjectConst>(), err) ? "added" : err.c_str());
      return true;
    }
    return false;
  }

 private:
  bool enabled_ = false;
  int8_t pin_ = -1;
  uint16_t intervalS_ = 30;
  size_t max_ = 12;
  SensCfg cfg_[12];
  SensRun run_[12];
  uint8_t bitsSet_[12] = {0};
  size_t n_ = 0;
  uint32_t gen_ = 0;
  char problem_[64] = "";
  // the line (loop task)
  Line line_;
  volatile bool lineDirty_ = true;
  uint8_t phase_ = 0;
  uint32_t dueMs_ = 0, readMs_ = 0;
  // the scan
  volatile bool scanWanted_ = false;
  bool scanRunning_ = false, cliScan_ = false;
  uint8_t found_[16][8];
  size_t nFound_ = 0;
  uint32_t scanAt_ = 0;

  static const char* entId(const char* item, char out[32]) {
    snprintf(out, 32, "onewire.%.20s", item);
    return out;
  }
  int entOf(const char* eid) const {
    if (!enabled_ || !eid || strncmp(eid, "onewire.", 8) != 0) return -1;
    for (size_t i = 0; i < n_; i++)
      if (!strcmp(cfg_[i].id, eid + 8)) return (int)i;
    return -1;
  }
  int indexOfRom(const uint8_t rom[8]) const {
    for (size_t i = 0; enabled_ && i < n_; i++)
      if (!memcmp(cfg_[i].rom, rom, 8)) return (int)i;
    return -1;
  }

#if GW_IS_LINUX
  // ---- (Pi) the kernel's 1-Wire: w1-gpio on the pin (config.txt through the root helper), the devices and their
  // temperatures in /sys/bus/w1/devices (w1_therm; ZGW_W1_DIR for the tests). A read blocks the conversion's time, so
  // they run in a thread of their own and the loop picks the results up.
  static std::string w1Dir() { const char* d = getenv("ZGW_W1_DIR"); return d && *d ? d : "/sys/bus/w1/devices"; }
  static size_t w1List(uint8_t (*out)[8], size_t max) {
    size_t n = 0;
    DIR* d = opendir(w1Dir().c_str());
    if (!d) return 0;
    struct dirent* e;
    while ((e = readdir(d)) && n < max) {
      const char* nm = e->d_name;
      if (strlen(nm) != 15 || nm[2] != '-') continue;   // "28-0000a1b2c3d4"
      if (drv::parseRom(nm, out[n])) n++;
    }
    closedir(d);
    return n;
  }
  // the sensor's temperature in °C: "temperature" (millidegrees) or w1_slave's "t=23125"; NAN when it does not answer
  static float w1Read(const uint8_t rom[8]) {
    char rt[20];
    drv::romText(rom, rt);
    std::string base = w1Dir() + "/" + rt;
    FILE* f = fopen((base + "/temperature").c_str(), "r");
    long mc = 0;
    if (f) {
      bool ok = fscanf(f, "%ld", &mc) == 1;
      fclose(f);
      return ok ? mc / 1000.0f : NAN;
    }
    f = fopen((base + "/w1_slave").c_str(), "r");
    if (!f) return NAN;
    char buf[160];
    size_t k = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[k] = 0;
    const char* t = strstr(buf, "t=");
    if (!strstr(buf, "YES") || !t) return NAN;
    return atol(t + 2) / 1000.0f;
  }
  void w1Configure(int8_t pin) {
    if (w1Pin_ == pin) return;
    w1Pin_ = pin;
    std::thread([this, pin] {
      JsonDocument a(jsonAlloc());
      a["on"] = true;
      a["pin"] = pin;
      bool rb = false;
      char why[100];
      if (!gwLinuxHelper("onewire", a.as<JsonObjectConst>(), &rb, why, sizeof why)) setProblem(why);
      else if (rb) setProblem("reboot the Pi once: 1-Wire is now on in config.txt");
    }).detach();
  }
  void linuxLoop(uint32_t now) {
    SensCfg cfg[12];
    size_t n;
    uint32_t gen;
    uint16_t iv;
    {
      Guard g;
      if (!enabled_) return;
      n = n_;
      memcpy(cfg, cfg_, sizeof(SensCfg) * n);
      gen = gen_;
      iv = intervalS_;
    }
    if (phase_ == 0) {
      if ((int32_t)(now - dueMs_) < 0 || !n) return;
      dueMs_ = now + (uint32_t)iv * 1000u;
      w1Done_ = false;
      for (size_t i = 0; i < n; i++) memcpy(w1Rom_[i], cfg[i].rom, 8);
      w1N_ = n;
      std::thread([this] {
        for (size_t i = 0; i < w1N_; i++) w1T_[i] = w1Read(w1Rom_[i]);
        w1Done_ = true;
      }).detach();
      phase_ = 1;
      return;
    }
    if (!w1Done_) return;
    phase_ = 0;
    bool any = false;
    for (size_t i = 0; i < n && i < w1N_; i++) any |= !std::isnan(w1T_[i]);
    if (!any) {
      bool master = access(w1Dir().c_str(), F_OK) == 0;
      if (!problem_[0] || strncmp(problem_, "reboot", 6) != 0)
        setProblem(master ? "no sensor answers (check the 4.7 kOhm pull-up)" : "no 1-Wire in the kernel yet: reboot the Pi once");
      markAllFailed(gen);
      return;
    }
    setProblem("");
    Guard g;
    if (gen != gen_) return;
    char eid[32];
    for (size_t i = 0; i < n && i < n_ && i < w1N_; i++) {
      SensRun& r = run_[i];
      bool ok = !std::isnan(w1T_[i]) && w1T_[i] > -55 && w1T_[i] < 125;
      bool changed = false;
      if (ok) {
        float t = w1T_[i] + cfg[i].offset;
        changed = !r.have || r.fails >= FAILS_UNAVAILABLE || rounded(r.t, 2) != rounded(t, 2);
        r.t = t;
        r.have = true;
        r.fails = 0;
        r.seenAt = nowUnix();
      } else {
        if (r.fails < 250) r.fails++;
        changed = r.fails == FAILS_UNAVAILABLE;
      }
      if (changed) events::emitEntity(entId(cfg_[i].id, eid), "state");
    }
  }
  int8_t w1Pin_ = -1;
  std::atomic<bool> w1Done_{false};
  uint8_t w1Rom_[12][8];
  float w1T_[12];
  size_t w1N_ = 0;
#endif

  void setProblem(const char* p) {
    Guard g;
    copyStr(problem_, sizeof problem_, p);
  }

  void markAllFailed(uint32_t gen) {
    Guard g;
    if (gen != gen_) return;
    char eid[32];
    for (size_t i = 0; i < n_; i++) {
      if (run_[i].fails < 250) run_[i].fails++;
      if (run_[i].fails == FAILS_UNAVAILABLE) events::emitEntity(entId(cfg_[i].id, eid), "state");
    }
  }

  void entState(size_t i, JsonObject st) {
    const SensRun& r = run_[i];
    st["available"] = line_.pin >= 0 && r.have && r.fails < FAILS_UNAVAILABLE;
    st["busy"] = false;
    if (r.have) st["value"] = rounded(r.t, 2);
    else st["value"] = nullptr;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (r.have) a["temperature"] = rounded(r.t, 2);
    else a["temperature"] = nullptr;
    a["last_seen"] = r.seenAt;
  }

  void applyLine() {
    int8_t pin;
    {
      Guard g;
      lineDirty_ = false;
      pin = enabled_ ? pin_ : -1;
    }
    line_.detach();
    if (pin >= 0) line_.attach(pin);
#if GW_IS_LINUX
    if (pin >= 0) w1Configure(pin);
#endif
    phase_ = 0;
    dueMs_ = (uint32_t)millis() + 500;
    memset(bitsSet_, 0, sizeof bitsSet_);
  }

  void runScan() {
    scanWanted_ = false;
    uint8_t roms[16][8];
#if GW_IS_LINUX
    size_t n = w1List(roms, 16);
#else
    size_t n = drv::searchRoms(line_, roms, 16);
#endif
    Guard g;
    memcpy(found_, roms, sizeof(roms[0]) * n);
    nFound_ = n;
    scanRunning_ = false;
    scanAt_ = nowUnix();
    phase_ = 0;
    LOGI(MOD, "scan: %u device(s)", (unsigned)n);
    if (cliScan_) {
      cliScan_ = false;
      char rom[20];
      if (!n) Serial.println("onewire scan: nothing answers (check the 4.7 kOhm pull-up and 3.3 V)");
      for (size_t i = 0; i < n; i++) {
        drv::romText(roms[i], rom);
        Serial.printf("  %s%s\n", rom, drv::isDs18b20(roms[i][0]) ? "  DS18B20" : "");
      }
    }
  }

  bool bringUp(bool announce) {
    n_ = loadSens(cfg_);
    memset(run_, 0, sizeof run_);
    pins::Claim c = {pin_, false, "1-Wire", false};
    pins::set(MOD, &c, 1);
    gen_++;
    if (announce) emitAll("added");
    return true;
  }

  void takeDown() {
    emitAll("removed");
    pins::clear(MOD);
    n_ = 0;
    gen_++;
  }

  void emitAll(const char* what) {
    char eid[32];
    for (size_t i = 0; i < n_; i++) events::emitEntity(entId(cfg_[i].id, eid), what);
  }

  static void sensOut(const SensCfg& c, JsonObject o) {
    char rom[20];
    drv::romText(c.rom, rom);
    o["id"] = c.id;
    o["name"] = c.name;
    o["rom"] = rom;
    char b[4];
    snprintf(b, sizeof b, "%u", c.bits);
    o["resolution"] = b;
    o["offset"] = rounded(c.offset, 2);
  }

  bool sensFrom(JsonArrayConst a, SensCfg* out, size_t* n, String& err) {
    if (a.isNull()) { err = "sensors: a list of objects"; return false; }
    if (a.size() > max_) { err = String("sensors: at most ") + (unsigned)max_; return false; }
    *n = 0;
    for (JsonVariantConst v : a) {
      String pre = String("sensors: item ") + (unsigned)(*n + 1) + ": ";
      if (!v.is<JsonObjectConst>()) { err = pre + "an object"; return false; }
      SensCfg c;
      memset(&c, 0, sizeof c);
      const char* nm = v["name"] | "";
      if (!*nm || strlen(nm) >= gpio::NAME_LEN || !isCleanText(nm, gpio::NAME_LEN - 1)) { err = pre + "name: 1-32 characters"; return false; }
      copyStr(c.name, sizeof c.name, nm);
      if (!drv::parseRom(v["rom"] | "", c.rom)) { err = pre + "rom: 28-0000a1b2c3d4 or 16 hex digits with a valid CRC"; return false; }
      const char* id = v["id"] | "";
      if (*id) {
        if (!gpio::idOk(id)) { err = pre + "id: a-z, 0-9 and _, at most 16"; return false; }
        copyStr(c.id, sizeof c.id, id);
      } else {
        gpio::makeId(nm, c.id);
        for (int q = 2; q < 100; q++) {
          bool taken = false;
          for (size_t i = 0; i < *n; i++) taken = taken || !strcmp(out[i].id, c.id);
          if (!taken) break;
          char base[gpio::ID_LEN];
          gpio::makeId(nm, base);
          snprintf(c.id, sizeof c.id, "%.12s_%d", base, q);
        }
      }
      long b = 12;
      if (!v["resolution"].isNull() && (!jsonLong(v["resolution"], &b) || b < 9 || b > 12)) { err = pre + "resolution: 9 to 12 bits"; return false; }
      c.bits = (uint8_t)b;
      c.offset = 0;
      if (!v["offset"].isNull() && (!jsonFloat(v["offset"], &c.offset) || fabsf(c.offset) > 20)) { err = pre + "offset: -20 to 20"; return false; }
      for (size_t i = 0; i < *n; i++) {
        if (!strcmp(out[i].id, c.id)) { err = pre + "id: the same id twice"; return false; }
        if (!memcmp(out[i].rom, c.rom, 8)) { err = pre + "rom: " + out[i].name + " has it already"; return false; }
      }
      out[(*n)++] = c;
    }
    return true;
  }

  void loadCfg() {
    Preferences p;
    if (!p.begin(NVS, true)) return;
    CfgRec r;
    if (p.getBytesLength("cfg") == sizeof r && p.getBytes("cfg", &r, sizeof r) == sizeof r && r.ver == 1) {
      enabled_ = r.enabled == 1;
      pin_ = r.pin;
      intervalS_ = r.intervalS >= 5 && r.intervalS <= 3600 ? r.intervalS : 30;
    }
    p.end();
    char buf[96];
    if (enabled_ && (pin_ < 0 || pins::problem(pin_, false, MOD, buf, sizeof buf))) {
      LOGW(MOD, "not started: GPIO %d not usable", pin_);
      enabled_ = false;
    }
  }

  void saveCfg() {
    CfgRec r{1, (uint8_t)(enabled_ ? 1 : 0), pin_, intervalS_};
    Preferences p;
    if (!p.begin(NVS, false)) return;
    p.putBytes("cfg", &r, sizeof r);
    p.end();
  }

  size_t loadSens(SensCfg* out) const {
    Preferences p;
    if (!p.begin(NVS, true)) return 0;
    size_t n = 0;
    for (size_t i = 0; i < max_; i++) {
      char key[12];
      snprintf(key, sizeof key, "s%u", (unsigned)i);
      uint8_t buf[sizeof(SensCfg) + 2];
      if (p.getBytesLength(key) != sizeof buf || p.getBytes(key, buf, sizeof buf) != sizeof buf) continue;
      if (buf[0] != 1 || buf[1] != (uint8_t)sizeof(SensCfg)) continue;
      memcpy(&out[n], buf + 2, sizeof(SensCfg));
      out[n].id[gpio::ID_LEN - 1] = out[n].name[gpio::NAME_LEN - 1] = 0;
      if (gpio::idOk(out[n].id) && drv::crc8Maxim(out[n].rom, 8) == 0 && out[n].bits >= 9 && out[n].bits <= 12) n++;
    }
    p.end();
    return n;
  }

  bool saveSens(const SensCfg* list, size_t n, String& err) {
    Preferences p;
    if (!p.begin(NVS, false)) { err = "NVS open failed"; return false; }
    bool ok = true;
    for (size_t i = 0; i < 12; i++) {
      char key[12];
      snprintf(key, sizeof key, "s%u", (unsigned)i);
      if (i < n) {
        uint8_t buf[sizeof(SensCfg) + 2];
        buf[0] = 1;
        buf[1] = (uint8_t)sizeof(SensCfg);
        memcpy(buf + 2, &list[i], sizeof(SensCfg));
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
  void withSens(F fn) {
    if (enabled_) { fn(cfg_, n_); return; }
    SensCfg tmp[12];
    size_t n = loadSens(tmp);
    fn(tmp, n);
  }
};

OneWire& owMod() {   // (1.3.0, RAM) in PSRAM, made on first use (was a static in internal RAM)
  static OneWire* p = bigNew<OneWire>();
  return *p;
}

}  // namespace

Module* onewireModule() { return &owMod(); }

}  // namespace gw
