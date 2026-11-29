// Native unit tests of the Light remotes module's portable parts (firmware 1.2.0): bit reversal and
// the CRCs (the standard check values of CRC-16/MCRF4XX and CRC-16/CCITT-FALSE over "123456789"),
// PL1167 frames on an nRF24 (the address from the sync word, wrapping and unwrapping the trailer,
// length byte and CRC), the Mi-Light packets (V1 layouts, the V2 scrambling and checksum, what each
// key means, the plans of commands), the sniffer's classification (PL1167, XN297, Enhanced
// ShockBurst frames hidden at a bit offset in noise), the counter finder, the BLE family headers,
// the assumed light state, the raw key and remote records, the settings and the shared SPI pins.
//
// Where the vectors come from: the CRC check values are the published catalogue values of those
// CRCs; the V2 packets were computed by an independent Python transcription of the public V2
// scrambling description (key-derived xor, per-byte offsets, checksum), not from captures. Everything
// else is round trips and the layout rules of lr_proto.h. Run with esp32/tests/run.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/core_pins.h"
#include "../ZigmonGateway/lr_ble.h"
#include "../ZigmonGateway/lr_diag.h"
#include "../ZigmonGateway/lr_model.h"
#include "../ZigmonGateway/lr_proto.h"

using namespace gw;
using namespace gw::lr;

static int g_fail = 0, g_pass = 0;

#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

#define CHECK_STR(a, b)                                                                   \
  do {                                                                                    \
    std::string _a = (a), _b = (b);                                                       \
    if (_a == _b) g_pass++;                                                               \
    else { g_fail++; printf("  FAIL %s:%d: %s\n    got  %s\n    want %s\n", __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); } \
  } while (0)

static std::string hex(const uint8_t* p, size_t n) {
  char b[80];
  hexOut(p, n, b);
  return b;
}

static void testBitsAndCrc() {
  CHECK(rev8(0x01) == 0x80 && rev8(0x7A) == 0x5E && rev8(0xF0) == 0x0F);
  for (int b = 0; b < 256; b++) CHECK(rev8(rev8((uint8_t)b)) == b);
  const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  CHECK(crcPl(check, 9) == 0x6F91);          // CRC-16/MCRF4XX
  CHECK(crcEsbBits(check, 72) == 0x29B1);    // CRC-16/CCITT-FALSE
}

static void testPlFrames() {
  // rgbw: sync0 0x147A, sync3 0x258B -> on the air 5E 28 D1 A4, the register the other way round
  uint8_t a[5];
  plAddress(*radioOf(P_RGBW), a);
  CHECK_STR(hex(a, 4), "a4d1285e");
  CHECK(plFrameLen(*radioOf(P_RGB_CCT)) == 13 && plFrameLen(*radioOf(P_RGB)) == 10);
  for (int i = 0; i < N_RADIOS; i++) {
    const Radio& r = *radioAt(i);
    uint8_t pkt[9], tx[32], back[9];
    for (int k = 0; k < r.len; k++) pkt[k] = (uint8_t)(0x11 * (k + 1) + i);
    size_t n = plWrap(r, pkt, tx, sizeof tx);
    CHECK(n == plFrameLen(r));
    CHECK(plUnwrap(r, tx, n, back) && memcmp(pkt, back, r.len) == 0);
    tx[3] ^= 0x10;   // one bit wrong: the CRC says so
    CHECK(!plUnwrap(r, tx, n, back));
    CHECK(!plUnwrap(r, tx, n - 1, back));
  }
  // the first byte carries the trailer (rgbw's sync3 ends in 0: 0101 -> the nibble 0x5) and the length's low nibble
  uint8_t pkt[7] = {0xB0, 1, 2, 3, 4, 5, 6}, tx[32];
  plWrap(*radioOf(P_RGBW), pkt, tx, sizeof tx);
  CHECK(rev8(tx[0]) == (uint8_t)(0x05 | (7 << 4)));
}

static void testV2() {
  uint8_t p[9] = {0x37, 0x20, 0x1A, 0x2B, 0x01, 0x01, 0x05, 0x02, 0};
  v2Encode(p);
  const uint8_t want[9] = {0x37, 0xb5, 0x74, 0xfc, 0x6b, 0x49, 0xbe, 0x82, 0xf4};
  CHECK(memcmp(p, want, 9) == 0);
  CHECK(v2Decode(p) && p[1] == 0x20 && p[2] == 0x1A && p[7] == 0x02);
  uint8_t q[9] = {0x55, 0x25, 0xBE, 0xEF, 0x05, (uint8_t)(0x8F + 60), 0x11, 0x07, 0};   // a "jump" key (0x54-0x57)
  v2Encode(q);
  const uint8_t want2[9] = {0x55, 0x5d, 0x6e, 0xd2, 0x21, 0xb2, 0xe2, 0x20, 0x5f};
  CHECK(memcmp(q, want2, 9) == 0);
  // every key round-trips, and a changed byte fails the checksum
  for (int k = 0; k < 256; k++) {
    uint8_t x[9] = {(uint8_t)k, 0x20, 0xAB, 0xCD, 0x04, 0x33, (uint8_t)k, 0x03, 0};
    uint8_t y[9];
    v2Encode(x);
    memcpy(y, x, 9);
    CHECK(v2Decode(y) && y[2] == 0xAB && y[3] == 0xCD && y[5] == 0x33);
    memcpy(y, x, 9);
    y[5] ^= 0x01;
    CHECK(!v2Decode(y));
  }
}

static void testPackets() {
  // V1 and V2 through encode / decode
  int protos[] = {P_RGBW, P_CCT, P_RGB, P_RGB_CCT, P_FUT089, P_FUT091};
  for (int p : protos) {
    Msg m{};
    m.proto = (uint8_t)p; m.id = 0x1A2B; m.zone = p == P_RGB ? 0 : 2; m.cmd = 0x01; m.arg = 3; m.arg2 = 0x40; m.seq = 9; m.key = 0x91;
    uint8_t pkt[9];
    size_t n = encode(m, pkt, sizeof pkt);
    CHECK(n == radioOf(p)->len);
    Msg d;
    CHECK(decode(pkt, n, &d));
    CHECK(d.proto == p && d.id == 0x1A2B && d.cmd == 0x01 && d.seq == 9 && d.zone == m.zone);
  }
  // V1 layouts
  Msg w{};
  w.proto = P_RGBW; w.id = 0xBEEF; w.zone = 3; w.cmd = 0x07; w.arg = 0x10; w.arg2 = 0xB0; w.seq = 0x21;
  uint8_t pkt[9];
  encode(w, pkt, sizeof pkt);
  CHECK_STR(hex(pkt, 7), "b0beefb0830721");
  Msg c{};
  c.proto = P_CCT; c.id = 0x0102; c.zone = 1; c.cmd = 0x08; c.seq = 0x44;
  encode(c, pkt, sizeof pkt);
  CHECK_STR(hex(pkt, 7), "5a010201084444");
  // a template keeps what the real remote repeats: rgbw's colour, cct's last byte relation
  uint8_t tmpl[7] = {0x5A, 0x01, 0x02, 0x01, 0x08, 0x10, 0xEF};   // the last byte is ~seq here
  encodeLike(c, tmpl, 7, pkt, sizeof pkt);
  CHECK(pkt[5] == 0x44 && pkt[6] == (uint8_t)(0x44 + 0xDF));
  // not a packet of any family
  uint8_t junk[7] = {0x11, 0, 0, 0, 0, 0, 0};
  Msg d;
  CHECK(!decode(junk, 7, &d));
}

static void testInterpret() {
  Msg m{};
  Key k;
  m.proto = P_RGBW;
  m.cmd = 0x05;                       // zone 2 on
  CHECK(interpret(m, &k) && k.op == OP_ON && k.zone == 2);
  m.cmd = 0x06 | 0x10;                // zone 2 off, held: night
  CHECK(interpret(m, &k) && k.op == OP_NIGHT && k.zone == 2);
  m.cmd = 0x01 | 0x10;
  CHECK(interpret(m, &k) && k.op == OP_WHITE && k.zone == 0);
  // rgbw brightness and colour through plan and back, all values
  for (int v = 0; v <= 100; v += 5) {
    uint8_t seq = 0;
    Msg out[4];
    size_t n = plan(P_RGBW, 1, 1, OP_BRIGHT, v, -1, &seq, out, 4);
    CHECK(n == 2 && interpret(out[1], &k) && k.op == OP_BRIGHT && abs(k.value - v) <= 4);
  }
  for (int h = 0; h < 360; h += 30) {
    uint8_t seq = 0;
    Msg out[4];
    plan(P_RGBW, 1, 1, OP_HUE, h, -1, &seq, out, 4);
    CHECK(interpret(out[1], &k) && k.op == OP_HUE && (abs(k.value - h) <= 2 || abs(k.value - h) >= 358));
  }
  // cct: each zone's on/off, the held keys, the steps
  m = Msg{};
  m.proto = P_CCT;
  const uint8_t on[5] = {0x05, 0x08, 0x0D, 0x07, 0x02}, off[5] = {0x09, 0x0B, 0x03, 0x0A, 0x06};
  for (uint8_t z = 0; z < 5; z++) {
    m.cmd = on[z];
    CHECK(interpret(m, &k) && k.op == OP_ON && k.zone == z);
    m.cmd = off[z];
    CHECK(interpret(m, &k) && k.op == OP_OFF && k.zone == z);
    m.cmd = (uint8_t)(off[z] | 0x10);
    CHECK(interpret(m, &k) && k.op == OP_NIGHT && k.zone == z);
    m.cmd = (uint8_t)(on[z] | 0x10);
    CHECK(interpret(m, &k) && k.op == OP_FULL && k.zone == z);
  }
  m.cmd = 0x0C;
  CHECK(interpret(m, &k) && k.op == OP_BRIGHT_UP);
  m.cmd = 0x0F;
  CHECK(interpret(m, &k) && k.op == OP_WARMER);
  // V2: brightness, colour temperature, saturation by value
  for (int v = 0; v <= 100; v += 10) {
    uint8_t seq = 0;
    Msg out[2];
    CHECK(plan(P_RGB_CCT, 7, 1, OP_BRIGHT, v, -1, &seq, out, 2) == 1);
    CHECK(interpret(out[0], &k) && k.op == OP_BRIGHT && k.value == v);
    plan(P_RGB_CCT, 7, 1, OP_SAT, v, -1, &seq, out, 2);
    CHECK(interpret(out[0], &k) && k.op == OP_SAT && k.value == v);
  }
  {
    uint8_t seq = 0;
    Msg out[2];
    plan(P_RGB_CCT, 7, 1, OP_CT, MIRED_MIN, -1, &seq, out, 2);
    CHECK(interpret(out[0], &k) && k.op == OP_CT && k.value == MIRED_MIN);
    plan(P_RGB_CCT, 7, 1, OP_CT, MIRED_MAX, -1, &seq, out, 2);
    CHECK(interpret(out[0], &k) && k.op == OP_CT && k.value == MIRED_MAX);
    // a V2 packet's whole way: plan, encode (scrambled), PL1167 frame, unwrap, decode, interpret
    plan(P_FUT089, 0x4242, 7, OP_OFF, 0, -1, &seq, out, 2);
    uint8_t pkt[9], tx[32], back[9];
    size_t n = encode(out[0], pkt, sizeof pkt);
    size_t fl = plWrap(*radioOf(P_FUT089), pkt, tx, sizeof tx);
    Msg d;
    CHECK(plUnwrap(*radioOf(P_FUT089), tx, fl, back) && decode(back, n, &d));
    CHECK(d.proto == P_FUT089 && d.id == 0x4242 && interpret(d, &k) && k.op == OP_OFF && k.zone == 7);
  }
  // the CCT's colour temperature direction: higher K is cooler
  CHECK(kelvinOf(153) == 6536 && miredOf(2700) == 370);
}

static void testPlan() {
  uint8_t seq = 0;
  Msg out[32];
  // cct brightness by value from an unknown level: select, all the way down, then 5 steps up
  size_t n = plan(P_CCT, 1, 2, OP_BRIGHT, 50, -1, &seq, out, 32);
  CHECK(n == 1 + 10 + 5);
  CHECK(out[0].cmd == 0x0D && out[1].cmd == 0x04 && out[11].cmd == 0x0C);
  CHECK(seq == n && out[3].seq == 3);
  // from a known level: only the difference
  n = plan(P_CCT, 1, 2, OP_BRIGHT, 50, 30, &seq, out, 32);
  CHECK(n == 1 + 2 && out[2].cmd == 0x0C);
  n = plan(P_CCT, 1, 2, OP_CT, MIRED_MAX, MIRED_MIN, &seq, out, 32);   // cold -> warm: 10 warmer steps
  CHECK(n == 11 && out[10].cmd == 0x0F);
  // relative keys on a family that sets values directly become values
  Key k;
  n = plan(P_RGB_CCT, 1, 1, OP_BRIGHT_UP, 0, 70, &seq, out, 32);
  CHECK(n == 1 && interpret(out[0], &k) && k.op == OP_BRIGHT && k.value == 80);
  // pairing is the zone's ON (sent long), unpairing five ONs
  CHECK(plan(P_RGB_CCT, 1, 1, OP_PAIR, 0, -1, &seq, out, 32) == 1);
  CHECK(plan(P_CCT, 1, 3, OP_UNPAIR, 0, -1, &seq, out, 32) == 5 && out[4].cmd == 0x07);
  // things a family cannot do: nothing
  CHECK(plan(P_CCT, 1, 1, OP_HUE, 120, -1, &seq, out, 32) == 0);
  CHECK(plan(P_RGB_CCT, 1, 5, OP_ON, 0, -1, &seq, out, 32) == 0);   // zone 5 of 4
  CHECK(plan(P_RAW, 1, 1, OP_ON, 0, -1, &seq, out, 32) == 0);
}

// Bits of src written into dst at a bit offset (MSB first).
static void putBits(uint8_t* dst, size_t at, const uint8_t* src, size_t nbits) {
  for (size_t i = 0; i < nbits; i++) {
    int b = (src[i >> 3] >> (7 - (i & 7))) & 1;
    size_t o = at + i;
    if (b) dst[o >> 3] |= (uint8_t)(0x80 >> (o & 7));
    else dst[o >> 3] &= (uint8_t)~(0x80 >> (o & 7));
  }
}

static void testClassify() {
  // a cct frame (the sync word, then the frame) three bits into some noise
  uint8_t buf[32];
  for (int i = 0; i < 32; i++) buf[i] = (uint8_t)(0x5A ^ (i * 37));
  const Radio& r = *radioOf(P_CCT);
  uint8_t pkt[7] = {0x5A, 0x12, 0x34, 0x01, 0x08, 0x07, 0x07}, fr[32], air[4];
  size_t fl = plWrap(r, pkt, fr, sizeof fr);
  uint8_t reg[5];
  plAddress(r, reg);
  for (int i = 0; i < 4; i++) air[i] = reg[3 - i];
  putBits(buf, 3, air, 32);
  putBits(buf, 35, fr, fl * 8);
  Guess g;
  CHECK(classify(buf, 32, &g) && g.kind == K_PL1167 && g.crcOk && g.proto == P_CCT && g.len == 7);
  CHECK(memcmp(g.payload, pkt, 7) == 0);
  // an Enhanced ShockBurst frame: 5-byte address, 9-bit control (length 4), payload, CRC
  uint8_t esb[16];
  memset(esb, 0, sizeof esb);
  const uint8_t addr[5] = {0xE7, 0xE7, 0xE7, 0xE7, 0xE7}, pl[4] = {0xDE, 0xAD, 0xBE, 0xEF};
  putBits(esb, 0, addr, 40);
  uint8_t pcf[2] = {(uint8_t)((4 << 2) | 0x01), 0x00};   // length 4, PID 1, NO_ACK 0
  putBits(esb, 40, pcf, 9);
  putBits(esb, 49, pl, 32);
  uint16_t c = crcEsbBits(esb, 81);
  uint8_t cb[2] = {(uint8_t)(c >> 8), (uint8_t)c};
  putBits(esb, 81, cb, 16);
  memset(buf, 0xFF, sizeof buf);
  putBits(buf, 5, esb, 97);
  CHECK(classify(buf, 20, &g) && g.kind == K_ESB && g.aw == 5 && g.len == 4 && memcmp(g.payload, pl, 4) == 0);
  // an XN297: its preamble, then scrambled bytes
  memset(buf, 0, sizeof buf);
  const uint8_t pre[3] = {0x71, 0x0F, 0x55};
  uint8_t x[12];
  // the address as it is, the payload bytes least significant bit first (as the XN297 sends them)
  for (int i = 0; i < 12; i++) x[i] = (uint8_t)((i < 5 ? 0x30 + i : rev8((uint8_t)(0x30 + i))) ^ xn297Scramble((size_t)i));
  putBits(buf, 6, pre, 24);
  putBits(buf, 30, x, 96);
  CHECK(classify(buf, 24, &g) && g.kind == K_XN297 && g.addr[0] == 0x30 && g.addr[4] == 0x34 && g.payload[0] == 0x35 && g.payload[1] == 0x36);
  // noise is nothing
  for (int i = 0; i < 32; i++) buf[i] = (uint8_t)(i * 73 + 11);
  CHECK(!classify(buf, 32, &g) || g.kind != K_PL1167);
}

static void testCounter() {
  uint8_t a[4] = {1, 2, 9, 7}, b[4] = {1, 2, 10, 3}, c[4] = {1, 2, 11, 1}, d[4] = {1, 2, 12, 0};
  const uint8_t* p[4] = {a, b, c, d};
  uint8_t lens[4] = {4, 4, 4, 4}, step = 0;
  CHECK(findCounter(p, lens, 4, &step) == 2 && step == 1);
  CHECK(findCounter(p, lens, 2, &step) == -1);   // two are not enough
  uint8_t e[4] = {1, 2, 14, 0};
  const uint8_t* q[3] = {a, b, e};
  CHECK(findCounter(q, lens, 3, &step) == -1);
  lens[1] = 3;
  CHECK(findCounter(p, lens, 4, &step) == -1);
}

static void testBle() {
  const uint8_t ls[] = {0x02, 0x01, 0x02, 0x0B, 0x03, 0xF0, 0x08, 1, 2, 3, 4, 5, 6, 7, 8};
  const uint8_t fl[] = {0x0B, 0x03, 0x77, 0xF8, 1, 2, 3, 4, 5, 6, 7, 8};
  const uint8_t zj[] = {0x02, 0x01, 0x06, 0x0B, 0xFF, 0xF9, 0x08, 1, 2, 3, 4, 5, 6, 7, 8};
  const uint8_t other[] = {0x02, 0x01, 0x06, 0x05, 0xFF, 0x4C, 0x00, 0x10, 0x05};
  CHECK(bleFamily(ls, sizeof ls) == BF_LAMPSMART);
  CHECK(bleFamily(fl, sizeof fl) == BF_FANLAMP);
  CHECK(bleFamily(zj, sizeof zj) == BF_ZHIJIA);
  CHECK(bleFamily(other, sizeof other) == BF_NONE);
  CHECK(bleFamily(ls, 4) == BF_NONE);   // cut short
  uint8_t h[4];
  size_t n = 0;
  CHECK(hexIn("a1:B2 c3", h, 4, &n) && n == 3 && h[1] == 0xB2);
  CHECK(!hexIn("a1b", h, 4, &n) && !hexIn("zz", h, 4, &n));
}

static void testLight() {
  Light l = lightDefaults();
  CHECK(!l.on && l.bright == 100);
  Key k{OP_ON, 1, 0};
  CHECK(apply(&l, k) && l.on);
  CHECK(!apply(&l, k));   // nothing changes the second time
  k = Key{OP_BRIGHT_DOWN, 1, 0};
  for (int i = 0; i < 20; i++) apply(&l, k);
  CHECK(l.bright == 1 && l.on);   // steps stop at the bottom, it stays on
  k = Key{OP_BRIGHT, 1, 0};
  apply(&l, k);
  CHECK(!l.on);                    // brightness 0: off
  k = Key{OP_NIGHT, 1, 0};
  apply(&l, k);
  CHECK(l.on && l.mode == LM_NIGHT);
  k = Key{OP_ON, 1, 0};
  apply(&l, k);
  CHECK(l.mode == LM_WHITE);
  k = Key{OP_HUE, 1, 400};
  apply(&l, k);
  CHECK(l.hue == 359 && l.mode == LM_COLOR);
  k = Key{OP_WARMER, 1, 0};
  l.mired = MIRED_MAX - 5;
  apply(&l, k);
  CHECK(l.mired == MIRED_MAX && l.mode == LM_WHITE);
  k = Key{OP_HALF, 1, 0};
  apply(&l, k);
  CHECK(l.bright == 50);
  CHECK_STR(modeName(LM_NIGHT), "night");
  Feat f = featOf(P_CCT);
  CHECK(f.bright && f.ct && !f.color && f.night);
  f = featOf(P_RGB_CCT);
  CHECK(f.color && f.sat && f.ct && f.white);
  f = featOf(P_RAW);
  CHECK(!f.onoff);
}

static void testRecords() {
  RawKey k;
  memset(&k, 0, sizeof k);
  strcpy(k.id, "ceiling_on");
  strcpy(k.name, "Ceiling on");
  strcpy(k.remote, "ceiling");
  k.backend = B_NRF24; k.nch = 3; k.ch[0] = 9; k.ch[1] = 40; k.ch[2] = 71; k.rate = RATE_1M; k.aw = 4;
  k.addr[0] = 0xA4; k.addr[1] = 0xD1; k.addr[2] = 0x28; k.addr[3] = 0x5E;
  k.len = 11;
  for (int i = 0; i < 11; i++) k.data[i] = (uint8_t)(i * 3);
  k.ctr = 6; k.ctrStep = 1; k.zone = 1; k.func = OP_ON; k.repeats = 0;
  uint8_t buf[KEY_BYTES_MAX];
  size_t n = encodeKey(k, buf, sizeof buf);
  RawKey b;
  CHECK(n > 0 && decodeKey(buf, n, &b) && b.len == 11 && b.ctr == 6 && strcmp(b.remote, "ceiling") == 0 && b.func == OP_ON);
  CHECK(sameKey(k, b));
  buf[n - 1] = 0xFF;   // repeats 255: still a byte; a broken func is refused
  buf[n - 2] = 99;
  CHECK(!decodeKey(buf, n, &b));
  CHECK(!decodeKey(buf, n - 3, &b));
  char code[80];
  keyCode(k, code, sizeof code);
  CHECK_STR(code, "nrf24 ch 9/40/71 1M addr 5e28d1a4 len 11 +counter");
  uint8_t d[32];
  keyData(k, 3, d);
  CHECK(d[6] == (uint8_t)(18 + 3) && d[5] == 15);
  RawKey c = k;
  c.data[6] = 0x77;   // only the counting byte differs: the same key
  CHECK(sameKey(k, c));
  c.data[2] = 0;
  CHECK(!sameKey(k, c));

  Remote r = remoteDefaults();
  strcpy(r.id, "living");
  strcpy(r.name, "Living room");
  r.proto = P_FUT089; r.rid = 0x1A2B; r.zones = 8; r.all = true; r.cloned = true; r.seq = 77; r.tlen = 9;
  for (int i = 0; i < 9; i++) r.tmpl[i] = (uint8_t)i;
  strcpy(r.zname[2], "Sofa");
  uint8_t rb[REMOTE_BYTES_MAX];
  n = encodeRemote(r, rb, sizeof rb);
  Remote q;
  CHECK(n > 0 && decodeRemote(rb, n, &q) && q.rid == 0x1A2B && q.zones == 8 && q.all && q.cloned && q.seq == 77);
  CHECK(strcmp(q.zname[2], "Sofa") == 0 && q.tmpl[8] == 8);
  char nm[40];
  zoneName(q, 3, nm, sizeof nm);
  CHECK_STR(nm, "Sofa");
  zoneName(q, 4, nm, sizeof nm);
  CHECK_STR(nm, "Living room 4");
  zoneName(q, 0, nm, sizeof nm);
  CHECK_STR(nm, "Living room all");
  lightId(q, 0, nm, sizeof nm);
  CHECK_STR(nm, "living_all");
  lightId(q, 5, nm, sizeof nm);
  CHECK_STR(nm, "living_5");
  q.zones = 9;
  CHECK(checkRemote(q) != nullptr);
  q.zones = 4;
  q.proto = P_CCT;
  q.rid = 0;
  CHECK(checkRemote(q) != nullptr);   // a Mi-Light remote needs its id
  q.proto = P_RAW;
  CHECK(checkRemote(q) == nullptr);
  uint32_t rid = 0;
  CHECK(parseRid("0x1a2b", &rid) && rid == 0x1A2B);
  CHECK(parseRid("1a2b3c4d", &rid) && rid == 0x1A2B3C4D && ridOk(P_BLE, rid) && !ridOk(P_CCT, rid));
  CHECK(parseRid("BEEF", &rid) && rid == 0xBEEF);
  CHECK(parseRid("1234", &rid) && rid == 0x1234);   // four digits: hex, as the remotes print them
  CHECK(parseRid("300", &rid) && rid == 300);
  CHECK(!parseRid("0", &rid) && !parseRid("0xffffffff", &rid) && !parseRid("x", &rid));
  CHECK(!ridOk(P_CCT, 0xFFFF) && ridOk(P_CCT, 0xFFFE));
  char t[12];
  ridText(0x00AB, t);
  CHECK_STR(t, "0x00ab");
  ridText(0x1A2B3C4D, t);
  CHECK_STR(t, "0x1a2b3c4d");
  CHECK(newRid(P_CCT, 0) != 0 && newRid(P_CCT, 0xFFFF) != 0xFFFF && newRid(P_CCT, 0x12345678) <= 0xFFFF);
  CHECK(newRid(P_BLE, 0x12345678) == 0x12345678 && newRid(P_BLE, 0) != 0);
  // a BLE lamp's remote: a 32-bit id and its variant survive the record
  Remote bl = remoteDefaults();
  strcpy(bl.id, "bedroom");
  strcpy(bl.name, "Bedroom");
  bl.proto = P_BLE; bl.rid = 0xC0FFEE11; bl.variant = 4; bl.zones = 1;
  n = encodeRemote(bl, rb, sizeof rb);
  CHECK(n > 0 && decodeRemote(rb, n, &q) && q.rid == 0xC0FFEE11 && q.variant == 4 && q.proto == P_BLE);
  bl.variant = 6;
  CHECK(checkRemote(bl) != nullptr);
  bl.variant = 0; bl.rid = 0;
  CHECK(checkRemote(bl) != nullptr);
}

static void testRawRemote() {
  RawKey k[5];
  memset(k, 0, sizeof k);
  const char* ids[5] = {"on", "off", "up", "down", "night"};
  uint8_t fn[5] = {OP_ON, OP_OFF, OP_BRIGHT_UP, OP_BRIGHT_DOWN, OP_NIGHT};
  uint8_t zones[5] = {1, 1, 0, 0, 2};
  for (int i = 0; i < 5; i++) {
    strcpy(k[i].id, ids[i]);
    strcpy(k[i].remote, "cl");
    k[i].func = fn[i];
    k[i].zone = zones[i];
  }
  Feat f = featRaw(k, 5, "cl", 1);
  CHECK(f.onoff && f.bright && f.brightStep && !f.ct && !f.night);
  f = featRaw(k, 5, "cl", 2);
  CHECK(!f.onoff && f.bright && f.night);
  CHECK(rawKeyFor(k, 5, "cl", 1, OP_BRIGHT_UP) == 2);
  CHECK(rawKeyFor(k, 5, "cl", 2, OP_ON) == -1);
  CHECK(rawKeyFor(k, 5, "other", 1, OP_ON) == -1);
  CHECK(funcOk(OP_FULL) && !funcOk(OP_HUE) && !funcOk(OP_PAIR));
}

static void testSettingsAndPins() {
  char buf[96];
  Settings s = settingsDefaults();
  CHECK(!s.enabled && s.nrf && !s.ble && s.pa == 2 && s.repeats == 20);
  // the default pins: the user's S3 wiring (SCK 12, MISO 13, MOSI 11, CE 16, CSN 17, no IRQ); never GPIO 10
  CHECK(s.sck == 12 && s.miso == 13 && s.mosi == 11 && s.ce == 16 && s.csn == 17 && s.irq == -1);
  CHECK(checkSettings(s, buf, sizeof buf) == nullptr);
  s.enabled = true;
  CHECK(checkSettings(s, buf, sizeof buf) == nullptr);
  // (1.3.0) a board without a free GPIO header (the SLZB): BLE on, the nRF24 off, no pins claimed
  Settings nb = settingsDefaults(false);
  CHECK(!nb.enabled && !nb.nrf && nb.ble && nb.sck == -1 && nb.miso == -1 && nb.mosi == -1 && nb.csn == -1 && nb.ce == -1 && nb.irq == -1);
  int8_t npp[6];
  const char* nrr[6];
  bool nii[6], nsh[6];
  CHECK(settingsPins(nb, npp, nrr, nii, nsh) == 0);
  Settings wb = settingsDefaults(true);
  CHECK(wb.nrf && !wb.ble && wb.sck == 12);
  s.ce = -1;
  CHECK(checkSettings(s, buf, sizeof buf) != nullptr);   // no CE
  s.sck = 12; s.miso = 13; s.mosi = 11; s.csn = 14; s.ce = 21; s.irq = 47;
  CHECK(checkSettings(s, buf, sizeof buf) == nullptr);
  s.ce = 14;
  CHECK(checkSettings(s, buf, sizeof buf) != nullptr);   // CSN and CE the same GPIO
  s.ce = 21;
  s.nrf = false;
  CHECK(checkSettings(s, buf, sizeof buf) != nullptr);   // neither backend
  s.ble = true;
  CHECK(checkSettings(s, buf, sizeof buf) == nullptr);
  s.repeats = 0;
  CHECK(checkSettings(s, buf, sizeof buf) != nullptr);
  // the SPI bus shared with a CC1101 (rf433): the same lines, each its own CSN
  pins::reset();
  pins::Claim cc[4] = {{12, false, "SCK", true}, {13, true, "MISO", true}, {11, false, "MOSI", true}, {10, false, "CSN"}};
  CHECK(pins::set("rf433", cc, 4));
  // the default nRF24 pins all fit beside the CC1101 on the same bus (its CSN 10 is its own)
  {
    Settings d = settingsDefaults();
    int8_t dp[6];
    const char* dr[6];
    bool di[6], ds[6];
    size_t dn = settingsPins(d, dp, dr, di, ds);
    bool all = true;
    for (size_t i = 0; i < dn; i++) all = all && pins::problemFor(dp[i], di[i], "lightremote", led::T_ESP32S3, buf, sizeof buf, ds[i] ? dr[i] : nullptr) == nullptr;
    CHECK(all);
  }
  CHECK(pins::problemFor(12, false, "lightremote", led::T_ESP32S3, buf, sizeof buf, "SCK") == nullptr);
  CHECK(pins::problemFor(13, true, "lightremote", led::T_ESP32S3, buf, sizeof buf, "MISO") == nullptr);
  CHECK(pins::problemFor(12, false, "lightremote", led::T_ESP32S3, buf, sizeof buf) != nullptr);          // not as a bus line
  CHECK(pins::problemFor(12, false, "lightremote", led::T_ESP32S3, buf, sizeof buf, "MOSI") != nullptr);  // another line
  CHECK(pins::problemFor(10, false, "lightremote", led::T_ESP32S3, buf, sizeof buf, "SCK") != nullptr);   // its CSN is its own
  pins::reset();
  pins::Claim ir[1] = {{12, false, "IR send"}};
  pins::set("ir", ir, 1);
  CHECK(pins::problemFor(12, false, "lightremote", led::T_ESP32S3, buf, sizeof buf, "SCK") != nullptr);   // not a bus
  pins::reset();
  int8_t p[6];
  const char* r[6];
  bool in[6], sh[6];
  s.nrf = true;
  CHECK(settingsPins(s, p, r, in, sh) == 6 && sh[0] && sh[2] && !sh[3] && in[5]);
}

// BLE-advertisement lamps: build and parse every variant, the CRC and whitening, the channels, the
// keys a heard frame means; the frames of one variant are not taken as another's.
static void testBleLamp() {
  uint8_t s[20] = {0};
  bl::whiten(s, 20, 0x25);
  bool any = false;
  for (int i = 0; i < 20; i++) any = any || s[i];
  CHECK(any);
  bl::whiten(s, 20, 0x25);   // its own inverse
  bool zero = true;
  for (int i = 0; i < 20; i++) zero = zero && !s[i];
  CHECK(zero);
  const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  CHECK(bl::crcCcitt(check, 9, 0xFFFF) == 0x29B1);   // CRC-16/CCITT-FALSE
  for (int v = 0; v < bl::N_VARIANTS; v++) {
    bl::Frame f{};
    f.variant = (uint8_t)v; f.id = 0xC0FFEE11; f.group = 1; f.cmd = bl::C_PAIR; f.seq = 7; f.seed = (uint16_t)(0x1234 + v * 77);
    uint8_t adv[31];
    size_t n = bl::build(f, adv, sizeof adv);
    CHECK(n == bl::ADV_LEN && adv[0] == 0x02 && adv[4] == bl::variant(v)->adType);
    bl::Frame g;
    CHECK(bl::parse(adv, n, &g) && g.variant == v && g.id == 0xC0FFEE11 && g.cmd == bl::C_PAIR && g.seq == 7 && g.group == 1);
    CHECK(bleFamily(adv, n) != BF_NONE);
    adv[15] ^= 0x01;   // one bit: the CRC refuses it
    CHECK(!bl::parse(adv, n, &g));
  }
  CHECK(bl::parseVariant("zhijia_v2") == 5 && bl::parseVariant("x") == -1 && bl::variant(6) == nullptr);
  // brightness and colour temperature as the two channels and back
  for (int b = 10; b <= 100; b += 30)
    for (int m = MIRED_MIN; m <= MIRED_MAX; m += 31) {
      uint8_t c, w;
      bl::channels(b, m, &c, &w);
      int b2, m2;
      bl::fromChannels(c, w, &b2, &m2);
      CHECK(abs(b2 - b) <= 1 && abs(m2 - m) <= 8);
    }
  Light l = lightDefaults();
  bl::Frame f{};
  CHECK(bl::frameFor(OP_BRIGHT, 40, l, &f) && f.cmd == bl::C_DIM);
  Key k[2];
  CHECK(bl::keysOf(f, k) == 2 && k[0].op == OP_BRIGHT && abs(k[0].value - 40) <= 1 && k[1].op == OP_CT);
  CHECK(bl::frameFor(OP_NIGHT, 0, l, &f) && bl::keysOf(f, k) == 1 && k[0].op == OP_NIGHT);
  CHECK(bl::frameFor(OP_UNPAIR, 0, l, &f) && f.cmd == bl::C_UNPAIR && bl::keysOf(f, k) == 1 && k[0].op == OP_UNPAIR);
  CHECK(!bl::frameFor(OP_HUE, 10, l, &f));
  Feat ft = featOf(P_BLE);
  CHECK(ft.onoff && ft.bright && ft.ct && ft.night && ft.pair && !ft.color);
}


// ---- (diagnostics) lr_diag.h --------------------------------------------------------------------------------
// A register model of RF24 1.4.11 on an nRF24L01+ (what its methods write, as RF24.cpp does), with CE
// and a microsecond clock, so the set-up and the RPD sweep can be checked register by register. CE is a
// wire of its own: what the GPIO drives (ce) reaches the chip only while ceWired; ceStuckHigh is pin 3 on
// 3.3 V. The chip sends a TX FIFO payload only after CE was high >= 10 us in TX mode, receives (RPD,
// noise captures) only with CE high in RX mode; rpdWorks false is an RPD-less clone.
struct FakeRF24 {
  uint8_t r[0x20];
  uint8_t p0[5], p1[5];
  uint8_t addrWidth = 5, cfg = 0;
  bool ce = false, p0rx = false;
  int fifo = 2;               // stale payloads from before
  uint32_t t = 0, ceSince = 0, chAt = 0;
  int writesInRx = 0;         // RF_CH / RF_SETUP / SETUP_AW / addresses written with CE high
  int rpdEarly = 0;           // RPD read too soon after CE high or a channel change
  bool onAir[126] = {false};
  bool clone = false;         // a clone that ignores SETUP_AW 0
  bool ceWired = true, ceStuckHigh = false, rpdWorks = true;
  int txFifo = 0, sent = 0, breaths = 0;
  uint32_t ceHighTx = 0, txDoneAt = 0, polls = 0;
  int noiseEvery = 0;         // a noise capture every n-th available() while receiving (0: none)
  bool noiseOnAirOnly = false; // ... only on the channels with something on the air
  bool chipCe() const { return ceStuckHigh || (ceWired && ce); }
  bool receiving() const { return chipCe() && (cfg & dg::CFG_PRIM_RX) && (cfg & dg::CFG_PWR_UP); }
  FakeRF24() {
    memset(r, 0, sizeof r);
    r[dg::R_SETUP_AW] = 3; r[dg::R_EN_AA] = 0x3F; r[dg::R_EN_RXADDR] = 3; r[dg::R_RF_CH] = 76; r[dg::R_RF_SETUP] = 0x07;
    r[dg::R_SETUP_RETR] = 0x5F; r[dg::R_STATUS] = 0x4E; r[dg::R_DYNPD] = 0x01; r[dg::R_FEATURE] = 0x04;
    for (int i = 0; i < 6; i++) r[dg::R_RX_PW_P0 + i] = 32;
    memset(p0, 0xE7, 5); memset(p1, 0xC2, 5);
    cfg = dg::CFG_EN_CRC | dg::CFG_CRCO | dg::CFG_PWR_UP;
    r[dg::R_CONFIG] = cfg;
  }
  void w(uint8_t reg, uint8_t v) {
    if (ce && (reg == dg::R_RF_CH || reg == dg::R_RF_SETUP || reg == dg::R_SETUP_AW)) writesInRx++;
    if (reg == dg::R_SETUP_AW && clone && v == 0) v = 1;
    if (reg == dg::R_STATUS) { r[reg] = (uint8_t)(r[reg] & ~v); return; }
    r[reg] = v;
    if (reg == dg::R_RF_CH) chAt = t;
  }
  void stopListening() { ce = false; cfg = (uint8_t)(cfg & ~dg::CFG_PRIM_RX); w(dg::R_CONFIG, cfg); w(dg::R_EN_RXADDR, (uint8_t)(r[dg::R_EN_RXADDR] | 1)); }
  void setAutoAck(bool e) { w(dg::R_EN_AA, e ? 0x3F : 0); }
  void disableDynamicPayloads() { w(dg::R_FEATURE, 0); w(dg::R_DYNPD, 0); }
  void disableCRC() { cfg = (uint8_t)(cfg & ~dg::CFG_EN_CRC); w(dg::R_CONFIG, cfg); }
  void setRetries(uint8_t d, uint8_t c) { w(dg::R_SETUP_RETR, (uint8_t)((d & 0xF) << 4 | (c & 0xF))); }
  void setAddressWidth(uint8_t a) {
    a = (uint8_t)(a - 2);
    if (a) { w(dg::R_SETUP_AW, a % 4); addrWidth = (uint8_t)(a % 4 + 2); }
    else { w(dg::R_SETUP_AW, 0); addrWidth = 2; }
  }
  void setRate(uint8_t rate) {
    uint8_t s = (uint8_t)(r[dg::R_RF_SETUP] & ~(dg::RF_DR_LOW | dg::RF_DR_HIGH));
    if (rate == RATE_250K) s |= dg::RF_DR_LOW;
    else if (rate == RATE_2M) s |= dg::RF_DR_HIGH;
    w(dg::R_RF_SETUP, s);
  }
  void setChannel(uint8_t c) { w(dg::R_RF_CH, c > 125 ? 125 : c); }
  void setPayloadSize(uint8_t n) { for (int i = 0; i < 6; i++) w((uint8_t)(dg::R_RX_PW_P0 + i), n < 1 ? 1 : n > 32 ? 32 : n); }
  void closeReadingPipe(uint8_t p) { w(dg::R_EN_RXADDR, (uint8_t)(r[dg::R_EN_RXADDR] & ~(1 << p))); if (!p) p0rx = false; }
  void openReadingPipe(uint8_t c, const uint8_t* a) {
    if (ce) writesInRx++;
    if (c == 0) { memcpy(p0, a, addrWidth); p0rx = true; }
    if (c == 1) memcpy(p1, a, addrWidth);
    w(dg::R_EN_RXADDR, (uint8_t)(r[dg::R_EN_RXADDR] | (1 << c)));
  }
  void flush_rx() { fifo = 0; }
  void startListening() {
    cfg |= dg::CFG_PRIM_RX | dg::CFG_PWR_UP;
    w(dg::R_CONFIG, cfg);
    w(dg::R_STATUS, 0x70);
    ce = true; ceSince = t;
    if (!p0rx) closeReadingPipe(0);
  }
  bool testRPD() {
    uint32_t since = ceSince > chAt ? ceSince : chAt;
    bool ok = ce && (cfg & dg::CFG_PRIM_RX) && t - since >= dg::RPD_SETTLE_US;
    if (!ok) rpdEarly++;
    return ok && receiving() && rpdWorks && onAir[r[dg::R_RF_CH]];
  }
  void ceWrite(bool on) { if (on && !ce) ceSince = t; ce = on; if (!on) ceHighTx = 0; }
  void waitUs(uint32_t us) {
    if ((cfg & dg::CFG_PWR_UP) && !(cfg & dg::CFG_PRIM_RX) && txFifo && !txDoneAt && chipCe()) {
      ceHighTx += us;
      if (ceHighTx >= 10) txDoneAt = t + 130 + 310;   // PLL settling, then 32 bytes and the header at 1 Mbps
    }
    t += us;
    if (txDoneAt && t >= txDoneAt) { txFifo--; sent++; r[dg::R_STATUS] |= dg::ST_TX_DS; txDoneAt = 0; ceHighTx = 0; }
  }
  void clearStatus() { w(dg::R_STATUS, 0x70); }
  void openWritingPipe(const uint8_t* a) { memcpy(p0, a, addrWidth); }
  void startFastWrite(const void*, uint8_t, bool, bool startTx = true) { if (txFifo < 3) txFifo++; if (startTx) ceWrite(true); }
  uint8_t flush_tx() { txFifo = 0; txDoneAt = 0; return r[dg::R_STATUS]; }
  bool available() {
    if (!receiving() || !noiseEvery) return false;
    if (noiseOnAirOnly && !onAir[r[dg::R_RF_CH]]) return false;
    return ++polls % (uint32_t)noiseEvery == 0;
  }
  void read(void* b, uint8_t n) { memset(b, 0, n); }
  void breathe() { breaths++; }
  uint8_t reg(uint8_t x) {
    if (x == dg::R_FIFO_STATUS)
      return (uint8_t)((txFifo == 0 ? dg::FIFO_TX_EMPTY : 0) | (txFifo >= 3 ? dg::FIFO_TX_FULL : 0) | (fifo == 0 ? dg::FIFO_RX_EMPTY : 0));
    return x == dg::R_CONFIG ? cfg : r[x];
  }
  void regs(uint8_t x, uint8_t* b, uint8_t n) { memcpy(b, x == dg::R_RX_ADDR_P0 ? p0 : p1, n > 5 ? 5 : n); }
};

static void testListenRegs() {
  // Goodspeed's promiscuous set-up: 2-byte address 00 AA, CRC and auto-ack off, 32 bytes, only pipe 1
  FakeRF24 rf;
  dg::Listen l;
  CHECK(dg::listenFor(dg::V_AA, 40, RATE_2M, &l) && l.aw == 2 && l.len == 32 && l.addr[0] == 0xAA && l.addr[1] == 0x00);
  dg::applyListen(rf, l);
  CHECK(rf.r[dg::R_SETUP_AW] == 0);                        // the "illegal" 2-byte width
  CHECK(rf.p1[0] == 0xAA && rf.p1[1] == 0x00);             // register order: on the air 00 AA
  CHECK(rf.r[dg::R_EN_AA] == 0 && !(rf.cfg & dg::CFG_EN_CRC));
  CHECK(rf.r[dg::R_EN_RXADDR] == 0x02);                    // pipe 0 (its reset address E7E7) closed
  CHECK(rf.r[dg::R_DYNPD] == 0 && rf.r[dg::R_FEATURE] == 0 && rf.r[dg::R_RX_PW_P1] == 32);
  CHECK(rf.r[dg::R_RF_CH] == 40 && (rf.r[dg::R_RF_SETUP] & 0x28) == dg::RF_DR_HIGH);
  CHECK((rf.cfg & (dg::CFG_PRIM_RX | dg::CFG_PWR_UP)) == (dg::CFG_PRIM_RX | dg::CFG_PWR_UP) && rf.ce);
  CHECK(rf.fifo == 0 && (rf.r[dg::R_STATUS] & 0x70) == 0);  // stale payloads flushed, RX_DR cleared
  CHECK(rf.writesInRx == 0);                               // every set-up register written in standby
  char why[64];
  CHECK(dg::verifyListen(rf, l, why, sizeof why) == 0 && why[0] == 0);
  // 250 kbps: RF_DR_LOW alone; the 00 55 variant
  CHECK(dg::listenFor(dg::V_55, 3, RATE_250K, &l));
  dg::applyListen(rf, l);
  CHECK((rf.r[dg::R_RF_SETUP] & 0x28) == dg::RF_DR_LOW && rf.p1[0] == 0x55 && rf.r[dg::R_RF_CH] == 3);
  CHECK(dg::verifyListen(rf, l, why, sizeof why) == 0);
  // the XN297's preamble 71 0F 55 as a 3-byte address (register order 55 0F 71)
  CHECK(dg::listenFor(dg::V_XN297, 77, RATE_1M, &l) && l.aw == 3);
  dg::applyListen(rf, l);
  CHECK(rf.r[dg::R_SETUP_AW] == 1 && rf.p1[0] == 0x55 && rf.p1[1] == 0x0F && rf.p1[2] == 0x71 && (rf.r[dg::R_RF_SETUP] & 0x28) == 0);
  CHECK(dg::verifyListen(rf, l, why, sizeof why) == 0);
  // a Mi-Light sync word: 4 bytes, the radio's channels 2 MHz up (PL1167: 2402 + n)
  CHECK(dg::listenFor(dg::V_PL1, 11, RATE_1M, &l) && l.aw == 4);
  uint8_t a[5];
  plAddress(*radioAt(1), a);
  CHECK(memcmp(l.addr, a, 4) == 0);
  uint8_t chs[3];
  CHECK(dg::varChannels(dg::V_PL1, chs) && chs[0] == 11 && chs[1] == 42 && chs[2] == 73);   // RGBW: PL1167 9/40/71
  CHECK(!dg::varChannels(dg::V_AA, chs) && dg::plToNrf(9) == 11);
  CHECK(!dg::listenFor(dg::V_COUNT, 1, RATE_1M, &l) && !dg::listenFor(dg::V_AA, 126, RATE_1M, &l));
  // a clone that does not take the 2-byte width: the read-back says so
  FakeRF24 cl;
  cl.clone = true;
  dg::listenFor(dg::V_AA, 10, RATE_1M, &l);
  dg::applyListen(cl, l);
  CHECK(dg::verifyListen(cl, l, why, sizeof why) == 1);
  CHECK_STR(why, "SETUP_AW reads 01, wrote 00");
  CHECK_STR(dg::varName(dg::V_XN297), "xn297");
}

static void testRpd() {
  FakeRF24 rf;
  dg::Listen l;
  dg::listenFor(dg::V_AA, 0, RATE_1M, &l);
  dg::applyListen(rf, l);
  rf.onAir[37] = rf.onAir[38] = true;
  int hits = 0;
  for (uint8_t c = 0; c < dg::NCH; c++) hits += dg::rpdSample(rf, c, 50) ? 1 : 0;   // a too short dwell is raised to 170 us
  CHECK(hits == 2 && rf.rpdEarly == 0 && rf.writesInRx == 0);
  CHECK(rf.t >= (uint32_t)dg::NCH * dg::RPD_SETTLE_US);
  // reading RPD right after a channel change is what the sweep must not do
  rf.setChannel(37);
  CHECK(!rf.testRPD() && rf.rpdEarly == 1);
}

static void testActivity() {
  dg::Activity a;
  a.reset();
  auto sweep = [&](std::vector<int> on) {
    for (uint8_t c = 0; c < dg::NCH; c++) {
      bool h = false;
      for (int x : on) h = h || x == c;
      a.sample(c, h);
    }
  };
  // baseline: Wi-Fi around 37 busy half the time, nothing else
  for (int i = 0; i < 10; i++) sweep(i % 2 ? std::vector<int>{36, 37, 38} : std::vector<int>{});
  CHECK(a.sweeps[dg::PH_BASE] == 10 && a.next == 0);
  CHECK(dg::ratePm(a, dg::PH_BASE, 37) == 500 && dg::ratePm(a, dg::PH_BASE, 20) == 0);
  CHECK(dg::chFlag(a, 37) == dg::CF_BUSY && dg::chFlag(a, 20) == dg::CF_QUIET);
  a.setPhase(dg::PH_PRESS);
  CHECK(a.phase == dg::PH_PRESS && a.sweeps[dg::PH_BASE] == 10 && a.sweeps[dg::PH_PRESS] == 0);
  // pressing: the remote on 20 and 71 most sweeps, Wi-Fi as before, 37 a little more
  for (int i = 0; i < 10; i++) {
    std::vector<int> on = {20, 71};
    if (i % 2) { on.push_back(36); on.push_back(37); on.push_back(38); }
    if (i == 3) on.erase(on.begin());
    sweep(on);
  }
  CHECK(dg::ratePm(a, dg::PH_PRESS, 20) == 900 && dg::ratePm(a, dg::PH_PRESS, 71) == 1000);
  CHECK(dg::chFlag(a, 20) == dg::CF_PRESS && dg::chFlag(a, 71) == dg::CF_PRESS);
  CHECK(dg::chFlag(a, 37) == dg::CF_BUSY);   // Wi-Fi is not the remote
  uint8_t top[4];
  size_t n = dg::pressChannels(a, top, 4);
  CHECK(n == 2 && top[0] == 71 && top[1] == 20);
  CHECK(a.level[71] >= 150 && a.level[20] > 0 && a.level[5] == 0);
  // busy in the baseline but far more while pressing (a remote on a Wi-Fi channel)
  dg::Activity b;
  b.reset();
  for (int i = 0; i < 10; i++) for (uint8_t c = 0; c < dg::NCH; c++) b.sample(c, c == 50 && i % 5 == 0);
  b.setPhase(dg::PH_PRESS);
  for (int i = 0; i < 10; i++) for (uint8_t c = 0; c < dg::NCH; c++) b.sample(c, c == 50 && i % 5 != 0);
  CHECK(dg::chFlag(b, 50) == dg::CF_MORE && dg::pressChannels(b, top, 4) == 1 && top[0] == 50);
  // too few pressing sweeps say nothing yet; back to the baseline starts anew
  dg::Activity c;
  c.reset();
  c.setPhase(dg::PH_PRESS);
  for (int i = 0; i < 2; i++) for (uint8_t ch = 0; ch < dg::NCH; ch++) c.sample(ch, ch == 9);
  CHECK(dg::chFlag(c, 9) != dg::CF_PRESS);
  c.setPhase(dg::PH_BASE);
  CHECK(c.sweeps[1] == 0 && c.hits[1][9] == 0 && c.phase == dg::PH_BASE);
  // Wi-Fi 1/6/11 and BLE's advertising channels
  CHECK(dg::wifiCentre(1) == 12 && dg::wifiCentre(6) == 37 && dg::wifiCentre(11) == 62 && dg::wifiCentre(14) == 84);
  CHECK(dg::wifiCovers(6, 26) && dg::wifiCovers(6, 48) && !dg::wifiCovers(6, 49) && !dg::wifiCovers(1, 24));
  CHECK(dg::bleAdvAt(2) == 37 && dg::bleAdvAt(26) == 38 && dg::bleAdvAt(80) == 39 && dg::bleAdvAt(3) == 0);
}

// "Test radio" end to end: the CE line (a TX packet that only goes when CE is pulsed), the receiver
// (RPD hits and noise captures on the gateway's own Wi-Fi), what the steps say, the all-zero activity.
static void testRadioTest() {
  auto none = [](uint32_t) {};
  dg::TxTest tx;
  // a good chip: the payload waits in the TX FIFO until the CE pulse, then TX_DS
  FakeRF24 rf;
  rf.startFastWrite("x", 1, true, false);
  rf.cfg = (uint8_t)(rf.cfg & ~dg::CFG_PRIM_RX);
  rf.waitUs(2000);
  CHECK(rf.sent == 0 && !(rf.r[dg::R_STATUS] & dg::ST_TX_DS));   // CE low: nothing goes
  rf.flush_tx();
  dg::txTest(rf, 76, &tx);
  CHECK(tx.res == dg::TX_OK && rf.sent == 1 && tx.us >= dg::CE_PULSE_US && tx.us < 1000);
  CHECK(rf.r[dg::R_EN_AA] == 0 && rf.r[dg::R_RF_CH] == 76 && (rf.r[dg::R_SETUP_RETR] & 0x0F) == 0);   // auto-ack off, no retries
  CHECK(rf.txFifo == 0 && !(rf.r[dg::R_STATUS] & dg::ST_TX_DS) && !rf.ce);   // flushed, cleared, CE low
  CHECK_STR(dg::txName(tx.res), "ok");
  // the RX set-up comes back after it
  dg::Listen l;
  dg::listenFor(dg::V_AA, 0, RATE_1M, &l);
  dg::applyListen(rf, l);
  char why[64];
  CHECK(dg::verifyListen(rf, l, why, sizeof why) == 0 && rf.receiving());
  // CE not wired: SPI fine, the packet stays in the FIFO
  FakeRF24 nc;
  nc.ceWired = false;
  dg::txTest(nc, 76, &tx);
  CHECK(tx.res == dg::TX_NO_CE && nc.sent == 0 && !(tx.fifo & dg::FIFO_TX_EMPTY) && tx.us >= dg::TX_WAIT_US);
  CHECK(nc.txFifo == 0);   // flushed afterwards
  // CE stuck high (pin 3 on 3.3 V): it goes before the pulse
  FakeRF24 hi;
  hi.ceStuckHigh = true;
  dg::txTest(hi, 76, &tx);
  CHECK(tx.res == dg::TX_CE_HIGH && hi.sent == 1);

  // the receiver on the own Wi-Fi channel 6: nRF24 ch 27-47
  uint8_t from, to;
  dg::rxBand(true, 6, &from, &to);
  CHECK(from == 27 && to == 47);
  dg::rxBand(true, 1, &from, &to);
  CHECK(from == 2 && to == 22);
  dg::rxBand(false, 6, &from, &to);
  CHECK(from == 0 && to == 125);
  dg::rxBand(true, 0, &from, &to);
  CHECK(from == 0 && to == 125);
  auto wifiOn = [](FakeRF24& f) { for (int c = 26; c <= 48; c++) f.onAir[c] = true; f.noiseEvery = 20; };
  dg::RxProbe p;
  FakeRF24 good;
  wifiOn(good);
  int kicks = 0;
  dg::rxProbe(good, 27, 47, 200, 1000, 4000, [&](uint32_t) { kicks++; }, &p);
  CHECK(p.rpdHits == 200 && p.pkts > 0 && p.samples == 200 && kicks == 200 + 21 && good.breaths > 0 && good.rpdEarly == 0);
  CHECK(dg::rxVerdict(true, p.rpdHits, p.pkts) == dg::RXV_OK);
  // CE not wired: the receiver never listens - nothing
  FakeRF24 deaf;
  wifiOn(deaf);
  deaf.ceWired = false;
  dg::rxProbe(deaf, 27, 47, 200, 1000, 4000, none, &p);
  CHECK(p.rpdHits == 0 && p.pkts == 0 && dg::rxVerdict(true, p.rpdHits, p.pkts) == dg::RXV_DEAF);
  // an RPD-less clone: noise captures, no RPD hit -> channel activity counts noise captures
  FakeRF24 nordp;
  wifiOn(nordp);
  nordp.rpdWorks = false;
  dg::rxProbe(nordp, 27, 47, 200, 1000, 4000, none, &p);
  CHECK(p.rpdHits == 0 && p.pkts > 0);
  uint8_t v = dg::rxVerdict(true, p.rpdHits, p.pkts);
  CHECK(v == dg::RXV_NO_RPD && dg::measureFor(v) == dg::MS_NOISE && dg::measureFor(dg::RXV_OK) == dg::MS_RPD);
  // the combinations
  CHECK(dg::rxVerdict(true, 5, 0) == dg::RXV_OK && dg::rxVerdict(true, 5, 9) == dg::RXV_OK);
  CHECK(dg::rxVerdict(true, 0, 9) == dg::RXV_NO_RPD && dg::rxVerdict(true, 0, 0) == dg::RXV_DEAF);
  CHECK(dg::rxVerdict(false, 0, 3) == dg::RXV_OK_NOWIFI && dg::rxVerdict(false, 2, 0) == dg::RXV_OK_NOWIFI);
  CHECK(dg::rxVerdict(false, 0, 0) == dg::RXV_DEAF_NOWIFI);
  CHECK_STR(dg::rxvName(dg::RXV_NO_RPD), "no_rpd");

  // what the steps say
  dg::RadioTest rt;
  memset(&rt, 0, sizeof rt);
  rt.done = rt.spi = rt.plus = true;
  snprintf(rt.spiText, sizeof rt.spiText, "nRF24L01+ (or compatible) found on SCK12/MISO13/MOSI11 CE16 CSN17");
  rt.ce = 16; rt.txCh = 76; rt.wifi = true; rt.wifiCh = 1;
  rt.tx.res = dg::TX_OK; rt.tx.us = 465;
  rt.rx.from = 2; rt.rx.to = 22; rt.rx.samples = 600; rt.rx.rpdHits = 412; rt.rx.pkts = 37;
  rt.rxv = dg::rxVerdict(true, rt.rx.rpdHits, rt.rx.pkts);
  char b[320];
  CHECK(dg::testSummary(rt, b, sizeof b));
  CHECK_STR(b, "nRF24L01+ (or compatible) found on SCK12/MISO13/MOSI11 CE16 CSN17. CE, transmitter and receiver work.");
  CHECK(dg::testStep(rt, 1, b, sizeof b) == dg::LV_OK);
  CHECK_STR(b, "CE (GPIO 16) works: a test packet went out on ch 76, 0.4 ms after the CE pulse (TX_DS).");
  CHECK(dg::testStep(rt, 2, b, sizeof b) == dg::LV_OK && strstr(b, "412 RPD hits in 600 samples on ch 2-22") && strstr(b, "37 noise packets"));
  CHECK(dg::testStep(rt, 3, b, sizeof b) == dg::LV_OK);
  // the user's module: CE does not reach the chip, so it hears nothing either
  rt.tx.res = dg::TX_NO_CE; rt.tx.fifo = 0x01; rt.rx.rpdHits = 0; rt.rx.pkts = 0;
  rt.rxv = dg::rxVerdict(true, 0, 0);
  CHECK(!dg::testSummary(rt, b, sizeof b));
  CHECK(strstr(b, "CE (module pin 3) does not reach the chip: check the wire to GPIO 16") == b);
  CHECK(dg::testStep(rt, 2, b, sizeof b) == dg::LV_FAIL && strstr(b, "not even the gateway's own Wi-Fi (ch 2-22, Wi-Fi channel 1)") &&
        strstr(b, "Expected while CE does not reach the chip"));
  CHECK(dg::testStep(rt, 3, b, sizeof b) == dg::LV_SKIP && strstr(b, "Fix CE first"));
  // it sends but is deaf: the supply
  rt.tx.res = dg::TX_OK;
  CHECK(!dg::testSummary(rt, b, sizeof b) && strstr(b, "The receiver hears nothing") == b && !strstr(b, "Expected while CE"));
  CHECK(dg::testStep(rt, 3, b, sizeof b) == dg::LV_WARN && strstr(b, "transmits but does not receive") && strstr(b, "10 uF") &&
        strstr(b, "PA+LNA"));
  // an RPD-less clone passes, with a warning
  rt.rx.pkts = 14;
  rt.rxv = dg::rxVerdict(true, 0, 14);
  CHECK(dg::testSummary(rt, b, sizeof b) && strstr(b, "RPD-less clone: Channel activity counts noise packets instead"));
  // Ethernet only: no own Wi-Fi to listen to
  rt.wifi = false; rt.wifiCh = 0; rt.rx.from = 0; rt.rx.to = 125; rt.rx.rpdHits = 3; rt.rx.pkts = 20;
  rt.rxv = dg::rxVerdict(false, 3, 20);
  CHECK(dg::testStep(rt, 2, b, sizeof b) == dg::LV_OK && strstr(b, "No Wi-Fi of its own (Ethernet): the own-Wi-Fi check is skipped"));
  // nothing answers on SPI: the rest is skipped
  dg::RadioTest none0;
  memset(&none0, 0, sizeof none0);
  snprintf(none0.spiText, sizeof none0.spiText, "Nothing answers on SCK12/MISO13/MOSI11 CE16 CSN17");
  CHECK(!dg::testSummary(none0, b, sizeof b) && strstr(b, "Nothing answers") == b);
  CHECK(dg::testStep(none0, 1, b, sizeof b) == dg::LV_SKIP && dg::testStep(none0, 2, b, sizeof b) == dg::LV_SKIP);
  CHECK_STR(dg::stepName(1), "ce_tx");
  CHECK_STR(dg::levelName(dg::LV_FAIL), "fail");
}

// Channel activity: all zero after the baseline is a deaf receiver; an RPD-less clone counts noise captures
static void testActivityDeaf() {
  dg::Activity a;
  a.reset();
  for (int s = 0; s < dg::SILENT_SWEEPS - 1; s++) for (uint8_t c = 0; c < dg::NCH; c++) a.sample(c, false);
  CHECK(!dg::allSilent(a));                 // the baseline is not over yet
  for (uint8_t c = 0; c < dg::NCH; c++) a.sample(c, false);
  CHECK(dg::allSilent(a));                  // 10 sweeps, every channel 0, the own Wi-Fi too
  a.setPhase(dg::PH_PRESS);
  for (int s = 0; s < 20; s++) for (uint8_t c = 0; c < dg::NCH; c++) a.sample(c, false);
  CHECK(dg::allSilent(a));
  a.sample(0, false);
  a.sample(1, true);                        // one hit anywhere: not deaf
  CHECK(!dg::allSilent(a));
  dg::Activity b;
  b.reset();
  for (int s = 0; s < 12; s++) for (uint8_t c = 0; c < dg::NCH; c++) b.sample(c, c == 37 && s % 3 == 0);
  CHECK(!dg::allSilent(b));                 // Wi-Fi heard in the baseline
  // the user's chip seen through the model: CE not wired, Wi-Fi on the air, every sweep all zero
  FakeRF24 rf;
  rf.ceWired = false;
  for (int c = 26; c <= 48; c++) rf.onAir[c] = true;
  dg::Listen l;
  dg::listenFor(dg::V_AA, 0, RATE_1M, &l);
  dg::applyListen(rf, l);
  dg::Activity u;
  u.reset();
  for (int s = 0; s < 12; s++) for (uint8_t c = 0; c < dg::NCH; c++) u.sample(c, dg::actSample(rf, dg::MS_RPD, c, 200));
  CHECK(dg::allSilent(u));
  // the fallback measure: an RPD-less clone hears the remote on 20 as noise captures, RPD sees nothing
  FakeRF24 cl;
  cl.rpdWorks = false;
  cl.noiseEvery = 3;
  cl.noiseOnAirOnly = true;
  cl.onAir[20] = true;
  dg::applyListen(cl, l);
  dg::Activity r, n;
  r.reset(); n.reset();
  for (int s = 0; s < 3; s++) for (uint8_t c = 0; c < dg::NCH; c++) r.sample(c, dg::actSample(cl, dg::MS_RPD, c, 200));
  for (int s = 0; s < 3; s++) for (uint8_t c = 0; c < dg::NCH; c++) n.sample(c, dg::actSample(cl, dg::MS_NOISE, c, 200));
  CHECK(r.hits[0][20] == 0 && n.hits[0][20] == 3 && n.hits[0][19] == 0 && n.hits[0][21] == 0);
  CHECK(dg::noiseSample(cl, 20, 1000) > 0 && dg::noiseSample(cl, 30, 1000) == 0);
  CHECK_STR(dg::measureName(dg::MS_NOISE), "noise");
}

static void testRawGroups() {
  static dg::RawRing ring;
  ring.reset();
  uint8_t noise[32], pkt[32];
  // noise in the baseline, then a packet repeated (its tail noise) while pressing, then another key
  for (int i = 0; i < 5; i++) {
    for (int k = 0; k < 32; k++) noise[k] = (uint8_t)(i * 59 + k * 13 + 7);
    ring.add(100, 20, RATE_1M, dg::V_AA, dg::PH_BASE, false, noise, 32);
  }
  const uint8_t key1[10] = {0x71, 0xC4, 0xA2, 0x12, 0x34, 0x01, 0x05, 0x44, 0x9A, 0x3C};
  for (int i = 0; i < 4; i++) {
    memset(pkt, 0, 32);
    memcpy(pkt, key1, 10);
    for (int k = 10; k < 32; k++) pkt[k] = (uint8_t)(i * 31 + k);
    ring.add(200, i < 3 ? 20 : 71, RATE_1M, dg::V_AA, dg::PH_PRESS, true, pkt, 32);
  }
  uint8_t key2[10];
  memcpy(key2, key1, 10);
  key2[5] = 0x02; key2[6] = 0x06; key2[9] = 0x77;
  for (int i = 0; i < 2; i++) {
    memset(pkt, 0, 32);
    memcpy(pkt, key2, 10);
    for (int k = 10; k < 32; k++) pkt[k] = (uint8_t)(i * 17 + k * 3);
    ring.add(300, 20, RATE_1M, dg::V_AA, dg::PH_PRESS, true, pkt, 32);
  }
  dg::Group g[dg::N_GROUP];
  size_t n = dg::groupRaw(ring, g, dg::N_GROUP);
  CHECK(n == 7);   // the 5 noise captures alone, the two keys apart (their byte 5 differs)
  CHECK(g[0].count == 4 && g[0].press == 4 && g[0].stable == 10 && dg::groupReal(g[0]));
  CHECK((g[0].chMask[20 >> 3] & (1 << (20 & 7))) && (g[0].chMask[71 >> 3] & (1 << (71 & 7))));
  CHECK(g[1].count == 2 && g[1].stable == 10 && dg::groupReal(g[1]));
  CHECK(g[2].count == 1 && !dg::groupReal(g[2]) && g[2].base == 1);
  const uint8_t* ps[2] = {g[0].d, g[1].d};
  CHECK(dg::changeMask(ps, 2, 10) == ((1u << 5) | (1u << 6) | (1u << 9)));
  CHECK(dg::changeMask(ps, 1, 10) == 0);
  // the ring wraps: only the newest N_RAW stay
  for (int i = 0; i < 100; i++) ring.add(400, 1, RATE_2M, dg::V_55, dg::PH_PRESS, false, key1, 10);
  n = dg::groupRaw(ring, g, dg::N_GROUP);
  CHECK(n == 1 && g[0].count == dg::N_RAW && g[0].rate == RATE_2M && g[0].stable == 10);
  // the XN297 bytes: the address xored with the table, the payload also bit-reversed
  uint8_t air[8], back[8];
  const uint8_t plain[8] = {0x01, 0x02, 0x03, 0x04, 0x05, 0xA0, 0x0F, 0x33};
  for (int i = 0; i < 8; i++) air[i] = (uint8_t)((i < 5 ? plain[i] : rev8(plain[i])) ^ xn297Scramble((size_t)i));
  dg::xn297Descramble(air, 8, 5, back);
  CHECK(memcmp(back, plain, 8) == 0);
  dg::VarCounts vc;
  vc.reset();
  CHECK(vc.n[1][dg::V_XN297][2] == 0 && vc.ms[0] == 0);
}

static void testBursts() {
  static dg::BleBursts b;
  b.reset(1000);
  const uint8_t phone[6] = {0x5C, 1, 2, 3, 4, 5}, remote[6] = {0xC1, 9, 8, 7, 6, 5}, beacon[6] = {0xA4, 1, 1, 1, 1, 1};
  uint8_t adv[12] = {0x02, 0x01, 0x06, 0x08, 0xFF, 0xF0, 0xFF, 0x10, 0x20, 0x00, 0x00, 0x00};
  // baseline 5 s: the phone 2/s, the beacon 1/s; the remote silent
  for (uint32_t t = 1000; t < 6000; t += 100) {
    if (t % 500 == 0) b.add(phone, 1, -70, adv, 12, t);
    if (t % 1000 == 0) b.add(beacon, 0, -80, adv, 8, t);
  }
  b.setPhase(dg::PH_PRESS, 6000);
  // pressing 5 s: the phone as before, the beacon now 10/s (a key held next to it?), the remote 20/s with a counter
  for (uint32_t t = 6000; t < 11000; t += 50) {
    if (t % 500 == 0) b.add(phone, 1, -70, adv, 12, t);
    if (t % 100 == 0) b.add(beacon, 0, -80, adv, 8, t);
    uint8_t r[12];
    memcpy(r, adv, 12);
    r[9] = (uint8_t)(t / 250);
    b.add(remote, 1, -45, r, 12, t);
  }
  const dg::BleDev *ph = nullptr, *re = nullptr, *be = nullptr;
  for (const auto& d : b.d) {
    if (!d.n) continue;
    if (!memcmp(d.mac, phone, 6)) ph = &d;
    if (!memcmp(d.mac, remote, 6)) re = &d;
    if (!memcmp(d.mac, beacon, 6)) be = &d;
  }
  CHECK(ph && re && be);
  CHECK(!dg::isBurst(b, *ph, 11000));
  CHECK(dg::isBurst(b, *re, 11000) && re->cnt[0] == 0 && re->cnt[1] == 100 && re->rssiMax == -45);
  CHECK(dg::isBurst(b, *be, 11000) && dg::rate10s(b, *be, dg::PH_BASE, 11000) == 10 && dg::rate10s(b, *be, dg::PH_PRESS, 11000) == 100);
  CHECK(re->np == 4);
  const uint8_t* ps[4] = {re->pl[0], re->pl[1], re->pl[2], re->pl[3]};
  CHECK(dg::changeMask(ps, 4, 12) == (1u << 9));
  CHECK(dg::bleDev(b, re->n) == re && !dg::bleDev(b, 999));
  // many other advertisers do not push a burst out of the table
  for (int i = 0; i < 60; i++) {
    uint8_t m[6] = {0x40, 0, 0, 0, 0, (uint8_t)i};
    b.add(m, 1, -90, adv, 12, 11000 + (uint32_t)i);
  }
  bool still = false;
  for (const auto& d : b.d) still = still || (d.n && !memcmp(d.mac, remote, 6));
  CHECK(still && b.adverts > 200);
  // nothing is a burst before the pressing window
  b.reset(0);
  for (uint32_t t = 0; t < 1000; t += 10) b.add(remote, 1, -45, adv, 12, t);
  CHECK(!dg::isBurst(b, b.d[0], 1000));
}

static void testLayout() {
  // three keys of a made-up remote: 2 id bytes, a command, a counter, a sum8 over bytes 0..4
  uint8_t k[4][6] = {{0xB4, 0x7E, 0x01, 0x10, 0, 0}, {0xB4, 0x7E, 0x02, 0x11, 0, 0}, {0xB4, 0x7E, 0x07, 0x12, 0, 0}, {0xB4, 0x7E, 0x0A, 0x13, 0, 0}};
  for (auto& x : k) { x[4] = 0x5A; dg::putCheck(dg::CK_SUM8, x, 6, 0, 5); }
  CHECK(k[0][5] == (uint8_t)(0xB4 + 0x7E + 0x01 + 0x10 + 0x5A));
  const uint8_t* ps[4] = {k[0], k[1], k[2], k[3]};
  int8_t ctr[4] = {3, 3, -1, 3};
  dg::Layout l;
  CHECK(dg::analyseLayout(ps, ctr, 4, 6, &l));
  CHECK(l.check == dg::CK_SUM8 && l.checkFrom == 0 && l.checkAt == 5);
  CHECK(l.counter == 3 && l.cmd == (1u << 2) && l.same == ((1u << 0) | (1u << 1) | (1u << 4)));
  CHECK(l.idFrom == 0 && l.idLen == 2);
  const uint8_t id[2] = {0x12, 0x99};
  uint8_t out[6];
  dg::withId(l, k[1], id, out);
  CHECK(out[0] == 0x12 && out[1] == 0x99 && out[2] == 0x02 && out[3] == 0x11 && dg::checkOk(dg::CK_SUM8, out, 6, 0, 5));
  // a CRC-16 (big-endian) at the end over bytes 1..
  uint8_t c[3][8] = {{0xAA, 1, 2, 3, 0x40, 9, 0, 0}, {0xAA, 1, 2, 3, 0x41, 4, 0, 0}, {0xAA, 1, 2, 3, 0x42, 7, 0, 0}};
  for (auto& x : c) dg::putCheck(dg::CK_CRC16, x, 8, 1, 6);
  const uint8_t* qs[3] = {c[0], c[1], c[2]};
  CHECK(dg::analyseLayout(qs, nullptr, 3, 8, &l) && l.check == dg::CK_CRC16 && l.checkFrom == 1 && l.checkAt == 6);
  CHECK(l.idFrom == 0 && l.idLen == 4 && l.counter == -1);
  CHECK(dg::checkOf(dg::CK_CRC16, (const uint8_t*)"123456789", 0, 9) == 0x29B1);   // CRC-16/CCITT-FALSE
  CHECK(dg::checkOf(dg::CK_CRC8, (const uint8_t*)"123456789", 0, 9) == 0xF4);      // CRC-8 (poly 07)
  CHECK(dg::checkOf(dg::CK_XOR8, k[0], 0, 2) == (0xB4 ^ 0x7E) && dg::checkOf(dg::CK_NEGSUM8, k[0], 0, 1) == 0x4C);
  // without a fitting checksum: none (and identical packets tell nothing)
  uint8_t r[2][5] = {{1, 2, 3, 4, 5}, {1, 2, 9, 4, 0x77}};
  const uint8_t* rs[2] = {r[0], r[1]};
  CHECK(dg::analyseLayout(rs, nullptr, 2, 5, &l) && l.check == dg::CK_NONE && l.cmd == ((1u << 2) | (1u << 4)));
  CHECK(!dg::analyseLayout(rs, nullptr, 1, 5, &l));
  CHECK(dg::parseCheck("crc16le") == dg::CK_CRC16LE && dg::parseCheck("x") == -1);
  // a key with a checksum: its counter moves and the checksum follows; the record keeps it
  RawKey key;
  memset(&key, 0, sizeof key);
  strcpy(key.id, "on"); strcpy(key.name, "On"); strcpy(key.remote, "hall");
  key.backend = B_NRF24; key.nch = 1; key.ch[0] = 20; key.rate = RATE_1M; key.aw = 2; key.addr[0] = 0xAA;
  key.len = 6; memcpy(key.data, k[0], 6); key.ctr = 3; key.ctrStep = 1; key.zone = 1; key.func = OP_ON;
  key.ck = dg::CK_SUM8; key.ckFrom = 0; key.ckAt = 5;
  uint8_t d[32];
  keyData(key, 2, d);
  CHECK(d[3] == 0x12 && dg::checkOk(dg::CK_SUM8, d, 6, 0, 5) && d[5] != k[0][5]);
  uint8_t rec[KEY_BYTES_MAX];
  size_t rn = encodeKey(key, rec, sizeof rec);
  RawKey back;
  CHECK(rn && decodeKey(rec, rn, &back) && back.ck == dg::CK_SUM8 && back.ckAt == 5 && back.ckFrom == 0);
  RawKey heard = key;
  memcpy(heard.data, d, 6);
  CHECK(sameKey(key, heard));   // the counter and the checksum aside
  key.ck = 0;
  size_t rn0 = encodeKey(key, rec, sizeof rec);
  CHECK(rn0 + 4 == rn && decodeKey(rec, rn0, &back) && back.ck == 0);   // the old record, unchanged
  char code[80];
  key.ck = dg::CK_SUM8;
  keyCode(key, code, sizeof code);
  CHECK(strstr(code, "+check") != nullptr);
}

int main() {
  testListenRegs();
  testRpd();
  testActivity();
  testRadioTest();
  testActivityDeaf();
  testRawGroups();
  testBursts();
  testLayout();
  testBleLamp();
  testBitsAndCrc();
  testPlFrames();
  testV2();
  testPackets();
  testInterpret();
  testPlan();
  testClassify();
  testCounter();
  testBle();
  testLight();
  testRecords();
  testRawRemote();
  testSettingsAndPins();
  printf("\nlightremote: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
