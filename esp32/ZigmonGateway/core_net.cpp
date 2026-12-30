// ZIGMon ESP32 Gateway - network: Wi-Fi station, Ethernet (core_eth.h) and which one carries the
// gateway, addressing, DNS, mDNS, NTP and the time zone.
#include "core_net.h"
#include "core_ota.h"

#include <ESPmDNS.h>
#include <WiFi.h>
#include <stdlib.h>
#include <time.h>

#include "esp_netif.h"
#if __has_include("esp_sntp.h")
#  include "esp_sntp.h"
#  define GW_HAVE_SNTP 1
#else
#  define GW_HAVE_SNTP 0
#endif

#include "core_config.h"
#include "core_eth.h"
#include "core_ethlogic.h"
#include "core_https.h"
#include "core_log.h"
#include "core_memdiag.h"
#include "core_netcfg.h"
#include "core_wifimulti.h"
#include "core_sys.h"
#include "core_wifimode.h"
#include "core_util.h"
#include "gw_config.h"

namespace gw {
namespace net {

static bool g_wasConnected = false;
static bool g_mdns = false;
static uint32_t g_lastAttempt = 0;
static bool g_scanning = false;
static volatile bool g_bleUp = false;
static volatile bool g_darkSave = false;   // (1.16.3)
static uint32_t g_dnsCheckAt = 0;

static volatile uint32_t g_lastSync = 0, g_syncCount = 0;
static uint32_t g_loggedSync = 0;

static netcfg::SafeApply g_safe;
static NetConfig g_prev;            // what comes back on a revert
static bool g_safeArm = false;      // start the timer when the deferred apply runs
static char g_safeSource[16];
static eth::Chooser g_choose;       // Ethernet first: when Wi-Fi joins and leaves
static bool g_wifiOn = true;        // the Wi-Fi radio is on (WIFI_STA); off with eth_only
static bool g_wasEth = false;
static uint8_t g_radio = wifimode::R_CLIENT;   // (1.3.0) what the radio does (core_wifimode.h)
static uint8_t g_ownBssid[6];                   // (1.3.0) the access point the station last joined
static bool g_haveOwnBssid = false;
static volatile uint32_t g_holdUntil = 0;       // (1.3.0, RAM) millis(): a parked radio stays on (a scan was asked)
static volatile bool g_scanAsked = false;       // ... and the scan starts once it is

static IPAddress toIp(const uint8_t b[4]) { return IPAddress(b[0], b[1], b[2], b[3]); }

bool configured() { return config::net().ssid[0] != 0 || wifimulti::active(); }   // (1.3) or a fallback network
bool wifiConnected() { return g_wifiOn && WiFi.status() == WL_CONNECTED; }
// (Ethernet) The gateway is on the network: Ethernet or Wi-Fi has an address.
bool connected() { return eth::up() || wifiConnected(); }
String ip() { return eth::up() ? eth::ip() : wifiConnected() ? WiFi.localIP().toString() : String(""); }
int rssi() { return wifiConnected() ? WiFi.RSSI() : 0; }
String ssid() { return wifiConnected() ? WiFi.SSID() : String(""); }
const char* activeName() { return eth::Chooser::active(eth::up(), wifiConnected()); }
bool wifiOff() { return !g_wifiOn; }
IPAddress gatewayIP() { return eth::up() ? eth::gatewayIP() : WiFi.gatewayIP(); }
IPAddress dnsIP(uint8_t n) { return eth::up() ? eth::dnsIP(n) : WiFi.dnsIP(n); }
const char* hostname() { return config::net().hostname; }

// ---- DNS ------------------------------------------------------------------------------------

static esp_netif_t* staNetif() { return esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"); }

static void setDns(esp_netif_dns_type_t which, const uint8_t b[4]) {
  esp_netif_t* n = staNetif();
  if (!n) return;
  esp_netif_dns_info_t d;
  memset(&d, 0, sizeof d);
  d.ip.type = ESP_IPADDR_TYPE_V4;
  d.ip.u_addr.ip4.addr = ESP_IP4TOADDR(b[0], b[1], b[2], b[3]);
  esp_netif_set_dns_info(n, which, &d);
}

// Manual DNS with DHCP: set after every lease (DHCP writes its own servers on each renewal),
// and checked again every 30 s.
static void assertManualDns(bool log) {
  NetConfig& c = config::net();
  if (!c.dnsManual || !wifiConnected()) return;
  IPAddress want = toIp(c.dns);
  if (WiFi.dnsIP(0) == want && (netcfg::isZeroIp(c.dns2) || WiFi.dnsIP(1) == toIp(c.dns2))) return;
  setDns(ESP_NETIF_DNS_MAIN, c.dns);
  if (!netcfg::isZeroIp(c.dns2)) setDns(ESP_NETIF_DNS_BACKUP, c.dns2);
  if (log) LOGI("net", "DNS %s%s%s (manual)", want.toString().c_str(), netcfg::isZeroIp(c.dns2) ? "" : ", ",
                netcfg::isZeroIp(c.dns2) ? "" : toIp(c.dns2).toString().c_str());
}

// ---- connect --------------------------------------------------------------------------------

static void connectNow() {
  NetConfig& c = config::net();
  if (!configured() || !g_wifiOn || g_radio == wifimode::R_SNIFF_HOP) return;   // (1.3.0) the sniffer has the radio
  // (1.3) several networks: the one to join now (a fallback takes DHCP; network 1 its own addressing)
  const char* ssid = c.ssid;
  const char* pass = c.pass[0] ? c.pass : nullptr;
  bool main = true;
  if (wifimulti::active() && !wifimulti::choose(&ssid, &pass, &main)) return;
  if (!ssid[0]) return;
  if (!c.dhcp && main) {
    // Arduino's order is (ip, gateway, subnet, dns1, dns2). Without a manual DNS the router is it.
    IPAddress d1 = c.dnsManual ? toIp(c.dns) : toIp(c.gw);
    IPAddress d2 = c.dnsManual && !netcfg::isZeroIp(c.dns2) ? toIp(c.dns2) : IPAddress((uint32_t)0);
    WiFi.config(toIp(c.ip), toIp(c.gw), toIp(c.mask), d1, d2);
  } else {
    WiFi.config(IPAddress((uint32_t)0), IPAddress((uint32_t)0), IPAddress((uint32_t)0));
  }
  LOGI("wifi", "connecting to \"%s\" (%s%s)", ssid, c.dhcp || !main ? "DHCP" : "static", c.dnsManual && main ? ", manual DNS" : "");
  WiFi.begin(ssid, pass);
  applyRadio();   // TX power takes effect once the station runs
  g_lastAttempt = millis();
}

// (Ethernet) The Wi-Fi radio on or off, by the priority: off only with eth_only while Ethernet runs
// (when the W5500 did not start, Wi-Fi stays the way in). (1.3.0) With the Wi-Fi mode "sniffer" the radio
// stays on: the sniffer's while Ethernet carries the network, else the station's (core_wifimode.h).
static bool holding() {
  uint32_t u = g_holdUntil;
  return u && (int32_t)(u - (uint32_t)millis()) > 0;
}

// join: from loop() - a radio back from parked joins at once (begin() and apply() join themselves)
static void wifiRadio(bool join = false) {
  uint8_t r = wifimode::radio(g_choose.priority(), config::net().sniffer, eth::started(), eth::up(), g_choose.wifiWanted(),
                              g_wifiOn && WiFi.status() == WL_CONNECTED, holding() || g_safe.active());
  bool on = wifimode::radioOn(r);
  if (on != g_wifiOn) {
    g_wifiOn = on;
    if (on) {
      uint32_t before = mem::costBefore();
      WiFi.mode(WIFI_STA);
      applyRadio();
      mem::costAfter(memwatch::C_WIFI, before);
      LOGI("wifi", "radio on");
      // (1.3.0) back from parked: join now if Wi-Fi is wanted (not 30 s later)
      if (join && configured() && g_choose.wifiWanted()) connectNow();
    } else {
      WiFi.disconnect(true, false);
      WiFi.mode(WIFI_OFF);   // esp_wifi_stop + esp_wifi_deinit: the driver's RAM is free again
      if (r == wifimode::R_PARKED) LOGI("wifi", "radio off while Ethernet carries the network (back when Wi-Fi is needed)");
      else LOGI("wifi", "radio off (Wi-Fi mode off: Ethernet only)");
    }
  }
  if (r != g_radio) {
    if (r == wifimode::R_SNIFF_HOP && WiFi.status() == WL_CONNECTED) WiFi.disconnect(false, false);
    LOGI("wifi", "radio: %s", wifimode::radioName(r));
    g_radio = r;
  }
}

uint8_t radioState() { return g_radio; }
bool sniffing() { return g_radio == wifimode::R_SNIFF_HOP || g_radio == wifimode::R_SNIFF_SAME; }
uint8_t wifiMode() { return wifimode::modeOf(config::net().eth.priority, config::net().sniffer); }
bool ownBssid(uint8_t out[6]) {
  if (g_haveOwnBssid) memcpy(out, g_ownBssid, 6);
  return g_haveOwnBssid;
}

void begin() {
  // The time zone first: from here on every log line and the UI show local time.
  applyTime();
  // The hostname must be set before the station interface starts (core 3.x).
  WiFi.setHostname(config::net().hostname);
  WiFi.persistent(false);       // our NVS keeps the credentials, not the driver's
  WiFi.mode(WIFI_STA);
  applyRadio();
  WiFi.setAutoReconnect(true);
  // (Ethernet) The W5500 when the priority uses it; Ethernet first gives it a moment before Wi-Fi.
  eth::begin();
  g_choose.reset(config::net().eth.priority, monoS());
  wifiRadio();
  if (configured() && g_choose.wifiWanted()) connectNow();
#if GW_IS_LINUX
  // (Pi) Raspberry Pi OS already on a Wi-Fi network (NetworkManager, set by Imager or zigmon-gw.txt): that is it
  else if (!configured() && WiFi.status() == WL_CONNECTED && WiFi.SSID().length()) {
    copyStr(config::net().ssid, sizeof config::net().ssid, WiFi.SSID().c_str());
    config::saveNet();
    LOGI("wifi", "Raspberry Pi OS's Wi-Fi \"%s\" (NetworkManager)", config::net().ssid);
  }
#endif
  else if (!configured() && !eth::started())
    LOGW("wifi", "not configured: use the CLI command  wifi set \"<ssid>\" <password>");
}

void apply() {
  if (g_wifiOn) WiFi.disconnect(false, false);
  delay(50);
  WiFi.setHostname(config::net().hostname);
  g_wasConnected = false;
  // (Ethernet) started, stopped or readdressed; a new priority starts its timers again
  eth::reconfigure();
  g_wasEth = false;
  if (config::net().eth.priority != g_choose.priority()) g_choose.reset(config::net().eth.priority, monoS());
  wifiRadio();
  if (g_safeArm) {
    g_safeArm = false;
    g_safe.start(monoS());
    LOGI("net", "trying the new network settings (%s): reverting in %lu s unless connected", g_safeSource,
         (unsigned long)netcfg::SafeApply::TIMEOUT_S);
  }
  if (configured() && g_choose.wifiWanted()) connectNow();
  else if (!configured()) LOGI("wifi", "forgotten; not connecting");
  restartMdns();
}

// ---- safe apply -----------------------------------------------------------------------------

bool safeApply(const NetConfig& next, const char* source, String& err) {
  if (g_safe.active() || g_safeArm) {
    err = String("a network change is being tried: wait ") + (g_safe.left(monoS()) + 1) + " s";
    return false;
  }
  NetConfig& cur = config::net();
  copyStr(g_safeSource, sizeof g_safeSource, source);
  if (!connected()) {
    // Nothing that works to go back to (first setup, or already offline): just use it.
    cur = next;
    config::saveNet();
    defer(Deferred::WifiApply, 1500);
    LOGI("net", "network settings changed (%s)", source);
    return true;
  }
  g_prev = cur;
  cur = next;            // in RAM only, until it is kept
  g_safeArm = true;
  defer(Deferred::WifiApply, 1500);  // after the answer is out
  return true;
}

bool pending() { return g_safe.active() || g_safeArm; }
uint32_t pendingLeft() { return g_safeArm ? netcfg::SafeApply::TIMEOUT_S : g_safe.left(monoS()); }

void pendingJson(JsonObject o) {
  o["active"] = pending();
  o["left"] = pendingLeft();
  o["timeout"] = netcfg::SafeApply::TIMEOUT_S;
  o["outcome"] = g_safe.outcome() == 1 ? "kept" : g_safe.outcome() == 2 ? "reverted" : "";
  o["source"] = g_safeSource;
}

static void safePoll() {
  // (Ethernet) kept once the gateway has an address again, on either network
  bool up = connected() && ip().length() > 0;
  switch (g_safe.poll(monoS(), up)) {
    case netcfg::SafeApply::Commit:
      config::saveNet();
      LOGI("net", "the new network settings work: saved (IP %s)", ip().c_str());
      break;
    case netcfg::SafeApply::Revert:
      LOGW("net", "not connected within %lu s: back to the previous network settings",
           (unsigned long)netcfg::SafeApply::TIMEOUT_S);
      config::net() = g_prev;   // NVS still holds these
      secureZero(&g_prev, sizeof g_prev);
      apply();
      https::applyRedirect();
      break;
    case netcfg::SafeApply::None:
      break;
  }
}

// ---- radio ----------------------------------------------------------------------------------

void applyRadio() {
  if (!g_wifiOn) return;
  NetConfig& c = config::net();
  // Modem sleep is required while BLE runs (Wi-Fi/BLE coexistence); off only until then.
  WiFi.setSleep(c.powerSave || g_bleUp || g_darkSave);
  if (ota::gentleStart()) {
    // (1.15.8) a new firmware on trial, asked to start gently: a low TX power until it is confirmed
    if (!c.txPower || c.txPower > 34) WiFi.setTxPower((wifi_power_t)34);   // WIFI_POWER_8_5dBm
    else WiFi.setTxPower((wifi_power_t)c.txPower);
    return;
  }
  if (c.txPower) WiFi.setTxPower((wifi_power_t)c.txPower);
  else WiFi.setTxPower(WIFI_POWER_19_5dBm);   // (1.15.8) auto: back to the default after a gentle start
}

void bleStarting() {
  g_bleUp = true;
  if (!g_wifiOn) return;   // (Ethernet only) no Wi-Fi to share the radio with
  if (!config::net().powerSave) LOGI("wifi", "power save back on: BLE needs Wi-Fi modem sleep");
  WiFi.setSleep(true);
}

bool sleepForced() { return g_bleUp && !config::net().powerSave; }

void darkSave(bool on) {
  if (g_darkSave == on) return;
  g_darkSave = on;
  if (!g_wifiOn || config::net().powerSave || g_bleUp) return;   // already sleeping between beacons
  WiFi.setSleep(on);
  LOGD("wifi", "modem sleep %s (the display %s)", on ? "on" : "off", on ? "dark: saving" : "lit");
}

// ---- time -----------------------------------------------------------------------------------

#if GW_HAVE_SNTP
static void onSync(struct timeval*) {
  g_lastSync = (uint32_t)time(nullptr);
  g_syncCount = g_syncCount + 1;
}
#endif

void applyTime() {
  TimeConfig& t = config::timeCfg();
  setenv("TZ", t.tz, 1);
  tzset();
  log::setClockFormat(true, t.h12);
#if GW_HAVE_SNTP
  sntp_set_sync_interval((uint32_t)t.ntpMin * 60000UL);
  sntp_set_time_sync_notification_cb(onSync);
#endif
  if (!connected()) return;   // started on the next connection
  const char* s[3] = {nullptr, nullptr, nullptr};
  size_t n = 0;
  for (size_t i = 0; i < 3; i++)
    if (t.ntp[i][0]) s[n++] = t.ntp[i];
  // Re-initialises SNTP, which asks the servers at once (also "sync now").
  configTzTime(t.tz, s[0] ? s[0] : netcfg::NTP_DEFAULTS[0], s[1], s[2]);
}

uint32_t lastSync() { return g_lastSync; }
uint32_t syncCount() { return g_syncCount; }

int32_t localOffset(uint32_t t) {
  time_t tt = (time_t)t;
  struct tm lt;
  localtime_r(&tt, &lt);
  int64_t asUtc = netcfg::civilToEpoch(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec);
  return (int32_t)(asUtc - (int64_t)t);
}

String formatLocal(uint32_t t) {
  if (t < GW_CLOCK_VALID_FROM) return String("not set");
  TimeConfig& c = config::timeCfg();
  time_t tt = (time_t)t;
  struct tm lt;
  localtime_r(&tt, &lt);
  char d[16], h[16];
  netcfg::formatDate(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, c.dateOrder, d, sizeof d);
  netcfg::formatTime(lt.tm_hour, lt.tm_min, lt.tm_sec, c.h12, h, sizeof h);
  return String(d) + " " + h;
}

// ---- status ---------------------------------------------------------------------------------

void statusJson(JsonObject o) {
  NetConfig& c = config::net();
  bool up = wifiConnected();
  o["active"] = activeName();      // (Ethernet) "eth", "wifi" or ""
  o["wifi_off"] = !g_wifiOn;
  o["wifi_parked"] = g_radio == wifimode::R_PARKED;   // (1.3.0, RAM) off while Ethernet carries the network
  o["wifi_mode"] = wifimode::name(wifiMode());       // (1.3.0)
  o["radio"] = wifimode::radioName(g_radio);
  o["connected"] = up;
  o["ssid"] = up ? WiFi.SSID() : String(c.ssid);
  o["hostname"] = c.hostname;
  o["mac"] = WiFi.macAddress();
  if (!up) return;
  o["ip"] = WiFi.localIP().toString();
  o["mask"] = WiFi.subnetMask().toString();
  o["gw"] = WiFi.gatewayIP().toString();
  o["dns1"] = WiFi.dnsIP(0).toString();
  o["dns2"] = (uint32_t)WiFi.dnsIP(1) ? WiFi.dnsIP(1).toString() : String("");
  o["rssi"] = WiFi.RSSI();
  o["channel"] = WiFi.channel();
  o["bssid"] = WiFi.BSSIDstr();
  o["tx_dbm"] = (float)WiFi.getTxPower() / 4.0f;
  o["sleep"] = c.powerSave || g_bleUp;
}

// ---- mDNS, loop -----------------------------------------------------------------------------

static void (*g_mdnsExtra)() = nullptr;

void restartMdns() {
  if (g_mdns) {
    MDNS.end();
    g_mdns = false;
  }
  if (!connected()) return;
  if (!MDNS.begin(config::net().hostname)) {
    LOGW("mdns", "start failed");
    return;
  }
  g_mdns = true;
  MDNS.addService("https", "tcp", GW_HTTPS_PORT);
  // Lets ZIGMon find gateways on the LAN (optional; pairing uses the address).
  MDNS.addService("zigmon-gw", "tcp", GW_HTTPS_PORT);
  MDNS.addServiceTxt("zigmon-gw", "tcp", "id", gatewayId());
  MDNS.addServiceTxt("zigmon-gw", "tcp", "v", "1");
  MDNS.addServiceTxt("zigmon-gw", "tcp", "fw", GW_FW_VERSION);
  if (g_mdnsExtra) g_mdnsExtra();
  LOGI("mdns", "%s.local", config::net().hostname);
}

void setMdnsExtra(void (*fn)()) { g_mdnsExtra = fn; }

// (Ethernet) Wi-Fi joins and leaves by the priority (core_ethlogic.h, Chooser).
static void choose() {
  bool ethUp = eth::up();
  bool wanted = g_choose.wifiWanted();
  g_choose.tick(monoS(), ethUp);
  if (ethUp && !g_wasEth) {
    applyTime();     // NTP servers and the zone, as on a Wi-Fi connection
    restartMdns();
  } else if (!ethUp && g_wasEth) {
    LOGW("eth", "no address any more");
    if (wifiConnected()) restartMdns();
  }
  g_wasEth = ethUp;
  if (!g_wifiOn) return;
  if (wanted && !g_choose.wifiWanted()) {
    LOGI("net", "Ethernet has an address: Wi-Fi leaves (priority %s)", eth::priorityName(g_choose.priority()));
    WiFi.disconnect(false, false);
    g_wasConnected = false;
    if (ethUp) eth::setDefault();
  } else if (!wanted && g_choose.wifiWanted() && configured() && g_choose.priority() != eth::P_WIFI) {
    LOGW("net", "no Ethernet address for %lu s: Wi-Fi joins as the fallback", (unsigned long)eth::Chooser::FALLBACK_S);
    connectNow();
  }
}

void loop() {
  eth::loop();
  choose();
  wifiRadio(true);   // (1.3.0) the sniffer gets the radio, or gives it back, as Ethernet comes and goes
  if (g_scanAsked && g_wifiOn) {   // (1.3.0, RAM) a scan asked while the radio was parked
    g_scanAsked = false;
    scanStart();
  }
  bool now = wifiConnected();
  if (now && !g_wasConnected) {
    const uint8_t* b = WiFi.BSSID();
    if (b) {
      memcpy(g_ownBssid, b, 6);
      g_haveOwnBssid = true;
    }
    LOGI("wifi", "connected to \"%s\", IP %s, RSSI %d dBm, channel %d", WiFi.SSID().c_str(),
         WiFi.localIP().toString().c_str(), WiFi.RSSI(), (int)WiFi.channel());
    assertManualDns(true);
    applyTime();   // NTP servers and the zone (Unix time stays UTC inside)
    restartMdns();
    g_dnsCheckAt = millis();
  } else if (!now && g_wasConnected) {
    LOGW("wifi", "disconnected");
  }
  g_wasConnected = now;
  if (now && millis() - g_dnsCheckAt > 30000) {
    g_dnsCheckAt = millis();
    assertManualDns(false);
  }
  if (g_syncCount != g_loggedSync) {
    g_loggedSync = g_syncCount;
    LOGI("time", "NTP sync: %s", formatLocal(g_lastSync).c_str());
  }
  safePoll();
  // (1.3) several networks: a join that did not happen, or a more preferred network back in range
  if (g_wifiOn && configured() && g_choose.wifiWanted() && !g_safe.active() && wifimulti::tick(now)) connectNow();
  // Auto-reconnect normally does it; this catches a stuck driver (and a first failed join).
  if (!now && configured() && g_wifiOn && g_choose.wifiWanted() && !g_scanning && millis() - g_lastAttempt > 30000)
    connectNow();
}

bool scanStart() {
  if (!g_wifiOn) {
    if (g_radio != wifimode::R_PARKED) return false;   // (Ethernet only) the radio is off
    // (1.3.0, RAM) parked: on for two minutes, the scan follows from loop() (the radio is loop()'s)
    g_holdUntil = (uint32_t)millis() + 120000u;
    g_scanAsked = true;
    return true;
  }
  if (sniffing()) return false;  // (1.3.0) the sniffer's access points are the list (its page)
  if (g_scanning) return true;
  WiFi.scanDelete();
  int r = WiFi.scanNetworks(true /* async */, false /* hidden */);
  g_scanning = (r == WIFI_SCAN_RUNNING) || (r >= 0);
  return g_scanning;
}

bool scanRunning() { return g_scanning && WiFi.scanComplete() == WIFI_SCAN_RUNNING; }

// Simple, allocation-free: indices sorted by RSSI.
static void collectSorted(int n, JsonArray out) {
  if (n > 64) n = 64;
  uint8_t idx[64];
  for (int i = 0; i < n; i++) idx[i] = (uint8_t)i;
  for (int i = 1; i < n; i++) {
    uint8_t k = idx[i];
    int j = i - 1;
    while (j >= 0 && WiFi.RSSI(idx[j]) < WiFi.RSSI(k)) { idx[j + 1] = idx[j]; j--; }
    idx[j + 1] = k;
  }
  for (int i = 0; i < n && out.size() < 40; i++) {
    int k = idx[i];
    String s = WiFi.SSID(k);
    if (!s.length()) continue;
    bool dup = false;
    for (JsonObject o : out) {
      if (s == (const char*)(o["ssid"] | "")) { dup = true; break; }
    }
    if (dup) continue;
    JsonObject o = out.add<JsonObject>();
    o["ssid"] = s;
    o["rssi"] = WiFi.RSSI(k);
    o["secure"] = WiFi.encryptionType(k) != WIFI_AUTH_OPEN;
    o["ch"] = WiFi.channel(k);
  }
}

bool scanGet(JsonArray out) {
  if (g_scanAsked) return false;   // (1.3.0) the parked radio is coming up for it
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return false;
  g_scanning = false;
  if (n > 0) collectSorted(n, out);
  return true;
}

int scanBlocking(JsonArray out) {
  if (!g_wifiOn && g_radio == wifimode::R_PARKED) {   // (1.3.0) the CLI runs in loop(): the radio can come up here
    g_holdUntil = (uint32_t)millis() + 120000u;
    wifiRadio();
  }
  if (!g_wifiOn || sniffing()) return 0;
  g_scanning = true;
  int n = WiFi.scanNetworks(false, false);
  g_scanning = false;
  if (n > 0) collectSorted(n, out);
  WiFi.scanDelete();
  return n < 0 ? 0 : (int)out.size();
}

}  // namespace net
}  // namespace gw
