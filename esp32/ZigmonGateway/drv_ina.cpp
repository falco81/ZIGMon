// ZIGMon ESP32 Gateway - TI INA219 and INA226 current/power monitors (see drv_i2c.h). Portable.
//
// INA219: CONFIG 0x399F (32 V range, ±320 mV shunt, 12-bit, continuous); CAL = trunc(0.04096 /
//   (Current_LSB x R_shunt)); bus voltage = (reg >> 3) x 4 mV; power = reg x 20 x Current_LSB.
// INA226: CONFIG 0x4527 (16 averages, 1.1 ms conversions, continuous); CAL = trunc(0.00512 /
//   (Current_LSB x R_shunt)); bus voltage = reg x 1.25 mV; power = reg x 25 x Current_LSB.
// Current = the signed current register x Current_LSB. Current_LSB = the largest current expected / 2^15,
// rounded up to a 1-2-5 step (Adafruit's 32 V / 2 A setup: 0.1 Ω, 100 µA, CAL 4096).
#include <math.h>

#include "drv_chips.h"

namespace gw {
namespace drv {

uint16_t ina219Cal(float lsb, float r) {
  double c = 0.04096 / ((double)lsb * (double)r) * (1 + 1e-6);   // 1e-6: the float inputs' rounding
  return c >= 65535 ? 0xFFFE : (uint16_t)c & 0xFFFE;   // bit 0 is read-only
}
uint16_t ina226Cal(float lsb, float r) {
  double c = 0.00512 / ((double)lsb * (double)r) * (1 + 1e-6);
  return c >= 32767 ? 0x7FFF : (uint16_t)c;            // 15 bits
}
float ina219BusV(uint16_t reg) { return (float)(reg >> 3) * 0.004f; }
float ina226BusV(uint16_t reg) { return (float)reg * 0.00125f; }
float inaCurrent(uint16_t reg, float lsb) { return (float)(int16_t)reg * lsb; }
float ina219Power(uint16_t reg, float lsb) { return (float)reg * 20.0f * lsb; }
float ina226Power(uint16_t reg, float lsb) { return (float)reg * 25.0f * lsb; }

float inaCurrentLsb(float maxAmp) {
  if (!(maxAmp > 0)) maxAmp = 1;
  double raw = (double)maxAmp / 32768.0;
  double dec = pow(10.0, floor(log10(raw)));
  const double steps[] = {1, 2, 5, 10};
  for (double s : steps)
    if (raw <= s * dec * 1.0000001) return (float)(s * dec);
  return (float)(10 * dec);
}

namespace chip {

bool inaInit(Bus& b, Dev& d, const char** why) {
  bool is226 = d.kind == K_INA226;
  if (!(d.shuntOhm > 0)) d.shuntOhm = 0.1f;
  if (!(d.maxAmp > 0)) d.maxAmp = is226 ? 8.0f : 3.2f;
  d.currentLsb = inaCurrentLsb(d.maxAmp);
  d.inaCal = is226 ? ina226Cal(d.currentLsb, d.shuntOhm) : ina219Cal(d.currentLsb, d.shuntOhm);
  if (!writeReg16(b, d.addr, 0x00, is226 ? 0x4527 : 0x399F, true)) { *why = "no answer"; return false; }
  if (!writeReg16(b, d.addr, 0x05, d.inaCal, true)) { *why = "calibration not written"; return false; }
  return true;
}

int32_t inaStart(Bus& b, Dev& d) { return 0; }   // continuous

bool inaRead(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why) {
  uint16_t bus, cur, pw, cal;
  // the calibration register is lost on a brown-out of the chip: written again when it is
  if (readReg16(b, d.addr, 0x05, &cal, true) && cal != d.inaCal) writeReg16(b, d.addr, 0x05, d.inaCal, true);
  if (!readReg16(b, d.addr, 0x02, &bus, true) || !readReg16(b, d.addr, 0x04, &cur, true) ||
      !readReg16(b, d.addr, 0x03, &pw, true)) {
    *why = "no answer";
    return false;
  }
  bool is226 = d.kind == K_INA226;
  if (!is226 && (bus & 0x01)) { *why = "overflow (more current than the range)"; return false; }
  v[Q_VOLT] = is226 ? ina226BusV(bus) : ina219BusV(bus);
  v[Q_CURR] = inaCurrent(cur, d.currentLsb);
  v[Q_POWER] = is226 ? ina226Power(pw, d.currentLsb) : ina219Power(pw, d.currentLsb);
  *mask = (uint16_t)((1u << Q_VOLT) | (1u << Q_CURR) | (1u << Q_POWER));
  return true;
}

}  // namespace chip
}  // namespace drv
}  // namespace gw
