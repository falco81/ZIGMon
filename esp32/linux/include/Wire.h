// stub: the Arduino core for ESP32 3.x Wire.h (TwoWire; the calls mod_i2c.cpp makes, same signatures)
#pragma once
#include "Arduino.h"

class TwoWire : public Stream {
 public:
  explicit TwoWire(uint8_t bus_num);
  bool begin(int sda, int scl, uint32_t frequency = 0);
  bool end();
  bool setClock(uint32_t frequency);
  void setTimeOut(uint16_t timeOutMillis);
  void beginTransmission(uint8_t address);
  uint8_t endTransmission(bool sendStop);
  uint8_t endTransmission();
  size_t requestFrom(uint8_t address, size_t size, bool sendStop);
  uint8_t requestFrom(uint8_t address, uint8_t size);
  size_t write(uint8_t) override;
  size_t write(const uint8_t*, size_t) override;
  int available() override;
  int read() override;
  int peek() override;
  void flush() override;
  using Print::write;
};
extern TwoWire Wire;
extern TwoWire Wire1;
