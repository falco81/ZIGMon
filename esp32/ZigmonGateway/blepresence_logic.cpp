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
