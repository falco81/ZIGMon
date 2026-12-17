/* ZIGMon radio - the RAIL stub's state (tests/rail_stub.c), for tests/test_radio.c.
 *
 * The stub records every call and enforces the rules of the RAIL documentation (rail.h, rail_ble.h of the SDK)
 * that zr_radio.c depends on; a broken rule is a "violation" (counted, the first one kept in words):
 *   - sl_rail_util_pa_init before RAIL_Init; nothing before RAIL_Init;
 *   - RAIL_BLE_Init loads BLE's 1 Mbps PHY (BLE's channels: 0..39, 2402 + 2n MHz) and its default timing, which has
 *     an RX search timeout; RAIL_BLE_Deinit leaves that PHY loaded (only RAIL_ConfigChannels replaces it);
 *   - the RAIL_BLE_* configuration only between RAIL_BLE_Init and RAIL_BLE_Deinit; RAIL_ConfigChannels not while
 *     BLE is on ("call RAIL_BLE_Deinit first");
 *   - RAIL_BLE_ConfigPhy1Mbps (the legacy non-Viterbi PHY) refuses with RAIL_STATUS_INVALID_CALL: the xG26 has none;
 *   - a PHY change, RAIL_BLE_ConfigChannelRadioParams and RAIL_ConfigSyncWords only while the radio is idle;
 *   - after a PHY change: its pending calibrations before RX/TX, RAIL_ConfigTxPower (then RAIL_SetTxPowerDbm) again
 *     before TX;
 *   - RAIL_StartRx / RAIL_StartTx on a channel the loaded PHY does not have: RAIL_STATUS_INVALID_PARAMETER;
 *   - in BLE mode RX: the channel's radio parameters set (CRC init 0x555555, access address 0x8E89BED6, whitening on)
 *     for the logical channel of the physical one, and no RX search timeout;
 *   - RX with RAIL_EVENT_RX_PACKET_RECEIVED among the events. */
#ifndef ZR_RAIL_STUB_H
#define ZR_RAIL_STUB_H

#include "stub/rail.h"

#define STUB_LOG 4096
#define STUB_PHY_NONE 0
#define STUB_PHY_BLE 1
#define STUB_PHY_OURS 2
#define STUB_PHY_154 3     /* (1.1.0) channels 11..26, 2405 + 5 (k - 11) MHz */

typedef struct {
  /* the radio */
  bool paInit, inited, bleOn, pendingCal, paStale;
  int phy;                        /* STUB_PHY_* */
  const RAIL_ChannelConfig_t* cfg;   /* ours, when phy is STUB_PHY_OURS */
  uint32_t searchTimeout;
  RAIL_RadioState_t state;
  RAIL_Events_t events;
  bool bleParams;
  uint32_t crcInit, accessAddress;
  uint16_t bleLogical;
  bool whiteningOff;
  void (*cb)(RAIL_Handle_t, RAIL_Events_t);
  int16_t power;
  /* what happened */
  int violations;
  char firstViolation[200];
  char log[STUB_LOG][48];
  int nLog;
  int rxStarts, rxRefused, txStarts, phyLoads, paConfigs, legacyBleCalls;
  uint16_t lastRxCh;
  uint32_t lastRxMhz;             /* the frequency the last RX started on */
  uint32_t lastTxMhz;
  /* injected failures */
  bool failViterbi;               /* RAIL_BLE_ConfigPhy1MbpsViterbi refuses */
  RAIL_Status_t refuseRx;         /* RAIL_StartRx answers this (0: as the rules say) */
  /* the noise floor the RSSI reads: per MHz, quarter dBm */
  int16_t (*rssiAt)(uint32_t mhz);
  /* (1.1.0) */
  bool ieeeOn, ieeeRadio, promiscuous, autoAck;
  uint8_t framesMask;
  int blePhyKind;                 /* 1 1M, 2 2M, 3 coded (BLE mode) */
  uint8_t bleCoding;
  RAIL_RxOptions_t rxOptions;
  RAIL_Time_t now;                /* RAIL_GetTime */
  int schedules;
  RAIL_ScheduleRxConfig_t lastSchedule;
  uint16_t lastScheduleCh;
  bool refuseSchedule;
  uint8_t txFifo[256];
  uint16_t txFifoN;
  /* a received packet, handed to the callback by rail_stub_rx */
  uint8_t rx[300];
  uint16_t rxN;
  RAIL_RxPacketStatus_t rxStatus;
  int8_t rxRssi;
  uint8_t rxLqi;
  RAIL_Time_t rxTime;             /* its preamble's start */
} rail_stub_t;

extern rail_stub_t R;
void rail_stub_reset(void);
/* how many calls named `name` the log has from index `from` */
int rail_stub_count(const char* name, int from);
/* the log index of the first call named `name` from `from`, -1 none */
int rail_stub_find(const char* name, int from);
/* (1.1.0) a packet received now (its preamble began at `at`): the events callback runs, as from the interrupt */
void rail_stub_rx(const uint8_t* d, uint16_t n, bool ok, int8_t rssi, uint8_t lqi, RAIL_Time_t at);
/* the scheduled receive's window ended (RAIL_EVENT_RX_SCHEDULED_RX_END) */
void rail_stub_sched_end(void);

#endif
