// ZIGMon ESP32 Gateway - the names of the house's Zigbee devices, from ZIGMon (PROTOCOL.md 21), kept in RAM.
//
// ZIGMon knows every Zigbee device of the house by its IEEE address (Zigbee2MQTT's friendly name, or the alias given in
// ZIGMon). A gateway whose radio routes Zigbee (the router mode) lists its children and neighbours by their EUI64 only;
// with this list its page and its map name them. POST /zigmon/v1/zigbee-names {"v":1,"devices":[{"ieee","name","type"?}]}
// replaces the list (at most MAX entries; (1.5.4) "nwk": its short address, a number, optional); nothing of it is kept on the flash - a restart forgets it until ZIGMon sends
// it again after hello. Names only: no keys, no addresses but the IEEE ones the radio hears anyway.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "core_https.h"
#include "core_zbnames_eui.h"
#include <ArduinoJson.h>

namespace gw {
namespace zbnames {

static const size_t MAX = 256;
static const size_t NAME_LEN = ENTRY_NAME;

// The signed POST's body: parsed, the list replaced. Answers r.
void push(const uint8_t* body, size_t len, https::Response& r);
// The name of the device with this EUI64 (any of normEui's forms) into out; false when not in the list.
bool nameOf(const char* eui, char* out, size_t cap);
size_t count();
// (1.5.4) the Zigbee monitor's pairing: by the IEEE address it heard, or by the short address when it heard no IEEE
// (ZIGMon sends each device's "nwk" from Zigbee2MQTT). type: Type. Each false when not in the list.
bool lookup(uint64_t ieee, char* name, size_t cap, uint8_t* type);
bool lookupNwk(uint16_t nwk, char* name, size_t cap, uint64_t* ieee, uint8_t* type);
bool has(uint64_t ieee);
// (1.10.0) What ZIGMon's network map has around the device center (0: ZIGMon's coordinator, when it sent exactly one): its
// parent, its children (end devices) and its router neighbours, in the router table's shape; "known" false when none.
void aroundJson(uint64_t center, ArduinoJson::JsonObject o);
uint32_t gen();   // grows with each list ZIGMon sends
// Unpaired: the list goes.
void forget();

}  // namespace zbnames
}  // namespace gw
