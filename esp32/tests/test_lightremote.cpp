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
  for (int i = 0; i < 12; i++) x[i] = (uint8_t)((0x30 + i) ^ xn297Scramble((size_t)i));
  putBits(buf, 6, pre, 24);
  putBits(buf, 30, x, 96);
  CHECK(classify(buf, 24, &g) && g.kind == K_XN297 && g.addr[0] == 0x30 && g.payload[0] == 0x35);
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

int main() {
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
