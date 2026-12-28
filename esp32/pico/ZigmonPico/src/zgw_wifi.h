// (Pico) The ESP32 core's WiFi object (WiFiSTA, WiFiScan, WiFiGeneric) as the gateway calls it, over arduino-pico's
// CYW43439 WiFi. zgw_pico.h names this one WiFi for the gateway's files; the core's own stays ::WiFi underneath.
#pragma once
#include <Arduino.h>
#include <WiFi.h>

typedef enum { WIFI_MODE_NULL = 0, WIFI_MODE_STA, WIFI_MODE_AP, WIFI_MODE_APSTA } wifi_mode_t;
typedef enum { WIFI_AUTH_OPEN = 0, WIFI_AUTH_WEP, WIFI_AUTH_WPA_PSK, WIFI_AUTH_WPA2_PSK, WIFI_AUTH_WPA_WPA2_PSK,
               WIFI_AUTH_ENTERPRISE, WIFI_AUTH_WPA3_PSK, WIFI_AUTH_WPA2_WPA3_PSK } wifi_auth_mode_t;
#ifndef WIFI_SCAN_RUNNING
#define WIFI_SCAN_RUNNING (-1)
#define WIFI_SCAN_FAILED (-2)
#endif
typedef enum {
  WIFI_POWER_21dBm = 84, WIFI_POWER_20_5dBm = 82, WIFI_POWER_20dBm = 80, WIFI_POWER_19_5dBm = 78,
  WIFI_POWER_19dBm = 76, WIFI_POWER_18_5dBm = 74, WIFI_POWER_17dBm = 68, WIFI_POWER_15dBm = 60,
  WIFI_POWER_13dBm = 52, WIFI_POWER_11dBm = 44, WIFI_POWER_8_5dBm = 34, WIFI_POWER_7dBm = 28,
  WIFI_POWER_5dBm = 20, WIFI_POWER_2dBm = 8, WIFI_POWER_MINUS_1dBm = -4
} wifi_power_t;

class ZgwWiFiClass {
 public:
  bool mode(int m);
  bool setHostname(const char* hostname);
  const char* getHostname();
  void persistent(bool) {}
  bool setSleep(bool enabled);
  bool setAutoReconnect(bool) { return true; }   // the CYW43 driver rejoins by itself
  wl_status_t begin(const char* ssid, const char* passphrase = NULL, int32_t channel = 0, const uint8_t* bssid = NULL,
                    bool connect = true);
  bool config(IPAddress local_ip, IPAddress gateway, IPAddress subnet, IPAddress dns1 = (uint32_t)0x00000000,
              IPAddress dns2 = (uint32_t)0x00000000);
  bool disconnect(bool wifioff = false, bool eraseap = false, unsigned long timeoutLength = 100);
  bool reconnect();
  wl_status_t status();
  bool isConnected() { return status() == WL_CONNECTED; }
  IPAddress localIP();
  IPAddress subnetMask();
  IPAddress gatewayIP();
  IPAddress dnsIP(uint8_t dns_no = 0);
  String macAddress();
  uint8_t* macAddress(uint8_t* mac);
  String BSSIDstr();
  uint8_t* BSSID(uint8_t* bssid = nullptr);
  int32_t channel();
  bool setTxPower(wifi_power_t power);
  wifi_power_t getTxPower();
  String SSID() const;
  int8_t RSSI();
  int16_t scanNetworks(bool async = false, bool show_hidden = false, bool passive = false, uint32_t max_ms_per_chan = 300,
                       uint8_t channel = 0, const char* ssid = nullptr, const uint8_t* bssid = nullptr);
  int16_t scanComplete();
  void scanDelete();
  String SSID(uint8_t networkItem);
  int32_t RSSI(uint8_t networkItem);
  wifi_auth_mode_t encryptionType(uint8_t networkItem);
  int32_t channel(uint8_t networkItem);
  String BSSIDstr(uint8_t networkItem);
};
extern ZgwWiFiClass ZgwWiFi;
