// ZIGMon ESP32 Gateway - Sensirion SHT3x, SHT4x, SCD40/SCD41 and SGP40 (see drv_i2c.h). Portable.
//
// Every word they send is followed by its CRC-8 (polynomial 0x31, init 0xFF; datasheet example
// 0xBEEF -> 0x92), checked here.
//   SHT3x  single shot, high repeatability, no clock stretching (0x2400), 15 ms
//   SHT4x  high precision (0xFD), 10 ms
//   SCD4x  periodic measurement (0x21B1): a new value every 5 s; get_data_ready (0xE4B8), read_measurement (0xEC05)
//   SGP40  measure_raw (0x260F) with the humidity and temperature it is compensated with, 30 ms;
//          the raw signal (SRAW ticks) is reported, not Sensirion's VOC index (an algorithm of its own)
#include <math.h>

#include "drv_chips.h"

namespace gw {
namespace drv {

float shtTemp(uint16_t raw) { return -45.0f + 175.0f * (float)raw / 65535.0f; }
float sht3xHum(uint16_t raw) { return 100.0f * (float)raw / 65535.0f; }
float sht4xHum(uint16_t raw) {
  float h = -6.0f + 125.0f * (float)raw / 65535.0f;
  return h < 0 ? 0 : h > 100 ? 100 : h;
}

void sgp40Command(float rh, float t, uint8_t out[8]) {
  if (rh < 0) rh = 0;
  if (rh > 100) rh = 100;
  if (t < -45) t = -45;
  if (t > 130) t = 130;
  uint16_t hT = (uint16_t)(rh * 65535.0f / 100.0f + 0.5f);
  uint16_t tT = (uint16_t)((t + 45.0f) * 65535.0f / 175.0f + 0.5f);
  out[0] = 0x26;
  out[1] = 0x0F;
  out[2] = (uint8_t)(hT >> 8);
  out[3] = (uint8_t)(hT & 0xFF);
  out[4] = crc8Sensirion(out + 2, 2);
  out[5] = (uint8_t)(tT >> 8);
  out[6] = (uint8_t)(tT & 0xFF);
  out[7] = crc8Sensirion(out + 5, 2);
}

namespace chip {

bool sensirionInit(Bus& b, Dev& d, const char** why) {
  if (d.kind == K_SCD4X) {
    // stop a periodic measurement that may run from an earlier boot (it then takes 500 ms), then start one
    writeCmd16(b, d.addr, 0x3F86);
    b.delayMs(500);
    if (!writeCmd16(b, d.addr, 0x21B1)) { *why = "no answer"; return false; }
    d.scdStarted = true;
    return true;
  }
  if (!b.probe(d.addr)) { *why = "no answer"; return false; }
  return true;
}

int32_t sensirionStart(Bus& b, Dev& d) {
  switch (d.kind) {
    case K_SHT3X: return writeCmd16(b, d.addr, 0x2400) ? 16 : -1;
    case K_SHT4X: {
      uint8_t c = 0xFD;
      return b.write(d.addr, &c, 1) ? 10 : -1;
    }
    case K_SCD4X:
      if (!writeCmd16(b, d.addr, 0xE4B8)) return -1;   // get_data_ready_status
      return 2;
    case K_SGP40: {
      uint8_t c[8];
      sgp40Command(d.comp ? d.compRh : 50.0f, d.comp ? d.compT : 25.0f, c);
      return b.write(d.addr, c, 8) ? 32 : -1;
    }
    default: return -1;
  }
}

bool sensirionRead(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why) {
  uint8_t r[9];
  uint16_t w0, w1, w2;
  switch (d.kind) {
    case K_SHT3X:
    case K_SHT4X:
      if (!b.read(d.addr, r, 6)) { *why = "no answer"; return false; }
      if (!word(r, &w0) || !word(r + 3, &w1)) { *why = "CRC error"; return false; }
      v[Q_TEMP] = shtTemp(w0);
      v[Q_HUM] = d.kind == K_SHT3X ? sht3xHum(w1) : sht4xHum(w1);
      *mask = (uint16_t)((1u << Q_TEMP) | (1u << Q_HUM));
      return true;
    case K_SCD4X:
      if (!b.read(d.addr, r, 3)) { *why = "no answer"; return false; }
      if (!word(r, &w0)) { *why = "CRC error"; return false; }
      if ((w0 & 0x07FF) == 0) return true;   // no new measurement yet: nothing (mask 0), not an error
      if (!writeCmd16(b, d.addr, 0xEC05)) { *why = "no answer"; return false; }
      b.delayMs(2);
      if (!b.read(d.addr, r, 9)) { *why = "no answer"; return false; }
      if (!word(r, &w0) || !word(r + 3, &w1) || !word(r + 6, &w2)) { *why = "CRC error"; return false; }
      v[Q_CO2] = (float)w0;
      v[Q_TEMP] = shtTemp(w1);
      v[Q_HUM] = sht3xHum(w2);
      *mask = (uint16_t)((1u << Q_CO2) | (1u << Q_TEMP) | (1u << Q_HUM));
      return true;
    case K_SGP40:
      if (!b.read(d.addr, r, 3)) { *why = "no answer"; return false; }
      if (!word(r, &w0)) { *why = "CRC error"; return false; }
      v[Q_VOC] = (float)w0;
      *mask = (uint16_t)(1u << Q_VOC);
      return true;
    default:
      *why = "not a Sensirion kind";
      return false;
  }
}

}  // namespace chip
}  // namespace drv
}  // namespace gw
