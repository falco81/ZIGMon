// ZIGMon ESP32 Gateway - the IKK / EYLM SN-RF002 remote, receive only (see lr_rf002.h).
#include "lr_rf002.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace lr {
namespace rf002 {

bool isHopChannel(uint8_t ch) { return ch >= 12 && ch <= 124 && (ch - 12) % 16 == 0; }

void address(const uint8_t sync[4], uint8_t out[5]) {
  for (int i = 0; i < 4; i++) out[i] = sync[3 - i];   // the last register byte goes first on the air
  out[4] = 0;
}

static int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}
static bool hexBytes(const char* s, uint8_t* out, size_t n) {
  if (!s || strlen(s) != 2 * n) return false;
  for (size_t i = 0; i < n; i++) {
    int a = hexv(s[2 * i]), b = hexv(s[2 * i + 1]);
    if (a < 0 || b < 0) return false;
    out[i] = (uint8_t)(a << 4 | b);
  }
  return true;
}
static void bytesHex(const uint8_t* p, size_t n, char* out) {
  static const char* const H = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) { out[2 * i] = H[p[i] >> 4]; out[2 * i + 1] = H[p[i] & 15]; }
  out[2 * n] = 0;
}

void syncText(const uint8_t sync[4], char out[9]) { bytesHex(sync, 4, out); }
bool parseSync(const char* s, uint8_t out[4]) {
  uint8_t b[4];
  if (!hexBytes(s, b, 4)) return false;
  memcpy(out, b, 4);
  return true;
}

static uint32_t fnv(const uint8_t* p, size_t n, uint32_t h = 2166136261u) {
  for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}

bool parse(const uint8_t* d, size_t n, Frame* out) {
  if (!d || n < FRAME_LEN || d[TAIL_AT] != TAIL) return false;
  bool zero = true, ones = true;
  for (uint8_t i = 0; i < ID_BYTES; i++) { zero = zero && d[i] == 0; ones = ones && d[i] == 0xFF; }
  if (zero || ones) return false;
  memcpy(out->id, d, ID_BYTES);
  out->cmd = (uint16_t)(d[CMD_AT] << 8 | d[CMD_AT + 1]);
  out->rollHash = fnv(d + ROLL_AT, ROLL_BYTES, 0x9E3779B9u);
  return true;
}

void build(const uint8_t id[ID_BYTES], uint16_t cmd, const uint8_t roll[ROLL_BYTES], uint8_t out[FRAME_LEN]) {
  memcpy(out, id, ID_BYTES);
  out[CMD_AT] = (uint8_t)(cmd >> 8);
  out[CMD_AT + 1] = (uint8_t)cmd;
  memcpy(out + ROLL_AT, roll, ROLL_BYTES);
  out[TAIL_AT] = TAIL;
}

void idText(const uint8_t id[ID_BYTES], char out[2 * ID_BYTES + 1]) { bytesHex(id, ID_BYTES, out); }
bool parseId(const char* s, uint8_t out[ID_BYTES]) {
  uint8_t b[ID_BYTES];
  if (!hexBytes(s, b, ID_BYTES)) return false;
  memcpy(out, b, ID_BYTES);
  return true;
}
uint32_t idHash(const uint8_t id[ID_BYTES]) {
  uint32_t h = fnv(id, ID_BYTES);
  return h == 0 || h == 0xFFFFFFFFu ? 1 : h;
}
void cmdText(uint16_t cmd, char out[5]) {
  uint8_t b[2] = {(uint8_t)(cmd >> 8), (uint8_t)cmd};
  bytesHex(b, 2, out);
}
bool parseCmd(const char* s, uint16_t* out) {
  uint8_t b[2];
  if (!hexBytes(s, b, 2)) return false;
  *out = (uint16_t)(b[0] << 8 | b[1]);
  return true;
}

void Presses::reset() { memset(this, 0, sizeof *this); }

bool Presses::fresh(const Frame& f, uint32_t nowMs) {
  uint32_t idh = idHash(f.id);
  Last* slot = nullptr;
  for (Last& x : l)
    if (x.used && x.idh == idh) { slot = &x; break; }
  if (slot && slot->cmd == f.cmd && slot->rollHash == f.rollHash && nowMs - slot->at <= REPEAT_MS) {
    slot->at = nowMs;   // a repeat: the window runs from the newest of them (a held key repeats on)
    return false;
  }
  if (!slot) {
    // a free one, else the oldest
    slot = &l[0];
    for (Last& x : l) {
      if (!x.used) { slot = &x; break; }
      if (nowMs - x.at > nowMs - slot->at) slot = &x;
    }
  }
  slot->used = true;
  slot->idh = idh;
  slot->cmd = f.cmd;
  slot->rollHash = f.rollHash;
  slot->at = nowMs;
  return true;
}

void Park::reset(uint32_t nowMs) {
  i = 0;
  at = nowMs;
  heardAt = 0;
  heardAny = false;
}

uint8_t Park::channel(uint32_t nowMs) {
  bool stay = heardAny && nowMs - heardAt < STAY_MS;
  if (!stay && nowMs - at >= PARK_MS) {
    i = (uint8_t)((i + 1) % N_HOP);
    at = nowMs;
    heardAny = false;
  }
  return hopChannel(i);
}

void Park::heard(uint32_t nowMs) {
  heardAny = true;
  heardAt = nowMs;
  at = nowMs;
}

// ---- the keys ----------------------------------------------------------------------------------------------------------
bool keyNameOk(const char* s) {
  if (!s || !(s[0] >= 'a' && s[0] <= 'z')) return false;
  size_t n = 0;
  for (const char* p = s; *p; p++, n++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) return false;
  return n <= KEYNAME_LEN - 1;
}

const char* const KEY_SET[] = {"on",   "off",  "full", "half", "sun",  "night", "up",   "down",  "left", "right",
                               "a_on", "a_off", "b_on", "b_off", "c_on", "c_off", "d_on", "d_off"};
const size_t N_KEY_SET = sizeof KEY_SET / sizeof KEY_SET[0];

void funcOf(const char* name, uint8_t* op, uint8_t* zone) {
  *op = OP_NONE;
  *zone = 0;
  if (!name) return;
  struct { const char* n; uint8_t op; } T[] = {
      {"on", OP_ON},           {"off", OP_OFF},           {"full", OP_FULL},       {"half", OP_HALF},
      {"sun", OP_WHITE},       {"night", OP_NIGHT},       {"up", OP_BRIGHT_UP},    {"down", OP_BRIGHT_DOWN},
      {"left", OP_WARMER},     {"right", OP_COOLER},      {"toggle", OP_TOGGLE},   {"bright_up", OP_BRIGHT_UP},
      {"bright_down", OP_BRIGHT_DOWN}, {"warmer", OP_WARMER}, {"cooler", OP_COOLER}, {"white", OP_WHITE}};
  // a_on .. d_off: zone 1-4
  if (name[0] >= 'a' && name[0] <= 'd' && name[1] == '_') {
    const char* rest = name + 2;
    if (!strcmp(rest, "on") || !strcmp(rest, "off")) {
      *op = !strcmp(rest, "on") ? OP_ON : OP_OFF;
      *zone = (uint8_t)(name[0] - 'a' + 1);
      return;
    }
  }
  for (const auto& t : T)
    if (!strcmp(name, t.n)) { *op = t.op; return; }
}

void unnamed(uint16_t cmd, char out[KEYNAME_LEN]) {
  char c[5];
  cmdText(cmd, c);
  snprintf(out, KEYNAME_LEN, "key_%s", c);
}

void Learner::reset() { memset(this, 0, sizeof *this); }

bool Learner::begin(const char* const* nm, size_t count) {
  reset();
  for (size_t k = 0; k < count && n < MAX_LEARN; k++) {
    if (!keyNameOk(nm[k])) continue;
    bool dup = false;
    for (uint8_t j = 0; j < n; j++) dup = dup || !strcmp(names[j], nm[k]);
    if (dup) continue;
    strncpy(names[n], nm[k], KEYNAME_LEN - 1);
    n++;
  }
  active = n > 0;
  return active;
}

uint8_t Learner::press(uint16_t c) {
  if (!active || i >= n) return LR_IDLE;
  taken[0] = 0;
  for (uint8_t j = 0; j < n; j++)
    if (have[j] && cmd[j] == c) {
      if (j == i) return LR_TAKEN;   // cannot be: the current one has none yet
      strncpy(taken, names[j], KEYNAME_LEN - 1);
      return LR_TAKEN;
    }
  cmd[i] = c;
  have[i] = true;
  i++;
  if (i >= n) { active = false; return LR_DONE; }
  return LR_NAMED;
}

void Learner::skip() {
  if (!active) return;
  if (++i >= n) active = false;
}

const char* Learner::current() const { return active && i < n ? names[i] : nullptr; }

}  // namespace rf002
}  // namespace lr
}  // namespace gw
