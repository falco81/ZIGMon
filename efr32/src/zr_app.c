/* ZIGMon radio - the protocol logic (see zr_app.h, zr_proto.h). */
#include "zr_app.h"

#include <string.h>

#define DUP_N 32
#define REPLAY_MS 1000u      /* a repeated seq within this time gets the kept answer again */
#define MIN_SLICE_MS 30u     /* BLE and GFSK receive share the radio in slices this long at least */

typedef struct {
  bool on;
  uint8_t mask;
  uint16_t interval, count, sent;
  uint8_t pdu[2 + 6 + ZR_MAX_ADV_DATA];
  uint8_t n;
  uint32_t next;
} adv_t;

static struct {
  zr_rx_t rx;
  uint8_t evSeq;
  /* the last answer, for a repeated request */
  bool haveLast;
  uint8_t lastSeq, lastType, lastLen;
  uint32_t lastAt;
  uint8_t lastAns[ZR_MAX_PAYLOAD];
  /* BLE receive */
  bool bleOn;
  uint8_t bleMask;
  uint16_t bleDwell, dedupMs;
  int8_t rssiMin;
  uint8_t nf;
  uint8_t flen[ZR_MAX_FILTERS];
  uint8_t fpre[ZR_MAX_FILTERS][6];
  struct { uint32_t key, at; } dup[DUP_N];
  uint8_t dupI;
  /* GFSK */
  bool gfskCfg;
  zr_gfsk_cfg_t g;
  uint8_t gN;
  uint8_t gCh[ZR_MAX_GFSK_CH];
  uint16_t gDwell;
  bool gtxPending;
  uint16_t gtxRepeats, gtxGap;
  uint8_t gtxNch, gtxCh[ZR_MAX_GFSK_CH], gtxN, gtxData[ZR_MAX_GFSK_LEN];
  /* energy */
  bool enOn;
  uint8_t enStart, enStop, enStep;
  uint16_t enUs, enPeriod;
  uint32_t enNext;
  bool enBusy;                 /* (1.0.2) a sweep is under way: enCh next, enK done */
  uint8_t enCh, enK;
  uint8_t enBins[2 * 84];
  /* advertising */
  adv_t adv[ZR_ADV_SLOTS];
  /* the receive schedule */
  uint8_t cur, chIdx;
  bool restart;
  uint32_t hopAt, sliceEnd;
  int16_t txDdbm;
  uint8_t antenna;
  zr_stats_t st;
} S;

/* ---- sending ------------------------------------------------------------------------------------ */
static void sendFrame(uint8_t type, uint8_t seq, const uint8_t* p, size_t n) {
  uint8_t wire[ZR_MAX_WIRE];
  size_t m = zr_frame_build(type, seq, p, n, wire, sizeof wire);
  if (!m || !zh_uart_send(wire, m)) S.st.dropped++;
}

static void event(uint8_t type, const uint8_t* p, size_t n) { sendFrame(type, S.evSeq++, p, n); }

static void answer(uint8_t type, uint8_t seq, const uint8_t* p, size_t n) {
  S.haveLast = true;
  S.lastSeq = seq;
  S.lastType = type;
  S.lastLen = (uint8_t)n;
  S.lastAt = zh_ms();
  memcpy(S.lastAns, p, n);
  sendFrame(ZR_ANSWER(type), seq, p, n);
}

static void status(uint8_t type, uint8_t seq, uint8_t st) { answer(type, seq, &st, 1); }

/* ---- helpers -------------------------------------------------------------------------------------- */
uint32_t zr_adv_key(const uint8_t mac[6], const uint8_t* d, uint8_t n) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < 6; i++) h = (h ^ mac[i]) * 16777619u;
  for (uint8_t i = 0; i < n; i++) h = (h ^ d[i]) * 16777619u;
  return h;
}

bool zr_prefix_match(const uint8_t mac[6], const uint8_t* prefix, uint8_t len) {
  if (len > 6) return false;
  return memcmp(mac, prefix, len) == 0;
}

static int nBits(uint8_t m) { int n = 0; for (; m; m >>= 1) n += m & 1; return n; }
static uint8_t advChOf(uint8_t mask, uint8_t idx) {
  uint8_t k = 0;
  for (uint8_t b = 0; b < 3; b++)
    if (mask & (1u << b)) {
      if (k == idx) return (uint8_t)(37 + b);
      k++;
    }
  return 37;
}

zr_stats_t zr_stats(void) {
  zr_stats_t s = S.st;
  s.active = (uint8_t)((S.bleOn ? ZR_ACT_BLE_SCAN : 0) | (S.gfskCfg && S.gN ? ZR_ACT_GFSK_RX : 0) |
                       (S.enOn ? ZR_ACT_ENERGY : 0) | (S.adv[0].on || S.adv[1].on ? ZR_ACT_ADV : 0));
  s.cur = S.cur;
  s.curCh = S.cur == 1 ? advChOf(S.bleMask, S.chIdx) : S.cur == 2 ? S.gCh[S.chIdx] : 0;
  s.badFrames = S.rx.bad;
  return s;
}

/* ---- the radio's receive schedule ------------------------------------------------------------------ */
static uint32_t sliceOf(uint8_t which) {
  uint32_t s = which == 1 ? (uint32_t)S.bleDwell * (uint32_t)nBits(S.bleMask) : (uint32_t)S.gDwell * S.gN;
  return s < MIN_SLICE_MS ? MIN_SLICE_MS : s;
}

static void startCur(uint32_t now) {
  if (S.cur == 1) {
    zh_rx_ble(advChOf(S.bleMask, S.chIdx));
    S.hopAt = now + S.bleDwell;
  } else if (S.cur == 2) {
    zh_rx_gfsk(S.gCh[S.chIdx]);
    S.hopAt = now + S.gDwell;
  }
}

static void schedule(uint32_t now) {
  bool ble = S.bleOn && S.bleMask;
  bool gf = S.gfskCfg && S.gN;
  uint8_t want = S.cur;
  if (!ble && !gf) want = 0;
  else if (ble && !gf) want = 1;
  else if (!ble && gf) want = 2;
  else if (S.cur == 0 || (int32_t)(now - S.sliceEnd) >= 0) want = S.cur == 1 ? 2 : 1;
  if (want != S.cur || S.restart) {
    if (want != S.cur) S.chIdx = 0;
    S.cur = want;
    S.restart = false;
    if (!want) { zh_idle(); return; }
    S.sliceEnd = now + sliceOf(want);
    startCur(now);
    return;
  }
  if (S.cur && (int32_t)(now - S.hopAt) >= 0) {
    uint8_t n = S.cur == 1 ? (uint8_t)nBits(S.bleMask) : S.gN;
    if (n > 1) {
      S.chIdx = (uint8_t)((S.chIdx + 1) % n);
      startCur(now);
    } else {
      S.hopAt = now + (S.cur == 1 ? S.bleDwell : S.gDwell);
    }
  }
}

/* ---- received packets ------------------------------------------------------------------------------- */
void zr_on_ble(uint8_t advCh, int8_t rssi, const uint8_t* pdu, uint8_t n) {
  if (!S.bleOn) return;
  if (n < 8) { S.st.notAdv++; return; }
  uint8_t type = pdu[0] & 0x0F, len = pdu[1];
  if (len < 6 || (size_t)len + 2 > n) { S.st.notAdv++; return; }
  /* ADV_IND, ADV_NONCONN_IND, SCAN_RSP, ADV_SCAN_IND: an advertiser's address and its data */
  if (type != 0 && type != 2 && type != 4 && type != 6) { S.st.notAdv++; return; }
  uint8_t mac[6];
  for (int i = 0; i < 6; i++) mac[i] = pdu[2 + 5 - i];   /* AdvA goes least significant byte first */
  const uint8_t* d = pdu + 8;
  uint8_t dn = (uint8_t)(len - 6);
  if (dn > ZR_MAX_ADV_DATA) dn = ZR_MAX_ADV_DATA;
  if (rssi < S.rssiMin) { S.st.filtered++; return; }
  if (S.nf) {
    bool hit = false;
    for (uint8_t i = 0; i < S.nf && !hit; i++) hit = zr_prefix_match(mac, S.fpre[i], S.flen[i]);
    if (!hit) { S.st.filtered++; return; }
  }
  uint32_t now = zh_ms();
  if (S.dedupMs) {
    uint32_t k = zr_adv_key(mac, d, dn);
    for (int i = 0; i < DUP_N; i++)
      if (S.dup[i].key == k && now - S.dup[i].at < S.dedupMs) { S.st.dupes++; return; }
    S.dup[S.dupI].key = k;
    S.dup[S.dupI].at = now;
    S.dupI = (uint8_t)((S.dupI + 1) % DUP_N);
  }
  uint8_t ev[3 + 6 + 1 + ZR_MAX_ADV_DATA];
  ev[0] = advCh;
  ev[1] = (uint8_t)rssi;
  ev[2] = (uint8_t)(type | (pdu[0] & 0x40));
  memcpy(ev + 3, mac, 6);
  ev[9] = dn;
  memcpy(ev + 10, d, dn);
  S.st.rxAdv++;
  event(ZR_EV_ADV, ev, 10u + dn);
}

void zr_on_gfsk(uint8_t ch, int8_t rssi, const uint8_t* p, uint8_t n) {
  if (!(S.gfskCfg && S.gN)) return;
  if (n > ZR_MAX_GFSK_LEN) n = ZR_MAX_GFSK_LEN;
  uint8_t ev[3 + ZR_MAX_GFSK_LEN];
  ev[0] = ch;
  ev[1] = (uint8_t)rssi;
  ev[2] = n;
  memcpy(ev + 3, p, n);
  S.st.rxGfsk++;
  event(ZR_EV_GFSK, ev, 3u + n);
}

/* ---- requests ---------------------------------------------------------------------------------------- */
static void info(uint8_t seq) {
  zr_hwinfo_t hw;
  memset(&hw, 0, sizeof hw);
  zh_info(&hw);
  zr_stats_t st = zr_stats();
  uint8_t a[1 + ZR_INFO_LEN];
  uint8_t* p = a;
  *p++ = ZR_ST_OK;
  *p++ = ZR_PROTO_VERSION;
  *p++ = ZR_VER_MAJOR; *p++ = ZR_VER_MINOR; *p++ = ZR_VER_PATCH;
  zr_put16(p, hw.caps); p += 2;
  zr_put32(p, zh_ms() / 1000u); p += 4;
  zr_put16(p, (uint16_t)zh_temp_c10()); p += 2;
  zr_put16(p, (uint16_t)S.txDdbm); p += 2;
  *p++ = S.antenna;
  *p++ = st.active;
  zr_put32(p, st.rxAdv); p += 4;
  zr_put32(p, st.rxGfsk); p += 4;
  zr_put32(p, st.tx); p += 4;
  zr_put32(p, st.dropped); p += 4;
  zr_put32(p, st.badFrames); p += 4;
  *p++ = hw.radioErr;
  memcpy(p, hw.pins, 4); p += 4;
  *p++ = hw.flow;
  *p++ = hw.resetCause;
  zr_put32(p, hw.part); p += 4;
  zr_put16(p, hw.flashKb); p += 2;
  /* (1.0.1) the extension: where the radio stands, where packets go */
  *p++ = 1;
  *p++ = hw.railInit; *p++ = hw.calStatus; *p++ = hw.paStatus; *p++ = hw.powerStatus; *p++ = hw.antStatus;
  *p++ = hw.rfPath; *p++ = hw.rxStatus; *p++ = hw.radioState; *p++ = hw.hfxo; *p++ = hw.cpuMhz;
  *p++ = hw.bootBasepri; *p++ = hw.bootPrimask;
  zr_put32(p, hw.rxStarts); p += 4;
  zr_put32(p, hw.rxPackets); p += 4;
  zr_put32(p, hw.rxCrc); p += 4;
  zr_put32(p, hw.rxLost); p += 4;
  zr_put32(p, hw.rssiValid); p += 4;
  zr_put32(p, hw.railEvents); p += 4;
  zr_put32(p, st.filtered); p += 4;
  zr_put32(p, st.dupes); p += 4;
  zr_put32(p, st.notAdv); p += 4;
  zr_put32(p, hw.lastError); p += 4;
  zr_put16(p, (uint16_t)hw.txActual); p += 2;
  answer(ZR_INFO, seq, a, (size_t)(p - a));
}

static void reqBleScan(uint8_t seq, const uint8_t* p, uint8_t n) {
  if (n < 8) { status(ZR_BLE_SCAN, seq, ZR_ST_BAD_LEN); return; }
  uint8_t nf = p[7];
  if (nf > ZR_MAX_FILTERS || (p[1] & ~7u)) { status(ZR_BLE_SCAN, seq, ZR_ST_BAD_ARG); return; }
  uint8_t flen[ZR_MAX_FILTERS], fpre[ZR_MAX_FILTERS][6];
  size_t o = 8;
  for (uint8_t i = 0; i < nf; i++) {
    if (o >= n) { status(ZR_BLE_SCAN, seq, ZR_ST_BAD_LEN); return; }
    uint8_t l = p[o++];
    if (l < 1 || l > 6) { status(ZR_BLE_SCAN, seq, ZR_ST_BAD_ARG); return; }
    if (o + l > n) { status(ZR_BLE_SCAN, seq, ZR_ST_BAD_LEN); return; }
    flen[i] = l;
    memcpy(fpre[i], p + o, l);
    o += l;
  }
  S.bleOn = p[0] != 0 && p[1] != 0;
  S.bleMask = p[1];
  S.bleDwell = zr_le16(p + 2);
  if (S.bleDwell < 5) S.bleDwell = 5;
  S.rssiMin = (int8_t)p[4];
  S.dedupMs = zr_le16(p + 5);
  S.nf = nf;
  memcpy(S.flen, flen, nf);
  memcpy(S.fpre, fpre, sizeof fpre[0] * nf);
  memset(S.dup, 0, sizeof S.dup);
  S.restart = true;
  status(ZR_BLE_SCAN, seq, ZR_ST_OK);
}

static void reqBleAdv(uint8_t seq, const uint8_t* p, uint8_t n) {
  if (n < 15) { status(ZR_BLE_ADV, seq, ZR_ST_BAD_LEN); return; }
  uint8_t slot = p[0], mask = p[1], dn = p[14];
  uint8_t pdu = p[13];
  if (slot >= ZR_ADV_SLOTS || !mask || (mask & ~7u) || dn > ZR_MAX_ADV_DATA || (pdu != 2 && pdu != 6 && pdu != 0)) {
    status(ZR_BLE_ADV, seq, ZR_ST_BAD_ARG);
    return;
  }
  if ((size_t)15 + dn > n) { status(ZR_BLE_ADV, seq, ZR_ST_BAD_LEN); return; }
  adv_t* a = &S.adv[slot];
  a->mask = mask;
  a->interval = zr_le16(p + 2);
  if (a->interval < 20) a->interval = 20;
  a->count = zr_le16(p + 4);
  a->sent = 0;
  a->pdu[0] = (uint8_t)(pdu | (p[6] ? 0x40 : 0));   /* TxAdd: a random address */
  a->pdu[1] = (uint8_t)(6 + dn);
  for (int i = 0; i < 6; i++) a->pdu[2 + i] = p[7 + 5 - i];
  memcpy(a->pdu + 8, p + 15, dn);
  a->n = (uint8_t)(8 + dn);
  a->next = zh_ms();
  a->on = true;
  status(ZR_BLE_ADV, seq, ZR_ST_OK);
}

static void reqGfskCfg(uint8_t seq, const uint8_t* p, uint8_t n) {
  if (n < 14) { status(ZR_GFSK_CFG, seq, ZR_ST_BAD_LEN); return; }
  zr_gfsk_cfg_t c;
  c.rate = p[0];
  c.deviation = zr_le32(p + 1);
  c.syncBits = p[5];
  c.sync = zr_le32(p + 6);
  c.len = p[10];
  c.flags = p[11];
  c.preambleBits = zr_le16(p + 12);
  if (c.rate > ZR_RATE_2M || c.syncBits < 8 || c.syncBits > 32 || !c.len || c.len > ZR_MAX_GFSK_LEN || c.preambleBits > 512) {
    status(ZR_GFSK_CFG, seq, ZR_ST_BAD_ARG);
    return;
  }
  uint8_t phy = 0;
  uint32_t dev = 0;
  int st = zh_gfsk_cfg(&c, &phy, &dev);
  if (st) { status(ZR_GFSK_CFG, seq, (uint8_t)st); return; }
  S.g = c;
  S.gfskCfg = true;
  S.restart = true;
  uint8_t a[6];
  a[0] = ZR_ST_OK;
  a[1] = phy;
  zr_put32(a + 2, dev);
  answer(ZR_GFSK_CFG, seq, a, sizeof a);
}

static void reqGfskRx(uint8_t seq, const uint8_t* p, uint8_t n) {
  if (n < 3 || (size_t)3 + p[2] > n) { status(ZR_GFSK_RX, seq, ZR_ST_BAD_LEN); return; }
  uint8_t k = p[2];
  if (k > ZR_MAX_GFSK_CH) { status(ZR_GFSK_RX, seq, ZR_ST_BAD_ARG); return; }
  for (uint8_t i = 0; i < k; i++)
    if (p[3 + i] > ZR_CH_MAX) { status(ZR_GFSK_RX, seq, ZR_ST_BAD_ARG); return; }
  if (k && !S.gfskCfg) { status(ZR_GFSK_RX, seq, ZR_ST_BUSY); return; }
  S.gDwell = zr_le16(p);
  if (S.gDwell < 2) S.gDwell = 2;
  S.gN = k;
  memcpy(S.gCh, p + 3, k);
  S.chIdx = 0;
  S.restart = true;
  status(ZR_GFSK_RX, seq, ZR_ST_OK);
}

static void reqGfskTx(uint8_t seq, const uint8_t* p, uint8_t n) {
  if (n < 6) { status(ZR_GFSK_TX, seq, ZR_ST_BAD_LEN); return; }
  uint8_t nch = p[4];
  if ((size_t)5 + nch + 1 > n) { status(ZR_GFSK_TX, seq, ZR_ST_BAD_LEN); return; }
  uint8_t dn = p[5 + nch];
  if ((size_t)6 + nch + dn > n) { status(ZR_GFSK_TX, seq, ZR_ST_BAD_LEN); return; }
  if (!nch || nch > ZR_MAX_GFSK_CH || !dn || dn > ZR_MAX_GFSK_LEN) { status(ZR_GFSK_TX, seq, ZR_ST_BAD_ARG); return; }
  for (uint8_t i = 0; i < nch; i++)
    if (p[5 + i] > ZR_CH_MAX) { status(ZR_GFSK_TX, seq, ZR_ST_BAD_ARG); return; }
  if (!S.gfskCfg) { status(ZR_GFSK_TX, seq, ZR_ST_BUSY); return; }
  if (S.gtxPending) { status(ZR_GFSK_TX, seq, ZR_ST_BUSY); return; }
  S.gtxRepeats = zr_le16(p);
  if (!S.gtxRepeats) S.gtxRepeats = 1;
  S.gtxGap = zr_le16(p + 2);
  S.gtxNch = nch;
  memcpy(S.gtxCh, p + 5, nch);
  S.gtxN = dn;
  memcpy(S.gtxData, p + 6 + nch, dn);
  S.gtxPending = true;
  status(ZR_GFSK_TX, seq, ZR_ST_OK);
}

static void reqEnergy(uint8_t seq, const uint8_t* p, uint8_t n) {
  if (n < 8) { status(ZR_ENERGY, seq, ZR_ST_BAD_LEN); return; }
  uint8_t a = p[1], b = p[2], step = p[3];
  uint16_t us = zr_le16(p + 4);
  if (p[0] && (a > b || b > ZR_CH_MAX || !step || us < 50 || us > 5000 || (b - a) / step + 1 > 84)) {
    status(ZR_ENERGY, seq, ZR_ST_BAD_ARG);
    return;
  }
  S.enOn = p[0] != 0;
  S.enBusy = false;          /* a sweep under way starts again with the new range */
  S.enStart = a;
  S.enStop = b;
  S.enStep = step;
  S.enUs = us;
  S.enPeriod = zr_le16(p + 6);
  S.enNext = zh_ms();
  status(ZR_ENERGY, seq, ZR_ST_OK);
}

/* (1.0.1) the radio self-test: RX on a channel for a while (RSSI), then one advertisement and its TX done */
static void reqSelftest(uint8_t seq, const uint8_t* p, uint8_t n) {
  if (n < 3) { status(ZR_SELFTEST, seq, ZR_ST_BAD_LEN); return; }
  uint16_t ms = zr_le16(p + 1);
  if (p[0] > ZR_CH_MAX || ms < 10 || ms > 1500) { status(ZR_SELFTEST, seq, ZR_ST_BAD_ARG); return; }
  /* ADV_NONCONN_IND from a random static address, "ZIGMon test" as the complete local name */
  static const uint8_t name[] = {'Z', 'I', 'G', 'M', 'o', 'n', ' ', 't', 'e', 's', 't'};
  uint8_t pdu[8 + 3 + 2 + sizeof name];
  pdu[0] = 0x42;
  pdu[1] = (uint8_t)(sizeof pdu - 2);
  const uint8_t mac[6] = {0x5A, 0x1E, 0x57, 0x4D, 0x47, 0xD2};
  memcpy(pdu + 2, mac, 6);
  pdu[8] = 2; pdu[9] = 0x01; pdu[10] = 0x06;
  pdu[11] = (uint8_t)(1 + sizeof name); pdu[12] = 0x09;
  memcpy(pdu + 13, name, sizeof name);
  zr_selftest_t t;
  memset(&t, 0, sizeof t);
  int st = zh_selftest(p[0], ms, pdu, (uint8_t)sizeof pdu, &t);
  S.restart = true;   /* the receive schedule goes on */
  if (st) { status(ZR_SELFTEST, seq, (uint8_t)st); return; }
  uint8_t a[1 + ZR_SELFTEST_LEN + ZR_SELFTEST_EXT_LEN];
  uint8_t* q = a;
  *q++ = ZR_ST_OK;
  *q++ = t.rxStatus;
  *q++ = t.radioState;
  zr_put16(q, t.valid); q += 2;
  zr_put16(q, t.invalid); q += 2;
  *q++ = (uint8_t)t.rssiMin;
  *q++ = (uint8_t)t.rssiMax;
  *q++ = (uint8_t)t.rssiAvg;
  *q++ = t.txStatus;
  *q++ = t.txDone;
  zr_put16(q, t.txMs); q += 2;
  zr_put32(q, t.railEvents); q += 4;
  zr_put32(q, t.rxPackets); q += 4;
  *q++ = t.rfPath;
  *q++ = t.rxStep;   /* (1.0.2) */
  *q++ = t.txStep;
  answer(ZR_SELFTEST, seq, a, (size_t)(q - a));
}

static void stopAll(void) {
  S.bleOn = false;
  S.gN = 0;
  S.enOn = false;
  S.gtxPending = false;
  for (int i = 0; i < ZR_ADV_SLOTS; i++) S.adv[i].on = false;
  S.restart = true;
}

static void request(const zr_frame_t* f) {
  const uint8_t* p = f->payload;
  uint8_t n = f->len;
  if (S.haveLast && f->seq == S.lastSeq && f->type == S.lastType && zh_ms() - S.lastAt < REPLAY_MS) {
    sendFrame(ZR_ANSWER(S.lastType), S.lastSeq, S.lastAns, S.lastLen);   /* our answer was lost */
    return;
  }
  switch (f->type) {
    case ZR_PING: {
      uint8_t a[1 + 64];
      if (n > 64) { status(f->type, f->seq, ZR_ST_BAD_LEN); return; }
      a[0] = ZR_ST_OK;
      memcpy(a + 1, p, n);
      answer(f->type, f->seq, a, 1u + n);
      return;
    }
    case ZR_INFO: info(f->seq); return;
    case ZR_SET_RADIO: {
      if (n < 3) { status(f->type, f->seq, ZR_ST_BAD_LEN); return; }
      int16_t want = (int16_t)zr_le16(p), got = want;
      if (p[2] > 1) { status(f->type, f->seq, ZR_ST_BAD_ARG); return; }   /* the RF path: 0 or 1 */
      int st = zh_power(want, p[2], &got);
      if (st) { status(f->type, f->seq, (uint8_t)st); return; }
      S.txDdbm = got;
      S.antenna = p[2];
      uint8_t a[3] = {ZR_ST_OK, (uint8_t)got, (uint8_t)((uint16_t)got >> 8)};
      S.restart = true;
      answer(f->type, f->seq, a, 3);
      return;
    }
    case ZR_STOP: stopAll(); status(f->type, f->seq, ZR_ST_OK); return;
    case ZR_UART:
      if (n < 1 || p[0] > 1) { status(f->type, f->seq, ZR_ST_BAD_ARG); return; }
      status(f->type, f->seq, ZR_ST_OK);
      zh_set_flow(p[0] != 0);
      return;
    case ZR_BLE_SCAN: reqBleScan(f->seq, p, n); return;
    case ZR_BLE_ADV: reqBleAdv(f->seq, p, n); return;
    case ZR_BLE_ADV_STOP:
      if (n < 1) { status(f->type, f->seq, ZR_ST_BAD_LEN); return; }
      for (int i = 0; i < ZR_ADV_SLOTS; i++)
        if (p[0] == 0xFF || p[0] == i) S.adv[i].on = false;
      status(f->type, f->seq, ZR_ST_OK);
      return;
    case ZR_GFSK_CFG: reqGfskCfg(f->seq, p, n); return;
    case ZR_GFSK_RX: reqGfskRx(f->seq, p, n); return;
    case ZR_GFSK_TX: reqGfskTx(f->seq, p, n); return;
    case ZR_ENERGY: reqEnergy(f->seq, p, n); return;
    case ZR_SELFTEST: reqSelftest(f->seq, p, n); return;
    default: status(f->type, f->seq, ZR_ST_UNKNOWN); return;
  }
}

/* ---- the main loop's work ------------------------------------------------------------------------------ */
static void txDone(uint8_t kind, uint16_t sent, uint8_t st) {
  uint8_t e[4] = {kind, (uint8_t)sent, (uint8_t)(sent >> 8), st};
  event(ZR_EV_TXDONE, e, 4);
}

static void advertise(uint32_t now) {
  for (int s = 0; s < ZR_ADV_SLOTS; s++) {
    adv_t* a = &S.adv[s];
    if (!a->on || (int32_t)(now - a->next) < 0) continue;
    int bad = 0;
    for (uint8_t b = 0; b < 3; b++)
      if (a->mask & (1u << b)) bad |= zh_tx_ble((uint8_t)(37 + b), a->pdu, a->n);
    S.st.tx++;
    a->sent++;
    S.restart = true;
    if (a->count && a->sent >= a->count) {
      a->on = false;
      txDone((uint8_t)(1 + s), a->sent, bad ? ZR_ST_RADIO : ZR_ST_OK);
      continue;
    }
    a->next += a->interval;
    if ((int32_t)(now - a->next) >= 0) a->next = now + a->interval;   /* fell behind: no burst */
  }
}

static void gfskSend(void) {
  if (!S.gtxPending) return;
  S.gtxPending = false;
  int bad = 0;
  uint16_t sent = 0;
  for (uint16_t r = 0; r < S.gtxRepeats; r++) {
    for (uint8_t c = 0; c < S.gtxNch; c++) bad |= zh_tx_gfsk(S.gtxCh[c], S.gtxData, S.gtxN);
    sent++;
    if (S.gtxGap) zh_delay_us(S.gtxGap);
  }
  S.st.tx += sent;
  S.restart = true;
  txDone(3, sent, bad ? ZR_ST_RADIO : ZR_ST_OK);
}

/* One sweep start..stop: every channel's average and peak, one event with all of them. (1.0.2) In parts of about
 * SWEEP_PART_MS, the UART served in between (a request is answered while a sweep runs); the receive schedule waits
 * until the sweep is done, so the radio stays on the scan's PHY for the whole of it (one PHY switch each way). */
#define SWEEP_PART_MS 20u
static void sweep(uint32_t now) {
  if (!S.enOn) { S.enBusy = false; return; }
  if (!S.enBusy) {
    if ((int32_t)(now - S.enNext) < 0) return;
    S.enBusy = true;
    S.enCh = S.enStart;
    S.enK = 0;
  }
  uint32_t t0 = zh_ms();
  while (S.enCh <= S.enStop && S.enK < 84) {
    int8_t avg = -127, peak = -127;
    zh_energy(S.enCh, S.enUs, &avg, &peak);
    S.enBins[2 * S.enK] = (uint8_t)avg;
    S.enBins[2 * S.enK + 1] = (uint8_t)peak;
    S.enK++;
    if ((unsigned)S.enCh + S.enStep > 255u) break;
    S.enCh = (uint8_t)(S.enCh + S.enStep);
    if (zh_ms() - t0 >= SWEEP_PART_MS) return;   /* the rest on the next poll */
  }
  uint8_t e[3 + 2 * 84];
  e[0] = S.enStart;
  e[1] = S.enStep;
  e[2] = S.enK;
  memcpy(e + 3, S.enBins, 2u * S.enK);
  event(ZR_EV_ENERGY, e, 3u + 2u * S.enK);
  S.enBusy = false;
  if (S.enPeriod) S.enNext = zh_ms() + S.enPeriod;
  else S.enOn = false;
  S.restart = true;
}

void zr_init(void) {
  memset(&S, 0, sizeof S);
  zr_rx_init(&S.rx);
  S.bleDwell = 30;
  S.gDwell = 20;
  S.rssiMin = -127;
  S.txDdbm = ZR_TX_UNSET;   /* until a SET_RADIO the radio took */
  zr_hwinfo_t hw;
  memset(&hw, 0, sizeof hw);
  zh_info(&hw);
  uint8_t b[9] = {ZR_PROTO_VERSION, ZR_VER_MAJOR, ZR_VER_MINOR, ZR_VER_PATCH, hw.resetCause,
                  hw.pins[0], hw.pins[1], hw.pins[2], hw.pins[3]};
  event(ZR_EV_BOOT, b, sizeof b);
}

void zr_uart_byte(uint8_t b) {
  zr_frame_t f;
  if (zr_rx_byte(&S.rx, b, &f) && !ZR_IS_EVENT(f.type) && f.type < 0x80) request(&f);
}

void zr_poll(void) {
  uint32_t now = zh_ms();
  advertise(now);
  gfskSend();
  sweep(now);
  if (!S.enBusy) schedule(zh_ms());
}
