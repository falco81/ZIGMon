// ZIGMon ESP32 Gateway - (1.5.0) the `radiohist` submodule of the EFR32 radio: the radio's history (radiohist_logic.h).
//
// A point a minute for a day and an hour for 30 days: the EFR32's temperature, each Zigbee channel's noise and how busy
// it is, the band's floor, the BLE advertisements, Zigbee frames and extended advertisements a minute. Kept in memory
// since the gateway's start; the page draws it (heat maps of the channels, curves). For ZIGMon's own history (kept as
// long as ZIGMon keeps its sensors'), every 5 minutes:
//   radiohist.temperature   sensor, °C (the EFR32's die)
//   radiohist.band_floor    sensor, dBm (the band's quiet floor)
//   radiohist.ble_rate      sensor, advertisements a minute (the EFR32's)
//   radiohist.zigbee_rate   sensor, Zigbee frames a minute (when the Zigbee monitor or Green Power listen)
#include "mod_radiohist.h"

#if GW_WITH_EFR32

#include <Preferences.h>

#include "core_events.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "radio_sub.h"
#include "radiohist_logic.h"

namespace gw {
namespace {

const char* const MOD = "radiohist";
const char* const E_TEMP = "radiohist.temperature";
const char* const E_FLOOR = "radiohist.band_floor";
const char* const E_BLE = "radiohist.ble_rate";
const char* const E_ZB = "radiohist.zigbee_rate";
const uint32_t SAMPLE_MS = 2000;
const uint32_t EMIT_MS = 300000;
const size_t MAX_OUT = 240;

class Radiohist : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Radio history"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "history"; }
  const char* parent() const override { return "efr32radio"; }
  const char* description() const override {
    return "A day by the minute and a month by the hour: the EFR32's temperature, every Zigbee channel's noise and load, "
           "BLE and Zigbee traffic; sensors for ZIGMon's graphs.";
  }

  void begin() override { efr32radioAddUser(&Radiohist::needs); }
  bool start() override {
    if (!h()) return false;
    h()->reset();
    lastSweeps_ = 0;
    efr32radioRefresh();
    return true;
  }
  bool stop() override {
    efr32radioRefresh();
    return true;
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    // (1.5.5) only while it is on: a module switched off says nothing of the radio
    if (enabled()) radiosub::logWhy(MOD, efr::CAP_ENERGY, why_);
    else why_ = nullptr;
    if (now - tickAt_ < SAMPLE_MS) return;
    tickAt_ = now;
    if (*radiosub::whyText(0)) return;
    int8_t noise[16], floor;
    uint8_t busy[16];
    uint32_t sweeps;
    efr32::quietFloor(&floor, &sweeps);
    efr32::zigbeeNoise(noise);
    efr32::zigbeeBusy(busy);
    efr32::Status es = efr32::status();
    Guard g;
    if (!enabled() || !h()) return;
    radiohist::Sample x;
    x.s = nowS();
    x.temp = es.haveInfo && es.info.tempC10 != 0x7FFF ? es.info.tempC10 : radiohist::NO_TEMP;
    bool fresh = sweeps != lastSweeps_;   // a sweep since: the band's values; else only the rest
    lastSweeps_ = sweeps;
    for (int i = 0; i < 16; i++) {
      x.noise[i] = fresh && noise[i] > -110 ? noise[i] : radiohist::NONE;
      x.busy[i] = fresh && busy[i] != 255 ? busy[i] : radiohist::NO_BUSY;
    }
    x.floor = fresh && sweeps && floor > -110 ? floor : radiohist::NONE;
    x.ble = es.advs;
    x.zb = es.zbFrames;
    x.ext = es.extAdvs;
    h()->add(x);
    last_ = x;
    have_ = true;
    if (now - emitAt_ >= EMIT_MS) {
      emitAt_ = now;
      events::emitEntity(E_TEMP, "state");
      events::emitEntity(E_FLOOR, "state");
      events::emitEntity(E_BLE, "state");
      events::emitEntity(E_ZB, "state");
    }
  }

  void describe(JsonArray out) override {
    JsonObject t = radiosub::entity(out, E_TEMP, MOD, "sensor", "EFR32 temperature");
    t["unit"] = "\xC2\xB0" "C";
    t["device_class"] = "temperature";
    JsonObject f = radiosub::entity(out, E_FLOOR, MOD, "sensor", "2.4 GHz band floor");
    f["unit"] = "dBm";
    f["device_class"] = "signal_strength";
    JsonObject b = radiosub::entity(out, E_BLE, MOD, "sensor", "BLE advertisements");
    b["unit"] = "/min";
    JsonObject z = radiosub::entity(out, E_ZB, MOD, "sensor", "Zigbee frames");
    z["unit"] = "/min";
  }
  void state(JsonObject out) override {
    const char* ids[] = {E_TEMP, E_FLOOR, E_BLE, E_ZB};
    for (const char* id : ids) fill(id, out[id].to<JsonObject>());
  }
  bool stateOf(const char* eid, JsonObject out) override {
    if (strcmp(eid, E_TEMP) && strcmp(eid, E_FLOOR) && strcmp(eid, E_BLE) && strcmp(eid, E_ZB)) return false;
    fill(eid, out);
    return true;
  }
  CommandResult command(const char*, const char*, JsonObjectConst) override { return CommandResult::fail(400, "it only records"); }

  void overview(JsonObject out) override {
    const char* why = radiosub::whyText(0);
    char t[120];
    if (*why) { snprintf(t, sizeof t, "Waiting: %s", why); out["level"] = "warn"; }
    else if (!h() || !h()->minutes()) { snprintf(t, sizeof t, "Recording: the first minute comes"); out["level"] = "ok"; }
    else {
      uint32_t span = nowS() - h()->oldest();
      snprintf(t, sizeof t, "Recording for %lu h %02lu min", (unsigned long)(span / 3600), (unsigned long)(span / 60 % 60));
      out["level"] = "ok";
    }
    out["text"] = t;
  }

  void settingsSchema(JsonObject s) override { s["settings"].to<JsonArray>(); }
  void settingsGet(JsonObject) override {}
  bool settingsSet(JsonObjectConst, String&) override { return true; }

  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "series")) return series(in, out, err);
    if (post && !strcmp(nm, "clear")) { if (h()) h()->reset(); return 200; }
    err = "unknown call";
    return 404;
  }

  static void needs(RadioNeeds& n);

 private:
  uint32_t tickAt_ = 0, emitAt_ = 0, lastSweeps_ = 0;
  const char* why_ = nullptr;   // (1.5.1) what the log said last about the radio
  radiohist::Sample last_;
  bool have_ = false;

  static radiohist::History* h() {
    static radiohist::History* p = bigNew<radiohist::History>();
    return p;
  }
  static radiohist::Point* buf() {
    static radiohist::Point* p = (radiohist::Point*)bigAlloc(MAX_OUT * sizeof(radiohist::Point));
    return p;
  }
  static uint32_t nowS() { uint32_t u = nowUnix(); return clockSet() ? u : monoS(); }

  void fill(const char* eid, JsonObject st) {
    bool ok = have_ && !*radiosub::whyText(0);
    st["available"] = true;   // (1.5.5) a listener, not a device: waiting (the radio busy, searching, another submodule) is no value, never offline
    st["busy"] = false;
    st["attrs"].to<JsonObject>();
    st["last"] = nullptr;
    if (!ok) { st["value"] = nullptr; return; }
    if (!strcmp(eid, E_TEMP)) {
      if (last_.temp != radiohist::NO_TEMP) st["value"] = last_.temp / 10.0f;
      else st["value"] = nullptr;
      return;
    }
    if (!strcmp(eid, E_FLOOR)) {
      int8_t f;
      uint32_t sw;
      if (efr32::quietFloor(&f, &sw) && f > -110) st["value"] = f;
      else st["value"] = nullptr;
      return;
    }
    // the rates: the last full minute's
    radiohist::Point* b = buf();
    size_t n = b ? h()->read(nowS() - 180, nowS(), b, MAX_OUT) : 0;
    if (!n) { st["value"] = nullptr; return; }
    const radiohist::Point& p = b[n - 1];
    st["value"] = !strcmp(eid, E_BLE) ? p.ble : p.zb;
  }

  int series(JsonObjectConst in, JsonObject out, String& err) {
    if (!h() || !buf()) { err = "no memory"; return 503; }
    const char* r = in["range"] | "1h";
    uint32_t span = !strcmp(r, "6h") ? 6 * 3600 : !strcmp(r, "24h") ? 86400 : !strcmp(r, "7d") ? 7 * 86400 : !strcmp(r, "30d") ? 30 * 86400 : 3600;
    uint32_t to = nowS(), from = to - span;
    size_t n = h()->read(from, to, buf(), MAX_OUT);
    out["why"] = radiosub::whyText(0);
    out["from"] = from;
    out["to"] = to;
    out["oldest"] = h()->oldest();
    JsonArray pts = out["points"].to<JsonArray>();
    for (size_t i = 0; i < n; i++) {
      const radiohist::Point& p = buf()[i];
      JsonArray a = pts.add<JsonArray>();
      a.add(p.s);
      if (p.temp == radiohist::NO_TEMP) a.add(nullptr); else a.add(p.temp);
      if (p.floor == radiohist::NONE) a.add(nullptr); else a.add(p.floor);
      a.add(p.ble);
      a.add(p.zb);
      a.add(p.ext);
      char nh[33], bh[33];   // the 16 channels: noise + 128 and busy %, two hex digits each (ff: none)
      for (int k = 0; k < 16; k++) {
        snprintf(nh + 2 * k, 3, "%02x", p.noise[k] == radiohist::NONE ? 0xFF : (uint8_t)(p.noise[k] + 128));
        snprintf(bh + 2 * k, 3, "%02x", p.busy[k] == radiohist::NO_BUSY ? 0xFF : p.busy[k]);
      }
      a.add(nh);
      a.add(bh);
    }
    return 200;
  }
};

Radiohist& radiohistMod() {
  static Radiohist* m = bigStatic<Radiohist>();
  return *m;
}

void Radiohist::needs(RadioNeeds& n) {
  if (!radiohistMod().enabled()) return;
  n.spectrum = true;
  if (!n.busyDbm) n.busyDbm = -85;
}

}  // namespace

Module* radiohistModule() { return &radiohistMod(); }

}  // namespace gw
#endif
