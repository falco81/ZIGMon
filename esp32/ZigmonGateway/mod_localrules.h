// ZIGMon ESP32 Gateway - local rules (firmware 1.3, PROTOCOL.md 16): "when -> then" on the gateway itself,
// so a button still switches its relay while ZIGMon or the network is down.
#pragma once

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino. Off by default.
Module* localrulesModule();

}  // namespace gw
