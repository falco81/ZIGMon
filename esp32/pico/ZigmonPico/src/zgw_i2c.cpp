// (Pico) zgw_i2c.h
#include "zgw_i2c.h"

ZgwI2c ZgwWire;

int ZgwI2c::block(int sda, int scl) {
  if (sda < 0 || scl < 0 || sda > 29 || scl > 29) return -1;
  // the RP2350's GPIO function table: I2C0 SDA on GPIO 4k, SCL on 4k+1; I2C1 SDA on 4k+2, SCL on 4k+3
  if (scl != sda + 1) return -1;
  if (sda % 4 == 0) return 0;
  if (sda % 4 == 2) return 1;
  return -1;
}
bool ZgwI2c::begin(int sda, int scl, uint32_t hz) {
  int b = block(sda, scl);
  if (b < 0) return false;
  bus_ = b;
  TwoWire& t = w();
  t.setSDA((pin_size_t)sda);
  t.setSCL((pin_size_t)scl);
  t.setClock(hz ? hz : 100000);
  t.begin();
  return true;
}
void ZgwI2c::end() { w().end(); }
void ZgwI2c::setTimeOut(uint16_t ms) { w().setTimeout(ms, true); }
