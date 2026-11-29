// ZIGMon ESP32 Gateway - Ethernet's settings and the network priority: the portable rules
// (unit-tested natively in esp32/tests/test_board.cpp). core_eth.cpp drives the W5500 (Arduino
// core 3.x ETH over SPI) and core_net.cpp switches Wi-Fi on and off by what Chooser says.
//
// Priority (the Network page, `eth priority`, ZIGMon's section "eth"):
//   wifi       Wi-Fi only; Ethernet is not started (the default of the generic board)
//   eth_first  Ethernet; Wi-Fi joins only while Ethernet has no address for FALLBACK_S, and leaves
//              again once Ethernet has had one for RETURN_S (the SLZB-06Mg26U's default)
//   eth_only   Ethernet; the Wi-Fi radio is off (more air time for BLE, less power)
// Ethernet has its own addressing (DHCP or static) and DNS, checked by the same validators as
// Wi-Fi's (core_netcfg.h), and goes through the same safe apply: tried, kept once the gateway has an
// address again (on either network), reverted after 60 s otherwise.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "core_netcfg.h"

namespace gw {
namespace eth {

enum Priority : uint8_t { P_WIFI = 0, P_ETH_FIRST = 1, P_ETH_ONLY = 2 };
static const uint8_t N_PRIORITIES = 3;
const char* priorityName(uint8_t p);              // "wifi" | "eth_first" | "eth_only"
bool parsePriority(const char* s, uint8_t* out);
inline bool usesEth(uint8_t p) { return p == P_ETH_FIRST || p == P_ETH_ONLY; }

struct Config {
  uint8_t priority;
  bool dhcp;
  uint8_t ip[4], mask[4], gw[4];
  bool dnsManual;
  uint8_t dns1[4], dns2[4];                        // dns2 0.0.0.0 = none
};
Config defaults(uint8_t priority);                 // DHCP, automatic DNS
bool same(const Config& a, const Config& b);       // the addressing and the priority

// The section as typed: priority as above, the rest as netcfg::AddrInput. nullptr, or why (the
// wording of netcfg::validateAddr, so errors map back to the same keys).
const char* validate(const char* priority, const netcfg::AddrInput& addr, Config& out);

// ---- which network carries the gateway ----------------------------------------------------------
class Chooser {
 public:
  static const uint32_t FALLBACK_S = 12;   // Ethernet without an address this long: Wi-Fi joins
  static const uint32_t RETURN_S = 10;     // Ethernet with one this long: Wi-Fi leaves again

  void reset(uint8_t priority, uint32_t nowS);
  // Called often (from loop()): what the interfaces have now. ethUp: Ethernet has an IP address.
  void tick(uint32_t nowS, bool ethUp);
  // Wi-Fi should be connecting / connected now (when it is configured at all).
  bool wifiWanted() const { return wifiWanted_; }
  // The radio should be off altogether (eth_only).
  bool wifiOff() const { return priority_ == P_ETH_ONLY; }
  bool ethWanted() const { return usesEth(priority_); }
  uint8_t priority() const { return priority_; }
  // "eth", "wifi" or "" - which one carries the gateway, given what is up.
  static const char* active(bool ethUp, bool wifiUp) { return ethUp ? "eth" : wifiUp ? "wifi" : ""; }

 private:
  uint8_t priority_ = P_WIFI;
  bool wifiWanted_ = true;
  bool lastUp_ = false;
  uint32_t since_ = 0;      // when ethUp last changed
};

}  // namespace eth
}  // namespace gw
