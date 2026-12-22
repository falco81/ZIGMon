// ZIGMon ESP32 Gateway - (radio modes, PROTOCOL.md 14.8) the TCP serial bridge's device side: a listening socket on the
// mode's port (6638 the Zigbee coordinator, 6639 the Thread RCP), one client at a time by the allow-list, TCP keepalive,
// the EFR32's UART at the mode's speed. The rules (the ring, who is let in, backpressure, XON/XOFF) are efr_bridge.h's.
//
// Threading: open/service/close run in the efr32 task (core_efr32.cpp), which owns the UART; configure() and the status
// calls are for everybody else (a mutex of this file's own). Built where the board has an EFR32 or (1.8.0) a TI CC2652P
// (GW_WITH_RADIO_BRIDGE): the TI coordinator is bridged as MODE_TI_ZNP.
#pragma once

#include "core_board.h"

#if GW_WITH_RADIO_BRIDGE

#include <Arduino.h>
#include <ArduinoJson.h>

#include "efr_bridge.h"

namespace gw {
namespace efr32bridge {

struct Config {
  uint16_t portZigbee;   // efr::PORT_ZIGBEE by default
  uint16_t portThread;   // efr::PORT_THREAD by default
  char allow[128];       // the allow-list as text (efr::parseAllow); empty: nobody
  bool ethOnly;          // only connections that came in over Ethernet
};
Config defaults();
// (1.8.0) the TI CC2652P's Z-Stack coordinator (core_ti.cpp): bridged on the Zigbee port, 115200 8N1, no flow control,
// its frames counted as Z-Stack MT. Not one of efr::Mode.
static const int MODE_TI_ZNP = 0x40;
// From the efr32radio module's settings (any task). A changed port takes effect at once (the socket is opened again).
void configure(const Config& c);
Config config();

// ---- the efr32 task ---------------------------------------------------------------------------------------------------
// Listening for mode (efr::MODE_ZIGBEE_NCP / MODE_THREAD_RCP) on uart (the driver installed by core_efr32 at the mode's
// speed). False when no socket or no memory (why in err).
bool open(int mode, int uart, char* err, size_t cap);
// One turn: a connection let in or refused, the bytes both ways. Waits at most waitMs for something to do.
void service(uint32_t waitMs);
// The radio was reset under the bridge (a "Reset radio"): the bytes of before are dropped; the client stays.
void radioReset();
void close();

// ---- everybody --------------------------------------------------------------------------------------------------------
bool listening();
bool clientConnected();
// {"listening","mode","port","allow","eth_only","client":{"ip","since"}|null,"stats":{...},"ring":{"used","size","peak"},
//  "last_refused":{"ip","why"}|null,"error"?}
void json(JsonObject o);
efr::BridgeStats stats();

}  // namespace efr32bridge
}  // namespace gw

#endif  // GW_WITH_RADIO_BRIDGE
