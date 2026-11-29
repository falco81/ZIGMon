// ZIGMon ESP32 Gateway - small helpers the firmware 1.3 modules share (i2c, onewire, gpio, localrules):
// "objects" item fields, numbers from JSON, the pin registry for the web UI. Arduino-side.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <math.h>

#include "core_pins.h"
#include "irrf_common.h"

namespace gw {
namespace gen {

using irrf::attrOut;
using irrf::entityOut;
using irrf::fieldOut;
using irrf::jsonBool;
using irrf::jsonLong;
using irrf::optionOut;

// A number from JSON: an int, a float or a numeric string. False otherwise (and for NaN/inf).
inline bool jsonFloat(JsonVariantConst v, float* out) {
  if (v.isNull() || v.is<bool>()) return false;
  double f;
  if (v.is<double>() || v.is<long>()) f = v.as<double>();
  else if (v.is<const char*>()) {
    const char* s = v.as<const char*>();
    if (!s || !*s) return false;
    char* end = nullptr;
    f = strtod(s, &end);
    if (*end) return false;
  } else {
    return false;
  }
  if (!isfinite(f)) return false;
  *out = (float)f;
  return true;
}

// One item field of an "objects" field (PROTOCOL.md 11.5.3). `when`: the kinds it applies to
// ("output,pwm"), additive (PROTOCOL.md 15.2): a reader that does not know it shows the field always.
inline JsonObject itemField(JsonArray a, const char* key, const char* label, const char* type, const char* help = nullptr,
                            const char* when = nullptr) {
  JsonObject x = a.add<JsonObject>();
  x["key"] = key;
  x["label"] = label;
  x["type"] = type;
  if (help) x["help"] = help;
  if (when) {
    JsonArray w = x["when"]["kind"].to<JsonArray>();
    char buf[64];
    strncpy(buf, when, sizeof buf - 1);
    buf[sizeof buf - 1] = 0;
    for (char* p = strtok(buf, ","); p; p = strtok(nullptr, ",")) w.add(p);
  }
  return x;
}

inline void numRange(JsonObject x, double mn, double mx, const char* unit = nullptr, double step = 0) {
  x["min"] = mn;
  x["max"] = mx;
  if (unit) x["unit"] = unit;
  if (step > 0) x["step"] = step;
}

// The claims of every module, for a module page's wiring card (GET x/pins).
inline void pinsOut(JsonObject out) {
  JsonArray a = out["pins"].to<JsonArray>();
  for (size_t i = 0; i < pins::count(); i++) {
    int pin;
    const char *ow, *role;
    if (!pins::at(i, &pin, &ow, &role)) break;
    JsonObject o = a.add<JsonObject>();
    o["pin"] = pin;
    o["module"] = ow;
    o["role"] = role;
  }
}

// A float rounded for the STATE (the JSON stays short).
inline double rounded(float v, uint8_t decimals) {
  double m = pow(10.0, decimals > 6 ? 6 : decimals);
  return round((double)v * m) / m;
}

}  // namespace gen
}  // namespace gw
