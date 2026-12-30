// ZIGMon Gateway - boot crumbs, the hardware watchdog and rescue mode (boot_logic.h has the decisions).
//
// (Pico) The Pico 2 W has no core dump and its crash handler stops the core for good, USB with it: the port stays
// listed in Windows but never answers. Here each step of setup() and loop() leaves its number in the watchdog's
// scratch registers (they survive a watchdog reset, not a power cycle); the hardware watchdog (8 s) is fed by a
// small task while the main task keeps moving (a heartbeat at each step, 90 s at most for one), so a hung or crashed
// start resets by itself. The next start says where the last one stopped (the console, the log, `boot`, the System
// page); after two in a row stopped at the same stage, the next starts skip it and what needs it: rescue mode, the
// USB console alive (`status`, `log`, `wifi`, `password`, `pair`, `boot`). `boot normal` (or a power cycle) leaves it.
// On the other boards the stages are only noted (no watchdog, nothing kept across a reset).
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "boot_logic.h"

namespace gw {
namespace bootcrumb {

// The very first call of setup(): reads what the last start left, decides, arms the watchdog. No Serial, no log yet.
void begin();
// A step begins (one store and a heartbeat); setup stages are also printed on the console once it is up.
void stage(uint8_t s);
// The stage is skipped in this start (rescue mode).
bool skipped(uint8_t s);
bool rescue();
// Once the log is up: says where the last start stopped and what is skipped (the console and the log).
void report();
// setup() ended: printed with the time it took; loop() feeds the heartbeat with stage().
void setupDone();
// From loop(): once the start has run a minute, the count of stops in a row is cleared.
void loop();
// `boot` on the console; `boot normal` leaves rescue mode (restarts).
void command(int argc, char** argv, Print& out);
// For the System page and `status json`.
void toJson(JsonObject o);
// One line for `status`, "" when there is nothing to say.
const char* summary();

}  // namespace bootcrumb
}  // namespace gw
