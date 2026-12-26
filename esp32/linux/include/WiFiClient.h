// stub: Arduino core 3.x WiFiClient (NetworkClient), the calls the firmware uses (PROTOCOL.md 15's notice)
#pragma once
#include "Arduino.h"
class WiFiClient : public Stream {
 public:
  WiFiClient();
  virtual ~WiFiClient();
  virtual int connect(const char* host, uint16_t port, int32_t timeout_ms);
  size_t write(uint8_t) override;
  size_t write(const uint8_t* buf, size_t size) override;
  using Print::write;
  int available() override;
  int read() override;
  virtual int read(uint8_t* buf, size_t size);
  int peek() override;
  virtual void stop();
  virtual uint8_t connected();
  void setTimeout(unsigned long timeout_ms);
};
