// ZIGMon ESP32 Gateway - the board button's presses (1.3.0): a debounced state machine, portable and
// unit-tested in esp32/tests/test_main.cpp. mod_button.cpp samples the pin every few ms and feeds it.
//
//   single / double / triple   1-3 short presses, each released within LONG_MS, the next one within
//                              GAP_MS of the last release; said once the gap has passed
//   long_press                 held LONG_MS (0.8 s) or longer, released before REBOOT_MS
//   hold 10 s / hold 20 s      the stages a long hold passes (the reboot and the factory reset zones);
//                              the action is taken on release, so holding on to 20 s never reboots first
#pragma once

#include <stdint.h>

namespace gw {
namespace button {

static const uint32_t DEBOUNCE_MS = 30;
static const uint32_t GAP_MS = 400;
static const uint32_t LONG_MS = 800;
static const uint32_t REBOOT_MS = 10000;
static const uint32_t FACTORY_MS = 20000;

enum Press : uint8_t { P_NONE = 0, P_SINGLE, P_DOUBLE, P_TRIPLE, P_LONG, P_HOLD_REBOOT, P_HOLD_FACTORY };
const char* pressName(uint8_t p);   // "press", "double_press", "triple_press", "long_press", "hold_10s", "hold_20s"

// While it is held: 0 not held (or short), 1 long, 2 the reboot zone (10-20 s), 3 the factory zone (20 s+).
enum Stage : uint8_t { S_NONE = 0, S_LONG, S_REBOOT, S_FACTORY };

class Detector {
 public:
  // pressed: the debounced-or-not raw level (true = held down). Returns a press once it is complete.
  uint8_t feed(uint32_t nowMs, bool pressed);
  uint8_t stage(uint32_t nowMs) const;   // while held
  uint32_t heldMs(uint32_t nowMs) const;
  bool down() const { return down_; }
  // Seconds until the next zone while held in the reboot zone (the LED's countdown), else 0.
  uint8_t countdown(uint32_t nowMs) const;

 private:
  bool raw_ = false, down_ = false;
  uint32_t rawSince_ = 0, downAt_ = 0, upAt_ = 0;
  uint8_t clicks_ = 0;
};

}  // namespace button
}  // namespace gw
