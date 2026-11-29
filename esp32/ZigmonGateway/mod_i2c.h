// ZIGMon ESP32 Gateway - the I2C sensors module (firmware 1.3, PROTOCOL.md 15): climate, light, CO2, VOC
// and power sensors on one I2C bus, with a bus scan that suggests what each address is.
#pragma once

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino. Off by default.
Module* i2cModule();

}  // namespace gw
