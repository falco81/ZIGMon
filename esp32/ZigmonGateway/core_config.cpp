// ZIGMon ESP32 Gateway - persistent settings in NVS.
#include "core_config.h"
#include "core_auth.h"

#include <Preferences.h>
#include <WiFi.h>

#include "nvs_flash.h"

#include "core_board.h"
#include "core_log.h"
#include "core_netcfg.h"
#include "core_registry.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"

namespace gw {
namespace config {

// NVS keys (max 15 characters).
static const char* K_SSID = "w_ssid";
static const char* K_PASS = "w_pass";
static const char* K_DHCP = "w_dhcp";
static const char* K_IP = "w_ip";       // 16 bytes: ip, mask, gw, dns
static const char* K_HOST = "host";
static const char* K_NAME = "name";
static const char* K_PWSALT = "pw_salt";
static const char* K_PWDK = "pw_dk";
static const char* K_PWROUNDS = "pw_rounds";
static const char* K_DEVKEY = "z_key";
static const char* K_ZNAME = "z_name";
static const char* K_CERT = "tls_cert";
static const char* K_TLSKEY = "tls_key";
static const char* K_LOG = "log";
static const char* K_FRESH = "modfresh";   // (1.15.5) bool: this gateway started from a clean flash
// (1.0.2)
static const char* K_DNSM = "w_dnsm";
static const char* K_DNS2 = "w_dns2";
static const char* K_TXP = "w_txp";
static const char* K_PS = "w_ps";
static const char* K_REDIR = "http_rd";
static const char* K_NTP[3] = {"ntp1", "ntp2", "ntp3"};
static const char* K_NTPMIN = "ntp_min";
static const char* K_TZ = "tz";
static const char* K_DATE = "fmt_date";
static const char* K_H12 = "fmt_12h";
// Ethernet: the priority, DHCP, the addresses (ip, mask, gw, dns1, dns2: 20 bytes), manual DNS
static const char* K_EPRIO = "e_prio";
static const char* K_EDHCP = "e_dhcp";
static const char* K_EIP = "e_ip";
static const char* K_EDNSM = "e_dnsm";
// (1.3.0) the Wi-Fi mode "sniffer" (core_wifimode.h); "off" is the priority eth_only
static const char* K_SNIFF = "w_sniff";

static NetConfig g_net;
static TimeConfig g_time;
static uint8_t g_key[32];
static bool g_paired = false;
static bool g_fresh = false;
static char g_zname[65];
static bool g_hasPw = false;
static uint8_t g_log = 2;

static bool open(Preferences& p, bool ro) { return p.begin(GW_NVS_NAMESPACE, ro); }

// Reads a string key into a fixed buffer; missing or too long = "".
static void getStr(Preferences& p, const char* k, char* buf, size_t cap) {
  buf[0] = 0;
  if (p.isKey(k) && p.getString(k, buf, cap) == 0) buf[0] = 0;
}

static void timeDefaults() {
  memset(&g_time, 0, sizeof g_time);
  for (size_t i = 0; i < 3; i++) copyStr(g_time.ntp[i], sizeof g_time.ntp[i], netcfg::NTP_DEFAULTS[i]);
  g_time.ntpMin = netcfg::NTP_DEFAULT_INTERVAL_MIN;
  copyStr(g_time.tz, sizeof g_time.tz, netcfg::TZ_DEFAULT);
  g_time.dateOrder = netcfg::DMY;
  g_time.h12 = false;
}

void begin() {
  memset(&g_net, 0, sizeof g_net);
  g_net.dhcp = true;
  g_net.httpRedirect = true;
  g_net.eth = eth::defaults(board::current().netPriority);
  timeDefaults();
  Preferences p;
  // Read-write so the namespace exists on first boot (a read-only begin() on a missing
  // namespace fails and logs an error).
  if (!open(p, false)) {
    LOGE("config", "NVS namespace %s could not be opened", GW_NVS_NAMESPACE);
  } else {
    getStr(p, K_SSID, g_net.ssid, sizeof g_net.ssid);
    getStr(p, K_PASS, g_net.pass, sizeof g_net.pass);
    g_net.dhcp = p.getBool(K_DHCP, true);
    uint8_t ipb[16] = {0};
    if (p.getBytesLength(K_IP) == 16) p.getBytes(K_IP, ipb, 16);
    memcpy(g_net.ip, ipb, 4);
    memcpy(g_net.mask, ipb + 4, 4);
    memcpy(g_net.gw, ipb + 8, 4);
    memcpy(g_net.dns, ipb + 12, 4);
    getStr(p, K_HOST, g_net.hostname, sizeof g_net.hostname);
    getStr(p, K_NAME, g_net.name, sizeof g_net.name);
    g_hasPw = p.getBytesLength(K_PWDK) == 32 && p.getBytesLength(K_PWSALT) == 16;
    g_paired = p.getBytesLength(K_DEVKEY) == 32 && p.getBytes(K_DEVKEY, g_key, 32) == 32;
    getStr(p, K_ZNAME, g_zname, sizeof g_zname);
    g_log = p.getUChar(K_LOG, 2);
    // (1.15.5) a clean flash, decided on its first boot: a gateway that ran before has its health record ("boot",
    // written on every boot since 1.3) or is paired; this runs before health::begin() writes this boot's record
    if (!p.isKey(K_FRESH)) {
      bool ranBefore = g_paired;
      Preferences h;
      if (h.begin("zgw_health", false)) { ranBefore = ranBefore || h.isKey("boot"); h.end(); }
      p.putBool(K_FRESH, !ranBefore);
    }
    g_fresh = p.getBool(K_FRESH, false);
    // (1.0.2) A 1.0.1 static setup with a DNS entry keeps using it as the manual DNS.
    g_net.dnsManual = p.isKey(K_DNSM) ? p.getBool(K_DNSM, false) : (!g_net.dhcp && !netcfg::isZeroIp(g_net.dns));
    if (p.getBytesLength(K_DNS2) == 4) p.getBytes(K_DNS2, g_net.dns2, 4);
    g_net.txPower = p.getChar(K_TXP, 0);
    if (!netcfg::validTxPower(g_net.txPower)) g_net.txPower = 0;
    g_net.powerSave = p.getBool(K_PS, true);
    g_net.httpRedirect = p.getBool(K_REDIR, true);
    for (size_t i = 0; i < 3; i++)
      if (p.isKey(K_NTP[i])) getStr(p, K_NTP[i], g_time.ntp[i], sizeof g_time.ntp[i]);
    const char* ntp[3] = {g_time.ntp[0], g_time.ntp[1], g_time.ntp[2]};
    if (netcfg::checkNtpList(ntp, 3)) {
      for (size_t i = 0; i < 3; i++) copyStr(g_time.ntp[i], sizeof g_time.ntp[i], netcfg::NTP_DEFAULTS[i]);
    }
    g_time.ntpMin = p.getUShort(K_NTPMIN, netcfg::NTP_DEFAULT_INTERVAL_MIN);
    if (!netcfg::validNtpInterval(g_time.ntpMin)) g_time.ntpMin = netcfg::NTP_DEFAULT_INTERVAL_MIN;
    if (p.isKey(K_TZ)) getStr(p, K_TZ, g_time.tz, sizeof g_time.tz);
    if (netcfg::checkPosixTz(g_time.tz)) copyStr(g_time.tz, sizeof g_time.tz, netcfg::TZ_DEFAULT);
    g_time.dateOrder = p.getUChar(K_DATE, netcfg::DMY);
    if (g_time.dateOrder > netcfg::YMD) g_time.dateOrder = netcfg::DMY;
    g_time.h12 = p.getBool(K_H12, false);
    uint8_t ep = p.getUChar(K_EPRIO, board::current().netPriority);
    g_net.eth.priority = ep < eth::N_PRIORITIES ? ep : board::current().netPriority;
    g_net.eth.dhcp = p.getBool(K_EDHCP, true);
    g_net.eth.dnsManual = p.getBool(K_EDNSM, false);
    g_net.sniffer = p.getBool(K_SNIFF, false);
    uint8_t eb[20] = {0};
    if (p.getBytesLength(K_EIP) == 20 && p.getBytes(K_EIP, eb, 20) == 20) {
      memcpy(g_net.eth.ip, eb, 4);
      memcpy(g_net.eth.mask, eb + 4, 4);
      memcpy(g_net.eth.gw, eb + 8, 4);
      memcpy(g_net.eth.dns1, eb + 12, 4);
      memcpy(g_net.eth.dns2, eb + 16, 4);
    }
    if (!g_net.eth.dhcp && netcfg::checkStatic(g_net.eth.ip, g_net.eth.mask, g_net.eth.gw)) g_net.eth.dhcp = true;
    p.end();
  }
  if (!isHostLabel(g_net.hostname)) snprintf(g_net.hostname, sizeof g_net.hostname, "zigmon-gw-%s", macTail());
  if (!g_net.name[0]) copyStr(g_net.name, sizeof g_net.name, g_net.hostname);
}

NetConfig& net() { return g_net; }

bool saveNet() {
  Preferences p;
  if (!open(p, false)) return false;
  bool ok = true;
  ok &= p.putString(K_SSID, g_net.ssid) == strlen(g_net.ssid) || !g_net.ssid[0];
  if (g_net.pass[0]) ok &= p.putString(K_PASS, g_net.pass) == strlen(g_net.pass);
  else p.remove(K_PASS);
  p.putBool(K_DHCP, g_net.dhcp);
  uint8_t ipb[16];
  memcpy(ipb, g_net.ip, 4);
  memcpy(ipb + 4, g_net.mask, 4);
  memcpy(ipb + 8, g_net.gw, 4);
  memcpy(ipb + 12, g_net.dns, 4);
  p.putBytes(K_IP, ipb, 16);
  p.putString(K_HOST, g_net.hostname);
  p.putString(K_NAME, g_net.name);
  p.putBool(K_DNSM, g_net.dnsManual);
  p.putBytes(K_DNS2, g_net.dns2, 4);
  p.putChar(K_TXP, g_net.txPower);
  p.putBool(K_PS, g_net.powerSave);
  p.putBool(K_REDIR, g_net.httpRedirect);
  p.putUChar(K_EPRIO, g_net.eth.priority);
  p.putBool(K_EDHCP, g_net.eth.dhcp);
  p.putBool(K_EDNSM, g_net.eth.dnsManual);
  p.putBool(K_SNIFF, g_net.sniffer);
  uint8_t eb[20];
  memcpy(eb, g_net.eth.ip, 4);
  memcpy(eb + 4, g_net.eth.mask, 4);
  memcpy(eb + 8, g_net.eth.gw, 4);
  memcpy(eb + 12, g_net.eth.dns1, 4);
  memcpy(eb + 16, g_net.eth.dns2, 4);
  p.putBytes(K_EIP, eb, 20);
  p.end();
  if (!ok) LOGE("config", "saving the network settings failed");
  return ok;
}

TimeConfig& timeCfg() { return g_time; }

bool saveTime() {
  Preferences p;
  if (!open(p, false)) return false;
  bool ok = true;
  for (size_t i = 0; i < 3; i++) {
    if (g_time.ntp[i][0]) ok &= p.putString(K_NTP[i], g_time.ntp[i]) == strlen(g_time.ntp[i]);
    else p.putString(K_NTP[i], "");
  }
  ok &= p.putUShort(K_NTPMIN, g_time.ntpMin) > 0;
  ok &= p.putString(K_TZ, g_time.tz) == strlen(g_time.tz);
  ok &= p.putUChar(K_DATE, g_time.dateOrder) > 0;
  ok &= p.putBool(K_H12, g_time.h12) > 0;
  p.end();
  if (!ok) LOGE("config", "saving the time settings failed");
  return ok;
}

bool hasPassword() { return g_hasPw; }

bool getPassword(uint8_t salt[16], uint8_t dk[32], uint32_t* rounds) {
  Preferences p;
  if (!open(p, true)) return false;
  bool ok = p.getBytes(K_PWSALT, salt, 16) == 16 && p.getBytes(K_PWDK, dk, 32) == 32;
  *rounds = p.getUInt(K_PWROUNDS, GW_PBKDF2_ROUNDS);
  p.end();
  return ok;
}

bool setPassword(const uint8_t salt[16], const uint8_t dk[32], uint32_t rounds) {
  Preferences p;
  if (!open(p, false)) return false;
  bool ok = p.putBytes(K_PWSALT, salt, 16) == 16 && p.putBytes(K_PWDK, dk, 32) == 32 &&
            p.putUInt(K_PWROUNDS, rounds) > 0;
  p.end();
  if (ok) g_hasPw = true;
  return ok;
}

bool paired() { return g_paired; }
bool freshInstall() { return g_fresh; }
const uint8_t* deviceKey() { return g_key; }
const char* zigmonName() { return g_zname; }

bool setPairing(const uint8_t key[32], const char* name) {
  Preferences p;
  if (!open(p, false)) return false;
  bool ok = p.putBytes(K_DEVKEY, key, 32) == 32;
  p.putString(K_ZNAME, name ? name : "");
  p.end();
  if (ok) {
    memcpy(g_key, key, 32);
    copyStr(g_zname, sizeof g_zname, name);
    g_paired = true;
  }
  return ok;
}

void clearPairing() {
  Preferences p;
  if (open(p, false)) {
    p.remove(K_DEVKEY);
    p.remove(K_ZNAME);
    p.end();
  }
  secureZero(g_key, sizeof g_key);
  g_zname[0] = 0;
  g_paired = false;
}

bool loadCert(String& certPem, String& keyPem) {
  Preferences p;
  if (!open(p, true)) return false;
  certPem = p.isKey(K_CERT) ? p.getString(K_CERT, "") : String();
  keyPem = p.isKey(K_TLSKEY) ? p.getString(K_TLSKEY, "") : String();
  p.end();
  return certPem.length() > 100 && keyPem.length() > 100;
}

bool saveCert(const String& certPem, const String& keyPem) {
  Preferences p;
  if (!open(p, false)) return false;
  bool ok = p.putString(K_CERT, certPem) == certPem.length() &&
            p.putString(K_TLSKEY, keyPem) == keyPem.length();
  p.end();
  return ok;
}

uint8_t logLevel() { return g_log; }

void setLogLevel(uint8_t l) {
  g_log = l;
  Preferences p;
  if (open(p, false)) {
    p.putUChar(K_LOG, l);
    p.end();
  }
}

void factoryReset() {
  LOGW("config", "FACTORY RESET: erasing all settings, keys and the certificate");
  // Modules first (each clears its own namespace), then the whole partition, which also
  // takes the Wi-Fi driver's saved credentials and anything a future module forgot.
  registry::factoryResetAll();
  clearPairing();
  {
    // Clear our own namespace explicitly too, in case the partition erase below is refused.
    Preferences p;
    if (open(p, false)) {
      p.clear();
      p.end();
    }
  }
#if GW_IS_LINUX
  auth::logoutAll();            // (Pi) the saved web logins go too
#endif
  WiFi.disconnect(true, true);  // (wifioff, eraseap)
  WiFi.mode(WIFI_OFF);          // the driver lets go of its NVS handle
  delay(100);
  esp_err_t e = nvs_flash_erase();  // deinitialises the default partition first
  if (e != ESP_OK) LOGE("config", "NVS erase: %s (namespaces were cleared one by one)", esp_err_to_name(e));
  nvs_flash_init();
  secureZero(&g_net, sizeof g_net);
  delay(200);
  ESP.restart();
}

}  // namespace config
}  // namespace gw
