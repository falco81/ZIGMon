// ZIGMon ESP32 Gateway - (1.6.4) Silent mode, the rules (pure: the host tests build it).
//
// Mode: off, always, or a daily time window (e.g. 22:00-07:00, across midnight). A window needs the
// clock: until it is set the LEDs stay as they are set. "Keep" lists what stays lit while silent:
// the status LEDs, the link LED, the RJ45 jack's LEDs, and the short signals asked for on purpose
// (identify, the LED tests). The board button's long-press countdown always shows (a factory reset).
#pragma once

#include <stdint.h>
#include <string.h>

namespace gw {
namespace silent {

enum Mode : uint8_t { M_OFF = 0, M_ALWAYS = 1, M_WINDOW = 2, N_MODES };
enum KeepBit : uint8_t { K_STATUS = 1, K_LINK = 2, K_RJ45 = 4, K_BRIEF = 8, K_ALL = 15 };

struct Settings {
  uint8_t mode = M_OFF;
  uint8_t keep = K_BRIEF;      // identify and the tests still show; every LED dark
  uint16_t from = 22 * 60;     // minutes of the day
  uint16_t to = 7 * 60;
};

inline const char* modeName(uint8_t m) {
  return m == M_ALWAYS ? "always" : m == M_WINDOW ? "window" : "off";
}
inline bool parseMode(const char* s, uint8_t* out) {
  if (!s) return false;
  for (uint8_t m = 0; m < N_MODES; m++)
    if (strcmp(s, modeName(m)) == 0) { *out = m; return true; }
  return false;
}

// "HH:MM" (00:00-23:59) to minutes; false when it is not that.
inline bool parseHm(const char* s, uint16_t* out) {
  if (!s || strlen(s) != 5 || s[2] != ':') return false;
  for (int i : {0, 1, 3, 4})
    if (s[i] < '0' || s[i] > '9') return false;
  int h = (s[0] - '0') * 10 + (s[1] - '0'), m = (s[3] - '0') * 10 + (s[4] - '0');
  if (h > 23 || m > 59) return false;
  *out = (uint16_t)(h * 60 + m);
  return true;
}
inline void formatHm(uint16_t mins, char out[6]) {
  mins %= 1440;
  out[0] = (char)('0' + mins / 600);
  out[1] = (char)('0' + (mins / 60) % 10);
  out[2] = ':';
  out[3] = (char)('0' + (mins % 60) / 10);
  out[4] = (char)('0' + mins % 10);
  out[5] = 0;
}

// [from, to): across midnight when from > to; the whole day when they are equal.
inline bool inWindow(uint16_t from, uint16_t to, int minuteOfDay) {
  if (from == to) return true;
  if (from < to) return minuteOfDay >= from && minuteOfDay < to;
  return minuteOfDay >= from || minuteOfDay < to;
}

// Silent right now?
inline bool activeAt(const Settings& s, bool clockSet, int minuteOfDay) {
  if (s.mode == M_ALWAYS) return true;
  if (s.mode == M_WINDOW) return clockSet && inWindow(s.from, s.to, minuteOfDay);
  return false;
}

// Is this LED (a KeepBit) dark now?
inline bool darkAt(const Settings& s, bool active, uint8_t bit) { return active && !(s.keep & bit); }

// A valid record (from NVS or a request).
inline bool valid(const Settings& s) { return s.mode < N_MODES && s.keep <= K_ALL && s.from < 1440 && s.to < 1440; }

}  // namespace silent
}  // namespace gw
