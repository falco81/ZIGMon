/* ZIGMon radio - native tests of src/zr_radio.c (the radio on RAIL) against tests/rail_stub.c, a RAIL that records
 * every call and enforces the order of the RAIL documentation (tests/rail_stub.h); with src/zr_app.c on top for the
 * energy sweep end to end. Run with `make -C efr32 test`.
 *
 * What ZIGMon radio 1.0.1 did on the board, and these tests catch: RAIL_BLE_Init replaced our PHY with BLE's,
 * RAIL_BLE_ConfigPhy1Mbps (the legacy PHY, which the xG26 does not have) refused, BLE was left half set up and our
 * PHY taken for loaded - BLE never received (set-up stopped at step 4), and the energy scan ran on BLE's channel
 * configuration: channels 0..39 only (the rest RAIL_STATUS_INVALID_PARAMETER, 0x21 = the "33" shown), the spectrum
 * from 2440 MHz up at the floor. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/zr_app.h"
#include "../src/zr_frame.h"
#include "../src/zr_proto.h"
#include "../src/zr_radio.h"
#include "rail_stub.h"

static int g_fail, g_pass;
#define CHECK(c)                                                         \
  do {                                                                   \
    if (c) g_pass++;                                                     \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } \
  } while (0)
#define NO_VIOLATION()                                                                    \
  do {                                                                                    \
    CHECK(R.violations == 0);                                                             \
    if (R.violations) printf("    %d RAIL rule(s) broken, the first: %s\n", R.violations, R.firstViolation); \
  } while (0)

/* ---- the chip: a cycle counter that moves with every look (39 MHz), the UART into a buffer ---------------- */
static uint64_t g_cyc;
uint32_t zr_cycles(void) { g_cyc += 390; return (uint32_t)g_cyc; }   /* 10 us a look */
uint32_t zr_cpu_hz(void) { return 39000000u; }
uint32_t zh_ms(void) { return (uint32_t)(g_cyc / 39000u); }
void zh_delay_us(uint32_t us) { g_cyc += (uint64_t)us * 39u; }
static uint8_t g_out[65536];
static size_t g_outN;
bool zh_uart_send(const uint8_t* p, size_t n) {
  if (g_outN + n > sizeof g_out) return false;
  memcpy(g_out + g_outN, p, n);
  g_outN += n;
  return true;
}
void zh_set_flow(bool on) {}
void zh_info(zr_hwinfo_t* o) {
  zr_radio_info(o);
  memset(o->pins, 0xFF, 4);
}
int16_t zh_temp_c10(void) { return 300; }

/* the noise: a Wi-Fi network around 2437 MHz, a louder one around 2462, the floor elsewhere (quarter dBm) */
static int16_t noise(uint32_t mhz) {
  if (mhz >= 2427 && mhz <= 2447) return -60 * 4;
  if (mhz >= 2452 && mhz <= 2472) return -55 * 4;
  return -96 * 4;
}

static void fresh(void) {
  rail_stub_reset();
  R.rssiAt = noise;
  zr_radio_init();
}

/* ---- set-up --------------------------------------------------------------------------------------------- */
static void testInit(void) {
  printf("set-up: the PA curves, RAIL_Init, calibration, events, RF path, our PHY 0 and the PA for it\n");
  fresh();
  NO_VIOLATION();
  CHECK(rail_stub_find("sl_rail_util_pa_init", 0) == 0 && rail_stub_find("RAIL_Init", 0) == 1);
  CHECK(rail_stub_find("RAIL_ConfigEvents", 0) > 0 && (R.events & RAIL_EVENT_RX_PACKET_RECEIVED) && (R.events & RAIL_EVENT_TX_PACKET_SENT));
  CHECK(R.phy == STUB_PHY_OURS && !R.bleOn && zr_radio_mode() == 2 && zr_radio_phy() == 0);
  CHECK(!R.paStale && !R.pendingCal && R.searchTimeout == 0);
  zr_hwinfo_t hw;
  memset(&hw, 0, sizeof hw);
  zr_radio_info(&hw);
  CHECK(hw.railInit == 0 && hw.lastError == 0 && hw.paStatus == 0 && hw.txActual == 100);
}

/* ---- BLE ------------------------------------------------------------------------------------------------ */
static void testBleRx(void) {
  printf("BLE receive: RAIL_BLE_Init, the Viterbi 1M PHY, no RX search timeout, each advertising channel's parameters\n");
  fresh();
  int from = R.nLog;
  static const struct { uint8_t adv; uint16_t phys; uint32_t mhz; } C[] = {{37, 0, 2402}, {38, 12, 2426}, {39, 39, 2480}};
  for (int i = 0; i < 3; i++) {
    CHECK(zh_rx_ble(C[i].adv) == 0);
    CHECK(R.state == RAIL_RF_STATE_RX && R.lastRxCh == C[i].phys && R.lastRxMhz == C[i].mhz && R.bleLogical == C[i].adv);
  }
  NO_VIOLATION();
  /* the order: BLE_Init, its PHY, the timing, the calibrations, the PA; one PHY change for all three channels */
  int bi = rail_stub_find("RAIL_BLE_Init", from), vi = rail_stub_find("RAIL_BLE_ConfigPhy1MbpsViterbi", from),
      ti = rail_stub_find("RAIL_SetStateTiming", from), ci = rail_stub_find("RAIL_Calibrate", vi),
      pi = rail_stub_find("RAIL_ConfigTxPower", vi), ri = rail_stub_find("RAIL_StartRx", from);
  CHECK(bi >= 0 && bi < vi && vi < ti && ti < ri && ci > vi && ci < ri && pi > vi && pi < ri);
  CHECK(rail_stub_count("RAIL_BLE_Init", from) == 1 && rail_stub_count("RAIL_BLE_ConfigPhy1Mbps", 0) == 0 && R.legacyBleCalls == 0);
  CHECK(rail_stub_count("RAIL_BLE_ConfigChannelRadioParams", from) == 3 && rail_stub_count("RAIL_StartRx", from) == 3);
  CHECK(R.crcInit == 0x555555u && R.accessAddress == 0x8E89BED6u && !R.whiteningOff && R.searchTimeout == 0);
  CHECK(zr_radio_mode() == 1);
  CHECK(zh_rx_ble(36) == ZR_ST_BAD_ARG);
  zr_hwinfo_t hw;
  memset(&hw, 0, sizeof hw);
  zr_radio_info(&hw);
  CHECK(hw.railInit == 0 && hw.rxStatus == 0 && hw.lastError == 0);
}

static void testBleTx(void) {
  printf("BLE send: an advertisement on 37, 38, 39 - the PA set again after the PHY change, TX done\n");
  fresh();
  const uint8_t pdu[11] = {0x42, 9, 1, 2, 3, 4, 5, 6, 2, 1, 6};
  static const uint32_t mhz[] = {2402, 2426, 2480};
  for (int i = 0; i < 3; i++) {
    CHECK(zh_tx_ble((uint8_t)(37 + i), pdu, sizeof pdu) == 0);
    CHECK(R.lastTxMhz == mhz[i]);
  }
  NO_VIOLATION();
  CHECK(R.txStarts == 3);
}

/* ---- switching ------------------------------------------------------------------------------------------- */
static void testSwitching(void) {
  printf("PHY switches: BLE <-> energy <-> GFSK, back and forth - BLE de-initialised, our channels loaded, the PA each time\n");
  fresh();
  zr_gfsk_cfg_t c = {ZR_RATE_2M, 400000, 32, 0x55443322u, 11, 0, 16};
  uint8_t phy;
  uint32_t dev;
  CHECK(zh_gfsk_cfg(&c, &phy, &dev) == 0 && phy == 2 && dev == 400000);
  for (int round = 0; round < 5; round++) {
    int loads = R.phyLoads, pas = R.paConfigs, from = R.nLog;
    CHECK(zh_rx_ble(38) == 0 && R.lastRxMhz == 2426 && R.bleOn);
    int8_t a, p;
    zh_energy(83, 400, &a, &p);   /* the top of the band: a channel BLE's configuration does not have */
    CHECK(R.phy == STUB_PHY_OURS && !R.bleOn && R.lastRxMhz == 2483 && a == -96 && p == -96);
    CHECK(zh_rx_gfsk(40) == 0 && R.lastRxMhz == 2440);
    CHECK(zh_tx_gfsk(80, (const uint8_t*)"0123456789a", 11) == 0 && R.lastTxMhz == 2480);
    const uint8_t pdu[8] = {0x42, 6, 1, 2, 3, 4, 5, 6};
    CHECK(zh_tx_ble(39, pdu, 8) == 0 && R.lastTxMhz == 2480);
    /* the PA after every PHY change */
    CHECK(R.phyLoads > loads && R.paConfigs - pas >= rail_stub_count("RAIL_BLE_Init", from) + rail_stub_count("RAIL_ConfigChannels", from));
  }
  NO_VIOLATION();
  CHECK(rail_stub_count("RAIL_BLE_Deinit", 0) == rail_stub_count("RAIL_BLE_Init", 0) - (R.bleOn ? 1 : 0));
}

/* What 1.0.1 got into on the board, reproduced: BLE's PHY refused. Nothing may stay half-loaded - the next energy
 * scan must have all 84 channels of ours, and the failure must read as the step and the status. */
static void testBleRefused(void) {
  printf("BLE's PHY refused: nothing half-loaded, the energy scan on all 84 channels, the step and status reported\n");
  fresh();
  R.failViterbi = true;
  CHECK(zh_rx_ble(37) == ZR_ST_RADIO);
  CHECK(!R.bleOn && zr_radio_mode() == 0);   /* de-initialised again; nothing taken for loaded */
  zr_hwinfo_t hw;
  memset(&hw, 0, sizeof hw);
  zr_radio_info(&hw);
  CHECK(hw.railInit == ZR_STEP_BLE_PHY && hw.lastError == ((uint32_t)ZR_STEP_BLE_PHY << 24 | RAIL_STATUS_INVALID_STATE));
  int refused = R.rxRefused;
  for (uint8_t ch = 0; ch <= ZR_CH_MAX; ch++) {
    int8_t a = 0, p = 0;
    zh_energy(ch, 400, &a, &p);
    CHECK(R.lastRxMhz == 2400u + ch && a > -127);
  }
  CHECK(R.rxRefused == refused);   /* not one channel refused (1.0.1: 44 of 84, 0x21 each) */
  NO_VIOLATION();
  /* BLE again, once it can: the set-up error is over */
  R.failViterbi = false;
  CHECK(zh_rx_ble(39) == 0 && R.lastRxMhz == 2480);
  memset(&hw, 0, sizeof hw);
  zr_radio_info(&hw);
  CHECK(hw.railInit == 0);
  NO_VIOLATION();
}

/* ---- status codes ---------------------------------------------------------------------------------------- */
static void testStatusCodes(void) {
  printf("status codes: a refused RAIL_StartRx as its step and its sl_status_t, kept in a byte where the protocol has one\n");
  fresh();
  R.refuseRx = RAIL_STATUS_INVALID_PARAMETER;
  int8_t a, p;
  zh_energy(10, 400, &a, &p);
  CHECK(a == -127 && p == -127);
  zr_hwinfo_t hw;
  memset(&hw, 0, sizeof hw);
  zr_radio_info(&hw);
  CHECK(hw.rxStatus == 0x21 && hw.lastError == ((uint32_t)ZR_STEP_START_RX << 24 | 0x21u) && hw.railInit == 0);
  /* a status above a byte: 0xFE ("more"), never cut to a wrong small one; the whole of it in last_error */
  R.refuseRx = 0x1234;
  CHECK(zh_rx_ble(37) == ZR_ST_RADIO);
  memset(&hw, 0, sizeof hw);
  zr_radio_info(&hw);
  CHECK(hw.rxStatus == 0xFE && (hw.lastError & 0xFFFFFF) == 0x1234 && hw.lastError >> 24 == ZR_STEP_START_RX);
  R.refuseRx = 0;
  /* the steps' numbers are the protocol's (esp32/ZigmonGateway/efr_link.cpp names them) */
  CHECK(ZR_STEP_BLE_INIT == 4 && ZR_STEP_CONFIG_CHANNELS == 5 && ZR_STEP_START_RX == 8 && ZR_STEP_BLE_PHY == 10 &&
        ZR_STEP_RAIL_INIT == 14 && ZR_STEP_BLE_DEINIT == 15);
}

static void testSelftest(void) {
  printf("self-test: RX on 2440 MHz with valid RSSI, then one advertisement and its TX done; BLE refused: step 10\n");
  fresh();
  const uint8_t pdu[8] = {0x42, 6, 1, 2, 3, 4, 5, 6};
  zr_selftest_t t;
  memset(&t, 0, sizeof t);
  CHECK(zh_selftest(40, 20, pdu, 8, &t) == 0);
  CHECK(t.rxStatus == 0 && t.rxStep == 0 && t.valid > 0 && t.rssiMax == -60 && t.radioState == RAIL_RF_STATE_RX);
  CHECK(t.txStatus == 0 && t.txStep == 0 && t.txDone == 1 && t.railEvents >= 1 && R.lastTxMhz == 2402);
  NO_VIOLATION();
  R.failViterbi = true;
  memset(&t, 0, sizeof t);
  CHECK(zh_selftest(83, 20, pdu, 8, &t) == 0);
  CHECK(t.rxStatus == 0 && t.valid > 0 && t.txStatus == 0xFF && t.txStep == ZR_STEP_BLE_PHY);
  memset(&t, 0, sizeof t);
  CHECK(zh_selftest(83, 20, pdu, 8, &t) == 0);   /* again: our PHY loads although BLE stays refused */
  CHECK(t.rxStatus == 0 && t.valid > 0 && R.lastRxMhz == 2483);
  NO_VIOLATION();
}

/* ---- the energy sweep end to end: zr_app.c's ENERGY request over zr_radio.c over RAIL ----------------------- */
static zr_frame_t g_got[256];
static int g_nGot;
static void collect(void) {
  zr_rx_t rx;
  zr_rx_init(&rx);
  g_nGot = 0;
  for (size_t i = 0; i < g_outN; i++) {
    zr_frame_t f;
    if (zr_rx_byte(&rx, g_out[i], &f) && g_nGot < 256) g_got[g_nGot++] = f;
  }
  g_outN = 0;
}
static uint8_t g_seq;
static int ask(uint8_t type, const uint8_t* p, size_t n) {
  uint8_t w[ZR_MAX_WIRE];
  size_t m = zr_frame_build(type, g_seq++, p, n, w, sizeof w);
  for (size_t i = 0; i < m; i++) zr_uart_byte(w[i]);
  collect();
  for (int i = 0; i < g_nGot; i++)
    if (g_got[i].type == ZR_ANSWER(type)) return g_got[i].payload[0];
  return -1;
}

static void testSweepEndToEnd(void) {
  printf("energy sweep end to end: 0..83 with BLE receive on - 84 bins, each at 2400 + n MHz, BLE again after it\n");
  fresh();
  g_outN = 0;
  zr_init();
  collect();
  const uint8_t scan[8] = {1, 7, 30, 0, (uint8_t)-100, 0, 0, 0};
  CHECK(ask(ZR_BLE_SCAN, scan, sizeof scan) == ZR_ST_OK);
  for (int i = 0; i < 5; i++) zr_poll();
  CHECK(R.bleOn && R.state == RAIL_RF_STATE_RX);
  const uint8_t en[8] = {1, 0, ZR_CH_MAX, 1, 0x90, 0x01, 0xE8, 0x03};   /* 400 us a channel, every 1000 ms */
  CHECK(ask(ZR_ENERGY, en, sizeof en) == ZR_ST_OK);
  int polls = 0;
  const zr_frame_t* e = NULL;
  int pingsDuring = 0;
  for (; polls < 200 && !e; polls++) {
    zr_poll();
    collect();
    for (int i = 0; i < g_nGot && !e; i++)
      if (g_got[i].type == ZR_EV_ENERGY) e = &g_got[i];
    if (!e) {   /* (1.0.2) the UART is served while a sweep runs, and the radio stays on the scan's PHY */
      const uint8_t hi[2] = {'h', 'i'};
      if (ask(ZR_PING, hi, 2) == ZR_ST_OK) pingsDuring++;
      CHECK(R.phy == STUB_PHY_OURS);
    }
  }
  CHECK(e != NULL);
  if (!e) return;
  CHECK(polls > 1 && pingsDuring >= 1);   /* in parts */
  CHECK(e->len == 3 + 2 * 84 && e->payload[0] == 0 && e->payload[1] == 1 && e->payload[2] == 84);
  int floor = 0, wifi = 0, top = 0;
  for (int k = 0; k < 84; k++) {
    int8_t a = (int8_t)e->payload[3 + 2 * k];
    uint32_t mhz = 2400u + (uint32_t)k;
    CHECK(a == noise(mhz) / 4);
    floor += a == -96;
    wifi += a == -60;
    top += k >= 40 && a > -127;
  }
  CHECK(wifi == 21 && top == 44 && floor == 84 - 21 - 21);
  NO_VIOLATION();
  /* BLE receive again after the sweep */
  for (int i = 0; i < 3; i++) zr_poll();
  CHECK(R.bleOn && R.state == RAIL_RF_STATE_RX && R.phy == STUB_PHY_BLE);
  NO_VIOLATION();
}

int main(void) {
  testInit();
  testBleRx();
  testBleTx();
  testSwitching();
  testBleRefused();
  testStatusCodes();
  testSelftest();
  testSweepEndToEnd();
  printf("\n%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
