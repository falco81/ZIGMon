// (Pico) The ESP32 core's ESPmDNS as the gateway uses it, on lwIP's own mDNS responder (pico_mdns.cpp).
#pragma once
#include <Arduino.h>
class MDNSResponder {
 public:
  bool begin(const String& hostName) { return begin(hostName.c_str()); }
  bool begin(const char* hostName);
  void end();
  bool addService(const char* service, const char* proto, uint16_t port);
  bool addServiceTxt(const char* name, const char* proto, const char* key, const char* value);
};
extern MDNSResponder MDNS;
