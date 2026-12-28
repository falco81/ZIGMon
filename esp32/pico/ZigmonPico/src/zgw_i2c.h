// (Pico) The ESP32 core's Wire.begin(sda, scl, hz) on the RP2350: its two I2C blocks each take fixed pins (I2C0: SDA
// 0/4/8/12/16/20, SCL 1/5/9/13/17/21; I2C1: SDA 2/6/10/14/18/26, SCL 3/7/11/15/19/27), so the pins choose Wire or Wire1.
// mod_i2c.cpp calls this one Wire on the Pico.
#pragma once
#include <Arduino.h>
#include <Wire.h>

class ZgwI2c {
 public:
  bool begin(int sda, int scl, uint32_t hz);   // false when the two pins are not one block's SDA and SCL
  void end();
  void setTimeOut(uint16_t ms);
  void beginTransmission(uint8_t addr) { w().beginTransmission(addr); }
  size_t write(const uint8_t* d, size_t n) { return w().write(d, n); }
  size_t write(uint8_t b) { return w().write(b); }
  uint8_t endTransmission(bool stop = true) { return w().endTransmission(stop); }
  size_t requestFrom(uint8_t addr, size_t n, bool stop = true) { return w().requestFrom(addr, n, stop); }
  int read() { return w().read(); }
  int available() { return w().available(); }
  static int block(int sda, int scl);          // 0, 1, or -1 when not a pair
 private:
  TwoWire& w() { return bus_ == 1 ? Wire1 : Wire; }
  int bus_ = 0;
};
extern ZgwI2c ZgwWire;
