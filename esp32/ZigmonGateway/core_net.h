// ZIGMon ESP32 Gateway - network: Wi-Fi station, addressing, DNS, mDNS, NTP and the time zone.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "core_config.h"

namespace gw {
namespace net {

void begin();          // TZ, Wi-Fi up (station), connects if configured
void loop();           // reconnects, starts mDNS/NTP on a new IP, logs changes, safe-apply timer
void apply();          // reconnects with config::net() as it is (no safe apply)
void restartMdns();
// (1.6.0) A module's own mDNS services (the Bluetooth proxy's _esphomelib._tcp), added again on every mDNS restart.
void setMdnsExtra(void (*fn)());

bool configured();
// (Ethernet) on the network: Ethernet or Wi-Fi has an address. ip() is the address of the one that
// carries the gateway (Ethernet first). rssi() and ssid() are Wi-Fi's.
bool connected();
bool wifiConnected();
String ip();
int rssi();
String ssid();
const char* activeName();       // "eth", "wifi" or ""
bool wifiOff();                 // the Wi-Fi radio is off (priority eth_only)
// (1.3.0) The Wi-Fi mode (core_wifimode.h): what is set (wifimode::Mode) and what the radio does now
// (wifimode::Radio); sniffing(): the sniffer listens (hopping, or on the station's channel).
uint8_t wifiMode();
uint8_t radioState();
bool sniffing();
bool ownBssid(uint8_t out[6]);  // the access point the station last joined (since boot)
IPAddress gatewayIP();          // of the network that carries the gateway
IPAddress dnsIP(uint8_t n);
const char* hostname();

// ---- (1.0.2) safe apply ----------------------------------------------------------------------
// Tries `next` (Wi-Fi, address, DNS, TX power) and saves it only once the gateway is connected
// again; if not within 60 s, the previous settings come back (and were never overwritten in NVS).
// When the gateway is not connected now there is nothing to fall back to: `next` is saved and
// used at once. False (err) while another change is being tried.
bool safeApply(const NetConfig& next, const char* source, String& err);
bool pending();                 // a change is being tried
uint32_t pendingLeft();         // seconds until it is reverted
void pendingJson(JsonObject o); // {"active","left","outcome":"kept"|"reverted"|"","source"}

// ---- (1.0.2) radio, time ---------------------------------------------------------------------
void applyRadio();     // TX power and modem sleep from config::net()
void bleStarting();    // NimBLE is about to start: modem sleep is required from now on
bool sleepForced();
// (1.16.3) a Core2 whose display is dark and saving: Wi-Fi modem sleep too (it stays connected, answers a little later)
void darkSave(bool on);    // ... and it is
void applyTime();      // TZ + NTP servers + interval from config::timeCfg(); restarts SNTP
uint32_t lastSync();   // Unix time of the last NTP sync, 0 = none since boot
uint32_t syncCount();
// Local time of a UTC epoch in the configured zone and formats: "28.11.2026 14:03:05".
String formatLocal(uint32_t t);
int32_t localOffset(uint32_t t);   // local - UTC, seconds, at t

// What the station has now: IP, mask, gateway, DNS, RSSI, channel, BSSID, MAC, TX power.
void statusJson(JsonObject o);

// Wi-Fi scan. scanStart() is asynchronous; scanGet() returns false while still running.
bool scanStart();
bool scanRunning();
// Fills an array of {"ssid","rssi","secure","ch"} (strongest first, duplicates merged).
bool scanGet(JsonArray out);
// Blocking scan for the CLI (up to ~5 s).
int scanBlocking(JsonArray out);

}  // namespace net
}  // namespace gw
