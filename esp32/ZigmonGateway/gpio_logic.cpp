// ZIGMon ESP32 Gateway - the GPIO module's logic (see gpio_logic.h). Portable.
#include "gpio_logic.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace gw {
namespace gpio {

namespace {
const char* const kKinds[N_KINDS] = {"output", "input", "button", "pwm", "adc", "counter"};
const char* const kPulls[3] = {"none", "up", "down"};
const char* const kPowerOn[3] = {"off", "on", "last"};
const char* const kPwmAs[2] = {"light", "fan"};
const char* const kEdges[2] = {"falling", "rising"};

int find(const char* const* names, int n, const char* s) {
  for (int i = 0; s && i < n; i++)
    if (strcmp(names[i], s) == 0) return i;
  return -1;
}

bool cleanText(const char* s, size_t maxBytes, bool allowEmpty) {
  size_t n = s ? strlen(s) : 0;
  if ((!n && !allowEmpty) || n > maxBytes) return false;
  for (size_t i = 0; i < n; i++)
    if ((unsigned char)s[i] < 0x20 || s[i] == 0x7F) return false;
  return true;
}
}  // namespace

const char* kindName(uint8_t k) { return k < N_KINDS ? kKinds[k] : "output"; }
int parseKind(const char* s) { return find(kKinds, N_KINDS, s); }
const char* pullName(uint8_t p) { return p < 3 ? kPulls[p] : "none"; }
int parsePull(const char* s) { return find(kPulls, 3, s); }
const char* powerOnName(uint8_t p) { return p < 3 ? kPowerOn[p] : "off"; }
int parsePowerOn(const char* s) { return find(kPowerOn, 3, s); }
const char* pwmAsName(uint8_t p) { return p < 2 ? kPwmAs[p] : "light"; }
int parsePwmAs(const char* s) { return find(kPwmAs, 2, s); }
const char* edgeName(uint8_t e) { return e < 2 ? kEdges[e] : "falling"; }
int parseEdge(const char* s) { return find(kEdges, 2, s); }

void defaults(Item* it, uint8_t kind) {
  memset(it, 0, sizeof *it);
  it->kind = kind < N_KINDS ? kind : (uint8_t)K_OUTPUT;
  it->pin = -1;
  it->powerOn = PO_OFF;
  it->pull = (kind == K_INPUT || kind == K_BUTTON || kind == K_COUNTER) ? P_UP : P_NONE;
  it->debounceMs = kind == K_COUNTER ? 20 : 30;
  it->invert = kind == K_BUTTON;    // a button to GND with the pull-up: pressed = LOW
  it->longMs = 800;
  it->doubleMs = 350;
  it->pwmAs = PW_LIGHT;
  it->freqHz = 1000;
  it->scale = 1.0f;
  it->offset = 0.0f;
  it->decimals = kind == K_ADC ? 0 : 3;
  it->intervalS = kind == K_COUNTER ? 60 : 10;
  it->perUnit = 1000.0f;
  it->rateScale = 1.0f;
  it->edge = E_FALLING;
  if (kind == K_ADC) strcpy(it->unit, "mV");
  if (kind == K_COUNTER) {
    strcpy(it->unit, "kWh");
    strcpy(it->rateUnit, "W");
    it->rateScale = 1000.0f;
  }
}

bool idOk(const char* id) {
  size_t n = id ? strlen(id) : 0;
  if (n < 1 || n >= ID_LEN) return false;
  for (size_t i = 0; i < n; i++) {
    char c = id[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  }
  return true;
}

void makeId(const char* name, char out[ID_LEN]) {
  size_t k = 0;
  bool us = false;
  for (const char* p = name; p && *p && k < ID_LEN - 1; p++) {
    char c = *p;
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      out[k++] = c;
      us = false;
    } else if (k && !us) {
      out[k++] = '_';
      us = true;
    }
  }
  while (k && out[k - 1] == '_') k--;
  out[k] = 0;
  if (!k) strcpy(out, "gpio");
}

const char* check(const Item& it) {
  if (!idOk(it.id)) return "id: a-z, 0-9 and _, at most 16";
  if (!cleanText(it.name, NAME_LEN - 1, false)) return "name: 1-32 characters";
  if (it.kind >= N_KINDS) return "kind: output, input, button, pwm, adc or counter";
  if (it.pin < 0 || it.pin > 48) return "pin: a GPIO 0-48";
  if (it.pull > P_DOWN) return "pull: none, up or down";
  switch (it.kind) {
    case K_OUTPUT:
      if (it.powerOn > PO_LAST) return "power_on: off, on or last";
      if (it.pulseMs && (it.pulseMs < 50 || it.pulseMs > 3600000UL)) return "pulse_ms: 0 (none) or 50 to 3600000";
      break;
    case K_INPUT:
    case K_BUTTON:
      if (it.debounceMs > 1000) return "debounce_ms: 0 to 1000";
      if (it.kind == K_BUTTON && (it.longMs < 300 || it.longMs > 10000)) return "long_ms: 300 to 10000";
      if (it.kind == K_BUTTON && it.doubleMs > 1500) return "double_ms: 0 (no double press) to 1500";
      if (!cleanText(it.devClass, CLASS_LEN - 1, true)) return "device_class: at most 12 characters";
      break;
    case K_PWM:
      if (it.pwmAs > PW_FAN) return "pwm_as: light or fan";
      if (it.freqHz < 100 || it.freqHz > 40000) return "freq_hz: 100 to 40000";
      if (it.minPct > 100) return "min_pct: 0 to 100";
      break;
    case K_ADC:
      if (!isfinite(it.scale) || !isfinite(it.offset) || it.scale == 0) return "scale: a number other than 0";
      if (it.decimals > 4) return "decimals: 0 to 4";
      if (it.intervalS < 1 || it.intervalS > 3600) return "interval_s: 1 to 3600";
      if (!cleanText(it.unit, UNIT_LEN - 1, true)) return "unit: at most 8 characters";
      break;
    case K_COUNTER:
      if (!isfinite(it.perUnit) || it.perUnit <= 0 || it.perUnit > 1e6f) return "per_unit: impulses per unit, above 0";
      if (!isfinite(it.offset)) return "offset: a number";
      if (!isfinite(it.rateScale) || it.rateScale <= 0) return "rate_scale: above 0";
      if (it.debounceMs > 1000) return "debounce_ms: 0 to 1000";
      if (it.intervalS < 10 || it.intervalS > 3600) return "interval_s: the rate's window, 10 to 3600";
      if (it.decimals > 4) return "decimals: 0 to 4";
      if (it.edge > E_RISING) return "edge: falling or rising";
      if (!cleanText(it.unit, UNIT_LEN - 1, true) || !cleanText(it.rateUnit, UNIT_LEN - 1, true))
        return "unit: at most 8 characters";
      break;
  }
  return nullptr;
}

size_t encode(const Item& it, uint8_t* out, size_t cap) {
  if (cap < sizeof(Item) + 2) return 0;
  out[0] = 1;   // the record's version
  out[1] = (uint8_t)sizeof(Item);
  memcpy(out + 2, &it, sizeof(Item));
  return sizeof(Item) + 2;
}

bool decode(const uint8_t* in, size_t n, Item* it) {
  if (n != sizeof(Item) + 2 || in[0] != 1 || in[1] != (uint8_t)sizeof(Item)) return false;
  memcpy(it, in + 2, sizeof(Item));
  it->id[ID_LEN - 1] = it->name[NAME_LEN - 1] = it->unit[UNIT_LEN - 1] = it->rateUnit[UNIT_LEN - 1] = 0;
  it->devClass[CLASS_LEN - 1] = 0;
  return check(*it) == nullptr;
}

bool adcPin(int pin, uint8_t target) {
  switch (target) {
    case 1: return pin >= 1 && pin <= 10;     // ESP32-S3: ADC1_CH0-9
    case 0: return pin >= 32 && pin <= 39;    // ESP32: ADC1_CH0-7
    case 2: return pin >= 0 && pin <= 4;      // ESP32-C3: ADC1_CH0-4
    case 4: return pin >= 1 && pin <= 6;      // (1.7.0) ESP32-C5: ADC1_CH0-5
    default: return pin >= 0;
  }
}

const char* adcPins(uint8_t target) {
  switch (target) {
    case 1: return "GPIO 1-10 (ADC1)";
    case 0: return "GPIO 32-39 (ADC1)";
    case 2: return "GPIO 0-4 (ADC1)";
    case 4: return "GPIO 1-6 (ADC1)";
    default: return "an ADC1 pin";
  }
}

bool Debounce::sample(bool raw, uint32_t nowMs, uint16_t debounceMs) {
  if (raw != raw_) {
    raw_ = raw;
    since_ = nowMs;
  }
  if (raw_ != stable_ && nowMs - since_ >= debounceMs) {
    stable_ = raw_;
    return true;
  }
  return false;
}

const char* pressName(uint8_t p) {
  switch (p) {
    case PR_SINGLE: return "single";
    case PR_DOUBLE: return "double";
    case PR_LONG: return "long";
    default: return "";
  }
}

uint8_t PressDetector::update(bool pressed, uint32_t nowMs, uint16_t longMs, uint16_t doubleMs) {
  switch (st_) {
    case IDLE:
      if (pressed) { st_ = DOWN1; t_ = nowMs; }
      return PR_NONE;
    case DOWN1:
      if (!pressed) {
        if (!doubleMs) { st_ = IDLE; return PR_SINGLE; }
        st_ = UP1;
        t_ = nowMs;
        return PR_NONE;
      }
      if (nowMs - t_ >= longMs) { st_ = LONGHELD; return PR_LONG; }
      return PR_NONE;
    case UP1:
      if (pressed) { st_ = DOWN2; t_ = nowMs; return PR_NONE; }
      if (nowMs - t_ >= doubleMs) { st_ = IDLE; return PR_SINGLE; }
      return PR_NONE;
    case DOWN2:
      if (!pressed) { st_ = IDLE; return PR_DOUBLE; }
      if (nowMs - t_ >= longMs) { st_ = LONGHELD; return PR_LONG; }   // the second press held: long
      return PR_NONE;
    case LONGHELD:
      if (!pressed) st_ = IDLE;
      return PR_NONE;
  }
  st_ = IDLE;
  return PR_NONE;
}

void PulseRate::reset(uint32_t nowMs) {
  head_ = count_ = 0;
  (void)nowMs;
}

void PulseRate::sample(uint32_t pulses, uint32_t lastPulseMs, uint32_t nowMs, uint32_t windowMs) {
  // one slot per window / SLOTS: the oldest slot is about one window back
  uint32_t step = windowMs / SLOTS;
  if (step < 100) step = 100;
  size_t newest = (head_ + SLOTS - 1) % SLOTS;
  if (count_ && nowMs - at_[newest] < step) {
    n_[newest] = pulses;   // the newest slot follows the count
    pulseAt_[newest] = lastPulseMs;
    return;
  }
  at_[head_] = nowMs;
  n_[head_] = pulses;
  pulseAt_[head_] = lastPulseMs;
  head_ = (head_ + 1) % SLOTS;
  if (count_ < SLOTS) count_++;
}

float PulseRate::perHour(float perUnit, uint32_t nowMs) const {
  if (count_ < 1 || !(perUnit > 0)) return 0;
  size_t newest = (head_ + SLOTS - 1) % SLOTS;
  // the oldest slot that still has a pulse before the newest one (a pulse-to-pulse span)
  for (size_t k = count_; k >= 2; k--) {
    size_t oldest = (head_ + SLOTS - k) % SLOTS;
    uint32_t dn = n_[newest] - n_[oldest];
    uint32_t dt = pulseAt_[newest] - pulseAt_[oldest];
    if (!dn || !dt || n_[oldest] == 0) continue;
    double perMs = (double)dn / (double)dt;
    // no pulse since longer than the pulses came: the flow fell - at most one pulse in that time
    uint32_t quiet = nowMs - pulseAt_[newest];
    if (quiet > (uint32_t)(1.0 / perMs)) perMs = 1.0 / (double)quiet;
    return (float)(perMs * 3600000.0 / (double)perUnit);
  }
  return 0;
}

float total(uint32_t pulses, float perUnit, float offset) {
  return perUnit > 0 ? (float)((double)pulses / (double)perUnit + (double)offset) : offset;
}

uint32_t pwmDuty(uint8_t pct, uint8_t minPct, bool activeLow, uint32_t maxDuty) {
  if (pct > 100) pct = 100;
  uint32_t d = 0;
  if (pct) {
    uint32_t p = pct;
    if (minPct && p < minPct) p = minPct;
    d = (uint32_t)(((uint64_t)p * maxDuty + 50) / 100);
  }
  return activeLow ? maxDuty - d : d;
}

float adcValue(uint32_t mV, float scale, float offset) { return (float)mV * scale + offset; }

float roundTo(float v, uint8_t decimals) {
  if (!isfinite(v)) return v;
  double m = pow(10.0, decimals > 6 ? 6 : decimals);
  return (float)(round((double)v * m) / m);
}

}  // namespace gpio
}  // namespace gw
