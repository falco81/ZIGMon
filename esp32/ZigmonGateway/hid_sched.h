// ZIGMon ESP32 Gateway - the BLE HID remote beside the rest of the gateway's BLE (module `blehid`, PROTOCOL.md 19.4).
// Portable, unit-tested in esp32/tests/test_blehid.cpp; mod_blehid.cpp and core_blescan.cpp apply it.
//
// The ESP32 has one radio and one BLE controller. The HID link is a long-lived connection in the peripheral role,
// beside the central role of the Yeelock jobs (a connection for a second or two), the passive scan of the BLE
// sensors and presence (duty-cycled, core_bleduty.h), a light remote's advertising bursts, and Wi-Fi. NimBLE runs
// both roles at once; what is decided here:
//   - advertising: only while it can lead somewhere - the pairing window (fast, discoverable), or bonded hosts and
//     none connected (connectable but not discoverable: bonded hosts reconnect, nobody new sees it; fast for the
//     first 30 s, then slow); never while a host is connected (one link at a time) and never during a BLE job (the
//     job has the radio; advertising picks up again after it);
//   - the scan while a link is up: its window shrinks so the connection events (every 30-50 ms) find the radio
//     free - 30 ms of every 100 beside Wi-Fi (was 40), 60 of 100 with the whole radio (Ethernet, was 100);
//   - the connection parameters the gateway asks the host for (the host decides): "balanced" 30-50 ms, latency 4,
//     timeout 5 s; "fast" 15-30 ms, latency 0; "saver" 50-100 ms, latency 9 - keys are sent at the next connection
//     event whatever the latency, so it costs nothing in response time;
//   - who is let in: a bonded host; a new one only within the pairing window; while a switch to another host goes
//     on (30 s) only that one.
#pragma once

#include <stdint.h>

#include "core_bleduty.h"

namespace gw {
namespace hidsched {

enum Adv : uint8_t { ADV_NONE = 0, ADV_PAIRING, ADV_RECONNECT_FAST, ADV_RECONNECT_SLOW };

struct In {
  bool enabled;        // the module runs and its GATT server is up
  bool connected;      // a host holds the link
  bool jobRunning;     // a BLE job (Yeelock, a light remote burst) has the radio
  uint32_t pairingLeftMs;
  uint8_t bonded;      // hosts known
  uint32_t idleMs;     // since the last link ended (or since start)
};

struct AdvPlan {
  uint8_t mode;          // Adv
  uint16_t minUnits;     // the advertising interval, 0.625 ms units
  uint16_t maxUnits;
  uint8_t flags;         // the AD flags: 0x06 discoverable (pairing), 0x04 not discoverable (reconnect)
  const char* why;
};

static const uint32_t RECONNECT_FAST_MS = 30000;
static const uint32_t SWITCH_MS = 30000;

AdvPlan advertising(const In& in);
const char* advWord(uint8_t mode);   // "off", "pairing", "reconnecting"

// The scan's share while a host is connected (unchanged otherwise).
bleduty::Duty scanDuty(const bleduty::Duty& base, bool linkUp);

enum Profile : uint8_t { P_BALANCED = 0, P_FAST, P_SAVER, N_PROFILES };
struct ConnParams {
  uint16_t minUnits, maxUnits;   // 1.25 ms
  uint16_t latency;              // connection events the host may skip
  uint16_t timeoutUnits;         // 10 ms
};
ConnParams connParams(uint8_t profile);
const char* profileName(uint8_t p);
int profileOf(const char* name);   // -1 unknown
// The Bluetooth rules: 7.5 ms <= interval <= 4 s, min <= max, latency <= 499, 100 ms <= timeout <= 32 s and
// timeout > (1 + latency) * max * 2.
bool connParamsValid(const ConnParams& p);

enum Accept : uint8_t { ACCEPT = 0, ACCEPT_NEW, REJECT_UNKNOWN, REJECT_NOT_PREFERRED, REJECT_FULL };
// A host whose link is now encrypted: known (index >= 0) or not; within the pairing window or not; a switch to
// `preferred` still going on or not.
uint8_t accept(int known, bool pairing, bool switching, int preferred, bool unencrypted);
const char* acceptWord(uint8_t a);

// The AD bytes: flags, appearance (keyboard), the HID service UUID 0x1812, the name (cut to fit 31 bytes: the full
// name is the GAP device name). Returns the length (<= 31).
uint8_t advData(uint8_t flags, const char* name, uint8_t out[31]);
static const uint16_t APPEARANCE_KEYBOARD = 0x03C1;

}  // namespace hidsched
}  // namespace gw
