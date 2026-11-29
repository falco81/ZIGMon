// ZIGMon ESP32 Gateway - ASAIR AHT20 (see drv_i2c.h). Portable.
//
// The datasheet's sequence: the status byte (bit 3: calibrated; else 0xBE 0x08 0x00 initialises it),
// trigger 0xAC 0x33 0x00, 80 ms, then 7 bytes: status (bit 7 busy), 20 bits of humidity, 20 bits of
// temperature, CRC-8 (0x31, init 0xFF) over the first six.
#include "drv_chips.h"

namespace gw {
namespace drv {

float aht20Hum(uint32_t raw20) { return (float)raw20 * 100.0f / 1048576.0f; }
float aht20Temp(uint32_t raw20) { return (float)raw20 * 200.0f / 1048576.0f - 50.0f; }

namespace chip {

bool ahtInit(Bus& b, Dev& d, const char** why) {
  uint8_t st = 0;
  if (!b.read(d.addr, &st, 1)) { *why = "no answer"; return false; }
  if (!(st & 0x08)) {
    const uint8_t c[3] = {0xBE, 0x08, 0x00};
    if (!b.write(d.addr, c, 3)) { *why = "initialisation failed"; return false; }
    b.delayMs(10);
  }
  return true;
}

int32_t ahtStart(Bus& b, Dev& d) {
  const uint8_t c[3] = {0xAC, 0x33, 0x00};
  return b.write(d.addr, c, 3) ? 85 : -1;
}

bool ahtRead(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why) {
  uint8_t r[7];
  if (!b.read(d.addr, r, 7)) { *why = "no answer"; return false; }
  if (r[0] & 0x80) { *why = "still measuring"; return false; }
  if (crc8Sensirion(r, 6) != r[6]) { *why = "CRC error"; return false; }
  uint32_t h = ((uint32_t)r[1] << 12) | ((uint32_t)r[2] << 4) | (r[3] >> 4);
  uint32_t t = (((uint32_t)r[3] & 0x0F) << 16) | ((uint32_t)r[4] << 8) | r[5];
  v[Q_HUM] = aht20Hum(h);
  v[Q_TEMP] = aht20Temp(t);
  *mask = (uint16_t)((1u << Q_TEMP) | (1u << Q_HUM));
  return true;
}

}  // namespace chip
}  // namespace drv
}  // namespace gw
