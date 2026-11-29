// ZIGMon ESP32 Gateway - health and recovery (firmware 1.3, PROTOCOL.md 16.7): a weekly reboot (off by
// default), a connectivity watchdog (off by default) and safe mode - after three boots in a row that
// crashed early, the gateway starts with the network and the web UI only, no module, and says why.
// health_logic.h has the decisions; NVS namespace zgw_health: "cfg" the settings, "boot" the boot
// record, "wd" the watchdog's streak, "slot" the weekly reboot done last.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

namespace gw {
namespace health {

// Early in setup(), before the modules: counts this boot, decides safe mode.
void begin();
bool safeMode();
// One line for the banner: "the last 3 starts ended in a crash (a panic) within a minute"
const char* safeReason();
const char* lastReset();   // (1.3.0) why the last start ended, in words (System, Gateway)
// Leaves safe mode: the count is cleared and the gateway restarts normally (deferred).
void leaveSafeMode(const char* by);
void loop();

// ---- settings: the config section "recovery", the System page ---------------------------------------------
void schema(JsonObject s);
void get(JsonObject v);
int set(JsonObjectConst in, const char* by, String& err);
// What it is doing now: safe mode, the last reset's reason, the watchdog's wait, the next weekly reboot.
void status(JsonObject out);

}  // namespace health
}  // namespace gw
