// ZIGMon ESP32 Gateway - the `bleproxy` module (firmware 1.6.0): the gateway as a Bluetooth proxy for Home Assistant.
// It speaks the ESPHome native API (bleproxy_api.h) on TCP port 6053 and announces itself as _esphomelib._tcp, so
// Home Assistant adds it as an ESPHome device and uses its Bluetooth: the advertisements the gateway hears, and
// connections it makes for Home Assistant (GATT: services, read, write, notifications). Off by default.
#pragma once

#include "core_module.h"

namespace gw {

Module* bleproxyModule();

}  // namespace gw
