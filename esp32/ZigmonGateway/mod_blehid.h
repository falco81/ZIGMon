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

}  // namespace gw
