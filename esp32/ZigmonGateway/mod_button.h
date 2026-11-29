// ZIGMon ESP32 Gateway - the `button` module (1.3.0, PROTOCOL.md 11.10): the board's own button (GPIO 0,
// BOOT) as an input. Off by default.
#pragma once

#include "core_module.h"

namespace gw {

Module* buttonModule();

}  // namespace gw
