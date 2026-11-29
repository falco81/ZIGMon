// ZIGMon ESP32 Gateway - how much of the radio's time the BLE scanner takes (1.3.0). Portable,
// unit-tested in esp32/tests/test_ble.cpp; core_blescan.cpp applies it.
//
// The ESP32 has one 2.4 GHz radio for Wi-Fi and BLE. While Wi-Fi carries the gateway, the scanner
// listens 40 ms of every 100 (the coexistence leaves Wi-Fi the rest). When Ethernet carries it and
// Wi-Fi is idle (priority eth_only, or eth_first while Ethernet is up and Wi-Fi is not connected),
// nothing else needs the radio: with "full radio time" switched on (off by default) the scanner then
// listens all the time (window = interval = 100 ms) - more packets of every sensor and tag.
#pragma once

#include <stdint.h>

namespace gw {
namespace bleduty {

static const uint16_t INTERVAL_MS = 100;
static const uint16_t COEX_WINDOW_MS = 40;

struct Duty {
  uint16_t intervalMs;
  uint16_t windowMs;
  uint8_t pct;          // windowMs * 100 / intervalMs
  const char* why;      // "coexistence" | "ethernet" (full) | "setting off" | "wifi in use" | "wifi sniffer"
};

// allowed: the setting; ethUp: Ethernet has an address; wifiConnected / wifiOff: the station's state.
Duty choose(bool allowed, bool ethUp, bool wifiConnected, bool wifiOff);
// (1.3.0) The same while the Wi-Fi sniffer listens (core_wifimode.h): the radio is shared again, so the
// scanner keeps the coexistence share ("wifi sniffer"). With Wi-Fi off it gets all of it (as above).
Duty choose(bool allowed, bool ethUp, bool wifiConnected, bool wifiOff, bool sniffing);

}  // namespace bleduty
}  // namespace gw
