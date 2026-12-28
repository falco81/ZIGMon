// (Pico) zgw_wifi.h over arduino-pico's WiFi.
#include "zgw_wifi.h"


#include "lwip/dns.h"
#include "lwip/netif.h"
#include "zgw_thread.h"

ZgwWiFiClass ZgwWiFi;

namespace {
volatile int16_t g_scan = -2;    // WIFI_SCAN_FAILED: none yet; -1 running; >= 0 done (that many)
wifi_power_t g_tx = WIFI_POWER_19_5dBm;
char g_host[33] = "";
char g_ssid[33] = "", g_pass[65] = "";
}  // namespace

bool ZgwWiFiClass::mode(int m) {
  ::WiFi.mode(m == WIFI_MODE_AP ? WIFI_AP : m == WIFI_MODE_APSTA ? WIFI_AP_STA : m == WIFI_MODE_NULL ? WIFI_OFF : WIFI_STA);
  return true;
}
bool ZgwWiFiClass::setHostname(const char* h) {
  snprintf(g_host, sizeof g_host, "%s", h ? h : "");
  ::WiFi.setHostname(g_host);
  return true;
}
const char* ZgwWiFiClass::getHostname() { return g_host; }
bool ZgwWiFiClass::setSleep(bool enabled) {
  if (!enabled) ::WiFi.noLowPowerMode();   // (the CYW43's power saving is on by default)
  return true;
}
wl_status_t ZgwWiFiClass::begin(const char* ssid, const char* pass, int32_t, const uint8_t* bssid, bool) {
  // arduino-pico's begin() waits until it is connected (twice its timeout): the gateway's begin() only starts the join
  // and watches status() from its loop, as on the ESP
  snprintf(g_ssid, sizeof g_ssid, "%s", ssid ? ssid : "");
  snprintf(g_pass, sizeof g_pass, "%s", pass ? pass : "");
  ::WiFi.setTimeout(1);
  int r = (pass && *pass) ? ::WiFi.begin(ssid, pass, bssid) : ::WiFi.begin(ssid);
  ::WiFi.setTimeout(10000);
  return (wl_status_t)r;
}
bool ZgwWiFiClass::config(IPAddress ip, IPAddress gw, IPAddress mask, IPAddress dns1, IPAddress dns2) {
  if ((uint32_t)ip == 0) {   // back to DHCP
    ::WiFi.config(IPAddress((uint32_t)0));
    return true;
  }
  ::WiFi.config(ip, dns1, gw, mask);
  if ((uint32_t)dns2) ::WiFi.setDNS(dns1, dns2);
  return true;
}
bool ZgwWiFiClass::disconnect(bool wifioff, bool, unsigned long) {
  ::WiFi.disconnect(wifioff);
  return true;
}
bool ZgwWiFiClass::reconnect() {
  if (!g_ssid[0]) return false;
  begin(g_ssid, g_pass);
  return true;
}
wl_status_t ZgwWiFiClass::status() { return (wl_status_t)::WiFi.status(); }
IPAddress ZgwWiFiClass::localIP() { return ::WiFi.localIP(); }
IPAddress ZgwWiFiClass::subnetMask() { return ::WiFi.subnetMask(); }
IPAddress ZgwWiFiClass::gatewayIP() { return ::WiFi.gatewayIP(); }
IPAddress ZgwWiFiClass::dnsIP(uint8_t n) {
  const ip_addr_t* a = dns_getserver(n);
  return a ? IPAddress(ip_addr_get_ip4_u32(a)) : IPAddress((uint32_t)0);
}
uint8_t* ZgwWiFiClass::macAddress(uint8_t* mac) { return ::WiFi.macAddress(mac); }
String ZgwWiFiClass::macAddress() {
  uint8_t m[6];
  ::WiFi.macAddress(m);
  char b[18];
  snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}
uint8_t* ZgwWiFiClass::BSSID(uint8_t* b) {
  static uint8_t keep[6];
  return ::WiFi.BSSID(b ? b : keep);
}
String ZgwWiFiClass::BSSIDstr() {
  uint8_t m[6] = {0};
  ::WiFi.BSSID(m);
  char b[18];
  snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}
int32_t ZgwWiFiClass::channel() { return ::WiFi.channel(); }
bool ZgwWiFiClass::setTxPower(wifi_power_t p) {
  // kept and shown; the CYW43439's transmit power stays its firmware's (arduino-pico has no call for it)
  g_tx = p;
  return true;
}
wifi_power_t ZgwWiFiClass::getTxPower() { return g_tx; }
String ZgwWiFiClass::SSID() const { return String(::WiFi.SSID().c_str()); }
int8_t ZgwWiFiClass::RSSI() { return (int8_t)::WiFi.RSSI(); }
int16_t ZgwWiFiClass::scanNetworks(bool async, bool, bool, uint32_t, uint8_t, const char*, const uint8_t*) {
  if (!async) {
    int16_t n = ::WiFi.scanNetworks(false);
    g_scan = n < 0 ? WIFI_SCAN_FAILED : n;
    return g_scan;
  }
  if (g_scan == WIFI_SCAN_RUNNING) return WIFI_SCAN_RUNNING;
  g_scan = WIFI_SCAN_RUNNING;
  zstd::thread([] {
    int16_t n = ::WiFi.scanNetworks(false);
    g_scan = n < 0 ? WIFI_SCAN_FAILED : n;
  }, 4096, "wifiscan").detach();
  return WIFI_SCAN_RUNNING;
}
int16_t ZgwWiFiClass::scanComplete() { return g_scan; }
void ZgwWiFiClass::scanDelete() {
  if (g_scan != WIFI_SCAN_RUNNING) g_scan = WIFI_SCAN_FAILED;
}
String ZgwWiFiClass::SSID(uint8_t i) { return String(::WiFi.SSID(i)); }
int32_t ZgwWiFiClass::RSSI(uint8_t i) { return ::WiFi.RSSI(i); }
int32_t ZgwWiFiClass::channel(uint8_t i) { return ::WiFi.channel(i); }
String ZgwWiFiClass::BSSIDstr(uint8_t i) {
  uint8_t m[6] = {0};
  ::WiFi.BSSID(i, m);
  char b[18];
  snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}
wifi_auth_mode_t ZgwWiFiClass::encryptionType(uint8_t i) {
  switch (::WiFi.encryptionType(i)) {
    case ENC_TYPE_NONE: return WIFI_AUTH_OPEN;
    case ENC_TYPE_WEP: return WIFI_AUTH_WEP;
    case ENC_TYPE_TKIP: return WIFI_AUTH_WPA_PSK;
    case ENC_TYPE_CCMP: return WIFI_AUTH_WPA2_PSK;
    default: return WIFI_AUTH_WPA2_PSK;
  }
}
