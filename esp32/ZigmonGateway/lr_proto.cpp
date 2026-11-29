// ZIGMon ESP32 Gateway - the Light remotes radio formats (see lr_proto.h). Portable.
#include "lr_proto.h"

#include <string.h>

namespace gw {
namespace lr {

uint8_t rev8(uint8_t b) {
  b = (uint8_t)(((b & 0xF0) >> 4) | ((b & 0x0F) << 4));
  b = (uint8_t)(((b & 0xCC) >> 2) | ((b & 0x33) << 2));
  b = (uint8_t)(((b & 0xAA) >> 1) | ((b & 0x55) << 1));
  return b;
}

uint16_t crcPl(const uint8_t* p, size_t n) {
  uint16_t s = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    uint8_t b = p[i];
    for (int k = 0; k < 8; k++) {
      s = ((b ^ s) & 1) ? (uint16_t)((s >> 1) ^ 0x8408) : (uint16_t)(s >> 1);
      b >>= 1;
    }
  }
  return s;
}

static inline int bitAt(const uint8_t* p, size_t i) { return (p[i >> 3] >> (7 - (i & 7))) & 1; }

uint16_t crcEsbBits(const uint8_t* p, size_t bits) {
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < bits; i++) {
    int top = (c >> 15) & 1;
    c = (uint16_t)(c << 1);
    if (top ^ bitAt(p, i)) c ^= 0x1021;
  }
  return c;
}

// ---- families ------------------------------------------------------------------------------------
namespace {
const char* const NAMES[P_COUNT] = {"none", "milight_rgb_cct", "milight_rgbw", "milight_cct", "milight_fut089",
                                    "milight_fut091", "milight_rgb", "ble_lamp", "raw", "rf002"};
const char* const LABELS[P_COUNT] = {"None", "Mi-Light RGB+CCT (FUT092/FUT096)", "Mi-Light RGBW (FUT095 style)",
                                     "Mi-Light CCT (FUT007/FUT091 v1)", "Mi-Light 8 zones (FUT089)",
                                     "Mi-Light CCT v2 (FUT091)", "Mi-Light RGB",
                                     "BLE lamp (LampSmart / FanLamp / ZhiJia style)", "Learned keys (raw)",
                                     "IKK / EYLM SN-RF002 (receive only)"};
const Radio RADIOS[N_RADIOS] = {
    {0x7236, 0x1809, {70, 39, 8}, 9},   // V2: rgb_cct, fut089, fut091
    {0x147A, 0x258B, {9, 40, 71}, 7},   // rgbw
    {0x050A, 0x55AA, {4, 39, 74}, 7},   // cct
    {0x9AAB, 0xBCCD, {3, 38, 73}, 6},   // rgb
};
const uint8_t RADIO_PROTO[N_RADIOS] = {P_RGB_CCT, P_RGBW, P_CCT, P_RGB};

// The V1 type bytes and the V2 type byte (byte 1)
const uint8_t T_RGBW = 0xB0, T_CCT = 0x5A, T_RGB = 0xA4;
const uint8_t T_V2_RGB_CCT = 0x20, T_V2_FUT091 = 0x21, T_V2_FUT089 = 0x25;

// rgbw keys: on/off per zone (0 = all) 0x01 + 2z / 0x02 + 2z; "held" adds 0x10 (white / night)
const uint8_t W_SPEED_UP = 0x0B, W_SPEED_DOWN = 0x0C, W_MODE = 0x0D, W_BRIGHT = 0x0E, W_COLOR = 0x0F, HELD = 0x10;
// cct keys
const uint8_t C_ON[5] = {0x05, 0x08, 0x0D, 0x07, 0x02};
const uint8_t C_OFF[5] = {0x09, 0x0B, 0x03, 0x0A, 0x06};
const uint8_t C_DOWN = 0x04, C_UP = 0x0C, C_COOLER = 0x0E, C_WARMER = 0x0F;
// rgb keys
const uint8_t R_OFF = 0x01, R_ON = 0x02, R_UP = 0x03, R_DOWN = 0x04, R_SPEED_UP = 0x05, R_SPEED_DOWN = 0x06,
              R_MODE = 0x07, R_COLOR = 0x00;
// V2 commands and arguments
const uint8_t V_STATUS = 0x01, V_COLOR = 0x02, V_KELVIN = 0x03, V_SAT = 0x04, V_BRIGHT = 0x05, V_MODE = 0x06;
const uint8_t VA_ON = 0x01, VA_OFF = 0x06, VA_NIGHT = 0x05, VA_SPEED_UP = 0x0A, VA_SPEED_DOWN = 0x0B;
const uint8_t VO_COLOR = 0x5F, VO_KELVIN = 0x94, VO_SAT = 0x0D, VO_BRIGHT = 0x8F;

// The V2 offsets: a row per packet byte 1-8, a column per (byte 0 mod 4)
const uint8_t V2_OFFSETS[8][4] = {
    {0x45, 0x1F, 0x14, 0x5C}, {0x2B, 0xC9, 0xE3, 0x11}, {0xEE, 0xDE, 0x0B, 0xAA}, {0xAF, 0x03, 0x1D, 0xF3},
    {0x1A, 0xE2, 0xF0, 0xD1}, {0x04, 0xD8, 0x71, 0x42}, {0xAF, 0x04, 0xDD, 0x07}, {0x61, 0x13, 0x38, 0x64}};
const uint8_t V2_JUMP_START = 0x54;   // keys 0x54-0x57 add 0x80 to the offsets

uint8_t v2Offset(size_t byte, uint8_t key) {
  uint8_t o = V2_OFFSETS[byte - 1][key % 4];
  if (key >= V2_JUMP_START && key <= V2_JUMP_START + 3) o = (uint8_t)(o + 0x80);
  return o;
}
inline uint8_t encB(uint8_t b, uint8_t s1, uint8_t xk, uint8_t s2) { return (uint8_t)(((uint8_t)(b + s1) ^ xk) + s2); }
inline uint8_t decB(uint8_t b, uint8_t s1, uint8_t xk, uint8_t s2) { return (uint8_t)(((uint8_t)(b - s2) ^ xk) - s1); }

const uint8_t XN297[] = {0xe3, 0xb1, 0x4b, 0xea, 0x85, 0xbc, 0xe5, 0x66, 0x0d, 0xae, 0x8c, 0x88, 0x12,
                         0x69, 0xee, 0x1f, 0xc7, 0x62, 0x97, 0xd5, 0x0b, 0x79, 0xca, 0xcc, 0x1b, 0x5d,
                         0x19, 0x10, 0x24, 0xd3, 0xdc, 0x3f, 0x8e, 0xc5, 0x2f, 0xaa, 0x16, 0xf3, 0x95};

const char* const OPS[OP_COUNT] = {"none", "on", "off", "toggle", "bright", "bright_up", "bright_down", "ct", "warmer",
                                   "cooler", "hue", "sat", "night", "white", "mode", "speed_up", "speed_down", "full",
                                   "half", "pair", "unpair"};

int clampI(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
uint8_t v2Type(int p) { return p == P_FUT089 ? T_V2_FUT089 : p == P_FUT091 ? T_V2_FUT091 : T_V2_RGB_CCT; }

// hue 0-359 <-> the rgbw/rgb colour byte (0xB0 is red, the byte runs the colour wheel backwards)
uint8_t wColor(int hue) { return (uint8_t)(0xB0 - (clampI(hue, 0, 359) * 256 + 180) / 360); }
int wHue(uint8_t c) { return (((uint8_t)(0xB0 - c)) * 360 + 128) / 256 % 360; }
// brightness 0-100 <-> rgbw's 5-bit code (0..25 rotated: 16 is the lowest, 23 the highest)
uint8_t wBright(int pct) { int x = (clampI(pct, 0, 100) * 25 + 50) / 100; return (uint8_t)(((31 - x) + 17) % 32); }
int wPct(uint8_t code) { int x = (48 - (code & 31)) % 32; return x > 25 ? -1 : (x * 100 + 12) / 25; }
// the V2 kelvin argument's 0-100 runs warm (0) to cold (100)
int ctPct(int mired) { return (MIRED_MAX - clampI(mired, MIRED_MIN, MIRED_MAX)) * 100 / (MIRED_MAX - MIRED_MIN); }
int ctMired(int pct) { return MIRED_MAX - clampI(pct, 0, 100) * (MIRED_MAX - MIRED_MIN) / 100; }

}  // namespace

const char* protoName(int p) { return p >= 0 && p < P_COUNT ? NAMES[p] : "none"; }
const char* protoLabel(int p) { return p >= 0 && p < P_COUNT ? LABELS[p] : "None"; }
int parseProto(const char* s) {
  if (!s) return -1;
  for (int i = 1; i < P_COUNT; i++)
    if (strcmp(s, NAMES[i]) == 0) return i;
  return -1;
}
bool isMilight(int p) { return p >= P_RGB_CCT && p <= P_RGB; }

const Radio* radioOf(int p) {
  switch (p) {
    case P_RGB_CCT: case P_FUT089: case P_FUT091: return &RADIOS[0];
    case P_RGBW: return &RADIOS[1];
    case P_CCT: return &RADIOS[2];
    case P_RGB: return &RADIOS[3];
    default: return nullptr;
  }
}
const Radio* radioAt(int i) { return i >= 0 && i < N_RADIOS ? &RADIOS[i] : nullptr; }
int radioProtoAt(int i) { return i >= 0 && i < N_RADIOS ? (int)RADIO_PROTO[i] : (int)P_NONE; }

Caps capsOf(int p) {
  Caps c;
  memset(&c, 0, sizeof c);
  c.zones = 4;
  switch (p) {
    case P_RGB_CCT: c.brightAbs = c.ct = c.ctAbs = c.color = c.sat = c.night = c.white = c.modes = true; break;
    case P_FUT089: c.zones = 8; c.brightAbs = c.ct = c.ctAbs = c.color = c.sat = c.night = c.white = c.modes = true; break;
    case P_FUT091: c.brightAbs = c.ct = c.ctAbs = c.night = true; break;
    case P_RGBW: c.brightAbs = c.color = c.night = c.white = c.modes = true; break;
    case P_CCT: c.ct = c.night = true; break;
    case P_RGB: c.zones = 1; c.color = c.modes = true; break;
    case P_BLE: c.zones = 4; c.brightAbs = c.ct = c.ctAbs = c.night = true; break;
    case P_RAW: c.zones = 8; break;
    case P_RF002: c.zones = 4; break;   // its keys A-D: four groups
    default: c.zones = 0; break;
  }
  return c;
}

// ---- PL1167 on an nRF24 ---------------------------------------------------------------------------
void plAddress(const Radio& r, uint8_t out[5]) {
  // on the air: sync0 low, sync0 high, sync3 low, sync3 high, each LSB first = reversed for the nRF24
  uint8_t air[4] = {rev8((uint8_t)(r.sync0 & 0xFF)), rev8((uint8_t)(r.sync0 >> 8)), rev8((uint8_t)(r.sync3 & 0xFF)),
                    rev8((uint8_t)(r.sync3 >> 8))};
  for (int i = 0; i < 4; i++) out[i] = air[3 - i];   // the register is least significant byte first
  out[4] = 0;
}

size_t plFrameLen(const Radio& r) { return (size_t)r.len + 4; }

size_t plWrap(const Radio& r, const uint8_t* pkt, uint8_t* out, size_t cap) {
  size_t n = plFrameLen(r);
  if (cap < n || r.len > 26) return 0;
  uint8_t b[32];
  b[0] = r.len;
  memcpy(b + 1, pkt, r.len);
  uint16_t c = crcPl(b, (size_t)r.len + 1);
  b[r.len + 1] = (uint8_t)(c & 0xFF);
  b[r.len + 2] = (uint8_t)(c >> 8);
  size_t nb = (size_t)r.len + 3;
  uint8_t trailer = (r.sync3 & 0x8000) ? 0x0A : 0x05;   // 0101 or 1010, unlike the last sync bit
  for (size_t k = 0; k < n; k++) {
    uint8_t lo = k == 0 ? trailer : (uint8_t)(b[k - 1] >> 4);
    uint8_t hi = k < nb ? (uint8_t)(b[k] << 4) : 0;
    out[k] = rev8((uint8_t)(lo | hi));
  }
  return n;
}

bool plUnwrap(const Radio& r, const uint8_t* rx, size_t n, uint8_t* pkt) {
  size_t need = plFrameLen(r);
  if (n < need) return false;
  uint8_t b[32];
  size_t nb = (size_t)r.len + 3;
  for (size_t k = 0; k < nb; k++) b[k] = (uint8_t)((rev8(rx[k]) >> 4) | (rev8(rx[k + 1]) << 4));
  if (b[0] != r.len) return false;
  uint16_t c = crcPl(b, (size_t)r.len + 1);
  if ((uint8_t)(c & 0xFF) != b[r.len + 1] || (uint8_t)(c >> 8) != b[r.len + 2]) return false;
  memcpy(pkt, b + 1, r.len);
  return true;
}

// ---- V2 scrambling -----------------------------------------------------------------------------------
uint8_t v2XorKey(uint8_t key) {
  uint8_t shift = (key & 0x0F) < 0x04 ? 0 : 1;
  uint8_t x = (uint8_t)((((key & 0xF0) >> 4) + shift + 6) % 8);
  uint8_t msn = (uint8_t)((((4 + x) ^ 1) & 0x0F) << 4);
  uint8_t lsn = (uint8_t)((((key & 0x0F) + 4) ^ 2) & 0x0F);
  return (uint8_t)(msn | lsn);
}

void v2Encode(uint8_t p[9]) {
  uint8_t xk = v2XorKey(p[0]);
  uint8_t sum = xk;
  for (size_t i = 1; i <= 7; i++) {
    sum = (uint8_t)(sum + p[i]);
    p[i] = encB(p[i], 0, xk, v2Offset(i, p[0]));
  }
  p[8] = encB(sum, 2, xk, v2Offset(8, p[0]));
}

bool v2Decode(uint8_t p[9]) {
  uint8_t xk = v2XorKey(p[0]);
  uint8_t sum = xk;
  for (size_t i = 1; i <= 7; i++) {
    p[i] = decB(p[i], 0, xk, v2Offset(i, p[0]));
    sum = (uint8_t)(sum + p[i]);
  }
  p[8] = decB(p[8], 2, xk, v2Offset(8, p[0]));
  return p[8] == sum;
}

// ---- packets -------------------------------------------------------------------------------------------
static size_t plainBytes(const Msg& m, uint8_t* o) {
  uint8_t h = (uint8_t)(m.id >> 8), l = (uint8_t)(m.id & 0xFF);
  switch (m.proto) {
    case P_RGBW:
      o[0] = T_RGBW; o[1] = h; o[2] = l; o[3] = m.arg2; o[4] = (uint8_t)(((m.arg & 31) << 3) | (m.zone & 7));
      o[5] = m.cmd; o[6] = m.seq;
      return 7;
    case P_CCT:
      o[0] = T_CCT; o[1] = h; o[2] = l; o[3] = m.zone; o[4] = m.cmd; o[5] = m.seq; o[6] = m.seq;
      return 7;
    case P_RGB:
      o[0] = T_RGB; o[1] = h; o[2] = l; o[3] = m.arg2; o[4] = m.cmd; o[5] = m.seq;
      return 6;
    case P_RGB_CCT: case P_FUT089: case P_FUT091:
      o[0] = m.key; o[1] = v2Type(m.proto); o[2] = h; o[3] = l; o[4] = m.cmd; o[5] = m.arg; o[6] = m.seq; o[7] = m.zone;
      o[8] = 0;
      return 9;
    default:
      return 0;
  }
}

size_t encode(const Msg& m, uint8_t* out, size_t cap) {
  uint8_t o[9];
  size_t n = plainBytes(m, o);
  if (!n || cap < n) return 0;
  if (n == 9) v2Encode(o);
  memcpy(out, o, n);
  return n;
}

size_t encodeLike(const Msg& m, const uint8_t* tmpl, size_t tlen, uint8_t* out, size_t cap) {
  uint8_t o[9];
  size_t n = plainBytes(m, o);
  if (!n || cap < n) return 0;
  if (tmpl && tlen == n && tmpl[0] == o[0]) {
    // what the real remote put where this description only guesses: the colour and the brightness
    // a command does not set (it repeats the last ones), and how the cct's last byte follows the
    // sequence
    if (m.proto == P_RGBW) {
      if ((m.cmd & 0x0F) != W_COLOR) o[3] = tmpl[3];
      if ((m.cmd & 0x0F) != W_BRIGHT) o[4] = (uint8_t)((tmpl[4] & 0xF8) | (o[4] & 7));
    } else if (m.proto == P_RGB) {
      if (m.cmd != R_COLOR) o[3] = tmpl[3];
    } else if (m.proto == P_CCT) {
      o[6] = (uint8_t)(o[5] + (uint8_t)(tmpl[6] - tmpl[5]));
    }
  }
  if (n == 9) v2Encode(o);
  memcpy(out, o, n);
  return n;
}

bool decode(const uint8_t* pkt, size_t n, Msg* m) {
  memset(m, 0, sizeof *m);
  if (n == 7 && pkt[0] == T_RGBW) {
    m->proto = P_RGBW; m->id = (uint16_t)((pkt[1] << 8) | pkt[2]); m->arg2 = pkt[3]; m->arg = (uint8_t)(pkt[4] >> 3);
    m->zone = (uint8_t)(pkt[4] & 7); m->cmd = pkt[5]; m->seq = pkt[6];
    return m->zone <= 4;
  }
  if (n == 7 && pkt[0] == T_CCT) {
    m->proto = P_CCT; m->id = (uint16_t)((pkt[1] << 8) | pkt[2]); m->zone = pkt[3]; m->cmd = pkt[4]; m->seq = pkt[5];
    return m->zone <= 4;
  }
  if (n == 6 && pkt[0] == T_RGB) {
    m->proto = P_RGB; m->id = (uint16_t)((pkt[1] << 8) | pkt[2]); m->arg2 = pkt[3]; m->cmd = pkt[4]; m->seq = pkt[5];
    return true;
  }
  if (n == 9) {
    uint8_t p[9];
    memcpy(p, pkt, 9);
    if (!v2Decode(p)) return false;
    if (p[1] == T_V2_RGB_CCT) m->proto = P_RGB_CCT;
    else if (p[1] == T_V2_FUT089) m->proto = P_FUT089;
    else if (p[1] == T_V2_FUT091) m->proto = P_FUT091;
    else return false;
    m->key = p[0]; m->id = (uint16_t)((p[2] << 8) | p[3]); m->cmd = p[4]; m->arg = p[5]; m->seq = p[6]; m->zone = p[7];
    return m->zone <= (m->proto == P_FUT089 ? 8 : 4);
  }
  return false;
}

// ---- what a key means ----------------------------------------------------------------------------------
const char* opName(int op) { return op >= 0 && op < OP_COUNT ? OPS[op] : "none"; }
int parseOp(const char* s) {
  if (!s) return -1;
  for (int i = 0; i < OP_COUNT; i++)
    if (strcmp(s, OPS[i]) == 0) return i;
  return -1;
}

bool interpret(const Msg& m, Key* k) {
  k->op = OP_NONE;
  k->zone = m.zone;
  k->value = 0;
  switch (m.proto) {
    case P_RGBW: {
      uint8_t c = m.cmd & 0x0F, held = m.cmd & HELD;
      if (c >= 0x01 && c <= 0x0A) {
        k->zone = (uint8_t)((c - 1) / 2);
        bool on = (c & 1) == 1;
        k->op = held ? (on ? OP_WHITE : OP_NIGHT) : (on ? OP_ON : OP_OFF);
      } else if (c == W_BRIGHT) {
        int p = wPct(m.arg);
        if (p < 0) return false;
        k->op = OP_BRIGHT; k->value = (int16_t)p;
      } else if (c == W_COLOR) {
        k->op = OP_HUE; k->value = (int16_t)wHue(m.arg2);
      } else if (c == W_MODE) {
        k->op = OP_MODE;
      } else if (c == W_SPEED_UP) {
        k->op = OP_SPEED_UP;
      } else if (c == W_SPEED_DOWN) {
        k->op = OP_SPEED_DOWN;
      }
      break;
    }
    case P_CCT: {
      uint8_t c = m.cmd & 0x0F, held = m.cmd & HELD;
      for (uint8_t z = 0; z < 5; z++) {
        if (c == C_ON[z]) { k->zone = z; k->op = held ? OP_FULL : OP_ON; }
        if (c == C_OFF[z]) { k->zone = z; k->op = held ? OP_NIGHT : OP_OFF; }
      }
      if (c == C_UP) k->op = OP_BRIGHT_UP;
      else if (c == C_DOWN) k->op = OP_BRIGHT_DOWN;
      else if (c == C_COOLER) k->op = OP_COOLER;
      else if (c == C_WARMER) k->op = OP_WARMER;
      break;
    }
    case P_RGB:
      k->zone = 0;
      if (m.cmd == R_ON) k->op = OP_ON;
      else if (m.cmd == R_OFF) k->op = OP_OFF;
      else if (m.cmd == R_UP) k->op = OP_BRIGHT_UP;
      else if (m.cmd == R_DOWN) k->op = OP_BRIGHT_DOWN;
      else if (m.cmd == R_MODE) k->op = OP_MODE;
      else if (m.cmd == R_SPEED_UP) k->op = OP_SPEED_UP;
      else if (m.cmd == R_SPEED_DOWN) k->op = OP_SPEED_DOWN;
      else if (m.cmd == R_COLOR) { k->op = OP_HUE; k->value = (int16_t)wHue(m.arg2); }
      break;
    case P_RGB_CCT: case P_FUT089: case P_FUT091: {
      uint8_t a = m.arg;
      if (m.cmd == V_STATUS) {
        k->op = a == VA_ON ? OP_ON : a == VA_OFF ? OP_OFF : a == VA_NIGHT ? OP_NIGHT : a == VA_SPEED_UP ? OP_SPEED_UP
                : a == VA_SPEED_DOWN ? OP_SPEED_DOWN : OP_NONE;
      } else if (m.cmd == V_COLOR) {
        k->op = OP_HUE; k->value = (int16_t)(((uint8_t)(a - VO_COLOR)) * 360 / 256);
      } else if (m.cmd == V_KELVIN) {
        int p = (uint8_t)(a - VO_KELVIN);
        if (p > 100) return false;
        k->op = OP_CT; k->value = (int16_t)ctMired(p);
      } else if (m.cmd == V_SAT) {
        int p = (uint8_t)(a - VO_SAT);
        if (p > 100) return false;
        k->op = OP_SAT; k->value = (int16_t)p;
      } else if (m.cmd == V_BRIGHT) {
        int p = (uint8_t)(a - VO_BRIGHT);
        if (p > 100) return false;
        k->op = OP_BRIGHT; k->value = (int16_t)p;
      } else if (m.cmd == V_MODE) {
        k->op = OP_MODE; k->value = a;
      }
      break;
    }
    default:
      return false;
  }
  return k->op != OP_NONE;
}

size_t plan(int p, uint16_t id, uint8_t zone, uint8_t op, int value, int from, uint8_t* seq, Msg* out, size_t cap) {
  if (!isMilight(p) || !cap) return 0;
  Caps c = capsOf(p);
  if (zone > c.zones) return 0;
  size_t n = 0;
  auto add = [&](uint8_t cmd, uint8_t arg, uint8_t arg2) {
    if (n >= cap) return;
    Msg& m = out[n++];
    memset(&m, 0, sizeof m);
    m.proto = (uint8_t)p; m.id = id; m.zone = zone; m.cmd = cmd; m.arg = arg; m.arg2 = arg2;
    m.seq = (*seq)++;
    m.key = (uint8_t)(0x80 | (m.seq & 0x7F));   // V2: a key byte per packet, as a remote changes it
  };
  // relative brightness on a family that sets it directly: the value from the assumed one
  if ((op == OP_BRIGHT_UP || op == OP_BRIGHT_DOWN) && c.brightAbs) {
    value = clampI((from < 0 ? 50 : from) + (op == OP_BRIGHT_UP ? 10 : -10), 0, 100);
    op = OP_BRIGHT;
  }
  if ((op == OP_WARMER || op == OP_COOLER) && c.ctAbs) {
    int step = (MIRED_MAX - MIRED_MIN) / CCT_STEPS;
    value = clampI((from < 0 ? (MIRED_MIN + MIRED_MAX) / 2 : from) + (op == OP_WARMER ? step : -step), MIRED_MIN, MIRED_MAX);
    op = OP_CT;
  }
  if (op == OP_FULL && p != P_CCT) { op = OP_BRIGHT; value = 100; }
  if (op == OP_HALF) { op = OP_BRIGHT; value = 50; }
  if (op == OP_PAIR) op = OP_ON;
  switch (p) {
    case P_RGBW: {
      uint8_t on = (uint8_t)(0x01 + 2 * zone), off = (uint8_t)(0x02 + 2 * zone);
      if (op == OP_ON) add(on, 0, 0);
      else if (op == OP_OFF) add(off, 0, 0);
      else if (op == OP_WHITE) add((uint8_t)(on | HELD), 0, 0);
      else if (op == OP_NIGHT) { add(off, 0, 0); add((uint8_t)(off | HELD), 0, 0); }
      else if (op == OP_BRIGHT) { add(on, 0, 0); add(W_BRIGHT, wBright(value), 0); }
      else if (op == OP_HUE) { add(on, 0, 0); add(W_COLOR, 0, wColor(value)); }
      else if (op == OP_MODE) add(W_MODE, 0, 0);
      else if (op == OP_SPEED_UP) add(W_SPEED_UP, 0, 0);
      else if (op == OP_SPEED_DOWN) add(W_SPEED_DOWN, 0, 0);
      else if (op == OP_UNPAIR) for (int i = 0; i < 5; i++) add(on, 0, 0);
      break;
    }
    case P_CCT: {
      uint8_t on = C_ON[zone], off = C_OFF[zone];
      if (op == OP_ON) add(on, 0, 0);
      else if (op == OP_OFF) add(off, 0, 0);
      else if (op == OP_FULL || op == OP_WHITE) add((uint8_t)(on | HELD), 0, 0);
      else if (op == OP_NIGHT) add((uint8_t)(off | HELD), 0, 0);
      else if (op == OP_BRIGHT_UP || op == OP_BRIGHT_DOWN) { add(on, 0, 0); add(op == OP_BRIGHT_UP ? C_UP : C_DOWN, 0, 0); }
      else if (op == OP_WARMER || op == OP_COOLER) { add(on, 0, 0); add(op == OP_WARMER ? C_WARMER : C_COOLER, 0, 0); }
      else if (op == OP_BRIGHT || op == OP_CT) {
        // steps from the assumed value; unknown: to the end first, then up
        bool br = op == OP_BRIGHT;
        int target = br ? (clampI(value, 0, 100) * CCT_STEPS + 50) / 100
                        : (ctPct(value) * CCT_STEPS + 50) / 100;            // 0 = warm, 10 = cold
        int cur = from < 0 ? -1 : br ? (clampI(from, 0, 100) * CCT_STEPS + 50) / 100 : (ctPct(from) * CCT_STEPS + 50) / 100;
        add(on, 0, 0);
        uint8_t upK = br ? C_UP : C_COOLER, downK = br ? C_DOWN : C_WARMER;
        if (cur < 0) {
          for (int i = 0; i < CCT_STEPS; i++) add(downK, 0, 0);
          cur = 0;
        }
        for (; cur < target; cur++) add(upK, 0, 0);
        for (; cur > target; cur--) add(downK, 0, 0);
      } else if (op == OP_UNPAIR) for (int i = 0; i < 5; i++) add(on, 0, 0);
      break;
    }
    case P_RGB:
      if (op == OP_ON) add(R_ON, 0, 0);
      else if (op == OP_OFF) add(R_OFF, 0, 0);
      else if (op == OP_BRIGHT) {
        // no brightness by value: steps from the assumed one
        int target = (clampI(value, 0, 100) + 5) / 10, cur = from < 0 ? -1 : (clampI(from, 0, 100) + 5) / 10;
        add(R_ON, 0, 0);
        if (cur < 0) { for (int i = 0; i < 10; i++) add(R_DOWN, 0, 0); cur = 0; }
        for (; cur < target; cur++) add(R_UP, 0, 0);
        for (; cur > target; cur--) add(R_DOWN, 0, 0);
      } else if (op == OP_BRIGHT_UP) add(R_UP, 0, 0);
      else if (op == OP_BRIGHT_DOWN) add(R_DOWN, 0, 0);
      else if (op == OP_HUE) { add(R_ON, 0, 0); add(R_COLOR, 0, wColor(value)); }
      else if (op == OP_MODE) add(R_MODE, 0, 0);
      else if (op == OP_SPEED_UP) add(R_SPEED_UP, 0, 0);
      else if (op == OP_SPEED_DOWN) add(R_SPEED_DOWN, 0, 0);
      else if (op == OP_UNPAIR) for (int i = 0; i < 5; i++) add(R_ON, 0, 0);
      break;
    default: {   // V2
      if (op == OP_ON) add(V_STATUS, VA_ON, 0);
      else if (op == OP_OFF) add(V_STATUS, VA_OFF, 0);
      else if (op == OP_NIGHT && c.night) add(V_STATUS, VA_NIGHT, 0);
      else if (op == OP_BRIGHT) add(V_BRIGHT, (uint8_t)(VO_BRIGHT + clampI(value, 0, 100)), 0);
      else if (op == OP_CT && c.ct) add(V_KELVIN, (uint8_t)(VO_KELVIN + ctPct(value)), 0);
      else if (op == OP_WHITE && c.white) add(V_KELVIN, (uint8_t)(VO_KELVIN + ctPct(from < 0 ? 250 : from)), 0);
      else if (op == OP_HUE && c.color) add(V_COLOR, (uint8_t)(VO_COLOR + (clampI(value, 0, 359) * 256) / 360), 0);
      else if (op == OP_SAT && c.sat) add(V_SAT, (uint8_t)(VO_SAT + clampI(value, 0, 100)), 0);
      else if (op == OP_MODE && c.modes) add(V_MODE, (uint8_t)(value < 0 ? 0 : value), 0);
      else if (op == OP_SPEED_UP && c.modes) add(V_STATUS, VA_SPEED_UP, 0);
      else if (op == OP_SPEED_DOWN && c.modes) add(V_STATUS, VA_SPEED_DOWN, 0);
      else if (op == OP_UNPAIR) for (int i = 0; i < 5; i++) add(V_STATUS, VA_ON, 0);
      break;
    }
  }
  return n;
}

// ---- the sniffer ------------------------------------------------------------------------------------------
const char* kindName(int k) {
  switch (k) {
    case K_PL1167: return "pl1167";
    case K_ESB: return "esb";
    case K_XN297: return "xn297";
    default: return "noise";
  }
}
uint8_t xn297Scramble(size_t i) { return i < sizeof XN297 ? XN297[i] : 0; }

namespace {
// `nbits` (<= 32) bits of buf from bit `at`, MSB first
uint32_t bits(const uint8_t* buf, size_t at, size_t nbits) {
  uint32_t v = 0;
  for (size_t i = 0; i < nbits; i++) v = (v << 1) | (uint32_t)bitAt(buf, at + i);
  return v;
}
uint8_t byteAt(const uint8_t* buf, size_t at) { return (uint8_t)bits(buf, at, 8); }
}  // namespace

bool classify(const uint8_t* buf, size_t n, Guess* g) {
  memset(g, 0, sizeof *g);
  if (!buf || n < 6 || n > 32) return false;
  size_t total = n * 8;
  // 1. a PL1167 frame of a known family: its sync word, bit-reversed, anywhere
  for (int i = 0; i < N_RADIOS; i++) {
    const Radio& r = RADIOS[i];
    uint32_t want = ((uint32_t)rev8((uint8_t)(r.sync0 & 0xFF)) << 24) | ((uint32_t)rev8((uint8_t)(r.sync0 >> 8)) << 16) |
                    ((uint32_t)rev8((uint8_t)(r.sync3 & 0xFF)) << 8) | rev8((uint8_t)(r.sync3 >> 8));
    for (size_t at = 0; at + 32 <= total; at++) {
      if (bits(buf, at, 32) != want) continue;
      g->kind = K_PL1167;
      g->proto = (uint8_t)RADIO_PROTO[i];
      g->aw = PL_AW;
      for (int k = 0; k < 4; k++) g->addr[k] = (uint8_t)(want >> (24 - 8 * k));
      size_t fl = plFrameLen(r);
      uint8_t frame[32];
      size_t have = (total - at - 32) / 8;
      if (have > sizeof frame) have = sizeof frame;
      for (size_t k = 0; k < have; k++) frame[k] = byteAt(buf, at + 32 + 8 * k);
      if (have >= fl && plUnwrap(r, frame, have, g->payload)) {
        g->len = r.len;
        g->crcOk = true;
        Msg m;
        if (decode(g->payload, r.len, &m)) g->proto = m.proto;
      } else {
        g->len = (uint8_t)have;
        memcpy(g->payload, frame, have);
      }
      return true;
    }
  }
  // 2. an XN297: its preamble 71 0F 55, then the address and the payload scrambled
  for (size_t at = 0; at + 24 + 40 <= total; at++) {
    if (bits(buf, at, 24) != 0x710F55u) continue;
    g->kind = K_XN297;
    g->aw = 5;
    size_t base = at + 24;
    for (int k = 0; k < 5; k++) g->addr[k] = (uint8_t)(byteAt(buf, base + 8 * k) ^ XN297[k]);
    size_t have = (total - base) / 8;
    size_t pl = have > 5 ? have - 5 : 0;
    if (pl > 32) pl = 32;
    // the payload bytes are sent least significant bit first: descrambled, then bit-reversed
    for (size_t k = 0; k < pl; k++) g->payload[k] = rev8((uint8_t)(byteAt(buf, base + 40 + 8 * k) ^ xn297Scramble(5 + k)));
    g->len = (uint8_t)pl;
    return true;
  }
  // 3. Enhanced ShockBurst: address, 9-bit control field (6-bit length), payload, CRC-16 over the bits
  for (size_t shift = 0; shift < 16; shift++) {
    for (uint8_t aw = 5; aw >= 3; aw--) {
      size_t at = shift;
      if (at + aw * 8 + 9 > total) continue;
      uint32_t pcf = bits(buf, at + aw * 8, 9);
      uint8_t len = (uint8_t)(pcf >> 3);
      if (len == 0 || len > 32) continue;
      size_t dataBits = (size_t)aw * 8 + 9 + (size_t)len * 8;
      if (at + dataBits + 16 > total) continue;
      uint8_t tmp[48];
      memset(tmp, 0, sizeof tmp);
      for (size_t i = 0; i < dataBits; i++)
        if (bitAt(buf, at + i)) tmp[i >> 3] |= (uint8_t)(0x80 >> (i & 7));
      uint16_t want = (uint16_t)bits(buf, at + dataBits, 16);
      if (crcEsbBits(tmp, dataBits) != want) continue;
      g->kind = K_ESB;
      g->aw = aw;
      for (int k = 0; k < aw; k++) g->addr[k] = byteAt(buf, at + 8 * k);
      g->len = len;
      for (size_t k = 0; k < len; k++) g->payload[k] = byteAt(buf, at + aw * 8 + 9 + 8 * k);
      g->crcOk = true;
      return true;
    }
  }
  return false;
}

int findCounter(const uint8_t* const* p, const uint8_t* lens, size_t n, uint8_t* step) {
  if (n < 3) return -1;
  for (size_t i = 1; i < n; i++)
    if (lens[i] != lens[0]) return -1;
  for (size_t off = 0; off < lens[0]; off++) {
    uint8_t d = (uint8_t)(p[1][off] - p[0][off]);
    if (d < 1 || d > 4) continue;
    bool all = true;
    for (size_t i = 2; i < n && all; i++) all = (uint8_t)(p[i][off] - p[i - 1][off]) == d;
    if (all) {
      if (step) *step = d;
      return (int)off;
    }
  }
  return -1;
}

// ---- BLE lamp remotes ---------------------------------------------------------------------------------------
const char* bleFamName(int f) {
  switch (f) {
    case BF_LAMPSMART: return "lampsmart";
    case BF_FANLAMP: return "fanlamp";
    case BF_ZHIJIA: return "zhijia";
    case BF_OTHER: return "ble";
    default: return "none";
  }
}
const char* bleFamLabel(int f) {
  switch (f) {
    case BF_LAMPSMART: return "LampSmart Pro style (BLE)";
    case BF_FANLAMP: return "FanLamp Pro style (BLE)";
    case BF_ZHIJIA: return "ZhiJia style (BLE)";
    case BF_OTHER: return "BLE advertisement";
    default: return "";
  }
}

BleFam bleFamily(const uint8_t* adv, size_t n) {
  size_t pos = 0;
  while (pos + 2 <= n) {
    uint8_t l = adv[pos];
    if (!l || pos + 1 + l > n) break;
    uint8_t t = adv[pos + 1];
    const uint8_t* d = adv + pos + 2;
    size_t dn = (size_t)l - 1;
    // a long 16-bit-UUID list whose first "UUID" is the family's header: F0 08 / 77 F8
    if ((t == 0x03 || t == 0x02) && dn >= 8) {
      if (d[0] == 0xF0 && d[1] == 0x08) return BF_LAMPSMART;
      if (d[0] == 0x77 && d[1] == 0xF8) return BF_FANLAMP;
    }
    if (t == 0xFF && dn >= 8 && d[0] == 0xF9 && d[1] == 0x08) return BF_ZHIJIA;
    pos += 1 + l;
  }
  return BF_NONE;
}

void hexOut(const uint8_t* p, size_t n, char* out) {
  static const char H[] = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) {
    out[2 * i] = H[p[i] >> 4];
    out[2 * i + 1] = H[p[i] & 15];
  }
  out[2 * n] = 0;
}

bool hexIn(const char* s, uint8_t* out, size_t cap, size_t* n) {
  size_t k = 0;
  if (!s) return false;
  int hi = -1;
  for (; *s; s++) {
    char c = *s;
    if (c == ' ' || c == ':' || c == '-') continue;
    int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (v < 0) return false;
    if (hi < 0) { hi = v; continue; }
    if (k >= cap) return false;
    out[k++] = (uint8_t)((hi << 4) | v);
    hi = -1;
  }
  if (hi >= 0) return false;
  *n = k;
  return true;
}

}  // namespace lr
}  // namespace gw
