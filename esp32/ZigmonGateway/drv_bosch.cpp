// ZIGMon ESP32 Gateway - Bosch BME280 / BMP280 / BME680 (see drv_i2c.h). Portable.
//
// BME280 / BMP280: the datasheets' 32-bit (temperature, humidity) and 64-bit (pressure) integer
// compensation, section 4.2.3 of BST-BME280-DS002 (BMP280: 3.11.3 of BST-BMP280-DS001), forced mode,
// oversampling x1 (a reading every interval, nothing running between).
// BME680: Bosch's floating point compensation (BST-BME680-DS001 section 3.3 and Bosch's BME68x
// reference code), forced mode with one heater step (320 °C for 100 ms) for the gas resistance.
#include <math.h>
#include <string.h>

#include "drv_chips.h"

namespace gw {
namespace drv {

// ---- BME280 / BMP280 -------------------------------------------------------------------------------
int32_t bme280Temp(const Bme280Cal& c, int32_t adcT, int32_t* tFine) {
  int32_t var1 = ((((adcT >> 3) - ((int32_t)c.t1 << 1))) * ((int32_t)c.t2)) >> 11;
  int32_t var2 = (((((adcT >> 4) - ((int32_t)c.t1)) * ((adcT >> 4) - ((int32_t)c.t1))) >> 12) * ((int32_t)c.t3)) >> 14;
  *tFine = var1 + var2;
  return (*tFine * 5 + 128) >> 8;
}

uint32_t bme280Press(const Bme280Cal& c, int32_t adcP, int32_t tFine) {
  int64_t var1 = ((int64_t)tFine) - 128000;
  int64_t var2 = var1 * var1 * (int64_t)c.p6;
  var2 = var2 + ((var1 * (int64_t)c.p5) * 131072);              // << 17
  var2 = var2 + (((int64_t)c.p4) * 34359738368LL);              // << 35
  var1 = ((var1 * var1 * (int64_t)c.p3) >> 8) + ((var1 * (int64_t)c.p2) * 4096);    // << 12
  var1 = (((((int64_t)1) << 47) + var1) * ((int64_t)c.p1)) >> 33;
  if (var1 == 0) return 0;   // avoid a division by zero
  int64_t p = 1048576 - adcP;
  p = (((p * 2147483648LL) - var2) * 3125) / var1;              // << 31
  var1 = (((int64_t)c.p9) * (p >> 13) * (p >> 13)) >> 25;
  var2 = (((int64_t)c.p8) * p) >> 19;
  p = ((p + var1 + var2) >> 8) + (((int64_t)c.p7) * 16);       // << 4
  return (uint32_t)p;
}

uint32_t bme280Hum(const Bme280Cal& c, int32_t adcH, int32_t tFine) {
  int32_t v = tFine - ((int32_t)76800);
  v = (((((adcH << 14) - (((int32_t)c.h4) * 1048576) - (((int32_t)c.h5) * v)) + ((int32_t)16384)) >> 15) *
       (((((((v * ((int32_t)c.h6)) >> 10) * (((v * ((int32_t)c.h3)) >> 11) + ((int32_t)32768))) >> 10) + ((int32_t)2097152)) *
             ((int32_t)c.h2) + 8192) >> 14));
  v = (v - (((((v >> 15) * (v >> 15)) >> 7) * ((int32_t)c.h1)) >> 4));
  v = v < 0 ? 0 : v;
  v = v > 419430400 ? 419430400 : v;
  return (uint32_t)(v >> 12);
}

static int16_t s16(const uint8_t* p) { return (int16_t)(uint16_t)(p[0] | (p[1] << 8)); }
static uint16_t u16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

void bme280ParseCal(const uint8_t a[26], const uint8_t h[7], Bme280Cal* c) {
  c->t1 = u16(a + 0);
  c->t2 = s16(a + 2);
  c->t3 = s16(a + 4);
  c->p1 = u16(a + 6);
  c->p2 = s16(a + 8);
  c->p3 = s16(a + 10);
  c->p4 = s16(a + 12);
  c->p5 = s16(a + 14);
  c->p6 = s16(a + 16);
  c->p7 = s16(a + 18);
  c->p8 = s16(a + 20);
  c->p9 = s16(a + 22);
  c->h1 = a[25];
  c->h2 = s16(h + 0);
  c->h3 = h[2];
  c->h4 = (int16_t)(((int16_t)(int8_t)h[3] * 16) | (h[4] & 0x0F));
  c->h5 = (int16_t)(((int16_t)(int8_t)h[5] * 16) | (h[4] >> 4));
  c->h6 = (int8_t)h[6];
}

// ---- BME680 ------------------------------------------------------------------------------------------
float bme680Temp(const Bme680Cal& c, uint32_t adcT, float* tFine) {
  float var1 = (((float)adcT / 16384.0f) - ((float)c.t1 / 1024.0f)) * (float)c.t2;
  float x = ((float)adcT / 131072.0f) - ((float)c.t1 / 8192.0f);
  float var2 = (x * x) * ((float)c.t3 * 16.0f);
  *tFine = var1 + var2;
  return *tFine / 5120.0f;
}

float bme680Press(const Bme680Cal& c, uint32_t adcP, float tFine) {
  float var1 = (tFine / 2.0f) - 64000.0f;
  float var2 = var1 * var1 * ((float)c.p6 / 131072.0f);
  var2 = var2 + (var1 * (float)c.p5 * 2.0f);
  var2 = (var2 / 4.0f) + ((float)c.p4 * 65536.0f);
  var1 = ((((float)c.p3 * var1 * var1) / 16384.0f) + ((float)c.p2 * var1)) / 524288.0f;
  var1 = (1.0f + (var1 / 32768.0f)) * (float)c.p1;
  float p = 1048576.0f - (float)adcP;
  if ((int)var1 == 0) return 0;
  p = (((p - (var2 / 4096.0f)) * 6250.0f) / var1);
  var1 = ((float)c.p9 * p * p) / 2147483648.0f;
  var2 = p * ((float)c.p8 / 32768.0f);
  float var3 = (p / 256.0f) * (p / 256.0f) * (p / 256.0f) * ((float)c.p10 / 131072.0f);
  return p + (var1 + var2 + var3 + ((float)c.p7 * 128.0f)) / 16.0f;
}

float bme680Hum(const Bme680Cal& c, uint16_t adcH, float tFine) {
  float t = tFine / 5120.0f;
  float var1 = (float)adcH - (((float)c.h1 * 16.0f) + (((float)c.h3 / 2.0f) * t));
  float var2 = var1 * (((float)c.h2 / 262144.0f) * (1.0f + (((float)c.h4 / 16384.0f) * t) + (((float)c.h5 / 1048576.0f) * t * t)));
  float var3 = (float)c.h6 / 16384.0f;
  float var4 = (float)c.h7 / 2097152.0f;
  float h = var2 + ((var3 + (var4 * t)) * var2 * var2);
  return h > 100.0f ? 100.0f : h < 0.0f ? 0.0f : h;
}

float bme680Gas(const Bme680Cal& c, uint16_t adcG, uint8_t range) {
  static const float k1[16] = {1, 1, 1, 1, 1, 0.99f, 1, 0.992f, 1, 1, 0.998f, 0.995f, 1, 0.99f, 1, 1};
  static const float k2[16] = {8000000.0f, 4000000.0f, 2000000.0f, 1000000.0f, 499500.4995f, 248262.1648f,
                               125000.0f,  63004.03226f, 31281.28128f, 15625.0f, 7812.5f, 3906.25f,
                               1953.125f,  976.5625f,    488.28125f,   244.140625f};
  range &= 0x0F;
  float var1 = (1340.0f + (5.0f * (float)c.rangeSwErr)) * k1[range];
  float denom = (float)adcG - 512.0f + var1;
  if (denom <= 0) return 0;
  return var1 * k2[range] / denom;
}

uint8_t bme680HeaterRes(const Bme680Cal& c, float targetC, float ambientC) {
  if (targetC > 400) targetC = 400;
  float var1 = ((float)c.gh1 / 16.0f) + 49.0f;
  float var2 = (((float)c.gh2 / 32768.0f) * 0.0005f) + 0.00235f;
  float var3 = (float)c.gh3 / 1024.0f;
  float var4 = var1 * (1.0f + (var2 * targetC));
  float var5 = var4 + (var3 * ambientC);
  float r = 3.4f * ((var5 * (4.0f / (4.0f + (float)c.resHeatRange)) * (1.0f / (1.0f + ((float)c.resHeatVal * 0.002f)))) - 25);
  return r < 0 ? 0 : r > 255 ? 255 : (uint8_t)r;
}

void bme680ParseCal(const uint8_t a[25], const uint8_t b[16], uint8_t r00, uint8_t r02, uint8_t r04, Bme680Cal* c) {
  // a: 0x89..0xA1, b: 0xE1..0xF0 (Bosch's BME68x register map)
  c->t2 = s16(a + 1);         // 0x8A
  c->t3 = (int8_t)a[3];       // 0x8C
  c->p1 = u16(a + 5);         // 0x8E
  c->p2 = s16(a + 7);         // 0x90
  c->p3 = (int8_t)a[9];       // 0x92
  c->p4 = s16(a + 11);        // 0x94
  c->p5 = s16(a + 13);        // 0x96
  c->p7 = (int8_t)a[15];      // 0x98
  c->p6 = (int8_t)a[16];      // 0x99
  c->p8 = s16(a + 19);        // 0x9C
  c->p9 = s16(a + 21);        // 0x9E
  c->p10 = a[23];             // 0xA0
  c->h2 = (uint16_t)((b[0] << 4) | (b[1] >> 4));     // 0xE1, 0xE2[7:4]
  c->h1 = (uint16_t)((b[2] << 4) | (b[1] & 0x0F));   // 0xE3, 0xE2[3:0]
  c->h3 = (int8_t)b[3];
  c->h4 = (int8_t)b[4];
  c->h5 = (int8_t)b[5];
  c->h6 = b[6];
  c->h7 = (int8_t)b[7];
  c->t1 = u16(b + 8);         // 0xE9
  c->gh2 = s16(b + 10);       // 0xEB
  c->gh1 = (int8_t)b[12];     // 0xED
  c->gh3 = (int8_t)b[13];     // 0xEE
  c->resHeatVal = (int8_t)r00;
  c->resHeatRange = (uint8_t)((r02 >> 4) & 0x03);
  c->rangeSwErr = (int8_t)(((int8_t)r04) >> 4);
}

namespace chip {

bool boschInit(Bus& b, Dev& d, const char** why) {
  uint8_t id = 0;
  if (!readReg(b, d.addr, 0xD0, &id, 1)) { *why = "no answer"; return false; }
  bool is680 = d.kind == K_BME680, is280 = d.kind == K_BME280;
  if (is680 ? id != 0x61 : is280 ? id != 0x60 : !(id == 0x58 || id == 0x56 || id == 0x57)) {
    *why = id == 0x60 ? "this is a BME280" : id == 0x58 ? "this is a BMP280" : id == 0x61 ? "this is a BME680" : "wrong chip id";
    return false;
  }
  if (!writeReg8(b, d.addr, 0xE0, 0xB6)) { *why = "reset failed"; return false; }   // soft reset
  b.delayMs(is680 ? 10 : 3);
  if (is680) {
    uint8_t a[25], c2[16], r00 = 0, r02 = 0, r04 = 0;
    if (!readReg(b, d.addr, 0x89, a, 25) || !readReg(b, d.addr, 0xE1, c2, 16) || !readReg(b, d.addr, 0x00, &r00, 1) ||
        !readReg(b, d.addr, 0x02, &r02, 1) || !readReg(b, d.addr, 0x04, &r04, 1)) {
      *why = "calibration not read";
      return false;
    }
    bme680ParseCal(a, c2, r00, r02, r04, &d.cal.b68);
    // humidity x1; gas: 100 ms (25 x 4) at 320 °C, heater step 0
    if (!writeReg8(b, d.addr, 0x72, 0x01) || !writeReg8(b, d.addr, 0x64, 0x59) || !writeReg8(b, d.addr, 0x71, 0x10)) {
      *why = "configuration failed";
      return false;
    }
    return true;
  }
  uint8_t a[26], h[7] = {0};
  if (!readReg(b, d.addr, 0x88, a, 26) || (is280 && !readReg(b, d.addr, 0xE1, h, 7))) {
    *why = "calibration not read";
    return false;
  }
  bme280ParseCal(a, h, &d.cal.bme);
  if (!writeReg8(b, d.addr, 0xF5, 0x00)) { *why = "configuration failed"; return false; }   // no filter
  return true;
}

int32_t boschStart(Bus& b, Dev& d) {
  if (d.kind == K_BME680) {
    uint8_t heat = bme680HeaterRes(d.cal.b68, 320.0f, d.lastT);
    // temperature x2, pressure x1, forced
    if (!writeReg8(b, d.addr, 0x5A, heat) || !writeReg8(b, d.addr, 0x74, (2 << 5) | (1 << 2) | 1)) return -1;
    return 160;
  }
  if (d.kind == K_BME280 && !writeReg8(b, d.addr, 0xF2, 0x01)) return -1;   // humidity x1 (before ctrl_meas)
  if (!writeReg8(b, d.addr, 0xF4, (1 << 5) | (1 << 2) | 1)) return -1;      // temperature x1, pressure x1, forced
  return 12;
}

bool boschRead(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why) {
  if (d.kind == K_BME680) {
    uint8_t r[15];
    if (!readReg(b, d.addr, 0x1D, r, 15)) { *why = "no answer"; return false; }
    if (!(r[0] & 0x80)) { *why = "no new data"; return false; }
    uint32_t adcP = ((uint32_t)r[2] << 12) | ((uint32_t)r[3] << 4) | (r[4] >> 4);
    uint32_t adcT = ((uint32_t)r[5] << 12) | ((uint32_t)r[6] << 4) | (r[7] >> 4);
    uint16_t adcH = (uint16_t)((r[8] << 8) | r[9]);
    uint16_t adcG = (uint16_t)((r[13] << 2) | (r[14] >> 6));
    uint8_t range = r[14] & 0x0F;
    float tf;
    v[Q_TEMP] = bme680Temp(d.cal.b68, adcT, &tf);
    d.lastT = v[Q_TEMP];
    v[Q_PRESS] = bme680Press(d.cal.b68, adcP, tf) / 100.0f;
    v[Q_HUM] = bme680Hum(d.cal.b68, adcH, tf);
    *mask = (uint16_t)((1u << Q_TEMP) | (1u << Q_PRESS) | (1u << Q_HUM));
    if ((r[14] & 0x20) && (r[14] & 0x10)) {   // gas valid, heater stable
      v[Q_GAS] = bme680Gas(d.cal.b68, adcG, range) / 1000.0f;
      *mask |= (uint16_t)(1u << Q_GAS);
    }
    return true;
  }
  bool hum = d.kind == K_BME280;
  uint8_t r[8];
  if (!readReg(b, d.addr, 0xF7, r, hum ? 8 : 6)) { *why = "no answer"; return false; }
  int32_t adcP = (int32_t)(((uint32_t)r[0] << 12) | ((uint32_t)r[1] << 4) | (r[2] >> 4));
  int32_t adcT = (int32_t)(((uint32_t)r[3] << 12) | ((uint32_t)r[4] << 4) | (r[5] >> 4));
  if (adcT == 0x80000) { *why = "no measurement yet"; return false; }
  int32_t tf;
  v[Q_TEMP] = (float)bme280Temp(d.cal.bme, adcT, &tf) / 100.0f;
  v[Q_PRESS] = (float)bme280Press(d.cal.bme, adcP, tf) / 25600.0f;   // Q24.8 Pa -> hPa
  *mask = (uint16_t)((1u << Q_TEMP) | (1u << Q_PRESS));
  if (hum) {
    int32_t adcH = (int32_t)((r[6] << 8) | r[7]);
    if (adcH != 0x8000) {
      v[Q_HUM] = (float)bme280Hum(d.cal.bme, adcH, tf) / 1024.0f;
      *mask |= (uint16_t)(1u << Q_HUM);
    }
  }
  return true;
}

}  // namespace chip
}  // namespace drv
}  // namespace gw
