// ZIGMon ESP32 Gateway - the names of the house's Zigbee devices, from ZIGMon (see core_zbnames.h).
#include "core_zbnames.h"

#include <string.h>

#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_util.h"

namespace gw {
namespace zbnames {

namespace {

Entry* g_e = nullptr;       // bigAlloc'd (PSRAM); swapped whole under g_mx
size_t g_n = 0;
uint32_t g_gen = 0;
SemaphoreHandle_t g_mx = nullptr;

void lock() {
  if (!g_mx) g_mx = xSemaphoreCreateMutex();
  xSemaphoreTake(g_mx, portMAX_DELAY);
}
void unlock() { xSemaphoreGive(g_mx); }

}  // namespace

void push(const uint8_t* body, size_t len, https::Response& r) {
  if (!body || !len) { https::error(r, 400, "empty body"); return; }
  JsonDocument doc(jsonAlloc());
  DeserializationError de = deserializeJson(doc, (const char*)body, len, DeserializationOption::NestingLimit(4));
  if (de) { https::error(r, 400, (String("bad JSON: ") + de.c_str()).c_str()); return; }
  JsonArrayConst list = doc["devices"].as<JsonArrayConst>();
  if (!doc.is<JsonObject>() || list.isNull()) { https::error(r, 400, "devices: a list is expected"); return; }
  size_t want = list.size() < MAX ? list.size() : MAX;
  Entry* e = want ? (Entry*)bigAlloc(sizeof(Entry) * want) : nullptr;
  if (want && !e) { https::error(r, 503, "no memory for the names"); return; }
  size_t n = 0, skipped = 0, dropped = list.size() > MAX ? list.size() - MAX : 0;
  for (JsonVariantConst v : list) {
    if (n >= want) break;
    JsonObjectConst o = v.as<JsonObjectConst>();
    const char* ieee = o["ieee"].as<const char*>();
    const char* name = o["name"].as<const char*>();
    if (o.isNull() || !name || !*name || !normEui(ieee, e[n].eui)) { skipped++; continue; }
    copyStr(e[n].name, sizeof e[n].name, name);
    e[n].ieee = euiValue(e[n].eui);
    long nwk = o["nwk"].is<long>() ? o["nwk"].as<long>() : -1;
    e[n].nwk = nwk >= 0 && nwk < 0xFFF8 ? (uint16_t)nwk : NO_NWK;
    e[n].type = typeOf(o["type"].as<const char*>());
    // (1.10.0) the network map's parent and link
    char pk[17];
    e[n].parent = normEui(o["parent"].as<const char*>(), pk) ? euiValue(pk) : 0;
    long lq = o["lqi"].is<long>() ? o["lqi"].as<long>() : -1;
    e[n].lqi = (int16_t)(lq >= 0 && lq <= 255 ? lq : -1);
    e[n].rel = e[n].parent ? relOf(o["rel"].as<const char*>()) : (uint8_t)REL_NONE;
    if (e[n].parent && !e[n].rel) e[n].rel = REL_CHILD;
    n++;
  }
  lock();
  Entry* old = g_e;
  g_e = e;
  g_n = n;
  g_gen++;
  unlock();
  bigFree(old);
  LOGI("zbnames", "ZIGMon's Zigbee names: %u kept, %u skipped, %u over the %u allowed", (unsigned)n, (unsigned)skipped,
       (unsigned)dropped, (unsigned)MAX);
  JsonDocument d(jsonAlloc());
  d["ok"] = true;
  d["kept"] = (uint32_t)n;
  d["skipped"] = (uint32_t)skipped;
  d["dropped"] = (uint32_t)dropped;
  d["max"] = (uint32_t)MAX;
  serializeJson(d, r.body);
}

bool nameOf(const char* eui, char* out, size_t cap) {
  char k[17];
  if (!normEui(eui, k) || !cap) return false;
  bool hit = false;
  lock();
  for (size_t i = 0; i < g_n && !hit; i++)
    if (memcmp(g_e[i].eui, k, 16) == 0) {
      copyStr(out, cap, g_e[i].name);
      hit = true;
    }
  unlock();
  return hit;
}

bool lookup(uint64_t ieee, char* name, size_t cap, uint8_t* type) {
  lock();
  const Entry* x = findIeee(g_e, g_n, ieee);
  if (x) {
    if (name && cap) copyStr(name, cap, x->name);
    if (type) *type = x->type;
  }
  unlock();
  return x != nullptr;
}

bool lookupNwk(uint16_t nwk, char* name, size_t cap, uint64_t* ieee, uint8_t* type) {
  lock();
  const Entry* x = findNwk(g_e, g_n, nwk);
  if (x) {
    if (name && cap) copyStr(name, cap, x->name);
    if (ieee) *ieee = x->ieee;
    if (type) *type = x->type;
  }
  unlock();
  return x != nullptr;
}

bool has(uint64_t ieee) { return lookup(ieee, nullptr, 0, nullptr); }

// (1.10.0) What ZIGMon's map has around a device, in the router table's shape (the page draws both the same way)
void aroundJson(uint64_t center, JsonObject o) {
  lock();
  if (!center)   // not known (an EFR32 coordinator): ZIGMon's one coordinator
    for (size_t i = 0; i < g_n; i++)
      if (g_e[i].type == T_COORDINATOR) {
        if (center) { center = 0; break; }   // two: not told which
        center = g_e[i].ieee;
      }
  Around a;
  around(g_e, g_n, center, &a);
  o["from"] = "zigmon";
  o["names"] = (uint32_t)g_n;
  o["gen"] = g_gen;
  bool any = false;
  auto nodeId = [](uint16_t nwk, char* b) { if (nwk == NO_NWK) b[0] = 0; else snprintf(b, 8, "0x%04X", nwk); };
  char id[8];
  if (center) {
    const Entry* me = findIeee(g_e, g_n, center);
    JsonObject c = o["center"].to<JsonObject>();
    char k[17];
    snprintf(k, sizeof k, "%016llX", (unsigned long long)center);
    c["eui64"] = k;
    if (me) {
      c["name"] = me->name;
      c["type"] = typeName(me->type);
      nodeId(me->nwk, id);
      if (id[0]) c["node_id"] = id;
    }
    if (a.parent >= 0) {
      const Entry& p = g_e[a.parent];
      JsonObject pj = c["parent"].to<JsonObject>();
      pj["eui64"] = p.eui;
      pj["name"] = p.name;
      nodeId(p.nwk, id);
      if (id[0]) pj["node_id"] = id;
      if (a.parentLqi >= 0) pj["lqi"] = a.parentLqi;
    }
    any = true;
  }
  JsonObject ch = o["children"].to<JsonObject>();
  ch["used"] = a.nChild;
  JsonArray cl = ch["list"].to<JsonArray>();
  for (int i = 0; i < a.nChild; i++) {
    const Entry& x = g_e[a.child[i]];
    JsonObject j = cl.add<JsonObject>();
    nodeId(x.nwk, id);
    j["node_id"] = id[0] ? id : "?";
    j["eui64"] = x.eui;
    j["type"] = "End device";
    j["name"] = x.name;
    if (x.lqi >= 0) j["lqi"] = x.lqi;
  }
  JsonObject nb = o["neighbors"].to<JsonObject>();
  nb["used"] = a.nNeigh;
  JsonArray nl = nb["list"].to<JsonArray>();
  for (int i = 0; i < a.nNeigh; i++) {
    const Entry& x = g_e[a.neigh[i]];
    JsonObject j = nl.add<JsonObject>();
    nodeId(x.nwk, id);
    j["node_id"] = id[0] ? id : "?";
    j["eui64"] = x.eui;
    j["lqi"] = x.lqi >= 0 ? x.lqi : 0;
    j["name"] = x.name;
  }
  o["known"] = any;
  unlock();
}

uint32_t gen() {
  lock();
  uint32_t g = g_gen;
  unlock();
  return g;
}

size_t count() {
  lock();
  size_t n = g_n;
  unlock();
  return n;
}

void forget() {
  lock();
  Entry* old = g_e;
  g_e = nullptr;
  g_n = 0;
  g_gen++;
  unlock();
  bigFree(old);
}

}  // namespace zbnames
}  // namespace gw
