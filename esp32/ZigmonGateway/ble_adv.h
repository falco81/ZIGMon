// ZIGMon ESP32 Gateway - a BLE advertisement as the passive scanner hands it out (core_blescan.h),
// and the walk over its AD structures. Portable (no Arduino, no NimBLE): unit-tested natively.
//
// An advertisement is a list of AD structures, each [length][type][length-1 bytes] (Bluetooth Core
// Supplement, part A). The types used here: 0x09/0x08 the name, 0x16 service data with a 16-bit
// UUID (little-endian UUID, then the data), 0xFF manufacturer data (little-endian company id, then
// the data).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace bleadv {

static const size_t ADV_MAX = 62;   // a legacy advertisement is 31 bytes; room for a scan response

struct Advert {
  uint8_t mac[6];      // in the printed order: mac[0] is "A4" of "A4:C1:38:..."
  uint8_t addrType;    // 0 public, 1 random (NimBLE's BLE_ADDR_PUBLIC / BLE_ADDR_RANDOM)
  int8_t rssi;         // dBm
  uint8_t len;         // bytes in data
  uint8_t data[ADV_MAX];
};

struct Ad {
  uint8_t type;
  const uint8_t* p;    // the data after the type byte
  uint8_t n;
};

// The AD structure at *pos (start with 0); advances *pos. False at the end or on a structure that
// runs past the data (the rest is ignored). A zero length ends the data, as the spec says.
bool next(const uint8_t* data, size_t len, size_t* pos, Ad* out);

// The data of the first service-data structure (0x16) for `uuid`, without the UUID.
bool serviceData16(const Advert& a, uint16_t uuid, const uint8_t** p, size_t* n);
// The first manufacturer-data structure (0xFF): its company id and the bytes after it.
bool manufacturer(const Advert& a, uint16_t* company, const uint8_t** p, size_t* n);
// The complete or shortened local name, printable ASCII only (anything else becomes '?').
bool name(const Advert& a, char* out, size_t cap);

// "A4:C1:38:12:34:56"
void macStr(const uint8_t mac[6], char out[18]);
// Accepts "A4:C1:38:12:34:56", "a4-c1-38-12-34-56" or "a4c138123456".
bool parseMac(const char* s, uint8_t out[6]);
// An address that stays: public, or random static (the two top bits 11). A phone's resolvable
// private address (top bits 01) changes every few minutes and can't be followed.
bool isStable(uint8_t addrType, const uint8_t mac[6]);

// Little-endian / big-endian readers.
inline uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t le24(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16); }
inline uint16_t be16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
inline uint32_t be24(const uint8_t* p) { return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2]; }

}  // namespace bleadv
}  // namespace gw
