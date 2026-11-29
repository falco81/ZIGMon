// ZIGMon ESP32 Gateway - BLE-advertisement lamps (see lr_ble.h). Portable.
#include "lr_ble.h"

#include <string.h>

namespace gw {
namespace lr {
namespace bl {

namespace {
const Variant VARIANTS[N_VARIANTS] = {
    {"lampsmart_v1", "LampSmart Pro v1", 0x03, {0x77, 0xF8}, 0x55, 0xFFFF, 0x37},
    {"lampsmart_v3", "LampSmart Pro v3", 0x03, {0xF0, 0x08}, 0x10, 0xFFFF, 0x25},
    {"fanlamp_v2", "FanLamp Pro v2", 0x03, {0xF0, 0x08}, 0x20, 0x0000, 0x25},
    {"fanlamp_v3", "FanLamp Pro v3", 0x03, {0xF0, 0x08}, 0x22, 0x0000, 0x37},
    {"zhijia_v1", "ZhiJia v1", 0xFF, {0xF9, 0x08}, 0x49, 0xFFFF, 0x13},
    {"zhijia_v2", "ZhiJia v2", 0xFF, {0xF9, 0x08}, 0x4A, 0x0000, 0x13},
};
const size_t BODY = 12;   // cmd id(4) group arg(3) seq crc(2): the whitened part
int clampI(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
uint8_t seed7(const Variant& v, uint16_t seed) { return (uint8_t)((((seed ^ (seed >> 7)) ^ v.whiteMix) & 0x7F) | 0x01); }
}  // namespace

const Variant* variant(int i) { return i >= 0 && i < N_VARIANTS ? &VARIANTS[i] : nullptr; }
int parseVariant(const char* name) {
  if (!name) return -1;
  for (int i = 0; i < N_VARIANTS; i++)
    if (strcmp(name, VARIANTS[i].name) == 0) return i;
  return -1;
}

void whiten(uint8_t* p, size_t n, uint8_t s) {
  uint8_t lfsr = (uint8_t)(s & 0x7F);
  if (!lfsr) lfsr = 1;
  for (size_t i = 0; i < n; i++) {
    for (int b = 0; b < 8; b++) {
      // x^7 + x^4 + 1: the output is bit 6; feedback into bit 0 and bit 4
      int out = (lfsr >> 6) & 1;
      if (out) p[i] ^= (uint8_t)(1 << b);
      lfsr = (uint8_t)((lfsr << 1) & 0x7F);
      if (out) lfsr ^= 0x11;
    }
  }
}

uint16_t crcCcitt(const uint8_t* p, size_t n, uint16_t c) {
  for (size_t i = 0; i < n; i++) {
    c ^= (uint16_t)(p[i] << 8);
    for (int k = 0; k < 8; k++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
  }
  return c;
}

size_t build(const Frame& f, uint8_t* adv, size_t cap) {
  const Variant* v = variant(f.variant);
  if (!v || cap < ADV_LEN) return 0;
  uint8_t body[BODY];
  body[0] = f.cmd;
  for (int i = 0; i < 4; i++) body[1 + i] = (uint8_t)(f.id >> (8 * i));
  body[5] = f.group;
  body[6] = f.arg[0]; body[7] = f.arg[1]; body[8] = f.arg[2];
  body[9] = f.seq;
  uint16_t c = crcCcitt(body, 10, (uint16_t)(v->crcInit ^ f.seed));
  body[10] = (uint8_t)(c & 0xFF);
  body[11] = (uint8_t)(c >> 8);
  whiten(body, BODY, seed7(*v, f.seed));
  size_t n = 0;
  adv[n++] = 0x02; adv[n++] = 0x01; adv[n++] = 0x02;
  adv[n++] = (uint8_t)(1 + 2 + 1 + 2 + BODY);
  adv[n++] = v->adType;
  adv[n++] = v->hdr[0]; adv[n++] = v->hdr[1];
  adv[n++] = v->prefix;
  adv[n++] = (uint8_t)(f.seed & 0xFF); adv[n++] = (uint8_t)(f.seed >> 8);
  memcpy(adv + n, body, BODY);
  n += BODY;
  return n;
}

bool parse(const uint8_t* adv, size_t n, Frame* f) {
  size_t pos = 0;
  while (pos + 2 <= n) {
    uint8_t l = adv[pos];
    if (!l || pos + 1 + l > n) return false;
    const uint8_t* d = adv + pos + 1;   // type, then data
    if (l == 1 + 2 + 1 + 2 + BODY) {
      for (int i = 0; i < N_VARIANTS; i++) {
        const Variant& v = VARIANTS[i];
        if (d[0] != v.adType || d[1] != v.hdr[0] || d[2] != v.hdr[1] || d[3] != v.prefix) continue;
        uint16_t seed = (uint16_t)(d[4] | (d[5] << 8));
        uint8_t body[BODY];
        memcpy(body, d + 6, BODY);
        whiten(body, BODY, seed7(v, seed));
        uint16_t c = crcCcitt(body, 10, (uint16_t)(v.crcInit ^ seed));
        if (body[10] != (uint8_t)(c & 0xFF) || body[11] != (uint8_t)(c >> 8)) continue;
        memset(f, 0, sizeof *f);
        f->variant = (uint8_t)i;
        f->seed = seed;
        f->cmd = body[0];
        f->id = (uint32_t)body[1] | ((uint32_t)body[2] << 8) | ((uint32_t)body[3] << 16) | ((uint32_t)body[4] << 24);
        f->group = body[5];
        f->arg[0] = body[6]; f->arg[1] = body[7]; f->arg[2] = body[8];
        f->seq = body[9];
        return f->group <= 4;
      }
    }
    pos += 1 + l;
  }
  return false;
}

void channels(int bright, int mired, uint8_t* cold, uint8_t* warm) {
  int b = clampI(bright, 0, 100);
  int w = (clampI(mired, MIRED_MIN, MIRED_MAX) - MIRED_MIN) * 1000 / (MIRED_MAX - MIRED_MIN);   // 0 cold .. 1000 warm
  *warm = (uint8_t)((255 * b * w + 50000) / 100000);
  *cold = (uint8_t)((255 * b * (1000 - w) + 50000) / 100000);
}

void fromChannels(uint8_t cold, uint8_t warm, int* bright, int* mired) {
  int sum = cold + warm;
  *bright = clampI((sum * 100 + 127) / 255, 0, 100);
  *mired = sum ? MIRED_MIN + (warm * (MIRED_MAX - MIRED_MIN) + sum / 2) / sum : (MIRED_MIN + MIRED_MAX) / 2;
}

bool frameFor(uint8_t op, int value, const Light& cur, Frame* f) {
  int b = cur.bright ? cur.bright : 100, m = cur.mired;
  f->arg[0] = f->arg[1] = f->arg[2] = 0;
  switch (op) {
    case OP_ON: f->cmd = C_ON; return true;
    case OP_OFF: f->cmd = C_OFF; return true;
    case OP_PAIR: f->cmd = C_PAIR; return true;
    case OP_UNPAIR: f->cmd = C_UNPAIR; return true;
    case OP_BRIGHT: b = clampI(value, 1, 100); break;
    case OP_BRIGHT_UP: b = clampI(b + BRIGHT_STEP, 1, 100); break;
    case OP_BRIGHT_DOWN: b = clampI(b - BRIGHT_STEP, 1, 100); break;
    case OP_CT: m = value; break;
    case OP_WARMER: m = clampI(m + ctStep(), MIRED_MIN, MIRED_MAX); break;
    case OP_COOLER: m = clampI(m - ctStep(), MIRED_MIN, MIRED_MAX); break;
    case OP_FULL: b = 100; break;
    case OP_HALF: b = 50; break;
    case OP_WHITE: break;
    case OP_NIGHT: f->cmd = C_DIM; f->arg[0] = 0; f->arg[1] = 6; return true;
    default: return false;
  }
  f->cmd = C_DIM;
  channels(b, m, &f->arg[0], &f->arg[1]);
  return true;
}

size_t keysOf(const Frame& f, Key out[2]) {
  out[0] = Key{OP_NONE, f.group, 0};
  switch (f.cmd) {
    case C_ON: out[0].op = OP_ON; return 1;
    case C_OFF: out[0].op = OP_OFF; return 1;
    case C_PAIR: out[0].op = OP_PAIR; return 1;
    case C_UNPAIR: out[0].op = OP_UNPAIR; return 1;
    case C_DIM: {
      if (f.arg[0] == 0 && f.arg[1] > 0 && f.arg[1] <= 10) { out[0].op = OP_NIGHT; return 1; }
      int b, m;
      fromChannels(f.arg[0], f.arg[1], &b, &m);
      out[0] = Key{OP_BRIGHT, f.group, (int16_t)b};
      out[1] = Key{OP_CT, f.group, (int16_t)m};
      return 2;
    }
    default:
      return 0;
  }
}

}  // namespace bl
}  // namespace lr
}  // namespace gw
