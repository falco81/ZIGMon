// ZIGMon ESP32 Gateway - (1.5.0) the `gpower` submodule of the EFR32 radio: Zigbee Green Power switches (gp_logic.h).
//
// Battery-less switches (Philips Hue Tap, EnOcean PTM 215Z and the "Friends of Hue" switches, other ZGP devices) send
// a short frame for each press on the Zigbee channel. The EFR32 hears them (ZIGMon radio 1.1.0, 802.15.4 receive); no
// Zigbee coordinator is needed and nothing is sent back. Pairing: "Pair" listens for a commissioning frame (most
// switches send one when held or pressed in a pattern - its key comes with it) and adds the switch; or a switch is
// added by its SrcID (and its key, from its label or QR code). Each switch is an entity for ZIGMon:
//   gpower.<srcid>  button (input): value the last command ("toggle", "scene_2", "press_a0"); each press is an event
//                   ({"press": "toggle"}), as ZIGMon takes a gateway button's. attrs rssi, lqi, presses, at, security
#include "mod_gpower.h"

#if GW_WITH_EFR32

#include <Preferences.h>

#include "core_events.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "gp_logic.h"
#include "mod_zbmon.h"
#include "radio_sub.h"
#include "zb_frame.h"

namespace gw {
namespace {

const char* const MOD = "gpower";
const char* const NVS = "m_gpower";
const size_t MAX_DEV = 24;
const size_t MAX_HEARD = 8;
const uint32_t PAIR_MS = 120000;

struct Dev {           // as kept in NVS ("dev": sealed in a backup - it holds the keys)
  uint32_t srcId;
  char name[24];
  uint8_t key[16];
  bool hasKey, keyOk;
  uint8_t deviceId, secLevel;
};
struct Live {          // what is not kept
  gp::Seen seen;
  uint32_t presses, atS;
  int8_t rssi;
  uint8_t lqi;
  char last[20];
  bool micFail;
};
struct Heard {
  uint32_t srcId, atS, frames;
  int8_t rssi;
  uint8_t secLevel;
  bool commissioning;
  char last[20];
};
struct Set {
  uint8_t ver = 1;
  uint8_t channel = 0;   // 0: the Zigbee monitor's, else 11
  bool events = true;
};

// what a GP switch can say, for ZIGMon's list of presses
const char* const PRESSES[] = {"on", "off", "toggle", "release", "scene_0", "scene_1", "scene_2", "scene_3", "scene_4", "scene_5",
                               "scene_6", "scene_7", "press_1_of_1", "release_1_of_1", "press_1_of_2", "release_1_of_2",
                               "press_2_of_2", "release_2_of_2", "short_1_of_1", "short_1_of_2", "short_2_of_2", "press_a0",
                               "press_a1", "press_b0", "press_b1", "move_up", "move_down", "step_up", "step_down", "level_stop"};

class Gpower : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Green Power switches"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "leaf"; }
  const char* parent() const override { return "efr32radio"; }
  const char* description() const override {
    return "Battery-less Zigbee switches (Hue Tap, EnOcean PTM 215Z, Friends of Hue): each press an event for ZIGMon's "
           "rules, no Zigbee coordinator needed.";
  }

  void begin() override {
    Preferences p;
    if (p.begin(NVS, true)) {
      Set s;
      if (p.getBytesLength("set") == sizeof s && p.getBytes("set", &s, sizeof s) == sizeof s && s.ver == 1) set_ = s;
      size_t n = p.getBytesLength("dev") / sizeof(Dev);
      if (n > MAX_DEV) n = 0;
      if (n && devs()) p.getBytes("dev", devs(), n * sizeof(Dev));
      nDev_ = n;
      p.end();
    }
    efr32radioAddUser(&Gpower::needs);
  }
  bool start() override {
    cursor_ = 0;
    if (lives()) memset(lives(), 0, MAX_DEV * sizeof(Live));
    nHeard_ = 0;
    pairUntil_ = 0;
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
    if (enabled()) radiosub::logWhy(MOD, efr::CAP_ZB_RX, why_);
    else why_ = nullptr;
    if (now - tickAt_ < 100) return;
    tickAt_ = now;
    static efr::Zb buf[16];
    size_t n = efr32::zbRead(&cursor_, buf, sizeof buf / sizeof buf[0]);
    Guard g;
    if (!enabled()) return;
    if (pairUntil_ && (int32_t)(now - pairUntil_) >= 0) pairUntil_ = 0;
    for (size_t i = 0; i < n; i++)
      if (buf[i].fcsOk && buf[i].ch == channel()) take(buf[i], now);
  }

  void describe(JsonArray out) override {
    for (size_t i = 0; i < nDev_; i++) {
      char id[24];
      eid(devs()[i].srcId, id);
      JsonObject e = radiosub::entity(out, id, MOD, "button", devs()[i].name);
      e["input"] = true;
      JsonArray pr = e["presses"].to<JsonArray>();
      for (const char* p : PRESSES) pr.add(p);
      JsonArray a = e["attrs"].to<JsonArray>();
      radiosub::attr(a, "press", "Last press", "string");
      radiosub::attr(a, "presses", "Presses", "number");
      radiosub::attr(a, "at", "Pressed at", "number", "s");
      radiosub::attr(a, "rssi", "Signal", "number", "dBm");
      radiosub::attr(a, "security", "Security", "string");
    }
  }
  void state(JsonObject out) override {
    for (size_t i = 0; i < nDev_; i++) {
      char id[24];
      eid(devs()[i].srcId, id);
      fill(i, out[id].to<JsonObject>());
    }
  }
  bool stateOf(const char* id, JsonObject out) override {
    int i = byEid(id);
    if (i < 0) return false;
    fill((size_t)i, out);
    return true;
  }
  CommandResult command(const char* id, const char*, JsonObjectConst) override {
    if (byEid(id) < 0) return CommandResult::fail(404, "unknown entity");
    return CommandResult::fail(400, "a Green Power switch is pressed by hand");
  }

  void overview(JsonObject out) override {
    const char* why = radiosub::whyText(efr::CAP_ZB_RX);
    char t[120];
    if (*why) { snprintf(t, sizeof t, "Waiting: %s", why); out["level"] = "warn"; }
    else if (set_.channel && zbmonChannel() && zbmonChannel() != set_.channel) {   // (1.5.4) two channels: turns
      snprintf(t, sizeof t, "Channel %u, the Zigbee monitor's is %u: the radio takes turns between them and presses get lost",
               (unsigned)set_.channel, (unsigned)zbmonChannel());
      out["level"] = "warn";
    } else if (pairUntil_) { snprintf(t, sizeof t, "Pairing on channel %u: press or hold the switch now", (unsigned)channel()); out["level"] = "info"; }
    else if (!nDev_) { snprintf(t, sizeof t, "No switch yet: pair one"); out["level"] = "ok"; }
    else { snprintf(t, sizeof t, "%u switch%s on channel %u", (unsigned)nDev_, nDev_ == 1 ? "" : "es", (unsigned)channel()); out["level"] = "ok"; }
    out["text"] = t;
    out["count"] = (uint32_t)nDev_;
  }

  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    JsonObject c = irrf::fieldOut(f, "channel", "Channel", "select",
                                  "Where the switches send: your Zigbee network's channel (a Hue Tap follows it), or the one an "
                                  "EnOcean switch is set to (11 out of the box).");
    JsonArray co = c["options"].to<JsonArray>();
    irrf::optionOut(co, "0", "The Zigbee monitor's (else 11)");
    for (uint8_t k = 11; k <= 26; k++) {
      char v[4];
      snprintf(v, sizeof v, "%u", k);
      irrf::optionOut(co, v, v);
    }
    irrf::fieldOut(f, "events", "Presses to ZIGMon", "bool", "Each press is an event of its switch's entity, for ZIGMon's rules.");
  }
  void settingsGet(JsonObject v) override {
    v["channel"] = String(set_.channel);
    v["events"] = set_.events;
  }
  bool settingsSet(JsonObjectConst in, String& err) override {
    Set s = set_;
    long x = 0;
    if (!in["channel"].isNull()) {
      if (!irrf::jsonLong(in["channel"], &x) || (x && (x < 11 || x > 26))) { err = "channel: 0 or 11 to 26"; return false; }
      s.channel = (uint8_t)x;
      // (1.5.4) not another channel than the Zigbee monitor's while it runs: the receiver would take turns between them
      if (s.channel && s.channel != set_.channel && zbmonChannel() && zbmonChannel() != s.channel) {
        err = String("channel: the Zigbee monitor listens on ") + zbmonChannel() +
              " - another channel makes the radio take turns and presses get lost (choose its, or switch the monitor off)";
        return false;
      }
    }
    radiosub::readBool(in, "events", &s.events, err);
    if (err.length()) return false;
    set_ = s;
    Preferences p;
    if (p.begin(NVS, false)) {
      p.putBytes("set", &set_, sizeof set_);
      p.end();
    }
    efr32radioRefresh();
    return true;
  }

  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "status")) { statusJson(out); return 200; }
    if (!post) { err = "POST"; return 405; }
    if (!strcmp(nm, "pair")) {   // {on}
      bool on = in["on"] | true;
      if (on && *radiosub::whyText(efr::CAP_ZB_RX)) { err = radiosub::whyText(efr::CAP_ZB_RX); return 409; }
      pairUntil_ = on ? ((uint32_t)millis() + PAIR_MS) | 1 : 0;
      statusJson(out);
      return 200;
    }
    uint32_t src = 0;
    const char* s = in["srcid"] | "";
    char* end = nullptr;
    unsigned long v = strtoul(s, &end, 16);
    bool haveSrc = *s && !*end && v && v < 0xFFFFFFFFul;
    if (haveSrc) src = (uint32_t)v;
    if (!strcmp(nm, "add")) {    // {srcid, name?, key?}
      if (!haveSrc) { err = "srcid: 8 hex digits, as on the switch's label (not 00000000)"; return 400; }
      uint8_t key[16];
      const char* k = in["key"] | "";
      bool hasKey = *k;
      if (hasKey && !gp::parseKey(k, key)) { err = "key: 32 hex digits"; return 400; }
      const char* n = in["name"] | "";
      int i = addDev(src, *n ? n : nullptr, hasKey ? key : nullptr, hasKey, 0, 0);
      memset(key, 0, sizeof key);
      if (i < 0) { err = "24 switches at most"; return 409; }
      statusJson(out);
      return 200;
    }
    int i = haveSrc ? byId(src) : -1;
    if (i < 0) { err = "no such switch"; return 404; }
    Dev& d = devs()[i];
    if (!strcmp(nm, "remove")) {
      char id[24];
      eid(d.srcId, id);
      events::emitEntity(id, "removed");
      devs()[i] = devs()[nDev_ - 1];
      lives()[i] = lives()[nDev_ - 1];
      nDev_--;
      save();
      statusJson(out);
      return 200;
    }
    if (!strcmp(nm, "rename")) {
      const char* n = in["name"] | "";
      if (!*n || strlen(n) > 23) { err = "name: 1 to 23 characters"; return 400; }
      snprintf(d.name, sizeof d.name, "%s", n);
      save();
      char id[24];
      eid(d.srcId, id);
      events::emitEntity(id, "added");   // its name changed: described again
      statusJson(out);
      return 200;
    }
    if (!strcmp(nm, "key")) {   // {srcid, key}: "" removes it
      const char* k = in["key"] | "";
      if (!*k) { memset(d.key, 0, 16); d.hasKey = d.keyOk = false; }
      else if (!gp::parseKey(k, d.key)) { err = "key: 32 hex digits"; return 400; }
      else { d.hasKey = true; d.keyOk = false; lives()[i].micFail = false; }
      save();
      statusJson(out);
      return 200;
    }
    err = "unknown call";
    return 404;
  }

  static void needs(RadioNeeds& n);

 private:
  Set set_;
  size_t nDev_ = 0, nHeard_ = 0;
  uint32_t cursor_ = 0, tickAt_ = 0, pairUntil_ = 0;
  const char* why_ = nullptr;   // (1.5.1) what the log said last about the radio
  Heard heard_[MAX_HEARD];

  static Dev* devs() {
    static Dev* p = (Dev*)bigAlloc(MAX_DEV * sizeof(Dev));
    return p;
  }
  static Live* lives() {
    static Live* p = (Live*)bigAlloc(MAX_DEV * sizeof(Live));
    return p;
  }
  static uint32_t nowS() { uint32_t u = nowUnix(); return clockSet() ? u : monoS(); }
  uint8_t channel() const {
    if (set_.channel) return set_.channel;
    uint8_t z = zbmonChannel();
    return z ? z : 11;
  }
  static void eid(uint32_t src, char out[24]) { snprintf(out, 24, "gpower.%08lx", (unsigned long)src); }
  int byId(uint32_t src) const {
    for (size_t i = 0; i < nDev_; i++)
      if (devs()[i].srcId == src) return (int)i;
    return -1;
  }
  int byEid(const char* id) const {
    if (strncmp(id, "gpower.", 7)) return -1;
    char* end = nullptr;
    unsigned long v = strtoul(id + 7, &end, 16);
    return *end ? -1 : byId((uint32_t)v);
  }
  void save() {
    Preferences p;
    if (!p.begin(NVS, false)) return;
    if (nDev_) p.putBytes("dev", devs(), nDev_ * sizeof(Dev));
    else p.remove("dev");
    p.end();
  }
  int addDev(uint32_t src, const char* name, const uint8_t* key, bool keyOk, uint8_t devId, uint8_t sec) {
    if (!devs() || !lives()) return -1;
    int i = byId(src);
    bool fresh = i < 0;
    if (fresh) {
      if (nDev_ >= MAX_DEV) return -1;
      i = (int)nDev_++;
      memset(&devs()[i], 0, sizeof(Dev));
      memset(&lives()[i], 0, sizeof(Live));
      devs()[i].srcId = src;
      snprintf(devs()[i].name, sizeof devs()[i].name, "Switch %04lx", (unsigned long)(src & 0xFFFF));
    }
    Dev& d = devs()[i];
    if (name) snprintf(d.name, sizeof d.name, "%s", name);
    if (key) { memcpy(d.key, key, 16); d.hasKey = true; d.keyOk = keyOk; }
    if (devId) d.deviceId = devId;
    if (sec) d.secLevel = sec;
    save();
    for (size_t h = 0; h < nHeard_; h++)   // no longer a stranger
      if (heard_[h].srcId == src) { heard_[h] = heard_[--nHeard_]; break; }
    char id[24];
    eid(src, id);
    events::emitEntity(id, "added");
    LOGI(MOD, "switch %08lx %s%s", (unsigned long)src, fresh ? "added" : "updated", key ? (keyOk ? " with its key" : " with a key to confirm") : "");
    return i;
  }

  void take(const efr::Zb& z, uint32_t nowMs) {
    gp::Frame f;
    if (!gp::parse(z.d, z.n, &f)) return;
    int i = byId(f.srcId);
    uint8_t cmd[efr::MAX_ZB_FRAME];
    if (i < 0) {   // a stranger: learned while pairing, else remembered to be added
      bool comm = false;
      gp::Commissioning c;
      memset(&c, 0, sizeof c);
      if (f.secLevel < 3 && f.cmdLen && z.d[f.cmdOff] == gp::CMD_COMMISSIONING)
        comm = gp::parseCommissioning(f.srcId, z.d + f.cmdOff + 1, f.cmdLen - 1u, &c);
      if (pairUntil_ && (comm || f.secLevel == 0)) {
        int k = addDev(f.srcId, nullptr, c.hasKey ? c.key : nullptr, c.keyOk, c.deviceId, comm ? (uint8_t)(c.secLevelCap ? c.secLevelCap : f.secLevel) : f.secLevel);
        memset(&c, 0, sizeof c);
        if (k >= 0) {
          pairUntil_ = 0;   // one at a time
          gp::fresh(&lives()[k].seen, f, nowMs);
        }
        return;
      }
      memset(&c, 0, sizeof c);
      noteStranger(f, z, comm);
      return;
    }
    Dev& d = devs()[i];
    Live& l = lives()[i];
    l.rssi = z.rssi;
    l.lqi = z.lqi;
    if (f.secLevel && f.secLevel != d.secLevel) d.secLevel = f.secLevel;
    if (!gp::open(z.d, f, d.hasKey ? d.key : nullptr, cmd)) {   // no key, or not its key: not taken
      l.micFail = true;
      return;
    }
    if (f.secLevel >= 2 && !d.keyOk) { d.keyOk = true; save(); LOGI(MOD, "switch %08lx: its key works", (unsigned long)d.srcId); }
    l.micFail = false;
    if (!gp::fresh(&l.seen, f, nowMs)) return;   // a repeat (or a replay)
    if (cmd[0] == gp::CMD_COMMISSIONING) {       // held again: its key may have changed
      gp::Commissioning c;
      if (gp::parseCommissioning(f.srcId, cmd + 1, f.cmdLen - 1u, &c) && c.hasKey && (!d.hasKey || memcmp(c.key, d.key, 16))) {
        memcpy(d.key, c.key, 16);
        d.hasKey = true;
        d.keyOk = c.keyOk;
        save();
      }
      memset(&c, 0, sizeof c);
      return;
    }
    if (cmd[0] >= 0xA0) return;   // reports and the commissioning kind: not presses
    gp::commandName(cmd[0], cmd + 1, f.cmdLen - 1u, l.last, sizeof l.last);
    l.presses++;
    l.atS = nowS();
    char id[24];
    eid(d.srcId, id);
    if (set_.events) {
      char extra[44];
      snprintf(extra, sizeof extra, "{\"press\":\"%s\"}", l.last);
      events::emitEntityWith(id, "press", extra);
    } else {
      events::emitEntity(id, "state");
    }
  }

  void noteStranger(const gp::Frame& f, const efr::Zb& z, bool comm) {
    size_t i = 0;
    for (; i < nHeard_ && heard_[i].srcId != f.srcId; i++) {}
    if (i == nHeard_) {
      if (nHeard_ < MAX_HEARD) nHeard_++;
      else {   // the one heard longest ago goes
        i = 0;
        for (size_t k = 1; k < nHeard_; k++)
          if (heard_[k].atS < heard_[i].atS) i = k;
      }
      memset(&heard_[i], 0, sizeof heard_[i]);
      heard_[i].srcId = f.srcId;
    }
    Heard& h = heard_[i];
    h.atS = nowS();
    h.frames++;
    h.rssi = z.rssi;
    h.secLevel = f.secLevel;
    h.commissioning |= comm;
    if (f.secLevel < 3 && f.cmdLen) gp::commandName(z.d[f.cmdOff], z.d + f.cmdOff + 1, f.cmdLen - 1u, h.last, sizeof h.last);
    else snprintf(h.last, sizeof h.last, "encrypted");
  }

  void fill(size_t i, JsonObject st) {
    const Dev& d = devs()[i];
    const Live& l = lives()[i];
    st["available"] = !*radiosub::whyText(efr::CAP_ZB_RX);
    st["busy"] = false;
    if (l.presses) st["value"] = l.last;
    else st["value"] = nullptr;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (l.presses) { a["press"] = l.last; a["at"] = l.atS; a["rssi"] = l.rssi; }
    else { a["press"] = nullptr; a["at"] = nullptr; a["rssi"] = nullptr; }
    a["presses"] = l.presses;
    a["security"] = d.secLevel >= 3 ? "encrypted" : d.secLevel == 2 ? "signed" : "none";
    st["last"] = nullptr;
  }

  void statusJson(JsonObject o) {
    const char* why = radiosub::whyText(efr::CAP_ZB_RX);
    o["why"] = why;
    o["channel"] = channel();
    o["channel_from"] = set_.channel ? "set" : zbmonChannel() ? "zbmon" : "default";
    uint32_t now = (uint32_t)millis();
    o["pairing"] = pairUntil_ ? (uint32_t)((pairUntil_ - now) / 1000) : 0;
    JsonArray ds = o["switches"].to<JsonArray>();
    uint32_t s = nowS();
    for (size_t i = 0; i < nDev_; i++) {
      const Dev& d = devs()[i];
      const Live& l = lives()[i];
      JsonObject x = ds.add<JsonObject>();
      char src[12], id[24];
      snprintf(src, sizeof src, "%08lx", (unsigned long)d.srcId);
      eid(d.srcId, id);
      x["srcid"] = src;
      x["entity"] = id;
      x["name"] = d.name;
      x["kind"] = gp::deviceName(d.deviceId);
      x["security"] = d.secLevel >= 3 ? "encrypted" : d.secLevel == 2 ? "signed" : "none";
      x["key"] = !d.hasKey ? "none" : d.keyOk ? "ok" : "unconfirmed";
      if (d.hasKey) {   // (secrets) never the key: its last 2 hex digits for an admin to tell keys apart
        char t[4];
        snprintf(t, sizeof t, "%02x", d.key[15]);
        x["key_end"] = t;
      }
      x["mic_fail"] = l.micFail;
      x["presses"] = l.presses;
      if (l.presses) { x["last"] = l.last; x["ago"] = s - l.atS; x["rssi"] = l.rssi; x["lqi"] = l.lqi; }
    }
    JsonArray hs = o["heard"].to<JsonArray>();
    for (size_t i = 0; i < nHeard_; i++) {
      const Heard& h = heard_[i];
      JsonObject x = hs.add<JsonObject>();
      char src[12];
      snprintf(src, sizeof src, "%08lx", (unsigned long)h.srcId);
      x["srcid"] = src;
      x["frames"] = h.frames;
      x["ago"] = s - h.atS;
      x["rssi"] = h.rssi;
      x["security"] = h.secLevel >= 3 ? "encrypted" : h.secLevel == 2 ? "signed" : "none";
      x["last"] = h.last;
      x["commissioning"] = h.commissioning;
    }
  }
};

Gpower& gpowerMod() {
  static Gpower* m = bigStatic<Gpower>();
  return *m;
}

void Gpower::needs(RadioNeeds& n) {
  Gpower& g = gpowerMod();
  if (!g.enabled()) return;
  n.zbMask |= (uint16_t)(1u << (g.channel() - 11));
  // (1.5.4) long 802.15.4 turns: a switch sends each press a few times within milliseconds, so a press that falls
  // into the Bluetooth turn is lost - with 400 ms against Bluetooth's ~90 ms the receiver is on Zigbee 4/5 of the time
  if (n.zbDwellMs < 400) n.zbDwellMs = 400;
}

}  // namespace

Module* gpowerModule() { return &gpowerMod(); }

}  // namespace gw
#endif
