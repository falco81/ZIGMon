// ZIGMon ESP32 Gateway - the Tuya locks module (firmware 1.4.0): Tuya BLE locks (furniture and cabinet locks,
// Smart Life / Tuya Smart), several per gateway. A module of its own beside Yeelock; both are locks to ZIGMon.
#pragma once

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino.
Module* tuyalockModule();

}  // namespace gw
