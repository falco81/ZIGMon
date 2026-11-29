/* ZIGMon radio - what the protocol logic (zr_app.c) needs from the chip. hal_efr32.c implements
 * it on RAIL; tests/host_hal.c on the host, for the native tests. */
#ifndef ZR_HAL_H
#define ZR_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint8_t rate;            /* ZR_RATE_* */
  uint32_t deviation;      /* Hz, as asked */
  uint8_t syncBits;        /* 8..32 */
  uint32_t sync;           /* the first bit on the air is bit syncBits-1 */
  uint8_t len;             /* fixed payload bytes */
  uint8_t flags;           /* ZR_GFSK_LSB_FIRST */
  uint16_t preambleBits;   /* TX */
} zr_gfsk_cfg_t;

typedef struct {
  uint8_t pins[4];         /* rx, tx, rts, cts (ZR_PIN_NONE when unknown) */
  uint8_t flow;
  uint8_t radioErr;        /* 0: the radio came up */
  uint8_t resetCause;
  uint32_t part;           /* DEVINFO->PART */
  uint16_t flashKb;
  uint16_t caps;           /* ZR_CAP_* the chip and build have */
  /* (1.0.1) the radio's own state, for INFO's extension (zr_proto.h) */
  uint8_t railInit, calStatus, paStatus, powerStatus, antStatus, rfPath, rxStatus, radioState, hfxo, cpuMhz;
  uint8_t bootBasepri, bootPrimask;
  uint32_t rxStarts, rxPackets, rxCrc, rxLost, rssiValid, railEvents, lastError;
  int16_t txActual;        /* ZR_TX_UNSET: no power the radio took */
} zr_hwinfo_t;

typedef struct {
  uint8_t rxStatus, radioState, txStatus, txDone, rfPath;
  uint8_t rxStep, txStep;  /* (1.0.2) the ZR_STEP_* that kept RX / TX from starting, 0 none */
  uint16_t valid, invalid, txMs;
  int8_t rssiMin, rssiMax, rssiAvg;
  uint32_t railEvents, rxPackets;
} zr_selftest_t;

uint32_t zh_ms(void);
void zh_delay_us(uint32_t us);
bool zh_uart_send(const uint8_t* p, size_t n);   /* false: no room (the frame is dropped whole) */
void zh_set_flow(bool on);
void zh_info(zr_hwinfo_t* out);

void zh_idle(void);
/* Receive BLE advertising channel 37, 38 or 39 (the BLE 1M PHY, its whitening and CRC). */
int zh_rx_ble(uint8_t advCh);
/* A raw GFSK PHY: picks the radio configuration of the rate closest to the deviation, sets the sync
 * word and the fixed length. *phy / *dev: what is used. 0 or a ZR_ST_* status. */
int zh_gfsk_cfg(const zr_gfsk_cfg_t* c, uint8_t* phy, uint32_t* dev);
int zh_rx_gfsk(uint8_t ch);
/* Blocking sends (a few hundred microseconds each). pdu: the BLE PDU, header first (no access
 * address, no CRC: the radio adds them). */
int zh_tx_ble(uint8_t advCh, const uint8_t* pdu, uint8_t n);
int zh_tx_gfsk(uint8_t ch, const uint8_t* p, uint8_t n);
/* The energy on a channel (0..83 = 2400 + ch MHz) for `us`: the average and the peak, dBm. */
void zh_energy(uint8_t ch, uint16_t us, int8_t* avg, int8_t* peak);
/* antenna: the 2.4 GHz RF path (0 or 1, RAIL_ConfigAntenna's default path). *actual: what the radio took, ZR_TX_UNSET
 * when it took none (no PA curves, a PA that did not configure). */
int zh_power(int16_t ddbm, uint8_t antenna, int16_t* actual);
int16_t zh_temp_c10(void);   /* 0x7FFF: unknown */
/* (1.0.1) RX on ch for ms, then one BLE advertisement (pdu, n) on 37 (blocking). 0 or a ZR_ST_* status. */
int zh_selftest(uint8_t ch, uint16_t ms, const uint8_t* pdu, uint8_t n, zr_selftest_t* out);

/* zr_app.c's entry points, which the HAL calls back (from the main loop, never an interrupt) */
void zr_on_ble(uint8_t advCh, int8_t rssi, const uint8_t* pdu, uint8_t n);
void zr_on_gfsk(uint8_t ch, int8_t rssi, const uint8_t* p, uint8_t n);

#ifdef __cplusplus
}
#endif
#endif
