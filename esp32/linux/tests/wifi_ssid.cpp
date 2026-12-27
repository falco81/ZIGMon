// (Pi, 1.15.0, the third bug hunt) WiFi.SSID() kept: Pirate Audio's screen asks every second from the main loop, and
// each look was a fork of `iw dev wlan0 link`. Many looks in a row run iw once.
#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "core_log.h"
#include "linux_platform.h"
static int g_iw = 0;
uint64_t gwLinuxMemAvailable() { return 0; }
const char* gwLinuxKernel() { return "test"; }
void gwLinuxMac(uint8_t mac[6]) { for (int i = 0; i < 6; i++) mac[i] = (uint8_t)i; }
void gwLinuxRestart() { std::abort(); }
const char* gwLinuxIface() { return "wlan9"; }
std::string gwLinuxRun(const std::vector<std::string>& a, int* rc, int) {
  if (rc) *rc = 0;
  if (!a.empty() && a[0] == "iw") { g_iw++; return "Connected to 02:00:00:00:00:01 (on wlan9)\n\tSSID: TestNet\n\tfreq: 2412\n"; }
  return "";
}
std::string gwLinuxRunIn(const std::vector<std::string>& a, const char*, int* rc, int t) { return gwLinuxRun(a, rc, t); }
bool gwLinuxHelper(const char*, ArduinoJson::JsonObjectConst, bool*, char* why, size_t cap, int, ArduinoJson::JsonDocument*) {
  snprintf(why, cap, "no helper here");
  return false;
}
namespace gw { namespace log { void write(Level, const char*, const char*, ...) {} } }
int main() {
  setenv("ZGW_FAKE_WIRELESS", "1", 1);
  String s;
  for (int i = 0; i < 200; i++) s = WiFi.SSID();
  printf("SSID %s, iw ran %d time(s) for 200 looks\n", s.c_str(), g_iw);
  return (s == "TestNet" && g_iw == 1) ? 0 : 1;
}
