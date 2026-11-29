// ZIGMon ESP32 Gateway - what a BLE device is, from its advertisements (firmware 1.1.1): for the
// learn lists of `blepresence` (Find nearby) and `blesense` (Find sensors). Portable and
// unit-tested natively (tests/test_bleident.cpp) with byte vectors built from the public formats.
//
// It reads, from the advertisement and the scan response (NimBLE hands both in one payload during
// an active scan):
//  - the local name (complete 0x09, else shortened 0x08), at most 32 bytes of valid UTF-8;
//  - the manufacturer (the company id of 0xFF data, a 16-bit member service UUID, or a known
//    format), with a compact table of common Bluetooth SIG company ids kept in flash;
//  - recognised kinds: iBeacon, Eddystone (UID, URL, TLM, EID), Apple Continuity (AirPods / Beats
//    proximity pairing, Find My, nearby info, Handoff, AirPlay, HomeKit...), Microsoft Swift Pair
//    and CDP, Google Fast Pair, Samsung SmartTag, Tile, Chipolo, Exposure Notification, and every
//    sensor format blesense reads (with its values);
//  - the GAP Appearance (as a category), the 16-bit service UUIDs (with names), the TX power;
//  - the address type: public, static random, resolvable private (rotates, ~15 min: can't be
//    followed as a tag), non-resolvable.
// Several packets of one device merge into one Ident (a name in the scan response, the sensor
// values in the advertisement).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "ble_adv.h"

namespace gw {
namespace bleid {

enum AddrKind : uint8_t { ADDR_PUBLIC = 0, ADDR_STATIC, ADDR_RPA, ADDR_NRPA };
// addrType: 0 public, 1 random (NimBLE). A random address's top two bits: 11 static, 01 resolvable
// private, 00 non-resolvable.
uint8_t addrKind(uint8_t addrType, const uint8_t mac[6]);
const char* addrKindName(uint8_t k);   // "public", "static", "rpa", "nrpa"

enum Cat : uint8_t {
  CAT_UNKNOWN = 0, CAT_PHONE, CAT_COMPUTER, CAT_WATCH, CAT_AUDIO, CAT_KEYBOARD, CAT_MOUSE, CAT_INPUT,
  CAT_TAG, CAT_SENSOR, CAT_BEACON, CAT_TV, CAT_LIGHT, CAT_HEALTH, CAT_APPLIANCE, CAT_COUNT
};
// "unknown", "phone", "computer", "watch", "audio", "keyboard", "mouse", "input", "tag", "sensor",
// "beacon", "tv", "light", "health", "appliance"
const char* catName(uint8_t c);

enum Kind : uint8_t {
  K_NONE = 0, K_IBEACON, K_EDDYSTONE, K_APPLE, K_AIRPODS, K_FINDMY, K_SWIFTPAIR, K_MS_CDP, K_FASTPAIR,
  K_SMARTTAG, K_TILE, K_CHIPOLO, K_EXPOSURE, K_SENSOR, K_COUNT
};
// "", "ibeacon", "eddystone", "apple", "airpods", "findmy", "swiftpair", "ms_cdp", "fastpair",
// "smarttag", "tile", "chipolo", "exposure", "sensor"
const char* kindName(uint8_t k);

static const size_t IDENT_NAME_MAX = 32;
static const size_t MAX_SVC = 6;

enum Flag : uint8_t { F_COMPANY = 1, F_TX = 2, F_APPEARANCE = 4, F_NAME_COMPLETE = 8 };

struct Ident {
  char name[IDENT_NAME_MAX + 1];   // the local name, "" when none
  char what[40];             // the recognised kind in words: "AirPods Pro", "Thermometer (PVVX)", ""
  char detail[64];           // its details: "22.4 °C · 45 %", "https://example.com/", "major 1 minor 2", ""
  uint8_t kind;              // Kind
  uint8_t cat;               // Cat
  uint8_t addr;              // AddrKind
  uint8_t flags;             // Flag
  uint16_t company;          // with F_COMPANY
  uint16_t appearance;       // with F_APPEARANCE
  int8_t tx;                 // with F_TX, dBm
  uint8_t nSvc;
  uint16_t svc[MAX_SVC];     // 16-bit service UUIDs (lists and service data), each once
};

void reset(Ident* id);
// Adds what one packet says to *id (start from reset()).
void identify(const bleadv::Advert& a, Ident* id);

// The local name of a packet: complete over shortened, cut to IDENT_NAME_MAX bytes on a UTF-8 boundary,
// invalid bytes and control characters as '?'. False when it has none.
bool localName(const bleadv::Advert& a, char* out, size_t cap, bool* complete);

const char* companyName(uint16_t id);      // "Apple", "Xiaomi", ...; nullptr when not in the table
const char* serviceName(uint16_t uuid);    // "Heart rate", "Battery", "Fast Pair", ...; nullptr
const char* serviceVendor(uint16_t uuid);  // a member UUID's company: 0xFE95 "Xiaomi"; nullptr
const char* appearanceName(uint16_t a);    // "Phone", "Keyboard", ...; nullptr when unknown
uint8_t appearanceCat(uint16_t a);         // Cat

// Who made it, as far as the packets say: the company id's name, else a member service UUID's,
// else the format's (a PVVX thermometer: Xiaomi). nullptr when unknown. With F_COMPANY of an
// unknown id, *rawId (if given) is set to it and nullptr returned.
const char* maker(const Ident& id, int32_t* rawId = nullptr);

// The row's title: the name, else the recognised kind, else "<maker> device", else "" (the caller
// shows the MAC).
void title(const Ident& id, char* out, size_t cap);

}  // namespace bleid
}  // namespace gw
