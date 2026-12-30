// ZIGMon ESP32 Gateway - the JSON side of lock_item.h: the on/off field and switch of the lock modules' collection
// schema (the web UI draws the switch on each lock's card, README.md), and a Yeelock key file's record.
#pragma once

#include <ArduinoJson.h>

#include "lock_item.h"

namespace gw {
namespace lockitem {

// The item field "enabled" (the Edit sheet's switch; a new lock is on).
inline void enabledField(JsonArray fields) {
  JsonObject o = fields.add<JsonObject>();
  o["key"] = "enabled";
  o["label"] = "On";
  o["type"] = "bool";
  o["default"] = true;
  o["help"] = "Off: the gateway never connects to this lock (no command, no battery check) and ZIGMon does not see it "
              "until it is on again. Its settings and keys are kept.";
}

// The collection's "switch": the web UI's switch on each card posts {id, enabled} to /api/m/<id>/x/<call>.
inline void switchSchema(JsonObject collection) {
  JsonObject sw = collection["switch"].to<JsonObject>();
  sw["call"] = "enable";
  sw["key"] = "enabled";
  sw["hint"] = "Off: never reached and not reported to ZIGMon";
}

// One record of a Yeelock key file as the page sends it: {name?, sn, sign_key}.
inline bool yeelockRecord(JsonVariantConst v, char* nameOut, size_t nameCap, char* snOut, size_t snCap, uint8_t* keyOut,
                          uint8_t* keyLen, char* why, size_t whyCap) {
  if (!v.is<JsonObjectConst>()) {
    if (why && whyCap) snprintf(why, whyCap, "not an object");
    return false;
  }
  JsonVariantConst nm = v["name"], sn = v["sn"], k = v["sign_key"];
  if ((!nm.isNull() && !nm.is<const char*>()) || !sn.is<const char*>() || !k.is<const char*>()) {
    if (why && whyCap) snprintf(why, whyCap, "name, sn and sign_key are text");
    return false;
  }
  return yeelockKey(nm.as<const char*>(), sn.as<const char*>(), k.as<const char*>(), nameOut, nameCap, snOut, snCap,
                    keyOut, keyLen, why, whyCap);
}

}  // namespace lockitem
}  // namespace gw
