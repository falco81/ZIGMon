// ZIGMon ESP32 Gateway - (1.5.0) the `rfguard` submodule of the EFR32 radio: the Interference guard (rfguard_logic.h).
//
// It keeps the EFR32's spectrum sweeps running (with each bin's busy share: ZIGMon radio 1.1.0) and watches the Zigbee
// channel your network uses - the Zigbee monitor's when it runs, else the one set. Entities:
//   rfguard.interference  binary_sensor (problem): the channel louder than its baseline, or busy, for a while
//   rfguard.jamming       binary_sensor (safety): the whole band's quiet floor raised at once
//   rfguard.noise         sensor, dBm: the watched channel; attrs baseline, best_channel, gain (dB)
//   rfguard.busy          sensor, %: how busy the watched channel is
// Each alarm that comes or goes is an event too ({"kind": "interference" | "jamming", "on": true}).
#include "mod_rfguard.h"

#if GW_WITH_EFR32

#include <Preferences.h>

#include "core_events.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "mod_zbmon.h"
#include "radio_sub.h"
#include "rfguard_logic.h"

namespace gw {
namespace {

const char* const MOD = "rfguard";
const char* const NVS = "m_rfguard";
const char* const E_INTF = "rfguard.interference";
const char* const E_JAM = "rfguard.jamming";
const char* const E_NOISE = "rfguard.noise";
const char* const E_BUSY = "rfguard.busy";
const size_t LOG_N = 24;

struct Set {
  uint8_t ver = 1;
  uint8_t channel = 0;        // 0: the Zigbee monitor's (else 15)
  uint8_t riseDb = 10, busyPct = 40;
  uint16_t holdS = 30;
  bool jam = true;
  uint8_t jamDb = 15;
  int8_t busyDbm = -85;
  bool events = true;
};
struct LogRow {
  uint32_t s;
  uint8_t ev;
  int8_t noise, base;
  uint8_t busy, ch;
};

class Rfguard : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Interference guard"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "shield"; }
  const char* parent() const override { return "efr32radio"; }
  const char* description() const override {
    return "Watches your Zigbee channel for interference and the whole band for jamming, says which channel is quieter, "
           "and tells ZIGMon when either starts or ends.";
  }

  void begin() override {
    Preferences p;
    if (p.begin(NVS, true)) {
      Set s;
      if (p.getBytesLength("set") == sizeof s && p.getBytes("set", &s, sizeof s) == sizeof s && s.ver == 1) set_ = s;
      p.end();
    }
    efr32radioAddUser(&Rfguard::needs);
  }
  bool start() override {
    g().reset();
    apply();
    lastSweeps_ = 0;
    nLog_ = 0;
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
    if (enabled()) radiosub::logWhy(MOD, efr::CAP_OCCUPANCY, why_);
    else why_ = nullptr;
    if (now - tickAt_ < 500) return;
    tickAt_ = now;
    int8_t floor;
    uint32_t sweeps;
    if (!efr32::quietFloor(&floor, &sweeps) || sweeps == lastSweeps_) return;
    int8_t noise[16];
    uint8_t busy[16];
    efr32::zigbeeNoise(noise);
    efr32::zigbeeBusy(busy);
    Guard gl;
    if (!enabled()) return;
    lastSweeps_ = sweeps;
    apply();
    rfguard::Sweep w;
    w.s = nowS();
    for (int i = 0; i < 16; i++) {
      w.noise[i] = noise[i] <= -110 ? rfguard::NONE : noise[i];   // Spectrum::FLOOR: not measured
      w.busy[i] = busy[i] == 255 ? rfguard::NO_BUSY : busy[i];
    }
    w.floor = floor <= -110 ? rfguard::NONE : floor;
    rfguard::Event ev = g().add(w);
    if (ev != rfguard::E_NONE) said(ev, w.s);
    if (now - stateAt_ >= 30000) {
      stateAt_ = now;
      events::emitEntity(E_NOISE, "state");
      events::emitEntity(E_BUSY, "state");
    }
  }

  void describe(JsonArray out) override {
    JsonObject i = radiosub::entity(out, E_INTF, MOD, "binary_sensor", "Zigbee channel interference");
    i["device_class"] = "problem";
    JsonObject j = radiosub::entity(out, E_JAM, MOD, "binary_sensor", "2.4 GHz jamming");
    j["device_class"] = "safety";
    JsonObject n = radiosub::entity(out, E_NOISE, MOD, "sensor", "Zigbee channel noise");
    n["unit"] = "dBm";
    n["device_class"] = "signal_strength";
    JsonArray na = n["attrs"].to<JsonArray>();
    radiosub::attr(na, "channel", "Channel", "number");
    radiosub::attr(na, "baseline", "Baseline", "number", "dBm");
    radiosub::attr(na, "best_channel", "Quietest channel", "number");
    radiosub::attr(na, "gain", "Quieter by", "number", "dB");
    JsonObject b = radiosub::entity(out, E_BUSY, MOD, "sensor", "Zigbee channel busy");
    b["unit"] = "%";
  }
  void state(JsonObject out) override {
    fill(E_INTF, out[E_INTF].to<JsonObject>());
    fill(E_JAM, out[E_JAM].to<JsonObject>());
    fill(E_NOISE, out[E_NOISE].to<JsonObject>());
    fill(E_BUSY, out[E_BUSY].to<JsonObject>());
  }
  bool stateOf(const char* eid, JsonObject out) override {
    if (strcmp(eid, E_INTF) && strcmp(eid, E_JAM) && strcmp(eid, E_NOISE) && strcmp(eid, E_BUSY)) return false;
    fill(eid, out);
    return true;
  }
  CommandResult command(const char*, const char*, JsonObjectConst) override {
    return CommandResult::fail(400, "the Interference guard only listens");
  }

  void overview(JsonObject out) override {
    const char* why = radiosub::whyText(efr::CAP_OCCUPANCY);
    char t[120];
    if (*why) { snprintf(t, sizeof t, "Waiting: %s", why); out["level"] = "warn"; }
    else if (!g().sweeps()) { snprintf(t, sizeof t, "Waiting for the first sweep"); out["level"] = "info"; }
    else if (g().jamming()) { snprintf(t, sizeof t, "Jamming: the whole band is %d dB up", g().floor() - g().floorBaseline()); out["level"] = "crit"; }
    else if (g().interference()) { snprintf(t, sizeof t, "Interference on channel %u: %d dBm", (unsigned)ch(), g().noise()); out["level"] = "warn"; }
    else {
      int gain = 0;
      uint8_t b = g().best(&gain);
      snprintf(t, sizeof t, "Channel %u quiet: %d dBm%s", (unsigned)ch(), g().noise(), b && b != ch() && gain >= 3 ? ", another is quieter" : "");
      out["level"] = "ok";
    }
    out["text"] = t;
  }

  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    JsonObject c = irrf::fieldOut(f, "channel", "Zigbee channel watched", "select", "The Zigbee monitor's channel when it runs, or the one set here.");
    JsonArray co = c["options"].to<JsonArray>();
    irrf::optionOut(co, "0", "The Zigbee monitor's (else 15)");
    for (uint8_t k = 11; k <= 26; k++) {
      char v[4];
      snprintf(v, sizeof v, "%u", k);
      irrf::optionOut(co, v, v);
    }
    radiosub::numField(f, "rise_db", "Interference: louder by", "Above the channel's own baseline (it follows the band slowly, only while quiet).", 3, 40, "dB");
    radiosub::numField(f, "busy_pct", "... or busy", "Or the channel busy this share of the time (frames of others, a video sender).", 5, 100, "%");
    radiosub::numField(f, "hold_s", "For at least", "Before it is said - and as long quiet before it is over.", 5, 600, "s");
    irrf::fieldOut(f, "jam", "Watch for jamming", "bool", "The band's quiet floor raised everywhere at once: nothing ordinary does that.");
    radiosub::numField(f, "jam_db", "Jamming: floor up by", nullptr, 6, 40, "dB");
    radiosub::numField(f, "busy_dbm", "Busy from", "A sample this loud or louder counts as the channel being busy.", -100, -40, "dBm");
    irrf::fieldOut(f, "events", "Alarms to ZIGMon", "bool", "Each alarm that starts or ends is an event for ZIGMon's rules and notifications.");
  }
  void settingsGet(JsonObject v) override {
    v["channel"] = String(set_.channel);
    v["rise_db"] = set_.riseDb;
    v["busy_pct"] = set_.busyPct;
    v["hold_s"] = set_.holdS;
    v["jam"] = set_.jam;
    v["jam_db"] = set_.jamDb;
    v["busy_dbm"] = set_.busyDbm;
    v["events"] = set_.events;
  }
  bool settingsSet(JsonObjectConst in, String& err) override {
    Set s = set_;
    long x = 0;
    if (!in["channel"].isNull()) {
      if (!irrf::jsonLong(in["channel"], &x) || (x && (x < 11 || x > 26))) { err = "channel: 0 or 11 to 26"; return false; }
      s.channel = (uint8_t)x;
    }
    if (radiosub::readLong(in, "rise_db", 3, 40, &x, err)) s.riseDb = (uint8_t)x; else if (err.length()) return false;
    if (radiosub::readLong(in, "busy_pct", 5, 100, &x, err)) s.busyPct = (uint8_t)x; else if (err.length()) return false;
    if (radiosub::readLong(in, "hold_s", 5, 600, &x, err)) s.holdS = (uint16_t)x; else if (err.length()) return false;
    if (radiosub::readLong(in, "jam_db", 6, 40, &x, err)) s.jamDb = (uint8_t)x; else if (err.length()) return false;
    if (radiosub::readLong(in, "busy_dbm", -100, -40, &x, err)) s.busyDbm = (int8_t)x; else if (err.length()) return false;
    radiosub::readBool(in, "jam", &s.jam, err);
    radiosub::readBool(in, "events", &s.events, err);
    if (err.length()) return false;
    bool chg = s.channel != set_.channel || s.busyDbm != set_.busyDbm;
    set_ = s;
    Preferences p;
    if (p.begin(NVS, false)) {
      p.putBytes("set", &set_, sizeof set_);
      p.end();
    }
    if (chg) g().reset();
    apply();
    efr32radioRefresh();
    return true;
  }

  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "status")) { statusJson(out); return 200; }
    if (!post) { err = "POST"; return 405; }
    if (!strcmp(nm, "reset")) {   // the baselines learn again (after the network moved channel)
      g().reset();
      apply();
      nLog_ = 0;
      return 200;
    }
    err = "unknown call";
    return 404;
  }

  static void needs(RadioNeeds& n);

 private:
  Set set_;
  uint32_t tickAt_ = 0, stateAt_ = 0, lastSweeps_ = 0;
  const char* why_ = nullptr;   // (1.5.1) what the log said last about the radio
  LogRow log_[LOG_N];
  size_t nLog_ = 0;

  static rfguard::Guard& g() {
    static rfguard::Guard* p = bigNew<rfguard::Guard>();
    return *p;
  }
  static uint32_t nowS() { uint32_t u = nowUnix(); return clockSet() ? u : monoS(); }
  uint8_t ch() const {
    if (set_.channel) return set_.channel;
    uint8_t z = zbmonChannel();
    return z ? z : 15;
  }
  void apply() {
    rfguard::Cfg& c = g().cfg();
    if (c.channel != ch()) g().reset();
    c.channel = ch();
    c.riseDb = set_.riseDb;
    c.busyPct = set_.busyPct;
    c.holdS = set_.holdS;
    c.jamDb = set_.jam ? set_.jamDb : 127;
  }
  void said(rfguard::Event ev, uint32_t s) {
    LogRow& r = log_[nLog_ < LOG_N ? nLog_++ : (memmove(log_, log_ + 1, sizeof(LogRow) * (LOG_N - 1)), LOG_N - 1)];
    r.s = s;
    r.ev = ev;
    r.noise = g().noise();
    r.base = g().baseline();
    r.busy = g().busy();
    r.ch = ch();
    bool jam = ev == rfguard::E_JAM_ON || ev == rfguard::E_JAM_OFF;
    bool on = ev == rfguard::E_JAM_ON || ev == rfguard::E_INTERFERENCE_ON;
    LOGI(MOD, "%s %s (channel %u: %d dBm, baseline %d)", jam ? "jamming" : "interference", on ? "began" : "ended", ch(), g().noise(), g().baseline());
    events::emitEntity(jam ? E_JAM : E_INTF, "state");
    if (set_.events) {
      char extra[44];
      snprintf(extra, sizeof extra, "{\"kind\":\"%s\",\"on\":%s}", jam ? "jamming" : "interference", on ? "true" : "false");
      events::emitEntityWith(jam ? E_JAM : E_INTF, "alarm", extra);
    }
  }
  void fill(const char* eid, JsonObject st) {
    bool ok = !*radiosub::whyText(efr::CAP_OCCUPANCY) && g().sweeps();
    st["available"] = true;   // (1.5.5) a listener, not a device: waiting (the radio busy, searching, another submodule) is no value, never offline
    st["busy"] = false;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (!strcmp(eid, E_INTF)) st["value"] = g().interference();
    else if (!strcmp(eid, E_JAM)) st["value"] = g().jamming();
    else if (!strcmp(eid, E_NOISE)) {
      if (ok && g().noise() != rfguard::NONE) st["value"] = g().noise();
      else st["value"] = nullptr;
      a["channel"] = ch();
      if (g().baseline() != rfguard::NONE) a["baseline"] = g().baseline();
      else a["baseline"] = nullptr;
      int gain = 0;
      uint8_t b = g().best(&gain);
      if (b) { a["best_channel"] = b; a["gain"] = gain; }
      else { a["best_channel"] = nullptr; a["gain"] = nullptr; }
    } else {
      if (ok && g().busy() != rfguard::NO_BUSY) st["value"] = g().busy();
      else st["value"] = nullptr;
    }
    st["last"] = nullptr;
  }
  void statusJson(JsonObject o) {
    o["why"] = radiosub::whyText(efr::CAP_OCCUPANCY);
    o["channel"] = ch();
    o["channel_from"] = set_.channel ? "set" : zbmonChannel() ? "zbmon" : "default";
    o["sweeps"] = g().sweeps();
    o["interference"] = g().interference();
    o["jamming"] = g().jamming();
    o["since"] = g().since();
    o["now"] = nowS();
    auto num = [](JsonObject x, const char* k, int v, int none) { if (v == none) x[k] = nullptr; else x[k] = v; };
    num(o, "noise", g().noise(), rfguard::NONE);
    num(o, "baseline", g().baseline(), rfguard::NONE);
    num(o, "busy", g().busy(), rfguard::NO_BUSY);
    num(o, "floor", g().floor(), rfguard::NONE);
    num(o, "floor_baseline", g().floorBaseline(), rfguard::NONE);
    o["rise_db"] = set_.riseDb;
    o["busy_pct"] = set_.busyPct;
    o["jam_db"] = set_.jam ? set_.jamDb : 0;
    int gain = 0;
    uint8_t b = g().best(&gain);
    if (b) { o["best"] = b; o["gain"] = gain; }
    JsonArray chs = o["channels"].to<JsonArray>();
    for (uint8_t k = 11; k <= 26; k++) {
      JsonObject x = chs.add<JsonObject>();
      x["ch"] = k;
      num(x, "noise", g().chanAvg(k), rfguard::NONE);
      num(x, "busy", g().chanBusy(k), rfguard::NO_BUSY);
    }
    JsonArray pts = o["points"].to<JsonArray>();
    for (size_t i = 0; i < g().points(); i++) {
      const rfguard::Point& p = g().point(i);
      JsonArray r = pts.add<JsonArray>();
      r.add(p.s);
      r.add(p.noise);
      r.add(p.noiseMax);
      if (p.busy == rfguard::NO_BUSY) r.add(nullptr); else r.add(p.busy);
      if (p.floor == rfguard::NONE) r.add(nullptr); else r.add(p.floor);
      r.add(p.base);
      r.add(p.state);
    }
    JsonArray lg = o["log"].to<JsonArray>();
    for (size_t i = nLog_; i-- > 0;) {
      const LogRow& r = log_[i];
      JsonObject x = lg.add<JsonObject>();
      x["at"] = r.s;
      x["kind"] = r.ev == rfguard::E_JAM_ON || r.ev == rfguard::E_JAM_OFF ? "jamming" : "interference";
      x["on"] = r.ev == rfguard::E_JAM_ON || r.ev == rfguard::E_INTERFERENCE_ON;
      x["noise"] = r.noise;
      x["baseline"] = r.base;
      x["channel"] = r.ch;
    }
  }
};

Rfguard& rfguardMod() {
  static Rfguard* m = bigStatic<Rfguard>();
  return *m;
}

void Rfguard::needs(RadioNeeds& n) {
  Rfguard& r = rfguardMod();
  if (!r.enabled()) return;
  n.spectrum = true;
  if (!n.busyDbm || r.set_.busyDbm < n.busyDbm) n.busyDbm = r.set_.busyDbm;
}

}  // namespace

Module* rfguardModule() { return &rfguardMod(); }

}  // namespace gw
#endif
