// ZIGMon ESP32 Gateway - the serial protocol to the EFR32 (see efr_link.h).
#include "efr_link.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace efr {

namespace {
inline uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
inline void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
}  // namespace

const char* statusName(int st) {
  switch (st) {
    case ST_OK: return "ok";
    case ST_BAD_LEN: return "bad length";
    case ST_BAD_ARG: return "bad argument";
    case ST_UNSUPPORTED: return "not supported";
    case ST_BUSY: return "busy";
    case ST_RADIO: return "radio error";
    case ST_UNKNOWN: return "unknown request";
    case -1: return "no answer";
    default: return "error";
  }
}

uint16_t crc16(const uint8_t* p, size_t n, uint16_t crc) {
  for (size_t i = 0; i < n; i++) {
    crc ^= (uint16_t)(p[i] << 8);
    for (int b = 0; b < 8; b++) crc = (uint16_t)((crc & 0x8000u) ? ((unsigned)crc << 1) ^ 0x1021u : (unsigned)crc << 1);
  }
  return crc;
}

size_t cobsEncode(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
  if (cap < 1) return 0;
  size_t o = 1, at = 0;
  uint8_t code = 1;
  for (size_t i = 0; i < n; i++) {
    if (in[i] == 0) {
      out[at] = code;
      code = 1;
      at = o++;
      if (o > cap) return 0;
    } else {
      if (o >= cap) return 0;
      out[o++] = in[i];
      if (++code == 0xFF) {
        out[at] = code;
        code = 1;
        at = o++;
        if (o > cap) return 0;
      }
    }
  }
  out[at] = code;
  return o;
}

size_t cobsDecode(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
  size_t i = 0, o = 0;
  if (!n) return 0;
  while (i < n) {
    uint8_t code = in[i++];
    if (!code) return 0;
    for (uint8_t k = 1; k < code; k++) {
      if (i >= n || !in[i] || o >= cap) return 0;
      out[o++] = in[i++];
    }
    if (code != 0xFF && i < n) {
      if (o >= cap) return 0;
      out[o++] = 0;
    }
  }
  return o;
}

size_t frameBuild(uint8_t type, uint8_t seq, const uint8_t* payload, size_t n, uint8_t* out, size_t cap) {
  if (n > MAX_PAYLOAD || cap < 2) return 0;
  uint8_t raw[MAX_RAW];
  raw[0] = type;
  raw[1] = seq;
  if (n) memcpy(raw + 2, payload, n);
  uint16_t c = crc16(raw, n + 2);
  raw[n + 2] = (uint8_t)c;
  raw[n + 3] = (uint8_t)(c >> 8);
  size_t e = cobsEncode(raw, n + 4, out, cap - 1);
  if (!e) return 0;
  out[e] = 0;
  return e + 1;
}

bool Decoder::feed(uint8_t b, Frame& f) {
  if (b) {
    if (n_ < sizeof enc_) enc_[n_++] = b;
    else over_ = true;
    return false;
  }
  zeros_++;
  bool ok = false;
  if (n_ && !over_) {
    uint8_t raw[MAX_RAW];
    size_t m = cobsDecode(enc_, n_, raw, sizeof raw);
    if (m >= 4) {
      uint16_t c = crc16(raw, m - 2);
      if ((uint8_t)c == raw[m - 2] && (uint8_t)(c >> 8) == raw[m - 1]) {
        f.type = raw[0];
        f.seq = raw[1];
        f.len = (uint8_t)(m - 4);
        memcpy(f.payload, raw + 2, m - 4);
        ok = true;
      }
    }
    if (!ok) bad_++;
  } else if (over_) {
    bad_++;
  }
  n_ = 0;
  over_ = false;
  return ok;
}

// ---- requests ---------------------------------------------------------------------------------------
size_t buildBleScan(const BleScan& s, uint8_t* out, size_t cap) {
  if (s.nf > MAX_FILTERS || (s.chmask & ~7u)) return 0;
  size_t need = 8;
  for (uint8_t i = 0; i < s.nf; i++) {
    if (s.flen[i] < 1 || s.flen[i] > 6) return 0;
    need += 1u + s.flen[i];
  }
  if (need > cap) return 0;
  out[0] = s.on ? 1 : 0;
  out[1] = s.chmask;
  put16(out + 2, s.dwellMs);
  out[4] = (uint8_t)s.rssiMin;
  put16(out + 5, s.dedupMs);
  out[7] = s.nf;
  size_t o = 8;
  for (uint8_t i = 0; i < s.nf; i++) {
    out[o++] = s.flen[i];
    memcpy(out + o, s.fpre[i], s.flen[i]);
    o += s.flen[i];
  }
  if (s.ext) {   // (1.1.0) a 1.0.x radio never gets it: it would take the byte for nothing, but needs no change
    if (s.ext & ~3u || o + 1 > cap) return 0;
    out[o++] = s.ext;
  }
  return o;
}

size_t buildBleAdv(const BleAdv& a, uint8_t* out, size_t cap) {
  if (a.slot >= ADV_SLOTS || !a.chmask || (a.chmask & ~7u) || a.n > MAX_ADV_DATA || cap < 15u + a.n) return 0;
  out[0] = a.slot;
  out[1] = a.chmask;
  put16(out + 2, a.intervalMs);
  put16(out + 4, a.count);
  out[6] = a.addrType;
  memcpy(out + 7, a.mac, 6);
  out[13] = a.pdu;
  out[14] = a.n;
  memcpy(out + 15, a.data, a.n);
  return 15u + a.n;
}

size_t buildGfskCfg(const GfskCfgReq& c, uint8_t* out, size_t cap) {
  if (cap < 14 || c.rate > 2 || c.syncBits < 8 || c.syncBits > 32 || !c.len || c.len > MAX_GFSK_LEN) return 0;
  out[0] = c.rate;
  put32(out + 1, c.dev);
  out[5] = c.syncBits;
  put32(out + 6, c.sync);
  out[10] = c.len;
  out[11] = c.flags;
  put16(out + 12, c.preamble);
  return 14;
}

size_t buildGfskRx(uint16_t dwellMs, const uint8_t* ch, uint8_t n, uint8_t* out, size_t cap) {
  if (n > MAX_GFSK_CH || cap < 3u + n) return 0;
  for (uint8_t i = 0; i < n; i++)
    if (ch[i] > CH_MAX) return 0;
  put16(out, dwellMs);
  out[2] = n;
  memcpy(out + 3, ch, n);
  return 3u + n;
}

size_t buildGfskTx(uint16_t repeats, uint16_t gapUs, const uint8_t* ch, uint8_t nch, const uint8_t* d, uint8_t n,
                   uint8_t* out, size_t cap) {
  if (!nch || nch > MAX_GFSK_CH || !n || n > MAX_GFSK_LEN || cap < 6u + nch + n) return 0;
  for (uint8_t i = 0; i < nch; i++)
    if (ch[i] > CH_MAX) return 0;
  put16(out, repeats);
  put16(out + 2, gapUs);
  out[4] = nch;
  memcpy(out + 5, ch, nch);
  out[5 + nch] = n;
  memcpy(out + 6 + nch, d, n);
  return 6u + nch + n;
}

size_t buildEnergy(bool on, uint8_t start, uint8_t stop, uint8_t step, uint16_t dwellUs, uint16_t periodMs, uint8_t* out,
                   size_t cap, int8_t busyDbm) {
  if (cap < (busyDbm ? 9u : 8u)) return 0;
  if (on && (start > stop || stop > CH_MAX || !step || dwellUs < 50 || dwellUs > 5000)) return 0;
  out[0] = on ? 1 : 0;
  out[1] = start;
  out[2] = stop;
  out[3] = step;
  put16(out + 4, dwellUs);
  put16(out + 6, periodMs);
  if (!busyDbm) return 8;
  out[8] = (uint8_t)busyDbm;
  return 9;
}

size_t buildZbRx(bool on, uint16_t dwellMs, const uint8_t* ch, uint8_t n, bool badFcs, uint8_t* out, size_t cap) {
  if (n > MAX_ZB_CH || (on && !n) || cap < 5u + n) return 0;
  for (uint8_t i = 0; i < n; i++)
    if (ch[i] < ZB_CH_MIN || ch[i] > ZB_CH_MAX) return 0;
  out[0] = on ? 1 : 0;
  put16(out + 1, dwellMs);
  out[3] = on ? n : 0;
  if (on) memcpy(out + 4, ch, n);
  size_t o = 4u + (on ? n : 0);
  out[o++] = badFcs ? 1 : 0;
  return o;
}

size_t buildRange(uint8_t mode, uint8_t ch, uint16_t count, uint16_t intervalMs, const uint8_t id[4], const uint8_t peer[4],
                  uint8_t* out, size_t cap) {
  if (cap < 14 || mode > 3) return 0;
  if (mode && (ch < ZB_CH_MIN || ch > ZB_CH_MAX)) return 0;
  out[0] = mode;
  out[1] = ch;
  put16(out + 2, count);
  put16(out + 4, intervalMs);
  memcpy(out + 6, id, 4);
  memcpy(out + 10, peer, 4);
  return 14;
}

size_t buildSetRadio(int16_t ddbm, uint8_t antenna, uint8_t* out, size_t cap) {
  if (cap < 3) return 0;
  put16(out, (uint16_t)ddbm);
  out[2] = antenna;
  return 3;
}

// ---- answers and events -----------------------------------------------------------------------------
// (1.1.1) kind, pc, lr, cfsr, hfsr, addr, crumb, count (29 bytes): true when it names a crash
static bool readCrash(const uint8_t* q, Info::Crash* c) {
  c->kind = q[0];
  uint32_t* f[7] = {&c->pc, &c->lr, &c->cfsr, &c->hfsr, &c->addr, &c->crumb, &c->count};
  for (int i = 0; i < 7; i++) *f[i] = le32(q + 1 + 4 * i);
  return c->kind != CRASH_NONE && c->kind <= CRASH_WATCHDOG;
}

bool parseInfo(const uint8_t* p, size_t n, Info* o) {
  if (n < 1 + INFO_BASE_LEN || p[0] != ST_OK) return false;
  memset(o, 0, sizeof *o);
  const uint8_t* q = p + 1;
  o->proto = *q++;
  memcpy(o->ver, q, 3); q += 3;
  o->caps = le16(q); q += 2;
  o->uptimeS = le32(q); q += 4;
  o->tempC10 = (int16_t)le16(q); q += 2;
  o->txDdbm = (int16_t)le16(q); q += 2;
  o->antenna = *q++;
  o->active = *q++;
  o->rxAdv = le32(q); q += 4;
  o->rxGfsk = le32(q); q += 4;
  o->tx = le32(q); q += 4;
  o->dropped = le32(q); q += 4;
  o->badFrames = le32(q); q += 4;
  o->radioErr = *q++;
  memcpy(o->pins, q, 4); q += 4;
  o->flow = *q++;
  o->resetCause = *q++;
  o->part = le32(q); q += 4;
  o->flashKb = le16(q); q += 2;
  if (o->txDdbm == (int16_t)0x8000) o->txDdbm = TX_UNSET;   // a 1.0.0 radio sent RAIL's minimum for "none"
  if (n < 1 + INFO_LEN || q[0] < 1) return true;
  o->hasExt = true;
  q++;
  o->railInit = *q++; o->calStatus = *q++; o->paStatus = *q++; o->powerStatus = *q++; o->antStatus = *q++;
  o->rfPath = *q++; o->rxStatus = *q++; o->radioState = *q++; o->hfxo = *q++; o->cpuMhz = *q++;
  o->bootBasepri = *q++; o->bootPrimask = *q++;
  uint32_t* f[10] = {&o->rxStarts, &o->rxPackets, &o->rxCrc, &o->rxLost, &o->rssiValid, &o->railEvents, &o->filtered,
                     &o->dupes, &o->notAdv, &o->lastError};
  for (int i = 0; i < 10; i++) { *f[i] = le32(q); q += 4; }
  o->txActual = (int16_t)le16(q);
  q += 2;
  if (n < 1 + INFO_LEN + INFO_EXT2_LEN || q[0] < 2) return true;   // (1.1.0) the second extension
  o->hasExt2 = true;
  q++;
  uint32_t* g[7] = {&o->rxZb, &o->zbFcsBad, &o->rxExt, &o->extPartial, &o->auxScheduled, &o->auxMissed, &o->rtSent};
  for (int i = 0; i < 7; i++) { *g[i] = le32(q); q += 4; }
  o->blePhy = *q++;
  if (n < 1 + INFO_LEN + INFO_EXT2_LEN + INFO_EXT3_LEN || q[0] < 3) return true;   // (1.1.1) the third
  q++;
  o->hasCrash = readCrash(q, &o->crash);
  q += INFO_EXT3_LEN - 1;
  if (n < 1 + INFO_LEN + INFO_EXT2_LEN + INFO_EXT3_LEN + INFO_EXT4_LEN || q[0] < 4) return true;   // (1.1.5) the fourth
  q++;
  o->hasMem = true;
  o->ramKb = le16(q); q += 2;
  o->ramUsed = le32(q); q += 4;
  o->stackSize = le32(q); q += 4;
  o->stackFree = le32(q); q += 4;
  o->imageBytes = le32(q);
  return true;
}

const char* railStep(uint8_t step) {
  switch (step) {
    case 1: return "RAIL_ConfigCal";
    case 2: return "RAIL_ConfigEvents";
    case 3: return "RAIL_ConfigTxPower";
    case 4: return "RAIL_BLE_Init";
    case 5: return "RAIL_ConfigChannels";
    case 6: return "RAIL_SetTxPowerDbm";
    case 7: return "RAIL_ConfigAntenna";
    case 8: return "RAIL_StartRx";
    case 9: return "RAIL_StartTx";
    case 10: return "RAIL_BLE_ConfigPhy1MbpsViterbi";
    case 11: return "RAIL_SetStateTiming";
    case 12: return "RAIL_BLE_ConfigChannelRadioParams";
    case 13: return "RAIL_ConfigSyncWords";
    case 14: return "RAIL_Init";
    case 15: return "RAIL_BLE_Deinit";
    case 16: return "RAIL_IEEE802154_Init";
    case 17: return "RAIL_IEEE802154_Deinit";
    case 18: return "RAIL_BLE_ConfigPhyCoded";
    case 19: return "RAIL_ScheduleRx";
    default: return "";
  }
}

const char* railStatusName(uint32_t st) {
  switch (st) {   // RAIL_Status_t is an sl_status_t (rail_types.h)
    case 0x00: return "ok";
    case 0x01: return "failed";
    case 0x02: return "invalid state";
    case 0x05: return "in progress";
    case 0x06: return "aborted";
    case 0x0E: return "not available";
    case 0x21: return "invalid parameter";
    case 0xFE: return "failed (status above 0xFD)";
    default: return "unknown status";   // its number is shown beside it
  }
}

void railErrorText(uint32_t e, char* out, size_t cap) {
  if (!cap) return;
  if (!e) { out[0] = 0; return; }
  uint8_t step = (uint8_t)(e >> 24);
  uint32_t st = e & 0xFFFFFF;
  const char* nm = railStep(step);
  char sn[24];
  snprintf(sn, sizeof sn, "step %u", step);
  snprintf(out, cap, "%s: %s (0x%02lX)", nm[0] ? nm : sn, railStatusName(st), (unsigned long)st);
}

const char* radioStateName(uint8_t st) {
  if (!st) return "inactive";
  if (st & 0x08) return st & 0x02 ? "rx (active)" : "tx (active)";
  if (st & 0x04) return "tx";
  if (st & 0x02) return "rx";
  if (st & 0x01) return "idle";
  return "other";
}

size_t buildSelfTest(uint8_t ch, uint16_t ms, uint8_t* o, size_t cap) {
  if (cap < 3 || ch > CH_MAX || ms < 10 || ms > 1500) return 0;
  o[0] = ch;
  o[1] = (uint8_t)ms;
  o[2] = (uint8_t)(ms >> 8);
  return 3;
}

bool parseSelfTest(const uint8_t* p, size_t n, SelfTest* o) {
  if (n < 1 + SELFTEST_LEN || p[0] != ST_OK) return false;
  const uint8_t* q = p + 1;
  o->rxStatus = *q++;
  o->radioState = *q++;
  o->valid = le16(q); q += 2;
  o->invalid = le16(q); q += 2;
  o->rssiMin = (int8_t)*q++;
  o->rssiMax = (int8_t)*q++;
  o->rssiAvg = (int8_t)*q++;
  o->txStatus = *q++;
  o->txDone = *q++;
  o->txMs = le16(q); q += 2;
  o->railEvents = le32(q); q += 4;
  o->rxPackets = le32(q); q += 4;
  o->rfPath = *q++;
  o->hasExt = n >= 1 + SELFTEST_LEN + SELFTEST_EXT_LEN;   // (ZIGMon radio 1.0.2)
  o->rxStep = o->hasExt ? q[0] : 0;
  o->txStep = o->hasExt ? q[1] : 0;
  return true;
}

void selfTestVerdict(const SelfTest& t, const Info* i, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  const char* why = "";
  char buf[160], err[80];
  if (i && i->hasExt && i->railInit) {
    railErrorText(i->lastError, err, sizeof err);
    const char* nm = railStep(i->railInit);
    snprintf(buf, sizeof buf, "our RAIL set-up stopped at step %u%s%s%s%s%s", i->railInit, nm[0] ? " (" : "", nm, nm[0] ? ")" : "",
             i->lastError ? " · last error " : "", i->lastError ? err : "");
    why = buf;
  } else if (t.rxStatus == 0xFF) {
    snprintf(buf, sizeof buf, "our scan PHY did not load%s%s: the receiver never ran", t.rxStep ? " at " : "", t.rxStep ? railStep(t.rxStep) : "");
    why = buf;
  } else if (t.rxStatus) {
    snprintf(buf, sizeof buf, "our RAIL_StartRx was refused (%s, 0x%02X): the receiver never ran", railStatusName(t.rxStatus), t.rxStatus);
    why = buf;
  } else if (!t.valid) {
    why = "the receiver gave no valid RSSI: our radio set-up did not reach RX (state, PHY or RF path)";
  } else if (t.txStatus == 0xFF) {
    snprintf(buf, sizeof buf, "our BLE PHY did not load%s%s, so nothing was sent", t.txStep ? " at " : "", t.txStep ? railStep(t.txStep) : "");
    why = buf;
  } else if (t.txStatus) {
    snprintf(buf, sizeof buf, "our %s was refused (%s, 0x%02X)", t.txStep ? railStep(t.txStep) : "RAIL_StartTx", railStatusName(t.txStatus),
             t.txStatus);
    why = buf;
  } else if (t.txDone != 1) {
    why = t.txDone == 2 ? "the advertisement was aborted (TX error event)" : "no TX done event: the radio's interrupts do not reach our handler";
  } else if (!t.railEvents) {
    why = "no RAIL events at all: our event set-up does not deliver them";
  }
  snprintf(out, cap, "%s", why);
}

void pinName(uint8_t pin, char out[6]) {
  if (pin == PIN_NONE || (pin >> 4) > 3) { strcpy(out, "-"); return; }
  out[0] = 'P';
  out[1] = (char)('A' + (pin >> 4));
  out[2] = (char)('0' + (pin & 15) / 10);
  out[3] = (char)('0' + (pin & 15) % 10);
  out[4] = 0;
}

bool parseBoot(const uint8_t* p, size_t n, Boot* o) {
  if (n < 9) return false;
  o->proto = p[0];
  memcpy(o->ver, p + 1, 3);
  o->resetCause = p[4];
  memcpy(o->pins, p + 5, 4);
  memset(&o->crash, 0, sizeof o->crash);
  o->hasCrash = n >= 9 + 29 && readCrash(p + 9, &o->crash);   // (1.1.1)
  return true;
}

const char* crashName(uint8_t kind) {
  switch (kind) {
    case CRASH_HARD: return "a hard fault";
    case CRASH_MEM: return "a memory fault";
    case CRASH_BUS: return "a bus fault";
    case CRASH_USAGE: return "a usage fault";
    case CRASH_SECURE: return "a secure fault";
    case CRASH_WATCHDOG: return "the watchdog (the main loop stuck for 0.75 s)";
  }
  return "nothing";
}

const char* requestName(uint8_t t) {
  switch (t) {
    case PING: return "PING";
    case INFO: return "INFO";
    case SET_RADIO: return "SET_RADIO";
    case STOP: return "STOP";
    case UART: return "UART";
    case BLE_SCAN: return "BLE_SCAN";
    case BLE_ADV: return "BLE_ADV";
    case BLE_ADV_STOP: return "BLE_ADV_STOP";
    case GFSK_CFG: return "GFSK_CFG";
    case GFSK_RX: return "GFSK_RX";
    case GFSK_TX: return "GFSK_TX";
    case ENERGY: return "ENERGY";
    case SELFTEST: return "SELFTEST";
    case ZB_RX: return "ZB_RX";
    case RANGE: return "RANGE";
  }
  return "a request";
}

void crumbText(uint32_t c, char* out, size_t cap) {
  if (!cap) return;
  if ((c & 0xFF00u) == 0x0100u) {
    const char* n = requestName((uint8_t)c);
    if (strcmp(n, "a request") != 0) snprintf(out, cap, "handling %s", n);
    else snprintf(out, cap, "handling request 0x%02X", (unsigned)(c & 0xFF));
    return;
  }
  const char* w = c == 0x0001 ? "reading the UART" : c == 0x0002 ? "taking received packets" : c == 0x0010 ? "advertising"
                : c == 0x0011 ? "sending GFSK" : c == 0x0012 ? "an energy sweep" : c == 0x0013 ? "the range test"
                : c == 0x0014 ? "an extended advertisement" : c == 0x0015 ? "the receive schedule" : c == 0x0020 ? "starting" : nullptr;
  if (w) snprintf(out, cap, "%s", w);
  else snprintf(out, cap, "step 0x%04X", (unsigned)c);
}

void resetCauseText(uint8_t cause, char* out, size_t cap) {
  static const char* const kBits[8] = {"power on", "pin", "EM4 wake-up", "watchdog", "watchdog 1", "lockup", "system request",
                                       "brown-out"};
  if (!cap) return;
  out[0] = 0;
  size_t n = 0;
  for (int b = 0; b < 8; b++) {
    if (!(cause & (1u << b))) continue;
    int w = snprintf(out + n, cap - n, "%s%s", n ? ", " : "", kBits[b]);
    if (w < 0 || (size_t)w >= cap - n) break;
    n += (size_t)w;
  }
  if (!n) snprintf(out, cap, "0x%02X", cause);
}

void crashText(const Info::Crash& c, char* out, size_t cap) {
  char crumb[40];
  crumbText(c.crumb, crumb, sizeof crumb);
  if (c.kind == CRASH_WATCHDOG && !c.pc)
    snprintf(out, cap, "%s, while %s (crash %u)", crashName(c.kind), crumb, (unsigned)c.count);
  else if (c.kind == CRASH_WATCHDOG)
    snprintf(out, cap, "%s at pc 0x%08X lr 0x%08X, while %s (crash %u)", crashName(c.kind), (unsigned)c.pc, (unsigned)c.lr, crumb,
             (unsigned)c.count);
  else
    snprintf(out, cap, "%s at pc 0x%08X lr 0x%08X (CFSR 0x%08X HFSR 0x%08X addr 0x%08X), while %s (crash %u)", crashName(c.kind),
             (unsigned)c.pc, (unsigned)c.lr, (unsigned)c.cfsr, (unsigned)c.hfsr, (unsigned)c.addr, crumb, (unsigned)c.count);
}

bool parseAdv(const uint8_t* p, size_t n, Adv* o) {
  if (n < 10 || p[0] < 37 || p[0] > 39) return false;
  uint8_t dn = p[9];
  if (dn > MAX_ADV_DATA || n < 10u + dn) return false;
  o->ch = p[0];
  o->rssi = (int8_t)p[1];
  o->pduType = p[2] & 0x0F;
  o->randomAddr = (p[2] & 0x40) != 0;
  memcpy(o->mac, p + 3, 6);
  o->n = dn;
  memcpy(o->data, p + 10, dn);
  return true;
}

bool parseGfsk(const uint8_t* p, size_t n, Gfsk* o) {
  if (n < 3 || p[0] > CH_MAX || p[2] > MAX_GFSK_LEN || n < 3u + p[2]) return false;
  o->ch = p[0];
  o->rssi = (int8_t)p[1];
  o->n = p[2];
  memcpy(o->data, p + 3, p[2]);
  return true;
}

bool parseTxDone(const uint8_t* p, size_t n, TxDone* o) {
  if (n < 4) return false;
  o->kind = p[0];
  o->sent = le16(p + 1);
  o->status = p[3];
  return true;
}

bool parseEnergy(const uint8_t* p, size_t n, Energy* o) {
  if (n < 3 || !p[1] || p[2] > SWEEP_MAX || n < 3u + 2u * p[2]) return false;
  o->start = p[0];
  o->step = p[1];
  o->n = p[2];
  if ((unsigned)o->start + (unsigned)o->step * (o->n ? o->n - 1u : 0u) > CH_MAX) return false;
  for (uint8_t i = 0; i < o->n; i++) {
    o->avg[i] = (int8_t)p[3 + 2 * i];
    o->peak[i] = (int8_t)p[4 + 2 * i];
  }
  o->hasBusy = n >= 3u + 3u * o->n && o->n;   // (1.1.0)
  for (uint8_t i = 0; i < o->n; i++) o->busy[i] = o->hasBusy ? (p[3 + 2 * o->n + i] > 100 ? 100 : p[3 + 2 * o->n + i]) : 0;
  return true;
}

bool parseBusy(const uint8_t* p, size_t n, Energy* o) {
  if (n < 3 || !p[1] || !p[2] || p[2] > SWEEP_MAX || n < 3u + p[2]) return false;
  o->start = p[0];
  o->step = p[1];
  o->n = p[2];
  if ((unsigned)o->start + (unsigned)o->step * (o->n - 1u) > CH_MAX) return false;
  for (uint8_t i = 0; i < o->n; i++) o->busy[i] = p[3 + i] > 100 ? 100 : p[3 + i];
  o->hasBusy = true;
  return true;
}

bool parseZb(const uint8_t* p, size_t n, Zb* o) {
  if (n < 9 || p[0] < ZB_CH_MIN || p[0] > ZB_CH_MAX || p[8] > MAX_ZB_FRAME || n < 9u + p[8]) return false;
  o->ch = p[0];
  o->rssi = (int8_t)p[1];
  o->lqi = p[2];
  o->fcsOk = (p[3] & 1) != 0;
  o->timeUs = le32(p + 4);
  o->n = p[8];
  memcpy(o->d, p + 9, o->n);
  return true;
}

bool parseAdvExt(const uint8_t* p, size_t n, AdvExt* o) {
  if (n < 15 || p[0] < 37 || p[0] > 39 || p[14] > MAX_EXT_DATA || n < 15u + p[14]) return false;
  o->ch = p[0];
  o->primPhy = p[1] >> 4;
  o->secPhy = p[1] & 0x0F;
  if (o->primPhy < PHY_1M || o->primPhy > PHY_CODED || o->secPhy < PHY_1M || o->secPhy > PHY_CODED) return false;
  o->rssi = (int8_t)p[2];
  o->props = p[3];
  o->addrType = p[4];
  memcpy(o->mac, p + 5, 6);
  o->adi = le16(p + 11);
  o->txPower = (int8_t)p[13];
  o->n = p[14];
  memcpy(o->data, p + 15, o->n);
  return true;
}

bool parseRange(const uint8_t* p, size_t n, RangeEv* o) {
  if (n < 13 || !p[0] || p[0] > 4) return false;
  o->kind = p[0];
  o->n = le16(p + 1);
  o->rssi = (int8_t)p[3];
  o->lqi = p[4];
  o->rssiFar = (int8_t)p[5];
  o->lqiFar = p[6];
  memcpy(o->id, p + 7, 4);
  o->txFar = (int16_t)le16(p + 11);
  return true;
}

}  // namespace efr
}  // namespace gw
