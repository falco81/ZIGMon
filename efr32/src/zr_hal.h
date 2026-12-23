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
  /* (1.1.0) */
  uint32_t zbFcsBad, auxScheduled, auxMissed;
  uint8_t blePhy;          /* ZR_PHY_* the BLE receiver is on, 0 none */
  /* (1.1.1) what ended the run before this one, when it was a fault or the watchdog (zr_proto.h ZR_CRASH_*) */
  uint8_t crashKind;
  uint32_t crashPc, crashLr, crashCfsr, crashHfsr, crashAddr, crashCrumb, crashCount;
  /* (1.1.5) the memory (INFO's ext4) */
  uint16_t ramKb;
  uint32_t ramUsed, stackSize, stackFree, imageBytes;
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
/* (1.1.1) what the main loop is doing now (ZR_CRUMB_*), kept where a fault or the watchdog's warning finds it */
void zh_crumb(uint32_t c);
/* (1.1.1) the watchdog fed, from a loop that may run long on purpose (GFSK repeats, the self-test's receive) */
void zh_feed(void);

void zh_idle(void);
/* Receive BLE advertising channel 37, 38 or 39 (its whitening and CRC) on the 1M PHY or (1.1.0) the coded one
 * (phy: ZR_PHY_1M, ZR_PHY_CODED). */
int zh_rx_ble(uint8_t advCh, uint8_t phy);
/* (1.1.0) follow extended advertising: an ADV_EXT_IND's AuxPtr is received where and when it points (the radio does
 * it from its interrupt, in time), up to ZR_EXT_HOPS PDUs a chain; each PDU comes to zr_on_ble with its hop */
void zh_ble_ext(bool follow);
/* (1.1.0) IEEE 802.15.4 (2.4 GHz O-QPSK) receive on channel 11..26, promiscuous, nothing acknowledged; badFcs: frames
 * whose FCS failed too. A blocking send of one MPDU (without its FCS: the radio adds it). */
int zh_rx_154(uint8_t ch, bool badFcs);
int zh_tx_154(uint8_t ch, const uint8_t* mpdu, uint8_t n);
/* A raw GFSK PHY: picks the radio configuration of the rate closest to the deviation, sets the sync
 * word and the fixed length. *phy / *dev: what is used. 0 or a ZR_ST_* status. */
int zh_gfsk_cfg(const zr_gfsk_cfg_t* c, uint8_t* phy, uint32_t* dev);
int zh_rx_gfsk(uint8_t ch);
/* Blocking sends (a few hundred microseconds each). pdu: the BLE PDU, header first (no access
 * address, no CRC: the radio adds them). */
int zh_tx_ble(uint8_t advCh, const uint8_t* pdu, uint8_t n);
int zh_tx_gfsk(uint8_t ch, const uint8_t* p, uint8_t n);
/* The energy on a channel (0..83 = 2400 + ch MHz) for `us`: the average and the peak, dBm; (1.1.0) busyDbm != 0: the
 * share of the samples at or above it, % (else 0). */
void zh_energy(uint8_t ch, uint16_t us, int8_t busyDbm, int8_t* avg, int8_t* peak, uint8_t* busyPct);
/* antenna: the 2.4 GHz RF path (0 or 1, RAIL_ConfigAntenna's default path). *actual: what the radio took, ZR_TX_UNSET
 * when it took none (no PA curves, a PA that did not configure). */
int zh_power(int16_t ddbm, uint8_t antenna, int16_t* actual);
int16_t zh_temp_c10(void);   /* 0x7FFF: unknown */
/* (1.0.1) RX on ch for ms, then one BLE advertisement (pdu, n) on 37 (blocking). 0 or a ZR_ST_* status. */
int zh_selftest(uint8_t ch, uint16_t ms, const uint8_t* pdu, uint8_t n, zr_selftest_t* out);

/* zr_app.c's entry points, which the HAL calls back (from the main loop, never an interrupt) */
/* ch: the advertising channel (37..39) for a primary PDU (hop 0), the secondary channel's index for an extended
 * advertisement's AUX_ADV_IND (hop 1) or AUX_CHAIN_IND (hop 2..); phy: ZR_PHY_* it came on */
void zr_on_ble(uint8_t ch, uint8_t phy, uint8_t hop, int8_t rssi, const uint8_t* pdu, uint8_t n);
/* (1.1.0) an 802.15.4 frame: the MPDU without its FCS */
void zr_on_154(uint8_t ch, int8_t rssi, uint8_t lqi, bool fcsOk, uint32_t timeUs, const uint8_t* mpdu, uint8_t n);
void zr_on_gfsk(uint8_t ch, int8_t rssi, const uint8_t* p, uint8_t n);

#ifdef __cplusplus
}
#endif
#endif
