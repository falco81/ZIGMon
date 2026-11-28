// ZIGMon ESP32 Gateway - the logic of the ir and rf433 modules (see irrf_logic.h). Portable.
#include "irrf_logic.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core_pins.h"
#include "core_util.h"

namespace gw {
namespace irrf {

// ---- climate -----------------------------------------------------------------------------------------
namespace climate {

static const char* const kModes[N_MODES] = {"off", "cool", "heat", "dry", "fan", "auto"};
static const char* const kFans[N_FANS] = {"auto", "low", "medium", "high"};
static const char* const kSwings[N_SWINGS] = {"off", "on"};

static int find(const char* const* names, int n, const char* s) {
  if (!s) return -1;
  for (int i = 0; i < n; i++)
    if (strcmp(names[i], s) == 0) return i;
  return -1;
}

const char* modeName(int m) { return m >= 0 && m < N_MODES ? kModes[m] : "off"; }
int parseMode(const char* s) { return find(kModes, N_MODES, s); }
const char* fanName(int f) { return f >= 0 && f < N_FANS ? kFans[f] : "auto"; }
int parseFan(const char* s) { return find(kFans, N_FANS, s); }
const char* swingName(int s) { return s >= 0 && s < N_SWINGS ? kSwings[s] : "off"; }
int parseSwing(const char* s) { return find(kSwings, N_SWINGS, s); }

State defaults() { return State{false, M_COOL, T_DEFAULT, F_AUTO, S_OFF}; }

bool operator==(const State& a, const State& b) {
  return a.power == b.power && a.mode == b.mode && a.target == b.target && a.fan == b.fan && a.swing == b.swing;
}

const char* setAttr(State* s, const char* attr, const char* sval, bool isNum, double num, int8_t tMin, int8_t tMax) {
  if (!attr) return "attr: mode, target, fan or swing";
  if (strcmp(attr, "mode") == 0) {
    int m = parseMode(sval);
    if (m < 0) return "mode: off, cool, heat, dry, fan or auto";
    if (m == M_OFF) s->power = false;
    else { s->mode = (uint8_t)m; s->power = true; }
    return nullptr;
  }
  if (strcmp(attr, "target") == 0) {
    double v = num;
    if (!isNum) {
      if (!sval || !*sval) return "target: a number";
      char* end = nullptr;
      v = strtod(sval, &end);
      if (!end || *end) return "target: a number";
    }
    if (!(v == v)) return "target: a number";   // NaN
    long r = lround(v);
    static char why[40];
    if (r < tMin || r > tMax) {
      snprintf(why, sizeof why, "target: %d to %d °C", tMin, tMax);
      return why;
    }
    s->target = (int8_t)r;
    return nullptr;
  }
  if (strcmp(attr, "fan") == 0) {
    int f = parseFan(sval);
    if (f < 0) return "fan: auto, low, medium or high";
    s->fan = (uint8_t)f;
    return nullptr;
  }
  if (strcmp(attr, "swing") == 0) {
    int w = parseSwing(sval);
    if (w < 0 && sval && strcmp(sval, "true") == 0) w = S_ON;
    if (w < 0 && sval && strcmp(sval, "false") == 0) w = S_OFF;
    if (w < 0) return "swing: off or on";
    s->swing = (uint8_t)w;
    return nullptr;
  }
  return "attr: mode, target, fan or swing";
}

const char* action(State* s, const char* act) {
  if (act && strcmp(act, "on") == 0) { s->power = true; return nullptr; }
  if (act && strcmp(act, "off") == 0) { s->power = false; return nullptr; }
  return "action: on, off, set or resend";
}

bool needsSend(const State& a, const State& b) {
  if (a.power != b.power) return true;
  return b.power && a != b;
}

uint8_t crc8(const uint8_t* p, size_t n) {
  uint8_t c = 0;
  for (size_t i = 0; i < n; i++) {
    c ^= p[i];
    for (int k = 0; k < 8; k++) c = (uint8_t)(c & 0x80 ? (c << 1) ^ 0x07 : c << 1);
  }
  return c;
}

void encode(const State& s, uint8_t out[RECORD_LEN]) {
  out[0] = 1;
  out[1] = s.power ? 1 : 0;
  out[2] = s.mode;
  out[3] = (uint8_t)s.target;
  out[4] = s.fan;
  out[5] = s.swing;
  out[6] = crc8(out, 6);
}

bool decode(const uint8_t* in, size_t len, State* s) {
  if (!in || len != RECORD_LEN || in[0] != 1 || crc8(in, 6) != in[6]) return false;
  State r{in[1] == 1, in[2], (int8_t)in[3], in[4], in[5]};
  if (in[1] > 1 || r.mode == M_OFF || r.mode >= N_MODES || r.fan >= N_FANS || r.swing >= N_SWINGS) return false;
  if (r.target < 10 || r.target > 35) return false;
  *s = r;
  return true;
}

}  // namespace climate

// ---- settings -----------------------------------------------------------------------------------------

IrSettings irDefaults() { return IrSettings{false, -1, -1, KHZ_DEFAULT, false}; }

const char* checkIr(const IrSettings& s) {
  if (s.khz < 30 || s.khz > 56) return "carrier: 30 to 56 kHz";
  if (s.txPin >= 0 && s.txPin == s.rxPin) return "recv_pin: the same GPIO as send_pin";
  if (s.enabled && s.txPin < 0 && s.rxPin < 0) return "send_pin: set a send or a receive GPIO first";
  return nullptr;
}

const char* radioName(int r) { return r == R_OOK ? "ook" : "cc1101"; }
int parseRadio(const char* s) {
  if (!s) return -1;
  if (strcmp(s, "cc1101") == 0) return R_CC1101;
  if (strcmp(s, "ook") == 0) return R_OOK;
  return -1;
}

RfSettings rfDefaults() { return RfSettings{false, R_CC1101, -1, -1, -1, -1, -1, -1, -1, -1, 433920, 10, true}; }

bool cc1101FreqOk(uint32_t k) {
  return (k >= 300000 && k <= 348000) || (k >= 387000 && k <= 464000) || (k >= 779000 && k <= 928000);
}

size_t rfPins(const RfSettings& s, int8_t pins[8], const char* roles[8], bool inputs[8]) {
  size_t n = 0;
  auto add = [&](int8_t p, const char* r, bool in) {
    pins[n] = p;
    roles[n] = r;
    inputs[n] = in;
    n++;
  };
  if (s.radio == R_CC1101) {
    add(s.sck, "SCK", false);
    add(s.miso, "MISO", true);
    add(s.mosi, "MOSI", false);
    add(s.csn, "CSN", false);
    add(s.gdo0, "GDO0", false);
    add(s.gdo2, "GDO2", true);
  } else {
    add(s.txPin, "transmitter", false);
    add(s.rxPin, "receiver", true);
  }
  return n;
}

const char* checkRf(const RfSettings& s, char* buf, size_t cap) {
  if (s.radio > R_OOK) return "radio: cc1101 or ook";
  if (s.freqKhz < 300000 || s.freqKhz > 928000) return "freq_khz: 300000 to 928000 (kHz)";
  if (s.radio == R_CC1101 && !cc1101FreqOk(s.freqKhz))
    return "freq_khz: the CC1101 tunes 300-348, 387-464 and 779-928 MHz";
  if (s.repeat < 1 || s.repeat > 30) return "repeat: 1 to 30";
  int8_t p[8];
  const char* r[8];
  bool in[8];
  size_t n = rfPins(s, p, r, in);
  if (pins::duplicate(p, r, n, buf, cap)) return buf;
  if (!s.enabled) return nullptr;
  if (s.radio == R_CC1101) {
    if (s.sck < 0) return "sck: the CC1101 needs SCK, MISO, MOSI, CSN and GDO0";
    if (s.miso < 0) return "miso: the CC1101 needs SCK, MISO, MOSI, CSN and GDO0";
    if (s.mosi < 0) return "mosi: the CC1101 needs SCK, MISO, MOSI, CSN and GDO0";
    if (s.csn < 0) return "csn: the CC1101 needs SCK, MISO, MOSI, CSN and GDO0";
    if (s.gdo0 < 0) return "gdo0: the CC1101 needs SCK, MISO, MOSI, CSN and GDO0";
  } else if (s.txPin < 0 && s.rxPin < 0) {
    return "tx_pin: set the transmitter's or the receiver's GPIO (or both)";
  }
  return nullptr;
}

// ---- matching ---------------------------------------------------------------------------------------------

uint32_t rfKey(const RfCode& c) { return c.value ^ ((uint32_t)c.bits << 24) ^ ((uint32_t)c.proto << 16) ^ 0x9E3779B9u; }

Hit match(const RfEntry* e, size_t n, const RfCode& rx, size_t* index) {
  for (size_t i = 0; i < n; i++) {
    if (rfSame(e[i].on, rx)) {
      *index = i;
      return e[i].kind == RK_SWITCH ? H_ON : e[i].kind == RK_SENSOR ? H_SENSOR : H_BUTTON;
    }
    if (e[i].kind == RK_SWITCH && rfSame(e[i].off, rx)) {
      *index = i;
      return H_OFF;
    }
  }
  return H_NONE;
}

bool looksLikePair(const RfCode& a, const RfCode& b) {
  if (a.proto != b.proto || a.bits != b.bits || a.value == b.value) return false;
  uint32_t x = a.value ^ b.value;
  int d = 0;
  while (x) { d += (int)(x & 1); x >>= 1; }
  return d <= 4;
}

// ---- ids and lines ---------------------------------------------------------------------------------------

void makeId(const char* name, char out[ID_LEN]) {
  size_t n = 0;
  bool under = false;
  for (const unsigned char* p = (const unsigned char*)(name ? name : ""); *p && n < ID_LEN - 1; p++) {
    char c = (char)*p;
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      out[n++] = c;
      under = false;
    } else if (n && !under && *p < 0x80) {
      out[n++] = '_';
      under = true;
    }
  }
  while (n && out[n - 1] == '_') n--;
  out[n] = 0;
  if (!n) copyStr(out, ID_LEN, "item");
}

size_t splitLine(char* line, char** parts, size_t max) {
  size_t n = 0;
  char* t = line;
  while (n < max) {
    char* e = strchr(t, '|');
    if (e) *e = 0;
    while (*t == ' ' || *t == '\t') t++;
    char* end = t + strlen(t);
    while (end > t && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
    parts[n++] = t;
    if (!e) break;
    t = e + 1;
  }
  return n;
}

static bool nameOk(const char* s, size_t cap) { return s && *s && strlen(s) < cap && isCleanText(s, cap - 1); }

static bool idPart(const char* given, const char* name, char out[ID_LEN], const char** why) {
  if (given && *given) {
    if (!idOk(given)) { *why = "id: a-z, 0-9 and _, at most 16"; return false; }
    copyStr(out, ID_LEN, given);
  } else {
    makeId(name, out);
  }
  return true;
}

bool parseUnitLine(const char* line, AcUnit* u, const char** why) {
  const char* dummy;
  if (!why) why = &dummy;
  memset(u, 0, sizeof *u);
  u->model = -1;
  u->tMin = climate::T_MIN;
  u->tMax = climate::T_MAX;
  char buf[160];
  if (!line || !copyStr(buf, sizeof buf, line)) { *why = "id | name | PROTOCOL | model"; return false; }
  char* p[6];
  size_t n = splitLine(buf, p, 6);
  if (n < 3 || n > 4) { *why = "id | name | PROTOCOL | model"; return false; }
  if (!nameOk(p[1], NAME_LEN)) { *why = "name: 1-32 characters"; return false; }
  copyStr(u->name, sizeof u->name, p[1]);
  if (!idPart(p[0], p[1], u->id, why)) return false;
  if (!protoNameOk(p[2])) { *why = "protocol: as the library names it (GREE, DAIKIN, MIDEA, ...)"; return false; }
  copyStr(u->proto, sizeof u->proto, p[2]);
  if (n == 4 && *p[3]) {
    char* end = nullptr;
    long m = strtol(p[3], &end, 10);
    if (*end || m < -1 || m > 99) { *why = "model: -1 (default) or the library's model number"; return false; }
    u->model = (int16_t)m;
  }
  return true;
}

void unitLine(const AcUnit& u, char* out, size_t cap) {
  if (u.model >= 0) snprintf(out, cap, "%s | %s | %s | %d", u.id, u.name, u.proto, u.model);
  else snprintf(out, cap, "%s | %s | %s", u.id, u.name, u.proto);
}

size_t encodeUnit(const AcUnit& u, uint8_t* out, size_t cap) {
  size_t li = strnlen(u.id, ID_LEN - 1), ln = strnlen(u.name, NAME_LEN - 1), lp = strnlen(u.proto, PROTO_LEN - 1);
  size_t need = 5 + 3 + li + ln + lp;
  if (need > cap) return 0;
  size_t k = 0;
  out[k++] = 1;
  out[k++] = (uint8_t)((uint16_t)u.model & 0xFF);
  out[k++] = (uint8_t)((uint16_t)u.model >> 8);
  out[k++] = (uint8_t)u.tMin;
  out[k++] = (uint8_t)u.tMax;
  out[k++] = (uint8_t)li; memcpy(out + k, u.id, li); k += li;
  out[k++] = (uint8_t)ln; memcpy(out + k, u.name, ln); k += ln;
  out[k++] = (uint8_t)lp; memcpy(out + k, u.proto, lp); k += lp;
  return k;
}

bool decodeUnit(const uint8_t* in, size_t len, AcUnit* u) {
  memset(u, 0, sizeof *u);
  if (!in || len < 8 || in[0] != 1) return false;
  u->model = (int16_t)(in[1] | (in[2] << 8));
  u->tMin = (int8_t)in[3];
  u->tMax = (int8_t)in[4];
  size_t k = 5;
  char* dst[3] = {u->id, u->name, u->proto};
  size_t caps[3] = {ID_LEN, NAME_LEN, PROTO_LEN};
  for (int i = 0; i < 3; i++) {
    if (k >= len) return false;
    size_t l = in[k++];
    if (l >= caps[i] || k + l > len) return false;
    memcpy(dst[i], in + k, l);
    dst[i][l] = 0;
    k += l;
  }
  return k == len && idOk(u->id) && *u->name && protoNameOk(u->proto) && u->tMin >= 10 && u->tMax <= 35 &&
         u->tMin < u->tMax && u->model >= -1;
}

bool parseButtonLine(const char* line, IrButton* b, bool* keep, const char** why) {
  const char* dummy;
  if (!why) why = &dummy;
  memset(b, 0, sizeof *b);
  *keep = false;
  char buf[720];
  if (!line || !copyStr(buf, sizeof buf, line)) { *why = "id | name | remote | code"; return false; }
  char* p[5];
  size_t n = splitLine(buf, p, 5);
  if (n != 4) { *why = "id | name | remote | code"; return false; }
  if (!nameOk(p[1], NAME_LEN)) { *why = "name: 1-32 characters"; return false; }
  copyStr(b->name, sizeof b->name, p[1]);
  if (!idPart(p[0], p[1], b->id, why)) return false;
  if (*p[2] && (strlen(p[2]) >= GROUP_LEN || !isCleanText(p[2], GROUP_LEN - 1))) { *why = "remote: at most 24 characters"; return false; }
  copyStr(b->remote, sizeof b->remote, p[2]);
  return parseCode(p[3], &b->code, keep, why);
}

void buttonLine(const IrButton& b, char* out, size_t cap) {
  char code[128];
  if (b.code.kind == K_STATE && b.code.len > 40) {
    // a long state would make the line long: kept like a raw code
    snprintf(code, sizeof code, "raw:%u:#state", (unsigned)b.code.khz);
  } else {
    codeText(b.code, code, sizeof code);
  }
  snprintf(out, cap, "%s | %s | %s | %s", b.id, b.name, b.remote, code);
}

bool parseRfLine(const char* line, RfEntry* e, const char** why) {
  const char* dummy;
  if (!why) why = &dummy;
  memset(e, 0, sizeof *e);
  char buf[160];
  if (!line || !copyStr(buf, sizeof buf, line)) { *why = "id | name | button|switch|sensor | code ..."; return false; }
  char* p[6];
  size_t n = splitLine(buf, p, 6);
  if (n < 4) { *why = "id | name | button|switch|sensor | code ..."; return false; }
  if (!nameOk(p[1], NAME_LEN)) { *why = "name: 1-32 characters"; return false; }
  copyStr(e->name, sizeof e->name, p[1]);
  if (!idPart(p[0], p[1], e->id, why)) return false;
  int k = rfParseKind(p[2]);
  if (k < 0) { *why = "kind: button, switch or sensor"; return false; }
  e->kind = (uint8_t)k;
  if (!rfParse(p[3], &e->on, why)) return false;
  if (k == RK_BUTTON) {
    if (n != 4) { *why = "a button: id | name | button | code"; return false; }
  } else if (k == RK_SWITCH) {
    if (n != 5) { *why = "a switch: id | name | switch | on code | off code"; return false; }
    if (!rfParse(p[4], &e->off, why)) return false;
    if (rfSame(e->on, e->off)) { *why = "a switch needs two different codes"; return false; }
  } else {
    if (n > 5) { *why = "a sensor: id | name | sensor | code | hold s"; return false; }
    e->holdS = HOLD_DEFAULT_S;
    if (n == 5 && *p[4]) {
      uint32_t h = 0;
      char hb[12];
      copyStr(hb, sizeof hb, p[4]);
      size_t l = strlen(hb);
      if (l && hb[l - 1] == 's') hb[l - 1] = 0;
      if (!parseU32(hb, &h) || h < 1 || h > HOLD_MAX_S) { *why = "hold: 1 to 3600 s"; return false; }
      e->holdS = (uint16_t)h;
    }
  }
  return true;
}

void rfLine(const RfEntry& e, char* out, size_t cap) {
  char a[24], b[24];
  rfText(e.on, a, sizeof a);
  if (e.kind == RK_SWITCH) {
    rfText(e.off, b, sizeof b);
    snprintf(out, cap, "%s | %s | switch | %s | %s", e.id, e.name, a, b);
  } else if (e.kind == RK_SENSOR) {
    snprintf(out, cap, "%s | %s | sensor | %s | %u", e.id, e.name, a, (unsigned)e.holdS);
  } else {
    snprintf(out, cap, "%s | %s | button | %s", e.id, e.name, a);
  }
}

}  // namespace irrf
}  // namespace gw
