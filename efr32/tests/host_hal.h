/* ZIGMon radio - the host HAL's state, for the tests. */
#ifndef HOST_HAL_H
#define HOST_HAL_H

#include "../src/zr_hal.h"

#define HOST_LOG 256

typedef struct {
  uint32_t now;
  uint32_t delayedUs;
  uint8_t out[65536];
  size_t outN;
  bool uartFull;
  bool flow;
  bool no250k;
  int mode;            /* 0 idle, 1 BLE, 2 GFSK */
  uint8_t ch;
  uint16_t log[HOST_LOG];   /* 0x100 | BLE channel, 0x200 | GFSK channel: each receive started */
  int nLog;
  int idles;
  zr_gfsk_cfg_t cfg;
  int bleTx, gfskTx, energyCalls;
  uint8_t lastTxCh, lastTx[64], lastTxN;
  bool noPa;           /* (1.0.1) the radio takes no power (no PA curves): zh_power says ZR_TX_UNSET */
  uint8_t rfPath;
  uint32_t rxPackets, rxCrc;   /* what the "radio" counted */
  int selftests;
  uint8_t selftestCh;
  uint16_t selftestMs;
} host_t;

extern host_t H;

#endif
