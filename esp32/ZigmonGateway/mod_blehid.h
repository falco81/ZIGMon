// ZIGMon ESP32 Gateway - the `blehid` module (PROTOCOL.md 19): the gateway as a Bluetooth LE remote - a HID-over-GATT
// keyboard with consumer control (arrows, OK, Back, Home, Menu, volume, mute, play/pause, next/previous, channels,
// power if the host maps it, digits, text typed on a US layout) paired with a TV, a streamer or a computer (Samsung
// Tizen, Android TV / Google TV, Fire TV, Apple TV - keyboard input, Windows, macOS, Linux).
//
// Off by default. Switched on, NimBLE's GATT server carries the HID, device information and battery (100 %)
// services; "Just Works" bonding (the gateway has no display or keys), the bonds kept by NimBLE in NVS; up to 3 hosts,
// one link at a time. "Pair a new device" advertises for 120 s (the name is a setting, "ZIGMon Remote"); otherwise
// the gateway advertises only while a paired host is not connected, so it reconnects when the TV comes on - not
// discoverable, so nobody new sees it. Entities: one `remote` per paired host ("blehid.<id>": actions key, media,
// text, connect, disconnect) and the switch "blehid.pair" (the pairing window). It shares the radio with the BLE
// scanner, the Yeelock jobs and a light remote's bursts (hid_sched.h, core_ble.h's Peripheral). The portable parts:
// hid_report.h (the report map, the keys, the reports), hid_bonds.h (the hosts), hid_sched.h (the scheduling).
#pragma once

#include "core_module.h"

namespace gw {

Module* blehidModule();

// (phones) What BLE presence asks of the remote: a phone paired with the gateway (it pairs as a keyboard) handed
// its identity key (IRK) over while bonding; presence copies it into a phone tag, and the phone is recognised
// behind its rotating address from then on. All with the gateway lock held. Without the module compiled in
// (GW_WITH_BLEHID 0) there are no hosts.
namespace blehid {
struct HostInfo {
  char id[8];
  char name[32];
  bool hasIrk;           // its bond carries an IRK (a phone, a computer; a TV often does not)
  bool connected;
};
struct Status {
  bool compiled;         // the module is in the firmware
  bool enabled;          // ... switched on
  bool ready;            // ... and its GATT server is up (pairing can start)
  uint32_t pairLeftS;    // the pairing window: seconds left, 0 = closed
  char advName[30];      // what the phone lists while pairing
};
Status status();
size_t hosts(HostInfo* out, size_t cap);
// The host's IRK, most significant byte first. False when there is no such host or its bond has no IRK.
bool hostIrk(const char* id, uint8_t irk[16]);
// Opens the pairing window (seconds 30-300, 0 = the module's setting) / forgets a host (its bond too).
bool startPairing(int seconds, String& err);
bool forgetHost(const char* id, String& err);
}  // namespace blehid

}  // namespace gw
