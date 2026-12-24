// ZIGMon ESP32 Gateway - what ZIGMon already has (see ble_known.h).
#include "ble_known.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace gw {
namespace known {

namespace {

int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

const char* const kVia[V_COUNT] = {"zigbee", "shelly", "ble", "gateway"};
const char* const kViaLabel[V_COUNT] = {"Zigbee", "Shelly Wi-Fi", "Bluetooth", "gateway"};

int cmpCand(const void* a, const void* b) {
  const Cand* x = (const Cand*)a;
  const Cand* y = (const Cand*)b;
  if (x->addr != y->addr) return x->addr < y->addr ? -1 : 1;
  if (x->match != y->match) return x->match < y->match ? -1 : 1;   // exact first
  return x->entry < y->entry ? -1 : x->entry > y->entry ? 1 : 0;   // then the list's order
}

// from: the entry's first candidate (an entry's candidates are added one after another)
void cand(Table& t, size_t from, const uint8_t mac[6], uint16_t entry, uint8_t match) {
  uint64_t a = u64(mac);
  for (size_t i = from; i < t.nc; i++)
    if (t.c[i].addr == a && t.c[i].entry == entry) {
      if (match < t.c[i].match) t.c[i].match = match;
      return;
    }
  if (t.nc >= t.cap * MAX_CANDS_PER_ENTRY) return;
  t.c[t.nc].addr = a;
  t.c[t.nc].entry = entry;
  t.c[t.nc].match = match;
  t.nc++;
}

}  // namespace

uint64_t u64(const uint8_t mac[6]) {
  uint64_t v = 0;
  for (int i = 0; i < 6; i++) v = v << 8 | mac[i];
  return v;
}

void fromU64(uint64_t v, uint8_t mac[6]) {
  for (int i = 5; i >= 0; i--) {
    mac[i] = (uint8_t)(v & 0xFF);
    v >>= 8;
  }
}

void addLast(const uint8_t in[6], int n, uint8_t out[6]) {
  memmove(out, in, 6);
  out[5] = (uint8_t)(out[5] + n);
}

void addCarry(const uint8_t in[6], int n, uint8_t out[6]) {
  uint64_t v = (u64(in) + (uint64_t)(int64_t)n) & 0xFFFFFFFFFFFFull;
  fromU64(v, out);
}

bool euiToMac(const uint8_t eui[8], uint8_t mac[6]) {
  if (eui[3] != 0xFF || eui[4] != 0xFE) return false;
  uint8_t m[6] = {eui[0], eui[1], eui[2], eui[5], eui[6], eui[7]};
  memcpy(mac, m, 6);
  return true;
}

void macToEui(const uint8_t mac[6], uint8_t eui[8]) {
  uint8_t e[8] = {mac[0], mac[1], mac[2], 0xFF, 0xFE, mac[3], mac[4], mac[5]};
  memcpy(eui, e, 8);
}

bool parseId(const char* s, uint8_t mac[6], bool* wasEui) {
  if (wasEui) *wasEui = false;
  if (!s) return false;
  if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
  uint8_t b[8];
  size_t nib = 0;
  for (const char* p = s; *p; p++) {
    if (*p == ':' || *p == '-' || *p == '.') continue;
    int v = hexv(*p);
    if (v < 0 || nib >= 16) return false;
    if (nib % 2 == 0) b[nib / 2] = (uint8_t)(v << 4);
    else b[nib / 2] |= (uint8_t)v;
    nib++;
  }
  if (nib == 12) {
    memcpy(mac, b, 6);
    return true;
  }
  if (nib == 16) {
    if (wasEui) *wasEui = true;
    return euiToMac(b, mac);
  }
  return false;
}

void hex12(const uint8_t mac[6], char out[13]) {
  for (int i = 0; i < 6; i++) snprintf(out + i * 2, 3, "%02X", mac[i]);
}

int viaOf(const char* s) {
  if (!s) return -1;
  for (int i = 0; i < V_COUNT; i++)
    if (strcmp(s, kVia[i]) == 0) return i;
  return -1;
}
const char* viaName(uint8_t v) { return v < V_COUNT ? kVia[v] : ""; }
const char* viaLabel(uint8_t v) { return v < V_COUNT ? kViaLabel[v] : ""; }
const char* matchName(uint8_t m) { return m == M_LIKELY ? "likely" : "exact"; }

void cleanText(const char* in, char* out, size_t cap) {
  if (!cap) return;
  size_t o = 0;
  const unsigned char* p = (const unsigned char*)(in ? in : "");
  while (*p) {
    size_t len = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : (*p >> 3) == 30 ? 4 : 0;
    bool valid = len > 0;
    for (size_t k = 1; valid && k < len; k++) valid = (p[k] & 0xC0) == 0x80;
    if (!valid) { p++; continue; }               // a stray byte: left out
    if (o + len > cap - 1) break;                // no room for the whole character
    if (len == 1) out[o++] = (*p < 0x20 || *p == 0x7F) ? ' ' : (char)*p;
    else memcpy(out + o, p, len), o += len;
    p += len;
  }
  out[o] = 0;
}

void clear(Table& t) {
  t.n = t.nc = 0;
  t.skipped = t.dropped = 0;
}

const char* add(Table& t, const char* mac, const char* name, const char* via, const char* model, const char* match,
                const char* gw) {
  int v = viaOf(via);
  uint8_t m[6];
  bool eui = false;
  const char* why = nullptr;
  if (v < 0) why = "via: zigbee, shelly, ble or gateway";
  else if (!parseId(mac, m, &eui)) why = eui ? "an IEEE address without FF:FE in the middle has no MAC-48" : "mac: 12 hex digits (or an EUI-64)";
  else if (!name || !*name) why = "name: required";
  if (why) {
    t.skipped++;
    return why;
  }
  if (t.n >= t.cap) {
    t.dropped++;
    return "the list is full";
  }
  Entry& e = t.e[t.n];
  memset(&e, 0, sizeof e);
  memcpy(e.mac, m, 6);
  e.via = (uint8_t)v;
  e.match = match && strcmp(match, "likely") == 0 ? M_LIKELY : M_EXACT;
  cleanText(name, e.name, sizeof e.name);
  cleanText(model, e.model, sizeof e.model);
  cleanText(gw, e.gw, sizeof e.gw);
  t.n++;
  return nullptr;
}

void finish(Table& t) {
  t.nc = 0;
  for (size_t i = 0; i < t.n; i++) {
    const Entry& e = t.e[i];
    uint8_t a[6];
    const size_t from = t.nc;
    if (e.via == V_ZIGBEE || e.via == V_BLE) {
      cand(t, from, e.mac, (uint16_t)i, e.match);
      continue;
    }
    // Shelly Wi-Fi, a gateway: Bluetooth = base + 2; + 1 and + 3 likely
    static const int kOff[3] = {2, 1, 3};
    for (int k = 0; k < 3; k++) {
      uint8_t mt = kOff[k] == 2 ? e.match : (uint8_t)M_LIKELY;
      addLast(e.mac, kOff[k], a);
      cand(t, from, a, (uint16_t)i, mt);
      addCarry(e.mac, kOff[k], a);
      cand(t, from, a, (uint16_t)i, mt);
    }
  }
  if (t.nc > 1) qsort(t.c, t.nc, sizeof(Cand), cmpCand);
  if (t.s && t.cap) memset(t.s, 0, sizeof(Seen) * t.cap);
}

int lookup(const Table& t, const uint8_t mac[6], uint8_t* match) {
  uint64_t a = u64(mac);
  size_t lo = 0, hi = t.nc;
  while (lo < hi) {   // the first candidate >= a
    size_t mid = (lo + hi) / 2;
    if (t.c[mid].addr < a) lo = mid + 1;
    else hi = mid;
  }
  if (lo >= t.nc || t.c[lo].addr != a) return -1;
  if (match) *match = t.c[lo].match;
  return t.c[lo].entry;
}

int heard(Table& t, const uint8_t mac[6], int8_t rssi, uint32_t unixNow, uint32_t ms) {
  uint8_t mt = M_EXACT;
  int i = lookup(t, mac, &mt);
  if (i < 0 || !t.s) return i;
  Seen& s = t.s[i];
  if (!s.n || rssi > s.best) s.best = rssi;
  memcpy(s.heard, mac, 6);
  s.rssi = rssi;
  s.match = mt;
  s.at = unixNow;
  s.ms = ms;
  if (s.n < 0xFFFFFFFFu) s.n++;
  return i;
}

namespace {
bool sameName(const char* a, const char* b) {
  for (;; a++, b++) {
    char x = *a, y = *b;
    if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
    if (x != y) return false;
    if (!x) return true;
  }
}
}  // namespace

int nameClash(const Table& t, const char* name, const uint8_t mac[6]) {
  if (!name || strlen(name) < KNOWN_CLASH_MIN || !t.n) return -1;
  int first = -1;
  for (size_t i = 0; i < t.n && first < 0; i++)
    if (sameName(t.e[i].name, name)) first = (int)i;
  if (first < 0) return -1;
  // the address is one of an entry of that name (any candidate of the address, exact or likely): its own
  uint64_t a = u64(mac);
  size_t lo = 0, hi = t.nc;
  while (lo < hi) {
    size_t mid = (lo + hi) / 2;
    if (t.c[mid].addr < a) lo = mid + 1;
    else hi = mid;
  }
  for (size_t k = lo; k < t.nc && t.c[k].addr == a; k++)
    if (t.c[k].entry < t.n && sameName(t.e[t.c[k].entry].name, name)) return -1;
  for (size_t i = 0; i < t.n; i++)   // its own address as ZIGMon gave it
    if (memcmp(t.e[i].mac, mac, 6) == 0 && sameName(t.e[i].name, name)) return -1;
  return first;
}

int lookupWifi(const Table& t, const uint8_t mac[6], uint8_t* match) {
  int likely = -1;
  for (size_t i = 0; i < t.n; i++) {
    const Entry& e = t.e[i];
    if (e.via != V_SHELLY && e.via != V_GATEWAY) continue;
    if (memcmp(e.mac, mac, 6) == 0) {
      if (match) *match = e.match;
      return (int)i;
    }
    uint8_t ap[6];
    addLast(e.mac, 1, ap);
    if (likely < 0 && memcmp(ap, mac, 6) == 0) likely = (int)i;
  }
  if (likely >= 0 && match) *match = M_LIKELY;
  return likely;
}

void countVia(const Table& t, uint32_t byVia[V_COUNT]) {
  for (size_t v = 0; v < V_COUNT; v++) byVia[v] = 0;
  for (size_t i = 0; i < t.n; i++)
    if (t.e[i].via < V_COUNT) byVia[t.e[i].via]++;
}

size_t heardWithin(const Table& t, uint32_t nowMs, uint32_t windowMs) {
  size_t n = 0;
  for (size_t i = 0; t.s && i < t.n; i++)
    if (t.s[i].n && nowMs - t.s[i].ms < windowMs) n++;
  return n;
}

void label(const Entry& e, uint8_t match, char* out, size_t cap) {
  if (e.via == V_GATEWAY) snprintf(out, cap, "%s the gateway %s", match == M_LIKELY ? "Probably" : "This is", e.name);
  else if (e.via == V_BLE)
    snprintf(out, cap, "%s added on %s as %s", match == M_LIKELY ? "Probably" : "Already", e.gw[0] ? e.gw : "another gateway", e.name);
  else snprintf(out, cap, "%s in ZIGMon as %s (%s)", match == M_LIKELY ? "Probably" : "Already", e.name, viaLabel(e.via));
}

}  // namespace known
}  // namespace gw
