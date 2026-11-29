/* ZIGMon radio - native tests of the firmware's portable parts (zr_frame, zr_app, zr_pins) against
 * the host HAL. Run with `make -C efr32 test`. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/zr_app.h"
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
  CHECK(b && b->len == 9 && b->payload[0] == ZR_PROTO_VERSION && b->payload[1] == ZR_VER_MAJOR && b->payload[5] == 0x06);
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
  CHECK(ask(0x7E, NULL, 0) == ZR_ST_UNKNOWN);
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
  zr_on_ble(38, -60, pdu, (uint8_t)n);
  collect();
  const zr_frame_t* e = find(ZR_EV_ADV);
  CHECK(e && e->len == 10 + sizeof data);
  CHECK(e->payload[0] == 38 && (int8_t)e->payload[1] == -60 && e->payload[2] == 0x40);
  CHECK(memcmp(e->payload + 3, mac, 6) == 0 && e->payload[9] == sizeof data && memcmp(e->payload + 10, data, sizeof data) == 0);
  /* the same again within 500 ms: dropped; after: passed */
  zr_on_ble(39, -61, pdu, (uint8_t)n);
  collect();
  CHECK(count(ZR_EV_ADV) == 0 && zr_stats().dupes == 1);
  H.now += 600;
  zr_on_ble(39, -61, pdu, (uint8_t)n);
  collect();
  CHECK(count(ZR_EV_ADV) == 1);
  /* the filter: another address is dropped; too weak too */
  advPdu(pdu, 0, other, data, sizeof data, &n);
  zr_on_ble(37, -50, pdu, (uint8_t)n);
  advPdu(pdu, 2, mac, data, 3, &n);
  zr_on_ble(37, -95, pdu, (uint8_t)n);
  collect();
  CHECK(count(ZR_EV_ADV) == 0 && zr_stats().filtered == 2);
  /* not an advertisement: SCAN_REQ, CONNECT_IND; a broken length */
  advPdu(pdu, 3, mac, data, 6, &n);
  zr_on_ble(37, -50, pdu, (uint8_t)n);
  advPdu(pdu, 0, mac, data, sizeof data, &n);
  pdu[1] = 60;
  zr_on_ble(37, -50, pdu, (uint8_t)n);
  collect();
  CHECK(count(ZR_EV_ADV) == 0);
  CHECK(zr_stats().notAdv == 2);   /* (1.0.1) counted: where packets go is visible */
  /* no filter, dedup off: everything */
  uint8_t req2[] = {1, 1, 20, 0, (uint8_t)-127, 0, 0, 0};
  CHECK(ask(ZR_BLE_SCAN, req2, sizeof req2) == ZR_ST_OK);
  advPdu(pdu, 4, other, data, sizeof data, &n);
  for (int i = 0; i < 5; i++) zr_on_ble(37, -70, pdu, (uint8_t)n);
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
  zr_on_ble(37, -70, pdu, (uint8_t)n);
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
  for (int i = 0; i < 4; i++) zr_on_ble(37, -40, pdu, (uint8_t)n);
  H.uartFull = false;
  zr_on_ble(37, -40, pdu, (uint8_t)n);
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

int main(void) {
  testCrc();
  testCobs();
  testFrames();
  testBootPingInfo();
  testBleScan();
  testAdvertise();
  testGfsk();
  testShare();
  testEnergy();
  testUartFull();
  testPins();
  printf("\n%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
