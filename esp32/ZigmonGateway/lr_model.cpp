// ZIGMon ESP32 Gateway - the Light remotes model (see lr_model.h). Portable.
#include "lr_model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core_pins.h"
#include "lr_diag.h"

namespace gw {
namespace lr {

namespace {
int clampI(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
void cpy(char* d, size_t cap, const char* s) {
  size_t n = s ? strlen(s) : 0;
  if (n >= cap) n = cap - 1;
  if (n) memcpy(d, s, n);
  d[n] = 0;
}
bool idChars(const char* s) {
  size_t n = strlen(s);
  if (!n || n >= ID_LEN) return false;
  for (const char* p = s; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) return false;
  return true;
}

// a small record writer / reader: bytes and length-prefixed strings
struct W {
  uint8_t* p; size_t cap, n; bool ok;
  void b(uint8_t v) { if (n < cap) p[n++] = v; else ok = false; }
  void s(const char* t, size_t max) {
    size_t l = strlen(t);
    if (l > max) l = max;
    b((uint8_t)l);
    for (size_t i = 0; i < l; i++) b((uint8_t)t[i]);
  }
};
struct R {
  const uint8_t* p; size_t n, i; bool ok;
  uint8_t b() { if (i < n) return p[i++]; ok = false; return 0; }
  void s(char* out, size_t cap) {
    uint8_t l = b();
    if (l >= cap) { ok = false; l = 0; }
    for (uint8_t k = 0; k < l; k++) out[k] = (char)b();
    out[l] = 0;
  }
};
}  // namespace

const char* modeName(int m) { return m == LM_COLOR ? "color" : m == LM_NIGHT ? "night" : "white"; }

Light lightDefaults() {
  Light l;
  memset(&l, 0, sizeof l);
  l.bright = 100;
  l.mired = 250;
  l.sat = 100;
  l.mode = LM_WHITE;
  return l;
}

int ctStep() { return (MIRED_MAX - MIRED_MIN) / 10; }

bool apply(Light* l, const Key& k) {
  Light b = *l;
  switch (k.op) {
    case OP_ON: l->on = true; if (l->mode == LM_NIGHT) l->mode = LM_WHITE; break;
    case OP_OFF: l->on = false; break;
    case OP_TOGGLE: l->on = !l->on; break;
    case OP_BRIGHT:
      l->bright = (uint8_t)clampI(k.value, 0, 100);
      l->on = l->bright > 0;
      if (l->mode == LM_NIGHT) l->mode = LM_WHITE;
      break;
    case OP_BRIGHT_UP: case OP_BRIGHT_DOWN:
      l->bright = (uint8_t)clampI(l->bright + (k.op == OP_BRIGHT_UP ? BRIGHT_STEP : -BRIGHT_STEP), 1, 100);
      l->on = true;
      if (l->mode == LM_NIGHT) l->mode = LM_WHITE;
      break;
    case OP_CT:
      l->mired = (uint16_t)clampI(k.value, MIRED_MIN, MIRED_MAX);
      l->mode = LM_WHITE;
      l->on = true;
      break;
    case OP_WARMER: case OP_COOLER:
      l->mired = (uint16_t)clampI(l->mired + (k.op == OP_WARMER ? ctStep() : -ctStep()), MIRED_MIN, MIRED_MAX);
      l->mode = LM_WHITE;
      l->on = true;
      break;
    case OP_HUE: l->hue = (uint16_t)clampI(k.value, 0, 359); l->mode = LM_COLOR; l->on = true; break;
    case OP_SAT: l->sat = (uint8_t)clampI(k.value, 0, 100); l->mode = LM_COLOR; l->on = true; break;
    case OP_NIGHT: l->mode = LM_NIGHT; l->on = true; break;
    case OP_WHITE: l->mode = LM_WHITE; l->on = true; break;
    case OP_FULL: l->bright = 100; l->mode = LM_WHITE; l->on = true; break;
    case OP_HALF: l->bright = 50; l->mode = LM_WHITE; l->on = true; break;
    case OP_MODE: case OP_SPEED_UP: case OP_SPEED_DOWN: l->on = true; break;
    default: break;
  }
  return memcmp(&b, l, sizeof b) != 0;
}

Feat featOf(int proto) {
  Feat f;
  memset(&f, 0, sizeof f);
  if (proto == P_BLE) {
    f.onoff = f.toggle = f.pair = f.bright = f.brightStep = f.ct = f.ctStep = f.night = f.full = f.half = true;
    return f;
  }
  if (!isMilight(proto)) return f;
  Caps c = capsOf(proto);
  f.onoff = f.toggle = f.pair = true;
  f.bright = true;                      // set by value (cct and rgb: in steps from the assumed value)
  f.brightStep = true;
  f.ct = c.ct;
  f.ctStep = c.ct;
  f.color = c.color;
  f.sat = c.sat;
  f.night = c.night;
  f.white = c.white;
  f.full = true;
  f.half = true;
  f.modes = c.modes;
  return f;
}

// ---- raw keys ------------------------------------------------------------------------------------------
const char* backendName(int b) { return b == B_BLE ? "ble" : b == B_RF002 ? "rf002" : "nrf24"; }
const char* rateName(int r) { return r == RATE_2M ? "2M" : r == RATE_250K ? "250k" : "1M"; }
int parseRate(const char* s) {
  if (!s) return -1;
  if (!strcmp(s, "1M")) return RATE_1M;
  if (!strcmp(s, "2M")) return RATE_2M;
  if (!strcmp(s, "250k")) return RATE_250K;
  return -1;
}

bool funcOk(int op) {
  switch (op) {
    case OP_NONE: case OP_ON: case OP_OFF: case OP_TOGGLE: case OP_BRIGHT_UP: case OP_BRIGHT_DOWN: case OP_WARMER:
    case OP_COOLER: case OP_NIGHT: case OP_WHITE: case OP_FULL: case OP_HALF: case OP_MODE: case OP_SPEED_UP:
    case OP_SPEED_DOWN:
      return true;
    default:
      return false;
  }
}

void keyCode(const RawKey& k, char* out, size_t cap) {
  if (k.backend == B_RF002) {
    snprintf(out, cap, "rf002 key %02x%02x", k.data[0], k.data[1]);
    return;
  }
  if (k.backend == B_BLE) {
    snprintf(out, cap, "ble %u bytes%s", (unsigned)k.len, k.ctr >= 0 ? " +counter" : "");
    return;
  }
  char chs[16] = "", a[11];
  size_t o = 0;
  for (uint8_t i = 0; i < k.nch && i < 3; i++) o += (size_t)snprintf(chs + o, sizeof chs - o, "%s%u", i ? "/" : "", k.ch[i]);
  uint8_t air[5];
  for (uint8_t i = 0; i < k.aw && i < 5; i++) air[i] = k.addr[k.aw - 1 - i];
  hexOut(air, k.aw > 5 ? 5 : k.aw, a);
  snprintf(out, cap, "nrf24 ch %s %s addr %s len %u%s%s", chs, rateName(k.rate), a, (unsigned)k.len, k.ctr >= 0 ? " +counter" : "",
           k.ck ? " +check" : "");
}

void keyData(const RawKey& k, uint32_t presses, uint8_t out[32]) {
  memcpy(out, k.data, 32);
  if (k.ctr >= 0 && (uint8_t)k.ctr < k.len) out[k.ctr] = (uint8_t)(out[k.ctr] + presses * (k.ctrStep ? k.ctrStep : 1));
  if (k.ck) dg::putCheck(k.ck, out, k.len, k.ckFrom, k.ckAt);
}

size_t encodeKey(const RawKey& k, uint8_t* out, size_t cap) {
  W w{out, cap, 0, true};
  w.b(1);
  w.s(k.id, ID_LEN - 1); w.s(k.name, NAME_LEN - 1); w.s(k.remote, ID_LEN - 1);
  w.b(k.backend); w.b(k.nch);
  for (int i = 0; i < 3; i++) w.b(k.ch[i]);
  w.b(k.rate); w.b(k.aw);
  for (int i = 0; i < 5; i++) w.b(k.addr[i]);
  w.b(k.len);
  for (uint8_t i = 0; i < k.len && i < 32; i++) w.b(k.data[i]);
  w.b((uint8_t)k.ctr); w.b(k.ctrStep); w.b(k.zone); w.b(k.func); w.b(k.repeats);
  if (k.ck) { w.b(0xC5); w.b(k.ck); w.b(k.ckFrom); w.b(k.ckAt); }
  return w.ok ? w.n : 0;
}

bool decodeKey(const uint8_t* in, size_t n, RawKey* k) {
  memset(k, 0, sizeof *k);
  R r{in, n, 0, true};
  if (r.b() != 1) return false;
  r.s(k->id, ID_LEN); r.s(k->name, NAME_LEN); r.s(k->remote, ID_LEN);
  k->backend = r.b(); k->nch = r.b();
  for (int i = 0; i < 3; i++) k->ch[i] = r.b();
  k->rate = r.b(); k->aw = r.b();
  for (int i = 0; i < 5; i++) k->addr[i] = r.b();
  k->len = r.b();
  if (k->len > 32) return false;
  for (uint8_t i = 0; i < k->len; i++) k->data[i] = r.b();
  k->ctr = (int8_t)r.b(); k->ctrStep = r.b(); k->zone = r.b(); k->func = r.b(); k->repeats = r.b();
  if (r.ok && r.i + 4 == n && in[r.i] == 0xC5) {
    r.b();
    k->ck = r.b(); k->ckFrom = r.b(); k->ckAt = r.b();
    if (!k->ck || k->ck >= dg::CK_COUNT || k->ckFrom >= k->ckAt || k->ckAt + dg::checkBytes(k->ck) > k->len) return false;
  }
  if (!r.ok || r.i != n || !idChars(k->id) || !idChars(k->remote) || !k->len) return false;
  if (k->backend > B_RF002 || k->zone > MAX_ZONES || !funcOk(k->func)) return false;
  if (k->backend == B_NRF24 && (k->nch < 1 || k->nch > 3 || k->aw < 2 || k->aw > 5 || k->rate > RATE_250K)) return false;
  if (k->backend == B_BLE && k->len > 31) return false;
  if (k->backend == B_RF002 && k->len != 2) return false;
  if (k->ctr >= (int8_t)k->len) return false;
  return true;
}

bool sameKey(const RawKey& a, const RawKey& b) {
  if (a.backend != b.backend || a.len != b.len) return false;
  if (a.backend == B_NRF24 && (a.aw != b.aw || memcmp(a.addr, b.addr, 5) != 0 || a.rate != b.rate)) return false;
  for (uint8_t i = 0; i < a.len; i++) {
    if (a.ctr >= 0 && i == (uint8_t)a.ctr) continue;
    if (a.ck && i >= a.ckAt && i < a.ckAt + dg::checkBytes(a.ck)) continue;
    if (a.data[i] != b.data[i]) return false;
  }
  return true;
}

// ---- remotes -------------------------------------------------------------------------------------------
Remote remoteDefaults() {
  Remote r;
  memset(&r, 0, sizeof r);
  r.proto = P_RGB_CCT;
  r.zones = 4;
  return r;
}

size_t encodeRemote(const Remote& r, uint8_t* out, size_t cap) {
  W w{out, cap, 0, true};
  w.b(1);
  w.s(r.id, ID_LEN - 1); w.s(r.name, NAME_LEN - 1);
  w.b(r.proto);
  for (int i = 0; i < 4; i++) w.b((uint8_t)(r.rid >> (8 * i)));
  w.b(r.variant); w.b(r.zones);
  w.b((uint8_t)((r.all ? 1 : 0) | (r.cloned ? 2 : 0)));
  w.b(r.repeats); w.b(r.seq); w.b(r.tlen);
  for (uint8_t i = 0; i < r.tlen && i < 9; i++) w.b(r.tmpl[i]);
  for (uint8_t z = 0; z < r.zones && z < MAX_ZONES; z++) w.s(r.zname[z], ZNAME_LEN - 1);
  if (r.proto == P_RF002) {   // (1.3.0) the SN-RF002's ID
    w.b(0xA2);
    for (int i = 0; i < 10; i++) w.b(r.xid[i]);
  }
  return w.ok ? w.n : 0;
}

bool decodeRemote(const uint8_t* in, size_t n, Remote* r) {
  memset(r, 0, sizeof *r);
  R d{in, n, 0, true};
  if (d.b() != 1) return false;
  d.s(r->id, ID_LEN); d.s(r->name, NAME_LEN);
  r->proto = d.b();
  for (int i = 0; i < 4; i++) r->rid |= (uint32_t)d.b() << (8 * i);
  r->variant = d.b();
  r->zones = d.b();
  uint8_t fl = d.b();
  r->all = fl & 1;
  r->cloned = (fl & 2) != 0;
  r->repeats = d.b(); r->seq = d.b(); r->tlen = d.b();
  if (r->tlen > 9 || r->zones > MAX_ZONES) return false;
  for (uint8_t i = 0; i < r->tlen; i++) r->tmpl[i] = d.b();
  for (uint8_t z = 0; z < r->zones; z++) d.s(r->zname[z], ZNAME_LEN);
  if (r->proto == P_RF002) {
    if (d.b() != 0xA2) return false;
    for (int i = 0; i < 10; i++) r->xid[i] = d.b();
  }
  return d.ok && d.i == n && !checkRemote(*r);
}

const char* checkRemote(const Remote& r) {
  if (!idChars(r.id)) return "id: a-z, 0-9 and _, at most 16";
  if (!r.name[0]) return "name: 1-32 characters";
  if (r.proto == P_NONE || r.proto >= P_COUNT) return "protocol: unknown";
  Caps c = capsOf(r.proto);
  if (r.zones < 1 || r.zones > c.zones) {
    static char buf[24];
    snprintf(buf, sizeof buf, "zones: 1 to %u", (unsigned)c.zones);
    return buf;
  }
  if (isMilight(r.proto) && !ridOk(r.proto, r.rid)) return "remote_id: 0x0001 to 0xfffe";
  if (r.proto == P_BLE && !ridOk(r.proto, r.rid)) return "remote_id: 0x00000001 to 0xfffffffe";
  if (r.proto == P_BLE && r.variant >= 6) return "variant: unknown";
  if (r.repeats > 100) return "repeats: 0 (the module's) to 100";
  return nullptr;
}

void lightId(const Remote& r, uint8_t zone, char* out, size_t cap) {
  if (zone == 0) snprintf(out, cap, "%s_all", r.id);
  else snprintf(out, cap, "%s_%u", r.id, (unsigned)zone);
}

void zoneName(const Remote& r, uint8_t zone, char* out, size_t cap) {
  if (zone >= 1 && zone <= MAX_ZONES && r.zname[zone - 1][0]) { cpy(out, cap, r.zname[zone - 1]); return; }
  if (zone == 0) snprintf(out, cap, "%s all", r.name);
  else if (r.zones == 1) cpy(out, cap, r.name);
  else snprintf(out, cap, "%s %u", r.name, (unsigned)zone);
}

void ridText(uint32_t rid, char out[12]) {
  if (rid > 0xFFFF) snprintf(out, 12, "0x%08lx", (unsigned long)rid);
  else snprintf(out, 12, "0x%04lx", (unsigned long)rid);
}

bool ridOk(int proto, uint32_t rid) {
  if (proto == P_BLE) return rid != 0 && rid != 0xFFFFFFFFu;
  if (isMilight(proto)) return rid != 0 && rid < 0xFFFF;
  return true;
}

bool parseRid(const char* s, uint32_t* out) {
  if (!s || !*s) return false;
  char* end = nullptr;
  unsigned long v;
  if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) v = strtoul(s + 2, &end, 16);
  else {
    bool hex = false;
    for (const char* p = s; *p; p++)
      if ((*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F')) hex = true;
    v = strtoul(s, &end, hex || strlen(s) == 4 || strlen(s) == 8 ? 16 : 10);
  }
  if (!end || *end || v == 0 || v >= 0xFFFFFFFFul) return false;
  *out = (uint32_t)v;
  return true;
}

uint32_t newRid(int proto, uint32_t random) {
  if (proto == P_BLE) return random == 0 || random == 0xFFFFFFFFu ? 0x5A1D2C3Bu : random;
  uint16_t v = (uint16_t)(random ^ (random >> 16));
  if (v == 0 || v == 0xFFFF) v = 0x1D2C;
  return v;
}

Feat featRaw(const RawKey* k, size_t n, const char* remote, uint8_t zone) {
  Feat f;
  memset(&f, 0, sizeof f);
  for (size_t i = 0; i < n; i++) {
    if (strcmp(k[i].remote, remote) != 0 || (k[i].zone != zone && k[i].zone != 0)) continue;
    switch (k[i].func) {
      case OP_ON: case OP_OFF: f.onoff = true; break;
      case OP_TOGGLE: f.toggle = true; break;
      case OP_BRIGHT_UP: case OP_BRIGHT_DOWN: f.brightStep = true; break;
      case OP_WARMER: case OP_COOLER: f.ctStep = true; break;
      case OP_NIGHT: f.night = true; break;
      case OP_WHITE: f.white = true; break;
      case OP_FULL: f.full = true; break;
      case OP_HALF: f.half = true; break;
      case OP_MODE: case OP_SPEED_UP: case OP_SPEED_DOWN: f.modes = true; break;
      default: break;
    }
  }
  // set by value in steps needs both directions
  f.bright = rawKeyFor(k, n, remote, zone, OP_BRIGHT_UP) >= 0 && rawKeyFor(k, n, remote, zone, OP_BRIGHT_DOWN) >= 0;
  f.ct = rawKeyFor(k, n, remote, zone, OP_WARMER) >= 0 && rawKeyFor(k, n, remote, zone, OP_COOLER) >= 0;
  if (f.toggle && !f.onoff) f.onoff = rawKeyFor(k, n, remote, zone, OP_ON) >= 0 || rawKeyFor(k, n, remote, zone, OP_OFF) >= 0;
  return f;
}

int rawKeyFor(const RawKey* k, size_t n, const char* remote, uint8_t zone, uint8_t op) {
  int any = -1;
  for (size_t i = 0; i < n; i++) {
    if (strcmp(k[i].remote, remote) != 0 || k[i].func != op) continue;
    if (k[i].zone == zone) return (int)i;
    if (k[i].zone == 0 && any < 0) any = (int)i;
  }
  return any;
}

// ---- settings ------------------------------------------------------------------------------------------------
// (the user's wiring on an ESP32-S3-DevKitC-1: SCK 12, MISO 13, MOSI 11 - the FSPI lines the CC1101 may share -
// CSN 17, CE 16, IRQ not connected; GPIO 10 stays the CC1101's CSN)
Settings settingsDefaults() { return Settings{false, true, false, 12, 13, 11, 17, 16, -1, 2, 20, true}; }

Settings settingsDefaults(bool freeGpio) {
  Settings s = settingsDefaults();
  if (!freeGpio) {
    s.nrf = false;
    s.ble = true;
    s.sck = s.miso = s.mosi = s.csn = s.ce = s.irq = -1;
  }
  return s;
}

size_t settingsPins(const Settings& s, int8_t p[6], const char* r[6], bool in[6], bool sh[6]) {
  size_t n = 0;
  if (!s.nrf) return 0;
  auto add = [&](int8_t pin, const char* role, bool input, bool shared) {
    p[n] = pin; r[n] = role; in[n] = input; sh[n] = shared; n++;
  };
  add(s.sck, "SCK", false, true);
  add(s.miso, "MISO", true, true);
  add(s.mosi, "MOSI", false, true);
  add(s.csn, "nRF24 CSN", false, false);
  add(s.ce, "nRF24 CE", false, false);
  add(s.irq, "nRF24 IRQ", true, false);
  return n;
}

const char* checkSettings(const Settings& s, char* buf, size_t cap) {
  if (s.pa > 3) return "pa: 0 (min) to 3 (max)";
  if (s.repeats < 1 || s.repeats > 100) return "repeats: 1 to 100";
  int8_t p[6];
  const char* r[6];
  bool in[6], sh[6];
  size_t n = settingsPins(s, p, r, in, sh);
  if (pins::duplicate(p, r, n, buf, cap)) return buf;
  if (!s.enabled) return nullptr;
  if (!s.nrf && !s.ble) return "nrf24: switch on the nRF24L01+ or BLE (or both)";
  if (s.nrf) {
    if (s.sck < 0) return "sck: the nRF24L01+ needs SCK, MISO, MOSI, CSN and CE";
    if (s.miso < 0) return "miso: the nRF24L01+ needs SCK, MISO, MOSI, CSN and CE";
    if (s.mosi < 0) return "mosi: the nRF24L01+ needs SCK, MISO, MOSI, CSN and CE";
    if (s.csn < 0) return "csn: the nRF24L01+ needs SCK, MISO, MOSI, CSN and CE";
    if (s.ce < 0) return "ce: the nRF24L01+ needs SCK, MISO, MOSI, CSN and CE";
  }
  return nullptr;
}

}  // namespace lr
}  // namespace gw
