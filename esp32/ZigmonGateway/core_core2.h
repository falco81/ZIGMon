// ZIGMon ESP32 Gateway - (1.14.0) the M5Stack Core2's own parts: its display and touch panel (M5GFX), its power chip
// (an AXP192 or an AXP2101: the speaker's amplifier, the vibration motor, the green LED, the battery). The portable
// part is core2_logic.h. Only in a Core2 build (GW_WITH_SCREEN): elsewhere every call does nothing.
#pragma once

#include <stdint.h>

#include "core2_logic.h"
#include "gw_config.h"

#if GW_WITH_SCREEN
namespace m5gfx { class M5GFX; }
#endif

namespace gw {
namespace core2hw {

// Once, early in setup(): the display (dark), the touch panel, the power chip found, its ADC on. false = not a Core2
// (no power chip answers): the screen and deck modules then stay idle.
bool begin();
bool ready();
core2::Pmic pmic();

#if GW_WITH_SCREEN
m5gfx::M5GFX& display();
#endif
// Touch: true while a finger is down, its point (y 240..279 = the three buttons under the display).
bool touch(int* x, int* y);
void backlight(uint8_t level);       // 0 = off
void speaker(bool on);               // the NS4168's amplifier
void vibrate(uint16_t ms, uint8_t strength = 70);
void led(uint8_t brightness);        // the green LED; 0 = dark
// The battery, read at most every 10 s: mV (0 = none), per cent (-1 = none), charging.
void battery(uint16_t* mv, int* percent, bool* charging);
// From loop(): ends a vibration on time, keeps the battery fresh.
void loop();

}  // namespace core2hw
}  // namespace gw
