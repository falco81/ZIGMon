// ZIGMon ESP32 Gateway - the logic of the ir and rf433 modules (firmware 1.1.0), without hardware or
// libraries: the climate state machine and its NVS record (PROTOCOL.md 11.2), the settings checks,
// the binary_sensor hold, matching a received 433 MHz code to a button, an on/off pair or a
// sensor, the repeat filter, and the text lines of the /config lists. Portable, unit-tested
// (esp32/tests/test_irrf.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "irrf_codes.h"

namespace gw {
namespace irrf {

// ---- climate (PROTOCOL.md 11.2) -------------------------------------------------------------------
// IR is one-way: the gateway keeps what it last sent as the unit's state (in NVS, so a reboot
// keeps it). `mode` is the mode the unit runs in when it is on; the entity's value and its mode
// attr are "off" while power is off. Setting the mode to "off" switches it off; any other mode,
// or the "on" action, switches it on.
namespace climate {

enum Mode : uint8_t { M_OFF = 0, M_COOL, M_HEAT, M_DRY, M_FAN, M_AUTO };
static const int N_MODES = 6;
enum Fan : uint8_t { F_AUTO = 0, F_LOW, F_MEDIUM, F_HIGH };
static const int N_FANS = 4;
enum Swing : uint8_t { S_OFF = 0, S_ON };
static const int N_SWINGS = 2;

const char* modeName(int m);      // "off" "cool" "heat" "dry" "fan" "auto"
int parseMode(const char* s);     // -1 if unknown
const char* fanName(int f);       // "auto" "low" "medium" "high"
int parseFan(const char* s);
const char* swingName(int s);     // "off" "on"
int parseSwing(const char* s);

static const int8_t T_MIN = 16, T_MAX = 30, T_DEFAULT = 24;   // °C, the contract's range

struct State {
  bool power;
  uint8_t mode;     // never M_OFF
  int8_t target;    // °C
  uint8_t fan;
  uint8_t swing;
};
State defaults();
bool operator==(const State& a, const State& b);
inline bool operator!=(const State& a, const State& b) { return !(a == b); }
inline const char* shownMode(const State& s) { return s.power ? modeName(s.mode) : "off"; }

// One attribute: "mode" (a mode name), "target" (a whole number, or a number string, min..max:
// .5 steps are rounded), "fan", "swing" ("off"/"on", or true/false). nullptr when done, else
// why. sval is the value as text, num/isNum as a number (from JSON).
const char* setAttr(State* s, const char* attr, const char* sval, bool isNum, double num, int8_t tMin, int8_t tMax);
// "on" or "off".
const char* action(State* s, const char* act);
// Whether going from a to b needs an IR frame: power changed, or it is on and anything changed.
// (While off, a new target/fan/swing is kept and sent with the next "on".)
bool needsSend(const State& a, const State& b);

// The NVS record: [ver 1][power][mode][target][fan][swing][crc8] (7 bytes).
static const size_t RECORD_LEN = 7;
void encode(const State& s, uint8_t out[RECORD_LEN]);
// False for a missing, short, damaged or out-of-range record (keep the defaults then).
bool decode(const uint8_t* in, size_t len, State* s);
uint8_t crc8(const uint8_t* p, size_t n);

}  // namespace climate

// ---- settings ---------------------------------------------------------------------------------------
struct IrSettings {
  bool enabled;          // off by default (PROTOCOL.md 11.1)
  int8_t txPin;          // the IR LED's transistor, -1 = none
  int8_t rxPin;          // the TSOP receiver's output, -1 = none
  uint8_t khz;           // the carrier for raw codes and learned buttons: 30-56 kHz
  bool report;           // ir_received events
};
IrSettings irDefaults();
// nullptr when s can run, else why (the key first: "send_pin: ..."). Pin rules and other modules'
// pins are checked by the module (core_pins.h).
const char* checkIr(const IrSettings& s);

enum Radio : uint8_t { R_CC1101 = 0, R_OOK = 1 };
const char* radioName(int r);    // "cc1101" | "ook"
int parseRadio(const char* s);
struct RfSettings {
  bool enabled;
  uint8_t radio;
  int8_t sck, miso, mosi, csn, gdo0, gdo2;   // CC1101 (gdo2 optional: GDO0 then does both ways)
  int8_t txPin, rxPin;                      // a plain OOK transmitter / receiver (either optional)
  uint32_t freqKhz;                         // 433920 by default
  uint8_t repeat;                           // rc-switch's repeats per send, 1-30
  bool report;                              // rf_received events
};
RfSettings rfDefaults();
// The CC1101's bands: 300-348, 387-464, 779-928 MHz.
bool cc1101FreqOk(uint32_t khz);
const char* checkRf(const RfSettings& s, char* buf, size_t cap);
// The pins the radio of s uses, with their roles (for core_pins.h), into pins/roles[8]. Returns n.
size_t rfPins(const RfSettings& s, int8_t pins[8], const char* roles[8], bool inputs[8]);

// ---- the binary_sensor hold ---------------------------------------------------------------------------
// True for holdMs after the last trigger; another trigger meanwhile extends it. Safe across the
// millis() wrap.
class Hold {
 public:
  void trigger(uint32_t nowMs, uint32_t holdMs) { on_ = true; at_ = nowMs; ms_ = holdMs; }
  bool on(uint32_t nowMs) const { return on_ && nowMs - at_ < ms_; }
  // True once, the first time it is asked after the hold ran out (the "state" event to send).
  bool expired(uint32_t nowMs) {
    if (on_ && nowMs - at_ >= ms_) { on_ = false; return true; }
    return false;
  }
  uint32_t leftMs(uint32_t nowMs) const { return on(nowMs) ? ms_ - (nowMs - at_) : 0; }

 private:
  bool on_ = false;
  uint32_t at_ = 0, ms_ = 0;
};

// ---- repeats ---------------------------------------------------------------------------------------------
// A 433 MHz remote sends its code 4-20 times per press, an IR remote repeats while held: the same
// code again within gapMs of the last one is the same press.
class Repeat {
 public:
  static const uint32_t GAP_MS = 700;
  // True when this is a new press (and remembers it).
  bool fresh(uint32_t key, uint32_t nowMs, uint32_t gapMs = GAP_MS) {
    bool same = have_ && key == key_ && nowMs - last_ < gapMs;
    have_ = true;
    key_ = key;
    last_ = nowMs;
    return !same;
  }

 private:
  bool have_ = false;
  uint32_t key_ = 0, last_ = 0;
};
uint32_t rfKey(const RfCode& c);   // protocol, bits and value folded for Repeat

// ---- matching a received 433 MHz code -------------------------------------------------------------------
enum Hit : uint8_t { H_NONE = 0, H_BUTTON, H_ON, H_OFF, H_SENSOR };
// The first entry the code belongs to (*index), and how. A switch's on code wins over another
// entry's same code, as entries are checked in order.
Hit match(const RfEntry* e, size_t n, const RfCode& rx, size_t* index);
// Two codes that look like a remote socket's on/off pair: same protocol and length, different
// values that differ in at most 4 bits (most sockets flip one or two bits, some a nibble).
bool looksLikePair(const RfCode& a, const RfCode& b);

// ---- ids and the /config lists ---------------------------------------------------------------------------
// An entity id part from a name: lower case, [a-z0-9_], at most 16; "item" when nothing is left.
void makeId(const char* name, char out[ID_LEN]);

// "id | Name | PROTOCOL | model" (an AC unit; id may be empty: made from the name; model -1 or
// left out = the protocol's default).
struct AcUnit {
  char id[ID_LEN];
  char name[NAME_LEN];
  char proto[PROTO_LEN];
  int16_t model;
  int8_t tMin, tMax;
};
bool parseUnitLine(const char* line, AcUnit* u, const char** why);
void unitLine(const AcUnit& u, char* out, size_t cap);
// Unit records in NVS: [ver 1][model i16][tMin][tMax][id][name][proto].
size_t encodeUnit(const AcUnit& u, uint8_t* out, size_t cap);
bool decodeUnit(const uint8_t* in, size_t len, AcUnit* u);
static const size_t UNIT_BYTES_MAX = 6 + ID_LEN + NAME_LEN + PROTO_LEN;

// "id | Name | remote | CODE" (CODE as codeText/parseCode). *keep: the code says "raw...#..."
// (keep the stored one of that id).
bool parseButtonLine(const char* line, IrButton* b, bool* keep, const char** why);
void buttonLine(const IrButton& b, char* out, size_t cap);

// "id | Name | button | CODE", "id | Name | switch | ON | OFF", "id | Name | sensor | CODE | hold s"
// (CODE as rfParse; the hold defaults to 5 s).
bool parseRfLine(const char* line, RfEntry* e, const char** why);
void rfLine(const RfEntry& e, char* out, size_t cap);

// Splits a line at '|' into at most max trimmed parts (in place). Returns the count.
size_t splitLine(char* line, char** parts, size_t max);

}  // namespace irrf
}  // namespace gw
