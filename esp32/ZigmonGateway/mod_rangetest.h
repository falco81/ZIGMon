// ZIGMon ESP32 Gateway - (1.5.0) the `rangetest` submodule of the EFR32 radio: the range test between two gateways.
#pragma once

#include "core_board.h"
#include "core_module.h"

#if GW_WITH_EFR32
namespace gw {
Module* rangetestModule();
}
#endif
