// ZIGMon ESP32 Gateway - health and recovery (firmware 1.3, core_health.cpp). Portable, unit-tested
// in esp32/tests/test_generic.cpp: the safe-mode boot count, the weekly reboot and the connectivity
// watchdog.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace health {

// ---- safe mode -----------------------------------------------------------------------------------------
// A boot is "early crashed" when the one before it ended by a crash (a panic, a watchdog, a brown-out)
// before it had run STABLE_S. After SAFE_AFTER of them in a row the gateway starts in safe mode: the
// network and the web UI only, no module. A boot that runs STABLE_S clears the count; so does a reboot
// that was asked for (or a power cycle).
static const uint32_t STABLE_S = 60;
static const uint8_t SAFE_AFTER = 3;

enum ResetKind : uint8_t { RK_POWER = 0, RK_SOFTWARE, RK_CRASH, RK_OTHER };

struct BootRecord {      // kept in NVS
  uint8_t early;         // early crashes in a row
  bool running;          // set at boot, cleared once stable: still set at the next boot = it ended early
};

// The record for this boot from the last one's and how the last one ended; *safe: start in safe mode.
BootRecord onBoot(BootRecord last, uint8_t resetKind, bool* safe);
// What is stored once the boot has run STABLE_S.
BootRecord onStable(BootRecord cur);

// ---- the weekly reboot -----------------------------------------------------------------------------------
// days: bit 0 = Sunday ... bit 6 = Saturday (tm_wday); minute: 0-1439 local. Due when the local time is at
// that minute on one of the days, the clock is set, the gateway has run more than an hour, and it has not
// rebooted for this slot already (lastSlot: the slot it rebooted for, as days since 1970 * 1440 + minute).
struct Weekly {
  bool on;
  uint8_t days;
  uint16_t minute;
};
bool weeklyDue(const Weekly& w, bool clockSet, int wday, int minuteOfDay, uint32_t dayNumber, uint32_t uptimeS,
               uint32_t lastSlot, uint32_t* slot);

// ---- the connectivity watchdog -----------------------------------------------------------------------------
// Off by default. Reboots when the network (no address on Wi-Fi or Ethernet) or ZIGMon (paired, and no
// signed request) has been missing for `minutes`. After a watchdog reboot that did not help, the wait
// doubles (up to 24 h), so a ZIGMon that is down for days does not make the gateway reboot all day.
enum WatchWhat : uint8_t { W_OFF = 0, W_NETWORK, W_ZIGMON };
const char* watchName(uint8_t w);   // "off" | "network" | "zigmon"
int parseWatch(const char* s);

struct Watchdog {
  uint8_t what;
  uint16_t minutes;      // 5-1440
};
// The wait in seconds after `streak` watchdog reboots in a row (0: minutes * 60).
uint32_t watchWaitS(const Watchdog& w, uint8_t streak);
// missingS: how long it has been missing (0 = it is there). True: reboot now.
bool watchDue(const Watchdog& w, uint32_t missingS, uint8_t streak);

}  // namespace health
}  // namespace gw
