// ZIGMon Gateway - a display's backlight and its pages by themselves, the same on the Raspberry Pi's Pirate Audio HAT
// (mod_pirateaudio.cpp) and the M5Stack Core2 (mod_screen.cpp 1.4.0): the level in use, the night's level between two
// hours, the dimmed level once untouched a while, off in silent mode, full while identifying; the next page by itself;
// (Core2) the power button's short press, the 0..255 for M5GFX, the touch on a picture turned 180 degrees.
// Portable, host-tested (esp32/tests/test_core2.cpp).
#pragma once
#include <stdint.h>

namespace gw {
namespace backlight {

constexpr uint32_t SHOW_MS = 15000;     // at night and in silent mode a touch / a press shows it this long
constexpr uint32_t PREVIEW_MS = 10000;  // a level the web page's slider tries holds this long untouched

struct Set {
  uint8_t brightness;    // % in use (1..100)
  uint8_t dimLevel;      // % once dimmed (0 = dark: the first touch only wakes it)
  uint8_t nightLevel;    // % at night (0 = dark at night)
  uint16_t darkS;        // untouched this long: dimmed (0 = never)
  int8_t nightFrom, nightTo;   // hours, local (equal = no night)
  bool offSilent;        // off while silent mode is on
};

// the night between from and to (across midnight too; equal = never; hour < 0 = the clock not set)
inline bool nightNow(int hour, int from, int to) {
  if (from == to || hour < 0) return false;
  return from < to ? (hour >= from && hour < to) : (hour >= from || hour < to);
}

struct Out {
  int level;     // 0..100 %
  bool idle;     // the "Dim after" time untouched has passed, or put to sleep (the display sleeps: a screen lock engages)
};
// forcedDark: (Core2) put to sleep by the power button until the next touch or press
inline Out level(const Set& s, int hour, uint32_t untouchedMs, bool silent, bool identify, bool forcedDark = false) {
  Out o;
  int l = s.brightness;
  if (nightNow(hour, s.nightFrom, s.nightTo) && untouchedMs > SHOW_MS) l = s.nightLevel;
  o.idle = s.darkS && untouchedMs > (uint32_t)s.darkS * 1000u;
  if (o.idle && s.dimLevel < l) l = s.dimLevel;
  if (s.offSilent && silent && untouchedMs > SHOW_MS) l = 0;
  if (forcedDark) { l = 0; o.idle = true; }
  if (identify) { l = 100; o.idle = false; }
  o.level = l;
  return o;
}

// the next page by itself: every rotateS seconds untouched (0 = never), while lit
inline bool advanceDue(uint8_t rotateS, bool lit, uint32_t untouchedMs, uint32_t sinceAdvanceMs) {
  uint32_t p = (uint32_t)rotateS * 1000u;
  return rotateS && lit && untouchedMs > p && sinceAdvanceMs > p;
}
// "rotate_s": 0, or 5 to 60
inline bool validRotateS(long n) { return n == 0 || (n >= 5 && n <= 60); }

// (Core2) M5GFX's setBrightness 0..255 sets the backlight's supply voltage (AXP192 DCDC3 / AXP2101 BLDO1), which
// lights the LEDs from their threshold up: the per cent goes straight on; 1 % is never 0 (0 = off)
inline uint8_t core2Duty(int pct) {
  if (pct <= 0) return 0;
  if (pct >= 100) return 255;
  int d = (pct * 255 + 50) / 100;
  return (uint8_t)(d < 1 ? 1 : d);
}

// (Core2) the picture turned 180 degrees (M5GFX rotation 3): the touch panel's raw point onto the picture; the three
// buttons under the display (y h..h+39) mirrored left to right too, so the one on the viewer's left stays "previous"
inline void touchMap(bool flip, int w, int h, int* x, int* y) {
  if (!flip) return;
  *x = w - 1 - *x;
  if (*y < h) *y = h - 1 - *y;
}

// (Core2) the power button's short press: lit -> dark (as the sleep: a screen lock engages); dark -> awake. A touch
// wakes it too. Its long press stays the power chip's own (6 s: power off).
enum KeyAct : uint8_t { K_NONE = 0, K_SLEEP, K_WAKE };
struct PowerKey {
  bool forced = false;   // dark by the button until a touch or a press
  KeyAct press(bool enabled, bool darkNow) {
    if (!enabled) return K_NONE;
    if (forced || darkNow) { forced = false; return K_WAKE; }
    forced = true;
    return K_SLEEP;
  }
  void touched() { forced = false; }
};

}  // namespace backlight
}  // namespace gw
