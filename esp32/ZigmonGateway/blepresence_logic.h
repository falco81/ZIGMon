// ZIGMon ESP32 Gateway - the `blepresence` module's logic (PROTOCOL.md 11.3), portable and
// unit-tested: iBeacon frames, matching a tag, and whether it is here (a smoothed RSSI against
// the tag's threshold with a little hysteresis, and an "away after" timer).
// (phones) A phone's resolvable private address (RPA) changes every ~15 minutes; its Identity
// Resolving Key (IRK), handed over once when the phone pairs, recognises it behind every new one
// (Bluetooth Core Vol 3 Part H 2.2.2 ah, Vol 6 Part B 1.3.2.3). The answers are kept per address
// (RpaMemo), so an address costs at most one AES block per phone key, once.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "ble_adv.h"
#include "core_aesccm.h"

namespace gw {
namespace blepresence {

// Apple's iBeacon frame: manufacturer data of company 0x004C, 02 15, the proximity UUID (16 bytes),
// major and minor (uint16 big-endian), the measured power at 1 m (int8).
struct Ibeacon {
  uint8_t uuid[16];
  uint16_t major, minor;
  int8_t txPower;
};
bool parseIbeacon(const bleadv::Advert& a, Ibeacon* out);

// "e2c56db5-dffb-48d2-b060-d0f5a71096e0" (dashes optional, either case)
bool parseUuid(const char* s, uint8_t out[16]);
void uuidStr(const uint8_t u[16], char out[37]);   // lower case, with dashes

enum Kind : uint8_t { K_NONE = 0, K_IBEACON = 1, K_MAC = 2, K_IRK = 3 };
static const int32_t ANY = -1;   // major/minor: any

struct TagId {
  uint8_t kind;          // Kind
  union {                // (phones) the same 16 bytes: the NVS record keeps its size and layout
    uint8_t uuid[16];    // K_IBEACON
    uint8_t irk[16];     // K_IRK: the phone's IRK, most significant byte first (as HA / ESPresense write it)
  };
  int32_t major, minor;  // K_IBEACON: 0..65535, or ANY
  uint8_t mac[6];        // K_MAC
};
// ib: the packet's iBeacon frame, or nullptr when it has none. A K_IRK tag never matches here: its
// packets are found by resolve() below (once per address, not once per tag and packet).
bool matches(const TagId& t, const bleadv::Advert& a, const Ibeacon* ib);

// ---- (phones) resolvable private addresses --------------------------------------------------------
// A random address whose two top bits are 01 (mac[0] is the most significant byte).
bool isRpa(uint8_t addrType, const uint8_t mac[6]);
// ah(): true when the RPA's hash (its last three bytes) is e(IRK, prand) mod 2^24.
bool rpaMatches(const aes::Key128& irk, const uint8_t mac[6]);
// The IRK as typed: 32 hex digits, most significant byte first (spaces, ':', '-' and an "irk:" in
// front allowed), or the base64 of the 16 bytes as an iPhone's keychain keeps them (least significant
// byte first: reversed here). False when it is neither, or all zero.
bool parseIrk(const char* s, uint8_t out[16]);
// NimBLE's bond store keeps a peer's IRK as it came over the air, least significant byte first.
void irkFromStore(const uint8_t stored[16], uint8_t out[16]);
// What a phone tag is called across the gateways (PROTOCOL.md 11.10 "tag"): "irk:" + 16 hex digits of
// e(IRK, 0) - the same on every gateway, and the key cannot be had back from it.
void irkFingerprint(const uint8_t irk[16], char out[21]);

// The per-address answers: which phone key an address resolved to (its index), or none (-1). A small
// ring: an address heard again costs a lookup, a new one at most one AES block per phone key.
struct RpaMemo {
  static const int N = 48;
  uint8_t mac[N][6];
  int8_t who[N];
  uint8_t used, next;
};
void memoClear(RpaMemo& m);
// keys[i]: the expanded key of tag i when it is a phone, else nullptr. The index of the key `mac`
// resolves with, or -1 (at once for an address that is no RPA, or with no phone key at all).
// *aesOps (optional) counts the AES blocks computed.
int resolve(RpaMemo& m, uint8_t addrType, const uint8_t mac[6], const aes::Key128* const* keys, size_t n,
            uint32_t* aesOps = nullptr);

static const int HYSTERESIS_DB = 4;   // once here, a tag stays "in range" down to threshold - 4 dB
static const int SMOOTH_SHIFT = 2;    // exponential average: each packet moves it 1/4 of the way

struct Tracker {
  int32_t avg16;          // smoothed RSSI * 16
  bool have;              // avg16 holds a value
  bool here;
  int8_t lastRssi;        // the last packet's raw RSSI
  uint32_t lastSeenMs;    // the last packet (any strength)
  uint32_t lastInMs;      // the last packet that counted as in range
  uint32_t seenUnix;      // wall clock of the last packet (0 = not since boot)
};

// A packet of the tag. awayMs also ends a stale average: a tag back after being away starts
// afresh from its first packet. True when `here` changed.
bool onPacket(Tracker& t, int rssi, int threshold, uint32_t awayMs, uint32_t nowMs, uint32_t nowUnix);
// Time passes: true when the tag just went away (nothing in range for awayMs).
bool onTick(Tracker& t, uint32_t awayMs, uint32_t nowMs);
int smoothed(const Tracker& t);   // dBm, rounded; 0 without a value

}  // namespace blepresence
}  // namespace gw
