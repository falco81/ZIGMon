// ZIGMon ESP32 Gateway - I2C sensor drivers (firmware 1.3, the `i2c` module, mod_i2c.cpp).
//
// Written from the makers' public datasheets; no external library. Portable: a driver talks to the
// bus through drv::Bus (Wire on the ESP32, a fake in esp32/tests/test_generic.cpp), so the conversion
// maths, the CRCs, the identification and the scan suggestions are unit-tested natively against the
// datasheets' own examples.
//
//   BME280 / BMP280   temperature, humidity (BME280), pressure       Bosch BST-BME280-DS002, BST-BMP280-DS001
//   BME680            temperature, humidity, pressure, gas resistance Bosch BST-BME680-DS001 (basic: one heater step)
//   SHT3x / SHT4x     temperature, humidity                           Sensirion SHT3x-DIS, SHT4x datasheets
//   AHT20             temperature, humidity                           ASAIR AHT20 datasheet
//   BH1750            illuminance                                     ROHM BH1750FVI datasheet
//   VEML7700          illuminance                                     Vishay VEML7700 datasheet and app note 84323
//   SCD40 / SCD41     CO2, temperature, humidity                      Sensirion SCD4x datasheet
//   SGP40             VOC (the raw signal, SRAW; no VOC index)        Sensirion SGP40 datasheet
//   INA219 / INA226   bus voltage, current, power                     TI INA219, INA226 datasheets
//
// A device is measured in two steps so nothing blocks for long: start() triggers a measurement and
// says how many ms to wait; read() fetches and converts it (mod_i2c.cpp calls them from loop()).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace drv {

// ---- the bus ---------------------------------------------------------------------------------------
class Bus {
 public:
  virtual ~Bus() {}
  // A write of n bytes to the 7-bit address; stop=false keeps the bus for a repeated-start read.
  virtual bool write(uint8_t addr, const uint8_t* data, size_t n, bool stop = true) = 0;
  virtual bool read(uint8_t addr, uint8_t* data, size_t n) = 0;
  // An address that ACKs (the scan).
  virtual bool probe(uint8_t addr) = 0;
  virtual void delayMs(uint32_t ms) = 0;   // only for the few ms some resets need
};

// reg, then n bytes (a repeated start between them)
bool readReg(Bus& b, uint8_t addr, uint8_t reg, uint8_t* out, size_t n);
bool writeReg8(Bus& b, uint8_t addr, uint8_t reg, uint8_t v);
// 16-bit registers: big endian (INA2xx), little endian (VEML7700)
bool readReg16(Bus& b, uint8_t addr, uint8_t reg, uint16_t* out, bool bigEndian);
bool writeReg16(Bus& b, uint8_t addr, uint8_t reg, uint16_t v, bool bigEndian);
// Sensirion: a 16-bit command, big endian
bool writeCmd16(Bus& b, uint8_t addr, uint16_t cmd);

// ---- what is measured -------------------------------------------------------------------------------
enum Q : uint8_t {
  Q_TEMP = 0,     // °C
  Q_HUM,          // %
  Q_PRESS,        // hPa
  Q_LUX,          // lx
  Q_CO2,          // ppm
  Q_VOC,          // SRAW ticks (SGP40)
  Q_VOLT,         // V (INA bus voltage)
  Q_CURR,         // A
  Q_POWER,        // W
  Q_GAS,          // kΩ (BME680 gas resistance)
  N_Q
};
struct QInfo {
  const char* key;     // the STATE attr: "temperature", "humidity", ...
  const char* label;
  const char* unit;
  uint8_t decimals;
};
const QInfo& qinfo(uint8_t q);

enum Kind : uint8_t {
  K_NONE = 0,
  K_BME280,
  K_BMP280,
  K_BME680,
  K_SHT3X,
  K_SHT4X,
  K_AHT20,
  K_BH1750,
  K_VEML7700,
  K_SCD4X,
  K_SGP40,
  K_INA219,
  K_INA226,
  N_KINDS
};
struct KindInfo {
  const char* key;          // "bme280" (the setting)
  const char* name;         // "BME280"
  const char* what;         // "temperature, humidity, pressure"
  uint16_t qmask;           // bit q: measures Q q
  uint8_t primary;          // the entity's value
  uint8_t addrs[4];         // the addresses it can have (0 = end)
  uint32_t minIntervalMs;   // how often it can be read at most
};
const KindInfo& kind(uint8_t k);
int parseKind(const char* key);   // -1 when unknown

// ---- the scan: an address found, what it may be ---------------------------------------------------
// The kinds that can sit at addr (from their datasheets), most likely first; returns how many (<= max).
size_t candidates(uint8_t addr, uint8_t* out, size_t max);
// A chip-id probe where the chip has one (Bosch's id register, the INA226's maker id, a Sensirion
// serial/status answer): the kind it is, or K_NONE when it cannot tell. Uses only reads that change
// nothing (and the SHT/SGP soft reads that are harmless).
uint8_t identify(Bus& b, uint8_t addr);
// The suggestion for an address: identify() when it tells, else the first candidate; K_NONE when the
// address is no known sensor's.
uint8_t suggest(Bus& b, uint8_t addr);

// ---- a device -----------------------------------------------------------------------------------------
struct Bme280Cal {
  uint16_t t1;
  int16_t t2, t3;
  uint16_t p1;
  int16_t p2, p3, p4, p5, p6, p7, p8, p9;
  uint8_t h1, h3;
  int16_t h2, h4, h5;
  int8_t h6;
};
struct Bme680Cal {
  uint16_t t1;
  int16_t t2;
  int8_t t3;
  uint16_t p1;
  int16_t p2;
  int8_t p3;
  int16_t p4, p5;
  int8_t p6, p7;
  int16_t p8, p9;
  uint8_t p10;
  uint16_t h1, h2;
  int8_t h3, h4, h5;
  uint8_t h6;
  int8_t h7;
  int8_t gh1;
  int16_t gh2;
  int8_t gh3;
  uint8_t resHeatRange;
  int8_t resHeatVal;
  int8_t rangeSwErr;
};

struct Dev {
  uint8_t kind;
  uint8_t addr;
  bool ready;                 // init() succeeded
  // INA219 / INA226
  float shuntOhm;             // default 0.1
  float maxAmp;               // the largest current expected (sets the current LSB), default 3.2 (INA219) / 8 (INA226)
  float currentLsb;           // A per bit, from maxAmp
  uint16_t inaCal;            // the calibration register
  bool scdStarted;            // SCD4x: periodic measurement running
  // SGP40: the humidity and temperature it is compensated with (comp false: the datasheet's 50 %, 25 °C)
  bool comp;
  float compRh, compT;
  float lastT;                // BME680: the last temperature (the heater's ambient), NaN-free: 25 at first
  union {
    Bme280Cal bme;
    Bme680Cal b68;
  } cal;
};

// Reads the calibration, configures; false with a reason (a static string) when the chip does not answer.
bool init(Bus& b, Dev& d, const char** why);
// Triggers a measurement: the ms to wait before read(), or -1 on a bus error.
int32_t start(Bus& b, Dev& d);
// Fetches and converts: v[q] for each q in *mask. False on a bus or CRC error (why says which).
bool read(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why);

// ---- the maths (the datasheets' formulas; exposed for the tests) -------------------------------------
// Sensirion CRC-8 (polynomial 0x31, init 0xFF): SHT3x, SHT4x, SCD4x, SGP40, AHT20.
uint8_t crc8Sensirion(const uint8_t* data, size_t n);

// BME280/BMP280 (datasheet 4.2.3, the 32/64-bit integer forms). tFine is passed between them.
int32_t bme280Temp(const Bme280Cal& c, int32_t adcT, int32_t* tFine);   // 0.01 °C
uint32_t bme280Press(const Bme280Cal& c, int32_t adcP, int32_t tFine);  // Pa in Q24.8 (/256 = Pa)
uint32_t bme280Hum(const Bme280Cal& c, int32_t adcH, int32_t tFine);    // %RH in Q22.10 (/1024 = %)
// The calibration bytes 0x88..0xA1 (26) and 0xE1..0xE7 (7) into c.
void bme280ParseCal(const uint8_t a[26], const uint8_t h[7], Bme280Cal* c);

// BME680 (Bosch's floating point forms of the datasheet section 3.3)
float bme680Temp(const Bme680Cal& c, uint32_t adcT, float* tFine);       // °C
float bme680Press(const Bme680Cal& c, uint32_t adcP, float tFine);       // Pa
float bme680Hum(const Bme680Cal& c, uint16_t adcH, float tFine);         // %
float bme680Gas(const Bme680Cal& c, uint16_t adcG, uint8_t range);       // Ω
uint8_t bme680HeaterRes(const Bme680Cal& c, float targetC, float ambientC);
// the calibration bytes 0x89..0xA1 (25), 0xE1..0xF0 (16), 0x00, 0x02, 0x04
void bme680ParseCal(const uint8_t a[25], const uint8_t b[16], uint8_t r00, uint8_t r02, uint8_t r04, Bme680Cal* c);

// SHT3x / SHT4x / SCD4x raw words
float shtTemp(uint16_t raw);                  // -45 + 175 * raw / 65535 (SHT3x, SHT4x, SCD4x)
float sht3xHum(uint16_t raw);                 // 100 * raw / 65535 (SHT3x, SCD4x)
float sht4xHum(uint16_t raw);                 // -6 + 125 * raw / 65535, clamped 0..100
// AHT20: the 20-bit humidity and temperature of its 7-byte answer
float aht20Hum(uint32_t raw20);
float aht20Temp(uint32_t raw20);
// BH1750 high resolution mode (MTreg 69): counts / 1.2
float bh1750Lux(uint16_t raw);
// VEML7700 at gain 1/8, integration 100 ms: 0.4608 lx per count, with Vishay's correction above 1000 lx
float veml7700Lux(uint16_t raw);
// SGP40 measure_raw (0x260F) with the humidity and temperature as ticks and their CRCs: 8 bytes
void sgp40Command(float rh, float t, uint8_t out[8]);
// INA219 / INA226: the calibration register for a shunt and a current LSB
uint16_t ina219Cal(float currentLsb, float shuntOhm);   // trunc(0.04096 / (LSB * R))
uint16_t ina226Cal(float currentLsb, float shuntOhm);   // trunc(0.00512 / (LSB * R))
float ina219BusV(uint16_t reg);               // (reg >> 3) * 4 mV
float ina226BusV(uint16_t reg);               // reg * 1.25 mV
float inaCurrent(uint16_t reg, float currentLsb);          // signed register * LSB
float ina219Power(uint16_t reg, float currentLsb);         // reg * 20 * LSB
float ina226Power(uint16_t reg, float currentLsb);         // reg * 25 * LSB
// The current LSB for the largest current expected: maxAmp / 2^15, rounded up to 1-2-5 steps
float inaCurrentLsb(float maxAmp);

}  // namespace drv
}  // namespace gw
