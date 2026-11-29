// ZIGMon ESP32 Gateway - local rules: "when -> then" on the gateway itself (firmware 1.3,
// mod_localrules.cpp). Portable, unit-tested in esp32/tests/test_generic.cpp.
//
// A rule has one trigger, one action and two options:
//   triggers  press      a local event (core_localevents.h) of an entity: a GPIO button's single /
//                        double / long press, a BLE button, the gateway's button ("any" type too)
//             state      a binary sensor or a switch becomes on / off / either
//             above      a sensor's value (or one attr) rises above a threshold; it re-arms only once it
//             below      has gone back past the threshold by the hysteresis (falls below / rises above)
//             time       a time of day (local, NTP), on chosen weekdays
//             offline    ZIGMon has been unreachable for N minutes (once per outage)
//   actions   a verb on a target entity: on, off, toggle (a GPIO output, a lamp, a 433 MHz socket),
//             press (an IR or 433 MHz code), night / full (a lamp), lock / unlock / open (a Yeelock -
//             only when locks are allowed in the module's settings), led (the Status LED: identify,
//             a colour, off, status)
//   options   when: always, or only while ZIGMon is offline; a cooldown between two firings
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace rules {

enum Trigger : uint8_t { T_PRESS = 0, T_STATE, T_ABOVE, T_BELOW, T_TIME, T_OFFLINE, N_TRIGGERS };
enum Verb : uint8_t { V_ON = 0, V_OFF, V_TOGGLE, V_PRESS, V_NIGHT, V_FULL, V_LOCK, V_UNLOCK, V_OPEN, V_LED, N_VERBS };
enum When : uint8_t { W_ALWAYS = 0, W_OFFLINE };
// state trigger: what it becomes; press trigger: the press type
enum Match : uint8_t { M_ANY = 0, M_ON, M_OFF, M_SINGLE, M_DOUBLE, M_LONG };

const char* triggerName(uint8_t t);    // "press" ...
int parseTrigger(const char* s);
const char* verbName(uint8_t v);       // "on" ...
int parseVerb(const char* s);
const char* whenName(uint8_t w);       // "always" | "offline"
int parseWhen(const char* s);
const char* matchName(uint8_t m);      // "any" | "on" | "off" | "single" | "double" | "long"
int parseMatch(const char* s);
bool isLockVerb(uint8_t v);

static const size_t ID_LEN = 17, NAME_LEN = 33, ENT_LEN = 48, ATTR_LEN = 24, ARG_LEN = 16;

struct Rule {
  char id[ID_LEN];
  char name[NAME_LEN];
  bool enabled;
  uint8_t trigger;
  char source[ENT_LEN];      // press, state, above, below: the entity
  char attr[ATTR_LEN];       // above, below: the STATE attr ("" = the value)
  uint8_t match;             // press: M_ANY/SINGLE/DOUBLE/LONG; state: M_ANY/ON/OFF
  float threshold;           // above, below
  float hysteresis;          // above, below: >= 0
  uint16_t minute;           // time: 0-1439, local
  uint8_t days;              // time: bit 0 Sunday .. bit 6 Saturday (0x7F every day)
  uint16_t offlineMin;       // offline: 1-1440
  uint8_t verb;
  char target[ENT_LEN];      // the entity acted on ("" for led)
  char arg[ARG_LEN];         // led: identify | off | status | a colour
  uint8_t when;
  uint16_t cooldownS;        // 0-86400 (stored up to 65535)
};

void defaults(Rule* r);
// nullptr when consistent (the entities' existence is checked by the module), else why ("source: ...").
const char* check(const Rule& r);
// "07:30" <-> 450
bool parseClock(const char* s, uint16_t* minute);
void clockText(uint16_t minute, char out[6]);
// "mon,tue" / "weekdays" / "weekend" / "daily" <-> the bit mask. out[32].
bool parseDays(const char* s, uint8_t* days);
void daysText(uint8_t days, char* out, size_t cap);

static const size_t REC_BYTES = sizeof(Rule) + 2;
size_t encode(const Rule& r, uint8_t* out, size_t cap);
bool decode(const uint8_t* in, size_t n, Rule* r);

// ---- the run-time state of a rule (RAM only, but count / firedAt kept in NVS by the module) ----------------
struct Run {
  bool armed;           // above/below: may fire (re-armed by the hysteresis)
  bool primed;          // above/below, state: a first value has been seen
  int8_t lastBool;      // state: the last value (-1 unknown)
  uint32_t lastFireMs;  // millis() of the last firing (0 = never since boot)
  bool hasFired;        // lastFireMs is valid
  uint32_t count;       // firings, all time
  uint32_t firedAt;     // Unix s of the last firing (0 = never)
  uint32_t lastSlot;    // time: the day * 1440 + minute it last fired for
  bool offlineDone;     // offline: fired for this outage
};
void resetRun(Run* run);

// The gate every firing goes through: enabled, the "when" option and the cooldown.
bool gate(const Rule& r, const Run& run, bool zigmonOffline, uint32_t nowMs);

// Each says whether the trigger fires now (not yet gated); they update run.
bool onPress(const Rule& r, const char* entity, const char* kind);
bool onBool(const Rule& r, Run& run, bool value);
bool onValue(const Rule& r, Run& run, float value);
bool onTime(const Rule& r, Run& run, bool clockSet, int wday, int minuteOfDay, uint32_t dayNumber);
bool onOffline(const Rule& r, Run& run, uint32_t offlineS);

// Records a firing.
void fired(Run& run, uint32_t nowMs, uint32_t unixNow);

// ---- (1.3.0) what the rules heard of the local events (core_localevents.h) ----------------------------------
// A subscriber runs on the publisher's task with the gateway lock held, so the module only copies each event
// here (Inbox::push) and its loop reads them with a cursor (Inbox::next): an action - an IR code, a lamp, a
// GPIO output that publishes an edge of its own - never runs inside another module's publish.
static const size_t HEARD_ENTITY = 48;
static const size_t HEARD_WORD = 12;
struct Heard {
  uint32_t seq;               // 1, 2, ... (never 0)
  uint32_t atMs;              // millis() when heard
  char entity[HEARD_ENTITY];  // "gpio.doorbell", "button.boot", "blesense.hall_button"
  char kind[HEARD_WORD];      // the rules' word (wordOf): "single", "double", "long", "triple", "on", "off", ...
};
class Inbox {
 public:
  static const size_t RING = 16;
  uint32_t push(const char* entity, const char* kind, uint32_t nowMs);   // the oldest goes when full; its seq
  // The next one after *cursor into out, the cursor moved; false when none is newer. A cursor more than RING
  // behind skips to the oldest kept (*lost says so).
  bool next(uint32_t* cursor, Heard* out, bool* lost = nullptr) const;
  uint32_t last() const { return seq_; }
  void reset();

 private:
  Heard ring_[RING] = {};
  uint32_t seq_ = 0;
};

// A local event's kind and word as the rules say it: a press "press" -> "single", "double_press" -> "double",
// "triple_press" -> "triple", "long_press" / "hold_press" -> "long" (another "*_press" loses its suffix); a
// binary change, a remote's command and a state its word. false for what no rule takes (a dimmer's turn).
bool wordOf(uint8_t kind, const char* word, char* out, size_t cap);

}  // namespace rules
}  // namespace gw
