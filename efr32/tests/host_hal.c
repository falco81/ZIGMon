/* ZIGMon radio - zr_hal.h on the host, for the native tests: a clock the test moves, the UART into a
 * buffer, a radio that records what it is asked to do. */
#include "host_hal.h"

#include <string.h>

#include "../src/zr_proto.h"

host_t H;

uint32_t zh_ms(void) { return H.now; }
void zh_delay_us(uint32_t us) { H.delayedUs += us; }

bool zh_uart_send(const uint8_t* p, size_t n) {
  if (H.uartFull || H.outN + n > sizeof H.out) return false;
  memcpy(H.out + H.outN, p, n);
  H.outN += n;
  return true;
}

void zh_set_flow(bool on) { H.flow = on; }

void zh_info(zr_hwinfo_t* o) {
  o->pins[0] = 0x06; o->pins[1] = 0x05; o->pins[2] = 0x04; o->pins[3] = 0x03;
  o->flow = H.flow;
  o->radioErr = 0;
  o->resetCause = 1;
  o->part = 0x1A0004;
  o->flashKb = 3200;
  o->caps = ZR_CAP_BLE_RX | ZR_CAP_BLE_TX | ZR_CAP_GFSK | ZR_CAP_ENERGY | ZR_CAP_2M | ZR_CAP_250K | ZR_CAP_TEMP |
            ZR_CAP_ZB_RX | ZR_CAP_OCCUPANCY | ZR_CAP_BLE_EXT | ZR_CAP_BLE_CODED | ZR_CAP_RANGE | ZR_CAP_BEACON_REQ;
  o->zbFcsBad = 3; o->auxScheduled = 40; o->auxMissed = 2; o->blePhy = H.mode == 1 ? H.blePhy : 0;
  o->railInit = 0; o->calStatus = 0; o->paStatus = H.noPa ? 2 : 0; o->powerStatus = 0; o->antStatus = 0;
  o->rfPath = H.rfPath; o->rxStatus = 0; o->radioState = 2; o->hfxo = 3; o->cpuMhz = 39;
  o->bootBasepri = 0x60; o->bootPrimask = 0;
  o->ramKb = 512; o->ramUsed = 61234; o->stackSize = 4096; o->stackFree = 3000; o->imageBytes = 98765;
  o->rxStarts = (uint32_t)H.nLog; o->rxPackets = H.rxPackets; o->rxCrc = H.rxCrc; o->rxLost = 0; o->rssiValid = 1234;
  o->railEvents = 77; o->lastError = 0x05000003u;
  o->txActual = H.noPa ? (int16_t)ZR_TX_UNSET : 100;
  o->crashKind = H.crashKind; o->crashPc = H.crashPc; o->crashLr = H.crashKind ? 0x0800ABCDu : 0;
  o->crashCfsr = H.crashKind == ZR_CRASH_BUS ? 0x8200u : 0; o->crashHfsr = H.crashKind ? 0x40000000u : 0;
  o->crashAddr = H.crashKind == ZR_CRASH_BUS ? 0x20090000u : 0; o->crashCrumb = H.crashCrumb; o->crashCount = H.crashCount;
}

void zh_crumb(uint32_t c) { H.crumb = c; H.crumbs++; }
void zh_feed(void) {}

void zh_idle(void) { H.mode = 0; H.idles++; }

int zh_rx_ble(uint8_t advCh, uint8_t phy) {
  H.mode = 1;
  H.ch = advCh;
  H.blePhy = phy;
  if (H.nLog < HOST_LOG) H.log[H.nLog++] = (uint16_t)(0x100 | advCh | (phy == ZR_PHY_CODED ? 0x80 : 0));
  return 0;
}

void zh_ble_ext(bool follow) { H.ext = follow; }

int zh_rx_154(uint8_t ch, bool badFcs) {
  H.mode = 3;
  H.ch = ch;
  H.zbBad = badFcs;
  if (H.nLog < HOST_LOG) H.log[H.nLog++] = (uint16_t)(0x300 | ch);
  return 0;
}

int zh_tx_154(uint8_t ch, const uint8_t* p, uint8_t n) {
  H.zbTx++;
  H.lastZbCh = ch;
  memcpy(H.lastZb, p, n);
  H.lastZbN = n;
  return 0;
}

int zh_gfsk_cfg(const zr_gfsk_cfg_t* c, uint8_t* phy, uint32_t* dev) {
  if (c->rate == ZR_RATE_250K && H.no250k) return ZR_ST_UNSUPPORTED;
  H.cfg = *c;
  *phy = c->rate;
  *dev = c->rate == ZR_RATE_2M ? 400000 : c->rate == ZR_RATE_1M ? 250000 : 160000;
  return 0;
}

int zh_rx_gfsk(uint8_t ch) {
  H.mode = 2;
  H.ch = ch;
  if (H.nLog < HOST_LOG) H.log[H.nLog++] = (uint16_t)(0x200 | ch);
  return 0;
}

int zh_tx_ble(uint8_t advCh, const uint8_t* pdu, uint8_t n) {
  H.bleTx++;
  H.lastTxCh = advCh;
  memcpy(H.lastTx, pdu, n);
  H.lastTxN = n;
  return 0;
}

int zh_tx_gfsk(uint8_t ch, const uint8_t* p, uint8_t n) {
  H.gfskTx++;
  H.lastTxCh = ch;
  memcpy(H.lastTx, p, n);
  H.lastTxN = n;
  return 0;
}

void zh_energy(uint8_t ch, uint16_t us, int8_t busyDbm, int8_t* avg, int8_t* peak, uint8_t* busyPct) {
  H.energyCalls++;
  H.lastBusyDbm = busyDbm;
  if (busyDbm) H.busyCalls++;
  /* a Wi-Fi network on channel 6 (2437 MHz, 20 MHz wide): louder there */
  int d = (int)ch + 2400 - 2437;
  if (d < 0) d = -d;
  *avg = (int8_t)(d < 10 ? -60 : -95);
  *peak = (int8_t)(d < 10 ? -45 : -90);
  *busyPct = busyDbm ? (uint8_t)(d < 10 ? 62 : 1) : 0;
}

int zh_power(int16_t ddbm, uint8_t antenna, int16_t* actual) {
  if (antenna > 1) return ZR_ST_BAD_ARG;
  H.rfPath = antenna;
  *actual = H.noPa ? (int16_t)ZR_TX_UNSET : ddbm > 200 ? 200 : ddbm;
  return 0;
}

int zh_selftest(uint8_t ch, uint16_t ms, const uint8_t* pdu, uint8_t n, zr_selftest_t* o) {
  H.selftests++;
  H.selftestCh = ch;
  H.selftestMs = ms;
  H.bleTx++;
  memcpy(H.lastTx, pdu, n);
  H.lastTxN = n;
  o->rxStatus = 0; o->radioState = 2; o->valid = 4000; o->invalid = 3; o->rssiMin = -97; o->rssiMax = -41; o->rssiAvg = -88;
  o->txStatus = 0; o->txDone = 1; o->txMs = 1; o->railEvents = 12; o->rxPackets = 0; o->rfPath = H.rfPath;
  return 0;
}

int16_t zh_temp_c10(void) { return 315; }
