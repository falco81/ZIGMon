// ZIGMon ESP32 Gateway - the `efr32radio` module (PROTOCOL.md 14): the board's EFR32 (the SMLIGHT
// SLZB-06Mg26U's EFR32MG26) as a second 2.4 GHz radio, running the ZIGMon radio firmware (efr32/)
// instead of Zigbee: a second, more sensitive BLE receiver for the shared scanner (BLE sensors, BLE
// presence, Find nearby, the Light remotes' BLE), a BLE transmitter (the Light remotes' BLE lamps,
// beacons), a raw GFSK radio for the Light remotes module (Mi-Light, XN297-style remotes, the
// sniffer: no nRF24L01+ needed) and a 2.4 GHz spectrum and interference view. It installs that
// firmware over the EFR32's Gecko bootloader (and puts a Zigbee .gbl back). Off by default; while
// it is off the EFR32 stays held in reset. Built only on a board with an EFR32 (GW_WITH_EFR32).
#pragma once

#include "core_board.h"
#include "core_module.h"

#include <ArduinoJson.h>

#if GW_WITH_EFR32
namespace gw {

Module* efr32radioModule();
// For the Light remotes module: the EFR32 sends its BLE lamp adverts (on, ble_tx, ZIGMon radio up),
// and its proprietary 2.4 GHz radio may be the EFR32 (on, gfsk).
bool efr32radioBleTx();
bool efr32radioGfsk();
// The Light remotes' BLE advertisement, sent by the EFR32 (slot 0) for about ms; false when it cannot.
bool efr32radioAdvertise(const uint8_t* adv, uint8_t n, uint16_t ms);
// (radio modes, PROTOCOL.md 14.8) GET /zigmon/v1/radio-mode and the web UI's "mode": the modes, what runs, the bridge.
void efr32radioModeJson(JsonObject o);
// POST /zigmon/v1/radio-mode {mode, source, confirm}: as the web UI's mode_set. The HTTP status, err.
int efr32radioModeSet(JsonObjectConst in, JsonObject out, String& err, const char* who);
// POST /zigmon/v1/radio-mode/reset: the EFR32's RESET pulsed. The HTTP status.
int efr32radioReset(String& err);

}  // namespace gw
#endif
