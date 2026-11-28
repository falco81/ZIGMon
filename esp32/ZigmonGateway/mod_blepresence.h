// ZIGMon ESP32 Gateway - the `blepresence` module: who is here, by BLE tags and beacons
// (PROTOCOL.md 11.3). Off by default.
#pragma once

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino.
Module* blepresenceModule();

}  // namespace gw
