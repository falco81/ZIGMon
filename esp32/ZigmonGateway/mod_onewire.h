// ZIGMon ESP32 Gateway - the 1-Wire module (firmware 1.3, PROTOCOL.md 14): DS18B20 thermometers, several
// on one pin, each by its ROM id.
#pragma once

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino. Off by default.
Module* onewireModule();

}  // namespace gw
