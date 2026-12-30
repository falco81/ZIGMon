// Native unit tests of firmware 1.3's generic modules and core features: the I2C sensor drivers (the
// datasheets' own examples: BMP280 compensation, Sensirion CRCs and conversions, BH1750, AHT20, INA2xx
// scaling, SGP40 compensation words), the scan suggestions against a simulated bus, 1-Wire (Maxim's
// CRC-8, the ROM search over a simulated bus of several DS18B20, the temperature table, resolutions),
// the GPIO logic (debounce, single/double/long presses, the pulse counter, PWM duty, the items), the
// choice among several Wi-Fi networks, the backup (Base64, what is a secret, AES-256-GCM against the
// GCM specification's test cases, the passphrase round trip, the preview), the local rules engine
// (triggers, hysteresis, cooldown, "only while ZIGMon is offline") and the safe-mode boot count.
// Run with esp32/tests/run.sh.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

#include "../ZigmonGateway/backup_logic.h"
#include "../ZigmonGateway/core_board.h"
#include "../ZigmonGateway/core_crypto.h"
#include "../ZigmonGateway/core_localevents.h"
#include "../ZigmonGateway/core_pins.h"
#include "../ZigmonGateway/drv_i2c.h"
#include "../ZigmonGateway/drv_onewire.h"
#include "../ZigmonGateway/gpio_logic.h"
#include "../ZigmonGateway/health_logic.h"
#include "../ZigmonGateway/localrules_logic.h"
#include "../ZigmonGateway/wifimulti_logic.h"

using namespace gw;

static int g_fail = 0, g_pass = 0;

#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

#define NEAR(a, b, tol)                                                                                     \
  do {                                                                                                      \
    double _a = (a), _b = (b);                                                                              \
    if (fabs(_a - _b) <= (tol)) g_pass++;                                                                   \
    else { g_fail++; printf("  FAIL %s:%d: %s = %.6f, want %.6f\n", __FILE__, __LINE__, #a, _a, _b); }      \
  } while (0)

#define CHECK_STR(a, b)                                                                   \
  do {                                                                                    \
    std::string _a = (a), _b = (b);                                                       \
    if (_a == _b) g_pass++;                                                               \
    else { g_fail++; printf("  FAIL %s:%d: %s\n    got  %s\n    want %s\n", __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); } \
  } while (0)

static std::vector<uint8_t> unhex(const char* h) {
  std::vector<uint8_t> v;
  for (size_t i = 0; h[i] && h[i + 1]; i += 2) {
    char b[3] = {h[i], h[i + 1], 0};
    v.push_back((uint8_t)strtoul(b, nullptr, 16));
  }
  return v;
}

// ---- a simulated I2C bus -----------------------------------------------------------------------------------
struct FakeDev {
  std::map<uint8_t, uint8_t> regs;     // register devices: a write of [reg] then a read reads from reg on
  bool sensirion = false;              // a Sensirion: the answer to the last command
  std::map<uint16_t, std::vector<uint8_t>> answers;   // 16-bit command (or 0x00NN for one byte) -> bytes
  std::vector<uint8_t> pending;
  uint8_t ptr = 0;
  std::vector<std::vector<uint8_t>> writes;
};

class FakeBus : public drv::Bus {
 public:
  std::map<uint8_t, FakeDev> devs;
  bool write(uint8_t addr, const uint8_t* d, size_t n, bool stop) override {
    auto it = devs.find(addr);
    if (it == devs.end()) return false;
    FakeDev& f = it->second;
    f.writes.push_back(std::vector<uint8_t>(d, d + n));
    if (f.sensirion) {
      uint16_t cmd = n >= 2 ? (uint16_t)((d[0] << 8) | d[1]) : d[0];
      auto a = f.answers.find(cmd);
      if (a == f.answers.end() && n >= 2) a = f.answers.find(d[0]);   // one-byte commands (SHT4x)
      if (a == f.answers.end()) {
        f.pending.clear();
        return !f.answers.empty() && n == 1 ? false : true;
      }
      f.pending = a->second;
      return true;
    }
    f.ptr = d[0];
    for (size_t i = 1; i < n; i++) f.regs[(uint8_t)(d[0] + i - 1)] = d[i];
    (void)stop;
    return true;
  }
  bool read(uint8_t addr, uint8_t* d, size_t n) override {
    auto it = devs.find(addr);
    if (it == devs.end()) return false;
    FakeDev& f = it->second;
    if (f.sensirion) {
      if (f.pending.size() < n) return false;
      memcpy(d, f.pending.data(), n);
      return true;
    }
    for (size_t i = 0; i < n; i++) {
      auto r = f.regs.find((uint8_t)(f.ptr + i));
      d[i] = r == f.regs.end() ? 0xFF : r->second;
    }
    return true;
  }
  bool probe(uint8_t addr) override { return devs.count(addr) > 0; }
  void delayMs(uint32_t) override {}
};

static std::vector<uint8_t> sensWord(uint16_t w) {
  uint8_t b[2] = {(uint8_t)(w >> 8), (uint8_t)(w & 0xFF)};
  return {b[0], b[1], drv::crc8Sensirion(b, 2)};
}

static drv::Bme280Cal bmp280Example() {
  // BMP280 datasheet, section 3.12: the calibration of its worked example
  drv::Bme280Cal c;
  memset(&c, 0, sizeof c);
  c.t1 = 27504; c.t2 = 26435; c.t3 = -1000;
  c.p1 = 36477; c.p2 = -10685; c.p3 = 3024; c.p4 = 2855; c.p5 = 140; c.p6 = -7; c.p7 = 15500; c.p8 = -14600; c.p9 = 6000;
  return c;
}

static void testBosch() {
  printf("BME280/BMP280: the datasheet's worked example\n");
  drv::Bme280Cal c = bmp280Example();
  int32_t tf = 0;
  int32_t t = drv::bme280Temp(c, 519888, &tf);
  CHECK(t == 2508);        // 25.08 °C
  CHECK(tf == 128422);
  uint32_t p = drv::bme280Press(c, 415148, tf);
  NEAR(p / 256.0, 100653.27, 0.5);   // 100653.27 Pa (the float form), the 64-bit form 100653.25
  // humidity: the 32-bit form against the datasheet's double precision form (appendix 8.1)
  c.h1 = 75; c.h2 = 362; c.h3 = 0; c.h4 = 313; c.h5 = 50; c.h6 = 30;
  uint32_t h = drv::bme280Hum(c, 30000, tf);
  double vh = (double)tf - 76800.0;
  vh = (30000 - ((double)c.h4 * 64.0 + (double)c.h5 / 16384.0 * vh)) *
       ((double)c.h2 / 65536.0 * (1.0 + (double)c.h6 / 67108864.0 * vh * (1.0 + (double)c.h3 / 67108864.0 * vh)));
  vh = vh * (1.0 - (double)c.h1 * vh / 524288.0);
  NEAR(h / 1024.0, vh, 0.05);
  NEAR(h / 1024.0, 55.0, 0.05);
  // the calibration bytes as the chip holds them (little endian, h4/h5 sharing 0xE5)
  uint8_t a[26] = {0}, hb[7] = {0};
  a[0] = 27504 & 0xFF; a[1] = 27504 >> 8;
  a[2] = 26435 & 0xFF; a[3] = 26435 >> 8;
  a[4] = (uint8_t)(-1000 & 0xFF); a[5] = (uint8_t)((-1000 >> 8) & 0xFF);
  a[25] = 75;
  hb[0] = 362 & 0xFF; hb[1] = 362 >> 8; hb[2] = 0;
  hb[3] = 313 >> 4; hb[4] = (uint8_t)((313 & 0x0F) | ((50 & 0x0F) << 4)); hb[5] = 50 >> 4; hb[6] = 30;
  drv::Bme280Cal d;
  drv::bme280ParseCal(a, hb, &d);
  CHECK(d.t1 == 27504 && d.t2 == 26435 && d.t3 == -1000 && d.h1 == 75 && d.h2 == 362 && d.h4 == 313 && d.h5 == 50 && d.h6 == 30);
  // a negative h4 (0xE4 is signed)
  hb[3] = 0xF0;
  hb[4] = 0x08;
  drv::bme280ParseCal(a, hb, &d);
  CHECK(d.h4 == -256 + 8);

  printf("BME680: the gas resistance and the heater\n");
  drv::Bme680Cal g;
  memset(&g, 0, sizeof g);
  NEAR(drv::bme680Gas(g, 512, 0), 8000000.0, 1.0);   // adc 512 at range 0: var1 * 8 MΩ / var1
  NEAR(drv::bme680Gas(g, 512, 5), 248262.1648 * 1.0, 300.0);
  CHECK(drv::bme680Gas(g, 1023, 0) < drv::bme680Gas(g, 600, 0));   // more counts, less resistance
  g.gh1 = -50; g.gh2 = -7000; g.gh3 = 18; g.resHeatRange = 1; g.resHeatVal = 40;
  uint8_t r1 = drv::bme680HeaterRes(g, 320, 25), r2 = drv::bme680HeaterRes(g, 200, 25);
  CHECK(r1 > r2 && r1 > 50);
  // temperature: t_fine / 5120 with Bosch's float form, a self-consistency check
  g.t1 = 26000; g.t2 = 26000; g.t3 = 3;
  float tfine;
  float temp = drv::bme680Temp(g, 500000, &tfine);
  NEAR(temp, tfine / 5120.0f, 1e-4);
  CHECK(temp > 0 && temp < 60);
}

static void testSensirion() {
  printf("Sensirion: CRC-8, conversions, SGP40 compensation\n");
  uint8_t beef[2] = {0xBE, 0xEF};
  CHECK(drv::crc8Sensirion(beef, 2) == 0x92);   // the datasheets' example
  NEAR(drv::shtTemp(0x6666), 25.0, 0.001);
  NEAR(drv::sht3xHum(0x8000), 50.0, 0.001);
  NEAR(drv::shtTemp(0), -45.0, 0.0001);
  NEAR(drv::shtTemp(0xFFFF), 130.0, 0.0001);
  NEAR(drv::sht4xHum(0xFFFF), 100.0, 0.0001);   // -6 + 125 = 119: clamped
  NEAR(drv::sht4xHum(0x8000), 56.5, 0.01);
  CHECK(drv::sht4xHum(0) == 0);
  uint8_t c[8];
  drv::sgp40Command(50, 25, c);
  // SGP40 datasheet: the default words 0x8000 (50 %RH) CRC 0xA2 and 0x6666 (25 °C) CRC 0x93
  CHECK(c[0] == 0x26 && c[1] == 0x0F && c[2] == 0x80 && c[3] == 0x00 && c[4] == 0xA2 && c[5] == 0x66 && c[6] == 0x66 && c[7] == 0x93);

  printf("AHT20, BH1750, VEML7700, INA219/INA226\n");
  NEAR(drv::aht20Hum(0x80000), 50.0, 0.001);
  NEAR(drv::aht20Temp(0x80000), 50.0, 0.001);
  NEAR(drv::aht20Temp(0), -50.0, 0.001);
  NEAR(drv::bh1750Lux(0x8390), 28066.67, 0.01);   // the BH1750FVI datasheet's example: 28067 lx
  NEAR(drv::veml7700Lux(100), 46.08, 0.001);
  CHECK(drv::veml7700Lux(10000) > 4608.0f);        // the correction above 1000 lx raises it
  NEAR(drv::inaCurrentLsb(3.2f), 0.0001, 1e-9);    // Adafruit's 32 V 2 A: 100 µA
  CHECK(drv::ina219Cal(0.0001f, 0.1f) == 4096);    // ... and CAL 4096
  NEAR(drv::inaCurrentLsb(8.0f), 0.0005, 1e-9);    // 8 A / 2^15 = 244 µA -> 500 µA
  CHECK(drv::ina226Cal(0.001f, 0.002f) == 2560);   // 0.00512 / (1 mA x 2 mΩ)
  NEAR(drv::ina219BusV(0x5DC8), 12.004, 1e-4);     // (reg >> 3) x 4 mV
  NEAR(drv::ina226BusV(9600), 12.0, 1e-4);         // reg x 1.25 mV
  NEAR(drv::inaCurrent(0xFC18, 0.0001f), -0.1, 1e-6);   // -1000 x 100 µA
  NEAR(drv::ina219Power(500, 0.0001f), 1.0, 1e-6);      // 20 x LSB per bit
  NEAR(drv::ina226Power(400, 0.001f), 10.0, 1e-5);      // 25 x LSB per bit
}

static void testScan() {
  printf("I2C: the scan's suggestions\n");
  uint8_t c[4];
  size_t n = drv::candidates(0x76, c, 4);
  CHECK(n == 3 && c[0] == drv::K_BME280 && c[1] == drv::K_BMP280 && c[2] == drv::K_BME680);
  n = drv::candidates(0x44, c, 4);
  CHECK(n == 4 && c[0] == drv::K_SHT3X && c[1] == drv::K_SHT4X);
  CHECK(drv::candidates(0x23, c, 4) == 1 && c[0] == drv::K_BH1750);
  CHECK(drv::candidates(0x5C, c, 4) == 1 && c[0] == drv::K_BH1750);
  CHECK(drv::candidates(0x62, c, 4) == 1 && c[0] == drv::K_SCD4X);
  CHECK(drv::candidates(0x59, c, 4) == 1 && c[0] == drv::K_SGP40);
  CHECK(drv::candidates(0x38, c, 4) == 1 && c[0] == drv::K_AHT20);
  CHECK(drv::candidates(0x10, c, 4) == 1 && c[0] == drv::K_VEML7700);
  CHECK(drv::candidates(0x4A, c, 4) == 2 && c[0] == drv::K_INA219);
  CHECK(drv::candidates(0x3C, c, 4) == 0);   // an OLED display: no sensor of ours
  CHECK(drv::parseKind("bme680") == drv::K_BME680 && drv::parseKind("nope") == -1);

  FakeBus bus;
  bus.devs[0x77].regs[0xD0] = 0x61;            // a BME680
  bus.devs[0x76].regs[0xD0] = 0x58;            // a BMP280
  bus.devs[0x40].regs[0xFE] = 0x54;            // an INA226: maker id "TI"
  bus.devs[0x40].regs[0xFF] = 0x49;
  bus.devs[0x41].regs[0x00] = 0x39;            // an INA219: its power-on configuration
  bus.devs[0x41].regs[0x01] = 0x9F;
  FakeDev sht4;
  sht4.sensirion = true;
  std::vector<uint8_t> ser = sensWord(0x1234), s2 = sensWord(0x5678);
  ser.insert(ser.end(), s2.begin(), s2.end());
  sht4.answers[0x89] = ser;
  bus.devs[0x44] = sht4;
  FakeDev sht3;
  sht3.sensirion = true;
  sht3.answers[0xF32D] = sensWord(0x8010);
  bus.devs[0x45] = sht3;
  bus.devs[0x23];                              // a BH1750 has no id
  CHECK(drv::identify(bus, 0x77) == drv::K_BME680);
  CHECK(drv::identify(bus, 0x76) == drv::K_BMP280);
  CHECK(drv::identify(bus, 0x40) == drv::K_INA226);
  CHECK(drv::identify(bus, 0x41) == drv::K_INA219);
  CHECK(drv::identify(bus, 0x44) == drv::K_SHT4X);
  CHECK(drv::identify(bus, 0x45) == drv::K_SHT3X);
  CHECK(drv::suggest(bus, 0x23) == drv::K_BH1750);
  CHECK(drv::suggest(bus, 0x3C) == drv::K_NONE);

  printf("I2C: a BMP280 read end to end on the simulated bus\n");
  FakeBus b2;
  FakeDev& f = b2.devs[0x76];
  f.regs[0xD0] = 0x58;
  // its calibration at 0x88.. (the datasheet's example), its readings at 0xF7..
  drv::Bme280Cal ex = bmp280Example();
  const int16_t words[12] = {(int16_t)ex.t1, ex.t2, ex.t3, (int16_t)ex.p1, ex.p2, ex.p3, ex.p4, ex.p5, ex.p6, ex.p7, ex.p8, ex.p9};
  for (int i = 0; i < 12; i++) {
    f.regs[(uint8_t)(0x88 + 2 * i)] = (uint8_t)((uint16_t)words[i] & 0xFF);
    f.regs[(uint8_t)(0x89 + 2 * i)] = (uint8_t)((uint16_t)words[i] >> 8);
  }
  uint32_t aP = 415148, aT = 519888;
  f.regs[0xF7] = (uint8_t)(aP >> 12); f.regs[0xF8] = (uint8_t)(aP >> 4); f.regs[0xF9] = (uint8_t)((aP & 0xF) << 4);
  f.regs[0xFA] = (uint8_t)(aT >> 12); f.regs[0xFB] = (uint8_t)(aT >> 4); f.regs[0xFC] = (uint8_t)((aT & 0xF) << 4);
  drv::Dev d;
  memset(&d, 0, sizeof d);
  d.kind = drv::K_BMP280;
  d.addr = 0x76;
  const char* why = "";
  CHECK(drv::init(b2, d, &why) && d.ready);
  CHECK(drv::start(b2, d) > 0);
  float v[drv::N_Q];
  uint16_t mask = 0;
  CHECK(drv::read(b2, d, v, &mask, &why));
  CHECK(mask == ((1u << drv::Q_TEMP) | (1u << drv::Q_PRESS)));
  NEAR(v[drv::Q_TEMP], 25.08, 0.001);
  NEAR(v[drv::Q_PRESS], 1006.53, 0.01);
  // the wrong kind is told
  d.kind = drv::K_BME280;
  CHECK(!drv::init(b2, d, &why) && strcmp(why, "this is a BMP280") == 0);

  printf("I2C: an SHT3x and an SCD4x on the simulated bus (CRCs checked)\n");
  FakeBus b3;
  FakeDev s;
  s.sensirion = true;
  std::vector<uint8_t> m = sensWord(0x6666), mh = sensWord(0x8000);
  m.insert(m.end(), mh.begin(), mh.end());
  s.answers[0x2400] = m;
  b3.devs[0x44] = s;
  memset(&d, 0, sizeof d);
  d.kind = drv::K_SHT3X;
  d.addr = 0x44;
  CHECK(drv::init(b3, d, &why) && drv::start(b3, d) == 16 && drv::read(b3, d, v, &mask, &why));
  NEAR(v[drv::Q_TEMP], 25.0, 0.001);
  NEAR(v[drv::Q_HUM], 50.0, 0.001);
  b3.devs[0x44].answers[0x2400][2] ^= 1;   // a broken CRC
  drv::start(b3, d);
  CHECK(!drv::read(b3, d, v, &mask, &why) && strcmp(why, "CRC error") == 0);
  FakeDev scd;
  scd.sensirion = true;
  scd.answers[0x3F86] = {};
  scd.answers[0x21B1] = {};
  scd.answers[0xE4B8] = sensWord(0x0000);   // not ready yet
  b3.devs[0x62] = scd;
  memset(&d, 0, sizeof d);
  d.kind = drv::K_SCD4X;
  d.addr = 0x62;
  CHECK(drv::init(b3, d, &why) && d.scdStarted);
  CHECK(drv::start(b3, d) >= 0 && drv::read(b3, d, v, &mask, &why) && mask == 0);   // nothing new: no error
  b3.devs[0x62].answers[0xE4B8] = sensWord(0x8006);
  std::vector<uint8_t> meas = sensWord(612), mt = sensWord(0x6666), mr = sensWord(0x8000);
  meas.insert(meas.end(), mt.begin(), mt.end());
  meas.insert(meas.end(), mr.begin(), mr.end());
  b3.devs[0x62].answers[0xEC05] = meas;
  drv::start(b3, d);
  CHECK(drv::read(b3, d, v, &mask, &why) && (mask & (1u << drv::Q_CO2)));
  NEAR(v[drv::Q_CO2], 612, 0.001);
  NEAR(v[drv::Q_TEMP], 25.0, 0.001);
  NEAR(v[drv::Q_HUM], 50.0, 0.001);
}

// ---- 1-Wire: a simulated bus of DS18B20s ------------------------------------------------------------------------
class FakeOneWire : public drv::OneWireBus {
 public:
  struct Dev {
    uint8_t rom[8];
    uint8_t sp[9];
  };
  std::vector<Dev> devs;
  bool reset() override {
    mode_ = CMD;
    bits_ = 0;
    cmd_ = 0;
    active_.assign(devs.size(), true);
    return !devs.empty();
  }
  void writeBit(bool b) override {
    if (mode_ == CMD) {
      if (b) cmd_ |= (uint8_t)(1u << bits_);
      if (++bits_ == 8) {
        bits_ = 0;
        if (cmd_ == drv::OW_SEARCH_ROM) { mode_ = SEARCH; sbit_ = 0; sphase_ = 0; }
        else if (cmd_ == drv::OW_MATCH_ROM) { mode_ = MATCH; mbits_ = 0; }
        else if (cmd_ == drv::OW_SKIP_ROM) mode_ = FUNC;
        cmd_ = 0;
      }
    } else if (mode_ == SEARCH) {
      // the master's chosen bit: those that differ drop out
      for (size_t i = 0; i < devs.size(); i++)
        if (active_[i] && bitOf(devs[i].rom, sbit_) != b) active_[i] = false;
      sbit_++;
      sphase_ = 0;
    } else if (mode_ == MATCH) {
      for (size_t i = 0; i < devs.size(); i++)
        if (active_[i] && bitOf(devs[i].rom, mbits_) != b) active_[i] = false;
      if (++mbits_ == 64) { mode_ = FUNC; bits_ = 0; cmd_ = 0; }
    } else if (mode_ == FUNC) {
      if (b) cmd_ |= (uint8_t)(1u << bits_);
      if (++bits_ == 8) {
        bits_ = 0;
        if (cmd_ == drv::DS_READ_SCRATCH) { mode_ = READSP; rbit_ = 0; }
        else if (cmd_ == drv::DS_WRITE_SCRATCH) { mode_ = WRITESP; wbit_ = 0; memset(wbuf_, 0, 3); }
        cmd_ = 0;
      }
    } else if (mode_ == WRITESP) {
      if (b) wbuf_[wbit_ / 8] |= (uint8_t)(1u << (wbit_ % 8));
      if (++wbit_ == 24)
        for (size_t i = 0; i < devs.size(); i++)
          if (active_[i]) { devs[i].sp[2] = wbuf_[0]; devs[i].sp[3] = wbuf_[1]; devs[i].sp[4] = wbuf_[2]; fixCrc(devs[i]); }
    }
  }
  bool readBit() override {
    if (mode_ == SEARCH) {
      bool all = true;   // wired AND of what the active devices send
      for (size_t i = 0; i < devs.size(); i++)
        if (active_[i]) all = all && (sphase_ == 0 ? bitOf(devs[i].rom, sbit_) : !bitOf(devs[i].rom, sbit_));
      sphase_++;
      return all;
    }
    if (mode_ == READSP) {
      bool all = true;
      for (size_t i = 0; i < devs.size(); i++)
        if (active_[i]) all = all && ((devs[i].sp[rbit_ / 8] >> (rbit_ % 8)) & 1);
      rbit_++;
      return all;
    }
    return true;
  }
  static void fixCrc(Dev& d) { d.sp[8] = drv::crc8Maxim(d.sp, 8); }

 private:
  enum Mode { CMD, SEARCH, MATCH, FUNC, READSP, WRITESP } mode_ = CMD;
  std::vector<bool> active_;
  int bits_ = 0, sbit_ = 0, sphase_ = 0, mbits_ = 0, rbit_ = 0, wbit_ = 0;
  uint8_t cmd_ = 0, wbuf_[3] = {0};
  static bool bitOf(const uint8_t* rom, int i) { return (rom[i / 8] >> (i % 8)) & 1; }
};

static FakeOneWire::Dev ds(uint64_t serial, int16_t raw) {
  FakeOneWire::Dev d;
  d.rom[0] = 0x28;
  for (int i = 0; i < 6; i++) d.rom[1 + i] = (uint8_t)(serial >> (8 * i));
  d.rom[7] = drv::crc8Maxim(d.rom, 7);
  memset(d.sp, 0, 9);
  d.sp[0] = (uint8_t)(raw & 0xFF);
  d.sp[1] = (uint8_t)((uint16_t)raw >> 8);
  d.sp[2] = 0x4B; d.sp[3] = 0x46; d.sp[4] = 0x7F; d.sp[5] = 0xFF; d.sp[6] = 0x0C; d.sp[7] = 0x10;
  FakeOneWire::fixCrc(d);
  return d;
}

static void testOneWire() {
  printf("1-Wire: CRC-8, the DS18B20 table, resolutions\n");
  // Maxim AN27's example: the ROM code 02 1C B8 01 00 00 00 has the CRC A2
  uint8_t an27[8] = {0x02, 0x1C, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xA2};
  CHECK(drv::crc8Maxim(an27, 7) == 0xA2);
  CHECK(drv::crc8Maxim(an27, 8) == 0);
  // the DS18B20 datasheet's temperature/data table (12 bits)
  struct { uint16_t raw; float c; } table[] = {{0x07D0, 125}, {0x0550, 85}, {0x0191, 25.0625f}, {0x00A2, 10.125f},
                                               {0x0008, 0.5f}, {0x0000, 0}, {0xFFF8, -0.5f}, {0xFF5E, -10.125f},
                                               {0xFE6F, -25.0625f}, {0xFC90, -55}};
  for (auto& t : table) NEAR(drv::ds18b20Temp((uint8_t)(t.raw & 0xFF), (uint8_t)(t.raw >> 8), 12), t.c, 1e-6);
  NEAR(drv::ds18b20Temp(0x91, 0x01, 9), 25.0, 1e-6);    // 9 bits: the low 3 bits are undefined
  NEAR(drv::ds18b20Temp(0x91, 0x01, 10), 25.0, 1e-6);
  NEAR(drv::ds18b20Temp(0x5E, 0xFF, 11), -10.125, 1e-6); // 0.125 steps: -10.125 is one
  NEAR(drv::ds18b20Temp(0x5E, 0xFF, 10), -10.25, 1e-6);  // 0.25 steps: the low bits dropped (two's complement)
  CHECK(!drv::ds18b20Plausible(0x50, 0x05) && !drv::ds18b20Plausible(0xFF, 0xFF) && drv::ds18b20Plausible(0x91, 0x01));
  CHECK(drv::resolutionConfig(12) == 0x7F && drv::resolutionConfig(9) == 0x1F && drv::resolutionConfig(10) == 0x3F);
  CHECK(drv::conversionMs(12) >= 750 && drv::conversionMs(9) >= 93 && drv::conversionMs(9) < 100);
  char t[20];
  drv::romText(an27, t);
  CHECK_STR(t, "02-00000001b81c");
  uint8_t back[8];
  CHECK(drv::parseRom(t, back) && memcmp(back, an27, 8) == 0);
  CHECK(drv::parseRom("021cb801000000a2", back) && memcmp(back, an27, 8) == 0);
  CHECK(!drv::parseRom("021cb801000000a3", back));   // a wrong CRC

  printf("1-Wire: the ROM search finds every DS18B20 on one pin\n");
  FakeOneWire bus;
  bus.devs.push_back(ds(0x00000a1b2c3dULL, 0x0191));
  bus.devs.push_back(ds(0x00000a1b2c3cULL, 0xFF5E));
  bus.devs.push_back(ds(0x0000ffee0001ULL, 0x0550));
  bus.devs.push_back(ds(0x000000000001ULL, 0x07D0));
  uint8_t roms[8][8];
  size_t n = drv::searchRoms(bus, roms, 8);
  CHECK(n == 4);
  for (auto& dv : bus.devs) {
    bool found = false;
    for (size_t i = 0; i < n; i++) found = found || memcmp(roms[i], dv.rom, 8) == 0;
    CHECK(found);
  }
  CHECK(drv::searchRoms(bus, roms, 2) == 2);   // at most max
  // read each by its ROM
  uint8_t sp[9];
  CHECK(drv::readScratchpad(bus, bus.devs[1].rom, sp));
  NEAR(drv::ds18b20Temp(sp[0], sp[1], 12), -10.125, 1e-6);
  CHECK(drv::readScratchpad(bus, bus.devs[3].rom, sp));
  NEAR(drv::ds18b20Temp(sp[0], sp[1], 12), 125, 1e-6);
  // the resolution is written to that one only
  CHECK(drv::writeResolution(bus, bus.devs[0].rom, 10));
  CHECK(bus.devs[0].sp[4] == 0x3F && bus.devs[1].sp[4] == 0x7F);
  // a scratchpad that came back broken
  bus.devs[2].sp[0] ^= 0x10;
  CHECK(!drv::readScratchpad(bus, bus.devs[2].rom, sp));
  FakeOneWire none;
  CHECK(drv::searchRoms(none, roms, 8) == 0);
}

static void testGpio() {
  printf("GPIO: debounce\n");
  gpio::Debounce db;
  db.reset(false, 0);
  CHECK(!db.sample(true, 5, 30) && !db.level());
  CHECK(!db.sample(false, 10, 30));            // a bounce resets the wait
  CHECK(!db.sample(true, 15, 30));
  CHECK(!db.sample(true, 40, 30));             // 25 ms stable: not yet
  CHECK(db.sample(true, 45, 30) && db.level());   // 30 ms: changed, once
  CHECK(!db.sample(true, 60, 30));
  CHECK(db.sample(false, 60, 0) && !db.level());  // no debounce: at once

  printf("GPIO: single, double and long presses\n");
  gpio::PressDetector p;
  auto run = [&](std::vector<std::pair<uint32_t, bool>> seq, uint32_t until, uint16_t lng, uint16_t dbl) {
    p.reset();
    std::vector<uint8_t> out;
    size_t k = 0;
    bool level = false;
    for (uint32_t t = 0; t <= until; t += 5) {
      while (k < seq.size() && seq[k].first <= t) level = seq[k++].second;
      uint8_t r = p.update(level, t, lng, dbl);
      if (r) out.push_back(r);
    }
    return out;
  };
  auto one = run({{100, true}, {200, false}}, 1000, 800, 350);
  CHECK(one.size() == 1 && one[0] == gpio::PR_SINGLE);
  auto two = run({{100, true}, {200, false}, {350, true}, {450, false}}, 1500, 800, 350);
  CHECK(two.size() == 1 && two[0] == gpio::PR_DOUBLE);
  auto slow = run({{100, true}, {200, false}, {700, true}, {800, false}}, 1500, 800, 350);   // 500 ms apart: two singles
  CHECK(slow.size() == 2 && slow[0] == gpio::PR_SINGLE && slow[1] == gpio::PR_SINGLE);
  auto lng = run({{100, true}, {1500, false}}, 2500, 800, 350);
  CHECK(lng.size() == 1 && lng[0] == gpio::PR_LONG);
  auto fast = run({{100, true}, {150, false}}, 400, 800, 0);   // no double: single on release
  CHECK(fast.size() == 1 && fast[0] == gpio::PR_SINGLE);
  CHECK(strcmp(gpio::pressName(gpio::PR_DOUBLE), "double") == 0);

  printf("GPIO: the pulse counter's total and rate\n");
  NEAR(gpio::total(1500, 1000, 100.0f), 101.5, 1e-4);   // 1000 imp/kWh: 1.5 kWh more on a meter at 100
  gpio::PulseRate pr;
  pr.reset(0);
  // a 1 kW load on a 1000 imp/kWh meter: a pulse every 3.6 s
  uint32_t pulses = 0, lastAt = 0;
  for (uint32_t t = 0; t <= 120000; t += 100) {
    if (t && t % 3600 == 0) { pulses++; lastAt = t; }
    pr.sample(pulses, lastAt, t, 60000);
  }
  NEAR(pr.perHour(1000, 120000) * 1000.0f, 1000.0, 1.0);   // W: exact from pulse to pulse
  // a water meter, 1 pulse per litre (1000 per m³) at 6 l/min: 0.36 m³/h
  gpio::PulseRate wm;
  wm.reset(0);
  pulses = lastAt = 0;
  for (uint32_t t = 0; t <= 60000; t += 50) {
    if (t && t % 10000 == 0) { pulses++; lastAt = t; }
    wm.sample(pulses, lastAt, t, 60000);
  }
  NEAR(wm.perHour(1000, 60000), 0.36, 0.001);
  // the flow stops: the rate falls (at most one pulse in the quiet time)
  for (uint32_t t = 60000; t <= 120000; t += 1000) wm.sample(pulses, lastAt, t, 60000);
  CHECK(wm.perHour(1000, 120000) < 0.36f / 5);
  gpio::PulseRate idle;
  idle.reset(0);
  for (uint32_t t = 0; t <= 60000; t += 1000) idle.sample(7, 500, t, 60000);
  CHECK(idle.perHour(1000, 60000) == 0);

  printf("GPIO: PWM duty, the ADC, the items\n");
  CHECK(gpio::pwmDuty(0, 20, false, 1023) == 0);
  CHECK(gpio::pwmDuty(100, 0, false, 1023) == 1023);
  CHECK(gpio::pwmDuty(50, 0, false, 1023) == 512);
  CHECK(gpio::pwmDuty(5, 20, false, 1000) == 200);     // a fan that stalls below 20 %
  CHECK(gpio::pwmDuty(100, 0, true, 1023) == 0);       // active low
  NEAR(gpio::adcValue(1650, 0.002f, 0.0f), 3.3, 1e-5);  // a 1:2 divider read in V
  NEAR(gpio::roundTo(3.14159f, 2), 3.14, 1e-5);
  CHECK(gpio::adcPin(1, 1) && gpio::adcPin(10, 1) && !gpio::adcPin(11, 1) && gpio::adcPin(34, 0) && !gpio::adcPin(5, 2));
  CHECK(gpio::adcPin(1, 4) && gpio::adcPin(6, 4) && !gpio::adcPin(0, 4) && !gpio::adcPin(7, 4));   // (1.7.0) the C5
  CHECK(strcmp(gpio::adcPins(4), "GPIO 1-6 (ADC1)") == 0);
  gpio::Item it;
  gpio::defaults(&it, gpio::K_OUTPUT);
  strcpy(it.id, "relay");
  strcpy(it.name, "Relay 1");
  it.pin = 15;
  CHECK(gpio::check(it) == nullptr);
  it.pulseMs = 20;
  CHECK(gpio::check(it) != nullptr);
  it.pulseMs = 500;
  CHECK(gpio::check(it) == nullptr);
  uint8_t rec[256];
  size_t rn = gpio::encode(it, rec, sizeof rec);
  gpio::Item back;
  CHECK(rn && gpio::decode(rec, rn, &back) && strcmp(back.name, "Relay 1") == 0 && back.pulseMs == 500);
  rec[0] = 9;
  CHECK(!gpio::decode(rec, rn, &back));
  gpio::defaults(&it, gpio::K_COUNTER);
  strcpy(it.id, "meter");
  strcpy(it.name, "Meter");
  it.pin = 18;
  CHECK(gpio::check(it) == nullptr && strcmp(it.unit, "kWh") == 0 && it.rateScale == 1000.0f);
  it.perUnit = 0;
  CHECK(gpio::check(it) != nullptr);
  char id[gpio::ID_LEN];
  gpio::makeId("Front Door!", id);
  CHECK_STR(id, "front_door");
  CHECK(gpio::parseKind("counter") == gpio::K_COUNTER && gpio::parseKind("x") < 0);
  // the pin rules are the registry's: flash, PSRAM and strapping pins refused on an S3
  char buf[96];
  pins::reset();
  CHECK(pins::problemFor(0, false, "gpio", led::T_ESP32S3, buf, sizeof buf) != nullptr);
  CHECK(pins::problemFor(35, false, "gpio", led::T_ESP32S3, buf, sizeof buf) != nullptr);
  CHECK(pins::problemFor(27, false, "gpio", led::T_ESP32S3, buf, sizeof buf) != nullptr);
  CHECK(pins::problemFor(15, false, "gpio", led::T_ESP32S3, buf, sizeof buf) == nullptr);
  pins::Claim cl = {15, false, "relay"};
  pins::set("gpio", &cl, 1);
  CHECK(pins::problemFor(15, false, "i2c", led::T_ESP32S3, buf, sizeof buf) != nullptr && strstr(buf, "gpio (relay)"));
  pins::reset();
}

static void testWifi() {
  printf("Wi-Fi: several networks, fall back, switch back\n");
  wifimulti::Cand c[3] = {{1, 0}, {2, 0}, {3, 0}};
  wifimulti::Selector s;
  s.begin(c, 3, 100);
  CHECK(s.pick(100) == 0);                     // the preferred first
  s.joining(0, 100);
  CHECK(!s.timedOut(false, 110));
  CHECK(s.timedOut(false, 121));               // 20 s without joining: failed
  CHECK(s.fails(0) == 1 && s.retryAt(0) == 121 + 30);
  CHECK(s.pick(121) == 1);                     // the next
  s.joining(1, 121);
  s.connected(1, 125);
  CHECK(s.current() == 1 && s.fails(1) == 0);
  CHECK(!s.wantScan(200, 300));                // not yet a switch-back period
  CHECK(s.wantScan(430, 300));                 // on a fallback: scan for a better one
  CHECK(!s.wantScan(431, 300));
  int8_t none[3] = {0, -70, -60};
  s.seen(none, 3);
  CHECK(s.better() == -1);                     // the preferred is not in range
  int8_t weak[3] = {-85, -70, 0};
  s.seen(weak, 3);
  CHECK(s.better() == -1);                     // ... too weak to move to
  int8_t back[3] = {-60, -70, 0};
  s.seen(back, 3);
  CHECK(s.better() == 0);                      // back to the preferred
  s.joining(0, 440);
  s.connected(0, 445);
  CHECK(!s.wantScan(2000, 300));               // on the best one: no scans
  // a drop: the driver gets JOIN_S to come back, then the next is tried
  s.disconnected(500);
  CHECK(!s.timedOut(false, 510));
  CHECK(s.timedOut(false, 521) && s.pick(521) == 1);
  // back-offs double, and when all are backing off the soonest is tried
  wifimulti::Cand one[1] = {{1, 0}};
  wifimulti::Selector t;
  t.begin(one, 1, 0);
  t.joining(0, 0);
  CHECK(t.timedOut(false, 20) && t.retryAt(0) == 50);
  t.joining(0, 50);
  CHECK(t.timedOut(false, 70) && t.retryAt(0) == 70 + 60);
  CHECK(t.pick(71) == 0);
  // a network seen in the scan goes before a hidden/unseen better one
  wifimulti::Cand d[2] = {{1, 0}, {2, -50}};
  wifimulti::Selector u;
  u.begin(d, 2, 0);
  CHECK(u.pick(0) == 1);
  // priorities, not the list order
  wifimulti::Cand e[3] = {{3, 0}, {1, 0}, {0, 0}};
  wifimulti::Selector w;
  w.begin(e, 3, 0);
  CHECK(w.pick(0) == 1);
  wifimulti::Selector empty;
  empty.begin(nullptr, 0, 0);
  CHECK(empty.pick(0) == -1);
}

static void testBackup() {
  printf("backup: what is in it, Base64\n");
  CHECK(backup::classify("zgw", "tls_key") == backup::C_NEVER);
  CHECK(backup::classify("zgw", "tls_cert") == backup::C_NEVER);
  CHECK(backup::classify("zgw", "z_key") == backup::C_SECRET);   // the pairing moves to new hardware
  CHECK(backup::classify("m_yeelock", "v0") == backup::C_STATE && backup::classify("m_gpio", "cnt") == backup::C_STATE);
  // (screen 1.4.0) the Core2's screen PIN: its hash and salt sealed, the wrong tries a running state, the switch a setting
  CHECK(backup::classify("m_screen", "pin_h") == backup::C_SECRET && backup::classify("m_screen", "pin_s") == backup::C_SECRET);
  CHECK(backup::classify("m_screen", "pin_f") == backup::C_STATE && backup::classify("m_screen", "pin_on") == backup::C_NORMAL &&
        backup::classify("m_screen", "bri") == backup::C_NORMAL);
  CHECK(backup::classify("m_gpio", "i3") == backup::C_NORMAL && backup::classify("m_localrules", "st") == backup::C_STATE);
  CHECK(backup::classify("zgw", "w_pass") == backup::C_SECRET);
  CHECK(backup::classify("zgw", "pw_dk") == backup::C_SECRET);
  CHECK(backup::classify("zgw", "w_ssid") == backup::C_NORMAL);
  CHECK(backup::classify("zgw_wifi", "p2") == backup::C_SECRET && backup::classify("zgw_wifi", "s2") == backup::C_NORMAL);
  CHECK(backup::classify("m_yeelock", "l0") == backup::C_SECRET && backup::classify("m_yeelock", "cfg") == backup::C_NORMAL);
  CHECK(backup::classify("zgw_health", "boot") == backup::C_NEVER && backup::classify("zgw_health", "cfg") == backup::C_NORMAL);
  CHECK(backup::classify("m_ir", "b3") == backup::C_NORMAL);
  CHECK(backup::classify("m_blesniff", "cfg") == backup::C_NORMAL && backup::classify("m_blesniff", "enabled") == backup::C_NORMAL);
  CHECK(!backup::namespaceIncluded("zgw_ota") && backup::namespaceIncluded("m_gpio") && !backup::namespaceIncluded("nvs.net80211"));
  char out[64];
  const char* txt = "any carnal pleasure.";
  CHECK(backup::b64Encode((const uint8_t*)txt, strlen(txt), out, sizeof out) == 28);
  CHECK_STR(out, "YW55IGNhcm5hbCBwbGVhc3VyZS4=");
  uint8_t dec[64];
  size_t dn;
  CHECK(backup::b64Decode(out, strlen(out), dec, sizeof dec, &dn) && dn == strlen(txt) && memcmp(dec, txt, dn) == 0);
  CHECK(backup::b64Encode((const uint8_t*)"f", 1, out, sizeof out) == 4 && strcmp(out, "Zg==") == 0);
  CHECK(!backup::b64Decode("Zg=", 3, dec, sizeof dec, &dn));
  CHECK(!backup::b64Decode("Z===", 4, dec, sizeof dec, &dn));
  CHECK(!backup::b64Decode("Zg=a", 4, dec, sizeof dec, &dn));
  CHECK(!backup::b64Decode("Zm9v", 4, dec, 2, &dn));   // no room
  CHECK(backup::b64Encode((const uint8_t*)"foo", 3, out, 4) == 0);

  printf("backup: AES-256-GCM against the GCM specification's test cases\n");
  uint8_t key[32] = {0}, iv[12] = {0}, tag[16], buf[64] = {0};
  CHECK(crypto::aesGcmSeal(key, iv, 12, nullptr, 0, buf, 0, buf, tag));
  CHECK(memcmp(tag, unhex("530f8afbc74536b9a963b4f1c4cb738b").data(), 16) == 0);   // test case 13
  memset(buf, 0, 16);
  CHECK(crypto::aesGcmSeal(key, iv, 12, nullptr, 0, buf, 16, buf, tag));
  CHECK(memcmp(buf, unhex("cea7403d4d606b6e074ec5d3baf39d18").data(), 16) == 0);   // test case 14
  CHECK(memcmp(tag, unhex("d0d1c8a799996bf0265b98b5d48ab919").data(), 16) == 0);
  // with an AAD and a length that is not a whole block (cross-checked with an independent AES-GCM)
  for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
  for (int i = 0; i < 12; i++) iv[i] = (uint8_t)(100 + i);
  const char* aad = "zgw-backup-1";
  const char* pt = "{\"zgw_backup\":1,\"sections\":[]} and more than a block";
  size_t pn = strlen(pt);
  memcpy(buf, pt, pn);
  CHECK(crypto::aesGcmSeal(key, iv, 12, (const uint8_t*)aad, strlen(aad), buf, pn, buf, tag));
  std::vector<uint8_t> want = unhex("3339a4010eb634ff5d092a98f85f5bd160b16369ff059c1cd4f39613a6de8529fa8d60ad2360fe24899b1951dd23eaad7734fb8c3f1f9a6e99f3016f2d32950e12a880ab");
  CHECK(memcmp(buf, want.data(), pn) == 0 && memcmp(tag, want.data() + pn, 16) == 0);
  CHECK(crypto::aesGcmOpen(key, iv, 12, (const uint8_t*)aad, strlen(aad), buf, pn, buf, tag) && memcmp(buf, pt, pn) == 0);

  printf("backup: the passphrase round trip\n");
  std::string inner = "{\"sections\":[{\"ns\":\"zgw\",\"entries\":[{\"k\":\"w_pass\",\"t\":\"str\",\"v\":\"secret-pass\"}]}]}";
  std::vector<uint8_t> data(inner.begin(), inner.end());
  backup::Envelope env;
  CHECK(!backup::seal("short", nullptr, 0, data.data(), data.size(), &env));   // under 8 characters
  CHECK(backup::seal("correct horse", (const uint8_t*)aad, strlen(aad), data.data(), data.size(), &env));
  CHECK(env.rounds == backup::KDF_ROUNDS);
  CHECK(std::string(data.begin(), data.end()) != inner);
  CHECK(std::string(data.begin(), data.end()).find("secret-pass") == std::string::npos);
  std::vector<uint8_t> copy = data;
  CHECK(!backup::open("wrong horse", (const uint8_t*)aad, strlen(aad), copy.data(), copy.size(), env));
  copy = data;
  copy[5] ^= 1;   // tampered
  CHECK(!backup::open("correct horse", (const uint8_t*)aad, strlen(aad), copy.data(), copy.size(), env));
  copy = data;
  CHECK(!backup::open("correct horse", (const uint8_t*)"other", 5, copy.data(), copy.size(), env));   // another header
  CHECK(backup::open("correct horse", (const uint8_t*)aad, strlen(aad), data.data(), data.size(), env));
  CHECK(std::string(data.begin(), data.end()) == inner);
  backup::Envelope e2;
  std::vector<uint8_t> d2(inner.begin(), inner.end());
  backup::seal("correct horse", nullptr, 0, d2.data(), d2.size(), &e2);
  CHECK(memcmp(e2.salt, env.salt, backup::SALT_LEN) != 0);   // a fresh salt and IV each time

  printf("backup: a partial restore, pins across board profiles\n");
  // only the chosen sections are written; never the TLS key; a secret only when the secrets were opened
  CHECK(backup::applyAction("m_ir", "b0", true, false) == backup::A_WRITE);
  CHECK(backup::applyAction("m_ir", "b0", false, true) == backup::A_SKIP_NOT_CHOSEN);
  CHECK(backup::applyAction("zgw", "tls_key", true, true) == backup::A_SKIP_NEVER);
  CHECK(backup::applyAction("zgw", "w_pass", true, false) == backup::A_SKIP_NO_SECRET);
  CHECK(backup::applyAction("zgw", "w_pass", true, true) == backup::A_WRITE);
  CHECK(backup::applyAction("m_yeelock", "l0", true, false) == backup::A_SKIP_NO_SECRET);
  // (1.4.0) a Tuya lock's record (its local_key, its device id) only in the sealed part, never in the open one
  CHECK(backup::classify("m_tuyalock", "l0") == backup::C_SECRET && backup::classify("m_tuyalock", "l9") == backup::C_SECRET);
  CHECK(backup::classify("m_tuyalock", "cfg") == backup::C_NORMAL);
  // (1.10.5) a lock's last battery reading: state, kept across restarts
  CHECK(backup::classify("m_tuyalock", "b0") == backup::C_STATE && backup::classify("m_tuyalock", "b7") == backup::C_STATE);
  // (1.5.8) a lock's cloud unlock check ("c<n>") is sealed as its key
  CHECK(backup::classify("m_tuyalock", "c0") == backup::C_SECRET && backup::classify("m_tuyalock", "c9") == backup::C_SECRET);
  CHECK(backup::applyAction("m_tuyalock", "c3", true, false) == backup::A_SKIP_NO_SECRET);
  // (1.5.0) the Green Power switches' keys are sealed too
  CHECK(backup::classify("m_gpower", "dev") == backup::C_SECRET && backup::classify("m_gpower", "set") == backup::C_NORMAL);
  CHECK(backup::applyAction("m_tuyalock", "l3", true, false) == backup::A_SKIP_NO_SECRET);
  CHECK(backup::isPairingKey("zgw", "z_key") && !backup::isPairingKey("zgw", "w_ssid"));
  // a generic S3's GPIO 15 restored onto an SLZB-06Mg26U: no header there; its W5500 / EFR32 pins are the board's
  CHECK(backup::pinFlag(15, led::T_ESP32S3, GW_BOARD_GENERIC_S3) == nullptr);
  CHECK(backup::pinFlag(15, led::T_ESP32S3, GW_BOARD_SLZB06MG26U) != nullptr);
  CHECK(backup::pinFlag(42, led::T_ESP32S3, GW_BOARD_SLZB06MG26U) != nullptr);   // W5500 SCK
  CHECK(backup::pinFlag(17, led::T_ESP32S3, GW_BOARD_SLZB06MG26U) != nullptr);   // EFR32 UART
  CHECK(backup::pinFlag(35, led::T_ESP32S3, GW_BOARD_GENERIC_S3) != nullptr);    // octal PSRAM
  CHECK(backup::pinFlag(36, led::T_ESP32, GW_BOARD_GENERIC_S3) != nullptr);      // input only on a classic ESP32
  CHECK(backup::pinFlag(-1, led::T_ESP32S3, GW_BOARD_SLZB06MG26U) == nullptr);

  printf("backup: the preview's comparison\n");
  uint8_t a1[3] = {backup::T_U8, 1, 0}, a2[3] = {backup::T_U8, 2, 0};
  CHECK(backup::compare(true, a1, 2, true, a1, 2) == backup::D_SAME);
  CHECK(backup::compare(true, a1, 2, true, a2, 2) == backup::D_CHANGED);
  CHECK(backup::compare(true, a1, 2, false, nullptr, 0) == backup::D_NEW);
  CHECK(backup::compare(false, nullptr, 0, true, a2, 2) == backup::D_GONE);
  CHECK(backup::parseType("blob") == backup::T_BLOB && backup::parseType("u16") == backup::T_U16 && backup::parseType("x") < 0);
}

static rules::Rule mkRule(uint8_t trig) {
  rules::Rule r;
  rules::defaults(&r);
  strcpy(r.id, "r1");
  strcpy(r.name, "Rule");
  r.trigger = trig;
  strcpy(r.source, "gpio.button");
  strcpy(r.target, "gpio.relay");
  return r;
}

static void testRules() {
  printf("local rules: press, state, thresholds with hysteresis\n");
  rules::Rule r = mkRule(rules::T_PRESS);
  CHECK(rules::check(r) == nullptr);
  CHECK(rules::onPress(r, "gpio.button", "single") && rules::onPress(r, "gpio.button", "long"));
  CHECK(!rules::onPress(r, "gpio.other", "single"));
  r.match = rules::M_DOUBLE;
  CHECK(!rules::onPress(r, "gpio.button", "single") && rules::onPress(r, "gpio.button", "double"));
  r.match = rules::M_SINGLE;
  CHECK(rules::onPress(r, "blesense.remote", "press") == false && rules::onPress(r, "gpio.button", "press"));

  rules::Rule s = mkRule(rules::T_STATE);
  s.match = rules::M_ON;
  rules::Run run;
  memset(&run, 0, sizeof run);
  rules::resetRun(&run);
  CHECK(!rules::onBool(s, run, true));         // the first value is not a change
  CHECK(!rules::onBool(s, run, true));
  CHECK(!rules::onBool(s, run, false));        // became off: not what it waits for
  CHECK(rules::onBool(s, run, true));          // became on
  s.match = rules::M_ANY;
  CHECK(rules::onBool(s, run, false));

  rules::Rule a = mkRule(rules::T_ABOVE);
  a.threshold = 25;
  a.hysteresis = 1;
  rules::resetRun(&run);
  CHECK(!rules::onValue(a, run, 24));          // primed below
  CHECK(!rules::onValue(a, run, 25));          // not above
  CHECK(rules::onValue(a, run, 25.5f));        // crossed: fires
  CHECK(!rules::onValue(a, run, 26));          // stays above: once
  CHECK(!rules::onValue(a, run, 24.5f));       // back below, but not by the hysteresis
  CHECK(!rules::onValue(a, run, 25.5f));       // so no new firing
  CHECK(!rules::onValue(a, run, 24));          // back by the hysteresis: armed
  CHECK(rules::onValue(a, run, 25.1f));        // fires again
  rules::resetRun(&run);
  CHECK(!rules::onValue(a, run, 30));          // already above at the first value: no firing...
  CHECK(!rules::onValue(a, run, 31));
  CHECK(!rules::onValue(a, run, 23));
  CHECK(rules::onValue(a, run, 26));           // ... until it has come back and crossed
  rules::Rule b = mkRule(rules::T_BELOW);
  b.threshold = 10;
  b.hysteresis = 2;
  rules::resetRun(&run);
  CHECK(!rules::onValue(b, run, 15) && rules::onValue(b, run, 9) && !rules::onValue(b, run, 11) && !rules::onValue(b, run, 9));
  CHECK(!rules::onValue(b, run, 12) && rules::onValue(b, run, 9.9f));
  CHECK(!rules::onValue(b, run, NAN));

  printf("local rules: time of day, ZIGMon offline, cooldown, only-when-offline\n");
  rules::Rule t = mkRule(rules::T_TIME);
  t.minute = 7 * 60 + 30;
  t.days = 0x3E;   // weekdays
  rules::resetRun(&run);
  CHECK(!rules::onTime(t, run, false, 1, 450, 20000));   // no clock
  CHECK(rules::onTime(t, run, true, 1, 450, 20000));     // Monday 07:30
  CHECK(!rules::onTime(t, run, true, 1, 450, 20000));    // the same minute again: once
  CHECK(!rules::onTime(t, run, true, 0, 450, 20006));    // Sunday
  CHECK(rules::onTime(t, run, true, 2, 450, 20001));     // Tuesday
  rules::Rule o = mkRule(rules::T_OFFLINE);
  o.offlineMin = 5;
  rules::resetRun(&run);
  CHECK(!rules::onOffline(o, run, 200));
  CHECK(rules::onOffline(o, run, 300));
  CHECK(!rules::onOffline(o, run, 900));                 // once per outage
  CHECK(!rules::onOffline(o, run, 0));                   // back
  CHECK(rules::onOffline(o, run, 301));                  // the next outage
  rules::Rule g = mkRule(rules::T_PRESS);
  g.cooldownS = 10;
  rules::resetRun(&run);
  CHECK(rules::gate(g, run, false, 1000));
  rules::fired(run, 1000, 1795000000);
  CHECK(run.count == 1 && run.firedAt == 1795000000);
  CHECK(!rules::gate(g, run, false, 5000));              // within the cooldown
  CHECK(rules::gate(g, run, false, 11001));
  g.when = rules::W_OFFLINE;
  CHECK(!rules::gate(g, run, false, 20000) && rules::gate(g, run, true, 20000));
  g.enabled = false;
  CHECK(!rules::gate(g, run, true, 20000));
  rules::resetRun(&run);
  CHECK(run.count == 1);                                 // the count survives a reset of the run state

  printf("local rules: checks, the clock and days, the record\n");
  rules::Rule bad = mkRule(rules::T_PRESS);
  strcpy(bad.source, "nodot");
  CHECK(rules::check(bad) != nullptr);
  bad = mkRule(rules::T_TIME);
  bad.days = 0;
  CHECK(rules::check(bad) != nullptr);
  bad = mkRule(rules::T_PRESS);
  bad.verb = rules::V_LED;
  bad.target[0] = 0;
  strcpy(bad.arg, "identify");
  CHECK(rules::check(bad) == nullptr);
  bad.arg[0] = 0;
  CHECK(rules::check(bad) != nullptr);
  uint16_t m;
  CHECK(rules::parseClock("07:30", &m) && m == 450 && !rules::parseClock("24:00", &m) && !rules::parseClock("7", &m));
  char ct[6];
  rules::clockText(450, ct);
  CHECK_STR(ct, "07:30");
  uint8_t days;
  CHECK(rules::parseDays("weekdays", &days) && days == 0x3E);
  CHECK(rules::parseDays("mon,wed,sun", &days) && days == ((1 << 1) | (1 << 3) | 1));
  CHECK(!rules::parseDays("funday", &days));
  char dt[32];
  rules::daysText((1 << 1) | (1 << 3) | 1, dt, sizeof dt);
  CHECK_STR(dt, "mon,wed,sun");
  rules::daysText(0x7F, dt, sizeof dt);
  CHECK_STR(dt, "daily");
  CHECK(rules::isLockVerb(rules::V_OPEN) && !rules::isLockVerb(rules::V_TOGGLE));
  uint8_t rec[rules::REC_BYTES + 4];
  rules::Rule rr = mkRule(rules::T_ABOVE);
  rr.threshold = 21.5f;
  size_t rn = rules::encode(rr, rec, sizeof rec);
  rules::Rule back;
  CHECK(rn && rules::decode(rec, rn, &back) && back.threshold == 21.5f && strcmp(back.target, "gpio.relay") == 0);

  printf("local rules: the inbox of local events, and their words\n");
  rules::Inbox box;
  uint32_t cur = 0;
  rules::Heard e;
  CHECK(!box.next(&cur, &e));
  box.push("gpio.button", "double", 10);
  box.push("button.boot", "long", 20);
  CHECK(box.next(&cur, &e) && strcmp(e.entity, "gpio.button") == 0 && strcmp(e.kind, "double") == 0);
  CHECK(box.next(&cur, &e) && strcmp(e.entity, "button.boot") == 0 && e.atMs == 20);
  CHECK(!box.next(&cur, &e));
  uint32_t late = box.last();
  for (int i = 0; i < 40; i++) box.push("gpio.x", "single", (uint32_t)i);
  bool lost = false;
  CHECK(box.next(&late, &e, &lost) && lost && e.seq == box.last() - rules::Inbox::RING + 1);
  char longName[80];
  memset(longName, 'a', sizeof longName - 1);
  longName[79] = 0;
  box.push(longName, "single", 0);
  uint32_t c2 = box.last() - 1;
  CHECK(box.next(&c2, &e) && strlen(e.entity) == rules::HEARD_ENTITY - 1);
  char w[rules::HEARD_WORD];
  CHECK(rules::wordOf(localevents::K_PRESS, "press", w, sizeof w) && strcmp(w, "single") == 0);
  CHECK(rules::wordOf(localevents::K_PRESS, "double_press", w, sizeof w) && strcmp(w, "double") == 0);
  CHECK(rules::wordOf(localevents::K_PRESS, "triple_press", w, sizeof w) && strcmp(w, "triple") == 0);
  CHECK(rules::wordOf(localevents::K_PRESS, "long_press", w, sizeof w) && strcmp(w, "long") == 0);
  CHECK(rules::wordOf(localevents::K_PRESS, "hold_press", w, sizeof w) && strcmp(w, "long") == 0);
  CHECK(rules::wordOf(localevents::K_BINARY, "on", w, sizeof w) && strcmp(w, "on") == 0);
  CHECK(!rules::wordOf(localevents::K_DIMMER, "rotate_left", w, sizeof w));
  CHECK(!rules::wordOf(localevents::K_PRESS, nullptr, w, sizeof w));
  // the whole way: a subscriber that copies (as mod_localrules does), a BLE button's and a GPIO button's press
  struct Ctx {
    rules::Inbox* box;
    static void fn(const localevents::Event& ev, void* c) {
      char ww[rules::HEARD_WORD];
      if (rules::wordOf(ev.kind, ev.word, ww, sizeof ww)) ((Ctx*)c)->box->push(ev.entity, ww, 5);
    }
  };
  rules::Inbox heard;
  Ctx ctx{&heard};
  CHECK(localevents::subscribe(Ctx::fn, &ctx));
  localevents::publish(localevents::Event{"blesense.hall_button", localevents::K_PRESS, "double_press", 2, 0});
  localevents::publish(localevents::Event{"blesense.hall_dimmer", localevents::K_DIMMER, "rotate_left", 3, 0});
  localevents::publish(localevents::Event{"gpio.doorbell", localevents::K_PRESS, "long_press", 1, 0});
  localevents::unsubscribe(Ctx::fn, &ctx);
  uint32_t hc = 0;
  rules::Rule pr = mkRule(rules::T_PRESS);
  snprintf(pr.source, sizeof pr.source, "blesense.hall_button");
  pr.match = rules::M_DOUBLE;
  CHECK(heard.next(&hc, &e) && rules::onPress(pr, e.entity, e.kind));
  CHECK(heard.next(&hc, &e) && strcmp(e.entity, "gpio.doorbell") == 0 && strcmp(e.kind, "long") == 0);
  CHECK(!heard.next(&hc, &e));   // the dimmer's turn is no rule's
}

static void testHealth() {
  printf("health: safe mode after 3 early crashes in a row\n");
  health::BootRecord rec = {0, false};
  bool safe = true;
  rec = health::onBoot(rec, health::RK_POWER, &safe);       // a first boot
  CHECK(!safe && rec.early == 0 && rec.running);
  rec = health::onBoot(rec, health::RK_CRASH, &safe);       // crashed before it was stable
  CHECK(!safe && rec.early == 1);
  rec = health::onBoot(rec, health::RK_CRASH, &safe);
  CHECK(!safe && rec.early == 2);
  rec = health::onBoot(rec, health::RK_CRASH, &safe);
  CHECK(safe && rec.early == 3);
  rec = health::onBoot(rec, health::RK_SOFTWARE, &safe);    // "restart normally": a reboot asked for
  CHECK(!safe && rec.early == 0);
  rec = health::onBoot(rec, health::RK_CRASH, &safe);
  rec = health::onStable(rec);                              // ran 60 s: the count is cleared
  CHECK(rec.early == 0 && !rec.running);
  rec = health::onBoot(rec, health::RK_CRASH, &safe);       // a crash after a stable boot is not early
  CHECK(!safe && rec.early == 0);

  printf("health: the weekly reboot and the watchdog\n");
  health::Weekly w = {true, 1 << 0, 4 * 60};   // Sundays 04:00
  uint32_t slot = 0;
  CHECK(!health::weeklyDue(w, true, 0, 240, 20000, 1800, 0, &slot));   // up less than an hour
  CHECK(health::weeklyDue(w, true, 0, 240, 20000, 7200, 0, &slot) && slot == 20000u * 1440u + 240u);
  CHECK(!health::weeklyDue(w, true, 0, 240, 20000, 7200, slot, &slot)); // that slot was done
  CHECK(!health::weeklyDue(w, false, 0, 240, 20000, 7200, 0, &slot));   // no clock
  CHECK(!health::weeklyDue(w, true, 1, 240, 20001, 7200, 0, &slot));    // Monday
  w.on = false;
  CHECK(!health::weeklyDue(w, true, 0, 240, 20000, 7200, 0, &slot));
  health::Watchdog wd = {health::W_ZIGMON, 30};
  CHECK(!health::watchDue(wd, 0, 0) && !health::watchDue(wd, 1799, 0) && health::watchDue(wd, 1800, 0));
  CHECK(health::watchWaitS(wd, 1) == 3600 && !health::watchDue(wd, 1800, 1) && health::watchDue(wd, 3600, 1));
  CHECK(health::watchWaitS(wd, 10) == 86400);
  wd.what = health::W_OFF;
  CHECK(!health::watchDue(wd, 999999, 0));
  CHECK(health::parseWatch("network") == health::W_NETWORK && health::parseWatch("x") < 0);
}

int main() {
  testBosch();
  testSensirion();
  testScan();
  testOneWire();
  testGpio();
  testWifi();
  testBackup();
  testRules();
  testHealth();
  printf("\ngeneric modules: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
