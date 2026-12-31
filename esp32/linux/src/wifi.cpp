// (Pi) WiFi as the firmware sees it, on Linux: the interface Raspberry Pi OS manages (NetworkManager). Its state is read
// from the kernel (addresses, routes, /proc/net/wireless, the nl80211 link via `iw`); joining a network and scanning go
// through `nmcli` (the zigmon-gw user is allowed to by a polkit rule the installer puts in place). With no Wi-Fi
// interface (tests, a wired Pi) the default route's interface stands in and reads as "connected".
#include <Arduino.h>
#include <WiFi.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <ArduinoJson.h>
#include "core_log.h"
#include "linux_platform.h"

WiFiClass WiFi;

namespace {

std::string g_ssid, g_hostname;
std::mutex g_scanMx;
struct Net { std::string ssid; int rssi; int ch; bool secure; };
std::vector<Net> g_scan;
int g_scanState = -2;   // WIFI_SCAN_FAILED: none yet

std::string run(const std::vector<std::string>& argv, int* rc = nullptr) { return gwLinuxRun(argv, rc, 40); }

bool ifaceAddr(uint32_t* addr, uint32_t* mask) {
  struct ifaddrs* ifa = nullptr;
  if (getifaddrs(&ifa) != 0) return false;
  bool ok = false;
  for (auto* p = ifa; p; p = p->ifa_next)
    if (p->ifa_addr && p->ifa_addr->sa_family == AF_INET && !strcmp(p->ifa_name, gwLinuxIface())) {
      *addr = ((struct sockaddr_in*)p->ifa_addr)->sin_addr.s_addr;
      *mask = p->ifa_netmask ? ((struct sockaddr_in*)p->ifa_netmask)->sin_addr.s_addr : 0;
      ok = true;
      break;
    }
  freeifaddrs(ifa);
  return ok;
}

bool isWireless() {
  if (getenv("ZGW_FAKE_WIRELESS")) return true;   // the tests (with a fake nmcli on the PATH)
  char p[128];
  snprintf(p, sizeof p, "/sys/class/net/%s/wireless", gwLinuxIface());
  return access(p, F_OK) == 0;
}

}  // namespace

static std::string liveSsid();
static void ssidForget();

bool WiFiClass::mode(wifi_mode_t) { return true; }
bool WiFiClass::setHostname(const char* h) { g_hostname = h ? h : ""; return true; }
void WiFiClass::persistent(bool) {}
bool WiFiClass::setSleep(bool) { return true; }
bool WiFiClass::setAutoReconnect(bool) { return true; }
wl_status_t WiFiClass::begin(const char* ssid, const char* pass, int32_t, const uint8_t*, bool connect) {
  g_ssid = ssid ? ssid : "";
  ssidForget();   // (the fourth bug hunt) a new network: the kept name goes now, and again once nmcli is done
  if (!connect || !isWireless() || g_ssid.empty()) return status();
  // already on it (NetworkManager joined at boot): nothing to do
  if (liveSsid() == g_ssid) return status();
  std::string s = g_ssid, p = pass ? pass : "";
  std::thread([s, p] {
    // (1.15.0) the password on nmcli's stdin (--ask), never on its command line (any local user reads /proc/*/cmdline)
    std::vector<std::string> a = {"nmcli", "--wait", "30"};
    if (!p.empty()) a.push_back("--ask");
    for (const char* x : {"device", "wifi", "connect"}) a.push_back(x);
    a.push_back(s);
    a.push_back("ifname");
    a.push_back(gwLinuxIface());
    std::string in = p.empty() ? std::string() : p + "\n";
    gwLinuxRunIn(a, p.empty() ? nullptr : in.c_str(), nullptr, 40);
    ssidForget();
  }).detach();
  return WL_DISCONNECTED;
}
bool WiFiClass::config(IPAddress, IPAddress, IPAddress, IPAddress, IPAddress) { return false; }   // NetworkManager's
// (Pi) Raspberry Pi OS keeps its Wi-Fi: only a factory reset with "also forget Wi-Fi" deletes the network's
// NetworkManager profile (gwLinuxForgetWifi(true) first)
static bool g_forgetWifi = false;
void gwLinuxForgetWifi(bool on) { g_forgetWifi = on; }
bool WiFiClass::disconnect(bool, bool eraseap, unsigned long) {
  ssidForget();
  if (!eraseap || !g_forgetWifi) return true;
  std::string o = run({"nmcli", "-t", "-f", "NAME,TYPE", "connection", "show"});
  size_t s = 0;
  while (s < o.size()) {
    size_t e = o.find('\n', s);
    std::string l = o.substr(s, e == std::string::npos ? std::string::npos : e - s);
    s = e == std::string::npos ? o.size() : e + 1;
    size_t c = l.rfind(':');
    if (c == std::string::npos || l.substr(c + 1) != "802-11-wireless") continue;
    std::string name;
    for (size_t i = 0; i < c; i++) {   // nmcli -t escapes ':' as '\:'
      if (l[i] == '\\' && i + 1 < c) i++;
      name += l[i];
    }
    run({"nmcli", "connection", "delete", "id", name});
  }
  return true;
}
bool WiFiClass::reconnect() { return true; }
// (Pi) the Wi-Fi watchdog: no address for 60 s - NetworkManager is asked to connect again; still none 60 s later - the
// root helper takes the interface down and up (the Zero's shared Wi-Fi/Bluetooth chip can lose the link under a long
// Bluetooth inquiry). Each step logged. Started with the first status() call; it only acts once Wi-Fi was up before.
static void wifiWatchdog() {
  static bool started = false;
  if (started) return;
  started = true;
  std::thread([] {
    unsigned long lostAt = 0;
    int step = 0;
    bool wasUp = false;
    for (;;) {
      delay(10000);
      uint32_t a = 0, m = 0;
      bool up = ifaceAddr(&a, &m) && a;
      if (up) {
        if (lostAt) LOGI("wifi", "the link is back after %lu s", (millis() - lostAt) / 1000);
        lostAt = 0;
        step = 0;
        wasUp = true;
        continue;
      }
      if (!wasUp) continue;
      if (!lostAt) { lostAt = millis(); LOGW("wifi", "the link is lost (no address on %s)", gwLinuxIface()); continue; }
      unsigned long gone = (millis() - lostAt) / 1000;
      if (step == 0 && gone >= 60) {
        step = 1;
        int rc = -1;
        run({"nmcli", "--wait", "30", "device", "connect", gwLinuxIface()}, &rc);
        LOGW("wifi", "lost for %lu s: asked NetworkManager to connect again (%s)", gone, rc == 0 ? "done" : "refused");
      } else if (step == 1 && gone >= 120) {
        step = 2;
        JsonDocument d;
        char why[100];
        bool ok = gwLinuxHelper("wifi-kick", d.as<JsonObjectConst>(), nullptr, why, sizeof why);
        LOGW("wifi", "lost for %lu s: the interface down and up again (%s)", gone, ok ? "done" : why);
      }
    }
  }).detach();
}
wl_status_t WiFiClass::status() {
  wifiWatchdog();
  uint32_t a = 0, m = 0;
  return ifaceAddr(&a, &m) && a ? WL_CONNECTED : WL_DISCONNECTED;
}
IPAddress WiFiClass::localIP() { uint32_t a = 0, m = 0; ifaceAddr(&a, &m); return IPAddress(a); }
IPAddress WiFiClass::subnetMask() { uint32_t a = 0, m = 0; ifaceAddr(&a, &m); return IPAddress(m); }
IPAddress WiFiClass::gatewayIP() {
  FILE* f = fopen("/proc/net/route", "r");
  if (!f) return IPAddress();
  char line[256], name[64];
  unsigned long dst, gw;
  uint32_t out = 0;
  if (fgets(line, sizeof line, f)) {}
  while (fgets(line, sizeof line, f))
    if (sscanf(line, "%63s %lx %lx", name, &dst, &gw) == 3 && dst == 0 && !strcmp(name, gwLinuxIface())) { out = (uint32_t)gw; break; }
  fclose(f);
  return IPAddress(out);
}
IPAddress WiFiClass::dnsIP(uint8_t n) {
  FILE* f = fopen("/etc/resolv.conf", "r");
  if (!f) return IPAddress();
  char line[256], ip[64];
  uint8_t i = 0;
  IPAddress out;
  while (fgets(line, sizeof line, f))
    if (sscanf(line, "nameserver %63s", ip) == 1 && i++ == n) { out.fromString(ip); break; }
  fclose(f);
  return out;
}
String WiFiClass::macAddress() {
  uint8_t m[6];
  gwLinuxMac(m);
  char b[18];
  snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}
static std::string iwLink() { return isWireless() ? run({"iw", "dev", gwLinuxIface(), "link"}) : ""; }
String WiFiClass::BSSIDstr() {
  std::string l = iwLink();
  size_t p = l.find("Connected to ");
  return p == std::string::npos ? String("00:00:00:00:00:00") : String(l.substr(p + 13, 17).c_str());
}
uint8_t* WiFiClass::BSSID(uint8_t* b) {
  static uint8_t s[6];
  uint8_t* o = b ? b : s;
  unsigned m[6] = {0};
  sscanf(BSSIDstr().c_str(), "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]);
  for (int i = 0; i < 6; i++) o[i] = (uint8_t)m[i];
  return o;
}
int32_t WiFiClass::channel() {
  std::string l = iwLink();
  size_t p = l.find("freq: ");
  if (p == std::string::npos) return 0;
  int f = atoi(l.c_str() + p + 6);
  if (f == 2484) return 14;
  if (f >= 2412 && f <= 2472) return (f - 2407) / 5;
  if (f >= 5000) return (f - 5000) / 5;
  return 0;
}
bool WiFiClass::setTxPower(wifi_power_t) { return false; }
wifi_power_t WiFiClass::getTxPower() { return WIFI_POWER_19_5dBm; }
static std::string liveSsid() {
  std::string l = run({"iw", "dev", gwLinuxIface(), "link"});
  size_t p = l.find("SSID: ");
  if (p == std::string::npos) return std::string();
  size_t e = l.find('\n', p);
  std::string v = l.substr(p + 6, e == std::string::npos ? std::string::npos : e - p - 6);
  // iw prints every byte that is not printable ASCII (UTF-8 too, "Dom\xc3\xa1c\xc3\xad"), a backslash and a space at
  // either end as \xNN: the name back as its bytes, else a network named in Czech never equalled its own name
  std::string out;
  for (size_t i = 0; i < v.size(); i++) {
    if (v[i] == '\\' && i + 3 < v.size() && v[i + 1] == 'x' && isxdigit((unsigned char)v[i + 2]) &&
        isxdigit((unsigned char)v[i + 3])) {
      out += (char)strtoul(v.substr(i + 2, 2).c_str(), nullptr, 16);
      i += 3;
    } else {
      out += v[i];
    }
  }
  return out;
}
// (1.15.0, the third bug hunt) kept 30 s, and read again at once when the address changes: Pirate Audio's screen asks
// every second from the main loop, and each look was a fork of iw (20-40 ms on a Zero 2 W)
static std::mutex g_ssidMx;
static std::string g_ssidSeen;
static unsigned long g_ssidAt = 0;
static uint32_t g_ssidAddr = 0;
static bool g_ssidHave = false;
static void ssidForget() {
  std::lock_guard<std::mutex> g(g_ssidMx);
  g_ssidHave = false;
}
String WiFiClass::SSID() const {
  if (!isWireless()) return String(g_ssid.c_str());
  uint32_t a = 0, m = 0;
  ifaceAddr(&a, &m);
  {
    std::lock_guard<std::mutex> g(g_ssidMx);
    if (g_ssidHave && a == g_ssidAddr && millis() - g_ssidAt < 30000) return String(g_ssidSeen.c_str());
  }
  std::string v = liveSsid();
  if (v.empty()) return String();   // (the fourth bug hunt) a moment off the network is not kept for 30 s
  std::lock_guard<std::mutex> g(g_ssidMx);
  g_ssidSeen = v;
  g_ssidAddr = a;
  g_ssidAt = millis();
  g_ssidHave = true;
  return String(v.c_str());
}
int8_t WiFiClass::RSSI() {
  FILE* f = fopen("/proc/net/wireless", "r");
  if (!f) return 0;
  char line[256], name[64];
  float q, lvl;
  int8_t out = 0;
  while (fgets(line, sizeof line, f)) {
    if (sscanf(line, " %63[^:]: %*d %f %f", name, &q, &lvl) == 3 && !strcmp(name, gwLinuxIface())) { out = (int8_t)lvl; break; }
  }
  fclose(f);
  return out;
}
int16_t WiFiClass::scanNetworks(bool async, bool, bool, uint32_t, uint8_t, const char*, const uint8_t*) {
  auto job = [] {
    std::string o = run({"nmcli", "-t", "-f", "SSID,SIGNAL,CHAN,SECURITY", "device", "wifi", "list", "--rescan", "yes"});
    std::vector<Net> v;
    size_t s = 0;
    while (s < o.size()) {
      size_t e = o.find('\n', s);
      std::string line = o.substr(s, e == std::string::npos ? std::string::npos : e - s);
      s = e == std::string::npos ? o.size() : e + 1;
      // fields split on unescaped ':' (nmcli escapes ':' in an SSID as '\:')
      std::vector<std::string> f(1);
      for (size_t i = 0; i < line.size(); i++) {
        if (line[i] == '\\' && i + 1 < line.size()) { f.back() += line[++i]; continue; }
        if (line[i] == ':') { f.emplace_back(); continue; }
        f.back() += line[i];
      }
      if (f.size() < 4 || f[0].empty()) continue;
      int sig = atoi(f[1].c_str());
      v.push_back({f[0], sig / 2 - 100, atoi(f[2].c_str()), !f[3].empty() && f[3] != "--"});
    }
    std::lock_guard<std::mutex> g(g_scanMx);
    g_scan = v;
    g_scanState = (int)v.size();
  };
  {
    std::lock_guard<std::mutex> g(g_scanMx);
    g_scanState = WIFI_SCAN_RUNNING;
  }
  if (async) { std::thread(job).detach(); return WIFI_SCAN_RUNNING; }
  job();
  return (int16_t)g_scanState;
}
int16_t WiFiClass::scanComplete() { std::lock_guard<std::mutex> g(g_scanMx); return (int16_t)g_scanState; }
void WiFiClass::scanDelete() { std::lock_guard<std::mutex> g(g_scanMx); g_scan.clear(); g_scanState = WIFI_SCAN_FAILED; }
String WiFiClass::SSID(uint8_t i) { std::lock_guard<std::mutex> g(g_scanMx); return i < g_scan.size() ? String(g_scan[i].ssid.c_str()) : String(); }
int32_t WiFiClass::RSSI(uint8_t i) { std::lock_guard<std::mutex> g(g_scanMx); return i < g_scan.size() ? g_scan[i].rssi : 0; }
wifi_auth_mode_t WiFiClass::encryptionType(uint8_t i) {
  std::lock_guard<std::mutex> g(g_scanMx);
  return i < g_scan.size() && g_scan[i].secure ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
}
int32_t WiFiClass::channel(uint8_t i) { std::lock_guard<std::mutex> g(g_scanMx); return i < g_scan.size() ? g_scan[i].ch : 0; }
