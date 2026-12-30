// ZIGMon ESP32 Gateway - (1.14.0) the M5Stack Core2's own parts: its display and touch panel (M5GFX), its power chip
// (an AXP192 or an AXP2101: the speaker's amplifier, the vibration motor, the green LED, the battery). The portable
// part is core2_logic.h. Only in a Core2 build (GW_WITH_SCREEN): elsewhere every call does nothing.
#pragma once

#include <stdint.h>

#include "core2_logic.h"
#include "gw_config.h"
#include "sd_logic.h"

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
// (screen 1.4.0) the panel's Display OFF + Sleep In (true) or Sleep Out (false); the touch panel stays awake. false =
// too soon after the last change (the ILI9342's 120 ms): asked again later
bool panelSleep(bool on);
bool panelAsleep();
void speaker(bool on);               // the NS4168's amplifier
void vibrate(uint16_t ms, uint8_t strength = 70);
// (screen 1.4.0) a haptic pattern (a tap, a hold that fired, an alert) at strength 1..100 (2.5 .. 3.3 V)
void haptic(core2::Haptic h, uint8_t strength);
void led(uint8_t brightness);        // the green LED; 0 = dark
// The battery, read at most every 10 s: mV (0 = none), per cent (-1 = none), charging.
void battery(uint16_t* mv, int* percent, bool* charging);
// (screen 1.4.0) the power chip in full (the Battery page): what it can read, at most every 2 s
void power(core2::Power* out);
// (screen 1.4.0) the power button's last press since asked (PEK_SHORT a click), cleared in the chip; one I2C read
core2::Pek powerKey();
// (screen 1.4.0) the BM8563 RTC: written with the time in UTC (after an NTP sync); begin() set the clock from it
bool rtcWrite(uint32_t utc);
// (screen 1.4.0) the picture turned 180 degrees (or back): M5GFX's rotation from the one it started with, + 2
void flip(bool on);
// (screen 1.5.0) the IMU on the internal I2C (0x68): an MPU6886 or a BMI270, found by begin(); IMU_NONE when none
// answered. imuAccel(): the acceleration in mg (one 6-byte read); false when it did not answer.
sdlogic::Imu imu();
bool imuAccel(int32_t* x, int32_t* y, int32_t* z);
// (screen 1.5.0) the CPU's clock: the screen says whether it is dark and saving (dark()), a task that needs speed holds
// a boost (the audio's play and capture tasks); applied at once (core2::cpuMhzFor). cpuMhz(): what it runs at now.
void cpuDark(bool darkAndSaving);
void cpuBoost(bool on);
uint32_t cpuMhz();
// From loop(): ends a vibration on time, keeps the battery fresh.
void loop();

}  // namespace core2hw
}  // namespace gw
