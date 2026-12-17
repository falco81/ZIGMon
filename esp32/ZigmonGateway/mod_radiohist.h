// ZIGMon ESP32 Gateway - (1.5.0) the `radiohist` submodule of the EFR32 radio: the radio's history (radiohist_logic.h).
#pragma once

#include "core_board.h"
#include "core_module.h"

#if GW_WITH_EFR32
namespace gw {
Module* radiohistModule();
}
#endif
