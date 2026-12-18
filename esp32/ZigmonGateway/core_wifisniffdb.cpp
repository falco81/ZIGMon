// ZIGMon ESP32 Gateway - what the Wi-Fi sniffer knows (see core_wifisniffdb.h). Portable.
#include "core_wifisniffdb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace gw {
namespace wsniff {

namespace {
const uint8_t ZERO[6] = {0, 0, 0, 0, 0, 0};
const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
inline bool same(const uint8_t* a, const uint8_t* b) { return memcmp(a, b, 6) == 0; }
inline bool zero(const uint8_t* a) { return same(a, ZERO); }
void cpy(char* d, size_t cap, const char* s) {
  size_t i = 0;
  for (; s && s[i] && i + 1 < cap; i++) d[i] = s[i];
  d[i] = 0;
}
}  // namespace

const char* alertName(uint8_t k) {
  static const char* const N[N_ALERT_KINDS] = {"deauth_flood", "disassoc_flood", "beacon_flood", "evil_twin",
                                               "weak_twin", "new_ap", "probe_flood", "eapol",
                                               "own_deauth", "spoofed_deauth", "jamming", "jamming_over"};
  return k < N_ALERT_KINDS ? N[k] : "?";
}

const char* alertLevel(uint8_t k) {
  switch (k) {
    case A_DEAUTH: case A_DISASSOC: case A_WEAK_TWIN: case A_OWN_DEAUTH: case A_SPOOF_DEAUTH: case A_JAMMING: return "crit";
    case A_BEACON_FLOOD: case A_EVIL_TWIN: case A_PROBE_FLOOD: case A_JAMMING_OVER: return "warn";
    default: return "info";
  }
}

// ---- Detector ---------------------------------------------------------------------------------------

void Detector::reset() { memset(s_, 0, sizeof s_); }

bool Detector::hit(const uint8_t key[6], uint32_t nowMs, uint16_t threshold, uint32_t holdMs, uint32_t* count) {
  Slot* s = nullptr;
  Slot* oldest = nullptr;
  for (auto& x : s_)
    if (x.used && same(x.key, key)) { s = &x; break; }
  if (!s)
    for (auto& x : s_) {
      if (!x.used) { oldest = &x; break; }
      if (!oldest || (int32_t)(x.start - oldest->start) < 0) oldest = &x;
    }
  if (!s) {
    s = oldest;
    memset(s, 0, sizeof *s);
    memcpy(s->key, key, 6);
    s->used = true;
    s->start = nowMs;
  }
  if (nowMs - s->start >= WINDOW_MS) {
    s->start = nowMs;
    s->count = 0;
  }
  s->count++;
  if (count) *count = s->count;
  if (!threshold || s->count < threshold) return false;
  if (s->fired && nowMs - s->firedAt < holdMs) return false;
  s->fired = true;
  s->firedAt = nowMs;
  return true;
}

// ---- Hopper -----------------------------------------------------------------------------------------

void Hopper::configure(const uint8_t* channels, size_t n, uint16_t dwellMs, uint8_t fixed) {
  n_ = 0;
  for (size_t i = 0; i < n && n_ < MAX_CH; i++)
    if (channels[i] >= 1 && channels[i] <= MAX_CH) ch_[n_++] = channels[i];
  dwell_ = dwellMs < 50 ? 50 : dwellMs;
  fixed_ = fixed <= MAX_CH ? fixed : 0;
  i_ = 0;
  started_ = false;
  cur_ = fixed_ ? fixed_ : n_ ? ch_[0] : 1;
}

bool Hopper::due(uint32_t nowMs, uint8_t* next) {
  if (!started_) {   // the first call: go to the first channel now
    started_ = true;
    since_ = nowMs;
    *next = cur_;
    return true;
  }
  if (!hopping() || nowMs - since_ < dwell_) return false;
  i_ = (i_ + 1) % n_;
  cur_ = ch_[i_];
  since_ = nowMs;
  *next = cur_;
  return true;
}

size_t parseChannels(const char* s, uint8_t maxCh, uint8_t out[MAX_CH]) {
  bool on[MAX_CH + 1] = {};
  if (!s) return 0;
  const char* p = s;
  while (*p) {
    while (*p == ' ' || *p == ',' || *p == ';') p++;
    if (!*p) break;
    char* e;
    long a = strtol(p, &e, 10);
    if (e == p) return 0;
    long b = a;
    p = e;
    while (*p == ' ') p++;
    if (*p == '-') {
      p++;
      b = strtol(p, &e, 10);
      if (e == p) return 0;
      p = e;
    }
    if (a < 1 || b < a || b > maxCh) return 0;
    for (long c = a; c <= b; c++) on[c] = true;
    while (*p == ' ') p++;
    if (*p && *p != ',' && *p != ';') return 0;
  }
  size_t n = 0;
  for (uint8_t c = 1; c <= maxCh && c <= MAX_CH; c++)
    if (on[c]) out[n++] = c;
  return n;
}

uint8_t maxChannelFor(const char* cc) {
  if (!cc || !cc[0]) return 13;
  if (cc[0] == 'J' && cc[1] == 'P') return 14;
  if ((cc[0] == 'U' && cc[1] == 'S') || (cc[0] == 'C' && cc[1] == 'A') || (cc[0] == 'T' && cc[1] == 'W')) return 11;
  return 13;
}

// ---- Db: setup -----------------------------------------------------------------------------------------

void Db::init(Ap* aps, size_t maxAps, Station* stas, size_t maxStas, const Config& cfg) {
  aps_ = aps;
  maxAps_ = aps ? maxAps : 0;
  stas_ = stas;
  maxStas_ = stas ? maxStas : 0;
  cfg_ = cfg;
  memset(tr_, 0, sizeof tr_);
  trChanged_ = 0;
  clear();
}

// (1.5.5) "Clear" on the Alerts card: the alerts and their counts forgotten, nothing else (what is heard stays); none
// of them goes to ZIGMon any more
size_t Db::forgetAlerts() {
  size_t n = nAlerts_;
  memset(ring_, 0, sizeof ring_);
  head_ = nAlerts_ = 0;
  outSeq_ = seq_;
  memset(perKind_, 0, sizeof perKind_);
  return n;
}

void Db::clear() {
  if (aps_) memset(aps_, 0, sizeof(Ap) * maxAps_);
  if (stas_) memset(stas_, 0, sizeof(Station) * maxStas_);
  memset(ch_, 0, sizeof ch_);
  memset(learned_, 0, sizeof learned_);
  nLearned_ = 0;
  memset(bestRank_, 0, sizeof bestRank_);
  memset(pmfReq_, 0, sizeof pmfReq_);
  memset(ring_, 0, sizeof ring_);
  head_ = nAlerts_ = 0;
  outSeq_ = seq_;
  memset(perKind_, 0, sizeof perKind_);
  deauth_.reset();
  disassoc_.reset();
  probe_.reset();
  ownDeauth_.reset();
  spoof_.reset();
  jam_.reset();
  jamSynced_ = false;
  memset(held_, 0, sizeof held_);
  deauthAll_ = disAll_ = newAps_ = 0;
  eapol_ = frames_ = apEvicted_ = staEvicted_ = 0;
}

void Db::setConfig(const Config& cfg) {
  cfg_ = cfg;
  remark();
}

void Db::remark() {
  memset(bestRank_, 0, sizeof bestRank_);
  memset(pmfReq_, 0, sizeof pmfReq_);
  for (size_t i = 0; i < maxAps_; i++) {
    Ap& a = aps_[i];
    if (!a.used) continue;
    uint8_t ap = OWN_NO_AP;
    uint8_t ov = ownVerdict(a.bssid, a.info.ssid, a.info.sec, a.info.pmfRequired, &ap);
    a.own = ov == 1;
    a.ownAp = a.own ? ap : OWN_NO_AP;
    int w = watchIndex(a.info.ssid);
    a.trusted = w >= 0 && (ov == 1 || (ov == 0 && trusted(a.bssid)));
    if (a.trusted) {
      uint8_t r = (uint8_t)(secRank(a.info.sec) + 1);
      if (r > bestRank_[w]) bestRank_[w] = r;
      pmfReq_[w] = pmfReq_[w] || a.info.pmfRequired;
    }
  }
}

size_t Db::setOwn(const OwnNet* own) {
  own_ = own && own->have() ? own : nullptr;
  remark();
  if (!own_) return 0;
  size_t n = 0;
  for (size_t i = 0; i < nAlerts_; i++) {
    Alert& a = ring_[(head_ + MAX_ALERTS - 1 - i) % MAX_ALERTS];
    if (a.cleared || (a.kind != A_EVIL_TWIN && a.kind != A_NEW_AP)) continue;
    const Ap* ap = findAp(a.mac);
    bool pmf = ap ? ap->info.pmfRequired : true;
    if (ownVerdict(a.mac, a.ssid, a.sec, pmf) == 1) {
      a.cleared = 1;
      if (a.kind < N_ALERT_KINDS && perKind_[a.kind]) perKind_[a.kind]--;   // (1.5.5) the tiles count what stands
      n++;
    }
  }
  return n;
}

size_t Db::ownHeard() const {
  size_t n = 0;
  for (size_t i = 0; i < maxAps_; i++) n += aps_[i].used && aps_[i].own;
  return n;
}

uint8_t Db::ownVerdict(const uint8_t bssid[6], const char* ssid, uint8_t sec, bool pmfRequired, uint8_t* ap) const {
  if (!own_ || !own_->have()) return 0;
  const OwnBssid* m = own_->match(bssid);
  if (!m) return 0;
  if (ap) *ap = m->ap;
  if (!ssid || !ssid[0]) return 1;           // a hidden SSID on your access point: yours (nothing to compare)
  int si = own_->ssidIndex(ssid);
  if (si < 0) return 0;                       // a name that is not one of your networks
  const OwnSsid* o = own_->ssid((size_t)si);
  uint8_t fl = secFloor(o->sec, true);
  if (fl != 0xFF && secRank(sec) < fl) return 2;
  if (o->pmfRequired && !pmfRequired) return 2;
  return 1;
}

void Db::started(uint32_t nowS) { startS_ = nowS; }

void Db::learn(const uint8_t bssid[6]) {
  if (trusted(bssid)) return;
  if (nLearned_ < MAX_TRUST) memcpy(learned_[nLearned_++], bssid, 6);
}

void Db::trustOwn(const uint8_t bssid[6]) {
  if (bssid && !zero(bssid)) learn(bssid);
}

bool Db::trusted(const uint8_t bssid[6]) const {
  for (uint8_t i = 0; i < cfg_.nTrust && i < MAX_TRUST; i++)
    if (same(cfg_.trust[i], bssid)) return true;
  for (uint8_t i = 0; i < nLearned_; i++)
    if (same(learned_[i], bssid)) return true;
  return false;
}

int Db::watchIndex(const char* ssid) const {
  if (!ssid || !ssid[0]) return -1;
  for (size_t i = 0; i < MAX_WATCH; i++)
    if (cfg_.watch[i][0] && strcmp(cfg_.watch[i], ssid) == 0) return (int)i;
  if (cfg_.watchOwn && own_ && own_->have()) {   // (18.5) the SSIDs of ZIGMon's description
    int k = own_->ssidIndex(ssid);
    if (k >= 0) return (int)MAX_WATCH + k;
  }
  return -1;
}

bool Db::watched(const char* ssid) const { return watchIndex(ssid) >= 0; }

// ---- Db: tables ------------------------------------------------------------------------------------------

Ap* Db::apFor(const uint8_t bssid[6], uint32_t nowS, bool create, bool* isNew) {
  *isNew = false;
  Ap* freeA = nullptr;
  Ap* oldest = nullptr;
  for (size_t i = 0; i < maxAps_; i++) {
    Ap& a = aps_[i];
    if (a.used && same(a.bssid, bssid)) return &a;
    if (!a.used) { if (!freeA) freeA = &a; }
    else if (!oldest || (int32_t)(a.lastS - oldest->lastS) < 0) oldest = &a;
  }
  if (!create || !maxAps_) return nullptr;
  Ap* a = freeA;
  if (!a) { a = oldest; apEvicted_++; }
  memset(a, 0, sizeof *a);
  memcpy(a->bssid, bssid, 6);
  a->used = true;
  a->firstS = a->lastS = nowS;
  *isNew = true;
  return a;
}

Station* Db::staFor(const uint8_t mac[6], uint32_t nowS, bool create) {
  Station* freeS = nullptr;
  Station* oldest = nullptr;
  for (size_t i = 0; i < maxStas_; i++) {
    Station& s = stas_[i];
    if (s.used && same(s.mac, mac)) return &s;
    if (!s.used) { if (!freeS) freeS = &s; }
    else if (!oldest || (int32_t)(s.lastS - oldest->lastS) < 0) oldest = &s;
  }
  if (!create || !maxStas_ || isMulticast(mac) || zero(mac)) return nullptr;
  bool tmp;
  if (const_cast<Db*>(this)->apFor(mac, nowS, false, &tmp)) return nullptr;   // an access point is not a station
  Station* s = freeS;
  if (!s) { s = oldest; staEvicted_++; }
  memset(s, 0, sizeof *s);
  memcpy(s->mac, mac, 6);
  s->used = true;
  s->firstS = s->lastS = nowS;
  return s;
}

const Ap* Db::findAp(const uint8_t bssid[6]) const {
  for (size_t i = 0; i < maxAps_; i++)
    if (aps_[i].used && same(aps_[i].bssid, bssid)) return &aps_[i];
  return nullptr;
}

const Station* Db::findStation(const uint8_t mac[6]) const {
  for (size_t i = 0; i < maxStas_; i++)
    if (stas_[i].used && same(stas_[i].mac, mac)) return &stas_[i];
  return nullptr;
}

size_t Db::apCount() const {
  size_t n = 0;
  for (size_t i = 0; i < maxAps_; i++) n += aps_[i].used;
  return n;
}

size_t Db::stationCount() const {
  size_t n = 0;
  for (size_t i = 0; i < maxStas_; i++) n += stas_[i].used;
  return n;
}

size_t Db::stationSummary(bool share, size_t* randomised, char* macs, size_t macsCap, char* probes, size_t probesCap) const {
  size_t n = 0, rnd = 0, ml = 0, pl = 0;
  if (macsCap) macs[0] = 0;
  if (probesCap) probes[0] = 0;
  for (size_t i = 0; i < maxStas_; i++) {
    const Station& s = stas_[i];
    if (!s.used) continue;
    n++;
    rnd += isRandomised(s.mac);
    if (!share) continue;
    char m[18];
    macStr(s.mac, m);
    if (ml + 18 + 1 < macsCap) ml += (size_t)snprintf(macs + ml, macsCap - ml, "%s%s", ml ? "," : "", m);
    for (uint8_t k = 0; k < s.nProbes && k < PROBES_PER_STA; k++) {
      const char* p = s.probes[k];
      size_t L = strlen(p);
      bool have = false;
      for (const char* q = probes; pl && (q = strstr(q, p)) != nullptr; q++)
        if ((q == probes || q[-1] == ',') && (q[L] == ',' || q[L] == 0)) { have = true; break; }
      if (!have && L && pl + L + 2 < probesCap) pl += (size_t)snprintf(probes + pl, probesCap - pl, "%s%s", pl ? "," : "", p);
    }
  }
  if (randomised) *randomised = rnd;
  return n;
}

// ---- Db: alerts -------------------------------------------------------------------------------------------

bool Db::held(uint8_t kind, const uint8_t* mac, uint32_t nowMs) {
  const uint8_t* k = mac ? mac : ZERO;
  Held* slot = nullptr;
  Held* oldest = nullptr;
  for (auto& x : held_)
    if (x.used && x.kind == kind && same(x.mac, k)) { slot = &x; break; }
  if (!slot)
    for (auto& x : held_) {
      if (!x.used) { oldest = &x; break; }
      if (!oldest || (int32_t)(x.atMs - oldest->atMs) < 0) oldest = &x;
    }
  if (slot && nowMs - slot->atMs < cfg_.holdS * 1000u) return true;
  if (!slot) slot = oldest;
  slot->used = true;
  slot->kind = kind;
  memcpy(slot->mac, k, 6);
  slot->atMs = nowMs;
  return false;
}

void Db::raise(uint8_t kind, uint8_t ch, const uint8_t* mac, const uint8_t* target, uint32_t count, const char* ssid,
               uint8_t sec, uint32_t nowS, uint32_t unixS, uint32_t nowMs) {
  (void)nowMs;
  Alert& a = ring_[head_];
  memset(&a, 0, sizeof a);
  a.seq = ++seq_;
  a.at = unixS;
  a.mono = nowS;
  a.kind = kind;
  a.channel = ch;
  if (mac) memcpy(a.mac, mac, 6);
  if (target) memcpy(a.target, target, 6);
  a.count = count;
  cpy(a.ssid, sizeof a.ssid, ssid);
  a.sec = sec;
  head_ = (head_ + 1) % MAX_ALERTS;
  if (nAlerts_ < MAX_ALERTS) nAlerts_++;
  if (kind < N_ALERT_KINDS) perKind_[kind]++;
}

Alert* Db::newest() { return &ring_[(head_ + MAX_ALERTS - 1) % MAX_ALERTS]; }

const Alert* Db::alert(size_t i) const {
  if (i >= nAlerts_) return nullptr;
  return &ring_[(head_ + MAX_ALERTS - 1 - i) % MAX_ALERTS];
}

bool Db::takeOutgoing(uint32_t nowS, Alert* out) {
  if (nowS - outWinS_ >= 60) {
    outWinS_ = nowS;
    outInWin_ = 0;
  }
  // overwritten in the ring before they went out: lost (counted)
  const Alert* oldest = nAlerts_ ? alert(nAlerts_ - 1) : nullptr;
  if (oldest && (int32_t)(oldest->seq - outSeq_) > 1) {
    outDropped_ += oldest->seq - outSeq_ - 1;
    outSeq_ = oldest->seq - 1;
  }
  for (size_t i = nAlerts_; i-- > 0;) {   // the oldest first
    const Alert* a = alert(i);
    if ((int32_t)(a->seq - outSeq_) <= 0) continue;
    if (strcmp(alertLevel(a->kind), "info") == 0 || a->cleared) { outSeq_ = a->seq; continue; }
    if (outInWin_ >= cfg_.maxOutPerMin) return false;   // the rest waits for the next minute
    outSeq_ = a->seq;
    outInWin_++;
    *out = *a;
    return true;
  }
  return false;
}

// ---- Db: frames -------------------------------------------------------------------------------------------

void Db::seenMac(const uint8_t* mac, int8_t rssi, uint32_t nowS) {
  if (!mac) return;
  for (size_t i = 0; i < MAX_TRACK; i++) {
    Track& t = tr_[i];
    if (!t.used || !same(t.mac, mac)) continue;
    t.lastS = nowS ? nowS : 1;
    t.rssi = rssi;
    if (!t.here) {
      t.here = true;
      trChanged_ |= (uint8_t)(1u << i);
    }
  }
}

void Db::onListen(uint8_t ch, uint32_t us) {
  if (ch >= 1 && ch <= MAX_CH) ch_[ch].listenUs += us;
}

void Db::onBeacon(const Meta& m, const Header& h, const uint8_t* f, size_t n, uint32_t nowS, uint32_t unixS) {
  ApInfo info;
  if (!parseBeacon(f, n, &info)) return;
  if (!info.channel) info.channel = m.channel;
  const bool beacon = h.subtype == ST_BEACON;
  bool isNew;
  Ap* a = apFor(h.a3, nowS, true, &isNew);
  if (!a) return;
  if (isNew) {
    a->info = info;
    a->dwellAtFirstMs = (uint32_t)(ch_[info.channel <= MAX_CH ? info.channel : 0].listenUs / 1000);
    a->rssiMin = a->rssiMax = m.rssi;
    if (m.ms - newApsStart_ >= WINDOW_MS) { newApsStart_ = m.ms; newAps_ = 0; }
    newAps_++;
    if (cfg_.beaconFlood && newAps_ >= cfg_.beaconFlood && !held(A_BEACON_FLOOD, nullptr, m.ms))
      raise(A_BEACON_FLOOD, m.channel, nullptr, nullptr, newAps_, nullptr, 0, nowS, unixS, m.ms);
  } else if (beacon) {
    char keep[33];
    memcpy(keep, a->info.ssid, sizeof keep);
    a->info = info;
    if (info.hidden && a->revealed) memcpy(a->info.ssid, keep, sizeof keep);
  } else if (a->info.hidden && !info.hidden) {   // a probe response names a hidden network
    a->revealed = true;
    memcpy(a->info.ssid, info.ssid, sizeof info.ssid);
  } else if (!a->info.hidden) {
    a->info = info;
  }
  a->rssi16 = smoothRssi(a->rssi16, m.rssi, isNew);
  a->rssiLast = m.rssi;
  if (m.rssi < a->rssiMin) a->rssiMin = m.rssi;
  if (m.rssi > a->rssiMax) a->rssiMax = m.rssi;
  a->lastS = nowS;
  a->frames++;
  if (beacon) {
    a->beacons++;
    if (m.channel <= MAX_CH) ch_[m.channel].beacons++;
  }
  // the security monitor: your SSIDs on other BSSIDs
  const char* name = a->info.ssid;
  uint8_t ownAp = OWN_NO_AP;
  // (18.5) ZIGMon's description of your network: 1 yours, 2 your BSSID with weaker security than configured
  const uint8_t ov = ownVerdict(a->bssid, name, a->info.sec, a->info.pmfRequired, &ownAp);
  a->own = ov == 1;
  a->ownAp = a->own ? ownAp : OWN_NO_AP;
  if (a->own) {   // (18.6) for the jamming detector and the spoofed-deauth check
    if (beacon && m.channel <= MAX_CH) ch_[m.channel].ownBeacons++;
    if (!beacon) {
      a->seq = h.seq;
      a->seqMs = m.ms ? m.ms : 1;
    }
  }
  const int ownSsid = own_ ? own_->ssidIndex(name) : -1;
  int w = watchIndex(name);
  if (w >= 0) {
    bool tr = ov == 1 || (ov == 0 && trusted(a->bssid));
    // learned only while nothing says otherwise: not your SSIDs ZIGMon described (their BSSIDs are known)
    if (!tr && ov == 0 && ownSsid < 0 && cfg_.nTrust == 0 && nowS - startS_ < cfg_.learnS) {
      learn(a->bssid);
      tr = true;
    }
    a->trusted = tr;
    if (tr) {
      uint8_t r = (uint8_t)(secRank(info.sec) + 1);
      if (r > bestRank_[w]) bestRank_[w] = r;
      if (info.pmfRequired) pmfReq_[w] = true;
    } else {
      bool weaker = ov == 2 || (bestRank_[w] && (secRank(info.sec) + 1 < bestRank_[w] || (pmfReq_[w] && !info.pmfRequired)));
      if (!weaker && ownSsid >= 0) {   // (18.5) weaker than the WLAN's configuration says it is
        const OwnSsid* os = own_->ssid((size_t)ownSsid);
        uint8_t fl = secFloor(os->sec, false);
        weaker = (fl != 0xFF && secRank(info.sec) < fl) || (os->pmfRequired && !info.pmfRequired);
      }
      uint8_t kind = weaker ? A_WEAK_TWIN : A_EVIL_TWIN;
      if (!held(kind, a->bssid, m.ms)) raise(kind, info.channel, a->bssid, nullptr, 1, name, info.sec, nowS, unixS, m.ms);
    }
  } else {
    a->trusted = false;
  }
  if (isNew && !a->trusted && !a->own && cfg_.channelMask && info.channel <= MAX_CH && (cfg_.channelMask & (1u << info.channel)) &&
      nowS - startS_ >= cfg_.learnS && !held(A_NEW_AP, a->bssid, m.ms))
    raise(A_NEW_AP, info.channel, a->bssid, nullptr, 1, name, info.sec, nowS, unixS, m.ms);
}

void Db::onFrame(const Meta& m, const uint8_t* f, size_t n, uint32_t nowS, uint32_t unixS) {
  frames_++;
  Header h;
  if (!parseHeader(f, n, &h)) return;
  uint8_t chn = m.channel >= 1 && m.channel <= MAX_CH ? m.channel : 0;
  Channel& c = ch_[chn];
  c.frames++;
  c.busyUs += airtimeUs((uint16_t)(m.len + 4), m.sigMode, m.rate, m.mcs, m.cwb, m.sgi);
  if (m.noise) {
    c.noiseSum += m.noise;
    c.noiseN++;
  }
  if (h.a2) seenMac(h.a2, m.rssi, nowS);
  if (h.type == T_CTRL) {
    c.ctrl++;
    return;
  }
  if (h.type == T_MGMT) {
    c.mgmt++;
    uint32_t cnt = 0;
    switch (h.subtype) {
      case ST_BEACON:
      case ST_PROBE_RESP:
        onBeacon(m, h, f, n, nowS, unixS);
        return;
      case ST_PROBE_REQ: {
        char ssid[33];
        bool wild;
        Station* s = staFor(h.a2, nowS, true);
        if (s && parseProbeReq(f, n, ssid, &wild) && !wild) {
          bool have = false;
          for (uint8_t i = 0; i < s->nProbes && i < PROBES_PER_STA; i++)
            if (strcmp(s->probes[i], ssid) == 0) have = true;
          if (!have) {
            memcpy(s->probes[s->nProbes % PROBES_PER_STA], ssid, sizeof ssid);
            if (s->nProbes < 255) s->nProbes++;
          }
        }
        if (s) {
          s->frames++;
          s->bytes += m.len;
          s->rssi16 = smoothRssi(s->rssi16, m.rssi, s->frames == 1);
          s->rssiLast = m.rssi;
          s->lastS = nowS;
          if (chn) s->ch = chn;
        }
        if (probe_.hit(h.a2, m.ms, cfg_.probeFlood, cfg_.holdS * 1000u, &cnt))
          raise(A_PROBE_FLOOD, chn, h.a2, nullptr, cnt, nullptr, 0, nowS, unixS, m.ms);
        return;
      }
      case ST_DEAUTH:
      case ST_DISASSOC: {
        const bool de = h.subtype == ST_DEAUTH;
        Detector& d = de ? deauth_ : disassoc_;
        const Ap* ap = findAp(h.a3);
        const char* ssid = ap ? ap->info.ssid : nullptr;
        uint8_t kind = de ? A_DEAUTH : A_DISASSOC;
        if (d.hit(h.a2, m.ms, cfg_.deauthThreshold, cfg_.holdS * 1000u, &cnt))
          raise(kind, chn, h.a2, h.a1, cnt, ssid, 0, nowS, unixS, m.ms);
        // spoofed from many addresses: all of them together (the frames no single transmitter's flood explains)
        uint32_t& all = de ? deauthAll_ : disAll_;
        uint32_t& start = de ? deauthAllStart_ : disAllStart_;
        if (m.ms - start >= WINDOW_MS) { start = m.ms; all = 0; }
        if (cnt < cfg_.deauthThreshold) all++;
        if (cfg_.deauthThreshold && all >= 3u * cfg_.deauthThreshold && !held(kind, nullptr, m.ms))
          raise(kind, chn, nullptr, BCAST, all, nullptr, 0, nowS, unixS, m.ms);
        if (cfg_.ownAttacks) onOwnDeauth(m, h, chn, nowS, unixS);   // (18.6)
        return;
      }
      default: {
        // association, authentication, action frames: a station talking to an AP
        if (!same(h.a2, h.a3)) {
          Station* s = staFor(h.a2, nowS, true);
          if (s) {
            s->frames++;
            s->bytes += m.len;
            s->rssi16 = smoothRssi(s->rssi16, m.rssi, s->frames == 1);
            s->rssiLast = m.rssi;
            s->lastS = nowS;
            if (chn) s->ch = chn;
            if ((h.subtype == ST_ASSOC_REQ || h.subtype == ST_REASSOC_REQ || h.subtype == ST_AUTH) && !isMulticast(h.a3))
              memcpy(s->bssid, h.a3, 6);
          }
        }
        return;
      }
    }
  }
  if (h.type != T_DATA) return;
  c.data++;
  const uint8_t *sta, *apm;
  if (stationOf(h, &sta, &apm)) {
    Station* s = staFor(sta, nowS, true);
    if (s) {
      s->frames++;
      s->bytes += m.len;
      if (h.toDs) {   // the station sent it: its signal
        s->rssi16 = smoothRssi(s->rssi16, m.rssi, s->frames == 1);
        s->rssiLast = m.rssi;
      }
      s->lastS = nowS;
      if (chn) s->ch = chn;
      memcpy(s->bssid, apm, 6);
    }
    bool tmp;
    Ap* ap = apFor(apm, nowS, false, &tmp);
    if (ap) {
      ap->frames++;
      if (h.fromDs) ap->lastS = nowS;
    }
  }
  if (isEapol(f, n)) {
    eapol_++;
    const uint8_t* b = bssidOf(h);
    if (cfg_.alertEapol && b && !held(A_EAPOL, b, m.ms)) {
      const Ap* ap = findAp(b);
      raise(A_EAPOL, chn, b, h.toDs ? h.a2 : h.a1, eapol_, ap ? ap->info.ssid : nullptr, 0, nowS, unixS, m.ms);
    }
  }
}

// (18.6) a deauthentication / disassociation that concerns one of your access points (ZIGMon's description)
void Db::onOwnDeauth(const Meta& m, const Header& h, uint8_t chn, uint32_t nowS, uint32_t unixS) {
  if (!own_ || !own_->have()) return;
  const uint8_t* bss = own_->match(h.a3) ? h.a3 : own_->match(h.a2) ? h.a2 : nullptr;
  if (!bss) return;
  const bool de = h.subtype == ST_DEAUTH;
  // the station: the side that is not your access point (FF..FF: every station)
  const uint8_t* sta = same(h.a1, bss) ? h.a2 : h.a1;
  uint32_t cnt = 0;
  if (ownDeauth_.hit(bss, m.ms, cfg_.ownDeauthThreshold, cfg_.holdS * 1000u, &cnt)) {
    const Ap* ap = findAp(bss);
    raise(A_OWN_DEAUTH, chn, bss, sta, cnt, ap ? ap->info.ssid : nullptr, 0, nowS, unixS, m.ms);
    newest()->why = de ? 0 : 1;
  }
  // claiming to come from your access point (as heard: it beacons) - can it be its own?
  if (!own_->match(h.a2)) return;
  bool tmp;
  const Ap* ap = apFor(h.a2, nowS, false, &tmp);
  if (!ap || !ap->own) return;
  uint8_t why = 0;
  const uint8_t apCh = ap->info.channel <= MAX_CH ? ap->info.channel : 0;
  if (chn && apCh && abs((int)chn - (int)apCh) >= 4) why |= 2;   // a channel it does not transmit on
  if (ap->seqMs && m.ms - ap->seqMs < 5000) {
    uint16_t d = (uint16_t)((h.seq - ap->seq) & 0xFFF);
    if (d > 512 && d < 4096 - 16) why |= 4;                       // far from its own counter (a little behind: retries)
  }
  if (!why) return;
  if (spoof_.hit(h.a2, m.ms, 3, cfg_.holdS * 1000u, &cnt)) {
    raise(A_SPOOF_DEAUTH, chn, h.a2, sta, cnt, ap->info.ssid, 0, nowS, unixS, m.ms);
    newest()->why = why;
    newest()->expectCh = apCh;
  }
}

// (18.6) once a second: what each channel heard since the last tick, to the jamming detector
void Db::jamTick(uint32_t nowS, uint32_t unixS) {
  if (!jam_.config().on) {
    jamSynced_ = false;
    return;
  }
  if (!jamSynced_) {   // just switched on: from now (what was heard before is not a slice)
    for (uint8_t c = 1; c <= MAX_CH; c++) {
      Channel& x = ch_[c];
      x.jamListenUs = x.listenUs;
      x.jamBeacons = x.beacons;
      x.jamOwn = x.ownBeacons;
      x.jamNoiseSum = x.noiseSum;
      x.jamNoiseN = x.noiseN;
    }
    jamSynced_ = true;
    return;
  }
  uint8_t ownOn[MAX_CH + 1] = {};
  for (size_t i = 0; i < maxAps_; i++) {
    const Ap& a = aps_[i];
    if (a.used && a.own && a.info.channel >= 1 && a.info.channel <= MAX_CH && nowS - a.lastS < 1800 && ownOn[a.info.channel] < 255)
      ownOn[a.info.channel]++;
  }
  for (uint8_t c = 1; c <= MAX_CH; c++) {
    Channel& x = ch_[c];
    JamSlice s;
    s.listenMs = (uint32_t)((x.listenUs - x.jamListenUs) / 1000);
    if (!s.listenMs) continue;
    s.beacons = x.beacons - x.jamBeacons;
    s.ownBeacons = x.ownBeacons - x.jamOwn;
    s.noiseSum = (int32_t)((uint32_t)x.noiseSum - (uint32_t)x.jamNoiseSum);
    s.noiseN = x.noiseN - x.jamNoiseN;
    s.ownAps = ownOn[c];
    x.jamListenUs += (uint64_t)s.listenMs * 1000u;   // the remainder below 1 ms stays for the next one
    x.jamBeacons = x.beacons;
    x.jamOwn = x.ownBeacons;
    x.jamNoiseSum = x.noiseSum;
    x.jamNoiseN = x.noiseN;
    jam_.observe(c, s, nowS);
  }
  uint8_t ev = jam_.step(nowS);
  if (ev == JAM_NONE) return;
  uint8_t first = 0;
  for (uint8_t c = 1; c <= MAX_CH && !first; c++)
    if (jam_.incidentMask() & (1u << c)) first = c;
  if (ev == JAM_START) raise(A_JAMMING, first, nullptr, nullptr, jam_.suspectS(), nullptr, 0, nowS, unixS, 0);
  else raise(A_JAMMING_OVER, first, nullptr, nullptr, jam_.lastedS(), nullptr, 0, nowS, unixS, 0);
  Alert* a = newest();
  a->why = jam_.why();
  a->rise = jam_.rise();
  a->chMask = jam_.incidentMask();
}

// ---- Db: once a second -------------------------------------------------------------------------------------

void Db::tick(uint32_t nowS, uint32_t unixS) {
  for (uint8_t i = 1; i <= MAX_CH; i++) {
    Channel& c = ch_[i];
    uint64_t dl = c.listenUs - c.listenAtTick;
    if (dl < 50000) continue;   // not listened to long enough since the last tick
    uint64_t db = c.busyUs - c.busyAtTick;
    float u = (float)(db * 100.0 / (double)dl);
    if (u > 100) u = 100;
    float fps = (float)((c.frames - c.framesAtTick) * 1e6 / (double)dl);
    bool first = c.listenAtTick == 0;
    c.util = first ? u : c.util * 0.7f + u * 0.3f;
    c.fps = first ? fps : c.fps * 0.7f + fps * 0.3f;
    c.busyAtTick = c.busyUs;
    c.listenAtTick = c.listenUs;
    c.framesAtTick = c.frames;
  }
  for (size_t i = 0; i < maxStas_; i++) {
    Station& s = stas_[i];
    if (!s.used) continue;
    float f = (float)(s.frames - s.framesAtTick);
    s.fps = s.framesAtTick == 0 && s.fps == 0 ? f : s.fps * 0.7f + f * 0.3f;
    s.framesAtTick = s.frames;
  }
  for (size_t i = 0; i < maxAps_; i++) {
    Ap& a = aps_[i];
    if (!a.used) continue;
    uint16_t n = 0;
    for (size_t k = 0; k < maxStas_; k++)
      if (stas_[k].used && same(stas_[k].bssid, a.bssid) && nowS - stas_[k].lastS < 600) n++;
    a.clients = n;
    uint8_t ch = a.info.channel <= MAX_CH ? a.info.channel : 0;
    uint32_t heardMs = (uint32_t)(ch_[ch].listenUs / 1000) - a.dwellAtFirstMs;
    a.beaconRate = heardMs >= 1000 ? (float)a.beacons * 1000.0f / (float)heardMs : 0;
  }
  for (size_t i = 0; i < MAX_TRACK; i++) {
    Track& t = tr_[i];
    if (t.used && t.here && nowS - t.lastS > t.awayS) {
      t.here = false;
      trChanged_ |= (uint8_t)(1u << i);
    }
  }
  jamTick(nowS, unixS);
}

float Db::noise(uint8_t ch) const {
  if (ch < 1 || ch > MAX_CH || !ch_[ch].noiseN) return 0;
  return (float)ch_[ch].noiseSum / (float)ch_[ch].noiseN;
}

uint8_t Db::busiest(uint8_t maxCh) const {
  uint8_t best = 0;
  for (uint8_t c = 1; c <= maxCh && c <= MAX_CH; c++)
    if (ch_[c].listenAtTick && (!best || ch_[c].util > ch_[best].util)) best = c;
  return best;
}

float Db::overlapLoad(uint8_t c, uint8_t maxCh) const {
  // 20 MHz channels 5 apart do not overlap; nearer ones the more the nearer
  float apsOn[MAX_CH + 1] = {};
  for (size_t i = 0; i < maxAps_; i++)
    if (aps_[i].used && aps_[i].info.channel >= 1 && aps_[i].info.channel <= MAX_CH && aps_[i].rssi16 > -85 * 16)
      apsOn[aps_[i].info.channel] += 1;
  float s = 0;
  for (uint8_t k = 1; k <= maxCh && k <= MAX_CH; k++) {
    int d = abs((int)k - (int)c);
    if (d >= 5) continue;
    float w = (5 - d) / 5.0f;
    s += w * (ch_[k].util + 2.0f * apsOn[k]);
  }
  return s;
}

uint8_t Db::recommend(uint8_t maxCh) const {
  const uint8_t cand[4] = {1, 6, 11, 13};
  uint8_t best = 0;
  float bs = 0;
  for (uint8_t c : cand) {
    if (c > maxCh) continue;
    float s = overlapLoad(c, maxCh);
    if (!best || s < bs - 0.01f) { best = c; bs = s; }
  }
  return best;
}

// ---- presence by Wi-Fi -------------------------------------------------------------------------------------

bool Db::setTracks(const Track* t, size_t n) {
  if (n > MAX_TRACK) return false;
  Track next[MAX_TRACK] = {};
  for (size_t i = 0; i < n; i++) {
    next[i] = t[i];
    next[i].used = true;
    next[i].here = false;
    next[i].lastS = 0;
    next[i].rssi = 0;
    for (const Track& o : tr_)
      if (o.used && same(o.mac, t[i].mac)) { next[i].here = o.here; next[i].lastS = o.lastS; next[i].rssi = o.rssi; }
  }
  memcpy(tr_, next, sizeof tr_);
  trChanged_ = 0;
  return true;
}

int Db::takeChangedTrack() {
  for (int i = 0; i < (int)MAX_TRACK; i++)
    if (trChanged_ & (1u << i)) {
      trChanged_ &= (uint8_t)~(1u << i);
      if (tr_[i].used) return i;
    }
  return -1;
}

// ---- the alerts' words -------------------------------------------------------------------------------------

void alertText(const Alert& a, char* out, size_t cap) {
  char m[18], t[18], ss[48] = "";
  macStr(a.mac, m);
  macStr(a.target, t);
  if (a.ssid[0]) snprintf(ss, sizeof ss, " \"%s\"", a.ssid);
  const bool anyMac = zero(a.mac);
  const bool all = isBroadcast(a.target);
  switch (a.kind) {
    case A_DEAUTH:
    case A_DISASSOC:
      snprintf(out, cap, "%s flood: %lu frames in 10 s %s%s to %s%s (channel %u)",
               a.kind == A_DEAUTH ? "Deauthentication" : "Disassociation", (unsigned long)a.count,
               anyMac ? "from many addresses" : "from ", anyMac ? "" : m, all ? "every station" : t, ss, (unsigned)a.channel);
      break;
    case A_BEACON_FLOOD:
      snprintf(out, cap, "Beacon flood: %lu new access points in 10 s (channel %u)", (unsigned long)a.count, (unsigned)a.channel);
      break;
    case A_EVIL_TWIN:
      snprintf(out, cap, "Your network%s on an unknown access point %s (channel %u, %s): an evil twin, or a new access point of yours",
               ss, m, (unsigned)a.channel, secName(a.sec));
      break;
    case A_WEAK_TWIN:
      snprintf(out, cap, "Your network%s with weaker security (%s) on an unknown access point %s (channel %u)", ss,
               secName(a.sec), m, (unsigned)a.channel);
      break;
    case A_NEW_AP:
      snprintf(out, cap, "New access point %s%s on watched channel %u (%s)", m, ss, (unsigned)a.channel, secName(a.sec));
      break;
    case A_PROBE_FLOOD:
      snprintf(out, cap, "Probe flood: %lu probe requests in 10 s from %s (channel %u)", (unsigned long)a.count, m,
               (unsigned)a.channel);
      break;
    case A_EAPOL:
      snprintf(out, cap, "WPA handshake (EAPOL) seen on %s%s, channel %u: counted only, no key data kept", m, ss,
               (unsigned)a.channel);
      break;
    case A_OWN_DEAUTH: {
      char to[48];
      if (all) snprintf(to, sizeof to, "broadcast to every station");
      else snprintf(to, sizeof to, "targeted at station %s", t);
      snprintf(out, cap, "%s attack on your network%s: %lu frames in 10 s against your access point %s, %s (channel %u)",
               a.why & 1 ? "Disassociation" : "Deauthentication", ss, (unsigned long)a.count, m, to, (unsigned)a.channel);
      break;
    }
    case A_SPOOF_DEAUTH: {
      char why[72] = "";
      size_t k = 0;
      if (a.why & 2) k += (size_t)snprintf(why, sizeof why, "heard on channel %u, it beacons on %u", (unsigned)a.channel, (unsigned)a.expectCh);
      if (a.why & 4 && k < sizeof why) snprintf(why + k, sizeof why - k, "%ssequence numbers not its own", k ? "; " : "");
      snprintf(out, cap, "Spoofed deauthentication: %lu frames in 10 s claim to come from your access point %s%s (%s)",
               (unsigned long)a.count, m, ss, why);
      break;
    }
    case A_JAMMING:
    case A_JAMMING_OVER: {
      char chs[48] = "";
      size_t k = 0;
      for (unsigned c = 1; c <= MAX_CH; c++)
        if ((a.chMask & (1u << c)) && k + 4 < sizeof chs) k += (size_t)snprintf(chs + k, sizeof chs - k, "%s%u", k ? ", " : "", c);
      if (a.kind == A_JAMMING_OVER) {
        snprintf(out, cap, "2.4 GHz jamming over after %lu s%s%s%s", (unsigned long)a.count, chs[0] ? " (channels " : "", chs,
                 chs[0] ? ")" : "");
        break;
      }
      char ev[100] = "";
      k = 0;
      if (a.why & J_BEACONS) k += (size_t)snprintf(ev + k, sizeof ev - k, "beacons lost");
      if ((a.why & J_OWN) && k < sizeof ev) k += (size_t)snprintf(ev + k, sizeof ev - k, "%syour access points unheard", k ? ", " : "");
      if ((a.why & J_NOISE) && k < sizeof ev) k += (size_t)snprintf(ev + k, sizeof ev - k, "%snoise floor up", k ? ", " : "");
      if ((a.why & J_EFR) && k < sizeof ev) k += (size_t)snprintf(ev + k, sizeof ev - k, "%sthe EFR32 sees the whole band raised", k ? ", " : "");
      char rise[16] = "";
      if (a.rise) snprintf(rise, sizeof rise, " (+%u dB)", (unsigned)a.rise);
      snprintf(out, cap, "Possible jamming on 2.4 GHz for %lu s: %s%s%s%s", (unsigned long)a.count, ev[0] ? ev : "the band went quiet",
               rise, chs[0] ? " on channels " : "", chs);
      break;
    }
    default: snprintf(out, cap, "?"); break;
  }
}

}  // namespace wsniff
}  // namespace gw
