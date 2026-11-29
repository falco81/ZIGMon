// ZIGMon ESP32 Gateway - the GPIO module's logic (firmware 1.3, mod_gpio.cpp). Portable, unit-tested
// in esp32/tests/test_generic.cpp: the items and their checks, input debounce, the press types of a
// button (single / double / long), the pulse counter (total and rate), PWM duty and the ADC scale.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace gpio {

// ---- the items ---------------------------------------------------------------------------------------
enum Kind : uint8_t { K_OUTPUT = 0, K_INPUT, K_BUTTON, K_PWM, K_ADC, K_COUNTER, N_KINDS };
enum Pull : uint8_t { P_NONE = 0, P_UP, P_DOWN };
enum PowerOn : uint8_t { PO_OFF = 0, PO_ON, PO_LAST };
enum PwmAs : uint8_t { PW_LIGHT = 0, PW_FAN };
enum Edge : uint8_t { E_FALLING = 0, E_RISING };

const char* kindName(uint8_t k);        // "output" | "input" | "button" | "pwm" | "adc" | "counter"
int parseKind(const char* s);
const char* pullName(uint8_t p);        // "none" | "up" | "down"
int parsePull(const char* s);
const char* powerOnName(uint8_t p);     // "off" | "on" | "last"
int parsePowerOn(const char* s);
const char* pwmAsName(uint8_t p);       // "light" | "fan"
int parsePwmAs(const char* s);
const char* edgeName(uint8_t e);        // "falling" | "rising"
int parseEdge(const char* s);

static const size_t ID_LEN = 17;        // [a-z0-9_], at most 16
static const size_t NAME_LEN = 33;
static const size_t UNIT_LEN = 9;
static const size_t CLASS_LEN = 13;

struct Item {
  char id[ID_LEN];
  char name[NAME_LEN];
  uint8_t kind;
  int8_t pin;
  bool activeLow;        // output, pwm: the load is on when the pin is LOW
  uint8_t powerOn;       // output: PowerOn
  uint32_t pulseMs;      // output: 0, or on for this long then off (inching); 50 ms - 1 h
  uint8_t pull;          // input, button, counter
  uint16_t debounceMs;   // input, button: 0-1000 (default 30); counter: the shortest gap between pulses (default 20)
  bool invert;           // input, button: true when the contact is closed (pulled low = true with pull-up and invert)
  char devClass[CLASS_LEN];   // input: "door", "window", "motion", "moisture", "" ...
  uint16_t longMs;       // button: held this long = a long press (default 800)
  uint16_t doubleMs;     // button: a second press within this = double (default 350; 0 = no double, faster single)
  uint8_t pwmAs;         // pwm: PwmAs
  uint32_t freqHz;       // pwm: 100-40000 (default 1000; a 4-pin fan wants 25000)
  uint8_t minPct;        // pwm: the lowest duty when on (a fan that stalls below it), 0-100
  float scale, offset;   // adc: value = mV * scale + offset; counter: the total's offset in units
  char unit[UNIT_LEN];   // adc, counter (the total's unit: kWh, m³)
  uint8_t decimals;      // adc, counter: 0-4
  uint16_t intervalS;    // adc: how often it is read (1-3600, default 10); counter: the rate window (default 60)
  float perUnit;         // counter: impulses per unit (1000 imp/kWh = 1000)
  char rateUnit[UNIT_LEN];    // counter: the rate's unit ("W", "l/min", "m³/h")
  float rateScale;       // counter: the rate in units per hour times this (kWh/h x 1000 = W; m³/h x 16.67 = l/min)
  uint8_t edge;          // counter: Edge
};

void defaults(Item* it, uint8_t kind);
// nullptr when the item is consistent by itself (ranges, the id, the name; not the pin's rules), else why.
const char* check(const Item& it);
bool idOk(const char* id);
// An id from a name: lower case, [a-z0-9_], at most 16 ("Front door" -> "front_door").
void makeId(const char* name, char out[ID_LEN]);

// The NVS record of an item (versioned, fixed size). Returns the bytes written / false when bad.
static const size_t REC_BYTES = 128;
size_t encode(const Item& it, uint8_t* out, size_t cap);
bool decode(const uint8_t* in, size_t n, Item* it);

// ---- pins --------------------------------------------------------------------------------------------
// target: led::Target (0 ESP32, 1 S3, 2 C3). The ADC1 channels (ADC2 is unusable while Wi-Fi runs).
bool adcPin(int pin, uint8_t target);
const char* adcPins(uint8_t target);    // "GPIO 1-10" for the help text

// ---- debounce ------------------------------------------------------------------------------------------
// A raw level becomes the stable level once it has stayed for debounceMs.
class Debounce {
 public:
  void reset(bool level, uint32_t nowMs) { stable_ = raw_ = level; since_ = nowMs; }
  // True when the stable level changed with this sample.
  bool sample(bool raw, uint32_t nowMs, uint16_t debounceMs);
  bool level() const { return stable_; }

 private:
  bool stable_ = false, raw_ = false;
  uint32_t since_ = 0;
};

// ---- press types --------------------------------------------------------------------------------------
enum Press : uint8_t { PR_NONE = 0, PR_SINGLE, PR_DOUBLE, PR_LONG };
const char* pressName(uint8_t p);   // "", "single", "double", "long"

// Fed the debounced "pressed" level; says a press type once it is known:
//   long   held for longMs (said while still held, once);
//   double released, pressed again within doubleMs of the release, released;
//   single released and not pressed again within doubleMs (at once when doubleMs is 0).
class PressDetector {
 public:
  void reset() { st_ = IDLE; }
  uint8_t update(bool pressed, uint32_t nowMs, uint16_t longMs, uint16_t doubleMs);

 private:
  enum St : uint8_t { IDLE, DOWN1, UP1, DOWN2, LONGHELD };
  uint8_t st_ = IDLE;
  uint32_t t_ = 0;
};

// ---- the pulse counter ------------------------------------------------------------------------------------
// The total in units (pulses / perUnit + offset) and the rate over a sliding window, measured from
// pulse to pulse (exact for a steady flow however slow); it falls once the pulses stop coming.
class PulseRate {
 public:
  static const size_t SLOTS = 12;
  void reset(uint32_t nowMs);
  // The pulse count as it is now (monotonic) and when the last pulse came, at nowMs.
  void sample(uint32_t pulses, uint32_t lastPulseMs, uint32_t nowMs, uint32_t windowMs);
  // Units per hour; 0 until two pulses were seen in the window.
  float perHour(float perUnit, uint32_t nowMs) const;

 private:
  uint32_t at_[SLOTS] = {0}, n_[SLOTS] = {0}, pulseAt_[SLOTS] = {0};
  size_t head_ = 0, count_ = 0;
};
float total(uint32_t pulses, float perUnit, float offset);

// ---- PWM and the ADC ----------------------------------------------------------------------------------------
// The duty (0..maxDuty) for a brightness in %, with the item's minimum when on and active low inverted.
uint32_t pwmDuty(uint8_t pct, uint8_t minPct, bool activeLow, uint32_t maxDuty);
float adcValue(uint32_t mV, float scale, float offset);
// The value rounded to decimals (what the STATE shows).
float roundTo(float v, uint8_t decimals);

}  // namespace gpio
}  // namespace gw
