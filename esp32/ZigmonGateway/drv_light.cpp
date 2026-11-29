// ZIGMon ESP32 Gateway - ROHM BH1750 and Vishay VEML7700 light sensors (see drv_i2c.h). Portable.
//
// BH1750: power on (0x01), one-time high resolution mode (0x20), 180 ms, 2 bytes; lux = count / 1.2
//   (datasheet: 0x8390 = 33680 counts -> 28067 lx).
// VEML7700: ALS_CONF (0x00) = 0x1000: gain 1/8, integration 100 ms, on; ALS (0x04) little endian. At
//   that setting one count is 0.4608 lx (Vishay's resolution table: 0.0036 lx at gain 2 and 800 ms,
//   x2 for each halving of the time, x16 for gain 1/8); above 1000 lx Vishay's correction polynomial
//   (app note "Designing the VEML7700 into an application") is applied.
#include "drv_chips.h"

namespace gw {
namespace drv {

float bh1750Lux(uint16_t raw) { return (float)raw / 1.2f; }

float veml7700Lux(uint16_t raw) {
  double x = (double)raw * 0.4608;
  if (x > 1000.0) x = 6.0135e-13 * x * x * x * x - 9.3924e-9 * x * x * x + 8.1488e-5 * x * x + 1.0023 * x;
  return (float)x;
}

namespace chip {

bool lightInit(Bus& b, Dev& d, const char** why) {
  if (d.kind == K_BH1750) {
    uint8_t c = 0x01;
    if (!b.write(d.addr, &c, 1)) { *why = "no answer"; return false; }
    return true;
  }
  if (!writeReg16(b, d.addr, 0x00, 0x1000, false)) { *why = "no answer"; return false; }
  b.delayMs(5);
  return true;
}

int32_t lightStart(Bus& b, Dev& d) {
  if (d.kind == K_BH1750) {
    uint8_t c = 0x20;
    return b.write(d.addr, &c, 1) ? 180 : -1;
  }
  return 0;   // VEML7700: measures all the time
}

bool lightRead(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why) {
  uint16_t raw;
  if (d.kind == K_BH1750) {
    uint8_t r[2];
    if (!b.read(d.addr, r, 2)) { *why = "no answer"; return false; }
    raw = (uint16_t)((r[0] << 8) | r[1]);
    v[Q_LUX] = bh1750Lux(raw);
  } else {
    if (!readReg16(b, d.addr, 0x04, &raw, false)) { *why = "no answer"; return false; }
    v[Q_LUX] = veml7700Lux(raw);
  }
  *mask = (uint16_t)(1u << Q_LUX);
  return true;
}

}  // namespace chip
}  // namespace drv
}  // namespace gw
