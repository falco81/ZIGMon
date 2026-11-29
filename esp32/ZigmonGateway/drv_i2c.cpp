// ZIGMon ESP32 Gateway - I2C sensor drivers: the bus helpers, the tables, the scan suggestions and
// the dispatch (see drv_i2c.h). Portable.
#include "drv_i2c.h"

#include <string.h>

#include "drv_chips.h"

namespace gw {
namespace drv {

// ---- the bus helpers ---------------------------------------------------------------------------------
bool readReg(Bus& b, uint8_t addr, uint8_t reg, uint8_t* out, size_t n) {
  return b.write(addr, &reg, 1, false) && b.read(addr, out, n);
}

bool writeReg8(Bus& b, uint8_t addr, uint8_t reg, uint8_t v) {
  uint8_t d[2] = {reg, v};
  return b.write(addr, d, 2);
}

bool readReg16(Bus& b, uint8_t addr, uint8_t reg, uint16_t* out, bool bigEndian) {
  uint8_t d[2];
  if (!readReg(b, addr, reg, d, 2)) return false;
  *out = bigEndian ? (uint16_t)((d[0] << 8) | d[1]) : (uint16_t)((d[1] << 8) | d[0]);
  return true;
}

bool writeReg16(Bus& b, uint8_t addr, uint8_t reg, uint16_t v, bool bigEndian) {
  uint8_t d[3] = {reg, (uint8_t)(bigEndian ? v >> 8 : v & 0xFF), (uint8_t)(bigEndian ? v & 0xFF : v >> 8)};
  return b.write(addr, d, 3);
}

bool writeCmd16(Bus& b, uint8_t addr, uint16_t cmd) {
  uint8_t d[2] = {(uint8_t)(cmd >> 8), (uint8_t)(cmd & 0xFF)};
  return b.write(addr, d, 2);
}

uint8_t crc8Sensirion(const uint8_t* data, size_t n) {
  uint8_t crc = 0xFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= data[i];
    for (int k = 0; k < 8; k++) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
  }
  return crc;
}

namespace chip {
bool word(const uint8_t* buf, uint16_t* out) {
  if (crc8Sensirion(buf, 2) != buf[2]) return false;
  *out = (uint16_t)((buf[0] << 8) | buf[1]);
  return true;
}
}  // namespace chip

// ---- the tables ----------------------------------------------------------------------------------------
namespace {
const QInfo kQ[N_Q] = {
    {"temperature", "Temperature", "\xC2\xB0" "C", 2},
    {"humidity", "Humidity", "%", 1},
    {"pressure", "Pressure", "hPa", 1},
    {"illuminance", "Illuminance", "lx", 1},
    {"co2", "CO2", "ppm", 0},
    {"voc_raw", "VOC (raw)", "", 0},
    {"voltage", "Voltage", "V", 3},
    {"current", "Current", "A", 4},
    {"power", "Power", "W", 3},
    {"gas", "Gas resistance", "k\xCE\xA9", 1},
};

#define B(q) (uint16_t)(1u << (q))
const KindInfo kKinds[N_KINDS] = {
    {"none", "-", "", 0, Q_TEMP, {0}, 0},
    {"bme280", "BME280", "temperature, humidity, pressure", B(Q_TEMP) | B(Q_HUM) | B(Q_PRESS), Q_TEMP, {0x76, 0x77, 0}, 1000},
    {"bmp280", "BMP280", "temperature, pressure", B(Q_TEMP) | B(Q_PRESS), Q_TEMP, {0x76, 0x77, 0}, 1000},
    {"bme680", "BME680", "temperature, humidity, pressure, gas resistance",
     B(Q_TEMP) | B(Q_HUM) | B(Q_PRESS) | B(Q_GAS), Q_TEMP, {0x76, 0x77, 0}, 3000},
    {"sht3x", "SHT3x", "temperature, humidity", B(Q_TEMP) | B(Q_HUM), Q_TEMP, {0x44, 0x45, 0}, 1000},
    {"sht4x", "SHT4x", "temperature, humidity", B(Q_TEMP) | B(Q_HUM), Q_TEMP, {0x44, 0x45, 0x46, 0}, 1000},
    {"aht20", "AHT20", "temperature, humidity", B(Q_TEMP) | B(Q_HUM), Q_TEMP, {0x38, 0}, 2000},
    {"bh1750", "BH1750", "illuminance", B(Q_LUX), Q_LUX, {0x23, 0x5C, 0}, 1000},
    {"veml7700", "VEML7700", "illuminance", B(Q_LUX), Q_LUX, {0x10, 0}, 1000},
    {"scd4x", "SCD40/SCD41", "CO2, temperature, humidity", B(Q_CO2) | B(Q_TEMP) | B(Q_HUM), Q_CO2, {0x62, 0}, 5000},
    {"sgp40", "SGP40", "VOC (raw signal)", B(Q_VOC), Q_VOC, {0x59, 0}, 1000},
    {"ina219", "INA219", "voltage, current, power", B(Q_VOLT) | B(Q_CURR) | B(Q_POWER), Q_VOLT,
     {0x40, 0x41, 0x44, 0x45}, 500},
    {"ina226", "INA226", "voltage, current, power", B(Q_VOLT) | B(Q_CURR) | B(Q_POWER), Q_VOLT,
     {0x40, 0x41, 0x44, 0x45}, 500},
};
#undef B

bool inaAddr(uint8_t a) { return a >= 0x40 && a <= 0x4F; }
}  // namespace

const QInfo& qinfo(uint8_t q) { return kQ[q < N_Q ? q : 0]; }
const KindInfo& kind(uint8_t k) { return kKinds[k < N_KINDS ? k : 0]; }

int parseKind(const char* key) {
  if (!key) return -1;
  for (int i = 1; i < N_KINDS; i++)
    if (strcmp(kKinds[i].key, key) == 0) return i;
  return -1;
}

size_t candidates(uint8_t addr, uint8_t* out, size_t max) {
  size_t n = 0;
  auto put = [&](uint8_t k) {
    if (n < max) out[n++] = k;
  };
  // the INA2xx take any of 0x40-0x4F (A0/A1 strapped to GND, VS, SDA or SCL); the table lists the usual ones
  if (addr == 0x44 || addr == 0x45) { put(K_SHT3X); put(K_SHT4X); put(K_INA219); put(K_INA226); return n; }
  if (addr == 0x46) { put(K_SHT4X); put(K_INA219); put(K_INA226); return n; }
  if (inaAddr(addr)) { put(K_INA219); put(K_INA226); return n; }
  if (addr == 0x76 || addr == 0x77) { put(K_BME280); put(K_BMP280); put(K_BME680); return n; }
  for (uint8_t k = 1; k < N_KINDS; k++)
    for (uint8_t a : kKinds[k].addrs)
      if (a && a == addr) put(k);
  return n;
}

uint8_t identify(Bus& b, uint8_t addr) {
  if (addr == 0x76 || addr == 0x77) {
    uint8_t id = 0;
    if (!readReg(b, addr, 0xD0, &id, 1)) return K_NONE;
    if (id == 0x60) return K_BME280;
    if (id == 0x58 || id == 0x56 || id == 0x57) return K_BMP280;
    if (id == 0x61) return K_BME680;
    return K_NONE;
  }
  if (inaAddr(addr)) {
    uint16_t maker = 0, cfg = 0;
    if (readReg16(b, addr, 0xFE, &maker, true) && maker == 0x5449) return K_INA226;   // "TI"
    if ((addr == 0x44 || addr == 0x45 || addr == 0x46)) {
      // a Sensirion answers its own commands with CRC'd words; an INA2xx does not
      uint8_t buf[6];
      uint8_t c = 0x89;   // SHT4x: read the serial number
      if (b.write(addr, &c, 1)) {
        b.delayMs(2);
        if (b.read(addr, buf, 6) && crc8Sensirion(buf, 2) == buf[2] && crc8Sensirion(buf + 3, 2) == buf[5] &&
            !(buf[0] == 0xFF && buf[1] == 0xFF))
          return K_SHT4X;
      }
      if (writeCmd16(b, addr, 0xF32D)) {   // SHT3x: read the status register
        b.delayMs(2);
        if (b.read(addr, buf, 3) && crc8Sensirion(buf, 2) == buf[2] && !(buf[0] == 0xFF && buf[1] == 0xFF)) return K_SHT3X;
      }
    }
    if (readReg16(b, addr, 0x00, &cfg, true) && cfg == 0x399F) return K_INA219;   // its power-on configuration
    return K_NONE;
  }
  if (addr == 0x10) {
    uint16_t id = 0;
    if (readReg16(b, addr, 0x07, &id, false) && (id & 0xFF) == 0x81) return K_VEML7700;
    return K_NONE;
  }
  return K_NONE;
}

uint8_t suggest(Bus& b, uint8_t addr) {
  uint8_t k = identify(b, addr);
  if (k != K_NONE) return k;
  uint8_t c[4];
  return candidates(addr, c, 4) ? c[0] : (uint8_t)K_NONE;
}

// ---- the dispatch ---------------------------------------------------------------------------------------
bool init(Bus& b, Dev& d, const char** why) {
  static const char* kNo = "not a known kind";
  d.ready = false;
  if (d.lastT == 0) d.lastT = 25;
  bool ok = false;
  switch (d.kind) {
    case K_BME280: case K_BMP280: case K_BME680: ok = chip::boschInit(b, d, why); break;
    case K_SHT3X: case K_SHT4X: case K_SCD4X: case K_SGP40: ok = chip::sensirionInit(b, d, why); break;
    case K_AHT20: ok = chip::ahtInit(b, d, why); break;
    case K_BH1750: case K_VEML7700: ok = chip::lightInit(b, d, why); break;
    case K_INA219: case K_INA226: ok = chip::inaInit(b, d, why); break;
    default: *why = kNo; return false;
  }
  d.ready = ok;
  return ok;
}

int32_t start(Bus& b, Dev& d) {
  switch (d.kind) {
    case K_BME280: case K_BMP280: case K_BME680: return chip::boschStart(b, d);
    case K_SHT3X: case K_SHT4X: case K_SCD4X: case K_SGP40: return chip::sensirionStart(b, d);
    case K_AHT20: return chip::ahtStart(b, d);
    case K_BH1750: case K_VEML7700: return chip::lightStart(b, d);
    case K_INA219: case K_INA226: return chip::inaStart(b, d);
    default: return -1;
  }
}

bool read(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why) {
  static const char* kNo = "not a known kind";
  *mask = 0;
  switch (d.kind) {
    case K_BME280: case K_BMP280: case K_BME680: return chip::boschRead(b, d, v, mask, why);
    case K_SHT3X: case K_SHT4X: case K_SCD4X: case K_SGP40: return chip::sensirionRead(b, d, v, mask, why);
    case K_AHT20: return chip::ahtRead(b, d, v, mask, why);
    case K_BH1750: case K_VEML7700: return chip::lightRead(b, d, v, mask, why);
    case K_INA219: case K_INA226: return chip::inaRead(b, d, v, mask, why);
    default: *why = kNo; return false;
  }
}

}  // namespace drv
}  // namespace gw
