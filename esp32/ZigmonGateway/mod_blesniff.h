// ZIGMon ESP32 Gateway - the `blesniff` module (firmware 1.11.0, PROTOCOL.md 23): the Bluetooth sniffer, the
// counterpart of the Wi-Fi sniffer (wifisniff). A listener of the shared BLE scanner (core_blescan.h; an EFR32
// feeding the scanner feeds it too): every device heard advertising, what it is (AirTag, Find My, SmartTag, Tile,
// iBeacon, Fast Pair, BTHome...), its signal and rate, security alerts (an unknown tracker following, Bluetooth
// popup spam, an advertising flood, a device using the name of one of yours), the history of the last hour, and a
// pcap of the advertisements heard. Off by default. The logic is portable: core_blesniffdb.h.
#pragma once

#include "core_module.h"

namespace gw {

Module* blesniffModule();

}  // namespace gw
