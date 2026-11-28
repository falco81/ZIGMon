// ZIGMon ESP32 Gateway - the `blesense` module: BLE thermometers and sensors, read passively from
// their advertisements (PROTOCOL.md 11.3). Off by default.
#pragma once

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino.
Module* blesenseModule();

}  // namespace gw
