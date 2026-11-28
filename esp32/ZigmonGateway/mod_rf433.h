// ZIGMon ESP32 Gateway - the 433 MHz module (firmware 1.1.0, PROTOCOL.md 11.3): remote sockets,
// doorbells, PIR and door sensors. rc-switch, with SmartRC-CC1101-Driver-Lib for a CC1101.
#pragma once

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino. Off by default.
Module* rf433Module();

}  // namespace gw
