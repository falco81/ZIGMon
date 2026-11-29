// ZIGMon ESP32 Gateway - the `health` module (1.3.0, PROTOCOL.md 11.10): the chip's temperature and, with
// "Diagnostics" on, the gateway's uptime, free memory and its network's signal or link speed, as sensors
// ZIGMon records and graphs. Off by default.
#pragma once

#include "core_module.h"

namespace gw {

Module* healthModule();

}  // namespace gw
