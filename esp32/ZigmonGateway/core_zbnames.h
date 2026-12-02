// ZIGMon ESP32 Gateway - the names of the house's Zigbee devices, from ZIGMon (PROTOCOL.md 21), kept in RAM.
//
// ZIGMon knows every Zigbee device of the house by its IEEE address (Zigbee2MQTT's friendly name, or the alias given in
// ZIGMon). A gateway whose radio routes Zigbee (the router mode) lists its children and neighbours by their EUI64 only;
// with this list its page and its map name them. POST /zigmon/v1/zigbee-names {"v":1,"devices":[{"ieee","name","type"?}]}
// replaces the list (at most MAX entries); nothing of it is kept on the flash - a restart forgets it until ZIGMon sends
// it again after hello. Names only: no keys, no addresses but the IEEE ones the radio hears anyway.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "core_https.h"
#include "core_zbnames_eui.h"

namespace gw {
namespace zbnames {

static const size_t MAX = 256;
static const size_t NAME_LEN = 40;     // bytes, with the terminator

// The signed POST's body: parsed, the list replaced. Answers r.
void push(const uint8_t* body, size_t len, https::Response& r);
// The name of the device with this EUI64 (any of normEui's forms) into out; false when not in the list.
bool nameOf(const char* eui, char* out, size_t cap);
size_t count();
// Unpaired: the list goes.
void forget();

}  // namespace zbnames
}  // namespace gw
