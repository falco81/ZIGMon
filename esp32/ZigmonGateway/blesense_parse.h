// ZIGMon ESP32 Gateway - the BLE sensor formats of the `blesense` module (PROTOCOL.md 11.3).
// Portable and unit-tested (tests/test_ble.cpp). Only passive, unencrypted advertisements: nothing
// here connects to a device or holds a key.
//
//  - ATC1441 custom firmware (LYWSD03MMC): service data 0x181A, 13 bytes, big-endian.
//  - PVVX custom firmware ("custom" format): service data 0x181A, 15 bytes, little-endian.
//  - Xiaomi MiBeacon (service data 0xFE95), unencrypted frames: objects 0x1004 temperature,
//    0x1006 humidity, 0x100A battery, 0x100D temperature + humidity, 0x1007 illuminance,
//    0x1008 moisture, 0x1009 conductivity (Mi Flora HHCCJCY01 uses the last three).
//  - SwitchBot Meter / Meter Plus / Outdoor Meter: service data 0x0D00 or 0xFD3D, with the
//    temperature in the manufacturer data (company 0x0969) on the newer frames.
//  - Govee H5072/H5075 (company 0xEC88, packed), H5074 (0xEC88, little-endian), H5179 (0xEC88,
//    little-endian after 01 01), H5101/H5102/H5174/H5177 (company 0x0001, packed).
//  - BTHome v2 (service data 0xFCD2), unencrypted.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "ble_adv.h"

namespace gw {
namespace blesense {

enum Format : uint8_t { F_NONE = 0, F_ATC, F_PVVX, F_MIBEACON, F_SWITCHBOT, F_GOVEE, F_BTHOME, F_COUNT };
const char* formatName(uint8_t f);    // "atc1441", "pvvx", "mibeacon", "switchbot", "govee", "bthome", "auto"
const char* formatLabel(uint8_t f);   // "ATC1441 firmware", ...
int parseFormat(const char* s);       // F_NONE for "auto" / "", -1 when unknown

// The quantities, as bits of Reading::have and the attrs of the entity (PROTOCOL.md 11.3).
enum Quantity : uint8_t { Q_TEMP = 1, Q_HUM = 2, Q_BATT = 4, Q_VOLT = 8, Q_MOIST = 16, Q_COND = 32, Q_LUX = 64 };
static const int N_QUANTITIES = 7;
const char* quantityKey(int i);       // "temperature", "humidity", "battery", "voltage", "moisture", "conductivity", "illuminance"
const char* quantityLabel(int i);
const char* quantityUnit(int i);      // "°C", "%", "%", "V", "%", "µS/cm", "lx"
uint8_t quantityDecimals(int i);      // how the value is rounded: 2 for temperature/humidity/voltage, else 0 or 1

struct Reading {
  uint8_t format;       // Format
  uint8_t have;         // Quantity bits
  bool encrypted;       // recognised, but encrypted: not readable without its key (not supported)
  float v[N_QUANTITIES];
  char model[20];       // "LYWSD03MMC", "H5075", "Meter Plus", "HHCCJCY01", ... or ""
};

// Decodes an advertisement. `allowGovee0001`: accept the H5101/H5102/H5177 frames (company id
// 0x0001, which other makers use too) even without a "GV..." name in the packet - for a device
// the user configured as Govee. True when the packet is in a known format (have may still be 0:
// a frame of that format without readings, or an encrypted one).
bool parse(const bleadv::Advert& a, Reading* r, bool allowGovee0001 = false);

// Default quantities of a format (what its entity describes before any packet): e.g. ATC/PVVX
// temperature, humidity, battery, voltage.
uint8_t defaultQuantities(uint8_t format, const char* model);

// "22.5 °C · 45 % · 89 %" for the learn list (at most cap-1 bytes).
void summary(const Reading& r, char* out, size_t cap);

}  // namespace blesense
}  // namespace gw
