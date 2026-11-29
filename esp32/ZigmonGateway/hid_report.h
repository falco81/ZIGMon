// ZIGMon ESP32 Gateway - the BLE HID remote's reports (module `blehid`, PROTOCOL.md 19). Portable, unit-tested in
// esp32/tests/test_blehid.cpp.
//
// The gateway is a HID-over-GATT device with two reports in one report map:
//   report 1: a boot-compatible keyboard - 8 modifier bits, a reserved byte, 6 key slots (input, 8 bytes);
//             5 LED bits + 3 padding (output, 1 byte; read and ignored);
//   report 2: consumer control (usage page 0x0C) - one 16-bit usage, 0 = none (input, 2 bytes).
// A key has a name (the ZIGMon API's, the CLI's), a page (keyboard or consumer) and a usage. Text is typed
// on a US keyboard layout: ASCII letters, digits, space and punctuation (the host's keyboard layout decides
// what a key means - set it to English (US) on the TV for text typing).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace hid {

static const uint8_t REPORT_KEYBOARD = 1;
static const uint8_t REPORT_CONSUMER = 2;
static const size_t KEYBOARD_LEN = 8;
static const size_t CONSUMER_LEN = 2;
static const size_t TEXT_MAX = 200;   // characters of one text command

enum Page : uint8_t { P_KEYBOARD = 1, P_CONSUMER = 2 };
enum Group : uint8_t { G_PAD = 0, G_NAV, G_SOUND, G_MEDIA, G_CHANNEL, G_POWER, G_NUMBER, G_EDIT, G_FUNCTION, N_GROUPS };

struct Key {
  const char* name;    // [a-z0-9_]
  uint8_t page;        // Page
  uint16_t usage;      // keyboard usage (0x04..0xE7) or consumer usage (0x001..0x3FF)
  uint8_t group;       // Group
  const char* label;   // for the web UI
};

// The report map (HID 1.11 descriptor), REPORT_MAP_LEN bytes.
extern const uint8_t REPORT_MAP[];
extern const size_t REPORT_MAP_LEN;

size_t keyCount();
const Key& keyAt(size_t i);
// By its name, or an alias (enter/select = ok, return = back, escape = esc, vol_up = volup, ...): any case.
const Key* findKey(const char* name);
const char* groupName(uint8_t g);     // "pad", "nav", ...
// True for a consumer key that is a media/sound/channel/power one (the API's action "media").
bool isMedia(const Key& k);

// The keyboard report: modifiers, then up to 6 keys (more are cut). Returns KEYBOARD_LEN.
size_t packKeyboard(uint8_t modifiers, const uint8_t* keys, size_t nKeys, uint8_t out[KEYBOARD_LEN]);
// The consumer report: the usage little-endian (0 = released). Returns CONSUMER_LEN.
size_t packConsumer(uint16_t usage, uint8_t out[CONSUMER_LEN]);
// A key's "down" report (its own report id and bytes) and the matching "up" (all released). False for an
// unknown page.
bool reportDown(const Key& k, uint8_t* reportId, uint8_t out[KEYBOARD_LEN], size_t* len);
bool reportUp(const Key& k, uint8_t* reportId, uint8_t out[KEYBOARD_LEN], size_t* len);

static const uint8_t MOD_LSHIFT = 0x02;
// One character typed on a US layout: its key and modifiers. False when it cannot be typed.
bool asciiKey(char c, uint8_t* key, uint8_t* modifiers);
// A text command: 1..TEXT_MAX characters, each typeable. Else false and why (a constant string).
bool textOk(const char* s, const char** why);

}  // namespace hid
}  // namespace gw
