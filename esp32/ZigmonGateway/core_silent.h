// ZIGMon ESP32 Gateway - (1.6.3) Silent mode (System settings): every LED the board has stays dark.
//
// Off by default. On: the status RGB LED and the second LED (the led module), the board's link LED
// and the RJ45 jack's LEDs (core_board_hw) are dark, whatever their own settings say. What the user
// asks for on purpose and only for a moment still shows: identify, the LED tests, the pin finder
// and the board button's long-press countdown. Saved in NVS (key "silent"), applied at once.
#pragma once

namespace gw {
namespace silent {

bool on();               // loaded from NVS the first time (also before config::begin())
void set(bool on);       // saves it and re-applies the board's LEDs at once

}  // namespace silent
}  // namespace gw
