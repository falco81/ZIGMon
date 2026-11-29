// ZIGMon ESP32 Gateway - the BLE HID remote's reports (see hid_report.h). Portable.
#include "hid_report.h"

#include <string.h>

namespace gw {
namespace hid {

// clang-format off
const uint8_t REPORT_MAP[] = {
  // ---- report 1: a keyboard, the boot keyboard's layout ----
  0x05, 0x01,        // Usage Page (Generic Desktop)
  0x09, 0x06,        // Usage (Keyboard)
  0xA1, 0x01,        // Collection (Application)
  0x85, REPORT_KEYBOARD,  //   Report ID (1)
  0x05, 0x07,        //   Usage Page (Keyboard/Keypad)
  0x19, 0xE0,        //   Usage Minimum (Left Control)
  0x29, 0xE7,        //   Usage Maximum (Right GUI)
  0x15, 0x00,        //   Logical Minimum (0)
  0x25, 0x01,        //   Logical Maximum (1)
  0x75, 0x01,        //   Report Size (1)
  0x95, 0x08,        //   Report Count (8)
  0x81, 0x02,        //   Input (Data, Variable, Absolute): the modifiers
  0x95, 0x01,        //   Report Count (1)
  0x75, 0x08,        //   Report Size (8)
  0x81, 0x01,        //   Input (Constant): reserved
  0x95, 0x05,        //   Report Count (5)
  0x75, 0x01,        //   Report Size (1)
  0x05, 0x08,        //   Usage Page (LEDs)
  0x19, 0x01,        //   Usage Minimum (Num Lock)
  0x29, 0x05,        //   Usage Maximum (Kana)
  0x91, 0x02,        //   Output (Data, Variable, Absolute): the LEDs
  0x95, 0x01,        //   Report Count (1)
  0x75, 0x03,        //   Report Size (3)
  0x91, 0x01,        //   Output (Constant): padding
  0x95, 0x06,        //   Report Count (6)
  0x75, 0x08,        //   Report Size (8)
  0x15, 0x00,        //   Logical Minimum (0)
  0x25, 0x65,        //   Logical Maximum (101)
  0x05, 0x07,        //   Usage Page (Keyboard/Keypad)
  0x19, 0x00,        //   Usage Minimum (0)
  0x29, 0x65,        //   Usage Maximum (101)
  0x81, 0x00,        //   Input (Data, Array): the keys
  0xC0,              // End Collection
  // ---- report 2: consumer control ----
  0x05, 0x0C,        // Usage Page (Consumer)
  0x09, 0x01,        // Usage (Consumer Control)
  0xA1, 0x01,        // Collection (Application)
  0x85, REPORT_CONSUMER,  //   Report ID (2)
  0x15, 0x00,        //   Logical Minimum (0)
  0x26, 0xFF, 0x03,  //   Logical Maximum (1023)
  0x19, 0x00,        //   Usage Minimum (0)
  0x2A, 0xFF, 0x03,  //   Usage Maximum (1023)
  0x75, 0x10,        //   Report Size (16)
  0x95, 0x01,        //   Report Count (1)
  0x81, 0x00,        //   Input (Data, Array, Absolute)
  0xC0,              // End Collection
};
// clang-format on
const size_t REPORT_MAP_LEN = sizeof REPORT_MAP;

namespace {

const Key KEYS[] = {
    // the pad
    {"up", P_KEYBOARD, 0x52, G_PAD, "Up"},
    {"down", P_KEYBOARD, 0x51, G_PAD, "Down"},
    {"left", P_KEYBOARD, 0x50, G_PAD, "Left"},
    {"right", P_KEYBOARD, 0x4F, G_PAD, "Right"},
    {"ok", P_KEYBOARD, 0x28, G_PAD, "OK / Enter"},
    // navigation
    {"back", P_CONSUMER, 0x224, G_NAV, "Back (AC Back)"},
    {"home", P_CONSUMER, 0x223, G_NAV, "Home (AC Home)"},
    {"menu", P_CONSUMER, 0x040, G_NAV, "Menu"},
    {"esc", P_KEYBOARD, 0x29, G_NAV, "Escape"},
    {"context", P_KEYBOARD, 0x65, G_NAV, "Context menu (Application key)"},
    {"search", P_CONSUMER, 0x221, G_NAV, "Search"},
    {"info", P_CONSUMER, 0x060, G_NAV, "Info (Data on Screen)"},
    {"guide", P_CONSUMER, 0x08D, G_NAV, "Guide"},
    {"pageup", P_KEYBOARD, 0x4B, G_NAV, "Page up"},
    {"pagedown", P_KEYBOARD, 0x4E, G_NAV, "Page down"},
    // sound
    {"volup", P_CONSUMER, 0x0E9, G_SOUND, "Volume up"},
    {"voldown", P_CONSUMER, 0x0EA, G_SOUND, "Volume down"},
    {"mute", P_CONSUMER, 0x0E2, G_SOUND, "Mute"},
    // playback
    {"playpause", P_CONSUMER, 0x0CD, G_MEDIA, "Play / Pause"},
    {"play", P_CONSUMER, 0x0B0, G_MEDIA, "Play"},
    {"pause", P_CONSUMER, 0x0B1, G_MEDIA, "Pause"},
    {"stop", P_CONSUMER, 0x0B7, G_MEDIA, "Stop"},
    {"next", P_CONSUMER, 0x0B5, G_MEDIA, "Next (Scan Next Track)"},
    {"prev", P_CONSUMER, 0x0B6, G_MEDIA, "Previous (Scan Previous Track)"},
    {"ff", P_CONSUMER, 0x0B3, G_MEDIA, "Fast forward"},
    {"rewind", P_CONSUMER, 0x0B4, G_MEDIA, "Rewind"},
    {"record", P_CONSUMER, 0x0B2, G_MEDIA, "Record"},
    // channels
    {"chup", P_CONSUMER, 0x09C, G_CHANNEL, "Channel up"},
    {"chdown", P_CONSUMER, 0x09D, G_CHANNEL, "Channel down"},
    // power (if the host maps it)
    {"power", P_CONSUMER, 0x030, G_POWER, "Power"},
    {"sleep", P_CONSUMER, 0x032, G_POWER, "Sleep"},
    // the digits (the keyboard's top row)
    {"1", P_KEYBOARD, 0x1E, G_NUMBER, "1"},
    {"2", P_KEYBOARD, 0x1F, G_NUMBER, "2"},
    {"3", P_KEYBOARD, 0x20, G_NUMBER, "3"},
    {"4", P_KEYBOARD, 0x21, G_NUMBER, "4"},
    {"5", P_KEYBOARD, 0x22, G_NUMBER, "5"},
    {"6", P_KEYBOARD, 0x23, G_NUMBER, "6"},
    {"7", P_KEYBOARD, 0x24, G_NUMBER, "7"},
    {"8", P_KEYBOARD, 0x25, G_NUMBER, "8"},
    {"9", P_KEYBOARD, 0x26, G_NUMBER, "9"},
    {"0", P_KEYBOARD, 0x27, G_NUMBER, "0"},
    // editing (for text fields)
    {"backspace", P_KEYBOARD, 0x2A, G_EDIT, "Backspace"},
    {"delete", P_KEYBOARD, 0x4C, G_EDIT, "Delete"},
    {"tab", P_KEYBOARD, 0x2B, G_EDIT, "Tab"},
    {"space", P_KEYBOARD, 0x2C, G_EDIT, "Space"},
    // function keys
    {"f1", P_KEYBOARD, 0x3A, G_FUNCTION, "F1"},
    {"f2", P_KEYBOARD, 0x3B, G_FUNCTION, "F2"},
    {"f3", P_KEYBOARD, 0x3C, G_FUNCTION, "F3"},
    {"f4", P_KEYBOARD, 0x3D, G_FUNCTION, "F4"},
    {"f5", P_KEYBOARD, 0x3E, G_FUNCTION, "F5"},
    {"f6", P_KEYBOARD, 0x3F, G_FUNCTION, "F6"},
    {"f7", P_KEYBOARD, 0x40, G_FUNCTION, "F7"},
    {"f8", P_KEYBOARD, 0x41, G_FUNCTION, "F8"},
    {"f9", P_KEYBOARD, 0x42, G_FUNCTION, "F9"},
    {"f10", P_KEYBOARD, 0x43, G_FUNCTION, "F10"},
    {"f11", P_KEYBOARD, 0x44, G_FUNCTION, "F11"},
    {"f12", P_KEYBOARD, 0x45, G_FUNCTION, "F12"},
};
const size_t N_KEYS = sizeof KEYS / sizeof KEYS[0];

struct Alias {
  const char* alias;
  const char* name;
};
const Alias ALIASES[] = {
    {"enter", "ok"},       {"select", "ok"},      {"return", "back"},   {"escape", "esc"},
    {"vol_up", "volup"},   {"vol_down", "voldown"}, {"volume_up", "volup"}, {"volume_down", "voldown"},
    {"play_pause", "playpause"}, {"previous", "prev"}, {"fast_forward", "ff"}, {"rew", "rewind"},
    {"ch_up", "chup"},     {"ch_down", "chdown"}, {"channel_up", "chup"}, {"channel_down", "chdown"},
    {"page_up", "pageup"}, {"page_down", "pagedown"}, {"apps", "context"}, {"rec", "record"},
};

const char* const GROUPS[N_GROUPS] = {"pad", "nav", "sound", "media", "channel", "power", "number", "edit", "function"};

bool same(const char* a, const char* b) {
  for (; *a && *b; a++, b++) {
    char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
    if (x != *b) return false;
  }
  return *a == 0 && *b == 0;
}

}  // namespace

size_t keyCount() { return N_KEYS; }
const Key& keyAt(size_t i) { return KEYS[i < N_KEYS ? i : 0]; }

const Key* findKey(const char* name) {
  if (!name || !*name) return nullptr;
  for (const Key& k : KEYS)
    if (same(name, k.name)) return &k;
  for (const Alias& a : ALIASES)
    if (same(name, a.alias)) return findKey(a.name);
  return nullptr;
}

const char* groupName(uint8_t g) { return g < N_GROUPS ? GROUPS[g] : "other"; }

bool isMedia(const Key& k) {
  return k.page == P_CONSUMER && (k.group == G_SOUND || k.group == G_MEDIA || k.group == G_CHANNEL || k.group == G_POWER);
}

size_t packKeyboard(uint8_t modifiers, const uint8_t* keys, size_t nKeys, uint8_t out[KEYBOARD_LEN]) {
  memset(out, 0, KEYBOARD_LEN);
  out[0] = modifiers;
  for (size_t i = 0; i < nKeys && i < 6; i++) out[2 + i] = keys[i];
  return KEYBOARD_LEN;
}

size_t packConsumer(uint16_t usage, uint8_t out[CONSUMER_LEN]) {
  out[0] = (uint8_t)(usage & 0xFF);
  out[1] = (uint8_t)(usage >> 8);
  return CONSUMER_LEN;
}

bool reportDown(const Key& k, uint8_t* reportId, uint8_t out[KEYBOARD_LEN], size_t* len) {
  if (k.page == P_KEYBOARD) {
    uint8_t code = (uint8_t)k.usage;
    *reportId = REPORT_KEYBOARD;
    *len = packKeyboard(0, &code, 1, out);
    return true;
  }
  if (k.page == P_CONSUMER) {
    *reportId = REPORT_CONSUMER;
    *len = packConsumer(k.usage, out);
    return true;
  }
  return false;
}

bool reportUp(const Key& k, uint8_t* reportId, uint8_t out[KEYBOARD_LEN], size_t* len) {
  if (k.page == P_KEYBOARD) {
    *reportId = REPORT_KEYBOARD;
    *len = packKeyboard(0, nullptr, 0, out);
    return true;
  }
  if (k.page == P_CONSUMER) {
    *reportId = REPORT_CONSUMER;
    *len = packConsumer(0, out);
    return true;
  }
  return false;
}

bool asciiKey(char c, uint8_t* key, uint8_t* mod) {
  *mod = 0;
  if (c >= 'a' && c <= 'z') { *key = (uint8_t)(0x04 + (c - 'a')); return true; }
  if (c >= 'A' && c <= 'Z') { *key = (uint8_t)(0x04 + (c - 'A')); *mod = MOD_LSHIFT; return true; }
  if (c >= '1' && c <= '9') { *key = (uint8_t)(0x1E + (c - '1')); return true; }
  if (c == '0') { *key = 0x27; return true; }
  // the US layout's other keys: unshifted, then shifted
  static const char plain[] = " -=[]\\;'`,./\n\t";
  static const uint8_t plainKey[] = {0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x28, 0x2B};
  for (size_t i = 0; i < sizeof plainKey; i++)
    if (c == plain[i]) { *key = plainKey[i]; return true; }
  static const char shifted[] = "!@#$%^&*()_+{}|:\"~<>?";
  static const uint8_t shiftedKey[] = {0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2D,
                                       0x2E, 0x2F, 0x30, 0x31, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38};
  for (size_t i = 0; i < sizeof shiftedKey; i++)
    if (c == shifted[i]) { *key = shiftedKey[i]; *mod = MOD_LSHIFT; return true; }
  return false;
}

bool textOk(const char* s, const char** why) {
  size_t n = s ? strlen(s) : 0;
  if (!n) { *why = "text: 1 to 200 characters"; return false; }
  if (n > TEXT_MAX) { *why = "text: at most 200 characters"; return false; }
  uint8_t k, m;
  for (size_t i = 0; i < n; i++)
    if (!asciiKey(s[i], &k, &m)) {
      *why = "text: ASCII letters, digits, space and punctuation only (typed on a US keyboard layout)";
      return false;
    }
  return true;
}

}  // namespace hid
}  // namespace gw
