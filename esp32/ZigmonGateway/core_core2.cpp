// ZIGMon ESP32 Gateway - (1.14.0) the M5Stack Core2's own parts (see core_core2.h).
#include "core_core2.h"
#include "core_net.h"

#if GW_WITH_SCREEN
#include <Arduino.h>
#include <M5GFX.h>

#include <sys/time.h>
#include <time.h>

#include "core_log.h"
#include "core_ota.h"

#include <atomic>
#include <mutex>

namespace gw {
namespace core2hw {
namespace {

// M5GFX's own bus to the power chip (board_detect: I2C port 1, SDA 21, SCL 22): the same one, so the touch panel,
// the backlight and these writes never race over two drivers.
constexpr int I2C_PORT = 1;
constexpr uint32_t I2C_FREQ = 400000;

M5GFX g_gfx;
bool g_ready = false;
core2::Pmic g_pmic = core2::PMIC_NONE;
uint32_t g_battAt = 0;
uint16_t g_battMv = 0;
int g_battPct = -1;
bool g_charging = false;
int g_baseRot = -1;
uint32_t g_powAt = 0;
core2::Power g_pow = {};
// (screen 1.4.0) a haptic pattern: on, off, on ... ms; the strength
uint16_t g_seg[core2::HAP_MAX];
size_t g_segN = 0, g_segI = 0;
uint32_t g_segAt = 0;
uint8_t g_vibStrength = 70;
// (screen 1.4.0) the panel's Sleep In / Out (ILI9342: 120 ms between them, 5 ms after each - M5GFX waits the 5)
bool g_asleep = false;
uint32_t g_sleepAt = 0;

void apply(const core2::RegOp* ops, size_t n) {
  for (size_t i = 0; i < n; i++)
    lgfx::i2c::writeRegister8(I2C_PORT, core2::PMIC_ADDR, ops[i].reg, ops[i].set, ops[i].keep, I2C_FREQ);
}
bool readRegs(uint8_t addr, uint8_t reg, uint8_t* buf, size_t n) {
  return lgfx::i2c::readRegister(I2C_PORT, addr, reg, buf, n, I2C_FREQ).has_value();
}

// (screen 1.4.0) everything the power chip tells, in as few I2C reads as it takes: the AXP192's 0x56..0x7F in one,
// its status bytes, the coulomb counter; the AXP2101's ADC block 0x34..0x3D, its status and fuel gauge
void readPower() {
  core2::Power p{};
  p.pmic = g_pmic;
  p.pct = -1;
  uint8_t st[2] = {0, 0};
  bool haveSt = readRegs(core2::PMIC_ADDR, 0x00, st, 2);
  bool present = haveSt && core2::battConnected(g_pmic, st[0], st[1]);
  p.charging = haveSt && present && core2::charging(g_pmic, st[1]);
  if (g_pmic == core2::PMIC_AXP192) {
    p.vbus = haveSt && (st[0] & 0xA0) != 0;   // 0x00 bit 7 ACIN, bit 5 VBUS present
    uint8_t b[core2::AXP192_BURST_LEN];
    if (readRegs(core2::PMIC_ADDR, core2::AXP192_BURST_AT, b, sizeof b)) {
      core2::Axp192Adc a = core2::axp192Burst(b);
      if (present) p.battMv = a.battMv;
      bool acin = a.acinMv > a.vbusMv;   // the Core2 v1.0 feeds USB's 5 V to ACIN or VBUS: whichever reads
      p.vbusMv = acin ? a.acinMv : a.vbusMv;
      p.vbusMa = acin ? a.acinMa : a.vbusMa;
      p.haveVbusMv = p.haveVbusMa = p.vbus && p.vbusMv > 0;
      if (present) {
        p.battMa = (int16_t)((int)a.chargeMa - (int)a.dischargeMa);
        p.haveBattMa = true;
      }
      p.tempC10 = a.tempC10;
      p.haveTemp = true;
      p.sysMv = a.apsMv;
      p.haveSysMv = a.apsMv > 0;
    }
    uint8_t cc[8];
    if (present && readRegs(core2::PMIC_ADDR, 0xB0, cc, sizeof cc)) {
      p.coulombMah = core2::axp192CoulombMah(cc);
      p.haveCoulomb = true;
    }
    p.pct = core2::battPercent(p.battMv);
  } else if (g_pmic == core2::PMIC_AXP2101) {
    p.vbus = haveSt && (st[0] & 0x20) != 0;   // status 1 bit 5: VBUS good
    uint8_t b[10];   // 0x34 VBAT, 0x36 TS, 0x38 VBUS, 0x3A VSYS, 0x3C the die
    if (readRegs(core2::PMIC_ADDR, 0x34, b, sizeof b)) {
      if (present) p.battMv = core2::adc14(b[0], b[1]);
      if (p.vbus) { p.vbusMv = core2::adc14(b[4], b[5]); p.haveVbusMv = p.vbusMv > 0; }
      p.sysMv = core2::adc14(b[6], b[7]);
      p.haveSysMv = p.sysMv > 0;
      p.tempC10 = core2::axp2101TempC10(b[8], b[9]);
      p.haveTemp = true;
    }
    uint8_t g = 0xFF;
    if (present && readRegs(core2::PMIC_ADDR, 0xA4, &g, 1) && g <= 100) {
      p.pct = g;
      p.gauge = true;
    } else {
      p.pct = core2::battPercent(p.battMv);
    }
  }
  g_pow = p;
  g_battMv = p.battMv;
  g_battPct = p.pct;
  g_charging = p.charging;
  g_powAt = g_battAt = millis() | 1;
}

// (screen 1.5.0) the IMU, found once: an MPU6886 (WHO_AM_I) or a BMI270 (CHIP_ID), set to measure the acceleration
// only (the gyroscope off: a few uA more than asleep)
sdlogic::Imu g_imu = sdlogic::IMU_NONE;
void imuFind() {
  auto who = lgfx::i2c::readRegister8(I2C_PORT, sdlogic::IMU_ADDR, 0x75, I2C_FREQ);
  auto cid = who.has_value() && who.value() == 0x19 ? who : lgfx::i2c::readRegister8(I2C_PORT, sdlogic::IMU_ADDR, 0x00, I2C_FREQ);
  g_imu = sdlogic::imuFrom(who.has_value() ? who.value() : -1, cid.has_value() ? cid.value() : -1);
  auto w = [](uint8_t reg, uint8_t v) { lgfx::i2c::writeRegister8(I2C_PORT, sdlogic::IMU_ADDR, reg, v, 0, I2C_FREQ); };
  if (g_imu == sdlogic::IMU_MPU6886) {
    w(0x6B, 0x00);   // PWR_MGMT_1: awake
    delay(10);
    w(0x6B, 0x01);   // the PLL clock
    w(0x1C, 0x10);   // ACCEL_CONFIG: +-8 g
    w(0x1D, 0x00);   // ACCEL_CONFIG2: the default filter
    w(0x6C, 0x07);   // PWR_MGMT_2: the gyroscope's three axes off
  } else if (g_imu == sdlogic::IMU_BMI270) {
    w(0x7C, 0x00);   // PWR_CONF: no advanced power save
    delay(2);
    w(0x40, 0xA8);   // ACC_CONF: 100 Hz, normal
    w(0x41, 0x01);   // ACC_RANGE: +-4 g
    w(0x7D, 0x04);   // PWR_CTRL: the accelerometer on
  }
  if (g_imu) LOGI("core2", "IMU: %s at 0x68", sdlogic::imuName(g_imu));
}

// (screen 1.4.0) the BM8563: the system clock from it when nothing set it yet (no NTP so early)
void clockFromRtc() {
  if (time(nullptr) >= (time_t)GW_CLOCK_VALID_FROM) return;
  uint8_t r[7];
  int64_t utc = 0;
  if (!readRegs(core2::RTC_ADDR, core2::RTC_REG, r, sizeof r)) { LOGI("core2", "no RTC answered at 0x51"); return; }
  if (!core2::rtcDecode(r, &utc) || utc < (int64_t)GW_CLOCK_VALID_FROM) {
    LOGI("core2", "the RTC's time is not valid (it lost its supply): waiting for NTP");
    return;
  }
  struct timeval tv = {(time_t)utc, 0};
  settimeofday(&tv, nullptr);
  LOGI("core2", "the clock set from the RTC (until NTP answers)");
}

}  // namespace

bool begin() {
  if (g_ready) return true;
  // M5GFX finds the board, powers the panel and the backlight through the power chip and sets the touch panel up
  if (!g_gfx.init()) {
    LOGW("core2", "the display did not answer");
    return false;
  }
  g_gfx.setBrightness(0);
  g_gfx.fillScreen(0);
  auto id = lgfx::i2c::readRegister8(I2C_PORT, core2::PMIC_ADDR, core2::REG_CHIP_ID, I2C_FREQ);
  g_pmic = id.has_value() ? core2::pmicFromId(id.value()) : core2::PMIC_NONE;
  core2::RegOp ops[core2::MAX_OPS];
  apply(ops, core2::adcOps(g_pmic, ops));
  apply(ops, core2::speakerOps(g_pmic, false, ops));
  apply(ops, core2::vibrationOps(g_pmic, 0, ops));
  apply(ops, core2::chargerOps(g_pmic, ops));     // (screen 1.4.0) 4.2 V at a safe current, the RTC's cell, a 6 s off
  apply(ops, core2::pekEnableOps(g_pmic, ops));   // (screen 1.4.0) the power button's click in the IRQ status
  uint8_t st = core2::pekStatusReg(g_pmic);
  if (st) lgfx::i2c::writeRegister8(I2C_PORT, core2::PMIC_ADDR, st, core2::pekMask(g_pmic), 0, I2C_FREQ);   // a press before
  g_baseRot = g_gfx.getRotation();
  g_ready = true;
  readPower();
  clockFromRtc();
  imuFind();
  LOGI("core2", "display %dx%d, power chip %s, battery %u mV%s", (int)g_gfx.width(), (int)g_gfx.height(), core2::pmicName(g_pmic),
       (unsigned)g_battMv, g_charging ? " (charging)" : "");
  return true;
}

bool ready() { return g_ready; }
core2::Pmic pmic() { return g_pmic; }
m5gfx::M5GFX& display() { return g_gfx; }

bool touch(int* x, int* y) {
  if (!g_ready) return false;
  lgfx::touch_point_t tp;
  if (g_gfx.getTouchRaw(&tp, 1) < 1) return false;   // M5GFX checks the touch INT line (39) first: cheap untouched
  *x = tp.x;
  *y = tp.y;
  return true;
}

void backlight(uint8_t level) {
  if (!g_ready) return;
  // (1.16.1) the power chip written directly (core2::backlightOps): the full range, from just lit to the brightest
  core2::RegOp ops[core2::MAX_OPS];
  size_t n = core2::backlightOps(g_pmic, level, ops);
  if (n) apply(ops, n);
  else g_gfx.setBrightness(level);
}

bool panelSleep(bool on) {
  if (!g_ready) return true;
  if (on == g_asleep) return true;
  if (g_sleepAt && millis() - g_sleepAt < 125) return false;   // 120 ms between Sleep Out and Sleep In
  if (on) g_gfx.sleep();       // backlight 0, Display OFF + Sleep In; the touch panel stays awake
  else g_gfx.wakeup();
  g_asleep = on;
  g_sleepAt = millis() | 1;
  return true;
}
bool panelAsleep() { return g_asleep; }

void speaker(bool on) {
  core2::RegOp ops[core2::MAX_OPS];
  if (g_ready) apply(ops, core2::speakerOps(g_pmic, on, ops));
}

namespace {
void motor(bool on) {
  core2::RegOp ops[core2::MAX_OPS];
  apply(ops, core2::vibrationOps(g_pmic, on ? g_vibStrength : 0, ops));
}
}  // namespace

void vibrate(uint16_t ms, uint8_t strength) {
  if (!g_ready) return;
  g_vibStrength = strength;
  g_seg[0] = ms;
  g_segN = ms ? 1 : 0;
  g_segI = 0;
  g_segAt = millis();
  motor(ms != 0);
}

void haptic(core2::Haptic h, uint8_t strength) {
  if (!g_ready || !strength) return;
  g_vibStrength = strength;
  g_segN = core2::hapticPattern(h, g_seg);
  g_segI = 0;
  g_segAt = millis();
  motor(true);
}

void led(uint8_t brightness) {
  core2::RegOp ops[core2::MAX_OPS];
  if (g_ready) apply(ops, core2::ledOps(g_pmic, brightness, ops));
}

void battery(uint16_t* mv, int* percent, bool* chg) {
  if (g_ready && (!g_battAt || millis() - g_battAt > 5000)) readPower();
  if (mv) *mv = g_battMv;
  if (percent) *percent = g_battPct;
  if (chg) *chg = g_charging;
}

void power(core2::Power* out) {
  if (!g_ready) { *out = core2::Power{}; out->pct = -1; return; }
  if (!g_powAt || millis() - g_powAt >= 2000) readPower();   // one reading every 2 s at most
  *out = g_pow;
}

core2::Pek powerKey() {
  uint8_t reg = core2::pekStatusReg(g_pmic), st = 0;
  if (!g_ready || !reg) return core2::PEK_NONE;
  if (!readRegs(core2::PMIC_ADDR, reg, &st, 1)) return core2::PEK_NONE;
  uint8_t bits = (uint8_t)(st & core2::pekMask(g_pmic));
  if (!bits) return core2::PEK_NONE;
  lgfx::i2c::writeRegister8(I2C_PORT, core2::PMIC_ADDR, reg, bits, 0, I2C_FREQ);   // cleared by writing them 1
  return core2::pekOf(g_pmic, st);
}

void flip(bool on) {
  if (!g_ready || g_baseRot < 0) return;
  g_gfx.setRotation((uint8_t)((g_baseRot + (on ? 2 : 0)) & 3));
}

bool rtcWrite(uint32_t utc) {
  if (!g_ready || utc < GW_CLOCK_VALID_FROM) return false;
  uint8_t r[7];
  core2::rtcEncode((int64_t)utc, r);
  bool ok = true;
  for (size_t i = 0; i < sizeof r; i++)
    ok = lgfx::i2c::writeRegister8(I2C_PORT, core2::RTC_ADDR, (uint8_t)(core2::RTC_REG + i), r[i], 0, I2C_FREQ).has_value() && ok;
  return ok;
}

namespace {
std::atomic<int> g_boosts{0};
std::atomic<bool> g_dark{false};
std::atomic<uint32_t> g_mhz{0};
portMUX_TYPE g_cpuMux = portMUX_INITIALIZER_UNLOCKED;
std::mutex g_cpuMx;
void cpuApply() {
  std::lock_guard<std::mutex> l(g_cpuMx);   // one change at a time, whichever task asks
  uint32_t want = core2::cpuMhzFor(g_dark, true, g_boosts, ota::busy());
  if (want == g_mhz.load()) return;
  g_mhz = want;
  setCpuFrequencyMhz(want);
  LOGD("core2", "CPU %lu MHz (%s)", (unsigned long)want, want == core2::CPU_SAVE ? "the display dark: saving" : "full speed");
}
}  // namespace
void cpuDark(bool d) {
  g_dark = d;
  cpuApply();
  net::darkSave(d);   // (1.16.3) Wi-Fi modem sleep while dark too: connected, a little slower to answer
}
void cpuBoost(bool on) {
  portENTER_CRITICAL(&g_cpuMux);
  g_boosts += on ? 1 : -1;
  if (g_boosts < 0) g_boosts = 0;
  portEXIT_CRITICAL(&g_cpuMux);
  if (on) cpuApply();   // at once: the task that asked runs at full speed from here (lowered again by the screen's loop)
}
uint32_t cpuMhz() { return g_mhz.load() ? g_mhz.load() : getCpuFrequencyMhz(); }

sdlogic::Imu imu() { return g_imu; }
bool imuAccel(int32_t* x, int32_t* y, int32_t* z) {
  if (!g_ready || !g_imu) return false;
  uint8_t b[6];
  if (!readRegs(sdlogic::IMU_ADDR, g_imu == sdlogic::IMU_MPU6886 ? 0x3B : 0x0C, b, sizeof b)) return false;
  sdlogic::imuAccel(g_imu, b, x, y, z);
  return true;
}

void loop() {
  if (!g_ready) return;
  // the haptic pattern's next segment
  if (g_segN && millis() - g_segAt >= g_seg[g_segI]) {
    g_segAt = millis();
    if (++g_segI >= g_segN) {
      g_segN = 0;
      motor(false);
    } else {
      motor((g_segI & 1) == 0);   // even segments on, odd off
    }
  }
}

}  // namespace core2hw
}  // namespace gw

#else  // not a Core2 build: nothing to drive

namespace gw {
namespace core2hw {
bool begin() { return false; }
bool ready() { return false; }
core2::Pmic pmic() { return core2::PMIC_NONE; }
bool touch(int*, int*) { return false; }
void backlight(uint8_t) {}
void speaker(bool) {}
void vibrate(uint16_t, uint8_t) {}
void led(uint8_t) {}
void battery(uint16_t* mv, int* percent, bool* chg) {
  if (mv) *mv = 0;
  if (percent) *percent = -1;
  if (chg) *chg = false;
}
void power(core2::Power* out) {
  *out = core2::Power{};
  out->pct = -1;
}
core2::Pek powerKey() { return core2::PEK_NONE; }
void flip(bool) {}
bool panelSleep(bool) { return true; }
bool panelAsleep() { return false; }
void haptic(core2::Haptic, uint8_t) {}
bool rtcWrite(uint32_t) { return false; }
void cpuDark(bool) {}
void cpuBoost(bool) {}
uint32_t cpuMhz() { return 0; }
sdlogic::Imu imu() { return sdlogic::IMU_NONE; }
bool imuAccel(int32_t*, int32_t*, int32_t*) { return false; }
void loop() {}
}  // namespace core2hw
}  // namespace gw

#endif
