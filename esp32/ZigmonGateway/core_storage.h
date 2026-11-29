// ZIGMon ESP32 Gateway - the flash and its partitions (1.1.1): the System page's Storage card
// (GET /api/system "storage") and GET /zigmon/v1/firmware's "storage" (PROTOCOL.md 10.5).
//
// Every partition of the table (label, type, subtype, offset, size); for the app slots which one
// runs, which one boots next, the version and the image's size in each, and its state; NVS's
// entries (nvs_get_stats); a data partition's file system. The firmware mounts no file system,
// so a FAT/SPIFFS/LittleFS partition is reported with "mounted": false ("not used"), never
// mounted or formatted for this. The rules are portable (core_partlogic.h).
#pragma once

#include <ArduinoJson.h>

namespace gw {
namespace storage {

// A few small flash reads per app slot (its image headers). Takes the gateway lock itself.
void toJson(JsonObject o);

}  // namespace storage
}  // namespace gw
