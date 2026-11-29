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
  o->caps = ZR_CAP_BLE_RX | ZR_CAP_BLE_TX | ZR_CAP_GFSK | ZR_CAP_ENERGY | ZR_CAP_2M | ZR_CAP_250K | ZR_CAP_TEMP;
}

void zh_idle(void) { H.mode = 0; H.idles++; }

int zh_rx_ble(uint8_t advCh) {
  H.mode = 1;
  H.ch = advCh;
  if (H.nLog < HOST_LOG) H.log[H.nLog++] = (uint16_t)(0x100 | advCh);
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

void zh_energy(uint8_t ch, uint16_t us, int8_t* avg, int8_t* peak) {
  H.energyCalls++;
  /* a Wi-Fi network on channel 6 (2437 MHz, 20 MHz wide): louder there */
  int d = (int)ch + 2400 - 2437;
  if (d < 0) d = -d;
  *avg = (int8_t)(d < 10 ? -60 : -95);
  *peak = (int8_t)(d < 10 ? -45 : -90);
}

int zh_power(int16_t ddbm, uint8_t antenna, int16_t* actual) {
  if (antenna) return ZR_ST_UNSUPPORTED;
  *actual = ddbm > 200 ? 200 : ddbm;
  return 0;
}

int16_t zh_temp_c10(void) { return 315; }
