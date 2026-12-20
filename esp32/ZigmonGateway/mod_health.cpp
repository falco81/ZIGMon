// ZIGMon ESP32 Gateway - the `health` module (see mod_health.h).
//
//   health.temperature   sensor, °C: the chip's own temperature sensor (the ESP32-S3's and C3's, read with
//                        the core's temperatureRead()); the classic ESP32 has none: unavailable there. It is
//                        the die's temperature, some 10-20 °C above the air around a closed case.
//   health.diag          sensor (with "Diagnostics" on): value the free internal RAM in KB; attrs uptime (s),
//                        heap_free / heap_min (bytes, internal), psram_free (bytes), rssi (dBm, while Wi-Fi
//                        carries the gateway) or link_mbps (while Ethernet does), net ("eth" | "wifi")
//   health.battery       (1.7.0) sensor, %: a board that measures its battery (the Waveshare ESP32-C5-WIFI6-KIT,
//                        GPIO 6): value the charge estimated from the voltage; attrs voltage (V), percent;
//                        unavailable while it reads as no battery
// Read every 30 s; an event when the temperature moved 0.5 °C, and for health.diag every 5 minutes.
#include "mod_health.h"

#include <Preferences.h>
#include <math.h>

#include "core_mem.h"
#include "core_eth.h"
#include "core_events.h"
#include "core_log.h"
#include "core_memdiag.h"
#include "core_net.h"
#include "core_sys.h"
#include "core_board.h"

#if defined(ESP_PLATFORM)
#  include "soc/soc_caps.h"
#endif
#if defined(SOC_TEMP_SENSOR_SUPPORTED) && SOC_TEMP_SENSOR_SUPPORTED
#  define GW_CHIP_TEMP 1
#else
#  define GW_CHIP_TEMP 0
#endif

namespace gw {
namespace {

const char* const MOD = "health";
const char* const E_TEMP = "health.temperature";
const char* const E_DIAG = "health.diag";
const char* const E_BATT = "health.battery";
const uint32_t READ_MS = 30000;
const uint32_t DIAG_EVENT_MS = 300000;

class Health : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Gateway health"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "thermo"; }
  const char* description() const override {
    return "The chip's temperature, and with Diagnostics on uptime, free memory, Wi-Fi signal or Ethernet speed: sensors ZIGMon graphs.";
  }

  void begin() override {
    Preferences p;
    if (p.begin("m_health", true)) {
      diag_ = p.getBool("diag", false);
      p.end();
    }
  }
  bool start() override {
    haveTemp_ = false;
    battRead_ = false;
    lastRead_ = 0;
    lastDiag_ = 0;
    return true;
  }
  bool stop() override { return true; }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    if (lastRead_ && now - lastRead_ < READ_MS) return;
    lastRead_ = now ? now : 1;
    float t = readTemp();
    Guard g;
    if (!enabled()) return;
    if (!isnan(t)) {
      bool changed = !haveTemp_ || fabsf(t - sentTemp_) >= 0.5f;
      temp_ = t;
      haveTemp_ = true;
      if (changed) {
        sentTemp_ = t;
        events::emitEntity(E_TEMP, "state");
      }
    }
    if (board::hasBattery(board::current())) {
      uint32_t mv = readBatteryMv();
      bool changed = (mv == 0) != (battMv_ == 0) || (mv > battSent_ ? mv - battSent_ : battSent_ - mv) >= 50;
      battMv_ = mv;
      if (changed || !battRead_) {
        battRead_ = true;
        battSent_ = mv;
        events::emitEntity(E_BATT, "state");
      }
    }
    if (diag_ && (!lastDiag_ || now - lastDiag_ >= DIAG_EVENT_MS)) {
      lastDiag_ = now ? now : 1;
      events::emitEntity(E_DIAG, "state");
    }
  }

  void describe(JsonArray out) override {
    JsonObject e = out.add<JsonObject>();
    e["id"] = E_TEMP;
    e["module"] = MOD;
    e["type"] = "sensor";
    e["name"] = "Gateway chip temperature";
    e["unit"] = "\xC2\xB0" "C";
    e["device_class"] = "temperature";
    e["actions"].to<JsonArray>();
    JsonArray a = e["attrs"].to<JsonArray>();
    attr(a, "temperature", "Temperature", "\xC2\xB0" "C");
    e["confirm"].to<JsonArray>();
    if (board::hasBattery(board::current())) {
      JsonObject b = out.add<JsonObject>();
      b["id"] = E_BATT;
      b["module"] = MOD;
      b["type"] = "sensor";
      b["name"] = "Gateway battery";
      b["unit"] = "%";
      b["device_class"] = "battery";
      b["actions"].to<JsonArray>();
      JsonArray ba = b["attrs"].to<JsonArray>();
      attr(ba, "voltage", "Voltage", "V");
      attr(ba, "percent", "Charge", "%");
      b["confirm"].to<JsonArray>();
    }
    if (!diag_) return;
    JsonObject d = out.add<JsonObject>();
    d["id"] = E_DIAG;
    d["module"] = MOD;
    d["type"] = "sensor";
    d["name"] = "Gateway diagnostics";
    d["unit"] = "KB";
    d["diagnostic"] = true;
    d["actions"].to<JsonArray>();
    JsonArray at = d["attrs"].to<JsonArray>();
    attr(at, "uptime", "Uptime", "s");
    attr(at, "heap_free", "Free internal RAM", "B");
    attr(at, "heap_min", "Least free internal RAM", "B");
    attr(at, "psram_free", "Free PSRAM", "B");
    attr(at, "rssi", "Wi-Fi signal", "dBm");
    attr(at, "link_mbps", "Ethernet speed", "Mbit/s");
    d["confirm"].to<JsonArray>();
  }

  void state(JsonObject out) override {
    fillTemp(out[E_TEMP].to<JsonObject>());
    if (diag_) fillDiag(out[E_DIAG].to<JsonObject>());
    if (board::hasBattery(board::current())) fillBatt(out[E_BATT].to<JsonObject>());
  }
  bool stateOf(const char* eid, JsonObject out) override {
    if (strcmp(eid, E_TEMP) == 0) { fillTemp(out); return true; }
    if (diag_ && strcmp(eid, E_DIAG) == 0) { fillDiag(out); return true; }
    if (board::hasBattery(board::current()) && strcmp(eid, E_BATT) == 0) { fillBatt(out); return true; }
    return false;
  }
  CommandResult command(const char* eid, const char*, JsonObjectConst) override {
    if (strcmp(eid, E_TEMP) != 0 && strcmp(eid, E_DIAG) != 0 && strcmp(eid, E_BATT) != 0) return CommandResult::fail(404, "unknown entity");
    return CommandResult::fail(400, "a sensor has no actions");
  }
  void overview(JsonObject out) override {
    char t[64];
    if (haveTemp_) snprintf(t, sizeof t, "Chip %.1f \xC2\xB0" "C%s", (double)temp_, diag_ ? ", diagnostics on" : "");
    else snprintf(t, sizeof t, GW_CHIP_TEMP ? "Chip temperature: not read yet" : "This chip has no temperature sensor");
    out["text"] = t;
    out["level"] = haveTemp_ && temp_ > 85 ? "warn" : "ok";
    if (haveTemp_) out["temperature"] = roundf(temp_ * 10) / 10;
    if (board::hasBattery(board::current()) && battMv_) {
      size_t n = strlen(t);
      snprintf(t + n, sizeof t - n, ", battery %u %%", (unsigned)board::batteryPercent(battMv_));
      out["text"] = t;
      out["battery"] = board::batteryPercent(battMv_);
      if (board::batteryPercent(battMv_) <= 10 && strcmp(out["level"] | "ok", "ok") == 0) out["level"] = "warn";
    }
  }

  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    JsonObject d = f.add<JsonObject>();
    d["key"] = "diagnostics"; d["label"] = "Diagnostics"; d["type"] = "bool";
    d["help"] = "A second sensor for ZIGMon: uptime, free memory, the Wi-Fi signal or the Ethernet speed (every 5 minutes).";
    s["chip_temp"] = GW_CHIP_TEMP == 1;
    s["battery"] = board::hasBattery(board::current());   // (1.7.0)
  }
  void settingsGet(JsonObject v) override { v["diagnostics"] = diag_; }
  bool settingsSet(JsonObjectConst in, String& err) override {
    JsonVariantConst v = in["diagnostics"];
    if (v.isNull()) return true;
    if (!v.is<bool>()) { err = "diagnostics: true or false"; return false; }
    bool on = v.as<bool>();
    if (on == diag_) return true;
    diag_ = on;
    Preferences p;
    if (p.begin("m_health", false)) {
      p.putBool("diag", on);
      p.end();
    }
    if (enabled()) events::emitEntity(E_DIAG, on ? "added" : "removed");
    lastDiag_ = 0;
    return true;
  }

 private:
  bool diag_ = false;
  bool haveTemp_ = false;
  float temp_ = 0, sentTemp_ = 0;
  uint32_t lastRead_ = 0, lastDiag_ = 0;
  uint32_t battMv_ = 0, battSent_ = 0;   // (1.7.0) 0: no battery read
  bool battRead_ = false;

  static uint32_t readBatteryMv() {
    const board::Profile& p = board::current();
    uint32_t sum = 0;
    for (int i = 0; i < 8; i++) sum += (uint32_t)analogReadMilliVolts((uint8_t)p.batteryAdc);
    return board::batteryMv(p, sum / 8);
  }
  void fillBatt(JsonObject st) {
    st["available"] = battMv_ != 0;
    st["busy"] = false;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (battMv_) {
      uint8_t pc = board::batteryPercent(battMv_);
      st["value"] = pc;
      a["percent"] = pc;
      a["voltage"] = roundf((float)battMv_ / 10.0f) / 100.0f;
    } else {
      st["value"] = nullptr;
      a["percent"] = nullptr;
      a["voltage"] = nullptr;
    }
    st["last"] = nullptr;
  }

  static float readTemp() {
#if GW_CHIP_TEMP
    float t = temperatureRead();
    if (isnan(t) || t < -40 || t > 125) return NAN;
    return t;
#else
    return NAN;
#endif
  }
  static void attr(JsonArray a, const char* key, const char* label, const char* unit) {
    JsonObject o = a.add<JsonObject>();
    o["key"] = key;
    o["label"] = label;
    o["type"] = "number";
    o["unit"] = unit;
  }
  void fillTemp(JsonObject st) {
    st["available"] = haveTemp_;
    st["busy"] = false;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (haveTemp_) {
      float r = roundf(temp_ * 10) / 10;
      st["value"] = r;
      a["temperature"] = r;
    } else {
      st["value"] = nullptr;
      a["temperature"] = nullptr;
    }
    st["last"] = nullptr;
  }
  void fillDiag(JsonObject st) {
    mem::Stats m = mem::stats();
    st["available"] = true;
    st["busy"] = false;
    st["value"] = (uint32_t)(m.intFree / 1024);
    JsonObject a = st["attrs"].to<JsonObject>();
    a["uptime"] = monoS();
    a["heap_free"] = (uint32_t)m.intFree;
    a["heap_min"] = (uint32_t)m.intMin;
    a["psram_free"] = (uint32_t)m.psramFree;
    const bool e = strcmp(net::activeName(), "eth") == 0;
    a["net"] = net::activeName();
    if (!e && net::wifiConnected()) a["rssi"] = net::rssi();
    else a["rssi"] = nullptr;
    if (e) a["link_mbps"] = eth::linkMbps();
    else a["link_mbps"] = nullptr;
    st["last"] = nullptr;
  }
};

}  // namespace

Module* healthModule() {
  return bigStatic<Health>();   // (1.3.0, RAM) in PSRAM, not in internal .bss
}

}  // namespace gw
