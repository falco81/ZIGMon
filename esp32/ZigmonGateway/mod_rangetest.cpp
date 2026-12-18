// ZIGMon ESP32 Gateway - (1.5.0) the `rangetest` submodule of the EFR32 radio: the range test between two gateways.
//
// ZIGMon radio 1.1.0 sends 802.15.4 frames of its own (PAN 0x5A47: no Zigbee network takes them) on a Zigbee channel,
// as Zigbee devices would. One gateway answers (this module on, "Answer"); the other sends probes to it and hears the
// answers: what each side heard of the other (RSSI, LQI) and what got lost each way. Carry the sending one (on a power
// bank) to where a Zigbee router or device would go: the walk test shows the link live. Nothing for ZIGMon (no
// entities): it is a tool.
#include "mod_rangetest.h"

#if GW_WITH_EFR32

#include <Preferences.h>

#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "mod_zbmon.h"
#include "radio_sub.h"

namespace gw {
namespace {

const char* const MOD = "rangetest";
const char* const NVS = "m_rangetest";
const size_t MAX_ROWS = 400;
const size_t MAX_PEERS = 8;

struct Set {
  uint8_t ver = 1;
  uint8_t channel = 0;   // 0: the Zigbee monitor's (else 15)
  bool answer = false;   // answer probes whenever the module runs
};
struct Row {             // a probe and its answer
  uint16_t n;
  bool answered;
  int8_t rssiHere, rssiThere;
  uint8_t lqiHere, lqiThere;
  uint32_t atMs;
};
struct Peer {            // a sender heard (while answering / listening)
  uint8_t id[4];
  uint32_t probes, atS;
  int8_t rssi, rssiMin, rssiMax;
  uint8_t lqi;
};

class Rangetest : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Range test"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "target"; }
  const char* parent() const override { return "efr32radio"; }
  const char* description() const override {
    return "Two gateways measure the Zigbee link between them both ways - signal, quality, losses - and a walk test shows "
           "it live where a router would go.";
  }

  void begin() override {
    Preferences p;
    if (p.begin(NVS, true)) {
      Set s;
      if (p.getBytesLength("set") == sizeof s && p.getBytes("set", &s, sizeof s) == sizeof s && s.ver == 1) set_ = s;
      p.end();
    }
    // our test id: the low 4 bytes of the gateway id (its MAC), never 0.0.0.0
    const char* g = gatewayId();
    size_t L = strlen(g);
    for (int i = 0; i < 4; i++) {
      unsigned v = 0;
      if (L >= 8) sscanf(g + L - 8 + 2 * i, "%2x", &v);
      id_[i] = (uint8_t)v;
    }
    if (!id_[0] && !id_[1] && !id_[2] && !id_[3]) id_[3] = 1;
  }
  bool start() override {
    cursor_ = 0;
    mode_ = 0;
    nRows_ = nPeers_ = 0;
    applied_ = false;
    return true;
  }
  bool stop() override {
    String e;
    if (mode_ || set_.answer) efr32::range(0, 15, 0, 0, id_, peer_, e);
    mode_ = 0;
    return true;
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    // (1.5.5) only while it is on: a module switched off says nothing of the radio
    if (enabled()) radiosub::logWhy(MOD, efr::CAP_RANGE, why_);
    else why_ = nullptr;
    if (now - tickAt_ < 100) return;
    tickAt_ = now;
    static efr::RangeEv buf[16];
    size_t n = efr32::rangeRead(&cursor_, buf, sizeof buf / sizeof buf[0]);
    Guard g;
    if (!enabled()) return;
    for (size_t i = 0; i < n; i++) take(buf[i], now);
    // answering by setting: (again) when the radio comes up
    bool ready = !*radiosub::whyText(efr::CAP_RANGE);
    if (!ready) applied_ = false;
    else if (!applied_ && !mode_ && set_.answer) {
      String e;
      applied_ = efr32::range(2, ch(), 0, 0, id_, any_, e);
    }
  }

  void describe(JsonArray) override {}
  void state(JsonObject) override {}
  bool stateOf(const char*, JsonObject) override { return false; }
  CommandResult command(const char*, const char*, JsonObjectConst) override { return CommandResult::fail(404, "no entities"); }

  void overview(JsonObject out) override {
    const char* why = radiosub::whyText(efr::CAP_RANGE);
    char t[120];
    char me[12];
    idStr(id_, me);
    if (*why) { snprintf(t, sizeof t, "Waiting: %s", why); out["level"] = "warn"; }
    else if (mode_ == 1) { snprintf(t, sizeof t, "Sending: %u of %u probes answered", (unsigned)answered(), (unsigned)sent_); out["level"] = "info"; }
    else if (mode_ == 2 || set_.answer) { snprintf(t, sizeof t, "Answering as %s on channel %u", me, (unsigned)ch()); out["level"] = "ok"; }
    else { snprintf(t, sizeof t, "Ready: this gateway is %s", me); out["level"] = "ok"; }
    out["text"] = t;
  }

  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    JsonObject c = irrf::fieldOut(f, "channel", "Channel", "select", "The Zigbee channel the test runs on: your network's measures it as it is, with its interference.");
    JsonArray co = c["options"].to<JsonArray>();
    irrf::optionOut(co, "0", "The Zigbee monitor's (else 15)");
    for (uint8_t k = 11; k <= 26; k++) {
      char v[4];
      snprintf(v, sizeof v, "%u", k);
      irrf::optionOut(co, v, v);
    }
    irrf::fieldOut(f, "answer", "Always answer", "bool", "This gateway answers the other's probes whenever the module runs (the fixed side of a walk test).");
  }
  void settingsGet(JsonObject v) override {
    v["channel"] = String(set_.channel);
    v["answer"] = set_.answer;
  }
  bool settingsSet(JsonObjectConst in, String& err) override {
    Set s = set_;
    long x = 0;
    if (!in["channel"].isNull()) {
      if (!irrf::jsonLong(in["channel"], &x) || (x && (x < 11 || x > 26))) { err = "channel: 0 or 11 to 26"; return false; }
      s.channel = (uint8_t)x;
    }
    radiosub::readBool(in, "answer", &s.answer, err);
    if (err.length()) return false;
    set_ = s;
    Preferences p;
    if (p.begin(NVS, false)) {
      p.putBytes("set", &set_, sizeof set_);
      p.end();
    }
    applied_ = false;
    if (!set_.answer && !mode_) { String e; efr32::range(0, 15, 0, 0, id_, any_, e); }
    return true;
  }

  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "status")) { statusJson(out, in["since"] | 0); return 200; }
    if (!post) { err = "POST"; return 405; }
    if (!strcmp(nm, "start")) {   // {mode: send|answer|listen|walk, count, interval_ms, peer}
      const char* m = in["mode"] | "send";
      uint8_t mode = !strcmp(m, "answer") ? 2 : !strcmp(m, "listen") ? 3 : 1;
      bool walk = !strcmp(m, "walk");
      long count = in["count"] | 100L, iv = in["interval_ms"] | 200L;
      if (walk) { count = 65000; iv = in["interval_ms"] | 300L; }
      if (mode == 1 && (count < 1 || count > 65000 || iv < 20 || iv > 10000)) { err = "count 1 to 65000, interval_ms 20 to 10000"; return 400; }
      uint8_t peer[4] = {0, 0, 0, 0};
      const char* ps = in["peer"] | "";
      if (*ps && !parseId(ps, peer)) { err = "peer: the other gateway's 8 hex digits (shown on its page), or empty for any"; return 400; }
      if (!efr32::range(mode, ch(), (uint16_t)count, (uint16_t)iv, id_, peer, err)) return 409;
      mode_ = mode;
      walk_ = walk;
      memcpy(peer_, peer, 4);
      count_ = (uint16_t)count;
      ivMs_ = (uint16_t)iv;
      if (mode == 1) { nRows_ = 0; sent_ = 0; startMs_ = (uint32_t)millis(); }
      else nPeers_ = 0;
      statusJson(out, 0);
      return 200;
    }
    if (!strcmp(nm, "stop")) {
      String e;
      efr32::range(set_.answer ? 2 : 0, ch(), 0, 0, id_, any_, e);
      mode_ = 0;
      walk_ = false;
      statusJson(out, 0);
      return 200;
    }
    err = "unknown call";
    return 404;
  }

 private:
  Set set_;
  uint8_t id_[4] = {0, 0, 0, 1}, peer_[4] = {0, 0, 0, 0}, any_[4] = {0, 0, 0, 0};
  uint8_t mode_ = 0;
  bool walk_ = false, applied_ = false;
  uint16_t count_ = 0, ivMs_ = 0, sent_ = 0;
  uint32_t cursor_ = 0, tickAt_ = 0, startMs_ = 0, endMs_ = 0;
  const char* why_ = nullptr;   // (1.5.1) what the log said last about the radio
  size_t nRows_ = 0, nPeers_ = 0;
  Peer peers_[MAX_PEERS];

  static Row* rows() {
    static Row* p = (Row*)bigAlloc(MAX_ROWS * sizeof(Row));
    return p;
  }
  static uint32_t nowS() { uint32_t u = nowUnix(); return clockSet() ? u : monoS(); }
  uint8_t ch() const {
    if (set_.channel) return set_.channel;
    uint8_t z = zbmonChannel();
    return z ? z : 15;
  }
  static void idStr(const uint8_t id[4], char out[12]) { snprintf(out, 12, "%02x%02x%02x%02x", id[0], id[1], id[2], id[3]); }
  static bool parseId(const char* s, uint8_t out[4]) {
    if (strlen(s) != 8) return false;
    for (int i = 0; i < 4; i++) {
      unsigned v;
      char b[3] = {s[2 * i], s[2 * i + 1], 0};
      char* e = nullptr;
      v = (unsigned)strtoul(b, &e, 16);
      if (*e) return false;
      out[i] = (uint8_t)v;
    }
    return out[0] || out[1] || out[2] || out[3];
  }
  uint32_t answered() const {
    uint32_t a = 0;
    for (size_t i = 0; i < nRows_; i++) a += rows()[i].answered;
    return a;
  }
  Row* rowOf(uint16_t n) {
    for (size_t i = nRows_; i-- > 0;)
      if (rows()[i].n == n) return &rows()[i];
    return nullptr;
  }

  void take(const efr::RangeEv& r, uint32_t nowMs) {
    if (r.kind == 3 && mode_ == 1 && rows()) {   // a probe sent
      sent_++;
      Row* w;
      if (nRows_ < MAX_ROWS) w = &rows()[nRows_++];
      else { memmove(rows(), rows() + 1, (MAX_ROWS - 1) * sizeof(Row)); w = &rows()[MAX_ROWS - 1]; }
      memset(w, 0, sizeof *w);
      w->n = r.n;
      w->atMs = nowMs;
    } else if (r.kind == 2 && mode_ == 1) {      // its answer
      Row* w = rowOf(r.n);
      if (w && !w->answered) {
        w->answered = true;
        w->rssiHere = r.rssi;
        w->lqiHere = r.lqi;
        w->rssiThere = r.rssiFar;
        w->lqiThere = r.lqiFar;
        if (!peer_[0] && !peer_[1] && !peer_[2] && !peer_[3]) memcpy(peer_, r.id, 4);   // "any": the first that answered
      }
    } else if (r.kind == 4 && mode_ == 1) {      // the run is over
      mode_ = 0;
      endMs_ = nowMs;
      LOGI(MOD, "range test done: %u of %u answered", (unsigned)answered(), (unsigned)sent_);
      if (set_.answer) applied_ = false;
    } else if (r.kind == 1) {                    // a probe heard (answering / listening)
      Peer* p = nullptr;
      for (size_t i = 0; i < nPeers_ && !p; i++)
        if (!memcmp(peers_[i].id, r.id, 4)) p = &peers_[i];
      if (!p) {
        if (nPeers_ >= MAX_PEERS) return;
        p = &peers_[nPeers_++];
        memset(p, 0, sizeof *p);
        memcpy(p->id, r.id, 4);
        p->rssiMin = 127;
        p->rssiMax = -128;
      }
      p->probes++;
      p->atS = nowS();
      p->rssi = r.rssi;
      p->lqi = r.lqi;
      if (r.rssi < p->rssiMin) p->rssiMin = r.rssi;
      if (r.rssi > p->rssiMax) p->rssiMax = r.rssi;
    }
  }

  void statusJson(JsonObject o, uint32_t since) {
    o["why"] = radiosub::whyText(efr::CAP_RANGE);
    char me[12], pe[12];
    idStr(id_, me);
    idStr(peer_, pe);
    o["me"] = me;
    o["channel"] = ch();
    o["mode"] = mode_ == 1 ? (walk_ ? "walk" : "send") : mode_ == 2 ? "answer" : mode_ == 3 ? "listen" : set_.answer ? "answer" : "idle";
    o["answer_always"] = set_.answer;
    if (peer_[0] || peer_[1] || peer_[2] || peer_[3]) o["peer"] = pe;
    o["count"] = count_;
    o["interval_ms"] = ivMs_;
    o["sent"] = sent_;
    uint32_t ans = answered();
    o["answered"] = ans;
    // the link both ways, over the rows: lost one way (no answer) cannot tell which way; the answer says the probe arrived
    int32_t sh = 0, st = 0;
    uint32_t lh = 0, lt = 0, k = 0;
    for (size_t i = 0; i < nRows_; i++) {
      const Row& w = rows()[i];
      if (!w.answered) continue;
      k++;
      sh += w.rssiHere;
      st += w.rssiThere;
      lh += w.lqiHere;
      lt += w.lqiThere;
    }
    if (k) {
      o["rssi_here"] = (int)(sh / (int32_t)k);
      o["rssi_there"] = (int)(st / (int32_t)k);
      o["lqi_here"] = lh / k;
      o["lqi_there"] = lt / k;
    }
    // the rows after `since` (the page keeps what it has)
    JsonArray rs = o["rows"].to<JsonArray>();
    size_t from = 0;
    while (from < nRows_ && rows()[from].n < since && since) from++;
    if (nRows_ - from > 200) from = nRows_ - 200;
    uint32_t now = (uint32_t)millis();
    for (size_t i = from; i < nRows_; i++) {
      const Row& w = rows()[i];
      if (!w.answered && now - w.atMs < 60) continue;   // its answer may still come
      JsonArray a = rs.add<JsonArray>();
      a.add(w.n);
      if (w.answered) { a.add(w.rssiThere); a.add(w.lqiThere); a.add(w.rssiHere); a.add(w.lqiHere); }
    }
    JsonArray ps = o["heard"].to<JsonArray>();
    uint32_t s = nowS();
    for (size_t i = 0; i < nPeers_; i++) {
      const Peer& p = peers_[i];
      JsonObject x = ps.add<JsonObject>();
      char id[12];
      idStr(p.id, id);
      x["id"] = id;
      x["probes"] = p.probes;
      x["rssi"] = p.rssi;
      x["rssi_min"] = p.rssiMin;
      x["rssi_max"] = p.rssiMax;
      x["lqi"] = p.lqi;
      x["ago"] = s - p.atS;
    }
  }
};

Rangetest& rangetestMod() {
  static Rangetest* m = bigStatic<Rangetest>();
  return *m;
}

}  // namespace

Module* rangetestModule() { return &rangetestMod(); }

}  // namespace gw
#endif
