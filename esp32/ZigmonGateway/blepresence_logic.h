// ZIGMon ESP32 Gateway - the `blepresence` module's logic (PROTOCOL.md 11.3), portable and
// unit-tested: iBeacon frames, matching a tag, and whether it is here (a smoothed RSSI against
// the tag's threshold with a little hysteresis, and an "away after" timer).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "ble_adv.h"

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

enum Kind : uint8_t { K_NONE = 0, K_IBEACON = 1, K_MAC = 2 };
static const int32_t ANY = -1;   // major/minor: any

struct TagId {
  uint8_t kind;          // Kind
  uint8_t uuid[16];      // K_IBEACON
  int32_t major, minor;  // K_IBEACON: 0..65535, or ANY
  uint8_t mac[6];        // K_MAC
};
// ib: the packet's iBeacon frame, or nullptr when it has none.
bool matches(const TagId& t, const bleadv::Advert& a, const Ibeacon* ib);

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
