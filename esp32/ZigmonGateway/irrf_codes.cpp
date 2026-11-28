// ZIGMon ESP32 Gateway - learned IR and 433 MHz codes (see irrf_codes.h). Portable.
#include "irrf_codes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core_util.h"

namespace gw {
namespace irrf {

// ---- raw timings ---------------------------------------------------------------------------------

namespace {

void putU16(uint8_t* p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xFF);
  p[1] = (uint8_t)(v >> 8);
}
uint16_t getU16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

// Clusters of timings: each starts at its smallest member and takes every value up to 15 % + 40 µs
// above it. Returns the number of clusters, or RAW_BUCKETS + 1 when there would be more. The
// centre of a cluster is the middle of its range (so no member is off by more than half of it).
size_t clusters(const uint16_t* us, size_t n, uint16_t* lo, uint16_t* hi) {
  // a sorted copy, without allocating: selection by repeated minimum above the last cluster
  size_t nb = 0;
  uint32_t floor = 0;   // every value < floor is in a cluster already
  for (;;) {
    uint32_t m = 0xFFFFFFFF;
    for (size_t i = 0; i < n; i++)
      if (us[i] >= floor && us[i] < m) m = us[i];
    if (m == 0xFFFFFFFF) break;
    if (nb == RAW_BUCKETS) return RAW_BUCKETS + 1;
    uint32_t top = m + m * 15 / 100 + 40;
    uint32_t mx = m;
    for (size_t i = 0; i < n; i++)
      if (us[i] >= m && us[i] <= top && us[i] > mx) mx = us[i];
    lo[nb] = (uint16_t)m;
    hi[nb] = (uint16_t)mx;
    nb++;
    floor = mx + 1;
  }
  return nb;
}

size_t varintLen(uint32_t v) {
  size_t n = 1;
  while (v >= 0x80) { v >>= 7; n++; }
  return n;
}

}  // namespace

size_t packRaw(const uint16_t* us, size_t n, uint8_t* out, size_t cap, const char** why) {
  static const char* kNone = "no timings";
  static const char* kLong = "too long to store (more than 400 marks and spaces)";
  static const char* kBig = "too complex to store (more than 256 bytes packed)";
  static const char* kZero = "a zero-length timing";
  const char* dummy;
  if (!why) why = &dummy;
  *why = nullptr;
  if (!us || n == 0) { *why = kNone; return 0; }
  if (n > RAW_MAX) { *why = kLong; return 0; }
  for (size_t i = 0; i < n; i++)
    if (us[i] == 0) { *why = kZero; return 0; }
  uint16_t lo[RAW_BUCKETS], hi[RAW_BUCKETS];
  size_t nb = clusters(us, n, lo, hi);
  size_t dictLen = nb <= RAW_BUCKETS ? 2 + 2 * nb + 2 + (n + 1) / 2 : (size_t)-1;
  size_t varLen = 3;
  for (size_t i = 0; i < n; i++) varLen += varintLen((us[i] + 4u) / 8u);
  size_t need = dictLen < varLen ? dictLen : varLen;
  if (need > RAW_BYTES_MAX) { *why = kBig; return 0; }
  if (need > cap) { *why = kBig; return 0; }
  if (dictLen <= varLen) {
    out[0] = RAW_DICT;
    out[1] = (uint8_t)nb;
    for (size_t b = 0; b < nb; b++) putU16(out + 2 + 2 * b, (uint16_t)((lo[b] + (uint32_t)hi[b]) / 2));
    uint8_t* p = out + 2 + 2 * nb;
    putU16(p, (uint16_t)n);
    p += 2;
    memset(p, 0, (n + 1) / 2);
    for (size_t i = 0; i < n; i++) {
      uint8_t idx = 0;
      for (size_t b = 0; b < nb; b++)
        if (us[i] >= lo[b] && us[i] <= hi[b]) { idx = (uint8_t)b; break; }
      p[i / 2] |= (uint8_t)(i % 2 ? idx : idx << 4);
    }
    return dictLen;
  }
  out[0] = RAW_VARINT;
  putU16(out + 1, (uint16_t)n);
  size_t k = 3;
  for (size_t i = 0; i < n; i++) {
    uint32_t v = (us[i] + 4u) / 8u;
    if (v == 0) v = 1;
    while (v >= 0x80) { out[k++] = (uint8_t)(0x80 | (v & 0x7F)); v >>= 7; }
    out[k++] = (uint8_t)v;
  }
  return k;
}

size_t rawCount(const uint8_t* in, size_t len) {
  if (!in || len < 3) return 0;
  if (in[0] == RAW_DICT) {
    size_t nb = in[1];
    if (nb == 0 || nb > RAW_BUCKETS || len < 2 + 2 * nb + 2) return 0;
    size_t n = getU16(in + 2 + 2 * nb);
    if (n == 0 || n > RAW_MAX || len != 2 + 2 * nb + 2 + (n + 1) / 2) return 0;
    return n;
  }
  if (in[0] == RAW_VARINT) {
    size_t n = getU16(in + 1);
    if (n == 0 || n > RAW_MAX) return 0;
    return n;
  }
  return 0;
}

size_t unpackRaw(const uint8_t* in, size_t len, uint16_t* us, size_t cap) {
  size_t n = rawCount(in, len);
  if (!n || n > cap) return 0;
  if (in[0] == RAW_DICT) {
    size_t nb = in[1];
    const uint8_t* p = in + 2 + 2 * nb + 2;
    for (size_t i = 0; i < n; i++) {
      uint8_t idx = i % 2 ? (p[i / 2] & 0x0F) : (p[i / 2] >> 4);
      if (idx >= nb) return 0;
      us[i] = getU16(in + 2 + 2 * idx);
    }
    return n;
  }
  size_t k = 3;
  for (size_t i = 0; i < n; i++) {
    uint32_t v = 0;
    int shift = 0;
    for (;;) {
      if (k >= len || shift > 21) return 0;
      uint8_t b = in[k++];
      v |= (uint32_t)(b & 0x7F) << shift;
      shift += 7;
      if (!(b & 0x80)) break;
    }
    v *= 8;
    us[i] = (uint16_t)(v > 0xFFFF ? 0xFFFF : v);
  }
  return k == len ? n : 0;
}

uint32_t rawHash(const uint16_t* us, size_t n) {
  // As IRremoteESP8266's decodeHash: FNV-1 over "is the timing two later shorter, the same, longer".
  uint32_t h = 2166136261u;
  for (size_t i = 0; i + 2 < n; i++) {
    uint32_t a = us[i], b = us[i + 2];
    uint32_t v = b * 10 < a * 8 ? 0 : a * 10 < b * 8 ? 2 : 1;
    h = (h * 16777619u) ^ v;
  }
  return h;
}

bool rawSimilar(const uint16_t* a, size_t na, const uint16_t* b, size_t nb) {
  if (na != nb || !na) return false;
  for (size_t i = 0; i < na; i++) {
    uint32_t x = a[i], y = b[i];
    uint32_t d = x > y ? x - y : y - x;
    uint32_t big = x > y ? x : y;
    if (d > 150 && d * 4 > big) return false;
  }
  return true;
}

// ---- IR codes ------------------------------------------------------------------------------------

void clearCode(IrCode* c) {
  memset(c, 0, sizeof *c);
  c->khz = KHZ_DEFAULT;
}

bool protoNameOk(const char* s) {
  if (!s) return false;
  size_t n = strlen(s);
  if (n < 2 || n >= PROTO_LEN) return false;
  for (size_t i = 0; i < n; i++) {
    char ch = s[i];
    if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')) return false;
  }
  return true;
}

bool sameCode(const IrCode& a, const IrCode& b) {
  if (a.kind != b.kind) return false;
  switch (a.kind) {
    case K_PROTO: return strcmp(a.proto, b.proto) == 0 && a.bits == b.bits && a.value == b.value;
    case K_STATE: return strcmp(a.proto, b.proto) == 0 && a.len == b.len && memcmp(a.data, b.data, a.len) == 0;
    case K_RAW: {
      uint16_t x[RAW_MAX], y[RAW_MAX];
      size_t nx = unpackRaw(a.data, a.len, x, RAW_MAX), ny = unpackRaw(b.data, b.len, y, RAW_MAX);
      return nx && rawSimilar(x, nx, y, ny);
    }
    default: return false;
  }
}

void codeText(const IrCode& c, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  switch (c.kind) {
    case K_PROTO:
      snprintf(out, cap, "%s:%u:0x%08lX%08lX", c.proto, (unsigned)c.bits, (unsigned long)(c.value >> 32),
               (unsigned long)(c.value & 0xFFFFFFFFu));
      // drop leading zeros after 0x, keeping at least one digit
      {
        char* x = strstr(out, ":0x");
        if (x) {
          char* d = x + 3;
          char* s = d;
          while (*s == '0' && s[1]) s++;
          memmove(d, s, strlen(s) + 1);
        }
      }
      break;
    case K_STATE: {
      int k = snprintf(out, cap, "%s:state:", c.proto);
      if (k < 0 || (size_t)k >= cap) return;
      size_t pos = (size_t)k;
      for (size_t i = 0; i < c.len && pos + 2 < cap; i++) {
        snprintf(out + pos, cap - pos, "%02x", c.data[i]);
        pos += 2;
      }
      break;
    }
    case K_RAW:
      snprintf(out, cap, "raw:%u:#%u", (unsigned)c.khz, (unsigned)rawCount(c.data, c.len));
      break;
    default:
      break;
  }
}

namespace {

bool parseU64(const char* s, uint64_t* out) {
  if (!s || !*s) return false;
  int base = 10;
  if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; if (!*s) return false; }
  uint64_t v = 0;
  for (; *s; s++) {
    int d;
    if (*s >= '0' && *s <= '9') d = *s - '0';
    else if (base == 16 && *s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
    else if (base == 16 && *s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
    else return false;
    if (v > (UINT64_MAX - (uint64_t)d) / (uint64_t)base) return false;   // overflow
    v = v * (uint64_t)base + (uint64_t)d;
  }
  *out = v;
  return true;
}

}  // namespace

bool parseCode(const char* s, IrCode* c, bool* keep, const char** why) {
  const char* dummy;
  if (!why) why = &dummy;
  *keep = false;
  clearCode(c);
  if (!s || !*s) { *why = "empty"; return false; }
  char buf[640];
  if (strlen(s) >= sizeof buf) { *why = "too long"; return false; }
  copyStr(buf, sizeof buf, s);
  char* a = buf;
  char* b = strchr(a, ':');
  if (!b) { *why = "PROTOCOL:bits:value, PROTOCOL:state:hex or raw:kHz:µs,µs,..."; return false; }
  *b++ = 0;
  char* v = strchr(b, ':');
  if (!v) { *why = "PROTOCOL:bits:value, PROTOCOL:state:hex or raw:kHz:µs,µs,..."; return false; }
  *v++ = 0;
  if (strcmp(a, "raw") == 0 || strcmp(a, "RAW") == 0) {
    uint32_t khz = 0;
    if (!parseU32(b, &khz) || khz < 30 || khz > 60) { *why = "raw: the carrier is 30-60 kHz"; return false; }
    if (v[0] == '#') { *keep = true; return true; }
    uint16_t us[RAW_MAX];
    size_t n = 0;
    for (char* t = v; *t;) {
      char* e = strchr(t, ',');
      if (e) *e = 0;
      uint32_t x = 0;
      if (!parseU32(t, &x) || x == 0 || x > RAW_US_MAX) { *why = "raw: each timing 1-65000 µs"; return false; }
      if (n == RAW_MAX) { *why = "raw: at most 400 timings"; return false; }
      us[n++] = (uint16_t)x;
      if (!e) break;
      t = e + 1;
    }
    size_t len = packRaw(us, n, c->data, sizeof c->data, why);
    if (!len) return false;
    c->kind = K_RAW;
    c->khz = (uint8_t)khz;
    c->len = (uint16_t)len;
    return true;
  }
  if (!protoNameOk(a)) { *why = "the protocol: as the library names it (NEC, SONY, SAMSUNG, ...)"; return false; }
  copyStr(c->proto, sizeof c->proto, a);
  if (strcmp(b, "state") == 0) {
    size_t hl = strlen(v);
    if (hl < 2 || hl % 2 || hl / 2 > STATE_MAX || !fromHex(v, hl, c->data, hl / 2)) {
      *why = "state: 1-53 bytes in hex";
      return false;
    }
    c->kind = K_STATE;
    c->len = (uint16_t)(hl / 2);
    c->bits = (uint16_t)(c->len * 8);
    return true;
  }
  uint32_t bits = 0;
  if (!parseU32(b, &bits) || bits < 1 || bits > 64) { *why = "bits: 1-64"; return false; }
  uint64_t val = 0;
  if (!parseU64(v, &val)) { *why = "value: a number (0x... for hex)"; return false; }
  if (bits < 64 && (val >> bits)) { *why = "value: more bits than the code has"; return false; }
  c->kind = K_PROTO;
  c->bits = (uint16_t)bits;
  c->value = val;
  return true;
}

// ---- records ---------------------------------------------------------------------------------------

namespace {

struct W {
  uint8_t* p;
  size_t cap, n;
  bool ok;
  void u8(uint8_t v) { if (n + 1 > cap) { ok = false; return; } p[n++] = v; }
  void u16(uint16_t v) { u8((uint8_t)(v & 0xFF)); u8((uint8_t)(v >> 8)); }
  void u32(uint32_t v) { u16((uint16_t)(v & 0xFFFF)); u16((uint16_t)(v >> 16)); }
  void u64(uint64_t v) { u32((uint32_t)(v & 0xFFFFFFFFu)); u32((uint32_t)(v >> 32)); }
  void str(const char* s, size_t max) {
    size_t l = strnlen(s, max - 1);
    u8((uint8_t)l);
    for (size_t i = 0; i < l; i++) u8((uint8_t)s[i]);
  }
  void bytes(const uint8_t* b, size_t l) { for (size_t i = 0; i < l; i++) u8(b[i]); }
};

struct R {
  const uint8_t* p;
  size_t len, n;
  bool ok;
  uint8_t u8() { if (n + 1 > len) { ok = false; return 0; } return p[n++]; }
  uint16_t u16() { uint16_t a = u8(); return (uint16_t)(a | (u8() << 8)); }
  uint32_t u32() { uint32_t a = u16(); return a | ((uint32_t)u16() << 16); }
  uint64_t u64() { uint64_t a = u32(); return a | ((uint64_t)u32() << 32); }
  void str(char* out, size_t max) {
    size_t l = u8();
    if (l >= max || n + l > len) { ok = false; out[0] = 0; return; }
    memcpy(out, p + n, l);
    out[l] = 0;
    n += l;
  }
};

}  // namespace

bool idOk(const char* s) {
  if (!s || !*s || strlen(s) >= ID_LEN) return false;
  for (const char* p = s; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) return false;
  return true;
}

size_t encodeButton(const IrButton& b, uint8_t* out, size_t cap) {
  W w{out, cap, 0, true};
  w.u8(1);
  w.u8(b.code.kind);
  w.u8(b.code.khz);
  w.u8(b.repeat);
  w.u16(b.code.bits);
  w.u64(b.code.value);
  w.str(b.id, ID_LEN);
  w.str(b.name, NAME_LEN);
  w.str(b.remote, GROUP_LEN);
  w.str(b.code.proto, PROTO_LEN);
  uint16_t l = b.code.len > DATA_MAX ? (uint16_t)DATA_MAX : b.code.len;
  w.u16(l);
  w.bytes(b.code.data, l);
  return w.ok ? w.n : 0;
}

bool decodeButton(const uint8_t* in, size_t len, IrButton* b) {
  memset(b, 0, sizeof *b);
  R r{in, len, 0, true};
  if (r.u8() != 1) return false;
  b->code.kind = r.u8();
  b->code.khz = r.u8();
  b->repeat = r.u8();
  b->code.bits = r.u16();
  b->code.value = r.u64();
  r.str(b->id, ID_LEN);
  r.str(b->name, NAME_LEN);
  r.str(b->remote, GROUP_LEN);
  r.str(b->code.proto, PROTO_LEN);
  uint16_t l = r.u16();
  if (!r.ok || l > DATA_MAX || r.n + l != len) return false;
  memcpy(b->code.data, in + r.n, l);
  b->code.len = l;
  if (!idOk(b->id) || b->repeat > 5) return false;
  switch (b->code.kind) {
    case K_PROTO: return protoNameOk(b->code.proto) && b->code.bits >= 1 && b->code.bits <= 64;
    case K_STATE: return protoNameOk(b->code.proto) && l >= 1 && l <= STATE_MAX;
    case K_RAW: return rawCount(b->code.data, l) > 0 && b->code.khz >= 30 && b->code.khz <= 60;
    default: return false;
  }
}

// ---- 433 MHz -----------------------------------------------------------------------------------------

uint16_t rfDefaultPulse(uint8_t proto) {
  static const uint16_t k[RF_PROTO_MAX] = {350, 650, 100, 380, 500, 450, 150, 200, 200, 365, 270, 320};
  return proto >= 1 && proto <= RF_PROTO_MAX ? k[proto - 1] : 0;
}

bool rfValid(const RfCode& c, const char** why) {
  const char* dummy;
  if (!why) why = &dummy;
  if (c.proto < 1 || c.proto > RF_PROTO_MAX) { *why = "protocol: 1-12 (rc-switch)"; return false; }
  if (c.bits < 1 || c.bits > 32) { *why = "bits: 1-32"; return false; }
  if (c.pulse < 50 || c.pulse > 2000) { *why = "pulse: 50-2000 µs"; return false; }
  if (c.bits < 32 && (c.value >> c.bits)) { *why = "value: more bits than the code has"; return false; }
  return true;
}

void rfText(const RfCode& c, char* out, size_t cap) {
  snprintf(out, cap, "%u:%u:%lu:%u", (unsigned)c.proto, (unsigned)c.bits, (unsigned long)c.value, (unsigned)c.pulse);
}

bool rfParse(const char* s, RfCode* c, const char** why) {
  const char* dummy;
  if (!why) why = &dummy;
  memset(c, 0, sizeof *c);
  char buf[48];
  if (!s || !copyStr(buf, sizeof buf, s)) { *why = "protocol:bits:value[:pulse]"; return false; }
  char* part[4] = {nullptr, nullptr, nullptr, nullptr};
  int n = 0;
  for (char* t = buf;;) {
    part[n++] = t;
    char* e = strchr(t, ':');
    if (!e) break;
    if (n == 4) { *why = "protocol:bits:value[:pulse]"; return false; }
    *e = 0;
    t = e + 1;
  }
  if (n < 3) { *why = "protocol:bits:value[:pulse]"; return false; }
  uint32_t p = 0, b = 0, pulse = 0;
  uint64_t v = 0;
  if (!parseU32(part[0], &p) || p > 255) { *why = "protocol: 1-12 (rc-switch)"; return false; }
  if (!parseU32(part[1], &b) || b > 255) { *why = "bits: 1-32"; return false; }
  if (!parseU64(part[2], &v) || v > 0xFFFFFFFFull) { *why = "value: a number up to 32 bits"; return false; }
  c->proto = (uint8_t)p;
  c->bits = (uint8_t)b;
  c->value = (uint32_t)v;
  if (n == 4) {
    if (!parseU32(part[3], &pulse) || pulse > 65535) { *why = "pulse: 50-2000 µs"; return false; }
    c->pulse = (uint16_t)pulse;
  } else {
    c->pulse = rfDefaultPulse(c->proto);
  }
  return rfValid(*c, why);
}

const char* rfKindName(uint8_t k) {
  switch (k) {
    case RK_BUTTON: return "button";
    case RK_SWITCH: return "switch";
    case RK_SENSOR: return "sensor";
    default: return "?";
  }
}

int rfParseKind(const char* s) {
  if (!s) return -1;
  for (int k = 0; k < 3; k++)
    if (strcmp(s, rfKindName((uint8_t)k)) == 0) return k;
  return -1;
}

namespace {
void putRf(W& w, const RfCode& c) {
  w.u8(c.proto);
  w.u8(c.bits);
  w.u16(c.pulse);
  w.u32(c.value);
}
void getRf(R& r, RfCode* c) {
  c->proto = r.u8();
  c->bits = r.u8();
  c->pulse = r.u16();
  c->value = r.u32();
}
}  // namespace

size_t encodeRf(const RfEntry& e, uint8_t* out, size_t cap) {
  W w{out, cap, 0, true};
  w.u8(1);
  w.u8(e.kind);
  w.u16(e.holdS);
  w.str(e.id, ID_LEN);
  w.str(e.name, NAME_LEN);
  putRf(w, e.on);
  putRf(w, e.off);
  return w.ok ? w.n : 0;
}

bool decodeRf(const uint8_t* in, size_t len, RfEntry* e) {
  memset(e, 0, sizeof *e);
  R r{in, len, 0, true};
  if (r.u8() != 1) return false;
  e->kind = r.u8();
  e->holdS = r.u16();
  r.str(e->id, ID_LEN);
  r.str(e->name, NAME_LEN);
  getRf(r, &e->on);
  getRf(r, &e->off);
  if (!r.ok || r.n != len || !idOk(e->id) || e->kind > RK_SENSOR) return false;
  if (!rfValid(e->on, nullptr)) return false;
  if (e->kind == RK_SWITCH && (!rfValid(e->off, nullptr) || rfSame(e->on, e->off))) return false;
  if (e->kind == RK_SENSOR && (e->holdS < 1 || e->holdS > HOLD_MAX_S)) return false;
  return true;
}

}  // namespace irrf
}  // namespace gw
