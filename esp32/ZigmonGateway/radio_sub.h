// ZIGMon ESP32 Gateway - (1.5.0) what the EFR32 radio's submodules share: their parent, the radio's state in words,
// small JSON helpers, base64 for a download handed out in pieces. Arduino-side.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <limits.h>

#include "core_board.h"
#include "core_log.h"
#include "core_module.h"
#include "irrf_common.h"

#if GW_WITH_EFR32
#include "core_efr32.h"
#include "mod_efr32radio.h"

namespace gw {
namespace radiosub {

// What keeps a submodule from working now, in words ("" when the radio is ready and can): its parent off, another radio
// mode, ZIGMon radio starting or not answering, an older ZIGMon radio without the capability.
inline const char* whyText(uint16_t needCap) {
  const char* w = efr32radioWhy(needCap);
  if (!strcmp(w, "ready")) return "";
  if (!strcmp(w, "off")) return "EFR32 radio is off";
  if (!strcmp(w, "mode")) return "the EFR32 runs another radio mode (Zigbee or Thread), not ZIGMon radio";
  if (!strcmp(w, "old")) return "the ZIGMon radio on the EFR32 is older than 1.1.0: install the built-in one (EFR32 radio page)";
  if (!strcmp(w, "starting")) return "ZIGMon radio is starting";
  if (!strcmp(w, "flashing")) return "the EFR32's firmware is being installed";
  return "ZIGMon radio is not answering";
}

// (1.5.1) the log says when a submodule starts waiting for the radio (and why) and when it runs again - once per change,
// `last` being the submodule's own memory of what it said (a pointer to its last whyText, nullptr at first)
inline void logWhyText(const char* mod, const char* w, const char*& last);
inline void logWhy(const char* mod, uint16_t needCap, const char*& last) { logWhyText(mod, whyText(needCap), last); }
inline void logWhyText(const char* mod, const char* w, const char*& last) {
  if (last && !strcmp(last, w)) return;
  if (*w) LOGI(mod, "waiting: %s", w);
  else if (last) LOGI(mod, "running on ZIGMon radio again");
  last = w;
}

inline void attr(JsonArray a, const char* key, const char* label, const char* type, const char* unit = nullptr) {
  JsonObject o = a.add<JsonObject>();
  o["key"] = key;
  o["label"] = label;
  o["type"] = type;
  if (unit) o["unit"] = unit;
}

inline JsonObject entity(JsonArray out, const char* id, const char* mod, const char* type, const char* name) {
  JsonObject e = out.add<JsonObject>();
  e["id"] = id;
  e["module"] = mod;
  e["type"] = type;
  e["name"] = name;
  e["actions"].to<JsonArray>();
  e["confirm"].to<JsonArray>();
  return e;
}

inline JsonObject numField(JsonArray f, const char* key, const char* label, const char* help, long mn, long mx, const char* unit) {
  JsonObject o = irrf::fieldOut(f, key, label, "number", help);
  o["min"] = mn;
  o["max"] = mx;
  if (unit) o["unit"] = unit;
  return o;
}

inline bool readLong(JsonObjectConst in, const char* key, long mn, long mx, long* out, String& err) {
  JsonVariantConst v = in[key];
  if (v.isNull()) return false;
  long x;
  if (!irrf::jsonLong(v, &x) || x < mn || x > mx) {
    err = String(key) + ": " + mn + " to " + mx;
    *out = LONG_MIN;
    return false;
  }
  *out = x;
  return true;
}
inline bool readBool(JsonObjectConst in, const char* key, bool* out, String& err) {
  JsonVariantConst v = in[key];
  if (v.isNull()) return false;
  if (!v.is<bool>()) { err = String(key) + ": true or false"; return false; }
  *out = v.as<bool>();
  return true;
}

// base64 of n bytes into out (4 * ceil(n / 3) + 1 bytes)
inline void b64(const uint8_t* p, size_t n, char* out) {
  static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t k = 0;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? (uint32_t)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
    out[k++] = T[v >> 18 & 63];
    out[k++] = T[v >> 12 & 63];
    out[k++] = i + 1 < n ? T[v >> 6 & 63] : '=';
    out[k++] = i + 2 < n ? T[v & 63] : '=';
  }
  out[k] = 0;
}

}  // namespace radiosub
}  // namespace gw
#endif
