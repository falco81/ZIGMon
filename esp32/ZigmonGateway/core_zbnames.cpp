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
