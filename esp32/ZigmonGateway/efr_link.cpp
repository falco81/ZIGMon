// ZIGMon ESP32 Gateway - the serial protocol to the EFR32 (see efr_link.h).
#include "efr_link.h"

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
                   size_t cap) {
  if (cap < 8) return 0;
  if (on && (start > stop || stop > CH_MAX || !step || dwellUs < 50 || dwellUs > 5000)) return 0;
  out[0] = on ? 1 : 0;
  out[1] = start;
  out[2] = stop;
  out[3] = step;
  put16(out + 4, dwellUs);
  put16(out + 6, periodMs);
  return 8;
}

size_t buildSetRadio(int16_t ddbm, uint8_t antenna, uint8_t* out, size_t cap) {
  if (cap < 3) return 0;
  put16(out, (uint16_t)ddbm);
  out[2] = antenna;
  return 3;
}

// ---- answers and events -----------------------------------------------------------------------------
bool parseInfo(const uint8_t* p, size_t n, Info* o) {
  if (n < 1 + INFO_LEN || p[0] != ST_OK) return false;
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
  o->flashKb = le16(q);
  return true;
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
  return true;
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
  return true;
}

}  // namespace efr
}  // namespace gw
