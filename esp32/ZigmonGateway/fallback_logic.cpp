// ZIGMon ESP32 Gateway - fallback rules from ZIGMon (see fallback_logic.h). Portable.
#include "fallback_logic.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace gw {
namespace fallback {

namespace {

const char* const OPS[N_OPS] = {">=", "<=", ">", "<", "==", "!="};
const char* const VERBS[N_DO] = {"on", "off", "toggle"};

void putText(char* dst, size_t cap, const char* src) {
  if (!dst || !cap) return;
  size_t n = src ? strlen(src) : 0;
  if (n >= cap) n = cap - 1;
  if (n) memcpy(dst, src, n);
  dst[n] = 0;
}

bool entityOk(const char* s) {
  // "<module>.<id>": letters, digits, '_', '-', one '.' at least, as the gateway's entity ids are
  if (!s || !*s) return false;
  bool dot = false;
  for (const char* p = s; *p; p++) {
    char c = *p;
    if (c == '.') dot = true;
    else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
      return false;
  }
  return dot && s[0] != '.';
}

bool wordOk(const char* s) {
  for (const char* p = s; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) return false;
  return true;
}

bool ieq(const char* a, const char* b) {
  for (; *a && *b; a++, b++) {
    char x = *a, y = *b;
    if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
    if (x != y) return false;
  }
  return *a == *b;
}

// ---- the stored blob: "FB" 1, n, grace (2), hash (16), then each rule: its fixed fields and length-prefixed texts
struct W {
  uint8_t* p;
  size_t cap, n;
  bool ok;
  void b(uint8_t v) {
    if (n + 1 > cap) { ok = false; return; }
    p[n++] = v;
  }
  void u32(uint32_t v) { for (int i = 0; i < 4; i++) b((uint8_t)(v >> (8 * i))); }
  void f(float v) {
    uint32_t x;
    memcpy(&x, &v, 4);
    u32(x);
  }
  void s(const char* t, size_t max) {
    size_t l = strnlen(t, max - 1);
    b((uint8_t)l);
    for (size_t i = 0; i < l; i++) b((uint8_t)t[i]);
  }
};
struct R {
  const uint8_t* p;
  size_t len, at;
  bool ok;
  uint8_t b() {
    if (at + 1 > len) { ok = false; return 0; }
    return p[at++];
  }
  uint32_t u32() {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) v |= (uint32_t)b() << (8 * i);
    return v;
  }
  float f() {
    uint32_t x = u32();
    float v;
    memcpy(&v, &x, 4);
    return v;
  }
  void s(char* out, size_t cap) {
    size_t l = b();
    if (l >= cap || at + l > len) { ok = false; out[0] = 0; return; }
    memcpy(out, p + at, l);
    out[l] = 0;
    at += l;
  }
};

}  // namespace

const char* opName(uint8_t op) { return op < N_OPS ? OPS[op] : "?"; }
int parseOp(const char* s) {
  for (int i = 0; s && i < N_OPS; i++)
    if (!strcmp(s, OPS[i])) return i;
  return -1;
}
const char* verbName(uint8_t v) { return v < N_DO ? VERBS[v] : "?"; }
int parseVerb(const char* s) {
  for (int i = 0; s && i < N_DO; i++)
    if (!strcmp(s, VERBS[i])) return i;
  return -1;
}

void defaults(Rule* r) {
  memset(r, 0, sizeof *r);
  r->trig = TR_PRESS;
  r->op = OP_GE;
  r->verb = DO_TOGGLE;
  r->tkind = TK_ENTITY;
  r->gen = 2;
}

bool hostOk(const char* host) {
  if (!host || !*host || strlen(host) >= HOST_LEN) return false;
  char name[HOST_LEN];
  uint16_t port;
  return splitHost(host, name, sizeof name, &port);
}

bool splitHost(const char* host, char* name, size_t cap, uint16_t* port) {
  if (!host || !*host || !name || cap < 2) return false;
  const char* colon = strchr(host, ':');
  size_t nl = colon ? (size_t)(colon - host) : strlen(host);
  if (!nl || nl >= cap || nl > 63) return false;
  for (size_t i = 0; i < nl; i++) {
    char c = host[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
  }
  if (host[0] == '.' || host[0] == '-' || host[nl - 1] == '.' || host[nl - 1] == '-') return false;
  uint32_t p = 80;
  if (colon) {
    const char* d = colon + 1;
    if (!*d || strlen(d) > 5) return false;
    p = 0;
    for (; *d; d++) {
      if (*d < '0' || *d > '9') return false;
      p = p * 10 + (uint32_t)(*d - '0');
    }
    if (p < 1 || p > 65535) return false;
  }
  memcpy(name, host, nl);
  name[nl] = 0;
  if (port) *port = (uint16_t)p;
  return true;
}

const char* check(const Rule& r) {
  if (!r.id[0] || !wordOk(r.id)) return "id: lowercase letters, digits, _";
  if (r.trig != TR_PRESS && r.trig != TR_COND) return "on: press or cond";
  if (!entityOk(r.source)) return "source: an entity of this gateway";
  if (r.trig == TR_PRESS && !wordOk(r.word)) return "press: a press word";
  if (r.trig == TR_COND) {
    if (r.op >= N_OPS) return "op: >=, <=, >, <, == or !=";
    if (!isfinite(r.value)) return "value: a number";
    if (r.attr[0] && !wordOk(r.attr)) return "attr: a STATE attr";
  }
  if (r.verb >= N_DO) return "do: on, off or toggle";
  if (r.tkind == TK_ENTITY) {
    if (!entityOk(r.target)) return "target: an entity of this gateway";
    if (!strncmp(r.target, "yeelock.", 8)) return "target: never a lock";
  } else if (r.tkind == TK_SHELLY) {
    if (!hostOk(r.host)) return "target: a plug's address (host, :port optional)";
    if (r.ch > 7) return "target: the plug's switch id is 0-7";
    if (r.gen != 1 && r.gen != 2) return "target: gen 1 or 2";
  } else {
    return "target: an entity or a Shelly plug";
  }
  if (r.trig == TR_PRESS && r.waitS) return "wait_s: only for a reading";
  if (r.waitS > WAIT_MAX_S) return "wait_s: 0 to 86400";
  if (r.cooldownS > COOLDOWN_MAX_S) return "cooldown_s: 0 to 86400";
  return nullptr;
}

bool holds(uint8_t op, float reading, float value) {
  if (!isfinite(reading)) return false;
  double a = reading, b = value;
  switch (op) {
    case OP_GE: return a >= b;
    case OP_LE: return a <= b;
    case OP_GT: return a > b;
    case OP_LT: return a < b;
    case OP_EQ: return fabs(a - b) < 1e-9;
    case OP_NE: return fabs(a - b) >= 1e-9;
    default: return false;   // a comparison nobody knows is true of nothing
  }
}

bool numericText(const char* s, float* out) {
  if (!s || !out) return false;
  while (*s == ' ') s++;
  static const char* const ONE[] = {"on", "open", "true", "occupied", "yes"};
  static const char* const ZERO[] = {"off", "close", "closed", "false", "clear", "no"};
  for (const char* w : ONE)
    if (ieq(s, w)) { *out = 1.0f; return true; }
  for (const char* w : ZERO)
    if (ieq(s, w)) { *out = 0.0f; return true; }
  if (!*s) return false;
  char* end = nullptr;
  double v = strtod(s, &end);
  if (!end || end == s) return false;
  while (*end == ' ') end++;
  if (*end || !isfinite(v)) return false;
  *out = (float)v;
  return true;
}

bool pressMatches(const char* want, const char* word) {
  if (!word || !*word) return false;
  if (!want || !*want) return true;
  return strcmp(want, word) == 0;
}

size_t shellyPath(const Rule& r, uint8_t verb, char* out, size_t cap) {
  if (!out || cap < 2 || r.tkind != TK_SHELLY || verb >= N_DO) return 0;
  int n;
  if (r.gen == 1) n = snprintf(out, cap, "/relay/%u?turn=%s", (unsigned)r.ch, verbName(verb));
  else if (verb == DO_TOGGLE) n = snprintf(out, cap, "/rpc/Switch.Toggle?id=%u", (unsigned)r.ch);
  else n = snprintf(out, cap, "/rpc/Switch.Set?id=%u&on=%s", (unsigned)r.ch, verb == DO_ON ? "true" : "false");
  if (n <= 0 || (size_t)n >= cap) { out[0] = 0; return 0; }
  return (size_t)n;
}

size_t shellyRequest(const Rule& r, uint8_t verb, char* out, size_t cap) {
  char path[48], name[HOST_LEN];
  uint16_t port;
  if (!out || cap < 2 || !splitHost(r.host, name, sizeof name, &port) || !shellyPath(r, verb, path, sizeof path)) return 0;
  int n = port == 80 ? snprintf(out, cap, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: ZIGMon-Gateway\r\nConnection: close\r\n\r\n", path, name)
                     : snprintf(out, cap, "GET %s HTTP/1.0\r\nHost: %s:%u\r\nUser-Agent: ZIGMon-Gateway\r\nConnection: close\r\n\r\n", path, name, (unsigned)port);
  if (n <= 0 || (size_t)n >= cap) { out[0] = 0; return 0; }
  return (size_t)n;
}

bool shellyAnswerOk(const char* resp, size_t n, int* status) {
  if (status) *status = 0;
  if (!resp || n < 12 || strncmp(resp, "HTTP/1.", 7) != 0) return false;
  const char* sp = (const char*)memchr(resp, ' ', n);
  if (!sp || (size_t)(sp - resp) + 4 > n) return false;
  int st = 0;
  for (int i = 1; i <= 3; i++) {
    char c = sp[i];
    if (c < '0' || c > '9') return false;
    st = st * 10 + (c - '0');
  }
  if (status) *status = st;
  return st == 200;
}

size_t encodeSet(const Rule* list, size_t n, const char* hash, uint16_t graceS, uint8_t* out, size_t cap) {
  if (n > MAX_RULES || !out) return 0;
  W w{out, cap, 0, true};
  w.b('F'); w.b('B'); w.b(1); w.b((uint8_t)n);
  w.b((uint8_t)graceS); w.b((uint8_t)(graceS >> 8));
  w.s(hash ? hash : "", HASH_LEN);
  for (size_t i = 0; i < n; i++) {
    const Rule& r = list[i];
    w.s(r.id, ID_LEN); w.s(r.name, NAME_LEN);
    w.b(r.trig); w.s(r.source, ENT_LEN); w.s(r.attr, ATTR_LEN); w.s(r.word, WORD_LEN);
    w.b(r.op); w.f(r.value);
    w.b(r.verb); w.b(r.tkind); w.s(r.target, ENT_LEN); w.s(r.host, HOST_LEN); w.b(r.ch); w.b(r.gen);
    w.u32(r.waitS); w.u32(r.cooldownS);
  }
  return w.ok ? w.n : 0;
}

bool decodeSet(const uint8_t* in, size_t len, Rule* list, size_t cap, size_t* n, char hash[HASH_LEN], uint16_t* graceS) {
  if (!in || !n || len < 7) return false;
  R r{in, len, 0, true};
  if (r.b() != 'F' || r.b() != 'B' || r.b() != 1) return false;
  size_t cnt = r.b();
  if (cnt > MAX_RULES || cnt > cap) return false;
  uint16_t g = r.b();
  g = (uint16_t)(g | (r.b() << 8));
  char h[HASH_LEN];
  r.s(h, sizeof h);
  for (size_t i = 0; i < cnt && r.ok; i++) {
    Rule& x = list[i];
    defaults(&x);
    r.s(x.id, ID_LEN); r.s(x.name, NAME_LEN);
    x.trig = r.b(); r.s(x.source, ENT_LEN); r.s(x.attr, ATTR_LEN); r.s(x.word, WORD_LEN);
    x.op = r.b(); x.value = r.f();
    x.verb = r.b(); x.tkind = r.b(); r.s(x.target, ENT_LEN); r.s(x.host, HOST_LEN); x.ch = r.b(); x.gen = r.b();
    x.waitS = r.u32(); x.cooldownS = r.u32();
    if (r.ok && check(x)) r.ok = false;
  }
  if (!r.ok || r.at != len) return false;
  *n = cnt;
  if (hash) putText(hash, HASH_LEN, h);
  if (graceS) *graceS = g >= GRACE_MIN_S && g <= GRACE_MAX_S ? g : GRACE_DEFAULT_S;
  return true;
}

size_t encodedMax() {
  return 6 + HASH_LEN + MAX_RULES * (ID_LEN + NAME_LEN + 1 + ENT_LEN + ATTR_LEN + WORD_LEN + 1 + 4 + 1 + 1 + ENT_LEN + HOST_LEN + 2 + 8);
}

bool offline(bool paired, uint32_t zigmonAgoS, uint32_t uptimeS, uint16_t graceS) {
  if (!paired) return false;   // no ZIGMon: nothing of ZIGMon's to stand in for
  uint32_t away = zigmonAgoS == 0xFFFFFFFFu ? uptimeS : zigmonAgoS;
  return away >= graceS;
}

// ---- the engine ------------------------------------------------------------------------------------------------
void Engine::reset() {
  for (size_t i = 0; i < MAX_RULES; i++) {
    run_[i] = Run();
    run_[i].lastHolds = -1;
  }
}

bool Engine::setActive(bool on) {
  if (on == active_) return false;
  active_ = on;
  for (size_t i = 0; i < MAX_RULES; i++) {
    run_[i].pending = false;     // the hand-over: nothing put off for later goes on
    run_[i].lastHolds = -1;      // and a new outage primes again (a reading is where it is, not a change)
  }
  return !on;
}

bool Engine::cool(const Rule& r, size_t i, uint32_t nowMs) const {
  const Run& x = run_[i];
  if (!x.hasFired || !r.cooldownS) return true;
  return nowMs - x.lastFireMs >= r.cooldownS * 1000u;
}

bool Engine::press(const Rule& r, size_t i, const char* entity, const char* kind, uint32_t nowMs) {
  if (!active_ || i >= MAX_RULES || r.trig != TR_PRESS || !entity || strcmp(entity, r.source) != 0) return false;
  if (!pressMatches(r.word, kind)) return false;
  return cool(r, i, nowMs);
}

bool Engine::reading(const Rule& r, size_t i, bool have, float v, uint32_t nowMs) {
  if (!active_ || i >= MAX_RULES || r.trig != TR_COND || !have) return false;
  Run& x = run_[i];
  bool h = holds(r.op, v, r.value);
  int8_t was = x.lastHolds;
  x.lastHolds = h ? 1 : 0;
  if (!h) {
    x.pending = false;          // not true any more: a waiting action is called off (as ZIGMon's)
    return false;
  }
  if (was != 0) return false;   // already true, or the first value seen (primes)
  if (r.waitS) {
    x.pending = true;           // counted from this trip, again on every fresh one
    x.dueMs = nowMs + r.waitS * 1000u;
    return false;
  }
  return cool(r, i, nowMs);
}

bool Engine::due(const Rule& r, size_t i, uint32_t nowMs) {
  if (!active_ || i >= MAX_RULES) return false;
  Run& x = run_[i];
  if (!x.pending || (int32_t)(nowMs - x.dueMs) < 0) return false;
  x.pending = false;
  if (x.lastHolds != 1) return false;
  return cool(r, i, nowMs);     // a rule that waits is held back by its cooldown when it acts
}

void Engine::acted(size_t i, uint32_t nowMs) {
  if (i >= MAX_RULES) return;
  run_[i].hasFired = true;
  run_[i].lastFireMs = nowMs;
}

size_t Engine::pending() const {
  size_t n = 0;
  for (size_t i = 0; i < MAX_RULES; i++) n += run_[i].pending;
  return n;
}

// ---- the log -------------------------------------------------------------------------------------------------
Fired* FiredLog::add(const Rule& r, uint32_t at) {
  seq_++;
  if (seq_ == 0) seq_ = 1;
  Fired& f = ring_[(seq_ - 1) % RING];
  memset(&f, 0, sizeof f);
  f.seq = seq_;
  f.at = at;
  putText(f.id, sizeof f.id, r.id);
  putText(f.name, sizeof f.name, r.name);
  f.verb = r.verb;
  f.tkind = r.tkind;
  putText(f.target, sizeof f.target, r.tkind == TK_SHELLY ? r.host : r.target);
  return &f;
}

Fired* FiredLog::find(uint32_t seq) {
  if (!seq || seq > seq_) return nullptr;
  Fired& f = ring_[(seq - 1) % RING];
  return f.seq == seq ? &f : nullptr;
}

bool FiredLog::next(uint32_t* cursor, Fired* out) const {
  if (!cursor || *cursor >= seq_) return false;
  uint32_t want = *cursor + 1;
  uint32_t oldest = seq_ > RING ? seq_ - (uint32_t)RING + 1 : 1;
  if (want < oldest) want = oldest;
  const Fired& f = ring_[(want - 1) % RING];
  if (f.seq != want) return false;
  if (out) *out = f;
  *cursor = want;
  return true;
}

}  // namespace fallback
}  // namespace gw
