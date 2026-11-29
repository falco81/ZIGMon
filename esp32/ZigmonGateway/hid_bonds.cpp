// ZIGMon ESP32 Gateway - the BLE HID remote's hosts (see hid_bonds.h). Portable.
#include "hid_bonds.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace hidbond {

namespace {

void put32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}
uint32_t get32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
bool idOk(const char* s) {
  size_t n = strnlen(s, ID_LEN);
  if (!n || n >= ID_LEN) return false;
  for (size_t i = 0; i < n; i++)
    if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9'))) return false;
  return true;
}
void cleanName(char* dst, const char* src) {
  size_t j = 0;
  for (size_t i = 0; src && src[i] && j + 1 < NAME_LEN; i++) {
    unsigned char c = (unsigned char)src[i];
    if (c < 0x20 || c == 0x7F) c = ' ';
    if (c == ' ' && (j == 0 || dst[j - 1] == ' ')) continue;
    dst[j++] = (char)c;
  }
  while (j && dst[j - 1] == ' ') j--;
  // never cut a UTF-8 character in two: an incomplete one at the end goes
  size_t k = j;
  while (k && ((unsigned char)dst[k - 1] & 0xC0) == 0x80) k--;
  if (k && (unsigned char)dst[k - 1] >= 0xC0) {
    unsigned char lead = (unsigned char)dst[k - 1];
    size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
    if (j - (k - 1) < need) j = k - 1;
  }
  while (j && dst[j - 1] == ' ') j--;
  dst[j] = 0;
}

}  // namespace

void Store::clear() {
  memset(h_, 0, sizeof h_);
  n_ = 0;
  pref_ = -1;
}

int Store::find(const uint8_t addr[6]) const {
  for (size_t i = 0; i < n_; i++)
    if (memcmp(h_[i].addr, addr, 6) == 0) return (int)i;
  return -1;
}

int Store::findId(const char* id) const {
  if (!id) return -1;
  for (size_t i = 0; i < n_; i++)
    if (strcmp(h_[i].id, id) == 0) return (int)i;
  return -1;
}

void Store::addrText(const uint8_t a[6], char out[18]) {
  snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", a[0], a[1], a[2], a[3], a[4], a[5]);
}

void Store::makeId(const uint8_t a[6], char out[ID_LEN]) const {
  snprintf(out, ID_LEN, "%02x%02x%02x", a[3], a[4], a[5]);
  if (findId(out) < 0) return;
  for (char d = '2'; d <= '9'; d++) {
    snprintf(out, ID_LEN, "%02x%02x%02x%c", a[3], a[4], a[5], d);
    if (findId(out) < 0) return;
  }
}

int Store::add(const uint8_t addr[6], uint8_t type, uint32_t now, uint8_t evicted[6], bool* didEvict) {
  *didEvict = false;
  int i = find(addr);
  if (i >= 0) {
    h_[i].addrType = type;
    h_[i].lastSeen = now;
    return i;
  }
  if (n_ >= MAX_HOSTS) {
    int old = -1;
    for (size_t k = 0; k < n_; k++) {
      if ((int)k == pref_) continue;
      if (old < 0 || h_[k].lastSeen < h_[old].lastSeen) old = (int)k;
    }
    if (old < 0) old = 0;
    memcpy(evicted, h_[old].addr, 6);
    *didEvict = true;
    remove(h_[old].id);
  }
  Host& h = h_[n_];
  memset(&h, 0, sizeof h);
  makeId(addr, h.id);
  memcpy(h.addr, addr, 6);
  h.addrType = type;
  char a[18];
  addrText(addr, a);
  snprintf(h.name, NAME_LEN, "Host %s", a + 9);   // "Host DD:EE:FF" until named
  h.pairedAt = now;
  h.lastSeen = now;
  n_++;
  return (int)n_ - 1;
}

bool Store::remove(const char* id) {
  int i = findId(id);
  if (i < 0) return false;
  for (size_t k = (size_t)i + 1; k < n_; k++) h_[k - 1] = h_[k];
  n_--;
  memset(&h_[n_], 0, sizeof h_[n_]);
  if (pref_ == i) pref_ = -1;
  else if (pref_ > i) pref_--;
  return true;
}

bool Store::rename(const char* id, const char* name) {
  int i = findId(id);
  if (i < 0) return false;
  char buf[NAME_LEN];
  cleanName(buf, name);
  if (!buf[0]) return false;
  memcpy(h_[i].name, buf, NAME_LEN);
  return true;
}

void Store::seen(int i, uint32_t now) {
  if (i >= 0 && (size_t)i < n_) h_[i].lastSeen = now;
}

bool Store::setPreferred(int i) {
  if (i < -1 || i >= (int)n_) return false;
  pref_ = i;
  return true;
}

size_t Store::reconcile(const uint8_t (*bonded)[6], const uint8_t* types, size_t n) {
  size_t dropped = 0;
  for (size_t i = 0; i < n_;) {
    bool have = false;
    for (size_t k = 0; k < n && !have; k++) have = memcmp(bonded[k], h_[i].addr, 6) == 0;
    if (have) { i++; continue; }
    remove(h_[i].id);
    dropped++;
  }
  for (size_t k = 0; k < n && n_ < MAX_HOSTS; k++) {
    if (find(bonded[k]) >= 0) continue;
    uint8_t ev[6];
    bool did = false;
    add(bonded[k], types ? types[k] : 0, 0, ev, &did);   // found among NimBLE's bonds: paired and seen not known
  }
  return dropped;
}

size_t Store::save(uint8_t* out, size_t cap) const {
  const size_t per = ID_LEN + 6 + 1 + NAME_LEN + 4 + 4;
  size_t need = 3 + n_ * per;
  if (cap < need) return 0;
  out[0] = 1;
  out[1] = (uint8_t)n_;
  out[2] = (uint8_t)(int8_t)pref_;
  uint8_t* p = out + 3;
  for (size_t i = 0; i < n_; i++) {
    memcpy(p, h_[i].id, ID_LEN); p += ID_LEN;
    memcpy(p, h_[i].addr, 6); p += 6;
    *p++ = h_[i].addrType;
    memcpy(p, h_[i].name, NAME_LEN); p += NAME_LEN;
    put32(p, h_[i].pairedAt); p += 4;
    put32(p, h_[i].lastSeen); p += 4;
  }
  return need;
}

bool Store::load(const uint8_t* in, size_t len) {
  const size_t per = ID_LEN + 6 + 1 + NAME_LEN + 4 + 4;
  if (!in || len < 3 || in[0] != 1 || in[1] > MAX_HOSTS || len != 3 + (size_t)in[1] * per) return false;
  Store s;
  const uint8_t* p = in + 3;
  for (size_t i = 0; i < in[1]; i++) {
    Host& h = s.h_[i];
    memcpy(h.id, p, ID_LEN); p += ID_LEN;
    h.id[ID_LEN - 1] = 0;
    memcpy(h.addr, p, 6); p += 6;
    h.addrType = *p++;
    memcpy(h.name, p, NAME_LEN); p += NAME_LEN;
    h.name[NAME_LEN - 1] = 0;
    h.pairedAt = get32(p); p += 4;
    h.lastSeen = get32(p); p += 4;
    if (!idOk(h.id) || s.findId(h.id) >= 0 || s.find(h.addr) >= 0) return false;
    s.n_ = i + 1;
  }
  int pref = (int8_t)in[2];
  if (pref < -1 || pref >= (int)s.n_) pref = -1;
  s.pref_ = pref;
  *this = s;
  return true;
}

}  // namespace hidbond
}  // namespace gw
