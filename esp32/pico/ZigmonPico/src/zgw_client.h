// (Pico) The ESP32 core's WiFiClient and WiFiClientSecure (NetworkClient, mbedTLS) as the gateway uses them, on
// zgw_sockets and Mbed TLS: arduino-pico's own clients are lwIP's and BearSSL's, with other calls (no verify() of a
// SHA-256 pin, no setHandshakeTimeout). zgw_pico.h names these WiFiClient and WiFiClientSecure for the gateway's files.
#pragma once
#include <Arduino.h>

class ZgwWiFiClient : public Stream {
 public:
  ZgwWiFiClient();
  virtual ~ZgwWiFiClient();
  virtual int connect(const char* host, uint16_t port, int32_t timeout_ms);
  int connect(const char* host, uint16_t port) { return connect(host, port, 10000); }
  size_t write(uint8_t) override;
  size_t write(const uint8_t* buf, size_t size) override;
  using Print::write;
  int available() override;
  int read() override;
  virtual int read(uint8_t* buf, size_t size);
  int peek() override;
  void flush() override {}
  virtual void stop();
  virtual uint8_t connected();
  void setTimeout(unsigned long timeout_ms);
  int fd() const;
};

class ZgwWiFiClientSecure : public ZgwWiFiClient {
 public:
  ZgwWiFiClientSecure();
  ~ZgwWiFiClientSecure();
  int connect(const char* host, uint16_t port, int32_t timeout_ms) override;
  void setInsecure();
  void setHandshakeTimeout(unsigned long handshake_timeout_s);
  bool verify(const char* fingerprint, const char* domain_name);
};
