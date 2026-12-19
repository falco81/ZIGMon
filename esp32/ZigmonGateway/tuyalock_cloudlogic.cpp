// ZIGMon ESP32 Gateway - Tuya locks: the portable half of the imports (see tuyalock_cloudlogic.h).
#include "tuyalock_cloudlogic.h"

#include <stdio.h>
#include <string.h>

#include "core_crypto.h"
#include "core_util.h"
#include "tuyalock_proto.h"

namespace gw {
namespace tuyalock {

const char* cloudHost(const char* region) {
  static const char* const kHosts[][2] = {
      {"eu", "openapi.tuyaeu.com"},     {"we", "openapi-weaz.tuyaeu.com"}, {"us", "openapi.tuyaus.com"},
      {"ue", "openapi-ueaz.tuyaus.com"}, {"in", "openapi.tuyain.com"},      {"cn", "openapi.tuyacn.com"},
      {"sg", "openapi-sg.iotbing.com"},
  };
  if (!region) return nullptr;
  for (auto& h : kHosts)
    if (strcmp(region, h[0]) == 0) return h[1];
  return nullptr;
}

static bool alnum(const char* s, size_t mn, size_t mx) {
  if (!s) return false;
  size_t n = 0;
  for (; s[n]; n++) {
    char c = s[n];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return false;
    if (n >= mx) return false;
  }
  return n >= mn;
}

bool validAccessId(const char* s) { return alnum(s, 10, 64); }
bool validAccessSecret(const char* s) { return alnum(s, 16, 64); }

void cloudSign(const char* clientId, const char* secret, const char* token, const char* tMs, const char* method,
               const char* body, const char* path, char out[65]) {
  uint8_t h[crypto::SHA256_LEN];
  char bodyHex[2 * crypto::SHA256_LEN + 1];
  crypto::sha256(body ? body : "", body ? strlen(body) : 0, h);
  toHex(h, sizeof h, bodyHex);
  for (char* p = bodyHex; *p; p++)
    if (*p >= 'A' && *p <= 'F') *p = (char)(*p - 'A' + 'a');   // the content hash is lower-case hex
  crypto::HmacSha256 m;
  m.begin((const uint8_t*)secret, strlen(secret));
  m.update(clientId);
  if (token && *token) m.update(token);
  m.update(tMs);
  m.update(method);
  m.update("\n");
  m.update(bodyHex);
  m.update("\n");
  m.update("\n");   // no signed headers
  m.update(path);
  m.finish(h);
  toHex(h, sizeof h, out);
  for (char* p = out; *p; p++)
    if (*p >= 'a' && *p <= 'f') *p = (char)(*p - 'a' + 'A');   // the signature is upper-case hex
  out[64] = 0;
}

bool isLockCategory(const char* cat) {
  static const char* const kLocks[] = {"ms", "jtmspro", "jtmsbh", "gyms", "bxx", "mk", "videolock", "hotelms",
                                       "ms_category", "dlq_lock", "jtms"};
  if (!cat || !*cat) return false;
  for (const char* c : kLocks)
    if (strcmp(cat, c) == 0) return true;
  return false;
}

bool normMac(const char* in, char out[18]) {
  out[0] = 0;
  if (!in) return false;
  uint8_t b[6];
  size_t nb = 0;
  int hi = -1;
  for (const char* p = in; *p; p++) {
    char c = *p;
    int v = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
    if (v < 0) {
      if ((c == ':' || c == '-') && hi < 0 && nb > 0 && nb < 6) continue;
      return false;
    }
    if (hi < 0) { hi = v; continue; }
    if (nb >= 6) return false;
    b[nb++] = (uint8_t)(hi << 4 | v);
    hi = -1;
  }
  if (nb != 6 || hi >= 0) return false;
  bool zero = true, ones = true;
  for (uint8_t x : b) { zero = zero && x == 0; ones = ones && x == 0xFF; }
  if (zero || ones) return false;
  snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", b[0], b[1], b[2], b[3], b[4], b[5]);
  return true;
}

bool cloudDevice(const char* name, const char* id, const char* key, const char* uuid, const char* category,
                 CloudDevice* out, const char* mac, const char* check) {
  memset(out, 0, sizeof *out);
  if (check) cloudCheck(out, check);
  if (!id || !validDevId(id) || strlen(id) >= sizeof out->id) return false;
  copyStr(out->id, sizeof out->id, id);
  if (key && validLocalKey(key)) copyStr(out->key, sizeof out->key, key);
  if (uuid && validUuid(uuid)) copyStr(out->uuid, sizeof out->uuid, uuid);
  if (mac) normMac(mac, out->mac);
  if (category && *category) {
    bool ok = strlen(category) < sizeof out->category;
    for (const char* p = category; ok && *p; p++) ok = (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_';
    if (ok) copyStr(out->category, sizeof out->category, category);
  }
  out->lock = isLockCategory(out->category);
  if (!name || !copyStr(out->name, sizeof out->name, name) || !out->name[0] || !isCleanText(out->name, 40)) {
    size_t n = strlen(out->id);
    snprintf(out->name, sizeof out->name, "Tuya %s", out->id + (n > 4 ? n - 4 : 0));
  }
  return true;
}

bool cloudCheck(CloudDevice* d, const char* check) {
  uint8_t b[19];
  if (!d || !decodeUnlockCheck(check, b)) return false;
  secureZero(b, sizeof b);
  return copyStr(d->check, sizeof d->check, check);
}

bool devicesPath(const char* rowKey, char* out, size_t cap) {
  if (rowKey && *rowKey) {
    for (const char* p = rowKey; *p; p++) {
      char c = *p;
      bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_';
      if (!ok) return false;
    }
    int n = snprintf(out, cap, "/v1.0/iot-01/associated-users/devices?last_row_key=%s&size=20", rowKey);
    return n > 0 && (size_t)n < cap;
  }
  int n = snprintf(out, cap, "/v1.0/iot-01/associated-users/devices?size=20");
  return n > 0 && (size_t)n < cap;
}

}  // namespace tuyalock
}  // namespace gw
