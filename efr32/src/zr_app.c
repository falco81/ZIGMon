/* ZIGMon radio - the protocol logic (see zr_app.h, zr_proto.h). */
#include "zr_app.h"

#include <string.h>

#include "zr_ext.h"

#define DUP_N 32
#define REPLAY_MS 1000u      /* a repeated seq within this time gets the kept answer again */
#define MIN_SLICE_MS 30u     /* BLE, GFSK and 802.15.4 receive share the radio in slices this long at least */
#define EXT_WAIT_MS 25u      /* (1.1.0) an extended advertisement's chain not finished after this: sent as it is */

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
  /* (1.1.0) extended advertising and the coded PHY */
  bool bleExt, bleCoded;
  uint8_t blePhy;              /* the PHY of the slice now: ZR_PHY_1M / ZR_PHY_CODED */
  struct {
    bool on;
    uint8_t ch, phys, props, addrType, mac[6], n, hop;
    uint16_t adi;
    int8_t rssi, txp;
    uint32_t at;
    uint8_t d[ZR_MAX_EXT_DATA];
  } ext;
  /* (1.1.0) 802.15.4 */
  bool zbOn, zbBad;
  uint8_t zbN, zbCh[ZR_MAX_ZB_CH];
  uint16_t zbDwell;
  /* (1.1.0) the range test */
  uint8_t rtMode, rtCh, rtId[4], rtPeer[4], rtSeq;
  uint16_t rtCount, rtInterval, rtSent;
  uint32_t rtNext, rtWaitUntil;
  bool rtWaiting;
  /* energy */
  bool enOn;
  uint8_t enStart, enStop, enStep;
  uint16_t enUs, enPeriod;
  uint32_t enNext;
  bool enBusy;                 /* (1.0.2) a sweep is under way: enCh next, enK done */
  uint8_t enCh, enK;
  uint8_t enBins[2 * 84];
  int8_t enBusyDbm;            /* (1.1.0) 0: no busy % */
  uint8_t enBusy84[84];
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

/* (1.1.0) the 802.15.4 channels received: ZB_RX's, and the range test's when it answers or listens */
static uint8_t zbList(uint8_t* out) {
  uint8_t n = 0;
  if (S.zbOn)
    for (uint8_t i = 0; i < S.zbN; i++) out[n++] = S.zbCh[i];
  if (S.rtMode == 2 || S.rtMode == 3) {
    bool have = false;
    for (uint8_t i = 0; i < n; i++) have |= out[i] == S.rtCh;
    if (!have) out[n++] = S.rtCh;
  }
  return n;
}

zr_stats_t zr_stats(void) {
  zr_stats_t s = S.st;
  s.active = (uint8_t)((S.bleOn ? ZR_ACT_BLE_SCAN : 0) | (S.gfskCfg && S.gN ? ZR_ACT_GFSK_RX : 0) |
                       (S.enOn ? ZR_ACT_ENERGY : 0) | (S.adv[0].on || S.adv[1].on ? ZR_ACT_ADV : 0) |
                       (S.zbOn && S.zbN ? ZR_ACT_ZB_RX : 0) | (S.rtMode ? ZR_ACT_RANGE : 0));
  s.cur = S.cur;
  uint8_t zl[ZR_MAX_ZB_CH + 1];
  uint8_t zn = zbList(zl);
  s.curCh = S.cur == 1 ? advChOf(S.bleMask, S.chIdx) : S.cur == 2 ? S.gCh[S.chIdx] : S.cur == 3 && zn ? zl[S.chIdx % zn] : 0;
  s.badFrames = S.rx.bad;
  return s;
}

/* ---- the radio's receive schedule ------------------------------------------------------------------
 * Who wants the radio: 1 BLE (its advertising channels), 2 GFSK (its channels), 3 802.15.4 (zbList). Alone, one has
 * it all; together they take turns of sliceOf() each, in that order. */
static uint8_t nOf(uint8_t which) {
  uint8_t zl[ZR_MAX_ZB_CH + 1];
  return which == 1 ? (uint8_t)(S.bleOn ? nBits(S.bleMask) : 0) : which == 2 ? (uint8_t)(S.gfskCfg ? S.gN : 0)
                                                                              : zbList(zl);
}

static uint32_t sliceOf(uint8_t which) {
  uint32_t d = which == 1 ? S.bleDwell : which == 2 ? S.gDwell : S.zbDwell;
  uint32_t s = d * nOf(which);
  if (which == 1 && S.bleCoded) s *= 2;   /* (1.1.0) each channel on both PHYs */
  return s < MIN_SLICE_MS ? MIN_SLICE_MS : s;
}

static void startCur(uint32_t now) {
  if (S.cur == 1) {
    zh_rx_ble(advChOf(S.bleMask, S.chIdx), S.blePhy ? S.blePhy : ZR_PHY_1M);
    S.hopAt = now + S.bleDwell;
  } else if (S.cur == 2) {
    zh_rx_gfsk(S.gCh[S.chIdx]);
    S.hopAt = now + S.gDwell;
  } else if (S.cur == 3) {
    uint8_t zl[ZR_MAX_ZB_CH + 1];
    uint8_t n = zbList(zl);
    if (n) zh_rx_154(zl[S.chIdx % n], S.zbBad);
    S.hopAt = now + S.zbDwell;
  }
}

static void schedule(uint32_t now) {
  if (S.rtWaiting) return;   /* (1.1.0) the range test listens for its answer */
  bool over = (int32_t)(now - S.sliceEnd) >= 0;
  uint8_t want = 0;
  if (S.cur && nOf(S.cur) && !over) {
    want = S.cur;            /* its slice is not over */
  } else {
    for (uint8_t k = 1; k <= 3 && !want; k++) {
      uint8_t c = (uint8_t)((S.cur + k - 1) % 3 + 1);   /* the next after the current one, the current one last */
      if (nOf(c)) want = c;
    }
  }
  if (want != S.cur || S.restart) {
    bool fresh = want != S.cur || over;
    if (want != S.cur) { S.chIdx = 0; S.blePhy = ZR_PHY_1M; }
    S.cur = want;
    S.restart = false;
    if (!want) { zh_idle(); return; }
    if (fresh) S.sliceEnd = now + sliceOf(want);
    startCur(now);
    return;
  }
  if (over) S.sliceEnd = now + sliceOf(S.cur);   /* alone: its next slice */
  if (S.cur && (int32_t)(now - S.hopAt) >= 0) {
    uint8_t n = nOf(S.cur);
    bool both = S.cur == 1 && S.bleCoded;
    if (both && S.blePhy != ZR_PHY_CODED) {
      S.blePhy = ZR_PHY_CODED;   /* (1.1.0) the same channel on the coded PHY, then the next channel */
      startCur(now);
    } else if (n > 1 || both) {
      S.blePhy = ZR_PHY_1M;
      S.chIdx = (uint8_t)((S.chIdx + 1) % (n ? n : 1));
      startCur(now);
    } else {
      S.hopAt = now + (S.cur == 1 ? S.bleDwell : S.cur == 2 ? S.gDwell : S.zbDwell);
    }
  }
}

/* ---- received packets ------------------------------------------------------------------------------- */
/* the RSSI floor, the address prefixes and the duplicate filter: false when the advertisement goes no further */
static bool passes(const uint8_t mac[6], bool haveMac, int8_t rssi, const uint8_t* d, uint8_t dn) {
  if (rssi < S.rssiMin) { S.st.filtered++; return false; }
  if (S.nf) {
    bool hit = false;
    for (uint8_t i = 0; i < S.nf && haveMac && !hit; i++) hit = zr_prefix_match(mac, S.fpre[i], S.flen[i]);
    if (!hit) { S.st.filtered++; return false; }
  }
  uint32_t now = zh_ms();
  if (S.dedupMs) {
    static const uint8_t none[6] = {0};
    uint32_t k = zr_adv_key(haveMac ? mac : none, d, dn);
    for (int i = 0; i < DUP_N; i++)
      if (S.dup[i].key == k && now - S.dup[i].at < S.dedupMs) { S.st.dupes++; return false; }
    S.dup[S.dupI].key = k;
    S.dup[S.dupI].at = now;
    S.dupI = (uint8_t)((S.dupI + 1) % DUP_N);
  }
  return true;
}

/* (1.1.0) the extended advertisement put together so far, as one event (partial: its chain ended early) */
static void extSend(bool partial) {
  if (!S.ext.on) return;
  S.ext.on = false;
  if (partial) { S.ext.props |= 0x40; S.st.extPartial++; }
  bool haveMac = S.ext.addrType != 0xFF;
  if (!passes(S.ext.mac, haveMac, S.ext.rssi, S.ext.d, S.ext.n)) return;
  uint8_t e[15 + ZR_MAX_EXT_DATA];
  e[0] = S.ext.ch;
  e[1] = S.ext.phys;
  e[2] = (uint8_t)S.ext.rssi;
  e[3] = S.ext.props;
  e[4] = S.ext.addrType;
  memcpy(e + 5, S.ext.mac, 6);
  e[11] = (uint8_t)S.ext.adi;
  e[12] = (uint8_t)(S.ext.adi >> 8);
  e[13] = (uint8_t)S.ext.txp;
  e[14] = S.ext.n;
  memcpy(e + 15, S.ext.d, S.ext.n);
  S.st.rxExt++;
  event(ZR_EV_ADV_EXT, e, 15u + S.ext.n);
}

static void extTake(const zr_ext_t* x, const uint8_t* pdu, int8_t rssi) {
  if (x->hasAdvA) {
    memcpy(S.ext.mac, x->advA, 6);
    S.ext.addrType = x->addrRandom ? 1 : 0;
  }
  if (x->hasAdi) S.ext.adi = x->adi;
  if (x->hasTx) S.ext.txp = x->txPower;
  S.ext.rssi = rssi;
  uint8_t room = (uint8_t)(ZR_MAX_EXT_DATA - S.ext.n), k = x->dataLen;
  if (k > room) { k = room; S.ext.props |= 0x80; }   /* cut to fit */
  memcpy(S.ext.d + S.ext.n, pdu + x->dataOff, k);
  S.ext.n = (uint8_t)(S.ext.n + k);
  S.ext.at = zh_ms();
}

static void onExt(uint8_t ch, uint8_t phy, uint8_t hop, int8_t rssi, const uint8_t* pdu, uint8_t n) {
  zr_ext_t x;
  if (!S.bleExt || !zr_ext_parse(pdu, n, &x)) { S.st.notAdv++; return; }
  if (hop == 0) {
    extSend(true);                     /* one still waiting: it ended early */
    memset(&S.ext, 0, sizeof S.ext);
    S.ext.on = true;
    S.ext.ch = ch;
    S.ext.phys = (uint8_t)(phy << 4 | (x.hasAux ? x.auxPhy : phy));
    S.ext.props = (uint8_t)((x.advMode & 3) | (x.hasTarget ? 4 : 0));
    S.ext.addrType = 0xFF;
    S.ext.adi = 0xFFFF;
    S.ext.txp = 127;
    extTake(&x, pdu, rssi);
    if (!x.hasAux) extSend(false);
    return;
  }
  if (!S.ext.on || hop != (uint8_t)(S.ext.hop + 1)) { S.st.notAdv++; return; }
  if (x.hasAdi && S.ext.adi != 0xFFFF && x.adi != S.ext.adi) { S.st.notAdv++; return; }   /* another advertiser's */
  S.ext.hop = hop;
  if (hop == 1) S.ext.props = (uint8_t)((S.ext.props & ~3u) | (x.advMode & 3));
  extTake(&x, pdu, rssi);
  if (!x.hasAux) extSend(false);
  else if (hop >= ZR_EXT_HOPS) extSend(true);
}

void zr_on_ble(uint8_t advCh, uint8_t phy, uint8_t hop, int8_t rssi, const uint8_t* pdu, uint8_t n) {
  if (!S.bleOn) return;
  if (n >= 3 && (pdu[0] & 0x0F) == ZR_PDU_ADV_EXT) { onExt(advCh, phy, hop, rssi, pdu, n); return; }
  if (hop) { S.st.notAdv++; return; }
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
  if (!passes(mac, true, rssi, d, dn)) return;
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

/* (1.1.0) the range test: a frame of ours heard */
static void rtEvent(uint8_t kind, const zr_rt_t* r, int8_t rssi, uint8_t lqi) {
  uint8_t e[15];
  e[0] = kind;
  e[1] = (uint8_t)r->n;
  e[2] = (uint8_t)(r->n >> 8);
  e[3] = (uint8_t)rssi;
  e[4] = lqi;
  e[5] = kind == 2 ? (uint8_t)r->rssi : 127;
  e[6] = kind == 2 ? r->lqi : 0;
  memcpy(e + 7, kind == 3 || kind == 4 ? r->to : r->from, 4);
  e[11] = (uint8_t)r->txDdbm;
  e[12] = (uint8_t)((uint16_t)r->txDdbm >> 8);
  event(ZR_EV_RANGE, e, 13);
}

static bool rtHeard(uint8_t ch, int8_t rssi, uint8_t lqi, const uint8_t* p, uint8_t n) {
  zr_rt_t r;
  if (!zr_rt_parse(p, n, &r)) return false;
  if (!S.rtMode || ch != S.rtCh) return true;   /* ours, but not wanted now: not passed on as Zigbee either */
  if (!memcmp(r.from, S.rtId, 4)) return true;  /* our own, echoed */
  if (r.kind == ZR_RT_PROBE && (S.rtMode == 2 || S.rtMode == 3) && zr_rt_id_match(S.rtPeer, r.from) &&
      zr_rt_id_match(r.to, S.rtId)) {
    S.st.rtHeard++;
    rtEvent(1, &r, rssi, lqi);
    if (S.rtMode == 2) {   /* answer at once, with what we heard */
      zr_rt_t a;
      memset(&a, 0, sizeof a);
      a.kind = ZR_RT_ANSWER;
      memcpy(a.from, S.rtId, 4);
      memcpy(a.to, r.from, 4);
      a.n = r.n;
      a.rssi = rssi;
      a.lqi = lqi;
      a.txDdbm = S.txDdbm;
      uint8_t f[ZR_RT_LEN];
      uint8_t k = zr_rt_build(&a, S.rtSeq++, f, sizeof f);
      zh_tx_154(ch, f, k);
      S.st.tx++;
      S.restart = true;
    }
  } else if (r.kind == ZR_RT_ANSWER && S.rtMode == 1 && !memcmp(r.to, S.rtId, 4) && zr_rt_id_match(S.rtPeer, r.from)) {
    S.st.rtHeard++;
    rtEvent(2, &r, rssi, lqi);
    S.rtWaiting = false;   /* answered: the next probe when its time comes */
    S.restart = true;
  }
  return true;
}

void zr_on_154(uint8_t ch, int8_t rssi, uint8_t lqi, bool fcsOk, uint32_t timeUs, const uint8_t* p, uint8_t n) {
  if (fcsOk && rtHeard(ch, rssi, lqi, p, n)) return;
  if (!S.zbOn || !S.zbN) return;
  bool mine = false;
  for (uint8_t i = 0; i < S.zbN; i++) mine |= S.zbCh[i] == ch;
  if (!mine || (!fcsOk && !S.zbBad)) return;
  if (n > ZR_MAX_ZB_FRAME) n = ZR_MAX_ZB_FRAME;
  uint8_t e[9 + ZR_MAX_ZB_FRAME];
  e[0] = ch;
  e[1] = (uint8_t)rssi;
  e[2] = lqi;
  e[3] = fcsOk ? 1 : 0;
  zr_put32(e + 4, timeUs);
  e[8] = n;
  memcpy(e + 9, p, n);
  S.st.rxZb++;
  event(ZR_EV_ZB, e, 9u + n);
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
/* (1.1.1) the crash record: kind, pc, lr, cfsr, hfsr, addr, crumb, count */
static uint8_t* crashBytes(uint8_t* p, const zr_hwinfo_t* hw) {
  *p++ = hw->crashKind;
  zr_put32(p, hw->crashPc); p += 4;
  zr_put32(p, hw->crashLr); p += 4;
  zr_put32(p, hw->crashCfsr); p += 4;
  zr_put32(p, hw->crashHfsr); p += 4;
  zr_put32(p, hw->crashAddr); p += 4;
  zr_put32(p, hw->crashCrumb); p += 4;
  zr_put32(p, hw->crashCount); p += 4;
  return p;
}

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
  /* (1.1.0) the second extension */
  *p++ = 2;
  zr_put32(p, st.rxZb); p += 4;
  zr_put32(p, hw.zbFcsBad); p += 4;
  zr_put32(p, st.rxExt); p += 4;
  zr_put32(p, st.extPartial); p += 4;
  zr_put32(p, hw.auxScheduled); p += 4;
  zr_put32(p, hw.auxMissed); p += 4;
  zr_put32(p, st.rtSent); p += 4;
  *p++ = hw.blePhy;
  /* (1.1.1) the third: what ended the run before this one */
  *p++ = 3;
  p = crashBytes(p, &hw);
  /* (1.1.5) the fourth: the memory */
  *p++ = 4;
  zr_put16(p, hw.ramKb); p += 2;
  zr_put32(p, hw.ramUsed); p += 4;
  zr_put32(p, hw.stackSize); p += 4;
  zr_put32(p, hw.stackFree); p += 4;
  zr_put32(p, hw.imageBytes); p += 4;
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
  uint8_t ext = o < n ? p[o] : 0;   /* (1.1.0) */
  if (ext & ~3u) { status(ZR_BLE_SCAN, seq, ZR_ST_BAD_ARG); return; }
  S.bleExt = (ext & 1) != 0;
  S.bleCoded = (ext & 2) != 0;
  zh_ble_ext(S.bleExt);
  if (!S.bleExt) S.ext.on = false;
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
  S.enBusyDbm = n >= 9 ? (int8_t)p[8] : 0;   /* (1.1.0) */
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

/* (1.1.0) ZB_RX: u8 on, u16 dwell_ms, u8 n, n channels, [u8 flags] */
static void reqZbRx(uint8_t seq, const uint8_t* p, uint8_t n) {
  if (n < 4 || (size_t)4 + p[3] > n) { status(ZR_ZB_RX, seq, ZR_ST_BAD_LEN); return; }
  uint8_t k = p[3];
  uint8_t flags = (size_t)4 + k < n ? p[4 + k] : 0;
  if (k > ZR_MAX_ZB_CH || (p[0] && !k) || (flags & ~1u)) { status(ZR_ZB_RX, seq, ZR_ST_BAD_ARG); return; }
  for (uint8_t i = 0; i < k; i++)
    if (p[4 + i] < ZR_ZB_CH_MIN || p[4 + i] > ZR_ZB_CH_MAX) { status(ZR_ZB_RX, seq, ZR_ST_BAD_ARG); return; }
  S.zbOn = p[0] != 0;
  S.zbDwell = zr_le16(p + 1);
  if (S.zbDwell < 5) S.zbDwell = 5;
  S.zbN = S.zbOn ? k : 0;
  memcpy(S.zbCh, p + 4, S.zbN);
  S.zbBad = (flags & 1) != 0;
  if (S.cur == 3) S.chIdx = 0;
  S.restart = true;
  status(ZR_ZB_RX, seq, ZR_ST_OK);
}

/* (1.1.0) RANGE: u8 mode, u8 ch, u16 count, u16 interval_ms, u8 id[4], u8 peer[4] */
static void reqRange(uint8_t seq, const uint8_t* p, uint8_t n) {
  if (n < 14) { status(ZR_RANGE, seq, ZR_ST_BAD_LEN); return; }
  uint8_t mode = p[0], ch = p[1];
  uint16_t count = zr_le16(p + 2), iv = zr_le16(p + 4);
  if (mode > 3 || (mode && (ch < ZR_ZB_CH_MIN || ch > ZR_ZB_CH_MAX)) || (mode == 1 && (!count || iv < 20))) {
    status(ZR_RANGE, seq, ZR_ST_BAD_ARG);
    return;
  }
  static const uint8_t zero[4] = {0, 0, 0, 0};
  if (mode && !memcmp(p + 6, zero, 4)) { status(ZR_RANGE, seq, ZR_ST_BAD_ARG); return; }   /* our id: never 0.0.0.0 */
  S.rtMode = mode;
  S.rtCh = ch;
  S.rtCount = count;
  S.rtInterval = iv;
  memcpy(S.rtId, p + 6, 4);
  memcpy(S.rtPeer, p + 10, 4);
  S.rtSent = 0;
  S.rtNext = zh_ms();
  S.rtWaiting = false;
  if (S.cur == 3) S.chIdx = 0;
  S.restart = true;
  status(ZR_RANGE, seq, ZR_ST_OK);
}

/* (1.1.4) ZB_BEACON: u8 ch - one beacon request there, then the receivers go on */
static void reqBeacon(uint8_t seq, const uint8_t* p, uint8_t n) {
  static uint32_t last;
  static bool sent;
  static uint8_t bsn;
  if (n < 1) { status(ZR_ZB_BEACON, seq, ZR_ST_BAD_LEN); return; }
  if (p[0] < ZR_ZB_CH_MIN || p[0] > ZR_ZB_CH_MAX) { status(ZR_ZB_BEACON, seq, ZR_ST_BAD_ARG); return; }
  uint32_t now = zh_ms();
  if (sent && now - last < ZR_BEACON_GAP_MS) { status(ZR_ZB_BEACON, seq, ZR_ST_BUSY); return; }
  uint8_t f[8];
  uint8_t k = zr_beacon_req(bsn++, f, sizeof f);
  int st = zh_tx_154(p[0], f, k);
  sent = true;
  last = now;
  S.st.tx++;
  /* the answers come within milliseconds: listen there right away, a whole 802.15.4 slice, when it is one of ours */
  uint8_t zl[ZR_MAX_ZB_CH + 1];
  uint8_t zn = zbList(zl), at = 0xFF;
  for (uint8_t i = 0; i < zn; i++)
    if (zl[i] == p[0]) at = i;
  if (at != 0xFF) {
    S.cur = 3;
    S.chIdx = at;
    S.restart = false;
    S.sliceEnd = now + sliceOf(3);
    startCur(now);
  } else {
    S.restart = true;
  }
  status(ZR_ZB_BEACON, seq, (uint8_t)st);
}

static void stopAll(void) {
  S.bleOn = false;
  S.gN = 0;
  S.enOn = false;
  S.gtxPending = false;
  S.zbOn = false;
  S.zbN = 0;
  S.rtMode = 0;
  S.rtWaiting = false;
  S.ext.on = false;
  for (int i = 0; i < ZR_ADV_SLOTS; i++) S.adv[i].on = false;
  S.restart = true;
}

static void request(const zr_frame_t* f) {
  if (!ZR_IS_REQUEST(f->type)) return;   /* (1.1.2) an answer to it would read as an event: none */
  zh_crumb(ZR_CRUMB_REQUEST | f->type);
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
    case ZR_ZB_RX: reqZbRx(f->seq, p, n); return;
    case ZR_RANGE: reqRange(f->seq, p, n); return;
    case ZR_ZB_BEACON: reqBeacon(f->seq, p, n); return;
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
    zh_feed();   /* (1.1.1) many repeats may take longer than the watchdog's second */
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
    uint8_t busy = 0;
    zh_energy(S.enCh, S.enUs, S.enBusyDbm, &avg, &peak, &busy);
    S.enBins[2 * S.enK] = (uint8_t)avg;
    S.enBins[2 * S.enK + 1] = (uint8_t)peak;
    S.enBusy84[S.enK] = busy;
    S.enK++;
    if ((unsigned)S.enCh + S.enStep > 255u) break;
    S.enCh = (uint8_t)(S.enCh + S.enStep);
    if (zh_ms() - t0 >= SWEEP_PART_MS) return;   /* the rest on the next poll */
  }
  uint8_t e[3 + 3 * 84];
  e[0] = S.enStart;
  e[1] = S.enStep;
  e[2] = S.enK;
  memcpy(e + 3, S.enBins, 2u * S.enK);
  size_t len = 3u + 2u * S.enK;
  bool apart = S.enBusyDbm && len + S.enK > ZR_MAX_PAYLOAD;   /* (1.1.1) 1.1.0 dropped such a sweep whole */
  if (S.enBusyDbm && !apart) {   /* (1.1.0) the busy % after the bins */
    memcpy(e + len, S.enBusy84, S.enK);
    len += S.enK;
  }
  event(ZR_EV_ENERGY, e, len);
  if (apart) {   /* (1.1.1) the busy % in an event of its own, right after */
    e[2] = S.enK;
    memcpy(e + 3, S.enBusy84, S.enK);
    event(ZR_EV_BUSY, e, 3u + S.enK);
  }
  S.enBusy = false;
  if (S.enPeriod) S.enNext = zh_ms() + S.enPeriod;
  else S.enOn = false;
  S.restart = true;
}

/* (1.1.0) the range test's sender: a probe when its time comes, then its answer awaited (the receive schedule waits) */
static void rangeTick(uint32_t now) {
  if (S.rtWaiting && (int32_t)(now - S.rtWaitUntil) >= 0) {
    S.rtWaiting = false;
    S.restart = true;
  }
  if (S.rtMode != 1 || S.rtWaiting || (int32_t)(now - S.rtNext) < 0) return;
  zr_rt_t r;
  memset(&r, 0, sizeof r);
  memcpy(r.to, S.rtPeer, 4);
  if (S.rtSent >= S.rtCount) {   /* the last answer's time is over: the run ended */
    r.n = S.rtSent;
    r.txDdbm = (int16_t)ZR_TX_UNSET;
    rtEvent(4, &r, -127, 0);
    S.rtMode = 0;
    S.restart = true;
    return;
  }
  r.kind = ZR_RT_PROBE;
  memcpy(r.from, S.rtId, 4);
  r.n = S.rtSent;
  r.rssi = 127;
  r.txDdbm = S.txDdbm;
  uint8_t f[ZR_RT_LEN];
  uint8_t k = zr_rt_build(&r, S.rtSeq++, f, sizeof f);
  int st = zh_tx_154(S.rtCh, f, k);
  S.rtSent++;
  S.st.rtSent++;
  S.st.tx++;
  rtEvent(3, &r, st ? -128 : 0, (uint8_t)st);
  S.rtNext = now + S.rtInterval;
  S.rtWaiting = true;
  S.rtWaitUntil = now + ZR_RANGE_WAIT_MS;
  zh_rx_154(S.rtCh, false);
  S.cur = 0;           /* the schedule starts again after the wait */
}

void zr_init(void) {
  memset(&S, 0, sizeof S);
  zr_rx_init(&S.rx);
  S.bleDwell = 30;
  S.gDwell = 20;
  S.zbDwell = 100;
  S.blePhy = ZR_PHY_1M;
  S.rssiMin = -127;
  S.txDdbm = ZR_TX_UNSET;   /* until a SET_RADIO the radio took */
  zr_hwinfo_t hw;
  memset(&hw, 0, sizeof hw);
  zh_info(&hw);
  uint8_t b[9 + 1 + 4 * 7] = {ZR_PROTO_VERSION, ZR_VER_MAJOR, ZR_VER_MINOR, ZR_VER_PATCH, hw.resetCause,
                              hw.pins[0], hw.pins[1], hw.pins[2], hw.pins[3]};
  uint8_t* e = crashBytes(b + 9, &hw);   /* (1.1.1) what ended the run before, additive */
  event(ZR_EV_BOOT, b, (size_t)(e - b));
}

void zr_uart_byte(uint8_t b) {
  zr_frame_t f;
  if (zr_rx_byte(&S.rx, b, &f) && !ZR_IS_EVENT(f.type) && f.type < 0x80) request(&f);
}

void zr_poll(void) {
  uint32_t now = zh_ms();
  zh_crumb(ZR_CRUMB_ADVERTISE);
  advertise(now);
  zh_crumb(ZR_CRUMB_GFSK_TX);
  gfskSend();
  zh_crumb(ZR_CRUMB_SWEEP);
  sweep(now);
  zh_crumb(ZR_CRUMB_RANGE);
  rangeTick(zh_ms());
  zh_crumb(ZR_CRUMB_EXT);
  if (S.ext.on && zh_ms() - S.ext.at > EXT_WAIT_MS) extSend(true);   /* (1.1.0) its AuxPtr led nowhere */
  zh_crumb(ZR_CRUMB_SCHEDULE);
  if (!S.enBusy) schedule(zh_ms());
}
