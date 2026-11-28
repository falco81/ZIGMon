// ZIGMon ESP32 Gateway - small helpers the ir and rf433 modules share (firmware 1.1.0): JSON
// numbers and entity pieces, the last action of an entity, NVS blobs. Arduino-side.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>

#include "core_sys.h"
#include "core_util.h"

namespace gw {
namespace irrf {

// A whole number from JSON: an int, a float (rounded) or a numeric string. False otherwise.
inline bool jsonLong(JsonVariantConst v, long* out) {
  if (v.isNull() || v.is<bool>()) return false;
  if (v.is<long>()) { *out = v.as<long>(); return true; }
  if (v.is<double>()) {
    double f = v.as<double>();
    *out = (long)(f < 0 ? f - 0.5 : f + 0.5);
    return true;
  }
  if (v.is<const char*>()) {
    const char* s = v.as<const char*>();
    if (!s || !*s) return false;
    char* end = nullptr;
    long x = strtol(s, &end, 10);
    if (*end) return false;
    *out = x;
    return true;
  }
  return false;
}

// The outcome of an entity's last command (STATE.last).
struct Last {
  bool have;
  bool ok;
  char action[10];
  uint32_t at;
  char msg[48];
  void set(const char* a, bool good, const char* m) {
    have = true;
    ok = good;
    copyStr(action, sizeof action, a);
    at = nowUnix();
    copyStr(msg, sizeof msg, m ? m : "");
  }
  void put(JsonObject st) const {
    if (!have) { st["last"] = nullptr; return; }
    JsonObject o = st["last"].to<JsonObject>();
    o["action"] = action;
    o["ok"] = ok;
    o["at"] = at;
    o["msg"] = msg;
  }
};

inline JsonObject entityOut(JsonArray out, const char* id, const char* module, const char* type, const char* name) {
  JsonObject o = out.add<JsonObject>();
  o["id"] = id;
  o["module"] = module;
  o["type"] = type;
  o["name"] = name;
  return o;
}

inline void attrOut(JsonArray at, const char* key, const char* label, const char* type, const char* unit) {
  JsonObject o = at.add<JsonObject>();
  o["key"] = key;
  o["label"] = label;
  o["type"] = type;
  if (unit) o["unit"] = unit;
}

inline void optionOut(JsonArray a, const char* value, const char* label) {
  JsonObject o = a.add<JsonObject>();
  o["value"] = value;
  o["label"] = label ? label : value;
}

inline JsonObject fieldOut(JsonArray f, const char* key, const char* label, const char* type, const char* help) {
  JsonObject o = f.add<JsonObject>();
  o["key"] = key;
  o["label"] = label;
  o["type"] = type;
  if (help) o["help"] = help;
  return o;
}

// A bool from JSON: true/false only.
inline bool jsonBool(JsonVariantConst v, bool* out) {
  if (!v.is<bool>()) return false;
  *out = v.as<bool>();
  return true;
}

}  // namespace irrf
}  // namespace gw
