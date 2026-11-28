// ZIGMon ESP32 Gateway - the infrared module (firmware 1.1.0, PROTOCOL.md 11.3): AC units as
// climate entities, learned remote buttons, received-code events. IRremoteESP8266.
#pragma once

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino. Off by default.
Module* irModule();

}  // namespace gw
