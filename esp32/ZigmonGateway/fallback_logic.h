// ZIGMon ESP32 Gateway - fallback rules from ZIGMon (PROTOCOL.md 20): the portable part. Unit-tested in
// esp32/tests/test_generic.cpp; core_fallback.cpp runs it on the gateway.
//
// ZIGMon (opt-in per gateway, off by default) translates those of its own rules and button bindings whose source
// AND target this gateway reaches by itself, and pushes them here signed. They run ONLY while ZIGMon is offline:
// no signed request from it for `grace_s` (60 s by default). The first signed request from ZIGMon stops them at
// once (a "hand-over": whatever is waiting is dropped). They are kept apart from the user's own local rules.
//
// A fallback rule is one of:
//   press  a button entity of this gateway sends a press word ("press", "double_press",    -> act
//          "long_press", "hold_press", ... exactly as ZIGMon's binding names it; "" = any)
//   cond   a reading of an entity of this gateway becomes true (op, value, as ZIGMon's     -> act (now, or after
//          rule compares: >=, <=, >, <, ==, !=; a bool is 1 / 0)                              wait_s if still true)
// act: on / off / toggle of an entity of this gateway (a GPIO output, a lamp, a 433 MHz socket) or of a Shelly plug
// on the LAN over its local HTTP API (Gen2+ `/rpc/Switch.Set`, Gen1 `/relay/N?turn=`; plugs without a password).
// A cooldown as ZIGMon's: an action at most once per cooldown_s (a waiting action is held back when it acts).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace fallback {

static const size_t MAX_RULES = 32;
static const size_t ID_LEN = 17, NAME_LEN = 33, ENT_LEN = 48, ATTR_LEN = 24, HOST_LEN = 40, HASH_LEN = 17, WORD_LEN = 20;
static const uint16_t GRACE_DEFAULT_S = 60, GRACE_MIN_S = 30, GRACE_MAX_S = 600;
static const uint32_t WAIT_MAX_S = 86400, COOLDOWN_MAX_S = 86400;

enum Trig : uint8_t { TR_PRESS = 0, TR_COND = 1 };
enum Op : uint8_t { OP_GE = 0, OP_LE, OP_GT, OP_LT, OP_EQ, OP_NE, N_OPS };
enum Verb : uint8_t { DO_ON = 0, DO_OFF, DO_TOGGLE, N_DO };
enum TKind : uint8_t { TK_ENTITY = 0, TK_SHELLY = 1 };

struct Rule {
  char id[ID_LEN];        // ZIGMon's ("r_1a2b3c4d", "b_..."): which of its rules or bindings this is
  char name[NAME_LEN];    // what ZIGMon calls it
  uint8_t trig;           // Trig
  char source[ENT_LEN];   // the entity of this gateway: "blesense.hall_button", "gpio.door"
  char attr[ATTR_LEN];    // cond: a STATE attr; "" = the entity's value
  char word[WORD_LEN];    // press: the press word (the local event's, PROTOCOL.md 11.10); "" = any press
  uint8_t op;             // cond: Op
  float value;            // cond: the threshold
  uint8_t verb;           // Verb
  uint8_t tkind;          // TKind
  char target[ENT_LEN];   // TK_ENTITY: the entity of this gateway
  char host[HOST_LEN];    // TK_SHELLY: "192.168.1.50" or "plug-a.local", ":port" optional
  uint8_t ch;             // TK_SHELLY: the switch id (0-7)
  uint8_t gen;            // TK_SHELLY: 1 or 2 (2 = Gen2 and later)
  uint32_t waitS;         // "then wait": act this long after, and only if still true then (0 = at once)
  uint32_t cooldownS;     // at most once in this time
};

const char* opName(uint8_t op);   // ">=" ...
int parseOp(const char* s);
const char* verbName(uint8_t v);  // "on" | "off" | "toggle"
int parseVerb(const char* s);

void defaults(Rule* r);
// nullptr when the rule is complete and consistent, else why ("source: ...").
const char* check(const Rule& r);
// An IPv4 address or a host name (letters, digits, '.', '-'), ":port" optional; no scheme, path or user.
bool hostOk(const char* host);
// "plug.local:8080" -> "plug.local", 8080 (80 when none). False for a bad one.
bool splitHost(const char* host, char* name, size_t cap, uint16_t* port);

// As ZIGMon's _rule_holds: == and != with 1e-9.
bool holds(uint8_t op, float reading, float value);
// As ZIGMon's numeric() for a word: on/open/true/occupied/yes = 1, off/close/closed/false/clear/no = 0, a number.
bool numericText(const char* s, float* out);
// A local event's press word (K_PRESS: "press", "double_press", "long_press", ...) against the rule's word.
bool pressMatches(const char* want, const char* word);

// ---- the Shelly plug's local HTTP API -------------------------------------------------------------------------
// The path: Gen2+ "/rpc/Switch.Set?id=0&on=true", "/rpc/Switch.Toggle?id=0"; Gen1 "/relay/0?turn=on|off|toggle".
size_t shellyPath(const Rule& r, uint8_t verb, char* out, size_t cap);
// The whole request (HTTP/1.0 GET, Connection: close). 0 when it does not fit or the host is bad.
size_t shellyRequest(const Rule& r, uint8_t verb, char* out, size_t cap);
// The answer's status line: 200 -> true. *status gets the code (0 when there is none).
bool shellyAnswerOk(const char* resp, size_t n, int* status);

// ---- stored (NVS namespace zgw_fb, one blob; never in a backup) ----------------------------------------------
size_t encodeSet(const Rule* list, size_t n, const char* hash, uint16_t graceS, uint8_t* out, size_t cap);
bool decodeSet(const uint8_t* in, size_t len, Rule* list, size_t cap, size_t* n, char hash[HASH_LEN], uint16_t* graceS);
size_t encodedMax();   // the blob's size for MAX_RULES rules with every text full

// ---- when they run -------------------------------------------------------------------------------------------
// ZIGMon is offline for the fallback rules: paired, and no signed request for graceS (since the boot when none came
// yet: zigmonAgoS 0xFFFFFFFF counts the uptime).
bool offline(bool paired, uint32_t zigmonAgoS, uint32_t uptimeS, uint16_t graceS);

struct Run {
  int8_t lastHolds;     // cond: -1 unknown (the first value after a start primes), 0, 1
  bool hasFired;
  uint32_t lastFireMs;
  bool pending;         // a "then wait" counting
  uint32_t dueMs;
};

class Engine {
 public:
  Engine() { reset(); }
  void reset();                       // the rules were replaced: everything forgotten
  bool active() const { return active_; }
  // ZIGMon offline (true) or online (false). Returns true when this call ENDED an outage: every waiting action is
  // dropped and what the rules remembered of their readings is forgotten (the hand-over).
  bool setActive(bool on);
  // Each says whether to act NOW (the caller acts, then calls acted()). Nothing happens while inactive.
  bool press(const Rule& r, size_t i, const char* entity, const char* kind, uint32_t nowMs);
  bool reading(const Rule& r, size_t i, bool have, float v, uint32_t nowMs);
  bool due(const Rule& r, size_t i, uint32_t nowMs);   // a waiting action whose moment came
  void acted(size_t i, uint32_t nowMs);
  size_t pending() const;
  const Run& run(size_t i) const { return run_[i < MAX_RULES ? i : 0]; }

 private:
  bool cool(const Rule& r, size_t i, uint32_t nowMs) const;   // the cooldown lets it act
  Run run_[MAX_RULES] = {};
  bool active_ = false;
};

// ---- what they did, for ZIGMon when it is back (GET /zigmon/v1/fallback-rules?after=) ------------------------
struct Fired {
  uint32_t seq;          // 1, 2, ... since boot
  uint32_t at;           // Unix s (0: the clock was not set)
  char id[ID_LEN];
  char name[NAME_LEN];
  uint8_t verb;
  uint8_t tkind;
  char target[ENT_LEN];  // the entity, or the plug's host
  bool ok;
  char msg[48];
};
class FiredLog {
 public:
  static const size_t RING = 16;
  // A new entry (its seq set); the oldest goes when full. Returns it so a Shelly job can fill ok/msg later.
  Fired* add(const Rule& r, uint32_t at);
  Fired* find(uint32_t seq);
  // The next after *cursor; false when none.
  bool next(uint32_t* cursor, Fired* out) const;
  uint32_t last() const { return seq_; }
  uint32_t total() const { return seq_; }

 private:
  Fired ring_[RING] = {};
  uint32_t seq_ = 0;
};

}  // namespace fallback
}  // namespace gw
