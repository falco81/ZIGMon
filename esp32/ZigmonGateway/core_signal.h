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

}  // namespace signal
}  // namespace gw
