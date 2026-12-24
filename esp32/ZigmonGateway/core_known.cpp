// ZIGMon ESP32 Gateway - what ZIGMon already has, kept in RAM (see core_known.h, ble_known.h).
#include "core_known.h"

#include <string.h>

#include "ble_known.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"

namespace gw {
namespace known {

namespace {

Table g_t;                 // the list in use (its buffers bigAlloc'd; empty until ZIGMon sends one)
uint32_t g_at = 0;         // Unix s of the push (0: the clock was not set)
uint32_t g_atMs = 0;       // millis() of the push

void freeTable(Table& t) {
  bigFree(t.e);
  bigFree(t.c);
  bigFree(t.s);
  t = Table();
}

const char* str(JsonObjectConst o, const char* k) {
  const char* s = o[k].as<const char*>();
  return s ? s : "";
}

void zigmonOut(JsonObject o, const Entry& e, uint8_t mt) {
  JsonObject z = o["zigmon"].to<JsonObject>();
  z["name"] = e.name;
  z["via"] = viaName(e.via);
  if (e.model[0]) z["model"] = e.model;
  z["match"] = matchName(mt);
  if (e.gw[0]) z["gw"] = e.gw;
  char t[96];
  label(e, mt, t, sizeof t);
  z["text"] = t;
}
}  // namespace

size_t capacity() { return havePsram() ? MAX_ENTRIES : GW_KNOWN_MAX_NO_PSRAM; }
size_t count() { return g_t.n; }

void push(const uint8_t* body, size_t len, https::Response& r) {
  if (!body || !len) { https::error(r, 400, "empty body"); return; }
  JsonDocument doc(jsonAlloc());
  DeserializationError de = deserializeJson(doc, (const char*)body, len, DeserializationOption::NestingLimit(4));
  if (de) { https::error(r, 400, (String("bad JSON: ") + de.c_str()).c_str()); return; }
  JsonArrayConst list = doc["devices"].as<JsonArrayConst>();
  if (!doc.is<JsonObject>() || list.isNull()) { https::error(r, 400, "devices: a list is expected"); return; }
  size_t want = list.size(), cap = capacity();
  Table t;
  t.cap = want < cap ? want : cap;
  if (t.cap) {
    t.e = (Entry*)bigAlloc(sizeof(Entry) * t.cap);
    t.c = (Cand*)bigAlloc(sizeof(Cand) * t.cap * MAX_CANDS_PER_ENTRY);
    t.s = (Seen*)bigAlloc(sizeof(Seen) * t.cap);
    if (!t.e || !t.c || !t.s) {
      freeTable(t);
      https::error(r, 503, "no memory for the list");
      return;
    }
  }
  for (JsonVariantConst v : list) {
    JsonObjectConst o = v.as<JsonObjectConst>();
    if (o.isNull()) { t.skipped++; continue; }
    add(t, str(o, "mac"), str(o, "name"), str(o, "via"), str(o, "model"), str(o, "match"), str(o, "gw"));
  }
  finish(t);
  size_t kept = t.n, skipped = t.skipped, dropped = t.dropped;
  {
    Guard g;
    Table old = g_t;
    // what was heard of a device that stays in the list stays (only those heard: a few)
    for (size_t i = 0; old.s && t.s && i < old.n; i++) {
      if (!old.s[i].n) continue;
      for (size_t j = 0; j < t.n; j++)
        if (t.e[j].via == old.e[i].via && memcmp(t.e[j].mac, old.e[i].mac, 6) == 0) {
          t.s[j] = old.s[i];
          break;
        }
    }
    g_t = t;
    g_at = nowUnix();
    g_atMs = (uint32_t)millis();
    freeTable(old);
  }
  LOGI("known", "ZIGMon's list: %u device(s) kept, %u skipped, %u over the %u allowed", (unsigned)kept, (unsigned)skipped,
       (unsigned)dropped, (unsigned)cap);
  JsonDocument d(jsonAlloc());
  d["ok"] = true;
  d["kept"] = kept;
  d["skipped"] = skipped;
  d["dropped"] = dropped;
  d["max"] = cap;
  serializeJson(d, r.body);
}

void seenGet(https::Response& r) {
  JsonDocument d(jsonAlloc());
  uint32_t now = (uint32_t)millis();
  d["v"] = 1;
  d["count"] = g_t.n;
  d["max"] = capacity();
  d["at"] = g_at;
  d["age"] = g_atMs ? (now - g_atMs) / 1000 : 0;
  JsonArray arr = d["seen"].to<JsonArray>();
  for (size_t i = 0; g_t.s && i < g_t.n; i++) {
    const Seen& s = g_t.s[i];
    if (!s.n) continue;
    JsonObject o = arr.add<JsonObject>();
    char h[13], m[18];
    hex12(g_t.e[i].mac, h);
    bleadv::macStr(s.heard, m);
    o["mac"] = h;
    o["via"] = viaName(g_t.e[i].via);
    o["ble"] = m;
    o["rssi"] = s.rssi;
    o["best"] = s.best;
    o["match"] = matchName(s.match);
    o["at"] = s.at;
    o["ago"] = (now - s.ms) / 1000;
    o["n"] = s.n;
  }
  serializeJson(d, r.body);
}

void forget() {
  freeTable(g_t);
  g_at = g_atMs = 0;
}

void annotate(JsonObject o) {
  if (!g_t.n) return;
  const char* ms = o["mac"].as<const char*>();
  uint8_t mac[6];
  if (!ms || !bleadv::parseMac(ms, mac)) return;
  uint8_t mt = M_EXACT;
  int i = lookup(g_t, mac, &mt);
  if (i < 0) return;
  zigmonOut(o, g_t.e[i], mt);
}

bool text(const uint8_t mac[6], char* out, size_t cap) {
  uint8_t mt = M_EXACT;
  int i = g_t.n ? lookup(g_t, mac, &mt) : -1;
  if (i < 0) return false;
  label(g_t.e[i], mt, out, cap);
  return true;
}

bool isKnown(const uint8_t mac[6]) {
  uint8_t mt = M_EXACT;
  return g_t.nc && lookup(g_t, mac, &mt) >= 0;
}

bool nameClash(const char* name, const uint8_t mac[6], char* knownName, size_t cap) {
  int i = g_t.n ? known::nameClash(g_t, name, mac) : -1;
  if (i < 0) return false;
  if (knownName && cap) copyStr(knownName, cap, g_t.e[i].name);
  return true;
}

void annotateWifi(JsonObject o, const char* key) {
  if (!g_t.n) return;
  const char* ms = o[key].as<const char*>();
  uint8_t mac[6];
  if (!ms || !bleadv::parseMac(ms, mac)) return;
  uint8_t mt = M_EXACT;
  int i = lookupWifi(g_t, mac, &mt);
  if (i >= 0) zigmonOut(o, g_t.e[i], mt);
}

void summary(Summary* out) {
  memset(out, 0, sizeof *out);
  out->have = g_atMs != 0;
  out->count = (uint32_t)g_t.n;
  countVia(g_t, out->byVia);
  uint32_t now = (uint32_t)millis();
  out->ageS = g_atMs ? (now - g_atMs) / 1000 : 0;
  out->heardNow = (uint32_t)heardWithin(g_t, now, 60000);
}

void annotateAll(JsonArray a) {
  if (!g_t.n) return;
  for (JsonVariant v : a)
    if (v.is<JsonObject>()) annotate(v.as<JsonObject>());
}

void onAdvert(const bleadv::Advert& a, uint32_t nowMs) {
  if (g_t.nc) heard(g_t, a.mac, a.rssi, nowUnix(), nowMs);
}

}  // namespace known
}  // namespace gw
