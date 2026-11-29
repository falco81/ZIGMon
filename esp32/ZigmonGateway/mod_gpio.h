// ZIGMon ESP32 Gateway - the GPIO module (firmware 1.3, PROTOCOL.md 16): relays, contacts, buttons,
// a PWM dimmer or fan, an ADC input and pulse counters on the board's own pins.
#pragma once

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino. Off by default.
Module* gpioModule();

}  // namespace gw
