// ZIGMon ESP32 Gateway - system basics: the gateway lock, clocks, identity, deferred actions.
#pragma once

#include <Arduino.h>

namespace gw {

// ---- The gateway lock --------------------------------------------------------------------
// One recursive mutex guards all shared state (config, modules' state, sessions, events).
// It is held by the HTTPS handlers while they build a response (never while sending), by
// the CLI while a command runs and by the BLE task only while it updates state (never during
// radio work). Keep holds short.
void lockInit();
class Guard {
 public:
  Guard();
  ~Guard();

 private:
  Guard(const Guard&);
  Guard& operator=(const Guard&);
};
// (Pi, 1.15.0) Lets the lock go while this thread waits on another program (bluetoothctl, the root helper,
// timedatectl), then takes it again as often as it held it: a System page or an Audio page must not stall every
// plug and light behind a program that takes seconds. gwLinuxRun/gwLinuxHelper use it; whoever calls them keeps no
// pointer into shared state across the call. On an ESP it does nothing (nothing there waits on a program).
class Unguard {
 public:
  Unguard();
  ~Unguard();

 private:
  int n_;
  Unguard(const Unguard&);
  Unguard& operator=(const Unguard&);
};
int lockDepth();   // (Pi) how often this thread holds the lock now; 0 on an ESP

// ---- Clocks ----------------------------------------------------------------------------------
uint32_t monoS();            // seconds since boot + 1 (never 0); for timeouts and sessions
uint32_t nowUnix();          // wall clock, Unix s (may be "not set")
bool clockSet();             // nowUnix() >= GW_CLOCK_VALID_FROM
void setClock(uint32_t t, const char* source);  // settimeofday + log

// ---- Identity ----------------------------------------------------------------------------
const char* gatewayId();     // 12 lowercase hex of the Wi-Fi STA MAC
const char* macTail();       // last 6 of it
const char* chipModel();     // "esp32s3" | "esp32c3" | "esp32" | CONFIG_IDF_TARGET
const char* bootId();        // 8 hex, random per boot

// ---- Deferred actions (run from loop(), after the HTTP answer is out) ------------------------
enum class Deferred : uint8_t { None, Reboot, FactoryReset, WifiApply, MdnsRestart, RedirectApply };
void defer(Deferred what, uint32_t delayMs);
void runDeferred();          // called from loop()

}  // namespace gw
