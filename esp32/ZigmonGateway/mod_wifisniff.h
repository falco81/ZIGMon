// ZIGMon ESP32 Gateway - the `wifisniff` module (1.3.0, PROTOCOL.md 18): the Wi-Fi sniffer. Its switch is
// the Wi-Fi mode "sniffer" (core_wifimode.h, the Wi-Fi page): while Ethernet carries the network the
// radio listens in promiscuous mode, hopping the 2.4 GHz channels (or one fixed); without Ethernet the
// station stays connected and it listens on that channel only. It lists the access points and stations
// around, each channel's traffic and air time, watches for attacks (deauthentication floods, evil twins,
// beacon floods, ...), keeps the management and control frames - and data frames' headers only - for a
// pcap download, and can tell whether chosen fixed devices are here (presence by Wi-Fi). The parsing is
// portable: core_wifisniff.h, core_wifisniffdb.h, core_wifipcap.h.
#pragma once

#include "core_https.h"
#include "core_module.h"

namespace gw {

Module* wifisniffModule();

// (PROTOCOL.md 18.5) Your network from ZIGMon (UniFi): POST /zigmon/v1/wifi-own's raw body (parsed here, outside the
// gateway lock; it takes the lock itself to swap), GET /zigmon/v1/wifi-own (with the gateway lock), and an unpair.
void wifisniffOwnPush(const uint8_t* body, size_t len, https::Response& r);
void wifisniffOwnGet(https::Response& r);
void wifisniffOwnForget();

}  // namespace gw
