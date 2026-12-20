// ZIGMon ESP32 Gateway - Silent mode (System page; silent_logic.h has the rules).
//
// (1.6.3) Off by default; on, every LED of the board is dark whatever its own settings say.
// (1.6.4) Customisable: always, or a daily time window (22:00-07:00); and what stays lit while
// silent - the status LEDs, the link LED, the RJ45 jack's LEDs, identify and the LED tests. The
// board button's long-press countdown always shows. Saved in NVS, applied at once.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "silent_logic.h"

namespace gw {
namespace silent {

Settings settings();     // loaded from NVS the first time (also before config::begin())
bool on();               // silent right now (the mode, the window and the clock)
bool dark(uint8_t bit);  // this LED (KeepBit) is dark right now
bool brief();            // identify and the LED tests still show while silent
void tick();             // the board's loop(): a window starting or ending re-writes the LEDs

// The record for the web page and ZIGMon: mode, from, to ("HH:MM"), keep_*, active, clock_set.
void toJson(JsonObject o);
// From a request: any of mode, from, to, keep_status, keep_link, keep_rj45, keep_brief (and the
// 1.6.3 "silent": true/false = always/off). 0 or 400 with err ("<key>: why"). Saves and applies.
int setJson(JsonObjectConst in, const char* source, String& err);
void set(bool on);       // (1.6.3) always / off, the rest kept

}  // namespace silent
}  // namespace gw
