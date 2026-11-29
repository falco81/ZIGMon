// ZIGMon ESP32 Gateway - local rules (see localrules_logic.h). Portable.
#include "localrules_logic.h"

#include "core_localevents.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace gw {
namespace rules {

namespace {
const char* const kTrig[N_TRIGGERS] = {"press", "state", "above", "below", "time", "offline"};
const char* const kVerb[N_VERBS] = {"on", "off", "toggle", "press", "night", "full", "lock", "unlock", "open", "led"};
const char* const kWhen[2] = {"always", "offline"};
const char* const kMatch[6] = {"any", "on", "off", "single", "double", "long"};
const char* const kDays[7] = {"sun", "mon", "tue", "wed", "thu", "fri", "sat"};

int find(const char* const* names, int n, const char* s) {
  for (int i = 0; s && i < n; i++)
    if (strcmp(names[i], s) == 0) return i;
  return -1;
}

bool entityOk(const char* e) {
  size_t n = e ? strlen(e) : 0;
  if (n < 3 || n >= ENT_LEN) return false;
  const char* dot = strchr(e, '.');
  if (!dot || dot == e || !dot[1]) return false;
  for (size_t i = 0; i < n; i++) {
    char c = e[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-'))
      return false;
  }
  return true;
}

bool textOk(const char* s, size_t max, bool empty) {
  size_t n = s ? strlen(s) : 0;
  if ((!n && !empty) || n > max) return false;
  for (size_t i = 0; i < n; i++)
    if ((unsigned char)s[i] < 0x20 || s[i] == 0x7F) return false;
  return true;
}
}  // namespace

const char* triggerName(uint8_t t) { return t < N_TRIGGERS ? kTrig[t] : "press"; }
int parseTrigger(const char* s) { return find(kTrig, N_TRIGGERS, s); }
const char* verbName(uint8_t v) { return v < N_VERBS ? kVerb[v] : "on"; }
int parseVerb(const char* s) { return find(kVerb, N_VERBS, s); }
const char* whenName(uint8_t w) { return w < 2 ? kWhen[w] : "always"; }
int parseWhen(const char* s) { return find(kWhen, 2, s); }
const char* matchName(uint8_t m) { return m < 6 ? kMatch[m] : "any"; }
int parseMatch(const char* s) { return find(kMatch, 6, s); }
bool isLockVerb(uint8_t v) { return v == V_LOCK || v == V_UNLOCK || v == V_OPEN; }

void defaults(Rule* r) {
  memset(r, 0, sizeof *r);
  r->enabled = true;
  r->trigger = T_PRESS;
  r->match = M_ANY;
  r->hysteresis = 0.5f;
  r->days = 0x7F;
  r->minute = 7 * 60;
  r->offlineMin = 5;
  r->verb = V_TOGGLE;
  r->when = W_ALWAYS;
  r->cooldownS = 2;
}

const char* check(const Rule& r) {
  size_t n = strlen(r.id);
  if (n < 1 || n >= ID_LEN) return "id: a-z, 0-9 and _, at most 16";
  for (size_t i = 0; i < n; i++) {
    char c = r.id[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return "id: a-z, 0-9 and _, at most 16";
  }
  if (!textOk(r.name, NAME_LEN - 1, false)) return "name: 1-32 characters";
  if (r.trigger >= N_TRIGGERS) return "trigger: press, state, above, below, time or offline";
  if (r.verb >= N_VERBS) return "action: on, off, toggle, press, night, full, lock, unlock, open or led";
  if (r.when > W_OFFLINE) return "when: always or offline";
  switch (r.trigger) {
    case T_PRESS:
      if (!entityOk(r.source)) return "source: the entity that is pressed (gpio.doorbell)";
      if (!(r.match == M_ANY || r.match == M_SINGLE || r.match == M_DOUBLE || r.match == M_LONG))
        return "match: any, single, double or long";
      break;
    case T_STATE:
      if (!entityOk(r.source)) return "source: the binary sensor or switch (gpio.door)";
      if (!(r.match == M_ANY || r.match == M_ON || r.match == M_OFF)) return "match: any, on or off";
      break;
    case T_ABOVE:
    case T_BELOW:
      if (!entityOk(r.source)) return "source: the sensor (i2c.living_room)";
      if (!isfinite(r.threshold)) return "threshold: a number";
      if (!isfinite(r.hysteresis) || r.hysteresis < 0) return "hysteresis: 0 or more";
      for (const char* p = r.attr; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) return "attr: a STATE attr (temperature)";
      break;
    case T_TIME:
      if (r.minute >= 1440) return "at: a time of day, 00:00 to 23:59";
      if (!(r.days & 0x7F)) return "days: at least one day";
      break;
    case T_OFFLINE:
      if (r.offlineMin < 1 || r.offlineMin > 1440) return "offline_min: 1 to 1440";
      break;
  }
  if (r.verb == V_LED) {
    if (!textOk(r.arg, ARG_LEN - 1, false)) return "arg: identify, off, status or a colour";
  } else if (!entityOk(r.target)) {
    return "target: the entity acted on (gpio.relay)";
  }
  return nullptr;
}

bool parseClock(const char* s, uint16_t* minute) {
  if (!s) return false;
  int h = 0, m = 0;
  char extra;
  if (sscanf(s, "%d:%d%c", &h, &m, &extra) != 2) return false;
  if (h < 0 || h > 23 || m < 0 || m > 59) return false;
  *minute = (uint16_t)(h * 60 + m);
  return true;
}

void clockText(uint16_t minute, char out[6]) {
  if (minute >= 1440) minute = 0;
  snprintf(out, 6, "%02u:%02u", (unsigned)(minute / 60), (unsigned)(minute % 60));
}

bool parseDays(const char* s, uint8_t* days) {
  if (!s || !*s) return false;
  if (!strcmp(s, "daily") || !strcmp(s, "every day")) { *days = 0x7F; return true; }
  if (!strcmp(s, "weekdays")) { *days = 0x3E; return true; }
  if (!strcmp(s, "weekend")) { *days = 0x41; return true; }
  uint8_t m = 0;
  const char* p = s;
  while (*p) {
    while (*p == ',' || *p == ' ') p++;
    if (!*p) break;
    int k = -1;
    for (int i = 0; i < 7; i++)
      if (strncmp(p, kDays[i], 3) == 0) k = i;
    if (k < 0) return false;
    m |= (uint8_t)(1u << k);
    p += 3;
    if (*p && *p != ',' && *p != ' ') return false;
  }
  if (!m) return false;
  *days = m;
  return true;
}

void daysText(uint8_t days, char* out, size_t cap) {
  days &= 0x7F;
  if (days == 0x7F) { snprintf(out, cap, "daily"); return; }
  if (days == 0x3E) { snprintf(out, cap, "weekdays"); return; }
  if (days == 0x41) { snprintf(out, cap, "weekend"); return; }
  size_t k = 0;
  out[0] = 0;
  // Monday first, as people write them
  static const int order[7] = {1, 2, 3, 4, 5, 6, 0};
  for (int j = 0; j < 7; j++) {
    int i = order[j];
    if (!(days & (1u << i))) continue;
    int w = snprintf(out + k, cap > k ? cap - k : 0, "%s%s", k ? "," : "", kDays[i]);
    if (w < 0) break;
    k += (size_t)w;
    if (k >= cap) { out[cap - 1] = 0; break; }
  }
}

size_t encode(const Rule& r, uint8_t* out, size_t cap) {
  if (cap < REC_BYTES) return 0;
  out[0] = 1;
  out[1] = (uint8_t)sizeof(Rule);
  memcpy(out + 2, &r, sizeof(Rule));
  return REC_BYTES;
}

bool decode(const uint8_t* in, size_t n, Rule* r) {
  if (n != REC_BYTES || in[0] != 1 || in[1] != (uint8_t)sizeof(Rule)) return false;
  memcpy(r, in + 2, sizeof(Rule));
  r->id[ID_LEN - 1] = r->name[NAME_LEN - 1] = r->source[ENT_LEN - 1] = r->target[ENT_LEN - 1] = 0;
  r->attr[ATTR_LEN - 1] = r->arg[ARG_LEN - 1] = 0;
  return check(*r) == nullptr;
}

void resetRun(Run* run) {
  uint32_t count = run->count, at = run->firedAt;
  memset(run, 0, sizeof *run);
  run->armed = true;
  run->lastBool = -1;
  run->count = count;
  run->firedAt = at;
}

bool gate(const Rule& r, const Run& run, bool zigmonOffline, uint32_t nowMs) {
  if (!r.enabled) return false;
  if (r.when == W_OFFLINE && !zigmonOffline) return false;
  if (run.hasFired && r.cooldownS && nowMs - run.lastFireMs < (uint32_t)r.cooldownS * 1000u) return false;
  return true;
}

bool onPress(const Rule& r, const char* entity, const char* kind) {
  if (r.trigger != T_PRESS || !entity || !kind || strcmp(entity, r.source) != 0) return false;
  switch (r.match) {
    case M_ANY: return strcmp(kind, "single") == 0 || strcmp(kind, "double") == 0 || strcmp(kind, "long") == 0 ||
                       strcmp(kind, "triple") == 0 ||
                       strcmp(kind, "press") == 0;
    case M_SINGLE: return strcmp(kind, "single") == 0 || strcmp(kind, "press") == 0;
    case M_DOUBLE: return strcmp(kind, "double") == 0;
    case M_LONG: return strcmp(kind, "long") == 0;
    default: return false;
  }
}

bool onBool(const Rule& r, Run& run, bool value) {
  if (r.trigger != T_STATE) return false;
  int8_t v = value ? 1 : 0;
  bool first = run.lastBool < 0;
  bool changed = !first && v != run.lastBool;
  run.lastBool = v;
  if (!changed) return false;   // the first value seen is where it is, not a change
  return r.match == M_ANY || (r.match == M_ON && value) || (r.match == M_OFF && !value);
}

bool onValue(const Rule& r, Run& run, float value) {
  if ((r.trigger != T_ABOVE && r.trigger != T_BELOW) || !isfinite(value)) return false;
  bool up = r.trigger == T_ABOVE;
  bool past = up ? value > r.threshold : value < r.threshold;
  bool back = up ? value <= r.threshold - r.hysteresis : value >= r.threshold + r.hysteresis;
  if (!run.primed) {
    // already past it when first seen: no firing until it has come back (a restart is not a crossing)
    run.primed = true;
    run.armed = !past;
    return false;
  }
  if (run.armed && past) {
    run.armed = false;
    return true;
  }
  if (!run.armed && back) run.armed = true;
  return false;
}

bool onTime(const Rule& r, Run& run, bool clockSet, int wday, int minuteOfDay, uint32_t dayNumber) {
  if (r.trigger != T_TIME || !clockSet || wday < 0 || wday > 6) return false;
  if (!(r.days & (1u << wday)) || minuteOfDay != (int)r.minute) return false;
  uint32_t slot = dayNumber * 1440u + r.minute;
  if (slot == run.lastSlot) return false;
  run.lastSlot = slot;
  return true;
}

bool onOffline(const Rule& r, Run& run, uint32_t offlineS) {
  if (r.trigger != T_OFFLINE) return false;
  if (!offlineS) {
    run.offlineDone = false;   // back: the next outage fires again
    return false;
  }
  if (run.offlineDone || offlineS < (uint32_t)r.offlineMin * 60u) return false;
  run.offlineDone = true;
  return true;
}

void fired(Run& run, uint32_t nowMs, uint32_t unixNow) {
  run.lastFireMs = nowMs;
  run.hasFired = true;
  run.count++;
  run.firedAt = unixNow;
}

// ---- (1.3.0) the inbox ----------------------------------------------------------------------------------------

namespace {
void putText(char* dst, size_t cap, const char* src) {
  size_t n = src ? strlen(src) : 0;
  if (n >= cap) n = cap - 1;
  if (n) memcpy(dst, src, n);
  dst[n] = 0;
}
}  // namespace

uint32_t Inbox::push(const char* entity, const char* kind, uint32_t nowMs) {
  Heard& e = ring_[seq_ % RING];
  seq_++;
  if (seq_ == 0) seq_ = 1;
  e.seq = seq_;
  e.atMs = nowMs;
  putText(e.entity, sizeof e.entity, entity);
  putText(e.kind, sizeof e.kind, kind);
  return seq_;
}

bool Inbox::next(uint32_t* cursor, Heard* out, bool* lost) const {
  if (lost) *lost = false;
  if (!cursor || *cursor >= seq_) return false;
  uint32_t want = *cursor + 1;
  uint32_t oldest = seq_ > RING ? seq_ - (uint32_t)RING + 1 : 1;
  if (want < oldest) {
    want = oldest;
    if (lost) *lost = true;
  }
  const Heard& e = ring_[(want - 1) % RING];
  if (e.seq != want) return false;
  if (out) *out = e;
  *cursor = want;
  return true;
}

void Inbox::reset() {
  memset(ring_, 0, sizeof ring_);
  seq_ = 0;
}

bool wordOf(uint8_t kind, const char* word, char* out, size_t cap) {
  if (!word || !*word || !out || cap < 2) return false;
  switch (kind) {
    case localevents::K_PRESS: {
      const char* w = word;
      if (!strcmp(word, "press")) w = "single";
      else if (!strcmp(word, "long_press") || !strcmp(word, "hold_press")) w = "long";
      size_t n = strlen(w);
      const char* suf = "_press";
      size_t sl = strlen(suf);
      if (w == word && n > sl && !strcmp(w + n - sl, suf)) n -= sl;   // "double_press" -> "double"
      if (n >= cap) n = cap - 1;
      memcpy(out, w, n);
      out[n] = 0;
      return true;
    }
    case localevents::K_BINARY:
    case localevents::K_COMMAND:
    case localevents::K_STATE:
      putText(out, cap, word);
      return true;
    default:
      return false;
  }
}

}  // namespace rules
}  // namespace gw
