// ZIGMon ESP32 Gateway - the BLE scanner's share of the radio (see core_bleduty.h). Portable.
#include "core_bleduty.h"

namespace gw {
namespace bleduty {

Duty choose(bool allowed, bool ethUp, bool wifiConnected, bool wifiOff) {
  Duty d{INTERVAL_MS, COEX_WINDOW_MS, (uint8_t)(COEX_WINDOW_MS * 100 / INTERVAL_MS), "coexistence"};
  if (!ethUp) return d;                       // Wi-Fi (or nothing) carries the gateway
  if (wifiConnected && !wifiOff) { d.why = "wifi in use"; return d; }
  if (!allowed) { d.why = "setting off"; return d; }
  d.windowMs = INTERVAL_MS;
  d.pct = 100;
  d.why = "ethernet";
  return d;
}

Duty choose(bool allowed, bool ethUp, bool wifiConnected, bool wifiOff, bool sniffing) {
  if (sniffing && !wifiOff) {
    Duty d{INTERVAL_MS, COEX_WINDOW_MS, (uint8_t)(COEX_WINDOW_MS * 100 / INTERVAL_MS), "wifi sniffer"};
    return d;
  }
  return choose(allowed, ethUp, wifiConnected, wifiOff);
}

}  // namespace bleduty
}  // namespace gw
