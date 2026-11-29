// ZIGMon ESP32 Gateway - the Wi-Fi mode (1.3.0): Off, Client or Sniffer. Portable, unit-tested in
// esp32/tests/test_wifisniff.cpp; core_net.cpp drives the radio by it, core_settings.cpp changes it.
//
// One concept with the network priority (core_ethlogic.h), not a second one:
//   Off      = priority "eth_only" (the Wi-Fi radio off and de-initialised: its RAM is free, BLE has the
//              radio to itself). Allowed only while Ethernet has an address - so the change itself cannot
//              lock the user out - and, as every network change, tried first (back after 60 s unless the
//              gateway has an address). The serial CLI's `wifi mode client` is always the way back.
//   Client   = the station (today's behaviour): "wifi" or "eth_first" (eth_only becomes eth_first).
//   Sniffer  = the stored flag `sniffer` beside the priority. While Ethernet carries the network the
//              radio is the sniffer's: promiscuous, hopping the channels (or one fixed). On a board where
//              Ethernet does not carry it (no W5500, the cable out), the station stays connected and the
//              sniffer listens on that one channel only ("same channel", clearly labelled): it never takes
//              the network away. With eth_first and the cable pulled, Wi-Fi joins as the fallback first.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace wifimode {

enum Mode : uint8_t { M_CLIENT = 0, M_OFF = 1, M_SNIFFER = 2 };
const char* name(uint8_t m);                  // "client" | "off" | "sniffer"
bool parse(const char* s, uint8_t* out);
uint8_t modeOf(uint8_t priority, bool sniffer);

// What the gateway knows when a mode is asked for.
struct Facts {
  bool ethAvailable;     // this build drives a W5500 and one is configured
  bool ethUp;            // Ethernet has an address now
  bool wifiConfigured;   // an SSID is set
  bool wifiConnected;
  uint8_t priority;      // the current network priority
  // (1.3.0, RAM) internal RAM missing for the sniffer (and the radio, when it is off now): 0 = it fits
  // (core_memwatch.h). The sniffer is refused with RAM_SHORT otherwise.
  uint32_t ramShortBy = 0;
};
extern const char* const RAM_SHORT;
// nullptr and the priority / sniffer flag to store, or why the mode is refused now.
const char* plan(uint8_t want, const Facts& f, uint8_t* priority, bool* sniffer);

// What the radio does now.
enum Radio : uint8_t {
  R_OFF = 0,           // Wi-Fi off (Ethernet only)
  R_CLIENT,            // the station
  R_SNIFF_HOP,         // the sniffer has the radio (Ethernet carries the network)
  R_SNIFF_SAME,        // the station is connected; the sniffer listens on its channel
  R_SNIFF_WAIT,        // the sniffer is set, but Wi-Fi is the station now (the fallback, or joining)
  // (1.3.0, RAM) "eth_first" while Ethernet carries the network and Wi-Fi is not wanted: the radio is off and
  // de-initialised like R_OFF (its ~35-40 KB of internal RAM free), and back on by itself the moment Wi-Fi is
  // wanted again (Ethernet without an address for 12 s, the sniffer, a Wi-Fi scan asked: `hold`).
  R_PARKED,
};
const char* radioName(uint8_t r);   // "off", "client", "sniffer", "sniffer_same", "sniffer_wait", "parked"
inline bool radioOn(uint8_t r) { return r != R_OFF && r != R_PARKED; }   // the driver is initialised
// ethStarted: the W5500 runs; ethUp: it has an address; chooserWifi: the priority wants the station now;
// hold: keep the station up although Ethernet carries the network (a Wi-Fi scan was asked).
uint8_t radio(uint8_t priority, bool sniffer, bool ethStarted, bool ethUp, bool chooserWifi, bool wifiConnected,
              bool hold = false);
// The status chip: "Wi-Fi off (Ethernet only)", "Client", "Sniffer - hopping 1-13", "Sniffer - channel 6",
// "Sniffer - same channel 6 (Wi-Fi connected)", "Sniffer paused - Wi-Fi is the station". first/last: the
// hop list's ends (count: its length), fixed: a fixed channel (0 none), now: the current channel.
void chip(uint8_t radio, uint8_t first, uint8_t last, uint8_t count, uint8_t fixed, uint8_t now, char* out, size_t cap);

}  // namespace wifimode
}  // namespace gw
