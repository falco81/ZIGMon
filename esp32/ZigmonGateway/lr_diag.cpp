// ZIGMon ESP32 Gateway - the Light remotes module's radio diagnostics (lr_diag.h).
#include "lr_diag.h"

#include <string.h>

namespace gw {
namespace lr {
namespace dg {

namespace {
const char* const VAR_NAMES[V_COUNT] = {"promisc_aa", "promisc_55", "xn297", "pl_milight_rgb_cct", "pl_milight_rgbw",
                                        "pl_milight_cct", "pl_milight_rgb"};
const char* const VAR_LABELS[V_COUNT] = {"promiscuous 00 AA", "promiscuous 00 55", "XN297 preamble 71 0F 55",
                                         "PL1167 sync Mi-Light RGB+CCT/V2", "PL1167 sync Mi-Light RGBW",
                                         "PL1167 sync Mi-Light CCT", "PL1167 sync Mi-Light RGB"};
const char* const FLAGS[4] = {"quiet", "busy", "more", "press"};
const char* const CHECKS[CK_COUNT] = {"none", "sum8", "xor8", "negsum8", "crc8", "crc16", "crc16le"};
}  // namespace

const char* varName(int v) { return v >= 0 && v < V_COUNT ? VAR_NAMES[v] : "?"; }
const char* varLabel(int v) { return v >= 0 && v < V_COUNT ? VAR_LABELS[v] : "?"; }

bool listenFor(int var, uint8_t ch, uint8_t rate, Listen* l) {
  memset(l, 0, sizeof *l);
  if (var < 0 || var >= V_COUNT || ch >= NCH || rate > RATE_250K) return false;
  l->var = (uint8_t)var;
  l->ch = ch;
  l->rate = rate;
  l->len = 32;
  if (var == V_AA || var == V_55) {
    l->aw = 2;
    l->addr[0] = var == V_AA ? 0xAA : 0x55;   // register order: on the air 00 AA / 00 55
    l->addr[1] = 0x00;
  } else if (var == V_XN297) {
    l->aw = 3;
    l->addr[0] = 0x55; l->addr[1] = 0x0F; l->addr[2] = 0x71;   // on the air 71 0F 55
  } else {
    l->aw = PL_AW;
    plAddress(*radioAt(var - V_PL0), l->addr);
  }
  return true;
}

bool varChannels(int var, uint8_t out[3]) {
  if (var < V_PL0 || var >= V_COUNT) return false;
  const Radio& r = *radioAt(var - V_PL0);
  for (int i = 0; i < 3; i++) out[i] = plToNrf(r.ch[i]);
  return true;
}

// ---- activity -------------------------------------------------------------------------------------------
void Activity::reset() { memset(this, 0, sizeof *this); }

void Activity::setPhase(uint8_t p) {
  if (p == PH_BASE) {
    reset();
    return;
  }
  phase = PH_PRESS;
  sweeps[PH_PRESS] = 0;
  memset(hits[PH_PRESS], 0, sizeof hits[PH_PRESS]);
}

void Activity::sample(uint8_t ch, bool hit) {
  if (ch >= NCH) return;
  samples++;
  if (hit) {
    if (hits[phase][ch] < 0xFFFF) hits[phase][ch]++;
    level[ch] = (uint8_t)(level[ch] > 255 - 96 ? 255 : level[ch] + 96);
  }
  next = (uint8_t)((ch + 1) % NCH);
  if (ch == NCH - 1) {
    if (sweeps[phase] < 0xFFFF) sweeps[phase]++;
    for (uint8_t c = 0; c < NCH; c++) level[c] = (uint8_t)(level[c] - level[c] / 5 - (level[c] && level[c] < 5 ? 1 : 0));
  }
}

uint16_t ratePm(const Activity& a, uint8_t ph, uint8_t ch) {
  if (ph > 1 || ch >= NCH || !a.sweeps[ph]) return 0;
  uint32_t r = (uint32_t)a.hits[ph][ch] * 1000u / a.sweeps[ph];
  return (uint16_t)(r > 1000 ? 1000 : r);
}

const char* flagName(int f) { return f >= 0 && f < 4 ? FLAGS[f] : "?"; }

uint8_t chFlag(const Activity& a, uint8_t ch) {
  if (ch >= NCH) return CF_QUIET;
  uint32_t br = ratePm(a, PH_BASE, ch), pr = ratePm(a, PH_PRESS, ch);
  if (a.sweeps[PH_PRESS] >= 3 && a.hits[PH_PRESS][ch] >= 2) {
    if (pr >= 50 && br <= 20 && pr >= 3 * br + 30) return CF_PRESS;
    if (pr >= 2 * br + 100) return CF_MORE;
  }
  return br >= 20 || (a.sweeps[PH_PRESS] && pr >= 20) ? CF_BUSY : CF_QUIET;
}

size_t pressChannels(const Activity& a, uint8_t* out, size_t cap) {
  uint8_t cand[NCH];
  int score[NCH];
  size_t m = 0;
  for (uint8_t c = 0; c < NCH; c++) {
    uint8_t f = chFlag(a, c);
    if (f != CF_PRESS && f != CF_MORE) continue;
    score[m] = (int)ratePm(a, PH_PRESS, c) - (int)ratePm(a, PH_BASE, c);
    cand[m++] = c;
  }
  for (size_t i = 1; i < m; i++)
    for (size_t j = i; j > 0 && score[j] > score[j - 1]; j--) {
      int t = score[j]; score[j] = score[j - 1]; score[j - 1] = t;
      uint8_t u = cand[j]; cand[j] = cand[j - 1]; cand[j - 1] = u;
    }
  size_t n = m < cap ? m : cap;
  memcpy(out, cand, n);
  return n;
}

uint8_t wifiCentre(uint8_t w) { return w == 14 ? 84 : w >= 1 && w <= 13 ? (uint8_t)(5 * w + 7) : 0; }
bool wifiCovers(uint8_t w, uint8_t ch) {
  uint8_t c = wifiCentre(w);
  return c && ch + 11 >= c && ch <= c + 11;
}
uint8_t bleAdvAt(uint8_t ch) { return ch == 2 ? 37 : ch == 26 ? 38 : ch == 80 ? 39 : 0; }

// ---- "Test radio" -------------------------------------------------------------------------------------------
namespace {
const char* const TX_NAMES[5] = {"skipped", "ok", "no_ce", "ce_high", "lost"};
const char* const RXV_NAMES[6] = {"skipped", "ok", "no_rpd", "deaf", "ok_no_wifi", "deaf_no_wifi"};
const char* const LEVELS[4] = {"ok", "warn", "fail", "skip"};
const char* const STEP_NAMES[N_STEPS] = {"spi", "ce_tx", "rx", "power"};
const char* const STEP_LABELS[N_STEPS] = {"SPI", "CE and transmitter", "Receiver", "Power supply"};
}  // namespace

const char* txName(int r) { return r >= 0 && r < 5 ? TX_NAMES[r] : "?"; }
const char* rxvName(int v) { return v >= 0 && v < 6 ? RXV_NAMES[v] : "?"; }
const char* levelName(int l) { return l >= 0 && l < 4 ? LEVELS[l] : "?"; }
const char* stepName(int s) { return s >= 0 && s < N_STEPS ? STEP_NAMES[s] : "?"; }
const char* stepLabel(int s) { return s >= 0 && s < N_STEPS ? STEP_LABELS[s] : "?"; }
const char* measureName(int m) { return m == MS_NOISE ? "noise" : "rpd"; }

uint8_t rxVerdict(bool ownWifi, uint32_t rpdHits, uint32_t pkts) {
  if (ownWifi) return rpdHits ? RXV_OK : pkts ? RXV_NO_RPD : RXV_DEAF;
  return rpdHits || pkts ? RXV_OK_NOWIFI : RXV_DEAF_NOWIFI;
}

void rxBand(bool wifi, uint8_t wifiCh, uint8_t* from, uint8_t* to) {
  uint8_t c = wifi ? wifiCentre(wifiCh) : 0;
  if (!c) { *from = 0; *to = NCH - 1; return; }
  *from = (uint8_t)(c > 10 ? c - 10 : 0);
  *to = (uint8_t)(c + 10 > NCH - 1 ? NCH - 1 : c + 10);
}

uint8_t testStep(const RadioTest& t, int s, char* b, size_t cap) {
  if (!cap) return LV_SKIP;
  b[0] = 0;
  if (s == 0) {
    snprintf(b, cap, "%s", t.spiText[0] ? t.spiText : t.spi ? "the chip answers" : "nothing answers");
    return t.spi ? LV_OK : LV_FAIL;
  }
  if (!t.spi) {
    snprintf(b, cap, "Skipped: nothing answers on SPI.");
    return LV_SKIP;
  }
  const RxProbe& r = t.rx;
  bool deaf = t.rxv == RXV_DEAF || t.rxv == RXV_DEAF_NOWIFI;
  if (s == 1) {
    switch (t.tx.res) {
      case TX_OK:
        snprintf(b, cap, "CE (GPIO %d) works: a test packet went out on ch %u, %u.%u ms after the CE pulse (TX_DS).", t.ce, t.txCh,
                 t.tx.us / 1000, t.tx.us % 1000 / 100);
        return LV_OK;
      case TX_NO_CE:
        snprintf(b, cap, "CE (module pin 3) does not reach the chip: check the wire to GPIO %d. The test packet stayed in the TX FIFO "
                 "after a %u us CE pulse (no TX_DS, FIFO_STATUS %02x).", t.ce, (unsigned)CE_PULSE_US, t.tx.fifo);
        return LV_FAIL;
      case TX_CE_HIGH:
        snprintf(b, cap, "CE is high on its own: the chip sent the test packet before GPIO %d pulsed it. Is module pin 3 wired to "
                 "3.3 V, or shorted to VCC, instead of to GPIO %d?", t.ce, t.ce);
        return LV_WARN;
      case TX_LOST:
        snprintf(b, cap, "The test packet left the TX FIFO but TX_DS never came (STATUS %02x): the chip may reset while it "
                 "sends (power), or a clone.", t.tx.status);
        return LV_WARN;
      default:
        snprintf(b, cap, "Skipped.");
        return LV_SKIP;
    }
  }
  if (s == 2) {
    const char* ceToo = t.tx.res == TX_NO_CE ? " Expected while CE does not reach the chip: it listens only with CE high." : "";
    switch (t.rxv) {
      case RXV_OK:
        snprintf(b, cap, "The receiver hears the 2.4 GHz band: %u RPD hits in %u samples on ch %u-%u (the gateway's own Wi-Fi, "
                 "channel %u), %lu noise packets.", r.rpdHits, r.samples, r.from, r.to, t.wifiCh, (unsigned long)r.pkts);
        return LV_OK;
      case RXV_NO_RPD:
        snprintf(b, cap, "The receiver works but its power detector does not: 0 RPD hits on the gateway's own Wi-Fi (ch %u-%u), "
                 "yet %lu noise packets. An RPD-less clone: Channel activity counts noise packets instead.", r.from, r.to,
                 (unsigned long)r.pkts);
        return LV_WARN;
      case RXV_DEAF:
        snprintf(b, cap, "The receiver hears nothing, not even the gateway's own Wi-Fi (ch %u-%u, Wi-Fi channel %u): 0 RPD hits "
                 "in %u samples, 0 noise packets. Power (3.3 V, the 10 uF capacitor at the module), the module, or an "
                 "RPD-less clone.%s", r.from, r.to, t.wifiCh, r.samples, ceToo);
        return LV_FAIL;
      case RXV_OK_NOWIFI:
        snprintf(b, cap, "No Wi-Fi of its own (Ethernet): the own-Wi-Fi check is skipped. The receiver hears: %u RPD hits on "
                 "ch 0-125, %lu noise packets.", r.rpdHits, (unsigned long)r.pkts);
        return LV_OK;
      case RXV_DEAF_NOWIFI:
        snprintf(b, cap, "No Wi-Fi of its own (Ethernet): the own-Wi-Fi check is skipped. Nothing heard on ch 0-125 (0 RPD hits, "
                 "0 noise packets): power (3.3 V, the 10 uF capacitor), the module, or CE.%s", ceToo);
        return LV_FAIL;
      default:
        snprintf(b, cap, "Skipped.");
        return LV_SKIP;
    }
  }
  if (s == 3) {
    // nothing is measured electrically: what the two results usually mean
    if (t.tx.res == TX_NO_CE) {
      snprintf(b, cap, "Fix CE first: without it the chip neither sends nor receives (a hint, nothing is measured).");
      return LV_SKIP;
    }
    if (t.tx.res == TX_LOST) {
      snprintf(b, cap, "A chip that loses its packet while sending often browns out: a 10 uF (up to 47 uF) capacitor across "
               "VCC and GND right at the module, a firm 3.3 V (a hint, nothing is measured).");
      return LV_WARN;
    }
    if (deaf && t.tx.res == TX_OK) {
      snprintf(b, cap, "It transmits but does not receive: that is usually a noisy or weak 3.3 V. Solder a 10 uF (up to 47 uF) "
               "capacitor across VCC and GND right at the module; a PA+LNA module needs its own 3.3 V regulator (a hint, "
               "nothing is measured).");
      return LV_WARN;
    }
    if (deaf) {
      snprintf(b, cap, "The 10 uF capacitor at the module and a firm 3.3 V first (a hint, nothing is measured).");
      return LV_WARN;
    }
    snprintf(b, cap, "It transmits and receives: the supply holds (a hint, nothing is measured).");
    return LV_OK;
  }
  return LV_SKIP;
}

bool testSummary(const RadioTest& t, char* b, size_t cap) {
  char x[320];
  int worst = -1, warn = -1;
  for (int s = 0; s < N_STEPS; s++) {
    uint8_t lv = testStep(t, s, x, sizeof x);
    if (lv == LV_FAIL && worst < 0) worst = s;
    if (lv == LV_WARN && warn < 0) warn = s;
  }
  if (worst >= 0 || warn >= 0) {
    testStep(t, worst >= 0 ? worst : warn, b, cap);
    return worst < 0;
  }
  snprintf(b, cap, "%s. CE, transmitter and receiver work.", t.spiText[0] ? t.spiText : "The chip answers");
  return true;
}

bool allSilent(const Activity& a) {
  if (a.sweeps[PH_BASE] < SILENT_SWEEPS) return false;
  for (uint8_t p = 0; p < 2; p++)
    for (uint8_t c = 0; c < NCH; c++)
      if (a.hits[p][c]) return false;
  return true;
}

// ---- raw captures --------------------------------------------------------------------------------------------
void RawRing::reset() { memset(this, 0, sizeof *this); }

const Raw& RawRing::add(uint32_t ms, uint8_t ch, uint8_t rate, uint8_t var, uint8_t phase, bool rpd, const uint8_t* d,
                        uint8_t len) {
  if (!next) next = 1;
  Raw& x = r[next % N_RAW];
  memset(&x, 0, sizeof x);
  x.n = next++;
  x.ms = ms; x.ch = ch; x.rate = rate; x.var = var; x.phase = phase; x.rpd = rpd;
  x.len = len > 32 ? 32 : len;
  memcpy(x.d, d, x.len);
  return x;
}

size_t groupRaw(const RawRing& ring, Group* out, size_t cap) {
  size_t n = 0;
  // newest first
  const Raw* order[N_RAW];
  size_t m = 0;
  for (size_t i = 0; i < N_RAW; i++)
    if (ring.r[i].n) order[m++] = &ring.r[i];
  for (size_t i = 1; i < m; i++)
    for (size_t j = i; j > 0 && order[j]->n > order[j - 1]->n; j--) { const Raw* t = order[j]; order[j] = order[j - 1]; order[j - 1] = t; }
  for (size_t i = 0; i < m; i++) {
    const Raw& x = *order[i];
    if (x.len < PREFIX) continue;
    Group* g = nullptr;
    for (size_t k = 0; k < n; k++)
      if (out[k].var == x.var && out[k].rate == x.rate && out[k].len >= PREFIX && !memcmp(out[k].d, x.d, PREFIX)) { g = &out[k]; break; }
    if (!g) {
      if (n >= cap) continue;
      g = &out[n++];
      memset(g, 0, sizeof *g);
      g->n = x.n; g->var = x.var; g->rate = x.rate; g->len = x.len; g->stable = x.len;
      memcpy(g->d, x.d, x.len);
    } else {
      uint8_t s = 0, lim = g->stable < x.len ? g->stable : x.len;
      while (s < lim && g->d[s] == x.d[s]) s++;
      g->stable = s;
    }
    g->count++;
    if (x.phase == PH_PRESS) g->press++; else g->base++;
    g->chMask[x.ch >> 3] |= (uint8_t)(1u << (x.ch & 7));
  }
  for (size_t i = 1; i < n; i++)
    for (size_t j = i; j > 0 && out[j].count > out[j - 1].count; j--) { Group t = out[j]; out[j] = out[j - 1]; out[j - 1] = t; }
  return n;
}

void VarCounts::reset() { memset(this, 0, sizeof *this); }

uint32_t changeMask(const uint8_t* const* p, size_t n, size_t len) {
  uint32_t m = 0;
  if (n < 2) return 0;
  if (len > 32) len = 32;
  for (size_t i = 0; i < len; i++)
    for (size_t k = 1; k < n; k++)
      if (p[k][i] != p[0][i]) { m |= 1u << i; break; }
  return m;
}

void xn297Descramble(const uint8_t* in, size_t n, uint8_t aw, uint8_t* out) {
  for (size_t i = 0; i < n; i++) {
    uint8_t x = (uint8_t)(in[i] ^ xn297Scramble(i));
    out[i] = i < aw ? x : rev8(x);
  }
}

// ---- BLE bursts ------------------------------------------------------------------------------------------------
void BleBursts::reset(uint32_t now) {
  memset(this, 0, sizeof *this);
  startMs = now;
  nextN = 1;
}

void BleBursts::setPhase(uint8_t p, uint32_t now) {
  if (p == PH_BASE) { reset(now); return; }
  phase = PH_PRESS;
  pressMs = now;
  for (auto& x : d) x.cnt[PH_PRESS] = 0;
}

void BleBursts::add(const uint8_t mac[6], uint8_t addrType, int8_t rssi, const uint8_t* data, size_t len, uint32_t now) {
  adverts++;
  if (len > 31) len = 31;
  BleDev* e = nullptr;
  for (auto& x : d)
    if (x.n && !memcmp(x.mac, mac, 6)) { e = &x; break; }
  if (!e) {
    // a free row, else the one seen least recently that is no burst
    BleDev* victim = nullptr;
    for (auto& x : d) {
      if (!x.n) { victim = &x; break; }
      if (isBurst(*this, x, now)) continue;
      if (!victim || x.last < victim->last) victim = &x;
    }
    if (!victim) {
      for (auto& x : d)
        if (!victim || x.last < victim->last) victim = &x;
    }
    e = victim;
    memset(e, 0, sizeof *e);
    e->n = nextN++;
    memcpy(e->mac, mac, 6);
    e->addrType = addrType;
    e->first = now;
    e->rssiMax = -127;
  }
  e->last = now;
  e->rssi = rssi;
  if (rssi > e->rssiMax) e->rssiMax = rssi;
  if (e->cnt[phase] < 0xFFFF) e->cnt[phase]++;
  e->len = (uint8_t)len;
  memcpy(e->data, data, len);
  for (uint8_t i = 0; i < e->np; i++)
    if (e->plen[i] == len && !memcmp(e->pl[i], data, len)) return;
  memmove(e->pl + 1, e->pl, sizeof e->pl[0] * 3);
  memmove(e->plen + 1, e->plen, 3);
  memcpy(e->pl[0], data, len);
  e->plen[0] = (uint8_t)len;
  if (e->np < 4) e->np++;
}

uint32_t rate10s(const BleBursts& b, const BleDev& x, uint8_t ph, uint32_t now) {
  uint32_t from = ph == PH_BASE ? b.startMs : b.pressMs;
  uint32_t to = ph == PH_BASE && b.pressMs ? b.pressMs : now;
  if (ph == PH_PRESS && !b.pressMs) return 0;
  uint32_t ms = to - from;
  if (ms < 1000) ms = 1000;
  return (uint32_t)((uint64_t)x.cnt[ph] * 10000u / ms);
}

bool isBurst(const BleBursts& b, const BleDev& x, uint32_t now) {
  if (!x.n || b.phase != PH_PRESS) return false;
  if (x.cnt[PH_PRESS] < 3) return false;
  if (!x.cnt[PH_BASE]) return true;
  uint32_t br = rate10s(b, x, PH_BASE, now), pr = rate10s(b, x, PH_PRESS, now);
  return pr >= 3 * br && pr >= br + 20;
}

const BleDev* bleDev(const BleBursts& b, uint32_t n) {
  for (const auto& x : b.d)
    if (n && x.n == n) return &x;
  return nullptr;
}

// ---- checksums and the layout ------------------------------------------------------------------------------------
const char* checkName(int c) { return c >= 0 && c < CK_COUNT ? CHECKS[c] : "?"; }
int parseCheck(const char* s) {
  for (int i = 0; s && i < CK_COUNT; i++)
    if (!strcmp(s, CHECKS[i])) return i;
  return -1;
}

uint16_t checkOf(int c, const uint8_t* p, size_t from, size_t at) {
  uint16_t v = 0;
  switch (c) {
    case CK_SUM8: case CK_NEGSUM8:
      for (size_t i = from; i < at; i++) v = (uint8_t)(v + p[i]);
      return c == CK_NEGSUM8 ? (uint8_t)(0x100 - v) : v;
    case CK_XOR8:
      for (size_t i = from; i < at; i++) v ^= p[i];
      return v;
    case CK_CRC8: {
      uint8_t r = 0;
      for (size_t i = from; i < at; i++) {
        r ^= p[i];
        for (int k = 0; k < 8; k++) r = (uint8_t)(r & 0x80 ? (r << 1) ^ 0x07 : r << 1);
      }
      return r;
    }
    case CK_CRC16: case CK_CRC16LE: {
      uint16_t r = 0xFFFF;
      for (size_t i = from; i < at; i++) {
        r ^= (uint16_t)(p[i] << 8);
        for (int k = 0; k < 8; k++) r = (uint16_t)(r & 0x8000 ? (r << 1) ^ 0x1021 : r << 1);
      }
      return r;
    }
    default: return 0;
  }
}

void putCheck(int c, uint8_t* p, size_t len, uint8_t from, uint8_t at) {
  size_t nb = checkBytes(c);
  if (!nb || at + nb > len || from >= at) return;
  uint16_t v = checkOf(c, p, from, at);
  if (nb == 1) p[at] = (uint8_t)v;
  else if (c == CK_CRC16) { p[at] = (uint8_t)(v >> 8); p[at + 1] = (uint8_t)v; }
  else { p[at] = (uint8_t)v; p[at + 1] = (uint8_t)(v >> 8); }
}

bool checkOk(int c, const uint8_t* p, size_t len, uint8_t from, uint8_t at) {
  size_t nb = checkBytes(c);
  if (!nb || at + nb > len || from >= at) return false;
  uint8_t t[32];
  memcpy(t, p, len > 32 ? 32 : len);
  putCheck(c, t, len, from, at);
  return !memcmp(t + at, p + at, nb);
}

bool analyseLayout(const uint8_t* const* p, const int8_t* counters, size_t n, size_t len, Layout* l) {
  memset(l, 0, sizeof *l);
  l->counter = -1;
  if (n < 2 || len < 2 || len > 32) return false;
  l->len = (uint8_t)len;
  uint32_t chg = changeMask(p, n, len);
  l->same = (len == 32 ? 0xFFFFFFFFu : ((1u << len) - 1)) & ~chg;
  // the counter: the one most keys say
  int votes[32] = {0};
  for (size_t i = 0; counters && i < n; i++)
    if (counters[i] >= 0 && (size_t)counters[i] < len) votes[counters[i]]++;
  int best = 0;
  for (size_t i = 0; i < len; i++)
    if (votes[i] > best) { best = votes[i]; l->counter = (int8_t)i; }
  // a checksum at one of the last positions, over a range with a byte that changes
  bool distinct = chg != 0;
  for (int c = CK_SUM8; c < CK_COUNT && distinct && !l->check; c++) {
    size_t nb = checkBytes(c);
    for (size_t tail = 0; tail < 3 && !l->check; tail++) {
      if (len < nb + tail + 2) break;
      uint8_t at = (uint8_t)(len - nb - tail);
      for (uint8_t from = 0; from + 1 < at && from <= 8 && !l->check; from++) {
        uint32_t range = (at == 32 ? 0xFFFFFFFFu : ((1u << at) - 1)) & ~((1u << from) - 1);
        uint32_t cov = range & chg;
        if (l->counter >= 0) cov |= range & (1u << l->counter);
        if (!cov) continue;
        bool all = true;
        for (size_t k = 0; k < n && all; k++) all = checkOk(c, p[k], len, from, at);
        if (all) { l->check = (uint8_t)c; l->checkFrom = from; l->checkAt = at; }
      }
    }
  }
  uint32_t ckMask = 0;
  for (size_t i = 0; i < checkBytes(l->check); i++) ckMask |= 1u << (l->checkAt + i);
  uint32_t ctrMask = l->counter >= 0 ? 1u << l->counter : 0;
  l->cmd = chg & ~ckMask & ~ctrMask;
  // the id: the longest run of equal bytes (not the checksum), at most 6
  uint8_t runFrom = 0, runLen = 0;
  for (uint8_t i = 0; i < len;) {
    if (!((l->same >> i) & 1) || ((ckMask >> i) & 1)) { i++; continue; }
    uint8_t j = i;
    while (j < len && ((l->same >> j) & 1) && !((ckMask >> j) & 1)) j++;
    if (j - i > runLen) { runFrom = i; runLen = (uint8_t)(j - i); }
    i = j;
  }
  if (runLen >= 1) {
    l->idFrom = runFrom;
    l->idLen = runLen > 6 ? 6 : runLen;
  }
  return true;
}

void withId(const Layout& l, const uint8_t* in, const uint8_t* id, uint8_t* out) {
  memcpy(out, in, l.len);
  for (uint8_t i = 0; i < l.idLen && l.idFrom + i < l.len; i++) out[l.idFrom + i] = id[i];
  putCheck(l.check, out, l.len, l.checkFrom, l.checkAt);
}

}  // namespace dg
}  // namespace lr
}  // namespace gw
