// ZIGMon ESP32 Gateway - the Light remotes module (firmware 1.2.0, PROTOCOL.md 11.8): lamps of 2.4 GHz
// remotes. An nRF24L01+ (optional) speaks the Mi-Light family and learns unknown 2.4 GHz remotes raw;
// the ESP32's own BLE radio pairs with and drives BLE-advertisement lamps directly (no extra
// hardware). The gateway clones a remote (its id: the original keeps working, and what it sends
// updates the state) or pairs an id of its own. Off by default.
#pragma once

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino (GW_WITH_LIGHTREMOTE).
Module* lightremoteModule();

}  // namespace gw
