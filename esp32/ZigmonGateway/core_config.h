// ZIGMon ESP32 Gateway - persistent settings in NVS (Preferences, the ESP32's EEPROM).
//
// Namespace "zgw" holds the core's settings; every module has its own ("m_<id>"). All of it
// survives reboots and firmware updates, and `factory-reset` erases the whole NVS partition.
// Values are cached in RAM after begin(); callers hold the gateway lock (core_sys.h).
#pragma once

#include <Arduino.h>

#include "core_ethlogic.h"
#include "core_netcfg.h"

namespace gw {

struct NetConfig {
  char ssid[33];
  char pass[65];      // secret: never printed, never sent to the web UI
  bool dhcp;
  uint8_t ip[4], mask[4], gw[4], dns[4];   // dns = the primary DNS when dnsManual
  char hostname[33];  // mDNS name, default zigmon-gw-<mac tail>
  char name[41];      // friendly name shown to ZIGMon; default = hostname
  // (1.0.2)
  bool dnsManual;     // false: the DNS DHCP hands out (static IP: the gateway's address)
  uint8_t dns2[4];    // secondary DNS when dnsManual (0.0.0.0 = none)
  int8_t txPower;     // Wi-Fi TX power in quarter dBm (wifi_power_t); 0 = the driver's default
  bool powerSave;     // Wi-Fi modem sleep; forced on once BLE runs (coexistence needs it)
  bool httpRedirect;  // serve http://:80 -> https:// (off: no :80 server at all)
  // Ethernet: the priority and its own addressing (core_ethlogic.h). The default priority is the
  // board's (core_board.h): Wi-Fi only, or on the SLZB-06Mg26U Ethernet first.
  eth::Config eth;
  // (1.3.0) the Wi-Fi mode "sniffer" (core_wifimode.h): the radio is the Wi-Fi sniffer's while Ethernet
  // carries the network; "off" is the priority eth_only, "client" the rest.
  bool sniffer;
};

// (1.0.2) Time: NTP, the time zone (POSIX, default Europe/Prague) and how times are shown.
// Clocks stay UTC epoch inside. Validated by netcfg::validateTime().
typedef netcfg::TimeSettings TimeConfig;

namespace config {

void begin();

NetConfig& net();
bool saveNet();

TimeConfig& timeCfg();
bool saveTime();

// Admin password (PBKDF2-HMAC-SHA256).
bool hasPassword();
bool getPassword(uint8_t salt[16], uint8_t dk[32], uint32_t* rounds);
bool setPassword(const uint8_t salt[16], const uint8_t dk[32], uint32_t rounds);

// (1.15.5) A clean flash: the first boot of a gateway that had never run before. Every module then starts off
// (Module::enabledByDefault is only the default an older gateway updated to this firmware keeps). Decided once,
// on that first boot, and stored.
bool freshInstall();

// ZIGMon pairing.
bool paired();
const uint8_t* deviceKey();     // 32 bytes, valid while paired()
const char* zigmonName();
bool setPairing(const uint8_t key[32], const char* zigmonName);
void clearPairing();

// The TLS certificate and key (PEM, NUL-terminated).
bool loadCert(String& certPem, String& keyPem);
bool saveCert(const String& certPem, const String& keyPem);

uint8_t logLevel();
void setLogLevel(uint8_t l);

// Erases every NVS namespace (core, modules, certificate, Wi-Fi driver data) and reboots.
void factoryReset();

}  // namespace config
}  // namespace gw
