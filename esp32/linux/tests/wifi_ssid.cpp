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
static const char* g_net = "TestNet";
uint64_t gwLinuxMemAvailable() { return 0; }
const char* gwLinuxKernel() { return "test"; }
void gwLinuxMac(uint8_t mac[6]) { for (int i = 0; i < 6; i++) mac[i] = (uint8_t)i; }
void gwLinuxRestart() { std::abort(); }
const char* gwLinuxIface() { return "wlan9"; }
std::string gwLinuxRun(const std::vector<std::string>& a, int* rc, int) {
  if (rc) *rc = 0;
  if (!a.empty() && a[0] == "iw") {
    g_iw++;
    if (!*g_net) return "Not connected.\n";
    return std::string("Connected to 02:00:00:00:00:01 (on wlan9)\n\tSSID: ") + g_net + "\n\tfreq: 2412\n";
  }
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
  if (!(s == "TestNet" && g_iw == 1)) return 1;
  // (the fourth bug hunt) another network with the same address (a static IP, a mesh): disconnect or begin forgets the
  // kept name at once
  g_net = "OtherNet";
  WiFi.disconnect(false, false, 0);
  s = WiFi.SSID();
  printf("after a disconnect: %s\n", s.c_str());
  if (s != "OtherNet") return 1;
  g_net = "ThirdNet";
  WiFi.begin("ThirdNet", nullptr, 0, nullptr, false);
  s = WiFi.SSID();
  printf("after a begin: %s\n", s.c_str());
  if (s != "ThirdNet") return 1;
  // a moment off the network is not kept: the next look reads again
  g_net = "";
  WiFi.disconnect(false, false, 0);
  s = WiFi.SSID();
  int before = g_iw;
  g_net = "BackNet";
  String s2 = WiFi.SSID();
  printf("off: '%s', back: %s (iw %d -> %d)\n", s.c_str(), s2.c_str(), before, g_iw);
  if (!(s == "" && s2 == "BackNet")) return 1;
  // iw escapes what is not printable ASCII: a Czech name (UTF-8), a backslash, a space at the end come back as bytes
  g_net = "Dom\\xc3\\xa1c\\xc3\\xad s\\xc3\\xad\\xc5\\xa5 a\\x5cb\\x20";
  WiFi.disconnect(false, false, 0);
  s = WiFi.SSID();
  printf("escaped by iw: %s\n", s.c_str());
  return s == "Dom\xc3\xa1" "c\xc3\xad s\xc3\xad\xc5\xa5 a\\b " ? 0 : 1;
}
