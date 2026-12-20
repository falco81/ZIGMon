// ZIGMon ESP32 Gateway - (1.5.0) the `zbmon` submodule of the EFR32 radio: the Zigbee monitor.
//
// The EFR32 listens on the Zigbee channel (ZIGMon radio 1.1.0, ZR_ZB_RX: promiscuous, never acknowledging, never
// sending); zbmon_logic.h reads what it hears. Its channel is set, or found ("auto": each channel listened on in turn,
// the one with a coordinator's network kept). Entities for ZIGMon:
//   zbmon.devices     sensor: the devices of our network heard within the hour; attrs total, known, unknown, routers,
//                     end_devices, pan, channel
//   zbmon.traffic     sensor, frames/min; attrs airtime (%), fcs_bad (%), retries (%), acked (%)
//   zbmon.permit_join binary_sensor: our network allows joining now
//   zbmon.alert       sensor: the last alert's kind; attrs text, at, count. Each alert is an event too
//                     ({"kind": "new_device"} beside it), as ZIGMon takes a button's press.
// The page (x/status): the networks, the devices (each with its link and role, its IEEE address, a name to give), the
// alerts, the counters; x/pcap: the last frames as a pcap file (Wireshark), handed out in pieces.
#include "mod_zbmon.h"

#if GW_WITH_EFR32

#include <Preferences.h>

#include "core_events.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_zbnames.h"
#include "radio_sub.h"
#include "zb_frame.h"
#include "zbmon_logic.h"

namespace gw {
namespace {

const char* const MOD = "zbmon";
const char* const NVS = "m_zbmon";
const char* const E_DEV = "zbmon.devices";
const char* const E_TRAF = "zbmon.traffic";
const char* const E_PERMIT = "zbmon.permit_join";
const char* const E_ALERT = "zbmon.alert";
const size_t CAP_N = 400;         // frames kept for the pcap export
const size_t MAX_NAMES = 64;
const uint32_t SEARCH_DWELL_MS = 1500;
const uint32_t LOST_S = 300;      // nothing heard this long on a found channel: search again

struct Cap {
  uint32_t s, us;
  uint8_t ch, n;
  int8_t rssi;
  bool ok;
  uint8_t d[efr::MAX_ZB_FRAME];
};
struct Name {
  uint64_t ieee;
  char name[24];
};

struct Set {
  uint8_t ver = 1;
  uint8_t channel = 0;            // 0 auto, 11..26
  uint8_t share = 1;              // 0 light, 1 balanced, 2 Zigbee first
  bool badFcs = false;
  uint16_t myPan = 0xFFFF;        // 0xFFFF auto
  bool alertNew = true, alertJoin = true, alertPermit = true, alertStorm = true, alertScan = false, alertForeign = true;
  uint16_t silentH = 24;
  bool events = true;             // alerts to ZIGMon as events
  // (1.5.6) the networks around; (1.6.1) a round over the other channels takes surveyMin minutes, one channel at a
  // time for surveyDwell seconds, back on ours in between
  bool survey = false;
  uint16_t surveyMin = 15;
  uint8_t surveyDwell = 16;       // (1.6.1) a router's link status comes every 15 s: one of each in the window
  bool surveyAsk = false;         // (1.6.1) the active survey: a beacon request on each channel (ZIGMon radio 1.1.4)
};
// (1.6.1) the settings as 1.5.6 - 1.6.0 kept them
struct SetV2 {
  uint8_t ver;
  uint8_t channel, share;
  bool badFcs;
  uint16_t myPan;
  bool alertNew, alertJoin, alertPermit, alertStorm, alertScan, alertForeign;
  uint16_t silentH;
  bool events;
  bool survey;
  uint16_t surveyMin;
};
// (1.5.6) the settings as 1.5.0 - 1.5.5 kept them (read once, the new fields their defaults)
struct SetV1 {
  uint8_t ver;
  uint8_t channel, share;
  bool badFcs;
  uint16_t myPan;
  bool alertNew, alertJoin, alertPermit, alertStorm, alertScan, alertForeign;
  uint16_t silentH;
  bool events;
};
const uint8_t SURVEY_DWELL_MIN = 2, SURVEY_DWELL_MAX = 60;

class Zbmon : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Zigbee monitor"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "mesh"; }
  const char* parent() const override { return "efr32radio"; }
  const char* description() const override {
    return "Listens to your Zigbee network: every device's signal and link, the channel's load, and alerts for new devices, "
           "join attempts, an open network and devices gone silent. Passive: it never sends.";
  }

  void begin() override {
    Preferences p;
    if (p.begin(NVS, true)) {
      Set s;
      size_t len = p.getBytesLength("set");
      if (len == sizeof s && p.getBytes("set", &s, sizeof s) == sizeof s && s.ver == 1) set_ = s;
      else if (len == sizeof(SetV2)) {   // (1.6.1) from 1.5.6 - 1.6.0: all of it, the dwell its default
        SetV2 o;
        if (p.getBytes("set", &o, sizeof o) == sizeof o && o.ver == 1) {
          s.channel = o.channel; s.share = o.share; s.badFcs = o.badFcs; s.myPan = o.myPan;
          s.alertNew = o.alertNew; s.alertJoin = o.alertJoin; s.alertPermit = o.alertPermit; s.alertStorm = o.alertStorm;
          s.alertScan = o.alertScan; s.alertForeign = o.alertForeign; s.silentH = o.silentH; s.events = o.events;
          s.survey = o.survey; s.surveyMin = o.surveyMin;
          set_ = s;
        }
      }
      else if (len == sizeof(SetV1)) {   // (1.5.6) from 1.5.5 and older: what it had, the survey off
        SetV1 o;
        if (p.getBytes("set", &o, sizeof o) == sizeof o && o.ver == 1) {
          s.channel = o.channel; s.share = o.share; s.badFcs = o.badFcs; s.myPan = o.myPan;
          s.alertNew = o.alertNew; s.alertJoin = o.alertJoin; s.alertPermit = o.alertPermit; s.alertStorm = o.alertStorm;
          s.alertScan = o.alertScan; s.alertForeign = o.alertForeign; s.silentH = o.silentH; s.events = o.events;
          set_ = s;
        }
      }
      found_ = p.getUChar("fch", 0);
      size_t kn = p.getBytesLength("known") / 8;
      if (kn) {
        uint64_t* k = (uint64_t*)bigAlloc(kn * 8);
        if (k && p.getBytes("known", k, kn * 8) == kn * 8)
          for (size_t i = 0; i < kn; i++) mon().addKnown(k[i]);
        if (k) free(k);
      }
      size_t nn = p.getBytesLength("names") / sizeof(Name);
      if (nn > MAX_NAMES) nn = 0;
      if (nn && names()) p.getBytes("names", names(), nn * sizeof(Name));
      nNames_ = nn;
      p.end();
    }
    applyCfg();
    efr32radioAddUser(&Zbmon::needs);
  }

  bool start() override {
    mon().reset(nowS());
    cursor_ = 0;
    alertSent_ = mon().alertSeq();
    searchI_ = 0;
    searchAt_ = 0;
    memset(searchFrames_, 0, sizeof searchFrames_);
    lastFrameS_ = nowS();
    efr32radioRefresh();
    return true;
  }
  bool stop() override {
    efr32radioRefresh();   // its channels no longer asked
    return true;
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    // (1.5.5) only while it is on: a module switched off says nothing of the radio
    if (enabled()) radiosub::logWhy(MOD, efr::CAP_ZB_RX, why_);
    else why_ = nullptr;
    if (now - tickAt_ < 200) return;
    tickAt_ = now;
    // what the radio caught since: read outside the gateway lock (the EFR32's own lock), handled under it
    static efr::Zb buf[24];
    uint32_t lost = 0;
    size_t n = efr32::zbRead(&cursor_, buf, sizeof buf / sizeof buf[0], &lost);
    Guard g;
    if (!enabled()) return;
    uint32_t s = nowS();
    lost_ += lost;
    for (size_t i = 0; i < n; i++) take(buf[i], s);
    if (n) lastFrameS_ = s;
    mon().tick(s);
    uint32_t zg = zbnames::gen();   // (1.5.4) ZIGMon sent its list: the devices on it are known now
    if (zg != namesGen_) {
      namesGen_ = zg;
      mon().recheckKnown();
    }
    search(now, s);
    mon().setMyChannel(channel());
    surveyTick(now, s);
    emitAlerts();
    if (now - stateAt_ >= 30000) {   // the sensors, every 30 s
      stateAt_ = now;
      events::emitEntity(E_DEV, "state");
      events::emitEntity(E_TRAF, "state");
      events::emitEntity(E_PERMIT, "state");   // (1.5.4) with the others: ZIGMon hears it is back (it only changed)
    }
    // (1.5.4) on a change of its value or of whether it can be told at all: before, only the value counted, so after
    // the radio came back a closed network stayed "offline" in ZIGMon (closed before, closed after: nothing sent)
    uint8_t permit = !*radiosub::whyText(efr::CAP_ZB_RX) && channel() ? (permitOpen() ? 2 : 1) : 0;
    if (permit != permitSent_) {
      permitSent_ = permit;
      events::emitEntity(E_PERMIT, "state");
    }
  }

  void describe(JsonArray out) override {
    JsonObject d = radiosub::entity(out, E_DEV, MOD, "sensor", "Zigbee devices heard");
    d["unit"] = "devices";
    JsonArray a = d["attrs"].to<JsonArray>();
    radiosub::attr(a, "total", "All devices", "number");
    radiosub::attr(a, "known", "Known", "number");
    radiosub::attr(a, "unknown", "Not known", "number");
    radiosub::attr(a, "routers", "Routers", "number");
    radiosub::attr(a, "end_devices", "End devices", "number");
    radiosub::attr(a, "pan", "PAN", "string");
    radiosub::attr(a, "channel", "Channel", "number");
    JsonObject t = radiosub::entity(out, E_TRAF, MOD, "sensor", "Zigbee traffic");
    t["unit"] = "frames/min";
    JsonArray ta = t["attrs"].to<JsonArray>();
    radiosub::attr(ta, "airtime", "Airtime", "number", "%");
    radiosub::attr(ta, "fcs_bad", "Damaged frames", "number", "%");
    radiosub::attr(ta, "retries", "Retries", "number", "%");
    radiosub::attr(ta, "acked", "Acknowledged", "number", "%");
    JsonObject p = radiosub::entity(out, E_PERMIT, MOD, "binary_sensor", "Zigbee network open for joining");
    p["device_class"] = "safety";
    JsonObject al = radiosub::entity(out, E_ALERT, MOD, "sensor", "Zigbee monitor alert");
    JsonArray aa = al["attrs"].to<JsonArray>();
    radiosub::attr(aa, "text", "Alert", "string");
    radiosub::attr(aa, "at", "At", "number", "s");
    radiosub::attr(aa, "count", "Alerts", "number");
  }
  void state(JsonObject out) override {
    fillDev(out[E_DEV].to<JsonObject>());
    fillTraf(out[E_TRAF].to<JsonObject>());
    fillPermit(out[E_PERMIT].to<JsonObject>());
    fillAlert(out[E_ALERT].to<JsonObject>());
  }
  bool stateOf(const char* eid, JsonObject out) override {
    if (!strcmp(eid, E_DEV)) fillDev(out);
    else if (!strcmp(eid, E_TRAF)) fillTraf(out);
    else if (!strcmp(eid, E_PERMIT)) fillPermit(out);
    else if (!strcmp(eid, E_ALERT)) fillAlert(out);
    else return false;
    return true;
  }
  CommandResult command(const char*, const char*, JsonObjectConst) override {
    return CommandResult::fail(400, "the Zigbee monitor only listens");
  }

  void overview(JsonObject out) override {
    const char* why = radiosub::whyText(efr::CAP_ZB_RX);
    char t[120];
    if (*why) {
      snprintf(t, sizeof t, "Waiting: %s", why);
      out["level"] = "warn";
    } else if (!channel()) {
      snprintf(t, sizeof t, "Looking for your Zigbee network (channel %u)", (unsigned)searchCh());
      out["level"] = "info";
    } else {
      Counts c = counts();
      snprintf(t, sizeof t, "Channel %u, PAN 0x%04x: %u devices, %lu frames/min%s", (unsigned)channel(), mon().myPan(), (unsigned)c.total,
               (unsigned long)mon().perMinute(), c.unknown ? ", some not known" : "");
      out["level"] = lastWarnS_ && nowS() - lastWarnS_ < 3600 ? "warn" : "ok";
    }
    out["text"] = t;
  }

  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    JsonObject ch = irrf::fieldOut(f, "channel", "Channel", "select",
                                   "Your Zigbee network's channel. Auto: each channel is listened on in turn and the one with a "
                                   "coordinator's network is kept.");
    JsonArray co = ch["options"].to<JsonArray>();
    irrf::optionOut(co, "0", "Auto (find it)");
    for (uint8_t c = 11; c <= 26; c++) {
      char v[4], l[24];
      snprintf(v, sizeof v, "%u", c);
      snprintf(l, sizeof l, "%u (%d MHz)", c, 2405 + 5 * (c - 11));
      irrf::optionOut(co, v, l);
    }
    JsonObject sh = irrf::fieldOut(f, "share", "Radio time", "select",
                                   "How much of the EFR32's time goes to Zigbee when BLE or Light remotes use it too. Zigbee "
                                   "first hears the most of your network; light leaves BLE nearly as it was.");
    JsonArray so = sh["options"].to<JsonArray>();
    irrf::optionOut(so, "0", "Light (40 ms a turn)");
    irrf::optionOut(so, "1", "Balanced (120 ms a turn)");
    irrf::optionOut(so, "2", "Zigbee first (400 ms a turn)");
    JsonObject mp = irrf::fieldOut(f, "my_pan", "Your network's PAN ID", "text",
                                   "As 0x1a62, or empty: the busiest network with a coordinator. Alerts are about it only.");
    mp["placeholder"] = "auto";
    irrf::fieldOut(f, "alert_new", "Alert: a device not seen before", "bool", "A device that is not in the known list talks on your network or asks to join.");
    irrf::fieldOut(f, "alert_join", "Alert: join attempts", "bool", "Every association request and unsecured rejoin.");
    irrf::fieldOut(f, "alert_permit", "Alert: network open for joining", "bool", "Your network allows new devices to join (permit join).");
    irrf::fieldOut(f, "alert_storm", "Alert: joining again and again", "bool", "A device that joins or rejoins 5 times in 10 minutes.");
    radiosub::numField(f, "silent_h", "Alert: silent for", "A known device not heard for this long (0: never).", 0, 720, "h");
    irrf::fieldOut(f, "alert_foreign", "Alert: other networks", "bool", "Another Zigbee network shows up on the channel.");
    irrf::fieldOut(f, "alert_scan", "Alert: beacon requests", "bool", "Something scans for Zigbee networks (often, and mostly harmless).");
    irrf::fieldOut(f, "events", "Alerts to ZIGMon", "bool", "Each alert goes to ZIGMon as an event (zbmon.alert), for its rules and notifications.");
    irrf::fieldOut(f, "bad_fcs", "Keep damaged frames", "bool", "Frames whose checksum failed are counted always; on: kept in the capture too.");
    // (1.5.6) the networks around
    irrf::fieldOut(f, "survey", "Survey the other channels", "bool",
                   "One other Zigbee channel at a time, back on yours in between: the networks around and their devices, addresses "
                   "and signal only. Off by default.");
    radiosub::numField(f, "survey_min", "A round takes", "Every other channel is visited once in this time, one after another.",
                       5, 1440, "min");
    radiosub::numField(f, "survey_dwell", "Listen on each", "How long the monitor stays on another channel. A Zigbee router says "
                       "it is there every 15 s, a sleeping sensor far less often: 16 s catches every router.",
                       SURVEY_DWELL_MIN, SURVEY_DWELL_MAX, "s");
    // (1.6.1) the active survey: what every new Zigbee device does to find a network
    irrf::fieldOut(f, "survey_ask", "Ask on each channel", "bool",
                   "On each other channel the radio sends one standard beacon request - the question every new Zigbee device "
                   "asks - and every coordinator and router in range answers at once, with whether it lets devices join. "
                   "Nothing else is sent, nothing is read. Needs ZIGMon radio 1.1.4. Off by default.");
  }
  void settingsGet(JsonObject v) override {
    v["channel"] = String(set_.channel);
    v["share"] = String(set_.share);
    if (set_.myPan == 0xFFFF) v["my_pan"] = "";
    else {
      char b[8];
      snprintf(b, sizeof b, "0x%04x", set_.myPan);
      v["my_pan"] = b;
    }
    v["alert_new"] = set_.alertNew;
    v["alert_join"] = set_.alertJoin;
    v["alert_permit"] = set_.alertPermit;
    v["alert_storm"] = set_.alertStorm;
    v["silent_h"] = set_.silentH;
    v["alert_foreign"] = set_.alertForeign;
    v["alert_scan"] = set_.alertScan;
    v["events"] = set_.events;
    v["bad_fcs"] = set_.badFcs;
    v["survey"] = set_.survey;
    v["survey_min"] = set_.surveyMin;
    v["survey_dwell"] = set_.surveyDwell;
    v["survey_ask"] = set_.surveyAsk;
  }
  bool settingsSet(JsonObjectConst in, String& err) override {
    Set s = set_;
    long x = 0;
    if (!in["channel"].isNull()) {
      if (!irrf::jsonLong(in["channel"], &x) || (x != 0 && (x < 11 || x > 26))) { err = "channel: 0 (auto) or 11 to 26"; return false; }
      s.channel = (uint8_t)x;
    }
    if (!in["share"].isNull()) {
      if (!irrf::jsonLong(in["share"], &x) || x < 0 || x > 2) { err = "share: 0, 1 or 2"; return false; }
      s.share = (uint8_t)x;
    }
    if (!in["my_pan"].isNull()) {
      const char* p = in["my_pan"] | "";
      if (!*p || !strcasecmp(p, "auto")) s.myPan = 0xFFFF;
      else {
        char* end = nullptr;
        unsigned long v = strtoul(p, &end, 16);
        if (*end || v >= 0xFFFF) { err = "my_pan: a PAN ID such as 0x1a62, or empty"; return false; }
        s.myPan = (uint16_t)v;
      }
    }
    if (radiosub::readLong(in, "silent_h", 0, 720, &x, err)) s.silentH = (uint16_t)x;
    else if (x == LONG_MIN) return false;
    if (radiosub::readLong(in, "survey_min", 5, 1440, &x, err)) s.surveyMin = (uint16_t)x;   // (1.5.6)
    else if (x == LONG_MIN) return false;
    if (radiosub::readLong(in, "survey_dwell", SURVEY_DWELL_MIN, SURVEY_DWELL_MAX, &x, err)) s.surveyDwell = (uint8_t)x;
    else if (x == LONG_MIN) return false;
    struct { const char* k; bool* d; } B[] = {{"alert_new", &s.alertNew}, {"alert_join", &s.alertJoin}, {"alert_permit", &s.alertPermit},
                                              {"alert_storm", &s.alertStorm}, {"alert_foreign", &s.alertForeign},
                                              {"alert_scan", &s.alertScan}, {"events", &s.events}, {"bad_fcs", &s.badFcs},
                                              {"survey_ask", &s.surveyAsk},
                                              {"survey", &s.survey}};
    for (auto& b : B) {
      radiosub::readBool(in, b.k, b.d, err);
      if (err.length()) return false;
    }
    bool chChanged = s.channel != set_.channel;
    set_ = s;
    save();
    applyCfg();
    if (chChanged) {
      found_ = 0;
      saveFound();
      searchI_ = 0;
      searchAt_ = 0;
      memset(searchFrames_, 0, sizeof searchFrames_);
    }
    efr32radioRefresh();
    return true;
  }

  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "status")) { statusJson(out); return 200; }
    if (!strcmp(nm, "device")) return deviceJson(in, out, err);   // (1.5.4) GET or POST {pan, addr}
    if (!post) { err = "POST"; return 405; }
    if (!strcmp(nm, "survey")) {   // (1.5.6) the other channels now, once (with the survey off too)
      if (!channel()) { err = "it is still looking for your network's channel"; return 409; }
      if (*radiosub::whyText(efr::CAP_ZB_RX)) { err = "it waits for the radio"; return 409; }
      if (!sweep_) startSurvey((uint32_t)millis());   // (1.6.1) also from a step of the rotating survey
      out["now"] = surveyCh_;
      return 200;
    }
    if (!strcmp(nm, "learn")) {   // every device of our network heard so far becomes known
      mon().learnAll();
      saveKnown();
      out["known"] = (uint32_t)mon().knownCount();
      return 200;
    }
    if (!strcmp(nm, "known")) {   // {ieee, known: bool}
      uint64_t ieee;
      if (!zb::parseIeee(in["ieee"] | "", &ieee)) { err = "ieee: 8 bytes, as 00:12:4b:00:01:02:03:04"; return 400; }
      bool on = in["known"] | true;
      if (!on && zbnames::has(ieee)) { err = "it is on ZIGMon's Zigbee list: known while it is there"; return 409; }
      if (on ? !mon().addKnown(ieee) && !mon().isKnown(ieee) : !mon().removeKnown(ieee)) { err = on ? "the known list is full" : "not in the known list"; return 409; }
      saveKnown();
      return 200;
    }
    if (!strcmp(nm, "name")) {    // {ieee, name}: "" removes it
      uint64_t ieee;
      if (!zb::parseIeee(in["ieee"] | "", &ieee)) { err = "ieee: 8 bytes, as 00:12:4b:00:01:02:03:04"; return 400; }
      const char* n = in["name"] | "";
      if (strlen(n) > 23) { err = "name: at most 23 characters"; return 400; }
      for (const char* c = n; *c; c++)
        if ((uint8_t)*c < 0x20) { err = "name: printable characters only"; return 400; }
      if (!setName(ieee, n)) { err = "64 names at most"; return 409; }
      return 200;
    }
    if (!strcmp(nm, "forget")) {  // the tables start again (the known list and names stay)
      mon().reset(nowS());
      alertSent_ = mon().alertSeq();
      nCap_ = capHead_ = 0;
      return 200;
    }
    if (!strcmp(nm, "clear_alerts")) { mon().clearAlerts(); return 200; }
    if (!strcmp(nm, "search")) {   // find the channel again
      found_ = 0;
      saveFound();
      searchI_ = 0;
      searchAt_ = 0;
      memset(searchFrames_, 0, sizeof searchFrames_);
      efr32radioRefresh();
      return 200;
    }
    if (!strcmp(nm, "pcap")) return pcap(in, out, err);
    err = "unknown call";
    return 404;
  }

  uint8_t channelNow() const { return channel(); }

  // what this submodule asks of the radio (called by the EFR32 radio module, with the gateway lock)
  static void needs(RadioNeeds& n);

 private:
  Set set_;
  uint8_t found_ = 0;            // the channel found (auto)
  uint32_t cursor_ = 0, lost_ = 0;
  uint32_t tickAt_ = 0, stateAt_ = 0;
  const char* why_ = nullptr;   // (1.5.1) what the log said last about the radio
  uint32_t alertSent_ = 0, alertCount_ = 0, lastAlertS_ = 0, lastWarnS_ = 0;
  uint8_t lastAlertKind_ = 0;
  char lastAlertText_[112] = "";
  uint32_t namesGen_ = 0;   // (1.5.4) zbnames::gen() last seen
  uint8_t permitSent_ = 0;   // (1.5.4) 0 cannot tell, 1 closed, 2 open
  uint8_t searchI_ = 0;
  uint32_t searchAt_ = 0, lastFrameS_ = 0;
  uint32_t searchFrames_[16];
  bool searchCoord_[16] = {};
  uint32_t baseRadioUs_ = 0;
  uint64_t baseWallUs_ = 0;
  bool haveBase_ = false;
  Cap* cap_ = nullptr;
  size_t nCap_ = 0, capHead_ = 0;
  uint8_t* pcapBuf_ = nullptr;
  size_t pcapN_ = 0;
  size_t nNames_ = 0;

  static zbmon::Monitor& mon() {
    static zbmon::Monitor* m = bigNew<zbmon::Monitor>();
    return *m;
  }
  static Name* names() {
    static Name* n = (Name*)bigAlloc(MAX_NAMES * sizeof(Name));
    return n;
  }
  static uint32_t nowS() { uint32_t u = nowUnix(); return clockSet() ? u : monoS(); }

  uint8_t channel() const { return set_.channel ? set_.channel : found_; }
  uint8_t searchCh() const { return (uint8_t)(11 + searchI_ % 16); }

  void applyCfg() {
    zbmon::Cfg& c = mon().cfg();
    c.myPan = set_.myPan;
    c.silentH = set_.silentH;
    c.alertScan = set_.alertScan;
    c.alertForeign = set_.alertForeign;
    c.stormJoins = set_.alertStorm ? 5 : 0;
    c.alsoKnown = zbnames::has;   // (1.5.4) a device on ZIGMon's Zigbee list is known: no "new device" alert for it
  }

  void save() {
    Preferences p;
    if (!p.begin(NVS, false)) return;
    p.putBytes("set", &set_, sizeof set_);
    p.end();
  }
  void saveFound() {
    Preferences p;
    if (!p.begin(NVS, false)) return;
    p.putUChar("fch", found_);
    p.end();
  }
  void saveKnown() {
    size_t n = mon().knownCount();
    uint64_t* k = (uint64_t*)bigAlloc(n * 8 + 8);
    if (!k) return;
    for (size_t i = 0; i < n; i++) k[i] = mon().known(i);
    Preferences p;
    if (p.begin(NVS, false)) {
      if (n) p.putBytes("known", k, n * 8);
      else p.remove("known");
      p.end();
    }
    free(k);
  }
  const char* nameOf(uint64_t ieee) const {
    if (!ieee || !names()) return "";
    for (size_t i = 0; i < nNames_; i++)
      if (names()[i].ieee == ieee) return names()[i].name;
    return "";
  }
  // (1.5.4) its name: the one given here, else ZIGMon's (by the IEEE address heard, or - in our network, no IEEE heard
  // yet - by its short address, which ZIGMon knows from Zigbee2MQTT). Which says where it came from; "zigmon": it is
  // on ZIGMon's list; "zigmon_ieee" / "zigmon_type": what ZIGMon says of it, kept apart from what was heard.
  void nameJson(const zbmon::Dev& d, uint16_t my, JsonObject x) {
    char zn[zbnames::NAME_LEN] = "";
    uint8_t zt = 0;
    uint64_t zi = 0;
    bool inZ = d.ieee ? zbnames::lookup(d.ieee, zn, sizeof zn, &zt)
                      : d.pan == my && d.addr != 0xFFFE && zbnames::lookupNwk(d.addr, zn, sizeof zn, &zi, &zt);
    const char* own = d.ieee ? nameOf(d.ieee) : "";
    if (*own) {
      x["name"] = own;
      x["name_from"] = "gateway";
    } else if (inZ) {
      x["name"] = (const char*)zn;
      x["name_from"] = "zigmon";
    }
    x["zigmon"] = inZ;
    if (inZ && zi) {
      char e[24];
      zb::ieeeStr(zi, e);
      x["zigmon_ieee"] = (const char*)e;
    }
    if (inZ && *zbnames::typeName(zt)) x["zigmon_type"] = zbnames::typeName(zt);
  }

  // (1.5.4) one device, everything its own frames told (never ZIGMon's data, but its name and whether it is on its list)
  int deviceJson(JsonObjectConst in, JsonObject o, String& err) {
    long pan = in["pan"] | -1L, addr = in["addr"] | -1L;
    if (pan < 0 || pan > 0xFFFF || addr < 0 || addr > 0xFFFF) { err = "pan, addr: numbers"; return 400; }
    const zbmon::Dev* d = nullptr;
    if (addr == zbmon::ADDR_LONG) {   // (1.7.0) a device heard by its long address only: by its IEEE address
      uint64_t ie = 0;
      const char* is = in["ieee"] | "";
      if (!zb::parseIeee(is, &ie)) { err = "ieee: the device's IEEE address"; return 400; }
      d = mon().findLong((uint16_t)pan, ie);
    } else {
      d = mon().find((uint16_t)pan, (uint16_t)addr);
    }
    if (!d) { err = "not heard (any more)"; return 404; }
    uint32_t s = nowS();
    uint16_t my = mon().myPan();
    char b[24];
    snprintf(b, sizeof b, "0x%04x", d->addr);
    if (d->addr == 0xFFFE) o["addr"] = "joining";
    else if (d->addr == zbmon::ADDR_LONG) o["addr"] = "long";   // (1.7.0)
    else o["addr"] = (const char*)b;
    snprintf(b, sizeof b, "0x%04x", d->pan);
    o["pan"] = (const char*)b;
    o["mine"] = d->pan == my;
    if (d->ieee) {
      zb::ieeeStr(d->ieee, b);
      o["ieee"] = (const char*)b;
    }
    nameJson(*d, my, o);
    o["known"] = d->known;
    o["role"] = zbmon::roleName(d->role);
    o["channel"] = channel();
    o["first"] = d->firstS;
    o["ago"] = s - d->lastS;
    o["age"] = s - d->firstS;
    o["frames"] = d->frames;
    o["bytes"] = d->bytes;
    o["avg_bytes"] = d->frames ? d->bytes / d->frames : 0;
    o["gap_s"] = d->gapN ? d->gapSumS / d->gapN : 0;
    o["rssi"] = (d->rssi8 >= 0 ? d->rssi8 + 4 : d->rssi8 - 4) / 8;
    o["rssi_min"] = d->frames ? d->rssiMin : 0;
    o["rssi_max"] = d->frames ? d->rssiMax : 0;
    o["lqi"] = d->lqi;
    o["retries"] = d->retries;
    o["ack_req"] = d->ackReq;
    o["acked"] = d->acked;
    o["joins"] = d->joins;
    JsonObject t = o["types"].to<JsonObject>();
    t["data"] = d->nData;
    t["command"] = d->nCmd;
    t["beacon"] = d->nBeacon;
    t["poll"] = d->nPoll;
    t["broadcast"] = d->nBcast;
    JsonObject n = o["nwk"].to<JsonObject>();
    n["secured"] = d->nSecured;
    n["plain"] = d->nPlain;
    n["relayed"] = d->nRelayed;
    if (d->haveCounter) {
      n["counter"] = d->nwkCounter;
      n["key_seq"] = d->keySeq;
    }
    if (d->pollTo != 0xFFFF) {
      snprintf(b, sizeof b, "0x%04x", d->pollTo);
      JsonObject p = o["parent"].to<JsonObject>();
      p["addr"] = (const char*)b;
      linkName(d->pan, d->pollTo, p);
    }
    JsonArray hops = o["hops"].to<JsonArray>();
    for (size_t i = 0; i < zbmon::PEERS && d->peer[i].n; i++) {
      JsonObject h = hops.add<JsonObject>();
      snprintf(b, sizeof b, "0x%04x", d->peer[i].addr);
      h["addr"] = (const char*)b;
      h["frames"] = d->peer[i].n;
      linkName(d->pan, d->peer[i].addr, h);
    }
    if (d->haveCap) {
      JsonObject c = o["joined_as"].to<JsonObject>();
      c["router"] = zbmon::capFfd(d->cap);
      c["mains"] = zbmon::capMains(d->cap);
      c["rx_idle"] = zbmon::capRxIdle(d->cap);
      c["secure"] = zbmon::capSecure(d->cap);
    }
    if (d->haveBeacon) {
      JsonObject c = o["beacon"].to<JsonObject>();
      c["router_room"] = d->routerRoom;
      c["end_room"] = d->endRoom;
      c["depth"] = d->depth;
    }
    uint8_t fr[zbmon::MINUTES];
    int8_t rs[zbmon::MINUTES];
    zbmon::Monitor::minutes(*d, s, zbmon::MINUTES, fr, rs);
    JsonArray mf = o["minutes_frames"].to<JsonArray>();
    JsonArray mr = o["minutes_rssi"].to<JsonArray>();
    for (size_t i = 0; i < zbmon::MINUTES; i++) {
      mf.add(fr[i]);
      if (rs[i]) mr.add(rs[i]);
      else mr.add(nullptr);
    }
    // the alerts that name it
    JsonArray al = o["alerts"].to<JsonArray>();
    static zbmon::Alert buf[zbmon::MAX_ALERTS];
    size_t na = mon().alertsAfter(0, buf, zbmon::MAX_ALERTS);
    for (size_t i = na; i-- > 0;) {
      bool me = (d->ieee && buf[i].ieee == d->ieee) || (buf[i].pan == d->pan && buf[i].addr == d->addr);
      if (!me) continue;
      JsonObject x = al.add<JsonObject>();
      x["kind"] = zbmon::kindName(buf[i].kind);
      x["warn"] = zbmon::kindIsWarning(buf[i].kind);
      x["text"] = buf[i].text;
      x["at"] = buf[i].atS;
    }
    return 200;
  }
  // a short address it talks to, named when the monitor knows it (its own name, or ZIGMon's)
  void linkName(uint16_t pan, uint16_t addr, JsonObject o) {
    const zbmon::Dev* p = mon().find(pan, addr);
    if (p) {
      nameJson(*p, mon().myPan(), o);
      o["role"] = zbmon::roleName(p->role);
    } else {
      o["zigmon"] = false;
    }
  }

  bool setName(uint64_t ieee, const char* n) {
    Name* t = names();
    if (!t) return false;
    size_t i = 0;
    for (; i < nNames_ && t[i].ieee != ieee; i++) {}
    if (!*n) {
      if (i < nNames_) t[i] = t[--nNames_];
    } else {
      if (i == nNames_) {
        if (nNames_ >= MAX_NAMES) return false;
        nNames_++;
      }
      t[i].ieee = ieee;
      snprintf(t[i].name, sizeof t[i].name, "%s", n);
    }
    Preferences p;
    if (p.begin(NVS, false)) {
      if (nNames_) p.putBytes("names", t, nNames_ * sizeof(Name));
      else p.remove("names");
      p.end();
    }
    return true;
  }

  // a frame: into the monitor and the capture
  void take(const efr::Zb& z, uint32_t s) {
    uint64_t wallUs = (uint64_t)s * 1000000u;
    if (!haveBase_ || (int32_t)(z.timeUs - baseRadioUs_) < 0 || z.timeUs - baseRadioUs_ > 600000000u) {
      haveBase_ = true;
      baseRadioUs_ = z.timeUs;
      baseWallUs_ = wallUs;
    }
    wallUs = baseWallUs_ + (z.timeUs - baseRadioUs_);
    if (!channel()) {   // searching: counted per channel, not read further
      uint8_t k = (uint8_t)(z.ch - 11);
      if (k < 16 && z.fcsOk) {
        searchFrames_[k]++;
        zb::Mac m;
        if (zb::parseMac(z.d, z.n, &m) && m.srcMode == zb::A_SHORT && m.src16 == 0x0000) searchCoord_[k] = true;
      }
      return;
    }
    if (surveyCh_ && z.ch == surveyCh_) {   // (1.7.0) what each surveyed channel gave, for the log
      svFrames_++;
      if (!z.fcsOk) svBad_++;
      else {
        zb::Mac m;
        if (zb::parseMac(z.d, z.n, &m)) {
          uint16_t pan = m.srcMode ? m.srcPan : m.dstPan;
          if (pan != 0xFFFF && pan != svPan_[0] && pan != svPan_[1] && pan != svPan_[2] && svNPan_ < 3) svPan_[svNPan_++] = pan;
          if (m.type == zb::F_BEACON) svBeacons_++;
        }
      }
    }
    if (z.ch != channel() && !(surveyCh_ && z.ch == surveyCh_)) return;   // (1.5.6) or the channel surveyed now
    zbmon::Frame f{z.ch, z.rssi, z.lqi, z.fcsOk, z.timeUs, s, z.d, z.n};
    mon().feed(f);
    if (!z.fcsOk && !set_.badFcs) return;
    if (!cap_) cap_ = (Cap*)bigAlloc(CAP_N * sizeof(Cap));
    if (!cap_) return;
    Cap& c = cap_[(capHead_ + nCap_) % CAP_N];
    if (nCap_ < CAP_N) nCap_++;
    else capHead_ = (capHead_ + 1) % CAP_N;
    c.s = (uint32_t)(wallUs / 1000000u);
    c.us = (uint32_t)(wallUs % 1000000u);
    c.ch = z.ch;
    c.n = z.n;
    c.rssi = z.rssi;
    c.ok = z.fcsOk;
    memcpy(c.d, z.d, z.n);
  }

  // auto: each channel for SEARCH_DWELL_MS, then the busiest one with a coordinator (or the busiest)
  void search(uint32_t nowMs, uint32_t s) {
    if (set_.channel) return;
    if (found_ && s - lastFrameS_ > LOST_S) {   // gone quiet: look again
      LOGI(MOD, "nothing heard on channel %u for %u s: looking again", found_, (unsigned)LOST_S);
      found_ = 0;
      searchI_ = 0;
      searchAt_ = 0;
      memset(searchFrames_, 0, sizeof searchFrames_);
      memset(searchCoord_, 0, sizeof searchCoord_);
      efr32radioRefresh();
      return;
    }
    if (found_) return;
    if (*radiosub::whyText(efr::CAP_ZB_RX)) return;
    if (!searchAt_) { searchAt_ = nowMs; efr32radioRefresh(); return; }
    if (nowMs - searchAt_ < SEARCH_DWELL_MS) return;
    searchAt_ = nowMs;
    searchI_++;
    if (searchI_ % 16 == 0) {   // a full round
      int best = -1;
      for (int k = 0; k < 16; k++) {
        if (searchFrames_[k] < 3) continue;
        if (best < 0 || (searchCoord_[k] && !searchCoord_[best]) ||
            (searchCoord_[k] == searchCoord_[best] && searchFrames_[k] > searchFrames_[best]))
          best = k;
      }
      if (best >= 0) {
        found_ = (uint8_t)(11 + best);
        saveFound();
        lastFrameS_ = s;
        mon().reset(s);
        alertSent_ = mon().alertSeq();
        LOGI(MOD, "found the Zigbee network on channel %u", found_);
      }
      memset(searchFrames_, 0, sizeof searchFrames_);
      memset(searchCoord_, 0, sizeof searchCoord_);
    }
    efr32radioRefresh();
  }

  // (1.5.6) a network on our channel (the same PAN ID on another channel is somebody else's)
  bool ours(const zbmon::Net& n) const { return !channel() || n.ch == channel(); }
  // (1.6.1) the next channel after c that is not ours (11 after 26); 0 when there is none
  uint8_t nextOther(uint8_t c) const { return zbmon::nextOtherChannel(c, channel()); }
  uint32_t dwellMs() const {
    uint8_t d = set_.surveyDwell < SURVEY_DWELL_MIN || set_.surveyDwell > SURVEY_DWELL_MAX ? 16 : set_.surveyDwell;
    return (uint32_t)d * 1000u;
  }
  // "Survey now": every other channel, one after another, the dwell each
  void startSurvey(uint32_t nowMs) {
    sweep_ = true;
    surveyCh_ = nextOther(10);
    surveyAt_ = nowMs;
    askPending_ = set_.surveyAsk;
    LOGI(MOD, "surveying the other channels (%u s each)", (unsigned)(dwellMs() / 1000));
    efr32radioRefresh();
  }
  // (1.6.1) away from our channel only when it is known and the radio is ours. The survey that runs by itself takes one
  // channel at a time and comes back between them: a round over all of them takes surveyMin minutes.
  void surveyTick(uint32_t nowMs, uint32_t s) {
    bool can = channel() && !*radiosub::whyText(efr::CAP_ZB_RX);
    if (!can) {
      if (surveyCh_) { surveyCh_ = 0; sweep_ = false; efr32radioRefresh(); }
      return;
    }
    if (surveyCh_) {
      // (1.6.1) the active survey: one beacon request, once the radio listens on the channel
      if (askPending_ && nowMs - surveyAt_ >= ASK_AFTER_MS) {
        askPending_ = false;
        String e;
        if (efr32::beaconRequest(surveyCh_, e)) asked_++;
        else if (!askWarned_) { askWarned_ = true; LOGI(MOD, "survey: no beacon request (%s)", e.c_str()); }
      }
      if (nowMs - surveyAt_ < dwellMs()) return;
      uint8_t was = surveyCh_;
      svLog(was);
      if (sweep_) {
        uint8_t c = nextOther(was);
        if (!c || c <= was) {         // every channel had its turn
          sweep_ = false;
          surveyCh_ = 0;
          lastSurveyS_ = s;
          // (1.7.0) home now, for a whole step: the rotating survey went straight on to its next channel, so after a
          // Survey now the radio stayed away from our network for another dwell
          nextSurveyMs_ = nowMs + zbmon::surveyStepMs(set_.surveyMin, dwellMs());
          LOGI(MOD, "survey done: %u networks heard in all", (unsigned)mon().netCount());
        } else {
          surveyCh_ = c;
          surveyAt_ = nowMs;
          askPending_ = set_.surveyAsk;
        }
      } else {
        surveyCh_ = 0;                // back home until the next step
        rotate_ = nextOther(was);
        if (rotate_ <= was) {         // a round is done
          lastSurveyS_ = s;
          LOGI(MOD, "survey round done: %u networks heard in all", (unsigned)mon().netCount());
        }
      }
      efr32radioRefresh();
      return;
    }
    if (!set_.survey) return;
    if (!nextSurveyMs_) { nextSurveyMs_ = nowMs + 60000u; return; }   // the first step a minute after it found the channel
    if ((int32_t)(nowMs - nextSurveyMs_) < 0) return;
    nextSurveyMs_ = nowMs + zbmon::surveyStepMs(set_.surveyMin, dwellMs());
    surveyCh_ = rotate_ && rotate_ != channel() ? rotate_ : nextOther(10);
    surveyAt_ = nowMs;
    askPending_ = set_.surveyAsk;
    efr32radioRefresh();
  }
  // (1.7.0) one log line per surveyed channel: frames heard at all (a channel with none at all, while ours is busy,
  // points at the radio, not at the neighbours), bad FCS, beacons, the PANs (up to 3), whether it asked
  uint32_t svFrames_ = 0, svBad_ = 0, svBeacons_ = 0;
  uint16_t svPan_[3] = {0xFFFF, 0xFFFF, 0xFFFF};
  uint8_t svNPan_ = 0;
  void svLog(uint8_t ch) {
    char pans[24] = "";
    for (uint8_t i = 0; i < svNPan_; i++) {
      size_t l = strlen(pans);
      snprintf(pans + l, sizeof pans - l, "%s0x%04x", i ? " " : "", svPan_[i]);
    }
    LOGI(MOD, "survey: channel %u: %lu frames heard (%lu bad FCS, %lu beacons), %s%s%s", (unsigned)ch, (unsigned long)svFrames_,
         (unsigned long)svBad_, (unsigned long)svBeacons_, svNPan_ ? "PAN " : "no network", pans,
         set_.surveyAsk ? " - asked with a beacon request" : " - listened only (Ask on each channel is off)");
    svFrames_ = svBad_ = svBeacons_ = 0;
    svNPan_ = 0;
    svPan_[0] = svPan_[1] = svPan_[2] = 0xFFFF;
  }
  static const uint32_t ASK_AFTER_MS = 600;   // (1.6.1) the receiver is on the channel by then
  bool askPending_ = false, askWarned_ = false;
  uint32_t asked_ = 0;
  bool sweep_ = false;
  uint8_t rotate_ = 0;
  uint8_t surveyCh_ = 0;
  uint32_t surveyAt_ = 0, nextSurveyMs_ = 0, lastSurveyS_ = 0;

  bool permitOpen() const {
    uint16_t my = mon().myPan();
    for (size_t i = 0; i < mon().netCount(); i++)
      if (mon().net(i).pan == my && ours(mon().net(i))) return mon().net(i).permitJoin;
    return false;
  }

  bool wanted(uint8_t kind) const {
    switch (kind) {
      case zbmon::K_NEW_DEVICE: return set_.alertNew;
      case zbmon::K_JOIN: case zbmon::K_REJOIN: return set_.alertJoin;
      case zbmon::K_PERMIT: return set_.alertPermit;
      case zbmon::K_STORM: return set_.alertStorm;
      case zbmon::K_FOREIGN: return set_.alertForeign;
      case zbmon::K_SCAN: return set_.alertScan;
      default: return true;
    }
  }

  void emitAlerts() {
    zbmon::Alert a[6];
    size_t n = mon().alertsAfter(alertSent_, a, 6);
    for (size_t i = 0; i < n; i++) {
      alertSent_ = a[i].seq;
      if (!wanted(a[i].kind)) continue;
      alertCount_++;
      lastAlertS_ = a[i].atS;
      lastAlertKind_ = a[i].kind;
      snprintf(lastAlertText_, sizeof lastAlertText_, "%s", a[i].text);
      if (zbmon::kindIsWarning(a[i].kind)) lastWarnS_ = nowS();
      LOGI(MOD, "%s", a[i].text);
      if (set_.events) {
        char extra[44];
        snprintf(extra, sizeof extra, "{\"kind\":\"%s\"}", zbmon::kindName(a[i].kind));
        events::emitEntityWith(E_ALERT, "alert", extra);
      }
    }
  }

  struct Counts { uint16_t total, known, unknown, routers, ends; };
  Counts counts() const {
    Counts c = {0, 0, 0, 0, 0};
    uint16_t my = mon().myPan();
    uint32_t s = nowS();
    for (size_t i = 0; i < mon().devCount(); i++) {
      const zbmon::Dev& d = mon().dev(i);
      if (d.pan != my || d.addr == 0xFFFE || d.addr == zbmon::ADDR_LONG || s - d.lastS > 3600) continue;
      c.total++;
      if (d.ieee && d.known) c.known++;
      else if (d.ieee) c.unknown++;
      if (d.role == zbmon::R_ROUTER || d.role == zbmon::R_COORDINATOR) c.routers++;
      if (d.role == zbmon::R_END_DEVICE) c.ends++;
    }
    return c;
  }

  void fillDev(JsonObject st) {
    bool ok = !*radiosub::whyText(efr::CAP_ZB_RX) && channel();
    Counts c = counts();
    st["available"] = true;   // (1.5.5) a listener, not a device: waiting (the radio busy, searching, another submodule) is no value, never offline
    st["busy"] = false;
    if (ok) st["value"] = c.total;
    else st["value"] = nullptr;
    JsonObject a = st["attrs"].to<JsonObject>();
    a["total"] = (uint32_t)mon().devCount();
    a["known"] = c.known;
    a["unknown"] = c.unknown;
    a["routers"] = c.routers;
    a["end_devices"] = c.ends;
    char p[8];
    snprintf(p, sizeof p, "0x%04x", mon().myPan());
    if (mon().myPan() != 0xFFFF) a["pan"] = p;
    else a["pan"] = nullptr;
    if (channel()) a["channel"] = channel();
    else a["channel"] = nullptr;
    st["last"] = nullptr;
  }
  static uint32_t pct(uint32_t a, uint32_t b) { return b ? (uint32_t)((uint64_t)a * 100 / b) : 0; }
  void fillTraf(JsonObject st) {
    bool ok = !*radiosub::whyText(efr::CAP_ZB_RX) && channel();
    st["available"] = true;   // (1.5.5) a listener, not a device: waiting (the radio busy, searching, another submodule) is no value, never offline
    st["busy"] = false;
    if (ok) st["value"] = mon().perMinute();
    else st["value"] = nullptr;
    uint32_t req = 0, acked = 0, retries = 0, frames = 0;
    for (size_t i = 0; i < mon().devCount(); i++) {
      req += mon().dev(i).ackReq;
      acked += mon().dev(i).acked;
      retries += mon().dev(i).retries;
      frames += mon().dev(i).frames;
    }
    JsonObject a = st["attrs"].to<JsonObject>();
    a["airtime"] = mon().airtimePct();
    a["fcs_bad"] = pct(mon().fcsBad(), mon().frames());
    a["retries"] = pct(retries, frames);
    a["acked"] = pct(acked, req);
    st["last"] = nullptr;
  }
  void fillPermit(JsonObject st) {
    bool ok = !*radiosub::whyText(efr::CAP_ZB_RX) && channel();
    st["available"] = true;   // (1.5.5) a listener, not a device: waiting (the radio busy, searching, another submodule) is no value, never offline
    st["busy"] = false;
    if (ok) st["value"] = permitOpen();
    else st["value"] = nullptr;
    st["attrs"].to<JsonObject>();
    st["last"] = nullptr;
  }
  void fillAlert(JsonObject st) {
    st["available"] = true;
    st["busy"] = false;
    if (alertCount_) st["value"] = zbmon::kindName(lastAlertKind_);
    else st["value"] = nullptr;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (alertCount_) { a["text"] = lastAlertText_; a["at"] = lastAlertS_; }
    else { a["text"] = nullptr; a["at"] = nullptr; }
    a["count"] = alertCount_;
    st["last"] = nullptr;
  }

  void statusJson(JsonObject o) {
    uint32_t s = nowS();
    const char* why = radiosub::whyText(efr::CAP_ZB_RX);
    o["why"] = why;
    o["channel"] = channel();
    o["channel_set"] = set_.channel;
    o["searching"] = !*why && !channel();
    if (!channel()) o["search_ch"] = searchCh();
    o["now"] = s;
    uint16_t my = mon().myPan();
    if (my != 0xFFFF) {
      char p[8];
      snprintf(p, sizeof p, "0x%04x", my);
      o["pan"] = p;
    }
    o["learning"] = mon().learning(s);
    o["known"] = (uint32_t)mon().knownCount();
    JsonObject c = o["counters"].to<JsonObject>();
    c["frames"] = mon().frames();
    c["fcs_bad"] = mon().fcsBad();
    c["per_min"] = mon().perMinute();
    c["airtime"] = mon().airtimePct();
    c["beacons"] = mon().byType(zb::F_BEACON);
    c["data"] = mon().byType(zb::F_DATA);
    c["acks"] = mon().byType(zb::F_ACK);
    c["commands"] = mon().byType(zb::F_CMD);
    c["green_power"] = mon().greenPower();
    c["lost"] = lost_;
    c["captured"] = (uint32_t)nCap_;
    JsonArray nets = o["networks"].to<JsonArray>();
    for (size_t i = 0; i < mon().netCount(); i++) {
      const zbmon::Net& n = mon().net(i);
      JsonObject x = nets.add<JsonObject>();
      char p[8], e[24];
      snprintf(p, sizeof p, "0x%04x", n.pan);
      x["pan"] = p;
      if (n.extPan) { zb::ieeeStr(n.extPan, e); x["ext_pan"] = e; }
      x["channel"] = n.ch;
      x["frames"] = n.frames;
      x["beacons"] = n.beacons;
      x["ago"] = s - n.lastS;
      x["permit_join"] = n.permitJoin;
      x["coordinator"] = n.hasCoordinator;
      x["kind"] = zbmon::netKindName(n.kind);   // (1.7.0) zigbee | thread | unknown
      x["mine"] = n.pan == my && ours(n);
      // (1.5.6) its devices heard and their signal (the strongest), for the networks around
      uint32_t nd = 0;
      int best = -128;
      for (size_t k = 0; k < mon().devCount(); k++) {
        const zbmon::Dev& d = mon().dev(k);
        if (d.pan != n.pan || d.addr == 0xFFFE || s - d.lastS > 3600) continue;   // (1.7.0) long-address ones count
        nd++;
        int r = (d.rssi8 >= 0 ? d.rssi8 + 4 : d.rssi8 - 4) / 8;
        if (r > best) best = r;
      }
      x["devices"] = nd;
      if (nd) x["rssi"] = best;
    }
    JsonObject sv = o["survey"].to<JsonObject>();   // (1.5.6)
    sv["on"] = set_.survey;
    sv["every_min"] = set_.surveyMin;
    sv["dwell_s"] = dwellMs() / 1000;   // (1.6.1)
    sv["ask"] = set_.surveyAsk;          // (1.6.1) the active survey, and the beacon requests sent
    sv["asked"] = asked_;
    sv["sweep"] = sweep_;
    sv["now"] = surveyCh_;
    if (lastSurveyS_) sv["ago"] = s - lastSurveyS_;
    if (set_.survey && !surveyCh_ && channel() && nextSurveyMs_) {
      uint32_t ms = (uint32_t)millis();
      sv["next_in"] = (int32_t)(nextSurveyMs_ - ms) > 0 ? (nextSurveyMs_ - ms) / 1000 : 0;
    }
    JsonArray devs = o["devices"].to<JsonArray>();
    for (size_t i = 0; i < mon().devCount(); i++) {
      const zbmon::Dev& d = mon().dev(i);
      JsonObject x = devs.add<JsonObject>();
      char a[8], p[8], e[24];
      snprintf(a, sizeof a, "0x%04x", d.addr);
      snprintf(p, sizeof p, "0x%04x", d.pan);
      // (1.5.4) not `cond ? "joining" : a`: a char[8] beside the literal's const char[8] makes that an array reference,
      // which ArduinoJson takes for a string literal and keeps by pointer - every row then showed a dead stack buffer
      if (d.addr == 0xFFFE) x["addr"] = "joining";
      else if (d.addr == zbmon::ADDR_LONG) x["addr"] = "long";   // (1.7.0) heard by its long address only
      else x["addr"] = (const char*)a;
      x["pan"] = p;
      x["mine"] = d.pan == my;
      if (d.ieee) {
        zb::ieeeStr(d.ieee, e);
        x["ieee"] = e;
      }
      nameJson(d, my, x);
      x["known"] = d.known;
      x["role"] = zbmon::roleName(d.role);
      x["frames"] = d.frames;
      x["rssi"] = (d.rssi8 >= 0 ? d.rssi8 + 4 : d.rssi8 - 4) / 8;
      x["rssi_min"] = d.rssiMin;
      x["rssi_max"] = d.rssiMax;
      x["lqi"] = d.lqi;
      x["retries"] = d.retries;
      x["ack_req"] = d.ackReq;
      x["acked"] = d.acked;
      x["joins"] = d.joins;
      x["ago"] = s - d.lastS;
      x["first"] = d.firstS;
    }
    JsonArray al = o["alerts"].to<JsonArray>();
    static zbmon::Alert buf[zbmon::MAX_ALERTS];
    size_t n = mon().alertsAfter(0, buf, zbmon::MAX_ALERTS);
    for (size_t i = n; i-- > 0;) {   // newest first
      if (!wanted(buf[i].kind)) continue;
      JsonObject x = al.add<JsonObject>();
      x["kind"] = zbmon::kindName(buf[i].kind);
      x["warn"] = zbmon::kindIsWarning(buf[i].kind);
      x["text"] = buf[i].text;
      x["at"] = buf[i].atS;
      if (buf[i].ieee) {
        char e[24];
        zb::ieeeStr(buf[i].ieee, e);
        x["ieee"] = e;
      }
    }
  }

  // x/pcap {offset}: offset 0 takes a copy of the capture; then the copy in pieces of base64
  int pcap(JsonObjectConst in, JsonObject out, String& err) {
    long off = in["offset"] | 0L;
    if (off < 0) { err = "offset"; return 400; }
    if (off == 0) {
      if (pcapBuf_) { free(pcapBuf_); pcapBuf_ = nullptr; }
      size_t total = zb::PCAP_HEADER;
      for (size_t i = 0; i < nCap_; i++) total += zb::PCAP_RECORD + cap_[(capHead_ + i) % CAP_N].n + 2u;
      pcapBuf_ = (uint8_t*)bigAlloc(total);
      if (!pcapBuf_) { err = "no memory for the capture"; return 503; }
      uint8_t* p = pcapBuf_;
      zb::pcapHeader(p);
      p += zb::PCAP_HEADER;
      for (size_t i = 0; i < nCap_; i++) {
        const Cap& c = cap_[(capHead_ + i) % CAP_N];
        zb::pcapRecord(p, c.s, c.us, c.n + 2u);
        p += zb::PCAP_RECORD;
        memcpy(p, c.d, c.n);
        uint16_t f = zb::fcs(c.d, c.n);
        if (!c.ok) f ^= 0xFFFF;   // it came damaged: so it says in Wireshark too
        p[c.n] = (uint8_t)f;
        p[c.n + 1] = (uint8_t)(f >> 8);
        p += c.n + 2u;
      }
      pcapN_ = total;
    }
    if (!pcapBuf_) { err = "ask from offset 0 first"; return 409; }
    if ((size_t)off > pcapN_) { err = "offset past the end"; return 400; }
    size_t k = pcapN_ - (size_t)off;
    if (k > 4500) k = 4500;
    char* b = (char*)bigAlloc(4 * ((k + 2) / 3) + 1);
    if (!b) { err = "no memory"; return 503; }
    radiosub::b64(pcapBuf_ + off, k, b);
    out["total"] = (uint32_t)pcapN_;
    out["offset"] = (uint32_t)off;
    out["data"] = b;
    out["frames"] = (uint32_t)nCap_;
    free(b);
    if ((size_t)off + k >= pcapN_) { free(pcapBuf_); pcapBuf_ = nullptr; }   // handed out whole
    return 200;
  }
};

Zbmon& zbmonMod() {
  static Zbmon* m = bigStatic<Zbmon>();
  return *m;
}

void Zbmon::needs(RadioNeeds& n) {
  Zbmon& z = zbmonMod();
  if (!z.enabled()) return;
  uint8_t ch = z.surveyCh_ ? z.surveyCh_ : z.channel() ? z.channel() : z.searchCh();   // (1.5.6) away on a survey
  n.zbMask |= (uint16_t)(1u << (ch - 11));
  n.zbDwellMs = (uint16_t)(z.set_.share == 0 ? 40 : z.set_.share == 2 ? 400 : 120);
  n.zbBadFcs |= z.set_.badFcs;
}

}  // namespace

Module* zbmonModule() { return &zbmonMod(); }
uint8_t zbmonChannel() { return zbmonMod().enabled() ? zbmonMod().channelNow() : 0; }

}  // namespace gw
#endif
