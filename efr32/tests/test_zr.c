/* ZIGMon radio - native tests of the firmware's portable parts (zr_frame, zr_app, zr_pins) against
 * the host HAL. Run with `make -C efr32 test`. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/zr_app.h"
#include "../src/zr_ext.h"
#include "../src/zr_frame.h"
#include "../src/zr_pins.h"
#include "../src/zr_proto.h"
#include "host_hal.h"

static int g_fail, g_pass;
#define CHECK(c)                                                         \
  do {                                                                   \
    if (c) g_pass++;                                                     \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } \
  } while (0)

/* ---- the frames the EFR32 sent (H.out), decoded ---------------------------------------------- */
static zr_frame_t g_got[64];
static int g_nGot;
static void collect(void) {
  zr_rx_t rx;
  zr_rx_init(&rx);
  g_nGot = 0;
  for (size_t i = 0; i < H.outN; i++) {
    zr_frame_t f;
    if (zr_rx_byte(&rx, H.out[i], &f) && g_nGot < 64) g_got[g_nGot++] = f;
  }
  CHECK(rx.bad == 0);
  H.outN = 0;
}
static const zr_frame_t* find(uint8_t type) {
  for (int i = 0; i < g_nGot; i++)
    if (g_got[i].type == type) return &g_got[i];
  return NULL;
}
static int count(uint8_t type) {
  int n = 0;
  for (int i = 0; i < g_nGot; i++) n += g_got[i].type == type;
  return n;
}

static uint8_t g_seq;
static void send(uint8_t type, const uint8_t* p, size_t n) {
  uint8_t w[ZR_MAX_WIRE];
  size_t m = zr_frame_build(type, g_seq++, p, n, w, sizeof w);
  CHECK(m > 0);
  for (size_t i = 0; i < m; i++) zr_uart_byte(w[i]);
}
/* a request, and its answer's status */
static int ask(uint8_t type, const uint8_t* p, size_t n) {
  CHECK(!ZR_IS_EVENT(ZR_ANSWER(type)));   /* (1.1.2) the gateway reads 0xC0.. as events: the answer would be lost */
  H.outN = 0;
  send(type, p, n);
  collect();
  const zr_frame_t* a = find(ZR_ANSWER(type));
  CHECK(a != NULL);
  if (!a) return -1;
  CHECK(a->seq == (uint8_t)(g_seq - 1));
  return a->len ? a->payload[0] : -1;
}
static void run(uint32_t ms) {
  for (uint32_t i = 0; i < ms; i++) {
    H.now++;
    zr_poll();
  }
}

/* ---- framing ------------------------------------------------------------------------------------ */
static void testCrc(void) {
  printf("CRC-16/CCITT-FALSE\n");
  CHECK(zr_crc16((const uint8_t*)"123456789", 9, 0xFFFF) == 0x29B1);
  CHECK(zr_crc16(NULL, 0, 0xFFFF) == 0xFFFF);
}

static void testCobs(void) {
  printf("COBS\n");
  struct { uint8_t in[8]; size_t n; uint8_t out[10]; size_t m; } v[] = {
      {{0x00}, 1, {0x01, 0x01}, 2},
      {{0x00, 0x00}, 2, {0x01, 0x01, 0x01}, 3},
      {{0x11, 0x22, 0x00, 0x33}, 4, {0x03, 0x11, 0x22, 0x02, 0x33}, 5},
      {{0x11, 0x22, 0x33, 0x44}, 4, {0x05, 0x11, 0x22, 0x33, 0x44}, 5},
      {{0x11, 0x00, 0x00, 0x00}, 4, {0x02, 0x11, 0x01, 0x01, 0x01}, 5},
  };
  for (size_t i = 0; i < sizeof v / sizeof v[0]; i++) {
    uint8_t e[16], d[16];
    size_t m = zr_cobs_encode(v[i].in, v[i].n, e, sizeof e);
    CHECK(m == v[i].m && memcmp(e, v[i].out, m) == 0);
    CHECK(zr_cobs_decode(e, m, d, sizeof d) == v[i].n && memcmp(d, v[i].in, v[i].n) == 0);
  }
  /* 254 and 255 non-zero bytes: the 0xFF block */
  uint8_t big[600], e[700], d[700];
  for (size_t n = 250; n <= 260; n++) {
    for (size_t i = 0; i < n; i++) big[i] = (uint8_t)(1 + i % 255);
    size_t m = zr_cobs_encode(big, n, e, sizeof e);
    CHECK(m >= n + 1 && m <= n + 2 + n / 254);
    CHECK(memchr(e, 0, m) == NULL);
    CHECK(zr_cobs_decode(e, m, d, sizeof d) == n && memcmp(d, big, n) == 0);
  }
  /* random data with zeros, round trip */
  srand(7);
  for (int t = 0; t < 2000; t++) {
    size_t n = (size_t)(rand() % 300);
    for (size_t i = 0; i < n; i++) big[i] = (uint8_t)(rand() % 4 == 0 ? 0 : rand());
    size_t m = zr_cobs_encode(big, n, e, sizeof e);
    CHECK(m >= n + 1 && memchr(e, 0, m) == NULL);
    if (n) CHECK(zr_cobs_decode(e, m, d, sizeof d) == n && memcmp(d, big, n) == 0);
  }
  /* malformed: a code past the end, a zero inside */
  uint8_t bad1[] = {0x05, 0x11, 0x22};
  CHECK(zr_cobs_decode(bad1, 3, d, sizeof d) == 0);
  uint8_t bad2[] = {0x03, 0x00, 0x22};
  CHECK(zr_cobs_decode(bad2, 3, d, sizeof d) == 0);
  CHECK(zr_cobs_encode(big, 10, e, 5) == 0);   /* short cap */
}

static void testFrames(void) {
  printf("frames: build, decode, CRC, resync, overflow\n");
  uint8_t w[ZR_MAX_WIRE], p[ZR_MAX_PAYLOAD];
  for (size_t i = 0; i < sizeof p; i++) p[i] = (uint8_t)(i * 7);
  zr_rx_t rx;
  zr_rx_init(&rx);
  zr_frame_t f;
  size_t m = zr_frame_build(0x21, 9, p, ZR_MAX_PAYLOAD, w, sizeof w);
  CHECK(m > ZR_MAX_PAYLOAD && m <= ZR_MAX_WIRE && w[m - 1] == 0);
  bool got = false;
  for (size_t i = 0; i < m; i++) got = zr_rx_byte(&rx, w[i], &f);
  CHECK(got && f.type == 0x21 && f.seq == 9 && f.len == ZR_MAX_PAYLOAD && memcmp(f.payload, p, ZR_MAX_PAYLOAD) == 0);
  CHECK(zr_frame_build(0x21, 9, p, ZR_MAX_PAYLOAD + 1, w, sizeof w) == 0);
  /* one flipped bit: the CRC refuses it; the next frame is fine */
  m = zr_frame_build(0x01, 3, (const uint8_t*)"abc", 3, w, sizeof w);
  w[2] ^= 0x10;
  got = false;
  for (size_t i = 0; i < m; i++) got |= zr_rx_byte(&rx, w[i], &f);
  CHECK(!got && rx.bad == 1);
  /* noise before a frame, a frame split anywhere */
  uint8_t noise[] = {0x55, 0x7E, 0x1A, 0x00, 0xFF, 0x00};
  for (size_t i = 0; i < sizeof noise; i++) zr_rx_byte(&rx, noise[i], &f);
  m = zr_frame_build(0x02, 4, NULL, 0, w, sizeof w);
  got = false;
  for (size_t i = 0; i < m; i++) got |= zr_rx_byte(&rx, w[i], &f);
  CHECK(got && f.type == 0x02 && f.len == 0);
  /* a run longer than any frame: dropped, then the decoder recovers */
  for (int i = 0; i < 400; i++) zr_rx_byte(&rx, 0x41, &f);
  uint32_t bad = rx.bad;
  CHECK(!zr_rx_byte(&rx, 0, &f) && rx.bad == bad + 1);
  got = false;
  for (size_t i = 0; i < m; i++) got |= zr_rx_byte(&rx, w[i], &f);
  CHECK(got);
}

/* ---- the protocol ------------------------------------------------------------------------------- */
static void reset(void) {
  memset(&H, 0, sizeof H);
  H.now = 1000;
  zr_init();
  collect();
}

static void testBootPingInfo(void) {
  printf("boot event, ping, info, replay of a lost answer, unknown requests\n");
  memset(&H, 0, sizeof H);
  H.now = 1000;
  zr_init();
  collect();
  const zr_frame_t* b = find(ZR_EV_BOOT);
  CHECK(b && b->len == 9 + 1 + 28 && b->payload[9] == ZR_CRASH_NONE && b->payload[0] == ZR_PROTO_VERSION && b->payload[1] == ZR_VER_MAJOR && b->payload[5] == 0x06);
  CHECK(ask(ZR_PING, (const uint8_t*)"hello", 5) == ZR_ST_OK);
  const zr_frame_t* a = find(ZR_ANSWER(ZR_PING));
  CHECK(a->len == 6 && memcmp(a->payload + 1, "hello", 5) == 0);
  CHECK(ask(ZR_INFO, NULL, 0) == ZR_ST_OK);
  a = find(ZR_ANSWER(ZR_INFO));
  CHECK(a->len == 1 + ZR_INFO_LEN);
  CHECK(a->payload[1] == ZR_PROTO_VERSION && zr_le16(a->payload + 5) & ZR_CAP_GFSK);
  CHECK((int16_t)zr_le16(a->payload + 11) == 315);
  /* (1.0.1) no power set yet: "not set" (0x7FFF), not a number the page shows as -3276.8 dBm */
  CHECK((int16_t)zr_le16(a->payload + 13) == ZR_TX_UNSET);
  /* (1.0.1) the extension after the base: where the radio stands and where packets went */
  {
    const uint8_t* x = a->payload + 1 + ZR_INFO_BASE_LEN;
    CHECK(x[0] == 1 && x[6] == 0 && x[8] == 2 && x[9] == 3 && x[10] == 39 && x[11] == 0x60);
    CHECK(zr_le32(x + 13 + 4 * 4) == 1234 && zr_le32(x + 13 + 4 * 5) == 77 && zr_le32(x + 13 + 4 * 9) == 0x05000003u);
    CHECK((int16_t)zr_le16(x + 13 + 40) == 100);
  }
  /* (1.1.5) the fourth extension, last: the memory */
  {
    const uint8_t* x = a->payload + 1 + ZR_INFO_LEN - ZR_INFO_EXT4_LEN;
    CHECK(x[0] == 4 && zr_le16(x + 1) == 512 && zr_le32(x + 3) == 61234 && zr_le32(x + 7) == 4096 && zr_le32(x + 11) == 3000 &&
          zr_le32(x + 15) == 98765);
  }
  /* the same seq again (our answer was lost): the kept answer, not a second run */
  g_seq--;
  H.outN = 0;
  send(ZR_SET_RADIO, (const uint8_t[]){0x64, 0x00, 0x00}, 3);
  collect();
  CHECK(find(ZR_ANSWER(ZR_SET_RADIO)) != NULL);   /* another type with the same seq: a new request */
  /* the same type and seq: a lost answer, sent again */
  g_seq--;
  H.outN = 0;
  send(ZR_INFO, NULL, 0);
  collect();
  CHECK(find(ZR_ANSWER(ZR_INFO)) != NULL);
  CHECK(ask(0x3E, NULL, 0) == ZR_ST_UNKNOWN);
  CHECK(ask(ZR_SET_RADIO, (const uint8_t[]){0xC8, 0x00, 0x02}, 3) == ZR_ST_BAD_ARG);   /* RF path 2: there is none */
  CHECK(ask(ZR_SET_RADIO, (const uint8_t[]){0x64, 0x00, 0x01}, 3) == ZR_ST_OK && H.rfPath == 1);   /* (1.0.1) path 1 */
  /* (1.0.1) a radio that takes no power: the answer and INFO say "not set", never RAIL's minimum */
  H.noPa = true;
  CHECK(ask(ZR_SET_RADIO, (const uint8_t[]){0x64, 0x00, 0x00}, 3) == ZR_ST_OK);
  a = find(ZR_ANSWER(ZR_SET_RADIO));
  CHECK((int16_t)zr_le16(a->payload + 1) == ZR_TX_UNSET);
  CHECK(ask(ZR_INFO, NULL, 0) == ZR_ST_OK);
  a = find(ZR_ANSWER(ZR_INFO));
  CHECK((int16_t)zr_le16(a->payload + 13) == ZR_TX_UNSET && a->payload[1 + ZR_INFO_BASE_LEN + 3] == 2);
  H.noPa = false;
  /* (1.0.1) the radio self-test: its answer, the channel and time asked; bad arguments refused */
  CHECK(ask(ZR_SELFTEST, (const uint8_t[]){40, 0xE8, 0x03}, 3) == ZR_ST_OK && H.selftestCh == 40 && H.selftestMs == 1000);
  a = find(ZR_ANSWER(ZR_SELFTEST));
  CHECK(a && a->len == 1 + ZR_SELFTEST_LEN + ZR_SELFTEST_EXT_LEN && (int16_t)zr_le16(a->payload + 3) == 4000 && (int8_t)a->payload[8] == -41 &&
        a->payload[11] == 1);
  CHECK(H.lastTxN > 8 && (H.lastTx[0] & 0x0F) == 2 && H.lastTx[1] == H.lastTxN - 2);   /* ADV_NONCONN_IND */
  CHECK(ask(ZR_SELFTEST, (const uint8_t[]){84, 0xE8, 0x03}, 3) == ZR_ST_BAD_ARG);
  CHECK(ask(ZR_SELFTEST, (const uint8_t[]){40, 0xFF, 0xFF}, 3) == ZR_ST_BAD_ARG);
  CHECK(ask(ZR_SELFTEST, (const uint8_t[]){40}, 1) == ZR_ST_BAD_LEN);
  CHECK(ask(ZR_SET_RADIO, (const uint8_t[]){0x2C, 0x01, 0x00}, 3) == ZR_ST_OK);          /* 30.0 dBm asked */
  a = find(ZR_ANSWER(ZR_SET_RADIO));
  CHECK((int16_t)zr_le16(a->payload + 1) == 200);
  CHECK(ask(ZR_PING, (const uint8_t[65]){0}, 65) == ZR_ST_BAD_LEN);
  CHECK(ask(ZR_UART, (const uint8_t[]){1}, 1) == ZR_ST_OK && H.flow);
}

static void advPdu(uint8_t* pdu, uint8_t type, const uint8_t mac[6], const uint8_t* d, uint8_t n, size_t* len) {
  pdu[0] = type | 0x40;
  pdu[1] = (uint8_t)(6 + n);
  for (int i = 0; i < 6; i++) pdu[2 + i] = mac[5 - i];
  memcpy(pdu + 8, d, n);
  *len = 8u + n;
}

static void testBleScan(void) {
  printf("BLE receive: channels, filters, RSSI, duplicates, the ADV event\n");
  reset();
  /* on, 37+38+39, 10 ms each, rssi >= -90, dedup 500 ms, one filter A4:C1:38 */
  uint8_t req[] = {1, 7, 10, 0, (uint8_t)-90, 0xF4, 0x01, 1, 3, 0xA4, 0xC1, 0x38};
  CHECK(ask(ZR_BLE_SCAN, req, sizeof req) == ZR_ST_OK);
  run(35);
  int seen[3] = {0};
  for (int i = 0; i < H.nLog; i++)
    if ((H.log[i] >> 8) == 1) seen[(H.log[i] & 0xFF) - 37]++;
  CHECK(seen[0] >= 1 && seen[1] >= 1 && seen[2] >= 1);
  const uint8_t mac[6] = {0xA4, 0xC1, 0x38, 0x12, 0x34, 0x56}, other[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
  const uint8_t data[] = {0x02, 0x01, 0x06, 0x05, 0x16, 0x1A, 0x18, 0x01, 0x02};
  uint8_t pdu[40];
  size_t n;
  advPdu(pdu, 0, mac, data, sizeof data, &n);
  H.outN = 0;
  zr_on_ble(38, ZR_PHY_1M, 0, -60, pdu, (uint8_t)n);
  collect();
  const zr_frame_t* e = find(ZR_EV_ADV);
  CHECK(e && e->len == 10 + sizeof data);
  CHECK(e->payload[0] == 38 && (int8_t)e->payload[1] == -60 && e->payload[2] == 0x40);
  CHECK(memcmp(e->payload + 3, mac, 6) == 0 && e->payload[9] == sizeof data && memcmp(e->payload + 10, data, sizeof data) == 0);
  /* the same again within 500 ms: dropped; after: passed */
  zr_on_ble(39, ZR_PHY_1M, 0, -61, pdu, (uint8_t)n);
  collect();
  CHECK(count(ZR_EV_ADV) == 0 && zr_stats().dupes == 1);
  H.now += 600;
  zr_on_ble(39, ZR_PHY_1M, 0, -61, pdu, (uint8_t)n);
  collect();
  CHECK(count(ZR_EV_ADV) == 1);
  /* the filter: another address is dropped; too weak too */
  advPdu(pdu, 0, other, data, sizeof data, &n);
  zr_on_ble(37, ZR_PHY_1M, 0, -50, pdu, (uint8_t)n);
  advPdu(pdu, 2, mac, data, 3, &n);
  zr_on_ble(37, ZR_PHY_1M, 0, -95, pdu, (uint8_t)n);
  collect();
  CHECK(count(ZR_EV_ADV) == 0 && zr_stats().filtered == 2);
  /* not an advertisement: SCAN_REQ, CONNECT_IND; a broken length */
  advPdu(pdu, 3, mac, data, 6, &n);
  zr_on_ble(37, ZR_PHY_1M, 0, -50, pdu, (uint8_t)n);
  advPdu(pdu, 0, mac, data, sizeof data, &n);
  pdu[1] = 60;
  zr_on_ble(37, ZR_PHY_1M, 0, -50, pdu, (uint8_t)n);
  collect();
  CHECK(count(ZR_EV_ADV) == 0);
  CHECK(zr_stats().notAdv == 2);   /* (1.0.1) counted: where packets go is visible */
  /* no filter, dedup off: everything */
  uint8_t req2[] = {1, 1, 20, 0, (uint8_t)-127, 0, 0, 0};
  CHECK(ask(ZR_BLE_SCAN, req2, sizeof req2) == ZR_ST_OK);
  advPdu(pdu, 4, other, data, sizeof data, &n);
  for (int i = 0; i < 5; i++) zr_on_ble(37, ZR_PHY_1M, 0, -70, pdu, (uint8_t)n);
  collect();
  CHECK(count(ZR_EV_ADV) == 5);
  /* bad requests */
  uint8_t bad[] = {1, 8, 10, 0, 0, 0, 0, 0};
  CHECK(ask(ZR_BLE_SCAN, bad, sizeof bad) == ZR_ST_BAD_ARG);
  uint8_t bad2[] = {1, 1, 10, 0, 0, 0, 0, 1, 7, 1, 2, 3, 4, 5, 6, 7};
  CHECK(ask(ZR_BLE_SCAN, bad2, sizeof bad2) == ZR_ST_BAD_ARG);
  uint8_t bad3[] = {1, 1, 10, 0, 0, 0, 0, 2, 3, 1, 2};
  CHECK(ask(ZR_BLE_SCAN, bad3, sizeof bad3) == ZR_ST_BAD_LEN);
  /* off: nothing forwarded, the radio idle */
  uint8_t off[] = {0, 0, 10, 0, 0, 0, 0, 0};
  CHECK(ask(ZR_BLE_SCAN, off, sizeof off) == ZR_ST_OK);
  run(5);
  zr_on_ble(37, ZR_PHY_1M, 0, -70, pdu, (uint8_t)n);
  collect();
  CHECK(count(ZR_EV_ADV) == 0 && H.mode == 0);
}

static void testAdvertise(void) {
  printf("BLE advertising: slots, interval, count, TX done\n");
  reset();
  const uint8_t mac[6] = {0xC0, 0x11, 0x22, 0x33, 0x44, 0x55};
  uint8_t req[15 + 5] = {0, 7, 100, 0, 3, 0, 1, 0xC0, 0x11, 0x22, 0x33, 0x44, 0x55, 2, 5, 0x02, 0x01, 0x06, 0x01, 0xFF};
  (void)mac;
  CHECK(ask(ZR_BLE_ADV, req, sizeof req) == ZR_ST_OK);
  run(1);
  CHECK(H.bleTx == 3);     /* one event: on 37, 38 and 39 */
  CHECK(H.lastTxN == 8 + 5 && H.lastTx[0] == (2 | 0x40) && H.lastTx[1] == 11 && H.lastTx[2] == 0x55 && H.lastTx[7] == 0xC0);
  run(98);
  CHECK(H.bleTx == 3);
  run(1);
  CHECK(H.bleTx == 6);
  run(200);
  collect();
  CHECK(H.bleTx == 9);
  const zr_frame_t* d = find(ZR_EV_TXDONE);
  CHECK(d && d->payload[0] == 1 && zr_le16(d->payload + 1) == 3 && d->payload[3] == ZR_ST_OK);
  /* until stopped; a second slot at once; stop all */
  uint8_t req2[15 + 2] = {1, 1, 20, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 2, 2, 0x01, 0x02};
  req[4] = 0;
  CHECK(ask(ZR_BLE_ADV, req, sizeof req) == ZR_ST_OK);
  CHECK(ask(ZR_BLE_ADV, req2, sizeof req2) == ZR_ST_OK);
  int before = H.bleTx;
  run(1000);
  CHECK(H.bleTx - before == 11 * 3 + 51);   /* at once, then every 100 ms (3 channels) and every 20 ms */
  CHECK(ask(ZR_BLE_ADV_STOP, (const uint8_t[]){0xFF}, 1) == ZR_ST_OK);
  before = H.bleTx;
  run(500);
  CHECK(H.bleTx == before);
  /* bad: slot 2, no channel, too much data, a connectable direct type */
  req[0] = 2;
  CHECK(ask(ZR_BLE_ADV, req, sizeof req) == ZR_ST_BAD_ARG);
  req[0] = 0; req[13] = 1;
  CHECK(ask(ZR_BLE_ADV, req, sizeof req) == ZR_ST_BAD_ARG);
  req[13] = 2; req[14] = 6;
  CHECK(ask(ZR_BLE_ADV, req, sizeof req) == ZR_ST_BAD_LEN);
}

static void testGfsk(void) {
  printf("GFSK: configuration, hopping receive, the packet event, sending\n");
  reset();
  uint8_t rx[] = {10, 0, 2, 9, 40};
  CHECK(ask(ZR_GFSK_RX, rx, sizeof rx) == ZR_ST_BUSY);     /* no configuration yet */
  /* 1 Mbps, 250 kHz, 32-bit sync 0x147A258C, 12 bytes, LSB first, 32 preamble bits */
  uint8_t cfg[14] = {ZR_RATE_1M, 0x90, 0xD0, 0x03, 0x00, 32, 0x8C, 0x25, 0x7A, 0x14, 12, ZR_GFSK_LSB_FIRST, 32, 0};
  CHECK(ask(ZR_GFSK_CFG, cfg, sizeof cfg) == ZR_ST_OK);
  const zr_frame_t* a = find(ZR_ANSWER(ZR_GFSK_CFG));
  CHECK(a->len == 6 && a->payload[1] == ZR_RATE_1M && zr_le32(a->payload + 2) == 250000);
  CHECK(H.cfg.sync == 0x147A258C && H.cfg.syncBits == 32 && H.cfg.len == 12 && H.cfg.preambleBits == 32);
  uint8_t rx3[] = {10, 0, 3, 9, 40, 71};
  CHECK(ask(ZR_GFSK_RX, rx3, sizeof rx3) == ZR_ST_OK);
  H.nLog = 0;
  run(60);
  int s9 = 0, s40 = 0, s71 = 0;
  for (int i = 0; i < H.nLog; i++) {
    if (H.log[i] == (0x200 | 9)) s9++;
    if (H.log[i] == (0x200 | 40)) s40++;
    if (H.log[i] == (0x200 | 71)) s71++;
  }
  CHECK(s9 >= 2 && s40 >= 2 && s71 >= 1);
  uint8_t pkt[12] = {0xB0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
  zr_on_gfsk(40, -55, pkt, 12);
  collect();
  const zr_frame_t* e = find(ZR_EV_GFSK);
  CHECK(e && e->payload[0] == 40 && (int8_t)e->payload[1] == -55 && e->payload[2] == 12 && memcmp(e->payload + 3, pkt, 12) == 0);
  /* send: 5 repeats on 3 channels, then TX done; the receive goes on after it */
  uint8_t tx[6 + 3 + 4] = {5, 0, 100, 0, 3, 9, 40, 71, 4, 0xDE, 0xAD, 0xBE, 0xEF};
  CHECK(ask(ZR_GFSK_TX, tx, sizeof tx) == ZR_ST_OK);
  H.nLog = 0;
  run(2);
  collect();
  CHECK(H.gfskTx == 15 && H.lastTxN == 4 && H.lastTx[0] == 0xDE && H.delayedUs == 500);
  e = find(ZR_EV_TXDONE);
  CHECK(e && e->payload[0] == 3 && zr_le16(e->payload + 1) == 5);
  CHECK(H.nLog >= 1 && (H.log[0] >> 8) == 2);
  /* bad configurations and channels */
  cfg[5] = 7;
  CHECK(ask(ZR_GFSK_CFG, cfg, sizeof cfg) == ZR_ST_BAD_ARG);
  cfg[5] = 32; cfg[10] = 65;
  CHECK(ask(ZR_GFSK_CFG, cfg, sizeof cfg) == ZR_ST_BAD_ARG);
  cfg[10] = 12; cfg[0] = 3;
  CHECK(ask(ZR_GFSK_CFG, cfg, sizeof cfg) == ZR_ST_BAD_ARG);
  cfg[0] = ZR_RATE_250K;
  H.no250k = true;
  CHECK(ask(ZR_GFSK_CFG, cfg, sizeof cfg) == ZR_ST_UNSUPPORTED);
  uint8_t badch[] = {10, 0, 1, 84};
  CHECK(ask(ZR_GFSK_RX, badch, sizeof badch) == ZR_ST_BAD_ARG);
  uint8_t stop[] = {10, 0, 0};
  CHECK(ask(ZR_GFSK_RX, stop, sizeof stop) == ZR_ST_OK);
  run(5);
  CHECK(H.mode == 0);
}

static void testShare(void) {
  printf("BLE and GFSK receive share the radio in slices\n");
  reset();
  uint8_t cfg[14] = {ZR_RATE_1M, 0x90, 0xD0, 0x03, 0x00, 32, 1, 2, 3, 4, 9, 0, 0, 0};
  CHECK(ask(ZR_GFSK_CFG, cfg, sizeof cfg) == ZR_ST_OK);
  uint8_t rx[] = {10, 0, 3, 9, 40, 71};
  CHECK(ask(ZR_GFSK_RX, rx, sizeof rx) == ZR_ST_OK);
  uint8_t ble[] = {1, 7, 10, 0, (uint8_t)-127, 0, 0, 0};
  CHECK(ask(ZR_BLE_SCAN, ble, sizeof ble) == ZR_ST_OK);
  H.nLog = 0;
  int bleMs = 0, gfskMs = 0, switches = 0, last = -1;
  for (int i = 0; i < 1000; i++) {
    run(1);
    if (H.mode == 1) bleMs++;
    if (H.mode == 2) gfskMs++;
    if (H.mode != last) { switches++; last = H.mode; }
  }
  CHECK(bleMs > 400 && gfskMs > 400);
  CHECK(switches >= 20 && switches <= 40);   /* 30 ms slices each */
}

static void testEnergy(void) {
  printf("energy sweep: bins, period, one-shot, limits\n");
  reset();
  /* Zigbee channels 11-26: 2405..2480 MHz = ch 5..80 step 5 */
  uint8_t req[8] = {1, 5, 80, 5, 0xF4, 0x01, 0, 0};
  CHECK(ask(ZR_ENERGY, req, sizeof req) == ZR_ST_OK);
  run(1);
  collect();
  const zr_frame_t* e = find(ZR_EV_ENERGY);
  CHECK(e && e->payload[0] == 5 && e->payload[1] == 5 && e->payload[2] == 16 && e->len == 3 + 32);
  /* channel 6 of Wi-Fi (2437): Zigbee 17 (2435) and 18 (2440) are loud */
  CHECK((int8_t)e->payload[3 + 2 * 6] == -60 && (int8_t)e->payload[3 + 2 * 7] == -60 && (int8_t)e->payload[3] == -95);
  CHECK((int8_t)e->payload[4 + 2 * 6] == -45);
  run(500);
  collect();
  CHECK(count(ZR_EV_ENERGY) == 0);     /* once */
  /* a 1 MHz sweep every 250 ms */
  uint8_t req2[8] = {1, 0, 83, 1, 200, 0, 250, 0};
  CHECK(ask(ZR_ENERGY, req2, sizeof req2) == ZR_ST_OK);
  run(1001);
  collect();
  CHECK(count(ZR_EV_ENERGY) == 5);
  e = find(ZR_EV_ENERGY);
  CHECK(e->payload[2] == 84 && e->len == 3 + 168);
  uint8_t off[8] = {0};
  CHECK(ask(ZR_ENERGY, off, sizeof off) == ZR_ST_OK);
  run(600);
  collect();
  CHECK(count(ZR_EV_ENERGY) == 0);
  uint8_t bad[8] = {1, 10, 5, 1, 200, 0, 0, 0};
  CHECK(ask(ZR_ENERGY, bad, sizeof bad) == ZR_ST_BAD_ARG);
  uint8_t bad2[8] = {1, 0, 84, 1, 200, 0, 0, 0};
  CHECK(ask(ZR_ENERGY, bad2, sizeof bad2) == ZR_ST_BAD_ARG);
  uint8_t bad3[8] = {1, 0, 10, 1, 10, 0, 0, 0};
  CHECK(ask(ZR_ENERGY, bad3, sizeof bad3) == ZR_ST_BAD_ARG);
}

static void testUartFull(void) {
  printf("a full UART drops whole events and counts them\n");
  reset();
  uint8_t ble[] = {1, 1, 10, 0, (uint8_t)-127, 0, 0, 0};
  CHECK(ask(ZR_BLE_SCAN, ble, sizeof ble) == ZR_ST_OK);
  const uint8_t mac[6] = {1, 2, 3, 4, 5, 6};
  uint8_t pdu[40];
  size_t n;
  advPdu(pdu, 0, mac, (const uint8_t*)"\x02\x01\x06", 3, &n);
  H.uartFull = true;
  for (int i = 0; i < 4; i++) zr_on_ble(37, ZR_PHY_1M, 0, -40, pdu, (uint8_t)n);
  H.uartFull = false;
  zr_on_ble(37, ZR_PHY_1M, 0, -40, pdu, (uint8_t)n);
  collect();
  CHECK(count(ZR_EV_ADV) == 1 && zr_stats().dropped == 4);
  /* the event seq tells the ESP32 four were lost */
  const zr_frame_t* e = find(ZR_EV_ADV);
  CHECK(e->seq == 1 + 4);    /* BOOT was 0 */
}

static void testPins(void) {
  printf("pin discovery: edge counts -> UART lines\n");
  uint8_t ids[] = {0x00, 0x03, 0x04, 0x05, 0x06, 0x10, 0x11, 0x20};
  uint8_t roles[ZR_ROLES];
  /* 40 ms: RX 1 kHz = 80 edges, TX 160, CTS 320, RTS 640 */
  uint16_t c1[] = {0, 330, 610, 158, 81, 2, 0, 0};
  CHECK(zr_pins_classify(ids, c1, 8, 40, roles));
  CHECK(roles[ZR_ROLE_RX] == 0x06 && roles[ZR_ROLE_TX] == 0x05 && roles[ZR_ROLE_CTS] == 0x03 && roles[ZR_ROLE_RTS] == 0x04);
  /* only RX and TX driven (the ESP32 did not drive its CTS line: it was driven): flow control unknown */
  uint16_t c2[] = {0, 0, 0, 160, 80, 0, 0, 0};
  CHECK(zr_pins_classify(ids, c2, 8, 40, roles));
  CHECK(roles[ZR_ROLE_CTS] == ZR_PIN_NONE && roles[ZR_ROLE_RTS] == ZR_PIN_NONE);
  /* no TX: not enough to start */
  uint16_t c3[] = {0, 0, 0, 0, 80, 0, 0, 0};
  CHECK(!zr_pins_classify(ids, c3, 8, 40, roles));
  /* two pins look like RX (crosstalk): ambiguous, refused */
  uint16_t c4[] = {78, 0, 0, 160, 80, 0, 0, 0};
  CHECK(!zr_pins_classify(ids, c4, 8, 40, roles));
  /* outside the 30 % band */
  uint16_t c5[] = {0, 0, 0, 160, 110, 0, 0, 0};
  CHECK(!zr_pins_classify(ids, c5, 8, 40, roles));
  CHECK(zr_pins_role_hz(ZR_ROLE_TX) == ZR_DISC_HZ_TX && zr_pins_role_hz(9) == 0);
}

/* ---- (1.1.0) the new receivers ------------------------------------------------------------------- */
/* an extended advertising PDU: flags of the extended header (AdvA 0x01, ADI 0x08, AuxPtr 0x10, TxPower 0x40) */
static uint8_t extPdu(uint8_t* o, uint8_t mode, uint8_t flags, const uint8_t mac[6], uint16_t adi, uint8_t auxCh,
                      uint16_t auxOff30, uint8_t auxPhy, int8_t tx, const uint8_t* d, uint8_t dn) {
  uint8_t h[40], k = 0;
  h[k++] = flags;
  if (flags & 0x01) for (int i = 0; i < 6; i++) h[k++] = mac[5 - i];
  if (flags & 0x08) { h[k++] = (uint8_t)adi; h[k++] = (uint8_t)(adi >> 8); }
  if (flags & 0x10) {
    h[k++] = auxCh;   /* CA 0, offset units 30 us */
    uint16_t w = (uint16_t)(auxOff30 | (uint16_t)auxPhy << 13);
    h[k++] = (uint8_t)w; h[k++] = (uint8_t)(w >> 8);
  }
  if (flags & 0x40) h[k++] = (uint8_t)tx;
  o[0] = 0x47;   /* ADV_EXT_IND, TxAdd random */
  o[2] = (uint8_t)(mode << 6 | k);
  memcpy(o + 3, h, k);
  memcpy(o + 3 + k, d, dn);
  o[1] = (uint8_t)(1 + k + dn);
  return (uint8_t)(2 + o[1]);
}

static void testExtParse(void) {
  printf("extended advertising: the common payload, AuxPtr to a time and a channel, the data channels\n");
  const uint8_t mac[6] = {0xC0, 0x11, 0x22, 0x33, 0x44, 0x55};
  uint8_t pdu[64];
  uint8_t n = extPdu(pdu, 0, 0x18, mac, 0x3123, 21, 100, 1, 0, NULL, 0);
  zr_ext_t x;
  CHECK(zr_ext_parse(pdu, n, &x));
  CHECK(x.hasAdi && x.adi == 0x3123 && x.hasAux && x.auxCh == 21 && x.auxPhy == ZR_PHY_2M && x.auxOffsetUs == 3000 &&
        x.auxUnitUs == 30 && !x.hasAdvA && x.dataLen == 0);
  const uint8_t data[5] = {4, 0x09, 'Z', 'i', 'g'};
  n = extPdu(pdu, 1, 0x49, mac, 0x3123, 0, 0, 0, -4, data, 5);
  CHECK(zr_ext_parse(pdu, n, &x));
  CHECK(x.hasAdvA && !memcmp(x.advA, mac, 6) && x.addrRandom && x.advMode == 1 && x.hasTx && x.txPower == -4 &&
        x.dataLen == 5 && !memcmp(pdu + x.dataOff, data, 5) && !x.hasAux);
  pdu[2] = 0xC0 | (pdu[2] & 0x3F);   /* AdvMode 3: reserved */
  CHECK(!zr_ext_parse(pdu, n, &x));
  n = extPdu(pdu, 0, 0x10, mac, 0, 37, 10, 0, 0, NULL, 0);   /* a secondary channel past 36 */
  CHECK(!zr_ext_parse(pdu, n, &x));
  n = extPdu(pdu, 0, 0x10, mac, 0, 3, 10, 3, 0, NULL, 0);    /* a reserved PHY */
  CHECK(!zr_ext_parse(pdu, n, &x));
  pdu[1] = 60;   /* a length past the PDU */
  CHECK(!zr_ext_parse(pdu, n, &x));
  CHECK(zr_ble_data_phys(0) == 1 && zr_ble_data_phys(10) == 11 && zr_ble_data_phys(11) == 13 && zr_ble_data_phys(36) == 38 &&
        zr_ble_data_phys(37) == 0xFF);
  /* the range test's frames */
  zr_rt_t r = {ZR_RT_PROBE, {1, 2, 3, 4}, {9, 8, 7, 6}, 513, 127, 0, 80}, q;
  uint8_t f[40];
  uint8_t k = zr_rt_build(&r, 5, f, sizeof f);
  CHECK(k == ZR_RT_LEN && f[0] == 0x41 && f[1] == 0x88 && f[3] == 0x47 && f[4] == 0x5A);
  CHECK(zr_rt_parse(f, k, &q) && q.kind == ZR_RT_PROBE && !memcmp(q.from, r.from, 4) && !memcmp(q.to, r.to, 4) &&
        q.n == 513 && q.txDdbm == 80);
  f[4] = 0x12;   /* another PAN: a Zigbee network's frame, not ours */
  CHECK(!zr_rt_parse(f, k, &q));
  const uint8_t any[4] = {0}, one[4] = {1, 2, 3, 4}, two[4] = {1, 2, 3, 5};
  CHECK(zr_rt_id_match(any, two) && zr_rt_id_match(one, one) && !zr_rt_id_match(one, two));
}

static void testZigbee(void) {
  printf("802.15.4: ZB_RX checked, frames of its channels forwarded (FCS failures only when asked), BLE shares the radio\n");
  memset(&H, 0, sizeof H);
  zr_init();
  collect();
  const uint8_t bad1[5] = {1, 100, 0, 1, 10};   /* channel 10: not 802.15.4's */
  CHECK(ask(ZR_ZB_RX, bad1, 5) == ZR_ST_BAD_ARG);
  const uint8_t bad2[4] = {1, 100, 0, 0};          /* on with no channel */
  CHECK(ask(ZR_ZB_RX, bad2, 4) == ZR_ST_BAD_ARG);
  const uint8_t zb[5] = {1, 100, 0, 1, 15};
  CHECK(ask(ZR_ZB_RX, zb, 5) == ZR_ST_OK);
  run(5);
  CHECK(H.mode == 3 && H.ch == 15 && !H.zbBad);
  const uint8_t mpdu[12] = {0x41, 0x88, 0x07, 0x62, 0x1A, 0xFF, 0xFF, 0x00, 0x00, 0x09, 0x12, 0x00};
  H.outN = 0;
  zr_on_154(15, -71, 200, true, 123456u, mpdu, sizeof mpdu);
  zr_on_154(15, -71, 200, false, 123457u, mpdu, sizeof mpdu);   /* FCS failed: not wanted */
  zr_on_154(20, -71, 200, true, 123458u, mpdu, sizeof mpdu);    /* another channel */
  collect();
  CHECK(count(ZR_EV_ZB) == 1);
  const zr_frame_t* e = find(ZR_EV_ZB);
  CHECK(e && e->len == 9 + sizeof mpdu && e->payload[0] == 15 && (int8_t)e->payload[1] == -71 && e->payload[2] == 200 &&
        e->payload[3] == 1 && zr_le32(e->payload + 4) == 123456u && e->payload[8] == sizeof mpdu &&
        !memcmp(e->payload + 9, mpdu, sizeof mpdu));
  const uint8_t zbBad[6] = {1, 100, 0, 1, 15, 1};
  CHECK(ask(ZR_ZB_RX, zbBad, 6) == ZR_ST_OK);
  run(2);
  CHECK(H.zbBad);
  zr_on_154(15, -71, 200, false, 1u, mpdu, sizeof mpdu);
  collect();
  CHECK(count(ZR_EV_ZB) == 1 && find(ZR_EV_ZB)->payload[3] == 0);
  /* with BLE receive: turns (802.15.4 100 ms, BLE 3 x 30 ms) */
  const uint8_t scan[8] = {1, 7, 30, 0, (uint8_t)-127, 0, 0, 0};
  CHECK(ask(ZR_BLE_SCAN, scan, 8) == ZR_ST_OK);
  H.nLog = 0;
  run(800);
  int ble = 0, zbl = 0;
  for (int i = 0; i < H.nLog; i++) { ble += (H.log[i] & 0xF00) == 0x100; zbl += H.log[i] == (0x300 | 15); }
  CHECK(ble >= 9 && zbl >= 3);
  /* INFO: the second extension */
  CHECK(ask(ZR_INFO, NULL, 0) == ZR_ST_OK);
  const zr_frame_t* a = NULL;
  for (int i = 0; i < g_nGot; i++) if (g_got[i].type == ZR_ANSWER(ZR_INFO)) a = &g_got[i];
  CHECK(a && a->len == 1 + ZR_INFO_LEN);
  if (a) {
    const uint8_t* x = a->payload + 1 + ZR_INFO_BASE_LEN + ZR_INFO_EXT_LEN;
    CHECK(x[0] == 2 && zr_le32(x + 1) == 2 && zr_le32(x + 5) == 3 && zr_le32(x + 21) == 2);
    uint16_t caps = zr_le16(a->payload + 5);
    CHECK((caps & (ZR_CAP_ZB_RX | ZR_CAP_OCCUPANCY | ZR_CAP_BLE_EXT | ZR_CAP_BLE_CODED | ZR_CAP_RANGE)) ==
          (ZR_CAP_ZB_RX | ZR_CAP_OCCUPANCY | ZR_CAP_BLE_EXT | ZR_CAP_BLE_CODED | ZR_CAP_RANGE));
  }
  const uint8_t off[5] = {0, 100, 0, 0, 0};
  CHECK(ask(ZR_ZB_RX, off, 4) == ZR_ST_OK);
  CHECK(ask(ZR_STOP, NULL, 0) == ZR_ST_OK);
}

static void testExtended(void) {
  printf("extended advertising: a chain put together (ADV_EXT_IND, AUX_ADV_IND, AUX_CHAIN_IND), ended early, the coded PHY\n");
  memset(&H, 0, sizeof H);
  zr_init();
  collect();
  const uint8_t scan[9] = {1, 7, 30, 0, (uint8_t)-127, 0, 0, 0, 3};   /* ext on, coded on */
  CHECK(ask(ZR_BLE_SCAN, scan, 9) == ZR_ST_OK);
  CHECK(H.ext);
  const uint8_t scanBad[9] = {1, 7, 30, 0, (uint8_t)-127, 0, 0, 0, 4};
  CHECK(ask(ZR_BLE_SCAN, scanBad, 9) == ZR_ST_BAD_ARG);
  CHECK(ask(ZR_BLE_SCAN, scan, 9) == ZR_ST_OK);
  H.nLog = 0;
  run(400);
  int coded = 0, onem = 0;
  for (int i = 0; i < H.nLog; i++) { coded += (H.log[i] & 0x180) == 0x180; onem += (H.log[i] & 0x180) == 0x100; }
  CHECK(coded >= 3 && onem >= 3);   /* each channel on both PHYs */
  const uint8_t mac[6] = {0xC0, 0x11, 0x22, 0x33, 0x44, 0x55};
  uint8_t pdu[300], n;
  uint8_t d1[200], d2[60];
  for (int i = 0; i < 200; i++) d1[i] = (uint8_t)i;
  for (int i = 0; i < 60; i++) d2[i] = (uint8_t)(0xA0 + i);
  H.outN = 0;
  n = extPdu(pdu, 0, 0x18, mac, 0x3123, 21, 100, 0, 0, NULL, 0);
  zr_on_ble(38, ZR_PHY_1M, 0, -70, pdu, n);
  n = extPdu(pdu, 0, 0x59, mac, 0x3123, 4, 50, 0, -8, d1, 200);   /* AdvA, ADI, AuxPtr, TxPower + 200 bytes */
  zr_on_ble(21, ZR_PHY_1M, 1, -68, pdu, n);
  collect();
  CHECK(count(ZR_EV_ADV_EXT) == 0);   /* its chain goes on */
  n = extPdu(pdu, 0, 0x08, mac, 0x3123, 0, 0, 0, 0, d2, 60);
  zr_on_ble(4, ZR_PHY_1M, 2, -66, pdu, n);
  collect();
  const zr_frame_t* e = find(ZR_EV_ADV_EXT);
  CHECK(e != NULL);
  if (e) {
    CHECK(e->payload[0] == 38 && e->payload[1] == 0x11 && (int8_t)e->payload[2] == -66 && e->payload[4] == 1 &&
          !memcmp(e->payload + 5, mac, 6) && zr_le16(e->payload + 11) == 0x3123 && (int8_t)e->payload[13] == -8);
    CHECK(e->payload[14] == ZR_MAX_EXT_DATA && (e->payload[3] & 0x80) && !memcmp(e->payload + 15, d1, 200) &&
          !memcmp(e->payload + 215, d2, ZR_MAX_EXT_DATA - 200));   /* cut to fit, said so */
  }
  /* a chain whose AUX_ADV_IND never comes: sent as far as it got, marked */
  n = extPdu(pdu, 0, 0x19, mac, 0x0042, 9, 100, 0, 0, NULL, 0);
  zr_on_ble(37, ZR_PHY_CODED, 0, -90, pdu, n);
  run(40);
  collect();
  e = find(ZR_EV_ADV_EXT);
  CHECK(e && (e->payload[3] & 0x40) && e->payload[1] == 0x31 && e->payload[14] == 0);
  /* another advertiser's AUX (its ADI differs) is not this chain's */
  n = extPdu(pdu, 0, 0x18, mac, 0x0042, 9, 100, 0, 0, NULL, 0);
  zr_on_ble(37, ZR_PHY_1M, 0, -70, pdu, n);
  n = extPdu(pdu, 0, 0x09, mac, 0x0043, 0, 0, 0, 0, d2, 4);
  zr_on_ble(9, ZR_PHY_1M, 1, -70, pdu, n);
  collect();
  CHECK(count(ZR_EV_ADV_EXT) == 0);
  /* off: no event for an ADV_EXT_IND */
  const uint8_t legacy[8] = {1, 7, 30, 0, (uint8_t)-127, 0, 0, 0};
  CHECK(ask(ZR_BLE_SCAN, legacy, 8) == ZR_ST_OK);
  CHECK(!H.ext);
  n = extPdu(pdu, 0, 0x09, mac, 0x0043, 0, 0, 0, 0, d2, 4);
  zr_on_ble(37, ZR_PHY_1M, 0, -70, pdu, n);
  run(40);
  collect();
  CHECK(count(ZR_EV_ADV_EXT) == 0);
  CHECK(ask(ZR_STOP, NULL, 0) == ZR_ST_OK);
}

static void testOccupancy(void) {
  printf("energy: the busy share per bin when a threshold is asked\n");
  memset(&H, 0, sizeof H);
  zr_init();
  collect();
  const uint8_t en[9] = {1, 20, 45, 1, 0x90, 0x01, 0, 0, (uint8_t)-80};
  CHECK(ask(ZR_ENERGY, en, 9) == ZR_ST_OK);
  const zr_frame_t* e = NULL;
  for (int i = 0; i < 50 && !e; i++) { run(1); collect(); e = find(ZR_EV_ENERGY); }
  CHECK(e && e->payload[2] == 26 && e->len == 3 + 3 * 26 && H.lastBusyDbm == -80);
  if (e) CHECK(e->payload[3 + 52 + 17] == 62 && e->payload[3 + 52 + 0] == 1);   /* 2437 MHz busy, 2420 MHz not */
  const uint8_t en0[8] = {1, 30, 45, 1, 0x90, 0x01, 0, 0};
  CHECK(ask(ZR_ENERGY, en0, 8) == ZR_ST_OK);
  e = NULL;
  for (int i = 0; i < 50 && !e; i++) { run(1); collect(); e = find(ZR_EV_ENERGY); }
  CHECK(e && e->len == 3 + 2 * 16);
  /* (1.1.1) the whole band (84 bins) with busy %: 3 + 3 x 84 is more than a frame holds - 1.1.0 dropped the sweep;
   * now the bins in EV_ENERGY and the busy % right after in EV_BUSY */
  const uint8_t all[9] = {1, 0, 83, 1, 0x90, 0x01, 0, 0, (uint8_t)-80};
  CHECK(ask(ZR_ENERGY, all, 9) == ZR_ST_OK);
  e = NULL;
  const zr_frame_t* bz = NULL;
  for (int i = 0; i < 200 && !e; i++) { run(1); collect(); e = find(ZR_EV_ENERGY); bz = find(ZR_EV_BUSY); }
  CHECK(e && e->payload[2] == 84 && e->len == 3 + 2 * 84);
  CHECK(bz && bz->payload[0] == 0 && bz->payload[1] == 1 && bz->payload[2] == 84 && bz->len == 3 + 84 && bz->payload[3 + 37] == 62);
  CHECK(e && bz && (uint8_t)(bz->seq - e->seq) == 1);   /* right after it */
}

/* (1.1.1) what ended the run before: in BOOT after the pins and in INFO's third extension; the main loop leaves crumbs */
static void testCrash(void) {
  printf("crash record: BOOT and INFO carry the fault or watchdog of the run before, and the crumbs it left\n");
  memset(&H, 0, sizeof H);
  H.now = 1000;
  H.crashKind = ZR_CRASH_BUS;
  H.crashPc = 0x0800F00Du;
  H.crashCrumb = ZR_CRUMB_REQUEST | ZR_SET_RADIO;
  H.crashCount = 3;
  zr_init();
  collect();
  const zr_frame_t* b = find(ZR_EV_BOOT);
  CHECK(b && b->len == 38 && b->payload[9] == ZR_CRASH_BUS && zr_le32(b->payload + 10) == 0x0800F00Du);
  CHECK(b && zr_le32(b->payload + 10 + 4 * 4) == 0x20090000u && zr_le32(b->payload + 10 + 4 * 5) == (ZR_CRUMB_REQUEST | ZR_SET_RADIO));
  CHECK(b && zr_le32(b->payload + 10 + 4 * 6) == 3);
  CHECK(ask(ZR_INFO, NULL, 0) == ZR_ST_OK);
  const zr_frame_t* a = find(ZR_ANSWER(ZR_INFO));
  CHECK(a && a->len == 1 + ZR_INFO_LEN && ZR_INFO_LEN <= ZR_MAX_PAYLOAD - 1);
  const uint8_t* x = a->payload + 1 + ZR_INFO_BASE_LEN + ZR_INFO_EXT_LEN + ZR_INFO_EXT2_LEN;
  CHECK(x[0] == 3 && x[1] == ZR_CRASH_BUS && zr_le32(x + 2) == 0x0800F00Du && zr_le32(x + 2 + 4) == 0x0800ABCDu);
  CHECK(zr_le32(x + 2 + 8) == 0x8200u && zr_le32(x + 2 + 20) == (ZR_CRUMB_REQUEST | ZR_SET_RADIO) && zr_le32(x + 2 + 24) == 3);
  /* a request leaves its crumb; the main loop's steps theirs */
  CHECK(ask(ZR_STOP, NULL, 0) == ZR_ST_OK && H.crumb == (ZR_CRUMB_REQUEST | ZR_STOP));
  zr_poll();
  CHECK(H.crumb == ZR_CRUMB_SCHEDULE);
}

static void testRange(void) {
  printf("range test: probes sent and answered, the answerer replies at once, listening counts, the run ends\n");
  memset(&H, 0, sizeof H);
  zr_init();
  collect();
  const uint8_t badId[14] = {1, 20, 3, 0, 100, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  CHECK(ask(ZR_RANGE, badId, 14) == ZR_ST_BAD_ARG);
  const uint8_t badCh[14] = {1, 27, 3, 0, 100, 0, 1, 2, 3, 4, 0, 0, 0, 0};
  CHECK(ask(ZR_RANGE, badCh, 14) == ZR_ST_BAD_ARG);
  /* the answerer: id 9.8.7.6, any peer */
  const uint8_t ans[14] = {2, 20, 0, 0, 0, 0, 9, 8, 7, 6, 0, 0, 0, 0};
  CHECK(ask(ZR_RANGE, ans, 14) == ZR_ST_OK);
  run(5);
  CHECK(H.mode == 3 && H.ch == 20);
  zr_rt_t p = {ZR_RT_PROBE, {1, 2, 3, 4}, {9, 8, 7, 6}, 7, 127, 0, 100};
  uint8_t f[40];
  uint8_t k = zr_rt_build(&p, 1, f, sizeof f);
  H.outN = 0;
  zr_on_154(20, -77, 180, true, 0, f, k);
  collect();
  zr_rt_t a;
  CHECK(H.zbTx == 1 && H.lastZbCh == 20 && zr_rt_parse(H.lastZb, H.lastZbN, &a) && a.kind == ZR_RT_ANSWER && a.n == 7 &&
        a.rssi == -77 && a.lqi == 180 && !memcmp(a.to, p.from, 4));
  const zr_frame_t* e = find(ZR_EV_RANGE);
  CHECK(e && e->payload[0] == 1 && zr_le16(e->payload + 1) == 7 && (int8_t)e->payload[3] == -77 && !memcmp(e->payload + 7, p.from, 4));
  CHECK(count(ZR_EV_ZB) == 0);   /* ours: never passed on as Zigbee */
  /* a probe for another answerer: nothing */
  memcpy(p.to, (uint8_t[4]){5, 5, 5, 5}, 4);
  k = zr_rt_build(&p, 2, f, sizeof f);
  zr_on_154(20, -77, 180, true, 0, f, k);
  CHECK(H.zbTx == 1);
  /* the sender: id 1.2.3.4, 3 probes every 100 ms to 9.8.7.6 */
  memset(&H, 0, sizeof H);
  zr_init();
  collect();
  const uint8_t snd[14] = {1, 20, 3, 0, 100, 0, 1, 2, 3, 4, 9, 8, 7, 6};
  CHECK(ask(ZR_RANGE, snd, 14) == ZR_ST_OK);
  run(2);
  CHECK(H.zbTx == 1 && zr_rt_parse(H.lastZb, H.lastZbN, &a) && a.kind == ZR_RT_PROBE && a.n == 0 && H.mode == 3);
  zr_rt_t back = {ZR_RT_ANSWER, {9, 8, 7, 6}, {1, 2, 3, 4}, 0, -61, 220, 80};
  k = zr_rt_build(&back, 3, f, sizeof f);
  H.outN = 0;
  zr_on_154(20, -64, 210, true, 0, f, k);
  collect();
  e = find(ZR_EV_RANGE);
  CHECK(e && e->payload[0] == 2 && (int8_t)e->payload[3] == -64 && e->payload[4] == 210 && (int8_t)e->payload[5] == -61 &&
        e->payload[6] == 220 && (int16_t)zr_le16(e->payload + 11) == 80);
  run(400);
  collect();
  CHECK(H.zbTx == 3);
  int ended = 0;
  for (int i = 0; i < g_nGot; i++) ended += g_got[i].type == ZR_EV_RANGE && g_got[i].payload[0] == 4;
  CHECK(ended == 1);
  CHECK(!(zr_stats().active & ZR_ACT_RANGE));
}

/* (1.1.4) the active survey: one beacon request, the receiver on that channel right after, at most one per gap */
static void testBeacon(void) {
  printf("beacon request\n");
  memset(&H, 0, sizeof H);
  zr_init();
  collect();
  const uint8_t zb[] = {1, 100, 0, 2, 15, 20};          /* ZB_RX on 15 and 20 */
  CHECK(ask(ZR_ZB_RX, zb, sizeof zb) == ZR_ST_OK);
  run(5);
  uint8_t badCh[1] = {10}, noLen[1] = {0};
  CHECK(ask(ZR_ZB_BEACON, badCh, 1) == ZR_ST_BAD_ARG);
  CHECK(ask(ZR_ZB_BEACON, noLen, 0) == ZR_ST_BAD_LEN);
  uint8_t ch[1] = {20};
  CHECK(ask(ZR_ZB_BEACON, ch, 1) == ZR_ST_OK);
  CHECK(H.zbTx == 1 && H.lastZbCh == 20 && H.lastZbN == 8);
  const uint8_t want[8] = {0x03, 0x08, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0x07};
  CHECK(!memcmp(H.lastZb, want, 8));                    /* FCF 0x0803, BSN 0, PAN and address 0xFFFF, command 0x07 */
  CHECK(H.mode == 3 && H.ch == 20);                   /* listening there right away */
  CHECK(ask(ZR_ZB_BEACON, ch, 1) == ZR_ST_BUSY);        /* not again within the gap */
  run(ZR_BEACON_GAP_MS + 10);
  CHECK(ask(ZR_ZB_BEACON, ch, 1) == ZR_ST_OK && H.zbTx == 2 && H.lastZb[2] == 1);   /* the next sequence number */
  zr_hwinfo_t hw;
  memset(&hw, 0, sizeof hw);
  zh_info(&hw);
  CHECK(hw.caps & ZR_CAP_BEACON_REQ);
}

/* (1.1.2) every request's answer is apart from the events; one at 0x40 or above is not answered at all */
static void testAnswerTypes(void) {
  printf("answers apart from events\n");
  const uint8_t req[] = {ZR_PING, ZR_INFO, ZR_SET_RADIO, ZR_STOP, ZR_UART, ZR_BLE_SCAN, ZR_BLE_ADV, ZR_BLE_ADV_STOP,
                         ZR_GFSK_CFG, ZR_GFSK_RX, ZR_GFSK_TX, ZR_ENERGY, ZR_SELFTEST, ZR_ZB_RX, ZR_RANGE, ZR_ZB_BEACON};
  for (size_t i = 0; i < sizeof req; i++) {
    CHECK(ZR_IS_REQUEST(req[i]));
    CHECK(!ZR_IS_EVENT(ZR_ANSWER(req[i])));
  }
  CHECK(ZR_ZB_RX == 0x38 && ZR_RANGE == 0x39);
  CHECK(ZR_CAP_ZB_RX == 0x2000 && ZR_CAP_RANGE == 0x4000);   /* 1.5.0 / 1.5.1 gateways look for 0x0100 / 0x1000 */
  zr_hwinfo_t hw;
  zh_info(&hw);
  CHECK(!(hw.caps & 0x0100u) && !(hw.caps & 0x1000u));
  CHECK((hw.caps & (ZR_CAP_ZB_RX | ZR_CAP_RANGE)) == (ZR_CAP_ZB_RX | ZR_CAP_RANGE));
  for (unsigned t = 0x40; t < 0x80; t++) {   /* what a 1.5.0 / 1.5.1 gateway's ZB_RX or RANGE would get: nothing */
    H.outN = 0;
    uint8_t zb[5] = {1, 100, 0, 1, 15};
    send((uint8_t)t, zb, sizeof zb);
    collect();
    CHECK(g_nGot == 0);
  }
}

int main(void) {
  testCrc();
  testCobs();
  testFrames();
  testBootPingInfo();
  testCrash();
  testBleScan();
  testAdvertise();
  testGfsk();
  testShare();
  testEnergy();
  testUartFull();
  testPins();
  testExtParse();
  testZigbee();
  testExtended();
  testOccupancy();
  testRange();
  testBeacon();
  testAnswerTypes();
  printf("\n%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
