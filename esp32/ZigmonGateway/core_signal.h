// ZIGMon ESP32 Gateway - gateway-level signals: identify, and what the status LED shows.
//
// The core does not know which module (if any) can show a signal. A module that can (the
// Status LED, mod_led.cpp) registers an identify handler; the core reports a few facts that
// the LED's status mode shows (ZIGMon talking to it, a failed job, HTTPS up).
#pragma once

#include <Arduino.h>

namespace gw {
namespace signal {

// ---- identify: POST /zigmon/v1/identify, the CLI `identify [s]`, the web UI ------------------
// seconds is 1-120 (checked by the caller). Return false with err if it cannot (no LED pin).
typedef bool (*IdentifyFn)(uint32_t seconds, String& err);
typedef bool (*AvailableFn)();
void setIdentify(IdentifyFn run, AvailableFn available);
bool identifyAvailable();   // hello's "identify"
// Logs who asked. False with err when nobody can identify or the handler refused.
bool identify(uint32_t seconds, const char* by, String& err);

// ---- facts for the status LED -------------------------------------------------------------------
void zigmonContact();          // a signed ZIGMon request was accepted
uint32_t zigmonAgoS();         // 0xFFFFFFFF if never since boot
void jobFailed();              // jobs::finish(.., false, ..)
uint32_t jobFailAgoMs();       // 0xFFFFFFFF if never since boot
void setHttpsUp(bool up);
bool httpsUp();

// ---- (1.3.0) the board button (mod_button) and the LED (mod_led) ------------------------------------
// The button's "toggle the status LED" action: the LED module registers what that means on this board
// (its status LED's mode off <-> status). False when no LED module runs.
typedef bool (*ToggleFn)();
void setLedToggle(ToggleFn fn);
bool ledToggle();
// While the button is held long: 0 nothing, 2 the reboot zone, 3 the factory reset zone (button_logic.h
// Stage), with the seconds left to the next zone; the LED shows it over everything else.
void setHold(uint8_t stage, uint8_t secondsLeft);
uint8_t holdStage();
uint8_t holdLeft();

}  // namespace signal
}  // namespace gw
