// ZIGMon ESP32 Gateway - Ethernet: a WIZnet W5500 on SPI through the Arduino core 3.x ETH class
// (the SLZB-06Mg26U has one; on another board one can be wired, its pins set in section "board").
// The rules (priority, addressing, which network carries the gateway) are core_ethlogic.h's;
// core_net.cpp calls begin(), loop() and reconfigure(), and switches Wi-Fi by the priority.
//
// Everything that listens (the HTTPS server, the :80 redirect, mDNS) binds to every interface, so
// the web UI, ZIGMon's pairing and signed API, OTA and the GitHub updates work over Ethernet as over
// Wi-Fi. Ethernet is made the default route while it has an address.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "gw_config.h"   // (1.12.0) GW_WITH_ETH may be set there (the WROOM-32: 0)

#if defined(ESP_PLATFORM)
#  include "sdkconfig.h"
#endif
#if __has_include("esp_arduino_version.h")
#  include "esp_arduino_version.h"
#endif

// Built with Ethernet: an Arduino core 3.x (its Ethernet library) whose ESP-IDF has the W5500 driver.
// 0 builds without it (the priority then stays "wifi"). Not __has_include(<ETH.h>): the Arduino
// build adds a library's folder only once an #include of it has been seen.
#ifndef GW_WITH_ETH
#  if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3 && defined(CONFIG_ETH_ENABLED) && \
      CONFIG_ETH_ENABLED && defined(CONFIG_ETH_SPI_ETHERNET_W5500) && CONFIG_ETH_SPI_ETHERNET_W5500
#    define GW_WITH_ETH 1
#  else
#    define GW_WITH_ETH 0
#  endif
#endif

namespace gw {
namespace eth {

bool available();        // this build can drive a W5500
bool started();          // the W5500 answered and runs
bool linkUp();           // a cable with a link partner
bool up();               // ... and an IP address
uint16_t linkMbps();     // (1.3.0) the link's speed, 0 without one
uint32_t upForS();       // (1.3.0) seconds Ethernet has had an address without a break (0: not up)
uint32_t dropsSinceBoot();   // (1.3.0) how often the link went down since boot
String ip();             // "" when not up
IPAddress localIP();
IPAddress gatewayIP();
IPAddress dnsIP(uint8_t n);
const char* lastError(); // why it is not running ("" when it is, or when it is not wanted)

void begin();            // from net::begin(): started when the priority uses Ethernet
void loop();             // from net::loop(): logs the link and the address, keeps a manual DNS
void reconfigure();      // after a change of config::net().eth: started, stopped or readdressed
void setDefault();       // the default route (when both networks are up)

// {"available","board":bool,"settings":{flat},"status":{...},"error"} for GET /api/net's "eth".
void netJson(JsonObject o);
// The flat section "eth": priority, mode, ip, mask, gw, dns_mode, dns1, dns2.
void settingsGet(JsonObject o);
// A partial object of those keys; changes go through the safe apply. 0 or the HTTP status, with err.
int settingsSet(JsonObjectConst in, const char* source, String& err);
void statusJson(JsonObject o);

// CLI: `eth`, `eth priority wifi|eth_first|eth_only`, `eth dhcp`, `eth static <ip> <mask> <gw>`,
// `eth dns auto|<dns1> [dns2]`, `eth pins ...` (= `board eth ...`).
void command(int argc, char** argv);

}  // namespace eth
}  // namespace gw
