// ZIGMon ESP32 Gateway - the Wi-Fi mode (see core_wifimode.h). Portable.
#include "core_wifimode.h"

#include <stdio.h>
#include <string.h>

#include "core_ethlogic.h"

namespace gw {
namespace wifimode {

static const char* const kNames[] = {"client", "off", "sniffer"};
const char* const RAM_SHORT = "not enough internal RAM for the Wi-Fi sniffer now (System > Memory)";

const char* name(uint8_t m) { return m <= M_SNIFFER ? kNames[m] : kNames[0]; }

bool parse(const char* s, uint8_t* out) {
  for (uint8_t i = 0; s && i <= M_SNIFFER; i++)
    if (strcmp(s, kNames[i]) == 0) {
      *out = i;
      return true;
    }
  return false;
}

uint8_t modeOf(uint8_t priority, bool sniffer) {
  if (sniffer) return M_SNIFFER;
  return priority == eth::P_ETH_ONLY ? M_OFF : M_CLIENT;
}

const char* plan(uint8_t want, const Facts& f, uint8_t* priority, bool* sniffer) {
  *priority = f.priority;
  *sniffer = false;
  switch (want) {
    case M_OFF:
      if (!f.ethAvailable)
        return "Wi-Fi off needs Ethernet: this gateway has no Ethernet set up, and Wi-Fi is its only way onto the network";
      if (!f.ethUp)
        return "Wi-Fi off needs Ethernet with an address now (connect the cable, set the network priority to Ethernet "
               "first, and wait until it has one) - else the gateway would be unreachable";
      *priority = eth::P_ETH_ONLY;
      return nullptr;
    case M_CLIENT:
      if (f.priority == eth::P_ETH_ONLY) *priority = eth::P_ETH_FIRST;
      return nullptr;
    case M_SNIFFER:
      if (f.ramShortBy) return RAM_SHORT;   // (1.3.0, RAM) the caller words it with the numbers
      if (f.ethUp && eth::usesEth(f.priority)) {
        *sniffer = true;   // the priority stays: eth_first keeps Wi-Fi as the fallback, eth_only none
        return nullptr;
      }
      if (f.wifiConnected) {
        // Wi-Fi carries the network: the station stays, the sniffer listens on its channel only
        if (f.priority == eth::P_ETH_ONLY) *priority = eth::P_ETH_FIRST;
        *sniffer = true;
        return nullptr;
      }
      return "the sniffer needs Ethernet carrying the network (then it hops the channels), or Wi-Fi connected "
             "(then it listens on that channel only)";
    default:
      return "mode: off, client or sniffer";
  }
}

const char* radioName(uint8_t r) {
  static const char* const N[] = {"off", "client", "sniffer", "sniffer_same", "sniffer_wait", "parked"};
  return r <= R_PARKED ? N[r] : N[1];
}

uint8_t radio(uint8_t priority, bool sniffer, bool ethStarted, bool ethUp, bool chooserWifi, bool wifiConnected,
              bool hold) {
  const bool off = priority == eth::P_ETH_ONLY && ethStarted;   // eth_only while the W5500 runs
  if (!sniffer) {
    if (off) return R_OFF;
    // (1.3.0, RAM) eth_first with Ethernet carrying the network: the idle station costs internal RAM only
    if (priority == eth::P_ETH_FIRST && ethStarted && ethUp && !chooserWifi && !wifiConnected && !hold) return R_PARKED;
    return R_CLIENT;
  }
  if (off) return R_SNIFF_HOP;                                  // no station at all: the radio is the sniffer's
  if (ethUp && eth::usesEth(priority) && !chooserWifi) return R_SNIFF_HOP;
  if (wifiConnected) return R_SNIFF_SAME;
  return R_SNIFF_WAIT;
}

void chip(uint8_t r, uint8_t first, uint8_t last, uint8_t count, uint8_t fixed, uint8_t now, char* out, size_t cap) {
  switch (r) {
    case R_OFF: snprintf(out, cap, "Wi-Fi off (Ethernet only)"); break;
    case R_CLIENT: snprintf(out, cap, "Client"); break;
    case R_PARKED: snprintf(out, cap, "Client \xE2\x80\x94 radio idle (Ethernet carries the network)"); break;
    case R_SNIFF_HOP:
      if (fixed) snprintf(out, cap, "Sniffer \xE2\x80\x94 channel %u", (unsigned)fixed);
      else if (count <= 1) snprintf(out, cap, "Sniffer \xE2\x80\x94 channel %u", (unsigned)(first ? first : now));
      else if (count == (unsigned)(last - first + 1)) snprintf(out, cap, "Sniffer \xE2\x80\x94 hopping %u-%u", (unsigned)first, (unsigned)last);
      else snprintf(out, cap, "Sniffer \xE2\x80\x94 hopping %u channels", (unsigned)count);
      break;
    case R_SNIFF_SAME: snprintf(out, cap, "Sniffer \xE2\x80\x94 same channel %u (Wi-Fi connected)", (unsigned)now); break;
    default: snprintf(out, cap, "Sniffer paused \xE2\x80\x94 Wi-Fi is the station"); break;
  }
}

}  // namespace wifimode
}  // namespace gw
