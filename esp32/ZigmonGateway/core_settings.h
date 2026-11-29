// ZIGMon ESP32 Gateway - settings sections as JSON (1.0.2): one get and one validate-and-apply
// function per section, shared by the web UI (/api/net, /api/time, /api/wifi) and, from 1.0.3,
// by ZIGMon's remote configuration. The checks themselves are portable (core_netcfg.h).
//
// Every *Set() takes a partial object: a missing key keeps its current value. It returns 0, or
// the HTTP status to answer (400 bad input, 409 another network change is being tried) with
// err. Changes to Wi-Fi, the address, DNS or the TX power go through the safe apply
// (net::safeApply): tried, saved once connected, reverted after 60 s otherwise.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

namespace gw {
namespace settings {

// "network": mode dhcp|static, ip, mask, gw, dns_mode auto|manual, dns1, dns2, hostname,
// tx_power ("auto" or dBm), power_save, http_redirect. (Ethernet) GET adds "eth" (core_eth.h,
// netJson); POST {"eth":{...}} alone sets Ethernet's section instead (eth::settingsSet).
void netGet(JsonObject o);
int netSet(JsonObjectConst in, const char* source, String& err);

// "time": ntp [3 names], ntp_interval (min), tz (POSIX or a preset name), date dmy|mdy|ymd, h12.
void timeGet(JsonObject o);
int timeSet(JsonObjectConst in, const char* source, String& err);

// "wifi": ssid, password ("" keeps the stored one for the same network), open (true = no
// password).
int wifiSet(JsonObjectConst in, const char* source, String& err);

// (1.3.0) The Wi-Fi mode "off" | "client" | "sniffer" (core_wifimode.h): checked by its safety rules (Off
// only while Ethernet has an address), a priority change by the safe apply. Also {"mode":...} in POST
// /api/wifi and ZIGMon's section "wifi". wifiModeJson: {"mode","radio","chip","off_ok","off_why",
// "sniffer_ok","sniffer_why","sniffer_kind":"hop"|"same"|""}.
int wifiModeSet(const char* mode, const char* source, String& err);
void wifiModeJson(JsonObject o);

// The display settings every page needs: {"date","h12","tz_off"}.
void formatJson(JsonObject o);

}  // namespace settings
}  // namespace gw
