// stub: Arduino core 3.x WiFiClientSecure (NetworkClientSecure), the calls the firmware uses (PROTOCOL.md 15)
#pragma once
#include "WiFiClient.h"
class WiFiClientSecure : public WiFiClient {
 public:
  WiFiClientSecure();
  ~WiFiClientSecure();
  int connect(const char* host, uint16_t port, int32_t timeout_ms) override;
  void setInsecure();
  void setHandshakeTimeout(unsigned long handshake_timeout_s);
  bool verify(const char* fingerprint, const char* domain_name);   // (1.12.0) the audio module's pin
};
