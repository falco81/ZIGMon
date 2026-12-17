// ZIGMon ESP32 Gateway - (1.5.0) the `zbmon` submodule of the EFR32 radio: the Zigbee monitor (zbmon_logic.h).
#pragma once

#include "core_board.h"
#include "core_module.h"

#if GW_WITH_EFR32
namespace gw {
Module* zbmonModule();
// the channel the monitor listens on (set or found), 0 when it is off or still looking - for the Interference guard
uint8_t zbmonChannel();
}
#endif
