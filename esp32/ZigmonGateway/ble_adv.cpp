// ZIGMon ESP32 Gateway - BLE advertisement helpers (portable).
#include "ble_adv.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace bleadv {

bool next(const uint8_t* data, size_t len, size_t* pos, Ad* out) {
  size_t i = *pos;
  if (i >= len) return false;
  uint8_t l = data[i];
  if (l == 0 || i + 1 + l > len) return false;
  out->type = data[i + 1];
  out->p = data + i + 2;
  out->n = (uint8_t)(l - 1);
  *pos = i + 1 + l;
  return true;
}

bool serviceData16(const Advert& a, uint16_t uuid, const uint8_t** p, size_t* n) {
  size_t pos = 0;
  Ad ad;
  while (next(a.data, a.len, &pos, &ad)) {
    if (ad.type != 0x16 || ad.n < 2 || le16(ad.p) != uuid) continue;
    *p = ad.p + 2;
    *n = ad.n - 2;
    return true;
  }
  return false;
}

bool manufacturer(const Advert& a, uint16_t* company, const uint8_t** p, size_t* n) {
  size_t pos = 0;
  Ad ad;
  while (next(a.data, a.len, &pos, &ad)) {
    if (ad.type != 0xFF || ad.n < 2) continue;
    *company = le16(ad.p);
    *p = ad.p + 2;
    *n = ad.n - 2;
    return true;
  }
  return false;
}

bool name(const Advert& a, char* out, size_t cap) {
  if (!cap) return false;
  out[0] = 0;
  size_t pos = 0;
  Ad ad;
  while (next(a.data, a.len, &pos, &ad)) {
    if (ad.type != 0x09 && ad.type != 0x08) continue;
    size_t k = 0;
    for (; k < ad.n && k + 1 < cap; k++) {
      uint8_t c = ad.p[k];
      out[k] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
    }
    out[k] = 0;
    return k > 0;
  }
  return false;
}

void macStr(const uint8_t m[6], char out[18]) {
  snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parseMac(const char* s, uint8_t out[6]) {
  if (!s) return false;
  size_t len = strlen(s);
  bool sep = len == 17;
  if (!sep && len != 12) return false;
  for (int i = 0; i < 6; i++) {
    const char* q = s + (sep ? i * 3 : i * 2);
    if (sep && i < 5 && q[2] != ':' && q[2] != '-') return false;
    int hi = hexv(q[0]), lo = hexv(q[1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = (uint8_t)(hi << 4 | lo);
  }
  return true;
}

bool isStable(uint8_t addrType, const uint8_t mac[6]) {
  if (addrType == 0) return true;
  return (mac[0] & 0xC0) == 0xC0;
}

}  // namespace bleadv
}  // namespace gw
