// ZIGMon ESP32 Gateway - Tuya BLE locks: the protocol (see tuyalock_proto.h). Portable.
#include "tuyalock_proto.h"

#include <stdio.h>
#include <string.h>

#include "core_aesccm.h"

namespace gw {
namespace tuyalock {

namespace {

void wipe(void* p, size_t n) {
  volatile uint8_t* v = (volatile uint8_t*)p;
  while (n--) *v++ = 0;
}

void put32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}
uint32_t get32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
uint16_t get16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

// ---- MD5 (RFC 1321) ----
const uint32_t kK[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
const uint8_t kR[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9,  14, 20, 5, 9,
                        14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                        4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

void md5Block(uint32_t h[4], const uint8_t b[64]) {
  uint32_t w[16];
  for (int i = 0; i < 16; i++)
    w[i] = (uint32_t)b[i * 4] | (uint32_t)b[i * 4 + 1] << 8 | (uint32_t)b[i * 4 + 2] << 16 | (uint32_t)b[i * 4 + 3] << 24;
  uint32_t a = h[0], bb = h[1], c = h[2], d = h[3];
  for (int i = 0; i < 64; i++) {
    uint32_t f;
    int g;
    if (i < 16) { f = (bb & c) | (~bb & d); g = i; }
    else if (i < 32) { f = (d & bb) | (~d & c); g = (5 * i + 1) % 16; }
    else if (i < 48) { f = bb ^ c ^ d; g = (3 * i + 5) % 16; }
    else { f = c ^ (bb | ~d); g = (7 * i) % 16; }
    uint32_t t = d;
    d = c;
    c = bb;
    uint32_t x = a + f + kK[i] + w[g];
    bb = bb + ((x << kR[i]) | (x >> (32 - kR[i])));
    a = t;
  }
  h[0] += a;
  h[1] += bb;
  h[2] += c;
  h[3] += d;
  wipe(w, sizeof w);
}

bool printable(const char* s, size_t mn, size_t mx) {
  if (!s) return false;
  size_t n = strlen(s);
  if (n < mn || n > mx) return false;
  for (size_t i = 0; i < n; i++)
    if (s[i] <= ' ' || s[i] > '~') return false;
  return true;
}

}  // namespace

void md5(const void* data, size_t len, uint8_t out[16]) {
  uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  const uint8_t* p = (const uint8_t*)data;
  size_t i = 0;
  for (; i + 64 <= len; i += 64) md5Block(h, p + i);
  uint8_t tail[128];
  memset(tail, 0, sizeof tail);
  size_t r = len - i;
  memcpy(tail, p + i, r);
  tail[r] = 0x80;
  size_t tl = r + 1 + 8 <= 64 ? 64 : 128;
  uint64_t bits = (uint64_t)len * 8;
  for (int k = 0; k < 8; k++) tail[tl - 8 + k] = (uint8_t)(bits >> (8 * k));
  md5Block(h, tail);
  if (tl == 128) md5Block(h, tail + 64);
  for (int k = 0; k < 4; k++)
    for (int j = 0; j < 4; j++) out[k * 4 + j] = (uint8_t)(h[k] >> (8 * j));
  wipe(tail, sizeof tail);
  wipe(h, sizeof h);
}

uint16_t crc16(const uint8_t* d, size_t n) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= d[i];
    for (int b = 0; b < 8; b++) crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
  }
  return crc;
}

size_t putVarint(uint32_t v, uint8_t* out) {
  size_t n = 0;
  do {
    uint8_t b = v & 0x7F;
    v >>= 7;
    out[n++] = (uint8_t)(b | (v ? 0x80 : 0));
  } while (v);
  return n;
}

bool getVarint(const uint8_t* d, size_t n, size_t* pos, uint32_t* v) {
  uint32_t r = 0;
  for (int k = 0; k < 5; k++) {
    if (*pos >= n) return false;
    uint8_t b = d[(*pos)++];
    r |= (uint32_t)(b & 0x7F) << (7 * k);
    if (!(b & 0x80)) {
      *v = r;
      return true;
    }
  }
  return false;
}

const char* codeName(uint16_t c) {
  switch (c) {
    case DEVICE_INFO: return "DEVICE_INFO";
    case PAIR: return "PAIR";
    case DPS: return "DPS";
    case DEVICE_STATUS: return "DEVICE_STATUS";
    case UNBIND: return "UNBIND";
    case DEVICE_RESET: return "DEVICE_RESET";
    case DPS_V4: return "DPS_V4";
    case RECEIVE_DP: return "RECEIVE_DP";
    case RECEIVE_TIME_DP: return "RECEIVE_TIME_DP";
    case RECEIVE_SIGN_DP: return "RECEIVE_SIGN_DP";
    case RECEIVE_SIGN_TIME_DP: return "RECEIVE_SIGN_TIME_DP";
    case RECEIVE_DP_V4: return "RECEIVE_DP_V4";
    case RECEIVE_TIME_DP_V4: return "RECEIVE_TIME_DP_V4";
    case RECEIVE_TIME1_REQ: return "RECEIVE_TIME1_REQ";
    case RECEIVE_TIME2_REQ: return "RECEIVE_TIME2_REQ";
  }
  static char buf[8];
  snprintf(buf, sizeof buf, "0x%04x", c);
  return buf;
}

bool frameAllowed(uint16_t c) {
  switch (c) {
    case DEVICE_INFO: case PAIR: case DPS: case DEVICE_STATUS: case DPS_V4:
    case RECEIVE_DP: case RECEIVE_TIME_DP: case RECEIVE_SIGN_DP: case RECEIVE_SIGN_TIME_DP:
    case RECEIVE_DP_V4: case RECEIVE_TIME_DP_V4: case RECEIVE_TIME1_REQ: case RECEIVE_TIME2_REQ:
      return true;
  }
  return false;   // unbind, reset, OTA and anything unknown: never
}

bool loginKey(const char* localKey, Keys* k) {
  memset(k, 0, sizeof *k);
  if (!localKey || strlen(localKey) < 6) return false;
  md5(localKey, 6, k->login);
  return true;
}

bool validSecKey(const char* s) {
  if (!s || strlen(s) != 16) return false;
  for (; *s; s++)
    if (*s <= ' ' || *s > '~') return false;
  return true;
}

bool loginKeyV2(const char* localKey, const char* secKey, Keys* k) {
  memset(k, 0, sizeof *k);
  if (!localKey || !validSecKey(secKey)) return false;
  size_t n = strlen(localKey);
  if (n < 6 || n > 32) return false;
  uint8_t b[48];
  memcpy(b, localKey, n);
  memcpy(b + n, secKey, 16);
  md5(b, n + 16, k->login);
  k->v2 = true;
  wipe(b, sizeof b);
  return true;
}

void sessionKeyV2(const char* localKey, const char* secKey, const uint8_t srand[6], Keys* k) {
  size_t n = strlen(localKey);
  uint8_t b[54];
  memcpy(b, localKey, n);
  memcpy(b + n, secKey, 16);
  memcpy(b + n + 16, srand, 6);
  md5(b, n + 22, k->session);
  k->haveSession = true;
  wipe(b, sizeof b);
}

void sessionKey(const char* localKey, const uint8_t srand[6], Keys* k) {
  uint8_t b[12];
  memcpy(b, localKey, 6);
  memcpy(b + 6, srand, 6);
  md5(b, 12, k->session);
  k->haveSession = true;
  wipe(b, sizeof b);
}

size_t buildMessage(const Keys& k, uint32_t seq, uint32_t respTo, uint16_t code, const uint8_t* data, size_t len,
                    const uint8_t iv[16], uint8_t* out, size_t cap) {
  if (!frameAllowed(code) || len > MAX_DATA) return 0;
  const bool info = code == DEVICE_INFO;
  if (!info && !k.haveSession) return 0;
  size_t raw = 12 + len + 2;
  size_t padded = (raw + 15) / 16 * 16;
  if (cap < 17 + padded) return 0;
  uint8_t* p = out + 17;
  memset(p, 0, padded);
  put32(p, seq);
  put32(p + 4, respTo);
  p[8] = (uint8_t)(code >> 8);
  p[9] = (uint8_t)code;
  p[10] = (uint8_t)(len >> 8);
  p[11] = (uint8_t)len;
  if (len) memcpy(p + 12, data, len);
  uint16_t c = crc16(p, 12 + len);
  p[12 + len] = (uint8_t)(c >> 8);
  p[13 + len] = (uint8_t)c;
  out[0] = k.v2 ? (info ? 14 : 15) : (info ? 4 : 5);
  memcpy(out + 1, iv, 16);
  aes::cbcEncrypt(info ? k.login : k.session, iv, p, padded, p);
  return 17 + padded;
}

size_t fragment(const uint8_t* msg, size_t n, uint8_t protoVersion, uint8_t out[][MTU], size_t lens[], size_t max) {
  size_t pos = 0, num = 0;
  while (pos < n) {
    if (num >= max) return 0;
    uint8_t* pk = out[num];
    size_t h = putVarint((uint32_t)num, pk);
    if (num == 0) {
      h += putVarint((uint32_t)n, pk + h);
      pk[h++] = (uint8_t)(protoVersion << 4);
    }
    size_t take = n - pos < MTU - h ? n - pos : MTU - h;
    memcpy(pk + h, msg + pos, take);
    lens[num] = h + take;
    pos += take;
    num++;
  }
  return num;
}

int Reassembler::feed(const uint8_t* d, size_t n) {
  size_t pos = 0;
  uint32_t num;
  if (!getVarint(d, n, &pos, &num)) { reset(); return -1; }
  if (num == 0) {
    uint32_t total;
    if (!getVarint(d, n, &pos, &total) || pos >= n || total == 0 || total > MAX_MSG) { reset(); return -1; }
    ver_ = d[pos] >> 4;
    pos++;
    have_ = true;
    len_ = 0;
    want_ = total;
    next_ = 0;
  }
  if (!have_ || num != next_) { reset(); return -1; }
  size_t take = n - pos;
  if (len_ + take > want_) { reset(); return -1; }
  memcpy(buf_ + len_, d + pos, take);
  len_ += take;
  next_++;
  if (len_ == want_) {
    have_ = false;
    return 1;
  }
  return 0;
}

bool openMessage(const Keys& k, const uint8_t* msg, size_t n, Frame* f) {
  memset(f, 0, sizeof *f);
  if (n < 17 + 16 || (n - 17) % 16 || n > MAX_MSG) return false;
  const uint8_t* key = (msg[0] == 4 || msg[0] == 14) ? k.login
                       : (msg[0] == 5 || msg[0] == 15) && k.haveSession ? k.session : nullptr;
  if (!key) return false;
  uint8_t raw[MAX_MSG];
  size_t rl = n - 17;
  aes::cbcDecrypt(key, msg + 1, msg + 17, rl, raw);
  size_t len = get16(raw + 10);
  bool ok = 12 + len <= rl && len <= MAX_DATA;
  if (ok) {
    f->seq = get32(raw);
    f->respTo = get32(raw + 4);
    f->code = get16(raw + 8);
    f->flag = msg[0];
    f->len = len;
    memcpy(f->data, raw + 12, len);
    // no room for the CRC (the frame filled its blocks exactly): taken as ha_tuya_ble takes it, unchecked
    f->crcOk = 12 + len + 2 > rl || crc16(raw, 12 + len) == get16(raw + 12 + len);
  }
  wipe(raw, sizeof raw);
  return ok;
}

bool pairingRequest(const char* uuid, const char* localKey, const char* devId, uint8_t out[PAIR_LEN]) {
  size_t u = strlen(uuid), d = strlen(devId);
  if (strlen(localKey) < 6 || u + 6 + d > PAIR_LEN) return false;
  memset(out, 0, PAIR_LEN);
  memcpy(out, uuid, u);
  memcpy(out + u, localKey, 6);
  memcpy(out + u + 6, devId, d);
  return true;
}

bool parseDeviceInfo(const uint8_t* d, size_t n, DeviceInfo* o) {
  if (n < 46) return false;
  o->devMajor = d[0];
  o->devMinor = d[1];
  o->protoMajor = d[2];
  o->protoMinor = d[3];
  o->flags = d[4];
  o->bound = d[5] != 0;
  memcpy(o->srand, d + 6, 6);
  o->hwMajor = d[12];
  o->hwMinor = d[13];
  return true;
}

size_t time1Answer(uint64_t unixMs, int16_t tz, uint8_t* out, size_t cap) {
  char t[24];
  int n = snprintf(t, sizeof t, "%llu", (unsigned long long)unixMs);
  if (n <= 0 || (size_t)n + 2 > cap) return 0;
  memcpy(out, t, (size_t)n);
  out[n] = (uint8_t)((uint16_t)tz >> 8);
  out[n + 1] = (uint8_t)tz;
  return (size_t)n + 2;
}

size_t time2Answer(uint8_t y, uint8_t mon, uint8_t day, uint8_t h, uint8_t mi, uint8_t s, uint8_t wday, int16_t tz,
                   uint8_t* out, size_t cap) {
  if (cap < 9) return 0;
  out[0] = y; out[1] = mon; out[2] = day; out[3] = h; out[4] = mi; out[5] = s; out[6] = wday;
  out[7] = (uint8_t)((uint16_t)tz >> 8);
  out[8] = (uint8_t)tz;
  return 9;
}

int32_t Dp::num() const {
  if (type == DT_BOOL) {
    for (uint8_t i = 0; i < len; i++)
      if (val[i]) return 1;
    return 0;
  }
  int32_t v = 0;
  for (uint8_t i = 0; i < len && i < 4; i++) v = (int32_t)((uint32_t)v << 8 | val[i]);
  if (type == DT_VALUE && len > 0 && len < 4 && (val[0] & 0x80)) v -= (int32_t)(1u << (8 * len));
  return v;
}

Dp makeDp(uint8_t id, uint8_t type, int32_t v) {
  Dp d;
  memset(&d, 0, sizeof d);
  d.id = id;
  d.type = type;
  if (type == DT_BOOL) { d.len = 1; d.val[0] = v ? 1 : 0; }
  else if (type == DT_VALUE) { d.len = 4; put32(d.val, (uint32_t)v); }
  else if (type == DT_ENUM) {
    if ((uint32_t)v <= 0xFF) { d.len = 1; d.val[0] = (uint8_t)v; }
    else if ((uint32_t)v <= 0xFFFF) { d.len = 2; d.val[0] = (uint8_t)(v >> 8); d.val[1] = (uint8_t)v; }
    else { d.len = 4; put32(d.val, (uint32_t)v); }
  } else { d.len = 1; d.val[0] = (uint8_t)v; }   // raw / string / bitmap: one byte
  return d;
}

size_t encodeDpsV3(const Dp* dps, size_t n, uint8_t* out, size_t cap) {
  size_t p = 0;
  for (size_t i = 0; i < n; i++) {
    if (p + 3 + dps[i].len > cap) return 0;
    out[p++] = dps[i].id;
    out[p++] = dps[i].type;
    out[p++] = dps[i].len;
    memcpy(out + p, dps[i].val, dps[i].len);
    p += dps[i].len;
  }
  return p;
}

// (1.6.1) the header is 0 and the sn, 5 bytes (ha_tuya_ble: pack(">BI", 0, seq)); up to 1.6.0 a sixth byte (0) followed,
// and a lock refused the command with two beeps and no answer
size_t encodeDpsV4(const Dp* dps, size_t n, uint32_t sn, uint8_t* out, size_t cap) {
  if (cap < 5) return 0;
  out[0] = 0;
  put32(out + 1, sn);
  size_t p = 5;
  for (size_t i = 0; i < n; i++) {
    if (p + 4 + dps[i].len > cap) return 0;
    out[p++] = dps[i].id;
    out[p++] = dps[i].type;
    out[p++] = 0;
    out[p++] = dps[i].len;
    memcpy(out + p, dps[i].val, dps[i].len);
    p += dps[i].len;
  }
  return p;
}

namespace {
int parseDps(const uint8_t* d, size_t n, size_t pos, bool v4, Dp* out, size_t max) {
  int got = 0;
  const size_t hdr = v4 ? 4 : 3;
  while (pos < n && n - pos >= hdr) {
    uint8_t id = d[pos], t = d[pos + 1];
    size_t ln = v4 ? get16(d + pos + 2) : d[pos + 2];
    pos += hdr;
    if (t > DT_BITMAP || pos + ln > n) return -1;
    if ((size_t)got < max) {
      Dp& o = out[got];
      memset(&o, 0, sizeof o);
      o.id = id;
      o.type = t;
      o.len = (uint8_t)(ln > sizeof o.val ? sizeof o.val : ln);
      memcpy(o.val, d + pos, o.len);
      got++;
    }
    pos += ln;
  }
  return got;
}
bool skipTime(const uint8_t* d, size_t n, size_t* pos) {
  if (*pos >= n) return false;
  uint8_t kind = d[(*pos)++];
  size_t sz = kind == 0 ? 13 : kind == 1 ? 4 : 0;
  if (!sz || *pos + sz > n) return false;
  *pos += sz;
  return true;
}
}  // namespace

int readReport(const Frame& f, Dp* out, size_t max, uint8_t* ack, size_t* ackLen) {
  const uint8_t* d = f.data;
  size_t n = f.len, pos = 0;
  *ackLen = 0;
  switch (f.code) {
    case RECEIVE_DP:
      return parseDps(d, n, 0, false, out, max);
    case RECEIVE_TIME_DP:
      if (!skipTime(d, n, &pos)) return -1;
      return parseDps(d, n, pos, false, out, max);
    case RECEIVE_SIGN_DP:
    case RECEIVE_SIGN_TIME_DP:
      if (n < 3) return -1;
      ack[0] = d[0]; ack[1] = d[1]; ack[2] = d[2]; ack[3] = 0;
      *ackLen = 4;
      pos = 3;
      if (f.code == RECEIVE_SIGN_TIME_DP && !skipTime(d, n, &pos)) return -1;
      return parseDps(d, n, pos, false, out, max);
    case RECEIVE_DP_V4:
    case RECEIVE_TIME_DP_V4:
      // (1.6.1) a 7-byte header - version, the sn (4), type, mode - and the ack echoes it with a status byte; bit 7 of
      // the type: no ack wanted (ha_tuya_ble's V4_REPORT_*; up to 1.6.0 six bytes, one too few: no datapoint was read)
      if (n < 7) return -1;
      memcpy(ack, d, 7);
      ack[7] = 0;
      *ackLen = (d[5] & 0x80) ? 0 : 8;
      pos = 7;
      if (f.code == RECEIVE_TIME_DP_V4 && !skipTime(d, n, &pos)) return -1;
      return parseDps(d, n, pos, true, out, max);
  }
  return -1;
}

Adv readAdv(const uint8_t* svc, size_t svcLen, const uint8_t* mfr, size_t mfrLen) {
  Adv a;
  memset(&a, 0, sizeof a);
  if (!svc || !mfr || svcLen < 2 || mfrLen <= 6) return a;
  a.tuya = true;
  a.bound = (mfr[0] & 0x80) != 0;
  a.proto = mfr[1];
  if (svc[0] > 1 || mfrLen - 6 < 16) return a;   // (1.5.7) 1 too: the product id as raw bytes, the same key
  uint8_t key[16], u[16];
  md5(svc + 1, svcLen - 1, key);
  aes::cbcDecrypt(key, key, mfr + 6, 16, u);
  bool ok = true;
  size_t k = 0;
  for (; k < 16 && u[k]; k++)
    if (u[k] <= ' ' || u[k] > '~') ok = false;
  if (ok && k >= 4) {
    memcpy(a.uuid, u, k);
    a.uuid[k] = 0;
  }
  wipe(key, sizeof key);
  wipe(u, sizeof u);
  return a;
}

// (1.5.8) Protocol 4: the identity record in 0xFD50 service data (frame control 2, product type 1, length 1,
// product bytes - exactly that long), a 4-byte manufacturer header, the uuid AES-CBC encrypted with MD5 of the whole
// record as key and IV. The bytes are TuyaOS's (tuya_ble_main.c), as ha_tuya_ble (timlaing) decodes them; a beacon,
// another version or a compressed identity is not guessed at.
Adv readAdvV4(const uint8_t* svc, size_t svcLen, const uint8_t* mfr, size_t mfrLen) {
  Adv a;
  memset(&a, 0, sizeof a);
  if (!svc || svcLen < 4 || (svc[0] >> 4) != 4 || !(svc[0] & 0x01)) return a;   // not an identity record
  if (svc[2] > 1 || svc[3] < 1 || svc[3] > 16 || svcLen != 4u + svc[3]) return a;
  a.tuya = true;
  a.proto = 4;
  a.bound = (svc[0] & 0x08) != 0;
  a.secV2 = (svc[1] & 0x04) != 0;
  a.secV2On = (svc[1] & 0x08) != 0;
  if (!mfr || mfrLen != 20 || (mfr[3] & 0x01)) return a;   // the identity is in the scan response
  uint8_t key[16], u[16];
  md5(svc, svcLen, key);
  aes::cbcDecrypt(key, key, mfr + 4, 16, u);
  bool ok = true;
  size_t k = 0;
  for (; k < 16 && u[k]; k++)
    if (u[k] <= ' ' || u[k] > '~') ok = false;
  if (ok && k >= 4) {
    memcpy(a.uuid, u, k);
    a.uuid[k] = 0;
  }
  wipe(key, sizeof key);
  wipe(u, sizeof u);
  return a;
}

Adv readAdvPayload(const uint8_t* p, size_t n) {
  const uint8_t *svc = nullptr, *mfr = nullptr, *v4 = nullptr;
  size_t sl = 0, ml = 0, vl = 0, i = 0;
  while (i + 1 < n) {
    size_t len = p[i];
    if (!len || i + 1 + len > n) break;
    uint8_t type = p[i + 1];
    const uint8_t* d = p + i + 2;
    size_t dl = len - 1;
    if (type == 0x16 && dl >= 2 && d[0] == 0x01 && d[1] == 0xA2) { svc = d + 2; sl = dl - 2; }      // 0xA201
    if (type == 0xFF && dl >= 2 && d[0] == 0xD0 && d[1] == 0x07) { mfr = d + 2; ml = dl - 2; }      // company 0x07D0
    if (type == 0x16 && dl >= 2 && d[0] == 0x50 && d[1] == 0xFD) { v4 = d + 2; vl = dl - 2; }       // 0xFD50
    i += 1 + len;
  }
  if (v4) return readAdvV4(v4, vl, mfr, ml);   // FD50 first: never a stale classic record beside it
  return readAdv(svc, sl, mfr, ml);
}

const char* presetName(uint8_t p) {
  switch (p) {
    case P_AUTO: return "auto";
    case P_UNLOCK_CHECK: return "unlock_check";
    case P_AUTO_LOCK: return "automatic_lock";
    case P_CUSTOM: return "custom";
  }
  return "?";
}

int presetFrom(const char* s) {
  if (!s) return -1;
  for (uint8_t p = 0; p <= P_CUSTOM; p++)
    if (strcmp(s, presetName(p)) == 0) return p;
  return -1;
}

Mapping presetMapping(uint8_t preset) {
  Mapping m;
  memset(&m, 0, sizeof m);
  m.batteryDp = 8;   // residual_electricity, on every Tuya lock schema seen
  if (preset == P_AUTO_LOCK) {
    // airy10's fork, product 0qxp5u7s: automatic_lock reversed (true = unlocked), lock_motor_state the same
    m.unlockDp = 33; m.unlockType = DT_BOOL; m.unlockVal = 1;
    m.lockDp = 33; m.lockType = DT_BOOL; m.lockVal = 0;
    m.stateDp = 47; m.stateReverse = true;
  } else {
    // ble_unlock_check: what the app's hold-to-open sends; the lock locks itself again
    // (1.5.8) a RAW datapoint: its bytes are built per lock (buildUnlock71) - not the boolean 1.4.0-1.5.7 sent
    m.unlockDp = 71; m.unlockType = DT_RAW; m.unlockVal = 0;
  }
  return m;
}

const char* unlock71Name(uint8_t m) {
  switch (m) {
    case U71_EMPTY: return "empty";
    case U71_TIME: return "time";
    case U71_STORED: return "stored";
    case U71_BOOL: return "bool";
    default: return "auto";
  }
}

int unlock71From(const char* s) {
  if (!s) return -1;
  for (uint8_t m = 0; m <= U71_BOOL; m++)
    if (strcmp(s, unlock71Name(m)) == 0) return m;
  return -1;
}

static int b64val(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

bool decodeUnlockCheck(const char* b64, uint8_t out[19]) {
  if (!b64 || strlen(b64) != 28) return false;   // 19 bytes: 28 characters, the last two '='
  uint8_t b[21];
  size_t o = 0;
  for (size_t i = 0; i < 28; i += 4) {
    int v[4];
    for (int k = 0; k < 4; k++) {
      char c = b64[i + k];
      v[k] = c == '=' ? (i == 24 && k >= 2 ? 0 : -2) : b64val(c);
      if (v[k] < 0) { wipe(b, sizeof b); return false; }
    }
    uint32_t w = ((uint32_t)v[0] << 18) | ((uint32_t)v[1] << 12) | ((uint32_t)v[2] << 6) | (uint32_t)v[3];
    b[o++] = (uint8_t)(w >> 16);
    b[o++] = (uint8_t)(w >> 8);
    b[o++] = (uint8_t)w;
  }
  bool ok = b64[26] == '=' && b64[27] == '=' && b[19] == 0 && b[20] == 0;
  ok = ok && !((b[0] == 0 && b[1] == 0) || (b[0] == 0xFF && b[1] == 0xFF));   // member id
  ok = ok && b[2] == 0xFF && b[3] == 0xFF && b[12] == 0x01 && b[17] == 0 && b[18] == 0;
  for (int i = 4; ok && i < 12; i++) ok = b[i] >= '0' && b[i] <= '9';
  if (ok) memcpy(out, b, 19);
  wipe(b, sizeof b);
  return ok;
}

int buildUnlock71(uint8_t mode, const uint8_t* check, bool haveCheck, uint32_t unixTime, uint8_t* out) {
  if (mode == U71_AUTO) mode = haveCheck ? U71_TIME : U71_EMPTY;
  if (mode == U71_EMPTY) return 0;
  if (mode == U71_BOOL) { out[0] = 1; return 1; }
  if (!haveCheck || !check) return -1;
  if (mode == U71_TIME && unixTime < 1577836800u) return -1;   // the clock is not set (before 2020)
  out[0] = 0xFF; out[1] = 0xFF;
  out[2] = check[0]; out[3] = check[1];          // member id
  memcpy(out + 4, check + 4, 8);                 // check code
  out[12] = 0x01;
  if (mode == U71_TIME) {
    out[13] = (uint8_t)(unixTime >> 24); out[14] = (uint8_t)(unixTime >> 16);
    out[15] = (uint8_t)(unixTime >> 8); out[16] = (uint8_t)unixTime;
  } else {
    memcpy(out + 13, check + 13, 4);
  }
  out[17] = 0x00; out[18] = 0x01;
  return 19;
}

uint8_t decideAuto(const uint8_t* ids, size_t n) {
  for (size_t i = 0; i < n; i++)
    if (ids[i] == 47 || ids[i] == 33) return P_AUTO_LOCK;
  return P_UNLOCK_CHECK;
}

int stateFrom(const Mapping& m, const Dp& d) {
  if (!m.stateDp || d.id != m.stateDp || (d.type != DT_BOOL && d.type != DT_ENUM && d.type != DT_VALUE)) return -1;
  bool on = d.num() != 0;
  return (m.stateReverse ? !on : on) ? 1 : 0;
}

int batteryFrom(const Mapping& m, const Dp& d) {
  if (!m.batteryDp || d.id != m.batteryDp) return -1;
  int32_t v = d.num();
  if (d.type == DT_ENUM) return v <= 0 ? 10 : v == 1 ? 50 : 100;   // low / middle / high
  if (d.type != DT_VALUE || v < 0 || v > 100) return -1;
  return (int)v;
}

int batteryAccept(int prev, int got, int* held) {
  if (got < 0) return prev;
  bool suspect = got <= 5 && prev >= 0 && prev - got >= 20;
  if (!suspect) { *held = -1; return got; }
  if (*held >= 0 && (*held > got ? *held - got : got - *held) <= 5) { *held = -1; return got; }   // said twice: real
  *held = got;
  return prev;
}

void dpsText(const Dp* dps, size_t n, char* out, size_t cap) {
  size_t p = 0;
  if (cap) out[0] = 0;
  for (size_t i = 0; i < n && p + 1 < cap; i++) {
    char one[24];
    if (dps[i].type == DT_RAW || dps[i].type == DT_STRING || dps[i].type == DT_BITMAP)
      snprintf(one, sizeof one, "%s%u=(%u B)", i ? " " : "", dps[i].id, dps[i].len);
    else
      snprintf(one, sizeof one, "%s%u=%ld", i ? " " : "", dps[i].id, (long)dps[i].num());
    size_t l = strlen(one);
    if (p + l + 1 > cap) {
      if (p + 2 <= cap) { out[p++] = '~'; out[p] = 0; }
      break;
    }
    memcpy(out + p, one, l + 1);
    p += l;
  }
}

bool Session::begin(const char* uuid, const char* localKey, const char* devId, uint8_t protoFromAdv, RandFn rnd,
                    const char* secKey) {
  end();
  if (secKey && *secKey && !validSecKey(secKey)) return false;
  if (!validUuid(uuid) || !validLocalKey(localKey) || !validDevId(devId) || !rnd) return false;
  if (strlen(uuid) + 6 + strlen(devId) > PAIR_LEN) return false;
  strcpy(uuid_, uuid);
  strcpy(key_, localKey);
  strcpy(dev_, devId);
  if (secKey && *secKey) {
    strcpy(sec_, secKey);
    loginKeyV2(key_, sec_, &keys_);
  } else {
    loginKey(key_, &keys_);
  }
  proto_ = protoFromAdv ? protoFromAdv : 2;
  rnd_ = rnd;
  return true;
}

void Session::end() {
  wipe(&keys_, sizeof keys_);
  wipe(key_, sizeof key_);
  wipe(uuid_, sizeof uuid_);
  wipe(dev_, sizeof dev_);
  wipe(sec_, sizeof sec_);
  memset(&info_, 0, sizeof info_);
  in_.reset();
  seq_ = 1;
  dpSn_ = 1;
}

bool Session::info(Packets* out, uint32_t* seq, bool app) {
  uint8_t cap[2] = {0x00, (uint8_t)(app ? 0xF3 : 0x14)};
  if (!app && proto_ < 4) return request(DEVICE_INFO, nullptr, 0, out, seq);
  uint32_t s = seq_;
  if (!send(DEVICE_INFO, 0, cap, sizeof cap, out, app ? 2 : 4)) return false;
  if (seq) *seq = s;
  return true;
}

bool Session::send(uint16_t code, uint32_t respTo, const uint8_t* data, size_t len, Packets* out, uint8_t marker) {
  out->n = 0;
  uint8_t iv[16], msg[MAX_MSG];
  rnd_(iv, sizeof iv);
  size_t m = buildMessage(keys_, seq_, respTo, code, data, len, iv, msg, sizeof msg);
  if (m) out->n = fragment(msg, m, marker ? marker : proto_, out->pk, out->len, MAX_PACKETS);
  wipe(msg, sizeof msg);
  if (!out->n) return false;
  seq_++;
  return true;
}

bool Session::request(uint16_t code, const uint8_t* data, size_t len, Packets* out, uint32_t* seq) {
  uint32_t s = seq_;
  if (!send(code, 0, data, len, out)) return false;
  if (seq) *seq = s;
  return true;
}

bool Session::pair(Packets* out, uint32_t* seq) {
  uint8_t pr[PAIR_LEN];
  if (!pairingRequest(uuid_, key_, dev_, pr)) return false;
  bool ok = request(PAIR, pr, sizeof pr, out, seq);
  wipe(pr, sizeof pr);
  return ok;
}

bool Session::setDps(const Dp* dps, size_t n, Packets* out, uint32_t* seq) {
  uint8_t b[MAX_DATA];
  if (proto_ >= 4) {
    size_t l = encodeDpsV4(dps, n, dpSn_++, b, sizeof b);
    return l && request(DPS_V4, b, l, out, seq);
  }
  size_t l = encodeDpsV3(dps, n, b, sizeof b);
  return l && request(DPS, b, l, out, seq);
}

Got Session::feed(const uint8_t* d, size_t n, const LocalTime& now, Packets* reply) {
  Got g;
  memset(&g, 0, sizeof g);
  reply->n = 0;
  int r = in_.feed(d, n);
  if (r == 0) return g;
  if (r < 0) { g.kind = Got::BAD; return g; }
  Frame* f = new Frame;
  if (!f) { g.kind = Got::BAD; return g; }
  if (!openMessage(keys_, in_.message(), in_.length(), f) || !f->crcOk) {
    g.kind = Got::BAD;
    wipe(f, sizeof *f);
    delete f;
    return g;
  }
  g.code = f->code;
  if (f->respTo) {
    g.kind = Got::ANSWER;
    g.respTo = f->respTo;
    if (f->code == DEVICE_INFO) {
      if (parseDeviceInfo(f->data, f->len, &info_)) {
        if (keys_.v2) sessionKeyV2(key_, sec_, info_.srand, &keys_);
        else sessionKey(key_, info_.srand, &keys_);
        proto_ = info_.protoMajor ? info_.protoMajor : proto_;
        g.result = 0;
      } else {
        g.result = -1;
      }
    } else if (f->code == PAIR) {
      g.result = f->len == 1 ? (f->data[0] == 2 ? 0 : f->data[0]) : -1;   // 2: already paired, fine
    } else if (f->code == DPS_V4 && f->len >= 6) {
      g.result = f->data[5];   // (1.6.1) the write's 5-byte header echoed, then its result (a real lock: 0 when it opened)
    } else {
      g.result = f->len == 1 ? f->data[0] : 0;
    }
  } else if (f->code == RECEIVE_TIME1_REQ || f->code == RECEIVE_TIME2_REQ) {
    g.kind = Got::TIME;
    uint8_t t[24];
    size_t tl = f->code == RECEIVE_TIME1_REQ
                    ? time1Answer(now.unixMs, now.tzHundredths, t, sizeof t)
                    : time2Answer(now.y, now.mon, now.day, now.h, now.mi, now.s, now.wday, now.tzHundredths, t, sizeof t);
    if (tl) send(f->code, f->seq, t, tl, reply);
  } else {
    uint8_t ack[8];
    size_t al = 0;
    int k = readReport(*f, g.dps, sizeof g.dps / sizeof g.dps[0], ack, &al);
    if (k < 0) {
      g.kind = Got::BAD;
    } else {
      g.kind = Got::REPORT;
      g.nDps = k;
      if (al) send(f->code, f->seq, ack, al, reply);   // answered as the app does; (1.6.1) unless it asks for none
    }
  }
  wipe(f, sizeof *f);
  delete f;
  return g;
}

bool validUuid(const char* s) { return printable(s, 4, 32); }
bool validLocalKey(const char* s) { return printable(s, 6, 32); }
bool validDevId(const char* s) { return printable(s, 4, 32); }

// ---- (1.5.8) an advertisement in words ------------------------------------------------------------------------------
void describeAdv(const uint8_t* p, size_t n, char* out, size_t cap) {
  if (!out || !cap) return;
  out[0] = 0;
  size_t o = 0;
  auto put = [&](const char* s) {
    while (*s && o + 1 < cap) out[o++] = *s++;
    out[o] = 0;
  };
  char tmp[48];
  bool tuya = false;
  char name[24] = {0};
  char mfr[40] = {0}, svc[48] = {0}, lst[48] = {0};
  size_t i = 0;
  while (p && i + 1 < n) {
    size_t len = p[i];
    if (!len || i + 1 + len > n) break;
    uint8_t type = p[i + 1];
    const uint8_t* d = p + i + 2;
    size_t dl = len - 1;
    if ((type == 0x08 || type == 0x09) && !name[0]) {
      size_t k = 0;
      for (size_t j = 0; j < dl && k + 1 < sizeof name; j++) name[k++] = (d[j] >= 0x20 && d[j] < 0x7F) ? (char)d[j] : '.';
      name[k] = 0;
    } else if (type == 0xFF && dl >= 2) {
      unsigned c = d[0] | (d[1] << 8);
      if (c == 0x07D0) tuya = true;
      snprintf(tmp, sizeof tmp, "%s%04X", mfr[0] ? "," : "", c);
      if (strlen(mfr) + strlen(tmp) < sizeof mfr) strcat(mfr, tmp);
    } else if (type == 0x16 && dl >= 2) {
      unsigned u = d[0] | (d[1] << 8);
      if (u == 0xA201 || u == 0xFD50) tuya = true;
      snprintf(tmp, sizeof tmp, "%s%04X", svc[0] ? "," : "", u);
      if (strlen(svc) + strlen(tmp) < sizeof svc) strcat(svc, tmp);
    } else if ((type == 0x02 || type == 0x03) && dl >= 2) {
      for (size_t j = 0; j + 1 < dl; j += 2) {
        unsigned u = d[j] | (d[j + 1] << 8);
        if (u == 0xA201 || u == 0xFD50 || u == 0x1910) tuya = true;
        snprintf(tmp, sizeof tmp, "%s%04X", lst[0] ? "," : "", u);
        if (strlen(lst) + strlen(tmp) < sizeof lst) strcat(lst, tmp);
      }
    }
    i += 1 + len;
  }
  if (tuya) put("tuya? ");
  if (name[0]) { put("name '"); put(name); put("' "); }
  if (mfr[0]) { put("mfr "); put(mfr); put(" "); }
  if (svc[0]) { put("svcdata "); put(svc); put(" "); }
  if (lst[0]) { put("svc "); put(lst); put(" "); }
  put("raw ");
  static const char* hx = "0123456789abcdef";
  for (size_t j = 0; p && j < n && o + 2 < cap; j++) {
    out[o++] = hx[p[j] >> 4];
    out[o++] = hx[p[j] & 15];
  }
  out[o] = 0;
}

}  // namespace tuyalock
}  // namespace gw
