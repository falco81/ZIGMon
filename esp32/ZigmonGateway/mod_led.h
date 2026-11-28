// ZIGMon ESP32 Gateway - the Status LED module: the board's addressable RGB LED (WS2812).
#pragma once

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino.
Module* ledModule();

// Writes the LED dark at once: the first thing setup() does, before anything else, so a board
// that lights its LED at power-up does not stay lit. Reads the pin from NVS (m_led) or uses the
// default.
void ledEarlyOff();

}  // namespace gw
