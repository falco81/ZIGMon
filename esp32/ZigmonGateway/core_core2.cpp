// ZIGMon ESP32 Gateway - (1.14.0) the M5Stack Core2's own parts (see core_core2.h).
#include "core_core2.h"

#if GW_WITH_SCREEN
#include <Arduino.h>
#include <M5GFX.h>

#include "core_log.h"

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
uint32_t g_vibUntil = 0;
uint32_t g_battAt = 0;
uint16_t g_battMv = 0;
bool g_charging = false;

void apply(const core2::RegOp* ops, size_t n) {
  for (size_t i = 0; i < n; i++)
    lgfx::i2c::writeRegister8(I2C_PORT, core2::PMIC_ADDR, ops[i].reg, ops[i].set, ops[i].keep, I2C_FREQ);
}

void readBattery() {
  if (g_pmic == core2::PMIC_NONE) return;
  uint8_t v[2] = {0, 0}, st = 0;
  if (lgfx::i2c::readRegister(I2C_PORT, core2::PMIC_ADDR, core2::battVoltReg(g_pmic), v, 2, I2C_FREQ).has_value())
    g_battMv = core2::battMv(g_pmic, v[0], v[1]);
  if (lgfx::i2c::readRegister(I2C_PORT, core2::PMIC_ADDR, core2::statusReg(g_pmic), &st, 1, I2C_FREQ).has_value())
    g_charging = core2::charging(g_pmic, st);
  g_battAt = millis() | 1;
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
  g_ready = true;
  readBattery();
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
  if (g_gfx.getTouchRaw(&tp, 1) < 1) return false;
  *x = tp.x;
  *y = tp.y;
  return true;
}

void backlight(uint8_t level) {
  if (g_ready) g_gfx.setBrightness(level);
}

void speaker(bool on) {
  core2::RegOp ops[core2::MAX_OPS];
  if (g_ready) apply(ops, core2::speakerOps(g_pmic, on, ops));
}

void vibrate(uint16_t ms, uint8_t strength) {
  if (!g_ready) return;
  core2::RegOp ops[core2::MAX_OPS];
  apply(ops, core2::vibrationOps(g_pmic, ms ? strength : 0, ops));
  g_vibUntil = ms ? ((millis() + ms) | 1) : 0;
}

void led(uint8_t brightness) {
  core2::RegOp ops[core2::MAX_OPS];
  if (g_ready) apply(ops, core2::ledOps(g_pmic, brightness, ops));
}

void battery(uint16_t* mv, int* percent, bool* chg) {
  if (g_ready && (!g_battAt || millis() - g_battAt > 10000)) readBattery();
  if (mv) *mv = g_battMv;
  if (percent) *percent = core2::battPercent(g_battMv);
  if (chg) *chg = g_charging;
}

void loop() {
  if (!g_ready) return;
  if (g_vibUntil && (int32_t)(millis() - g_vibUntil) >= 0) vibrate(0);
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
void loop() {}
}  // namespace core2hw
}  // namespace gw

#endif
