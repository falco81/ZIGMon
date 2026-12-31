// ZIGMon ESP32 Gateway - (1.14.0) the M5Stack Core2's portable logic: its power chip's registers (an AXP192 on
// v1.0, an AXP2101 on v1.1), the battery from their ADC bytes, the screen's layout and the deck's pages
// (PROTOCOL.md 25). No hardware here: core_core2.cpp does the I2C, mod_screen.cpp and mod_deck.cpp draw.
// Unit-tested in esp32/tests/test_core2.cpp.
//
// The registers: M5Unified 0.3.2 (utility/Power_Class.inl, utility/power/AXP192_Class.inl, AXP2101_Class.inl) and
// M5GFX 0.3.2 (board_detect/m5/pmic_ops.hpp), which bring the display, its backlight and the touch panel up
// themselves. What is left to the gateway: the speaker's amplifier (AXP192 GPIO2, AXP2101 ALDO3), the vibration
// motor (AXP192 LDO3, AXP2101 DLDO1), the green LED (AXP192 GPIO1 as PWM, AXP2101 CHGLED) and the battery.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace gw {
namespace core2 {

// ---- the power chip --------------------------------------------------------------------------------------------
constexpr uint8_t PMIC_ADDR = 0x34;      // both chips answer here
constexpr uint8_t REG_CHIP_ID = 0x03;    // AXP192: 0x03, AXP2101: 0x4A
enum Pmic : uint8_t { PMIC_NONE = 0, PMIC_AXP192 = 1, PMIC_AXP2101 = 2 };

inline Pmic pmicFromId(int id) { return id == 0x03 ? PMIC_AXP192 : id == 0x4A ? PMIC_AXP2101 : PMIC_NONE; }
inline const char* pmicName(Pmic p) { return p == PMIC_AXP192 ? "AXP192" : p == PMIC_AXP2101 ? "AXP2101" : "none"; }

// One register write: new = (old & keep) | set. keep 0 = the whole register written.
struct RegOp {
  uint8_t reg;
  uint8_t set;
  uint8_t keep;
};
constexpr size_t MAX_OPS = 4;

// The speaker's amplifier (the NS4168's enable): AXP192 GPIO2 floating (on) or low (off), AXP2101 ALDO3 3.3 V.
inline size_t speakerOps(Pmic p, bool on, RegOp* out) {
  if (p == PMIC_AXP192) {
    out[0] = {0x93, (uint8_t)(on ? 0x06 : 0x05), 0x00};
    return 1;
  }
  if (p == PMIC_AXP2101) {
    out[0] = {0x94, 28, 0x00};                                   // ALDO3: (3300 - 500) / 100
    out[1] = {0x90, (uint8_t)(on ? 0x04 : 0x00), (uint8_t)(on ? 0xFF : 0xFB)};
    return 2;
  }
  return 0;
}

// The vibration motor: AXP192 LDO3 (reg 0x28 low nibble, enable 0x12 bit 3), AXP2101 DLDO1 (0x99, enable 0x90 bit 7).
// strength 0 = off, 1..100 = 2.5 .. 3.3 V on both chips (screen 1.4.0: the motor starts at about 2.3 V and is rated
// 3.0 V, 2.5-3.6 V - M5Stack's vibration document; below 2.5 V a short pulse was barely felt).
inline size_t vibrationOps(Pmic p, uint8_t strength, RegOp* out) {
  if (strength > 100) strength = 100;
  if (p == PMIC_AXP192) {
    // (mV - 1800) / 100 in the low nibble: 7 (2.5 V) .. 15 (3.3 V)
    uint8_t v = strength ? (uint8_t)(7 + (strength * 8 + 50) / 100) : 0;
    if (v > 15) v = 15;
    out[0] = {0x28, v, 0xF0};
    out[1] = {0x12, (uint8_t)(strength ? 0x08 : 0x00), (uint8_t)(strength ? 0xFF : 0xF7)};
    return 2;
  }
  if (p == PMIC_AXP2101) {
    // (mV - 500) / 100: 20 (2.5 V) .. 28 (3.3 V), at most 0x1C
    uint8_t v = strength ? (uint8_t)(20 + (strength * 8 + 50) / 100) : 0;
    if (v > 0x1C) v = 0x1C;
    out[0] = {0x99, v, 0x00};
    out[1] = {0x90, (uint8_t)(strength ? 0x80 : 0x00), (uint8_t)(strength ? 0xFF : 0x7F)};
    return 2;
  }
  return 0;
}

// (screen 1.4.0) the patterns: a tap 40 ms; a hold that fires two pulses; an alert three longer ones. on, off, on...
// in ms; the count of segments
enum Haptic : uint8_t { HAP_TAP = 0, HAP_HOLD, HAP_ALERT };
constexpr size_t HAP_MAX = 5;
inline size_t hapticPattern(Haptic h, uint16_t* seg) {
  if (h == HAP_HOLD) { seg[0] = 45; seg[1] = 70; seg[2] = 45; return 3; }
  if (h == HAP_ALERT) { seg[0] = 120; seg[1] = 90; seg[2] = 120; seg[3] = 90; seg[4] = 120; return 5; }
  seg[0] = 40;
  return 1;
}

// (1.16.1) The backlight, 0 = off, 1..255 = dimmest..brightest, written to the power chip directly. M5GFX's own
// mapping starts at 2.5 V - the LEDs already well lit there, so "1 %" was far from dark (the Pi's same complaint) -
// and the AXP2101's ends at 3.3 V in 100 mV steps. Here the supply goes from just above the LEDs' threshold up to
// 3.3 V: AXP192 DCDC3 2.3-3.3 V in 25 mV steps (0x27: 0.7 V + n x 25 mV, n 64..104; enable 0x12 bit 1),
// AXP2101 BLDO1 2.2-3.3 V in 100 mV steps (0x96: 0.5 V + n x 100 mV, n 17..28; enable 0x90 bit 4).
constexpr uint8_t BL192_MIN = 64, BL192_MAX = 104, BL2101_MIN = 17, BL2101_MAX = 28;
inline uint8_t backlightStep(Pmic p, uint8_t level) {
  uint8_t lo = p == PMIC_AXP192 ? BL192_MIN : BL2101_MIN, hi = p == PMIC_AXP192 ? BL192_MAX : BL2101_MAX;
  if (level <= 1) return lo;
  return (uint8_t)(lo + ((uint32_t)(level - 1) * (uint32_t)(hi - lo) + 127u) / 254u);
}
inline size_t backlightOps(Pmic p, uint8_t level, RegOp* out) {
  if (p == PMIC_AXP192) {
    if (!level) { out[0] = {0x12, 0x00, (uint8_t)~0x02}; return 1; }
    out[0] = {0x27, backlightStep(p, level), 0x80};
    out[1] = {0x12, 0x02, 0xFF};
    return 2;
  }
  if (p == PMIC_AXP2101) {
    if (!level) { out[0] = {0x90, 0x00, (uint8_t)~0x10}; return 1; }
    out[0] = {0x96, backlightStep(p, level), 0x00};
    out[1] = {0x90, 0x10, 0xFF};
    return 2;
  }
  return 0;
}

// The green LED: AXP192 GPIO1 as PWM (0x92 = 0x02, duty in 0x9A, 255 = dark: the LED is on the low side),
// AXP2101 CHGLED (0x69: 0x05 = dark, 0x35 = lit, no brightness in between).
inline size_t ledOps(Pmic p, uint8_t brightness, RegOp* out) {
  if (p == PMIC_AXP192) {
    out[0] = {0x92, 0x02, 0x00};
    out[1] = {0x9A, (uint8_t)(255 - brightness), 0x00};
    return 2;
  }
  if (p == PMIC_AXP2101) {
    out[0] = {0x69, (uint8_t)(brightness ? 0x35 : 0x05), 0x00};
    return 1;
  }
  return 0;
}

// The ADC channels: AXP192 0x82 = 0xFF (the battery's voltage and current, ACIN, VBUS, APS, TS; screen 1.4.0: the
// Battery page), 0x83 bit 7 (the chip's temperature) and the coulomb counter on (0xB8 = 0x80); AXP2101 0x30 (all of
// them: the battery, TS, VBUS, VSYS, the die's temperature).
inline size_t adcOps(Pmic p, RegOp* out) {
  if (p == PMIC_AXP192) { out[0] = {0x82, 0xFF, 0x00}; out[1] = {0x83, 0x80, 0xFF}; out[2] = {0xB8, 0x80, 0x00}; return 3; }
  if (p == PMIC_AXP2101) { out[0] = {0x30, 0x3F, 0x00}; return 1; }
  return 0;
}

// Where the battery is read: the voltage's two ADC bytes and the status byte (screen 1.4.0: on the AXP192 its charge
// status 0x01, not the power status 0x00 - bit 2 there is the current's direction, not charging).
inline uint8_t battVoltReg(Pmic p) { return p == PMIC_AXP192 ? 0x78 : p == PMIC_AXP2101 ? 0x34 : 0; }
inline uint8_t statusReg(Pmic p) { return p == PMIC_AXP192 ? 0x01 : p == PMIC_AXP2101 ? 0x01 : 0; }
// (screen 1.4.0) a battery connected, from the chip: AXP192 0x01 bit 5, AXP2101 0x00 bit 3 (st0 = 0x00, st1 = 0x01)
inline bool battConnected(Pmic p, uint8_t st0, uint8_t st1) {
  if (p == PMIC_AXP192) return (st1 & 0x20) != 0;
  if (p == PMIC_AXP2101) return (st0 & 0x08) != 0;
  return false;
}

// The battery's voltage in mV from its two ADC bytes: AXP192 12 bits, 1.1 mV a step; AXP2101 14 bits, 1 mV a step.
inline uint16_t battMv(Pmic p, uint8_t hi, uint8_t lo) {
  if (p == PMIC_AXP192) return (uint16_t)((((uint32_t)hi << 4) | (lo & 0x0F)) * 11u / 10u);
  if (p == PMIC_AXP2101) return (uint16_t)((((uint32_t)hi & 0x3F) << 8) | lo);
  return 0;
}
// Charging, from the status byte: AXP192 reg 0x01 bit 6 (charging), AXP2101 reg 0x01 bits 6:5 = 01.
inline bool charging(Pmic p, uint8_t status) {
  if (p == PMIC_AXP192) return (status & 0x40) != 0;
  if (p == PMIC_AXP2101) return (status & 0x60) == 0x20;
  return false;
}
// No battery (or not read): 0 (the chip says none) or under 2.5 V.
inline bool battPresent(uint16_t mv) { return mv >= 2500; }
// (screen 1.4.0) the level from the voltage (the AXP192, which has no fuel gauge): a Li-ion cell's resting curve,
// 3.30 V empty .. 4.15 V full, straight between its points
inline int battPercent(uint16_t mv) {
  if (!battPresent(mv)) return -1;
  static const uint16_t V[] = {3300, 3500, 3650, 3700, 3730, 3760, 3800, 3840, 3900, 3970, 4050, 4150};
  static const uint8_t P[] = {0, 5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
  if (mv <= V[0]) return 0;
  for (size_t i = 1; i < sizeof V / sizeof V[0]; i++)
    if (mv < V[i]) return P[i - 1] + (int)((mv - V[i - 1]) * (uint32_t)(P[i] - P[i - 1]) / (V[i] - V[i - 1]));
  return 100;
}

// ---- (screen 1.4.0) the power chip in full: the Battery page and the web page's Battery card ---------------------
// AXP192 (datasheet 9.x, M5Unified AXP192_Class): ACIN 0x56 (12 bit, 1.7 mV) / 0x58 (0.625 mA), VBUS 0x5A (1.7 mV) /
// 0x5C (0.375 mA), the chip 0x5E (12 bit, 0.1 C from -144.7 C), the battery's charge 0x7A and discharge 0x7C current
// (13 bit, 0.5 mA). AXP2101 (M5Unified AXP2101_Class, XPowersLib): VBUS 0x38 and VSYS 0x3A (14 bit, mV), the die
// 0x3C (22 C + (7274 - raw) / 20), the fuel gauge's per cent 0xA4; it measures no current (hidden there).
inline uint16_t adc12(uint8_t hi, uint8_t lo) { return (uint16_t)(((uint16_t)hi << 4) | (lo & 0x0F)); }
inline uint16_t adc13(uint8_t hi, uint8_t lo) { return (uint16_t)(((uint16_t)hi << 5) | (lo & 0x1F)); }
inline uint16_t adc14(uint8_t hi, uint8_t lo) { return (uint16_t)((((uint16_t)hi & 0x3F) << 8) | lo); }
inline uint16_t axp192Mv17(uint8_t hi, uint8_t lo) { return (uint16_t)(adc12(hi, lo) * 17u / 10u); }       // ACIN, VBUS
inline uint16_t axp192VbusMa(uint8_t hi, uint8_t lo) { return (uint16_t)(adc12(hi, lo) * 375u / 1000u); }
inline uint16_t axp192AcinMa(uint8_t hi, uint8_t lo) { return (uint16_t)(adc12(hi, lo) * 625u / 1000u); }
inline uint16_t axp192BattMa(uint8_t hi, uint8_t lo) { return (uint16_t)(adc13(hi, lo) / 2u); }
inline int16_t axp192TempC10(uint8_t hi, uint8_t lo) { return (int16_t)((int)adc12(hi, lo) - 1447); }
inline int16_t axp2101TempC10(uint8_t hi, uint8_t lo) { return (int16_t)(220 + (7274 - (int)adc14(hi, lo)) / 2); }

// What the Battery page shows; have* false = not readable on this chip (hidden, never shown as 0).
struct Power {
  Pmic pmic;
  uint16_t battMv;        // 0 = no battery
  int pct;                // -1 = none
  bool gauge;             // pct from the chip's fuel gauge (AXP2101), else from the voltage
  bool charging;
  bool vbus;              // USB power present
  bool haveVbusMv, haveVbusMa, haveBattMa, haveTemp, haveSysMv;
  uint16_t vbusMv, vbusMa, sysMv;
  int16_t battMa;         // + into the battery, - out of it
  int16_t tempC10;        // the chip's temperature, 0.1 C
  bool haveCoulomb;       // (AXP192) the charge counted since start, mAh net
  int32_t coulombMah;
};
// (screen 1.4.0) the AXP192's ADC registers 0x56..0x7F in one read (42 bytes): ACIN, VBUS, the chip's temperature,
// the battery's charge and discharge current, APS (the system's supply, 1.4 mV). b[0] = 0x56.
constexpr uint8_t AXP192_BURST_AT = 0x56;
constexpr size_t AXP192_BURST_LEN = 0x80 - 0x56;
struct Axp192Adc {
  uint16_t acinMv, acinMa, vbusMv, vbusMa, battMv, chargeMa, dischargeMa, apsMv;
  int16_t tempC10;
};
inline Axp192Adc axp192Burst(const uint8_t* b) {
  auto at = [&](uint8_t reg) { return b + (reg - AXP192_BURST_AT); };
  Axp192Adc a;
  a.acinMv = axp192Mv17(at(0x56)[0], at(0x56)[1]);
  a.acinMa = axp192AcinMa(at(0x58)[0], at(0x58)[1]);
  a.vbusMv = axp192Mv17(at(0x5A)[0], at(0x5A)[1]);
  a.vbusMa = axp192VbusMa(at(0x5C)[0], at(0x5C)[1]);
  a.tempC10 = axp192TempC10(at(0x5E)[0], at(0x5E)[1]);
  a.battMv = battMv(PMIC_AXP192, at(0x78)[0], at(0x78)[1]);
  a.chargeMa = axp192BattMa(at(0x7A)[0], at(0x7A)[1]);
  a.dischargeMa = axp192BattMa(at(0x7C)[0], at(0x7C)[1]);
  a.apsMv = (uint16_t)(adc12(at(0x7E)[0], at(0x7E)[1]) * 14u / 10u);
  return a;
}
// the AXP192's coulomb counter (0xB0..0xB7: charged, discharged, 32 bit each; enabled by 0xB8 = 0x80): mAh, net
// (65536 x 0.5 mA / 3600 / 25 Hz per count, the datasheet's formula)
inline int32_t axp192CoulombMah(const uint8_t* b) {
  uint32_t c = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
  uint32_t d = (uint32_t)b[4] << 24 | (uint32_t)b[5] << 16 | (uint32_t)b[6] << 8 | b[7];
  int64_t diff = (int64_t)c - (int64_t)d;
  return (int32_t)(diff * 32768 / 3600 / 25);
}

// (screen 1.4.0) the charger and the power button's timing, written once at start. AXP192 (datasheet 9.5): 0x33 =
// charging on, 4.2 V, 190 mA (half the 390 mAh cell's C), its end current kept; 0x35 = the RTC's backup cell charged at
// 3.0 V, 200 uA; 0x36 = power-on 512 ms, long press 1.5 s, power off by a 6 s press. AXP2101 (XPowersLib): 0x62 =
// 200 mA (0.4 C of the 500 mAh cell), 0x64 = 4.2 V, 0x27 = power off by a 6 s press (the IRQ time kept).
inline size_t chargerOps(Pmic p, RegOp* out) {
  if (p == PMIC_AXP192) {
    out[0] = {0x33, 0xC1, 0x10};
    out[1] = {0x35, 0xA2, 0x00};
    out[2] = {0x36, 0x5D, 0x00};
    return 3;
  }
  if (p == PMIC_AXP2101) {
    out[0] = {0x62, 0x08, 0xE0};
    out[1] = {0x64, 0x03, 0xF8};
    out[2] = {0x27, 0x01, 0xFC};
    return 3;
  }
  return 0;
}

// the battery's power in mW (V x I; + charging, - discharging); false without a current
inline bool battMw(const Power& p, int32_t* mw) {
  if (!p.haveBattMa || !battPresent(p.battMv)) return false;
  *mw = (int32_t)p.battMv * p.battMa / 1000;
  return true;
}
// where the power comes from
inline const char* powerSource(const Power& p) {
  if (p.vbus) return battPresent(p.battMv) ? (p.charging ? "USB, charging" : "USB, battery full") : "USB, no battery";
  return battPresent(p.battMv) ? "Battery" : "Unknown";
}
// The Core2's LiPo (390 mAh, M5Stack's spec); an estimate, not a measurement
constexpr uint32_t BATT_MAH = 390;
// minutes to full (charging) or left (discharging) from the current: -1 = no estimate. Charging slows past 80 %:
// the last fifth counts double.
inline int etaFromCurrent(int pct, int battMa, bool charging) {
  if (pct < 0 || battMa == 0) return -1;
  if (charging) {
    if (battMa <= 0 || pct >= 100) return -1;
    uint32_t lin = (uint32_t)(100 - pct) * BATT_MAH * 60u / 100u;
    uint32_t tail = pct < 80 ? 20u * BATT_MAH * 60u / 100u : (uint32_t)(100 - pct) * BATT_MAH * 60u / 100u;
    return (int)((lin + tail) / (uint32_t)battMa);
  }
  if (battMa >= 0) return -1;
  return (int)((uint32_t)pct * BATT_MAH * 60u / 100u / (uint32_t)(-battMa));
}
// minutes from the level's trend (the AXP2101: no current): pct0 then pct1 dtS seconds later; -1 = no estimate
inline int etaFromTrend(int pct0, int pct1, uint32_t dtS, bool charging) {
  if (pct0 < 0 || pct1 < 0 || dtS < 120) return -1;
  int d = pct1 - pct0;
  if (charging ? d <= 0 : d >= 0) return -1;
  int left = charging ? 100 - pct1 : pct1;
  int ad = d < 0 ? -d : d;
  return (int)((uint32_t)left * dtS / (uint32_t)ad / 60u);
}
// "1 h 20 min", "45 min", "" for none
inline void etaText(int min, char* out, size_t cap) {
  if (min < 0) { if (cap) out[0] = 0; return; }
  if (min < 60) snprintf(out, cap, "%d min", min);
  else if (min < 48 * 60) snprintf(out, cap, "%d h %d min", min / 60, min % 60);
  else snprintf(out, cap, "%d h", min / 60);
}
// "4.10 V", "-120 mA" ...
inline void voltText(uint16_t mv, char* out, size_t cap) { snprintf(out, cap, "%u.%02u V", (unsigned)(mv / 1000), (unsigned)(mv % 1000 / 10)); }
inline void tempText(int16_t c10, char* out, size_t cap) {
  int a = c10 < 0 ? -c10 : c10;
  snprintf(out, cap, "%s%d.%d \xC2\xB0" "C", c10 < 0 ? "-" : "", a / 10, a % 10);
}
// (screen 1.6.0) When the battery's entities are told (screen.battery, screen.charging): the power chip is read every
// 10 s and its level and voltage wander (a fuel gauge's 99/100, the voltage with the load), which emitted both every
// reading. screen.charging: only when charging, USB power or the battery's presence changed. screen.battery: at once
// with those; a level that moved by 1 % or more at most once a minute; the voltage / current alone (its attributes)
// at most every 5 minutes, when it moved 50 mV or more.
constexpr uint32_t BATT_LEVEL_MIN_MS = 60000, BATT_ATTRS_MIN_MS = 300000;
struct BattSent {
  bool any = false;          // something was told
  bool charging = false, vbus = false, present = false;
  int pct = -1;
  uint16_t mv = 0;
  uint32_t atMs = 0;         // when screen.battery was last told
};
struct BattEmit {
  bool battery, charging;
};
inline BattEmit battEmit(BattSent& s, bool charging, bool vbus, uint16_t mv, int pct, uint32_t nowMs) {
  bool present = battPresent(mv);
  BattEmit e{false, false};
  if (!s.any || charging != s.charging || vbus != s.vbus || present != s.present) {
    e.battery = e.charging = true;
  } else {
    uint32_t since = nowMs - s.atMs;
    int dp = pct > s.pct ? pct - s.pct : s.pct - pct;
    uint16_t dmv = mv > s.mv ? (uint16_t)(mv - s.mv) : (uint16_t)(s.mv - mv);
    if (dp >= 1 && since >= BATT_LEVEL_MIN_MS) e.battery = true;
    else if (dmv >= 50 && since >= BATT_ATTRS_MIN_MS) e.battery = true;
  }
  if (e.charging) {
    s.charging = charging;
    s.vbus = vbus;
    s.present = present;
  }
  if (e.battery) {
    s.any = true;
    s.pct = pct;
    s.mv = mv;
    s.atMs = nowMs;
  }
  return e;
}

// the last minutes: one sample every POWER_EVERY_S, POWER_SAMPLES kept (the page's chart, the web page's)
constexpr uint32_t POWER_EVERY_S = 10;
constexpr int POWER_SAMPLES = 60;   // 10 minutes
struct PowerSample {
  uint16_t mv;
  int16_t ma;     // INT16_MIN: not measured
  int8_t pct;
  uint8_t flags;  // 1 charging, 2 USB
};
struct PowerRing {
  PowerSample s[POWER_SAMPLES];
  int n = 0, head = 0;   // head: where the next goes
  void push(const PowerSample& x) {
    s[head] = x;
    head = (head + 1) % POWER_SAMPLES;
    if (n < POWER_SAMPLES) n++;
  }
  // i = 0 the oldest
  const PowerSample& at(int i) const { return s[(head - n + i + 2 * POWER_SAMPLES) % POWER_SAMPLES]; }
  // the range of the voltage (mV) and of the current (mA, the measured ones)
  bool mvRange(uint16_t* lo, uint16_t* hi) const {
    bool any = false;
    for (int i = 0; i < n; i++) {
      uint16_t v = at(i).mv;
      if (!v) continue;
      if (!any || v < *lo) *lo = v;
      if (!any || v > *hi) *hi = v;
      any = true;
    }
    return any;
  }
  bool maRange(int16_t* lo, int16_t* hi) const {
    bool any = false;
    for (int i = 0; i < n; i++) {
      int16_t v = at(i).ma;
      if (v == INT16_MIN) continue;
      if (!any || v < *lo) *lo = v;
      if (!any || v > *hi) *hi = v;
      any = true;
    }
    return any;
  }
};

// ---- (screen 1.4.0) the BM8563 real-time clock (internal I2C 0x51): seconds .. years at 0x02..0x08 in BCD ----------
// 0x02 bit 7 VL: the clock lost its supply (not to be trusted); 0x07 bit 7 the century (set: 1900s). Kept in UTC.
constexpr uint8_t RTC_ADDR = 0x51;
constexpr uint8_t RTC_REG = 0x02;
inline uint8_t bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
inline int unbcd(uint8_t b) { return (b >> 4) * 10 + (b & 0x0F); }
// days from 1970-01-01 to y-m-d (Howard Hinnant's days_from_civil)
inline int64_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  int64_t era = (y >= 0 ? y : y - 399) / 400;
  int64_t yoe = y - era * 400;
  int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}
// the clock's 7 bytes into Unix seconds (UTC); false when VL is set or a field is out of range
inline bool rtcDecode(const uint8_t* r, int64_t* utc) {
  if (r[0] & 0x80) return false;
  int sec = unbcd(r[0] & 0x7F), min = unbcd(r[1] & 0x7F), hour = unbcd(r[2] & 0x3F), day = unbcd(r[3] & 0x3F);
  int mon = unbcd(r[5] & 0x1F), year = unbcd(r[6]) + ((r[5] & 0x80) ? 1900 : 2000);
  if (sec > 59 || min > 59 || hour > 23 || day < 1 || day > 31 || mon < 1 || mon > 12) return false;
  *utc = daysFromCivil(year, mon, day) * 86400 + hour * 3600 + min * 60 + sec;
  return true;
}
// Unix seconds (UTC, 2000..2099) into the clock's 7 bytes
inline void rtcEncode(int64_t utc, uint8_t* r) {
  int64_t days = utc / 86400, rem = utc % 86400;
  // civil_from_days
  int64_t z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
  int64_t doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t y = yoe + era * 400, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
  int d = (int)(doy - (153 * mp + 2) / 5 + 1), m = (int)(mp < 10 ? mp + 3 : mp - 9);
  y += m <= 2;
  int wday = (int)((days % 7 + 11) % 7);   // 1970-01-01 was a Thursday (4)
  r[0] = bcd((uint8_t)(rem % 60));
  r[1] = bcd((uint8_t)(rem / 60 % 60));
  r[2] = bcd((uint8_t)(rem / 3600));
  r[3] = bcd((uint8_t)d);
  r[4] = (uint8_t)wday;
  r[5] = bcd((uint8_t)m);   // the century bit clear: the 2000s
  r[6] = bcd((uint8_t)(y % 100));
}

// ---- (screen 1.4.0) the power button (PEK): its short press, from the chip's IRQ status ----------------------------
// AXP192: IRQ enable 3 = 0x42, status 3 = 0x46: bit 1 short press, bit 0 long press (M5Unified getPekPress: 2 = a
// click). AXP2101: IRQ enable 1 = 0x41, status 1 = 0x49: bit 3 short press, bit 2 long press (getPekPress: val >> 2).
// A status bit is cleared by writing it 1. The long press to power off (6 s) is the chip's own, untouched.
enum Pek : uint8_t { PEK_NONE = 0, PEK_SHORT = 1, PEK_LONG = 2 };
inline uint8_t pekStatusReg(Pmic p) { return p == PMIC_AXP192 ? 0x46 : p == PMIC_AXP2101 ? 0x49 : 0; }
inline uint8_t pekMask(Pmic p) { return p == PMIC_AXP192 ? 0x03 : p == PMIC_AXP2101 ? 0x0C : 0; }
inline size_t pekEnableOps(Pmic p, RegOp* out) {
  if (p == PMIC_AXP192) { out[0] = {0x42, 0x03, 0xFF}; return 1; }
  if (p == PMIC_AXP2101) { out[0] = {0x41, 0x0C, 0xFF}; return 1; }
  return 0;
}
inline Pek pekOf(Pmic p, uint8_t status) {
  uint8_t s = (uint8_t)(status & pekMask(p));
  uint8_t shortBit = p == PMIC_AXP192 ? 0x02 : 0x08;
  if (!s) return PEK_NONE;
  return (s & shortBit) ? PEK_SHORT : PEK_LONG;
}

// ---- the screen (320 x 240) ------------------------------------------------------------------------------------
constexpr int SCREEN_W = 320;
constexpr int SCREEN_H = 240;
// The three touch buttons under the panel: the touch area runs below the display (y 240..279); each a third wide.
constexpr int TOUCH_BTN_Y = 240;
inline int touchButton(int x, int y) {     // 0..2, -1 = not a button
  if (y < TOUCH_BTN_Y || x < 0 || x >= SCREEN_W) return -1;
  return x * 3 / SCREEN_W;
}
// A swipe across the screen: dx at least 60 px and twice as long as dy. +1 = to the next page (finger to the left).
inline int swipe(int x0, int y0, int x1, int y1) {
  int dx = x1 - x0, dy = y1 - y0;
  int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
  if (ax < 60 || ax < 2 * ay) return 0;
  return dx < 0 ? 1 : -1;
}
// (1.16.3) A press on a deck tile goes on only while the finger stays on that tile and does not swipe: slid off, or a
// swipe begun on it, ends the press (a slow swipe from a tile ran its hold - an alarm - or its long press - a timer).
inline bool pressKept(int tileNow, int pressed, int x0, int y0, int x, int y) {
  return pressed >= 0 && tileNow == pressed && !swipe(x0, y0, x, y);
}
inline int nextPage(int page, int step, int pages) {
  if (pages <= 0) return 0;
  int p = (page + step) % pages;
  return p < 0 ? p + pages : p;
}
// Wi-Fi bars from the RSSI: 0..4.
inline int wifiBars(int rssi) {
  if (rssi == 0 || rssi < -90) return 0;
  return rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1;
}

// (PROTOCOL.md 26) The screen's pages, chosen and ordered (the module's setting "screens"), as the Pi's Pirate Audio HAT
// has them: home, deck (all its pages), zigmon (the screens laid out in ZIGMon that show now), audio (only while the
// audio module runs), gateway.
// (screen 1.4.0) battery: the power chip in full (the Battery page)
enum ScrKind : uint8_t { SK_HOME = 0, SK_DECK, SK_ZIGMON, SK_AUDIO, SK_GATEWAY, SK_BATTERY, SK_KINDS };
inline const char* scrKindName(int k) {
  static const char* const N[SK_KINDS] = {"home", "deck", "zigmon", "audio", "gateway", "battery"};
  return k >= 0 && k < SK_KINDS ? N[k] : "";
}
inline int scrKindOf(const char* s, size_t n) {
  for (int k = 0; k < SK_KINDS; k++)
    if (strlen(scrKindName(k)) == n && !strncmp(scrKindName(k), s, n)) return k;
  return -1;
}
struct ScrList {
  uint8_t kind[SK_KINDS];
  uint8_t n;
};
inline ScrList scrDefault() {
  ScrList l;
  const uint8_t k[] = {SK_HOME, SK_DECK, SK_ZIGMON, SK_AUDIO, SK_GATEWAY, SK_BATTERY};
  l.n = sizeof k;
  for (int i = 0; i < l.n; i++) l.kind[i] = k[i];
  return l;
}
// "home,deck,zigmon,audio,gateway,battery": false (and out untouched) for a name not known, one twice, none
inline bool scrParse(const char* s, ScrList* out) {
  ScrList l;
  l.n = 0;
  if (!s) return false;
  const char* p = s;
  while (*p) {
    while (*p == ' ' || *p == ',') p++;
    if (!*p) break;
    const char* e = p;
    while (*e && *e != ',' && *e != ' ') e++;
    int k = scrKindOf(p, (size_t)(e - p));
    if (k < 0 || l.n >= SK_KINDS) return false;
    for (int i = 0; i < l.n; i++)
      if (l.kind[i] == k) return false;
    l.kind[l.n++] = (uint8_t)k;
    p = e;
  }
  if (!l.n) return false;
  *out = l;
  return true;
}
inline void scrText(const ScrList& l, char* out, size_t cap) {
  size_t at = 0;
  if (cap) out[0] = 0;
  for (int i = 0; i < l.n && at + 10 < cap; i++)
    at += (size_t)snprintf(out + at, cap - at, "%s%s", i ? "," : "", scrKindName(l.kind[i]));
}
inline bool scrHas(const ScrList& l, int kind) {
  for (int i = 0; i < l.n; i++)
    if (l.kind[i] == kind) return true;
  return false;
}
struct ScrRef {
  ScrKind kind;
  int index;   // SK_DECK: which deck page; SK_ZIGMON: which of ZIGMon's screens that show now
};
inline int scrKindPages(uint8_t k, bool audio, int deckPages, int zPages) {
  return k == SK_AUDIO ? (audio ? 1 : 0) : k == SK_DECK ? (deckPages > 0 ? deckPages : 0)
         : k == SK_ZIGMON ? (zPages > 0 ? zPages : 0) : 1;
}
// the pages now: at least one (a list of only kinds with nothing to show still shows home)
inline int scrPages(const ScrList& l, bool audio, int deckPages, int zPages) {
  int n = 0;
  for (int i = 0; i < l.n; i++) n += scrKindPages(l.kind[i], audio, deckPages, zPages);
  return n > 0 ? n : 1;
}
inline ScrRef scrPageAt(const ScrList& l, int page, bool audio, int deckPages, int zPages) {
  int n = 0;
  for (int i = 0; i < l.n; i++) n += scrKindPages(l.kind[i], audio, deckPages, zPages);
  if (n <= 0) return ScrRef{SK_HOME, 0};
  page = ((page % n) + n) % n;
  for (int i = 0; i < l.n; i++) {
    int c = scrKindPages(l.kind[i], audio, deckPages, zPages);
    if (page < c) return ScrRef{(ScrKind)l.kind[i], (l.kind[i] == SK_DECK || l.kind[i] == SK_ZIGMON) ? page : 0};
    page -= c;
  }
  return ScrRef{SK_HOME, 0};
}
// the page a kind starts at (-1: not in the list, or nothing of it shows now) - where the home button goes
inline int scrFirstOf(const ScrList& l, int kind, bool audio, int deckPages, int zPages) {
  int at = 0;
  for (int i = 0; i < l.n; i++) {
    int c = scrKindPages(l.kind[i], audio, deckPages, zPages);
    if (l.kind[i] == kind) return c ? at : -1;
    at += c;
  }
  return -1;
}

// A rectangle.
struct Rect {
  int16_t x, y, w, h;
};
inline bool inside(const Rect& r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

// The deck's grid: cols x rows tiles in the area under the status bar (y 28..236), a gap between them.
constexpr int DECK_TOP = 28;
constexpr int DECK_BOTTOM = 236;
constexpr int DECK_GAP = 6;
inline Rect tileRect(int cols, int rows, int index) {
  if (cols < 1) cols = 1;
  if (rows < 1) rows = 1;
  int c = index % cols, r = index / cols;
  int w = (SCREEN_W - DECK_GAP * (cols + 1)) / cols;
  int h = (DECK_BOTTOM - DECK_TOP - DECK_GAP * (rows - 1)) / rows;
  return Rect{(int16_t)(DECK_GAP + c * (w + DECK_GAP)), (int16_t)(DECK_TOP + r * (h + DECK_GAP)), (int16_t)w, (int16_t)h};
}
inline int tileAt(int cols, int rows, int x, int y) {
  for (int i = 0; i < cols * rows; i++)
    if (inside(tileRect(cols, rows, i), x, y)) return i;
  return -1;
}

// ---- the deck's pages (PROTOCOL.md 25) -------------------------------------------------------------------------
constexpr int DECK_MAX_PAGES = 8;
constexpr int DECK_MAX_TILES = 12;      // a page: 1x1 .. 4x3
constexpr size_t DECK_ID = 48;          // a tile's id: ZIGMon's item id, [A-Za-z0-9:._-]
constexpr size_t DECK_LABEL = 24;
constexpr size_t DECK_ICON = 16;
constexpr size_t DECK_VALUE = 16;

enum TileState : uint8_t { T_UNKNOWN = 0, T_OFF = 1, T_ON = 2, T_ALERT = 3, T_BUSY = 4 };
inline const char* tileStateName(TileState s) {
  return s == T_OFF ? "off" : s == T_ON ? "on" : s == T_ALERT ? "alert" : s == T_BUSY ? "busy" : "unknown";
}
inline TileState tileStateOf(const char* s) {
  if (!s) return T_UNKNOWN;
  if (strcmp(s, "off") == 0) return T_OFF;
  if (strcmp(s, "on") == 0) return T_ON;
  if (strcmp(s, "alert") == 0) return T_ALERT;
  if (strcmp(s, "busy") == 0) return T_BUSY;
  return T_UNKNOWN;
}

struct Tile {
  char id[DECK_ID];
  char label[DECK_LABEL];
  char icon[DECK_ICON];
  char value[DECK_VALUE];   // a reading ("21.5 °C"), "" = none
  uint8_t state;            // TileState
  bool hold;                // a press must be held 0.7 s (alarms, sirens)
  // (1.16.3) a long press (held 0.7 s) is a second action - ZIGMon's timer ("long press: on for N min"); a short
  // press still does what it always did. Not with hold (that one asks every press to be held).
  bool longPress;
  bool ro;                  // (1.15.3) shows only (a reading, a status): nothing to run, the cursor passes it by
  // (1.15.4) the id "-": an empty slot that keeps the grid's positions - nothing drawn, never selected or pressed
  bool gap;
  // (1.15.4) the tile's look: the Stream Deck plugin's looks by name (TileStyle) and its colour ("#rrggbb")
  uint8_t style;
  bool haveAccent;
  uint32_t accent;          // 0xRRGGBB
};
struct Page {
  char name[DECK_LABEL];
  uint8_t cols, rows;
  uint8_t n;
  Tile tiles[DECK_MAX_TILES];
};
struct Deck {
  uint8_t nPages;
  uint32_t rev;             // ZIGMon's revision of the layout
  Page pages[DECK_MAX_PAGES];
};

// (1.15.4) a tile's look: the Stream Deck plugin's looks, the same names as the Pi display's widgets (PROTOCOL.md 26);
// one not known is classic (today's tile)
enum TileStyle : uint8_t { TS_CLASSIC = 0, TS_MINIMAL, TS_FILL, TS_NEON, TS_SPLIT, TS_GLASS, TS_LABEL, TS_DOT, TS_LIGHT,
                           TS_CONTRAST, TS_STYLES };
inline const char* tileStyleName(int s) {
  static const char* const N[TS_STYLES] = {"classic", "minimal", "fill", "neon", "split", "glass", "label", "dot", "light",
                                           "contrast"};
  return s >= 0 && s < TS_STYLES ? N[s] : N[0];
}
inline uint8_t tileStyleOf(const char* s) {
  if (s)
    for (int i = 0; i < TS_STYLES; i++)
      if (strcmp(s, tileStyleName(i)) == 0) return (uint8_t)i;
  return TS_CLASSIC;
}
// "#rrggbb" into 0xRRGGBB; anything else false (the tile keeps its state's colours)
inline bool tileAccentOf(const char* s, uint32_t* out) {
  if (!s || strlen(s) != 7 || s[0] != '#') return false;
  uint32_t v = 0;
  for (int i = 1; i < 7; i++) {
    char c = s[i];
    int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (d < 0) return false;
    v = v << 4 | (uint32_t)d;
  }
  *out = v;
  return true;
}
// (1.15.4) the empty slot's id
inline bool isGapId(const char* s) { return s && s[0] == '-' && s[1] == 0; }
// a tile a press may run: not an empty slot, not "shows only"
inline bool tileRuns(const Tile& t) { return !t.gap && !t.ro; }

// (1.15.4) a tile's colours in its look (0xRRGGBB; NONE: not drawn), for the Core2's screen: the state still reads
// (lit tiles in their colour, an alert red), the accent replaces the look's colour, "shows only" is quieter
constexpr uint32_t LOOK_NONE = 0xFFFFFFFFu;
struct TileLook {
  uint32_t bg, border, fg, dim, bar, band, dot;
  bool bigLabel;   // "label": the name large, no icon
};
inline uint32_t mix24(uint32_t a, uint32_t b, int t) {   // t 0..255 of b over a
  uint32_t o = 0;
  for (int sh = 16; sh >= 0; sh -= 8) {
    int x = (int)((a >> sh) & 0xFF), y = (int)((b >> sh) & 0xFF);
    o |= (uint32_t)(x + (y - x) * t / 255) << sh;
  }
  return o;
}
inline TileLook tileLook(const Tile& t) {
  const uint32_t BG = 0x0D1117, PANEL = 0x161B22, PANEL2 = 0x1B212B, LINE = 0x262C37, LINE2 = 0x33405A, TEXT = 0xE6E9EF,
                 DIM = 0x8B94A3, OK = 0x3FB950, CRIT = 0xF85149, INFO = 0x58A6FF, WHITE = 0xFFFFFF, NEAR = 0x05070A,
                 PAPER = 0xE9EDF2, INK = 0x14181F, INK_DIM = 0x5B6370, PAPER_LINE = 0xC9D0DA;
  bool lit = t.state == T_ON || t.state == T_ALERT || t.state == T_BUSY;
  uint32_t sc = t.state == T_ON ? OK : t.state == T_ALERT ? CRIT : t.state == T_BUSY ? INFO : LINE2;
  uint32_t acc = t.state == T_ALERT ? CRIT : t.haveAccent ? (t.accent & 0xFFFFFF) : lit ? sc : INFO;
  TileLook k = {PANEL, t.state == T_ON ? OK : LINE, TEXT, DIM, sc, LOOK_NONE, LOOK_NONE, false};
  switch (t.style) {
    case TS_MINIMAL: k.bg = BG; k.border = lit ? acc : BG; k.bar = LOOK_NONE; k.dot = lit ? acc : LINE2; break;
    case TS_FILL: k.bg = lit ? mix24(PANEL, acc, 200) : PANEL2; k.border = k.bg; k.fg = WHITE; k.dim = mix24(WHITE, acc, 60);
                  k.bar = LOOK_NONE; break;
    case TS_NEON: k.bg = NEAR; k.border = lit ? acc : mix24(NEAR, acc, 90); k.bar = k.border; k.dim = mix24(DIM, acc, 80); break;
    case TS_SPLIT: k.band = lit ? mix24(PANEL, acc, 190) : LINE; k.bar = LOOK_NONE; k.border = LINE; break;
    case TS_GLASS: k.bg = mix24(PANEL2, acc, lit ? 40 : 10); k.border = mix24(LINE2, WHITE, 70); k.bar = lit ? acc : LOOK_NONE; break;
    case TS_LABEL: k.bigLabel = true; k.bar = lit ? acc : LOOK_NONE; k.border = lit ? acc : LINE; break;
    case TS_DOT: k.dot = lit ? acc : LINE2; k.bar = LOOK_NONE; k.border = LINE; break;
    case TS_LIGHT: k.bg = PAPER; k.border = lit ? acc : PAPER_LINE; k.fg = INK; k.dim = INK_DIM; k.bar = lit ? acc : PAPER_LINE; break;
    case TS_CONTRAST: k.bg = 0x000000; k.border = WHITE; k.fg = WHITE; k.dim = WHITE; k.bar = lit ? WHITE : LOOK_NONE; break;
    default:   // classic: today's tile, its bar in the accent when one is given
      if (t.haveAccent) { k.bar = lit ? acc : mix24(PANEL, acc, 120); if (t.state == T_ON) k.border = acc; }
      break;
  }
  if (t.ro) { k.bg = mix24(k.bg, BG, 110); k.fg = mix24(k.fg, k.bg, 60); }   // shows only: quieter
  return k;
}

inline bool validTileId(const char* s) {
  size_t n = s ? strlen(s) : 0;
  if (n < 1 || n >= DECK_ID) return false;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ':' || c == '.' ||
          c == '_' || c == '-'))
      return false;
  }
  return true;
}
// Printable text only, cut to the field (UTF-8 kept whole: a cut never splits a character).
inline void copyText(char* dst, size_t cap, const char* src) {
  size_t o = 0;
  if (src)
    for (size_t i = 0; src[i] && o + 1 < cap; i++) {
      unsigned char c = (unsigned char)src[i];
      if (c < 0x20 || c == 0x7F) continue;
      if (c >= 0x80) {   // a UTF-8 sequence: all of it or none
        size_t len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (o + len >= cap) break;
        for (size_t k = 0; k < len && src[i + k]; k++) dst[o++] = src[i + k];
        i += len - 1;
        continue;
      }
      dst[o++] = (char)c;
    }
  dst[o] = 0;
}
inline bool validGrid(int cols, int rows) { return cols >= 1 && cols <= 4 && rows >= 1 && rows <= 3; }

// ---- (1.14.0) hold-to-act buttons: deck hold tiles and the Audio page's siren ------------------------------------
constexpr uint32_t HOLD_MS = 700;        // a hold tile or the siren acts after this long under the finger
enum HoldEvent : uint8_t { H_NONE = 0, H_START, H_STOP };
// One press at a time: begin() on the touch-down inside the button, update() while it stays down (inside: still on
// it), end() on the lift. START once the hold reaches HOLD_MS (and only when allowed); STOP on the lift or when the
// finger slides off, only after a START. pct() is the ring around the button (0..100).
struct HoldButton {
  bool down = false, started = false;
  uint32_t at = 0;
  void begin(uint32_t now) { down = true; started = false; at = now; }
  int pct(uint32_t now) const {
    if (!down) return 0;
    uint32_t d = now - at;
    return d >= HOLD_MS ? 100 : (int)(d * 100 / HOLD_MS);
  }
  HoldEvent update(uint32_t now, bool inside, bool allowed) {
    if (!down) return H_NONE;
    if (!inside) return end();
    if (!started && allowed && now - at >= HOLD_MS) { started = true; return H_START; }
    return H_NONE;
  }
  HoldEvent end() {
    bool was = down && started;
    down = false;
    started = false;
    return was ? H_STOP : H_NONE;
  }
};
// The screen's own sounds (the touch buzz, the siren button) stay quiet while silent mode is on.
inline bool screenSoundAllowed(bool silent) { return !silent; }

// ---- (1.14.0) the built-in microphone (an SPM1423 PDM microphone: CLK GPIO 0 shared with the speaker's WS, DATA 34) --
constexpr int MIC_PDM_CLK = 0;
constexpr int MIC_PDM_DATA = 34;
constexpr int MIC_GAIN = 16;             // M5Unified's magnification for this microphone
// Record from the built-in microphone or from the Bluetooth link (a TV or a phone sends its sound).
enum RecordFrom : uint8_t { REC_BUILTIN = 0, REC_BLUETOOTH = 1 };
inline const char* recordFromName(RecordFrom r) { return r == REC_BLUETOOTH ? "bluetooth" : "builtin"; }
inline int recordFromOf(const char* s) {
  if (!s) return -1;
  return !strcmp(s, "builtin") ? REC_BUILTIN : !strcmp(s, "bluetooth") ? REC_BLUETOOTH : -1;
}
// nullptr when a recording may start, else why. The built-in microphone records in any role but off; the Bluetooth
// link needs the headphones role and Bluetooth running.
inline const char* recordProblem(RecordFrom from, bool roleOff, bool roleListens, bool btOk) {
  if (from == REC_BUILTIN) return roleOff ? "the role is off: set it to speaker or headphones" : nullptr;
  if (!roleListens) return "the role does not listen: set it to headphones (a TV sends its sound here)";
  if (!btOk) return "Bluetooth is not running";
  return nullptr;
}
// (audio 1.4.0) The Audio page's one choice on a Core2, over the settings it stands for (role, output, record_from):
//   builtin    the built-in speaker plays, the built-in microphone records          (no Bluetooth)
//   bluetooth  a paired Bluetooth speaker plays, the built-in microphone records    (Bluetooth)
//   tv         headphones: a TV or a phone sends its sound here, recorded from it   (Bluetooth)
//   off        nothing plays or records
struct AudioMode {
  const char* role;
  const char* output;
  const char* recordFrom;
};
inline const char* audioModeOf(const char* role, bool outBuiltin, bool inBuiltin) {
  (void)inBuiltin;
  if (!role || !strcmp(role, "off")) return "off";
  if (!strcmp(role, "headphones")) return "tv";
  return outBuiltin ? "builtin" : "bluetooth";
}
// false for a name that is none of them
inline bool audioModeSettings(const char* mode, AudioMode* m) {
  if (!mode) return false;
  if (!strcmp(mode, "builtin")) *m = {"speaker", "builtin", "builtin"};
  else if (!strcmp(mode, "bluetooth")) *m = {"speaker", "bluetooth", "builtin"};
  else if (!strcmp(mode, "tv")) *m = {"headphones", "builtin", "bluetooth"};
  else if (!strcmp(mode, "off")) *m = {"off", "builtin", "builtin"};
  else return false;
  return true;
}
inline bool audioModeBt(const char* mode) { return mode && (!strcmp(mode, "bluetooth") || !strcmp(mode, "tv")); }

// The PDM samples to 16-bit PCM for ZIGMon: the DC taken off (a one-pole high-pass at ~2.5 Hz at 16 kHz), then
// MIC_GAIN, clipped.
struct MicFilter {
  int32_t dc = 0;   // the running mean, Q16
  int16_t step(int16_t x) {
    dc += (int32_t)((((int64_t)x * 65536) - dc) >> 10);   // in 64 bits (x at one end, the mean at the other overflowed); /1024
    int32_t v = ((int32_t)x - (dc >> 16)) * MIC_GAIN;
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
  }
};

// ---- (screen 1.5.0) power while the display is dark ------------------------------------------------------------
// The prebuilt core has no CONFIG_PM_ENABLE (no esp_pm dynamic scaling, no automatic light sleep), so the CPU clock is
// set by hand: 80 MHz while the display is dark, "Save power while dark" is on and nothing needs speed (a sound or a
// recording runs, a firmware update is received); else 240. At 80 MHz the APB stays 80 MHz: Wi-Fi, I2S, SPI and the
// UART keep their clocks; HTTPS, the long poll and the touch / power key wake keep running.
constexpr uint32_t CPU_FAST = 240, CPU_SAVE = 80;
inline uint32_t cpuMhzFor(bool dark, bool saveOn, int boosts, bool updating) {
  return dark && saveOn && boosts <= 0 && !updating ? CPU_SAVE : CPU_FAST;
}

}  // namespace core2
}  // namespace gw
