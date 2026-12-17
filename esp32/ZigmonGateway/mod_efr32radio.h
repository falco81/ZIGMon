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
// POST /zigmon/v1/radio-mode {mode, source, confirm, variant?}: as the web UI's mode_set. The HTTP status, err.
int efr32radioModeSet(JsonObjectConst in, JsonObject out, String& err, const char* who);
// (variants) the image ZIGMon sent for a mode (core_radiofw: /radio-firmware/begin {mode, variant?}), recorded as the mode's
// image so the page names it ("EmberZNet router 8.0.3.0 (64 children)"). (1.3.2) Also a pinned image fetched from GitHub,
// once its switch has begun; sha256: the image written (64 hex digits, "" not known). With the gateway lock held.
void efr32radioRecordSent(int mode, const char* product, const char* version, const char* file, const char* variant, const char* label,
                          const char* sha256 = "");
// POST /zigmon/v1/radio-mode/reset: the EFR32's RESET pulsed. The HTTP status.
int efr32radioReset(String& err);

// (1.5.0) The submodules (Zigbee monitor, Green Power, Interference guard, ...): what each asks of the radio, merged into
// what the module asks (the union of the 802.15.4 channels, extended advertising, the busy threshold, the spectrum).
struct RadioNeeds {
  uint16_t zbMask;       // 802.15.4 channels: bit k - 11 for channel k
  uint16_t zbDwellMs;    // the longest asked wins
  bool zbBadFcs;
  uint8_t bleExt;        // bit 0 extended advertising, bit 1 the coded PHY
  int8_t busyDbm;        // the busy threshold (0 none; the lowest asked wins)
  bool spectrum;         // the sweeps must run
};
typedef void (*RadioNeedsFn)(RadioNeeds& n);
void efr32radioAddUser(RadioNeedsFn fn);   // once, from a submodule's begin()
void efr32radioRefresh();                  // its needs changed (with the gateway lock): the radio is told
// on, in ZIGMon radio mode and answering: the submodules' radio work runs
bool efr32radioReady();
// "off" (the module is off), "mode" (another radio mode), "starting", "ready", "old" (a ZIGMon radio without cap), ...
const char* efr32radioWhy(uint16_t needCap);

}  // namespace gw
#endif
