// ZIGMon ESP32 Gateway - several Wi-Fi networks (firmware 1.3, PROTOCOL.md 16.6).
//
// The network of the Wi-Fi page (`wifi set`) is network 1, with its address settings (DHCP or static, DNS).
// Up to four more are fallbacks (always DHCP), each with a priority. wifimulti_logic.h decides which to
// join; core_net.cpp asks choose() before every join and calls tick() from its loop. With no fallback set,
// nothing changes from before. The passwords are write-only: never logged, shown as "set (..xy)" only.
// NVS namespace zgw_wifi: "mp" network 1's priority, "s2".."s5" / "p2".."p5" / "r2".."r5" the fallbacks'
// SSIDs, passwords and priorities, "sb" switch back, "sbm" its period in minutes.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

namespace gw {
namespace wifimulti {

void begin();
bool active();                      // at least one fallback is set
// The network to join now. *main: it is network 1 (its static address and DNS apply; a fallback takes DHCP).
// False when there is none to join.
bool choose(const char** ssid, const char** pass, bool* main);
// From net::loop(): true when the gateway should join again now (another network chosen).
bool tick(bool connected);
// The SSID joined (for the status), the index chosen (0 = network 1).
int current();

// ---- settings: the config section "wifinets" (GET/POST /zigmon/v1/config), the Wi-Fi page ----------------
void schema(JsonObject s);           // {"settings":[FIELD...]}
void get(JsonObject v);              // secrets masked
int set(JsonObjectConst in, const char* by, String& err);   // 0 or a status
// The Wi-Fi page: every network with its state (joined, failing, retry in, seen at RSSI).
void status(JsonObject out);

}  // namespace wifimulti
}  // namespace gw
