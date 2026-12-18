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
  int mode;            /* 0 idle, 1 BLE, 2 GFSK, 3 802.15.4 */
  uint8_t blePhy;      /* (1.1.0) the PHY of the last BLE receive */
  bool ext, zbBad;
  int zbTx;
  uint8_t lastZb[128], lastZbN, lastZbCh;
  int busyCalls;
  int8_t lastBusyDbm;
  uint8_t ch;
  uint16_t log[HOST_LOG];   /* 0x100 | BLE channel (| 0x80 coded), 0x200 | GFSK channel, 0x300 | 802.15.4 channel */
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
  /* (1.1.1) the crumb the app left last, and the crash record zh_info reports */
  uint32_t crumb, crumbs;
  uint8_t crashKind;
  uint32_t crashPc, crashCrumb, crashCount;
} host_t;

extern host_t H;

#endif
