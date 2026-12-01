// ZIGMon ESP32 Gateway - BLE presence logic (portable).
#include "blepresence_logic.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace blepresence {

bool parseIbeacon(const bleadv::Advert& a, Ibeacon* out) {
  uint16_t co;
  const uint8_t* p;
  size_t n;
  if (!bleadv::manufacturer(a, &co, &p, &n) || co != 0x004C || n < 23 || p[0] != 0x02 || p[1] != 0x15) return false;
  memcpy(out->uuid, p + 2, 16);
  out->major = bleadv::be16(p + 18);
  out->minor = bleadv::be16(p + 20);
  out->txPower = (int8_t)p[22];
  return true;
}

static int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parseUuid(const char* s, uint8_t out[16]) {
  if (!s) return false;
  size_t len = strlen(s);
  bool dashed = len == 36;
  if (!dashed && len != 32) return false;
  if (dashed && (s[8] != '-' || s[13] != '-' || s[18] != '-' || s[23] != '-')) return false;
  int k = 0;
  for (size_t i = 0; i < len; i++) {
    if (dashed && (i == 8 || i == 13 || i == 18 || i == 23)) continue;
    int hi = hexv(s[i]), lo = i + 1 < len ? hexv(s[i + 1]) : -1;
    if (hi < 0 || lo < 0) return false;
    out[k++] = (uint8_t)(hi << 4 | lo);
    i++;
  }
  return k == 16;
}

void uuidStr(const uint8_t u[16], char out[37]) {
  snprintf(out, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", u[0], u[1], u[2], u[3],
           u[4], u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
}

bool isRpa(uint8_t addrType, const uint8_t mac[6]) { return addrType == 1 && (mac[0] & 0xC0) == 0x40; }

bool rpaMatches(const aes::Key128& irk, const uint8_t mac[6]) {
  uint8_t in[16] = {0}, out[16];
  in[13] = mac[0];   // r' = 0...0 || prand, prand being the address's top three bytes
  in[14] = mac[1];
  in[15] = mac[2];
  aes::encryptBlock(irk, in, out);
  return out[13] == mac[3] && out[14] == mac[4] && out[15] == mac[5];
}

static void wipe(void* p, size_t n) {
  volatile uint8_t* w = (volatile uint8_t*)p;
  while (n--) *w++ = 0;
}

static int b64v(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+' || c == '-') return 62;
  if (c == '/' || c == '_') return 63;
  return -1;
}

// 22 base64 characters (and "==" or not) of 16 bytes, reversed: false when it is not exactly that
static bool base64Irk(const char* s, uint8_t out[16]) {
  size_t len = strlen(s);
  while (len && s[len - 1] == ' ') len--;
  size_t pad = 0;
  while (len && s[len - 1] == '=' && pad < 2) { len--; pad++; }
  if (len != 22) return false;
  uint8_t raw[16];
  uint32_t acc = 0;
  int bits = 0;
  size_t n = 0;
  for (size_t i = 0; i < len; i++) {
    int v = b64v(s[i]);
    if (v < 0) { wipe(raw, sizeof raw); return false; }
    acc = (acc << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (n < sizeof raw) raw[n] = (uint8_t)(acc >> bits);
      n++;
    }
  }
  bool ok = n == 16 && (acc & ((1u << bits) - 1)) == 0;
  if (ok)
    for (int i = 0; i < 16; i++) out[i] = raw[15 - i];
  wipe(raw, sizeof raw);
  acc = 0;
  return ok;
}

bool parseIrk(const char* s, uint8_t out[16]) {
  if (!s) return false;
  while (*s == ' ') s++;
  if ((s[0] == 'i' || s[0] == 'I') && (s[1] == 'r' || s[1] == 'R') && (s[2] == 'k' || s[2] == 'K') && s[3] == ':') s += 4;
  uint8_t k[16];
  bool ok = aes::parseKey(s, k) || base64Irk(s, k);
  uint8_t any = 0;
  for (int i = 0; ok && i < 16; i++) any |= k[i];
  if (ok && any) memcpy(out, k, 16);
  wipe(k, sizeof k);
  return ok && any;
}

void irkFromStore(const uint8_t stored[16], uint8_t out[16]) {
  for (int i = 0; i < 16; i++) out[i] = stored[15 - i];
}

void irkFingerprint(const uint8_t irk[16], char out[21]) {
  aes::Key128 k;
  aes::expand(irk, &k);
  uint8_t zero[16] = {0}, e[16];
  aes::encryptBlock(k, zero, e);
  snprintf(out, 21, "irk:%02x%02x%02x%02x%02x%02x%02x%02x", e[0], e[1], e[2], e[3], e[4], e[5], e[6], e[7]);
  wipe(&k, sizeof k);
  wipe(e, sizeof e);
}

void memoClear(RpaMemo& m) {
  m.used = 0;
  m.next = 0;
}

int resolve(RpaMemo& m, uint8_t addrType, const uint8_t mac[6], const aes::Key128* const* keys, size_t n, uint32_t* aesOps) {
  if (!isRpa(addrType, mac)) return -1;
  bool anyKey = false;
  for (size_t i = 0; i < n && !anyKey; i++) anyKey = keys[i] != nullptr;
  if (!anyKey) return -1;
  for (int i = 0; i < m.used; i++)
    if (memcmp(m.mac[i], mac, 6) == 0) return m.who[i];
  int who = -1;
  for (size_t i = 0; i < n && who < 0; i++) {
    if (!keys[i]) continue;
    if (aesOps) (*aesOps)++;
    if (rpaMatches(*keys[i], mac)) who = (int)i;
  }
  int slot;
  if (m.used < RpaMemo::N) {
    slot = m.used++;
  } else {
    slot = m.next;   // the oldest answer makes room
    m.next = (uint8_t)((m.next + 1) % RpaMemo::N);
  }
  memcpy(m.mac[slot], mac, 6);
  m.who[slot] = (int8_t)who;
  return who;
}

bool matches(const TagId& t, const bleadv::Advert& a, const Ibeacon* ib) {
  if (t.kind == K_MAC) return memcmp(t.mac, a.mac, 6) == 0;
  if (t.kind != K_IBEACON || !ib) return false;
  if (memcmp(t.uuid, ib->uuid, 16) != 0) return false;
  if (t.major != ANY && t.major != ib->major) return false;
  if (t.minor != ANY && t.minor != ib->minor) return false;
  return true;
}

int smoothed(const Tracker& t) {
  if (!t.have) return 0;
  int32_t v = t.avg16;
  return (int)(v >= 0 ? (v + 8) / 16 : -((-v + 8) / 16));
}

bool onPacket(Tracker& t, int rssi, int threshold, uint32_t awayMs, uint32_t nowMs, uint32_t nowUnix) {
  if (rssi >= 0 || rssi < -127) return false;   // 0 / 127: no RSSI reported
  if (!t.have || nowMs - t.lastSeenMs > awayMs) {
    t.avg16 = rssi * 16;
    t.have = true;
  } else {
    t.avg16 += (rssi * 16 - t.avg16) >> SMOOTH_SHIFT;   // arithmetic shift: both are negative
  }
  t.lastRssi = (int8_t)rssi;
  t.lastSeenMs = nowMs;
  t.seenUnix = nowUnix;
  int s = smoothed(t);
  bool in = t.here ? s >= threshold - HYSTERESIS_DB : s >= threshold;
  if (!in) return false;
  t.lastInMs = nowMs;
  if (t.here) return false;
  t.here = true;
  return true;
}

bool onTick(Tracker& t, uint32_t awayMs, uint32_t nowMs) {
  if (!t.here || nowMs - t.lastInMs <= awayMs) return false;
  t.here = false;
  return true;
}

}  // namespace blepresence
}  // namespace gw
