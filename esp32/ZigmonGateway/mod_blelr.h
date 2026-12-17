// ZIGMon ESP32 Gateway - (1.5.0) the `blelr` submodule of the EFR32 radio: Bluetooth 5 long range and extended advertising.
#pragma once

#include "core_board.h"
#include "core_module.h"

#if GW_WITH_EFR32
namespace gw {
Module* blelrModule();
}
#endif
