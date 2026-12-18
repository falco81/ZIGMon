/* ZIGMon radio - a recording RAIL that enforces the documented order (tests/rail_stub.h). */
#include "rail_stub.h"

#include <stdio.h>
#include <string.h>

#include "stub/pa_conversions_efr32.h"
#include "stub/rail_ble.h"
#include "stub/rail_config.h"
#include "stub/rail_ieee802154.h"

rail_stub_t R;
static int g_handle;
#define H_OK ((RAIL_Handle_t)&g_handle)

/* our PHYs, as radio/rail_config.c: 2400 + n MHz, n 0..83 */
static const RAIL_ChannelConfig_t kOurs[4] = {
    {2400000000u, 1000000u, 0, 83}, {2400000000u, 1000000u, 0, 83}, {2400000000u, 1000000u, 0, 83}, {2400000000u, 1000000u, 0, 83}};
const RAIL_ChannelConfig_t* channelConfigs[] = {&kOurs[0], &kOurs[1], &kOurs[2], &kOurs[3], NULL};
/* BLE's 1 Mbps PHY: 2402 + 2n MHz, n 0..39 */
static const RAIL_ChannelConfig_t kBle = {2402000000u, 2000000u, 0, 39};
/* (1.1.0) the IEEE 802.15.4 2.4 GHz PHY: channels 11..26 at 2405 + 5 (k - 11) MHz */
static const RAIL_ChannelConfig_t kIeee = {2405000000u, 5000000u, 11, 26};

static RAIL_TxPowerConfig_t g_pc = {RAIL_TX_POWER_MODE_2P4GIG_HP, 3300, 10};

void rail_stub_reset(void) {
  memset(&R, 0, sizeof R);
  R.state = RAIL_RF_STATE_INACTIVE;
  R.power = RAIL_TX_POWER_MIN;
}

static void logc(const char* name) {
  if (R.nLog < STUB_LOG) snprintf(R.log[R.nLog++], sizeof R.log[0], "%s", name);
}
static void violation(const char* why) {
  if (!R.violations++) snprintf(R.firstViolation, sizeof R.firstViolation, "%s (call %d)", why, R.nLog);
}
static bool handle(RAIL_Handle_t h, const char* name) {
  logc(name);
  if (!R.inited || h != H_OK) { violation("a RAIL call before RAIL_Init or on another handle"); return false; }
  return true;
}
static bool idleNow(void) { return R.state == RAIL_RF_STATE_IDLE || R.state == RAIL_RF_STATE_INACTIVE; }
static const RAIL_ChannelConfig_t* loaded(void) {
  return R.phy == STUB_PHY_BLE ? &kBle : R.phy == STUB_PHY_OURS ? R.cfg : R.phy == STUB_PHY_154 ? &kIeee : NULL;
}
static bool validCh(uint16_t ch) {
  const RAIL_ChannelConfig_t* c = loaded();
  return c && ch >= c->channelNumberStart && ch <= c->channelNumberEnd;
}
static uint32_t mhzOf(uint16_t ch) {
  const RAIL_ChannelConfig_t* c = loaded();
  return c ? (c->baseFrequency + c->channelSpacing * (uint32_t)(ch - c->channelNumberStart)) / 1000000u : 0;
}
static void phyChanged(void) {
  R.phyLoads++;
  R.pendingCal = true;
  R.paStale = true;
  R.bleParams = false;
}
static uint16_t blePhys(uint16_t logical) { return logical == 37 ? 0 : logical == 38 ? 12 : logical == 39 ? 39 : 0xFFFF; }

int rail_stub_count(const char* name, int from) {
  int n = 0;
  for (int i = from < 0 ? 0 : from; i < R.nLog; i++) n += !strcmp(R.log[i], name);
  return n;
}
int rail_stub_find(const char* name, int from) {
  for (int i = from < 0 ? 0 : from; i < R.nLog; i++)
    if (!strcmp(R.log[i], name)) return i;
  return -1;
}

/* ---- the PA conversions ---- */
void sl_rail_util_pa_init(void) {
  logc("sl_rail_util_pa_init");
  R.paInit = true;
}
RAIL_TxPowerConfig_t* sl_rail_util_pa_get_tx_power_config_2p4ghz(void) { return &g_pc; }

/* ---- RAIL ---- */
RAIL_Handle_t RAIL_Init(RAIL_Config_t* railCfg, void (*cb)(RAIL_Handle_t)) {
  logc("RAIL_Init");
  if (!R.paInit) violation("RAIL_Init before sl_rail_util_pa_init: no power curves");
  if (R.inited) violation("RAIL_Init twice");
  R.inited = true;
  R.state = RAIL_RF_STATE_IDLE;
  R.cb = railCfg ? railCfg->eventsCallback : NULL;
  return H_OK;
}
RAIL_Status_t RAIL_ConfigCal(RAIL_Handle_t h, RAIL_Calibration_t enable) { return handle(h, "RAIL_ConfigCal") ? 0 : RAIL_STATUS_INVALID_CALL; }
RAIL_Status_t RAIL_Calibrate(RAIL_Handle_t h, RAIL_CalValues_t* values, RAIL_Calibration_t force) {
  if (!handle(h, "RAIL_Calibrate")) return RAIL_STATUS_INVALID_CALL;
  R.pendingCal = false;
  return 0;
}
RAIL_Status_t RAIL_ConfigEvents(RAIL_Handle_t h, RAIL_Events_t mask, RAIL_Events_t events) {
  if (!handle(h, "RAIL_ConfigEvents")) return RAIL_STATUS_INVALID_CALL;
  R.events = (R.events & ~mask) | (events & mask);
  return 0;
}
RAIL_Status_t RAIL_ConfigAntenna(RAIL_Handle_t h, const RAIL_AntennaConfig_t* c) {
  if (!handle(h, "RAIL_ConfigAntenna")) return RAIL_STATUS_INVALID_CALL;
  return c->defaultPath > 1 ? RAIL_STATUS_INVALID_PARAMETER : 0;
}
uint16_t RAIL_SetTxFifo(RAIL_Handle_t h, uint8_t* addr, uint16_t initLength, uint16_t size) {
  handle(h, "RAIL_SetTxFifo");
  return size;
}
/* (1.1.3) RAIL's rule: after RX success goes to TX, RX or IDLE and error to RX or IDLE; after TX both go to RX or IDLE -
 * anything else (RAIL_RF_STATE_INACTIVE, a zeroed struct) is RAIL_STATUS_INVALID_PARAMETER on the real chip */
static bool rxIdle(RAIL_RadioState_t s) { return s == RAIL_RF_STATE_RX || s == RAIL_RF_STATE_IDLE; }
static bool rxTransOk(const RAIL_StateTransitions_t* t) {
  return t && (rxIdle(t->success) || t->success == RAIL_RF_STATE_TX) && rxIdle(t->error);
}
static bool txTransOk(const RAIL_StateTransitions_t* t) { return t && rxIdle(t->success) && rxIdle(t->error); }
RAIL_Status_t RAIL_SetRxTransitions(RAIL_Handle_t h, const RAIL_StateTransitions_t* t) {
  if (!handle(h, "RAIL_SetRxTransitions")) return RAIL_STATUS_INVALID_CALL;
  if (!rxTransOk(t)) { violation("RAIL_SetRxTransitions with an invalid state"); return RAIL_STATUS_INVALID_PARAMETER; }
  return 0;
}
RAIL_Status_t RAIL_SetTxTransitions(RAIL_Handle_t h, const RAIL_StateTransitions_t* t) {
  if (!handle(h, "RAIL_SetTxTransitions")) return RAIL_STATUS_INVALID_CALL;
  if (!txTransOk(t)) { violation("RAIL_SetTxTransitions with an invalid state"); return RAIL_STATUS_INVALID_PARAMETER; }
  return 0;
}
RAIL_Status_t RAIL_SetStateTiming(RAIL_Handle_t h, RAIL_StateTiming_t* t) {
  if (!handle(h, "RAIL_SetStateTiming")) return RAIL_STATUS_INVALID_CALL;
  if (!idleNow()) violation("RAIL_SetStateTiming while the radio is not idle");
  R.searchTimeout = t->rxSearchTimeout;
  return 0;
}
RAIL_Status_t RAIL_ConfigTxPower(RAIL_Handle_t h, const RAIL_TxPowerConfig_t* c) {
  if (!handle(h, "RAIL_ConfigTxPower")) return RAIL_STATUS_INVALID_CALL;
  R.paStale = false;
  R.paConfigs++;
  return 0;
}
RAIL_Status_t RAIL_SetTxPowerDbm(RAIL_Handle_t h, RAIL_TxPower_t p) {
  if (!handle(h, "RAIL_SetTxPowerDbm")) return RAIL_STATUS_INVALID_CALL;
  if (R.paStale && R.phy != STUB_PHY_NONE) violation("RAIL_SetTxPowerDbm after a PHY change, before RAIL_ConfigTxPower");
  R.power = p > 200 ? 200 : p;
  return 0;
}
RAIL_TxPower_t RAIL_GetTxPowerDbm(RAIL_Handle_t h) { return R.power; }
void RAIL_Idle(RAIL_Handle_t h, RAIL_IdleMode_t mode, bool wait) {
  if (handle(h, "RAIL_Idle")) R.state = RAIL_RF_STATE_IDLE;
}
RAIL_Status_t RAIL_ConfigRxOptions(RAIL_Handle_t h, RAIL_RxOptions_t mask, RAIL_RxOptions_t options) {
  if (!handle(h, "RAIL_ConfigRxOptions")) return RAIL_STATUS_INVALID_CALL;
  R.rxOptions = (R.rxOptions & ~mask) | (options & mask);
  return 0;
}
uint16_t RAIL_SetFixedLength(RAIL_Handle_t h, uint16_t length) {
  handle(h, "RAIL_SetFixedLength");
  if (R.phy == STUB_PHY_BLE) violation("RAIL_SetFixedLength on BLE's PHY");
  return length;
}
uint16_t RAIL_ConfigChannels(RAIL_Handle_t h, const RAIL_ChannelConfig_t* config, RAIL_RadioConfigChangedCallback_t cb) {
  if (!handle(h, "RAIL_ConfigChannels")) return 0;
  if (!idleNow()) violation("RAIL_ConfigChannels while the radio is not idle");
  if (R.bleOn) { violation("RAIL_ConfigChannels in BLE mode (RAIL_BLE_Deinit first)"); return 0; }
  if (R.ieeeOn) violation("RAIL_ConfigChannels with 802.15.4 on (RAIL_IEEE802154_Deinit first)");
  if (!config) return 0;
  R.phy = STUB_PHY_OURS;
  R.cfg = config;
  phyChanged();
  return config->channelNumberStart;   /* the first channel: 0 for ours (not a failure) */
}
RAIL_Status_t RAIL_IsValidChannel(RAIL_Handle_t h, uint16_t ch) {
  if (!handle(h, "RAIL_IsValidChannel")) return RAIL_STATUS_INVALID_CALL;
  return validCh(ch) ? 0 : RAIL_STATUS_INVALID_PARAMETER;
}
RAIL_Status_t RAIL_ConfigSyncWords(RAIL_Handle_t h, const RAIL_SyncWordConfig_t* c) {
  if (!handle(h, "RAIL_ConfigSyncWords")) return RAIL_STATUS_INVALID_CALL;
  if (!idleNow()) violation("RAIL_ConfigSyncWords while the radio is not idle");
  if (R.phy != STUB_PHY_OURS) violation("RAIL_ConfigSyncWords on a PHY not ours");
  return c->syncWordBits < 2 || c->syncWordBits > 32 ? RAIL_STATUS_INVALID_PARAMETER : 0;
}
RAIL_Status_t RAIL_SetTxAltPreambleLength(RAIL_Handle_t h, uint16_t length) { return handle(h, "RAIL_SetTxAltPreambleLength") ? 0 : RAIL_STATUS_INVALID_CALL; }

RAIL_Status_t RAIL_StartRx(RAIL_Handle_t h, uint16_t ch, const void* si) {
  if (!handle(h, "RAIL_StartRx")) return RAIL_STATUS_INVALID_CALL;
  R.rxStarts++;
  if (R.refuseRx) { R.rxRefused++; return R.refuseRx; }
  if (R.phy == STUB_PHY_NONE) { R.rxRefused++; return RAIL_STATUS_INVALID_CALL; }
  if (!validCh(ch)) { R.rxRefused++; return RAIL_STATUS_INVALID_PARAMETER; }
  if (R.state == RAIL_RF_STATE_TX) violation("RAIL_StartRx while a TX runs");
  if (R.pendingCal) violation("RAIL_StartRx with the new PHY's calibrations pending");
  if (!(R.events & RAIL_EVENT_RX_PACKET_RECEIVED)) violation("RAIL_StartRx without RAIL_EVENT_RX_PACKET_RECEIVED configured");
  if (R.phy == STUB_PHY_BLE) {
    if (!R.bleOn) violation("RAIL_StartRx on BLE's PHY outside BLE mode");
    if (!R.bleParams) violation("BLE RX without RAIL_BLE_ConfigChannelRadioParams");
    else if (blePhys(R.bleLogical) != ch) violation("BLE RX on a physical channel other than the whitening's logical one");
    if (R.crcInit != 0x555555u || R.accessAddress != 0x8E89BED6u || R.whiteningOff) violation("BLE RX not with the advertising parameters");
    if (R.searchTimeout) violation("BLE RX with an RX search timeout (BLE's default timing): it would stop listening");
  }
  if (R.phy == STUB_PHY_154) {
    if (!R.ieeeOn) violation("802.15.4 RX without RAIL_IEEE802154_Init");
    if (!R.promiscuous) violation("802.15.4 RX not promiscuous: other PANs' frames would be filtered");
    if (R.autoAck) violation("802.15.4 RX with auto-ack: the monitor would acknowledge other devices' frames");
  }
  R.state = RAIL_RF_STATE_RX;
  R.lastRxCh = ch;
  R.lastRxMhz = mhzOf(ch);
  return 0;
}
RAIL_Status_t RAIL_StartTx(RAIL_Handle_t h, uint16_t ch, RAIL_TxOptions_t opt, const void* si) {
  if (!handle(h, "RAIL_StartTx")) return RAIL_STATUS_INVALID_CALL;
  if (R.phy == STUB_PHY_NONE) return RAIL_STATUS_INVALID_CALL;
  if (!validCh(ch)) return RAIL_STATUS_INVALID_PARAMETER;
  if (R.pendingCal) violation("RAIL_StartTx with the new PHY's calibrations pending");
  if (R.paStale) violation("RAIL_StartTx after a PHY change without RAIL_ConfigTxPower");
  if (R.phy == STUB_PHY_BLE && (!R.bleOn || !R.bleParams || blePhys(R.bleLogical) != ch))
    violation("BLE TX without its channel's radio parameters");
  R.txStarts++;
  R.lastTxMhz = mhzOf(ch);
  R.state = RAIL_RF_STATE_IDLE;   /* sent at once; the TX transitions go to idle */
  if (R.cb) R.cb(H_OK, RAIL_EVENT_TX_PACKET_SENT);
  return 0;
}
uint16_t RAIL_WriteTxFifo(RAIL_Handle_t h, const uint8_t* d, uint16_t n, bool reset) {
  handle(h, "RAIL_WriteTxFifo");
  if (reset) R.txFifoN = 0;
  for (uint16_t i = 0; i < n && R.txFifoN < sizeof R.txFifo; i++) R.txFifo[R.txFifoN++] = d[i];
  return n;
}
int16_t RAIL_GetRssi(RAIL_Handle_t h, bool wait) {
  if (R.state != RAIL_RF_STATE_RX) return RAIL_RSSI_INVALID;
  return R.rssiAt ? R.rssiAt(R.lastRxMhz) : (int16_t)(-95 * 4);
}
RAIL_RadioState_t RAIL_GetRadioState(RAIL_Handle_t h) { return R.state; }
static bool g_inRx;   /* inside rail_stub_rx's callback: the packet is there */
RAIL_RxPacketHandle_t RAIL_GetRxPacketInfo(RAIL_Handle_t h, RAIL_RxPacketHandle_t ph, RAIL_RxPacketInfo_t* info) {
  memset(info, 0, sizeof *info);
  if (!g_inRx) return RAIL_RX_PACKET_HANDLE_INVALID;
  info->packetStatus = R.rxStatus;
  info->packetBytes = R.rxN;
  info->firstPortionBytes = R.rxN;
  info->firstPortionData = R.rx;
  return (RAIL_RxPacketHandle_t)1;
}
RAIL_Status_t RAIL_GetRxPacketDetailsAlt(RAIL_Handle_t h, RAIL_RxPacketHandle_t ph, RAIL_RxPacketDetails_t* d) {
  if (!g_inRx || ph != (RAIL_RxPacketHandle_t)1) return RAIL_STATUS_INVALID_CALL;
  memset(d, 0, sizeof *d);
  d->rssi = R.rxRssi;
  d->lqi = R.rxLqi;
  d->crcPassed = R.rxStatus == RAIL_RX_PACKET_READY_SUCCESS;
  d->timeReceived.packetTime = R.rxTime + 500u;   /* the default position: somewhere after the start */
  d->timeReceived.timePosition = RAIL_PACKET_TIME_DEFAULT;
  return 0;
}
RAIL_Status_t RAIL_GetRxTimePreambleStartAlt(RAIL_Handle_t h, RAIL_RxPacketDetails_t* d) {
  if (!g_inRx) return RAIL_STATUS_INVALID_CALL;
  if (!d->timeReceived.totalPacketBytes) violation("RAIL_GetRxTimePreambleStartAlt without totalPacketBytes");
  d->timeReceived.packetTime = R.rxTime;
  d->timeReceived.timePosition = RAIL_PACKET_TIME_AT_PREAMBLE_START;
  return 0;
}
RAIL_Time_t RAIL_GetTime(void) { return R.now; }
RAIL_Status_t RAIL_ScheduleRx(RAIL_Handle_t h, uint16_t ch, const RAIL_ScheduleRxConfig_t* c, const void* si) {
  if (!handle(h, "RAIL_ScheduleRx")) return RAIL_STATUS_INVALID_CALL;
  if (R.refuseSchedule) return RAIL_STATUS_INVALID_PARAMETER;
  if (!idleNow()) violation("RAIL_ScheduleRx while the radio is not idle");
  if (!validCh(ch)) return RAIL_STATUS_INVALID_PARAMETER;
  if (c->startMode == RAIL_TIME_ABSOLUTE && (int32_t)(c->start - R.now) < 0) return RAIL_STATUS_INVALID_PARAMETER;
  if (R.phy == STUB_PHY_BLE && (!R.bleParams || R.crcInit != 0x555555u || R.accessAddress != 0x8E89BED6u))
    violation("a scheduled BLE RX without the advertising parameters");
  R.schedules++;
  R.lastSchedule = *c;
  R.lastScheduleCh = ch;
  R.state = RAIL_RF_STATE_RX;
  R.lastRxCh = ch;
  R.lastRxMhz = mhzOf(ch);
  return 0;
}
void rail_stub_rx(const uint8_t* d, uint16_t n, bool ok, int8_t rssi, uint8_t lqi, RAIL_Time_t at) {
  if (R.state != RAIL_RF_STATE_RX) violation("a packet arrived while the radio was not receiving");
  if (n > sizeof R.rx) n = sizeof R.rx;
  memcpy(R.rx, d, n);
  R.rxN = n;
  R.rxStatus = ok ? RAIL_RX_PACKET_READY_SUCCESS : RAIL_RX_PACKET_READY_CRC_ERROR;
  R.rxRssi = rssi;
  R.rxLqi = lqi;
  R.rxTime = at;
  g_inRx = true;
  if (R.cb) R.cb(H_OK, RAIL_EVENT_RX_PACKET_RECEIVED);
  g_inRx = false;
}
void rail_stub_sched_end(void) {
  R.state = RAIL_RF_STATE_IDLE;
  if (R.cb) R.cb(H_OK, RAIL_EVENT_RX_SCHEDULED_RX_END);
}
void RAIL_CopyRxPacket(uint8_t* pDest, const RAIL_RxPacketInfo_t* info) {
  if (info->firstPortionData) memcpy(pDest, info->firstPortionData, info->firstPortionBytes);
}

/* ---- BLE ---- */
RAIL_Status_t RAIL_BLE_Init(RAIL_Handle_t h) {
  if (!handle(h, "RAIL_BLE_Init")) return RAIL_STATUS_INVALID_CALL;
  if (!idleNow()) violation("RAIL_BLE_Init while the radio is not idle");
  if (R.ieeeOn) violation("RAIL_BLE_Init with 802.15.4 on (RAIL_IEEE802154_Deinit first)");
  R.bleOn = true;
  R.blePhyKind = 1;
  R.phy = STUB_PHY_BLE;   /* "initially establishing the BLE 1 Mbps PHY" */
  R.searchTimeout = 10000;   /* BLE's default timing has an RX search timeout */
  phyChanged();
  return 0;
}
RAIL_Status_t RAIL_BLE_Deinit(RAIL_Handle_t h) {
  if (!handle(h, "RAIL_BLE_Deinit")) return RAIL_STATUS_INVALID_CALL;
  if (!idleNow()) violation("RAIL_BLE_Deinit while the radio is not idle");
  if (!R.bleOn) violation("RAIL_BLE_Deinit outside BLE mode");
  R.bleOn = false;   /* BLE's PHY stays loaded until RAIL_ConfigChannels */
  R.bleParams = false;
  return 0;
}
bool RAIL_BLE_IsEnabled(RAIL_Handle_t h) { return R.bleOn; }
RAIL_Status_t RAIL_BLE_ConfigPhy1MbpsViterbi(RAIL_Handle_t h) {
  if (!handle(h, "RAIL_BLE_ConfigPhy1MbpsViterbi")) return RAIL_STATUS_INVALID_CALL;
  if (!R.bleOn) { violation("RAIL_BLE_ConfigPhy1MbpsViterbi outside BLE mode"); return RAIL_STATUS_INVALID_CALL; }
  if (!idleNow()) violation("RAIL_BLE_ConfigPhy1MbpsViterbi while the radio is not idle");
  if (R.failViterbi) return RAIL_STATUS_INVALID_STATE;
  R.phy = STUB_PHY_BLE;
  R.blePhyKind = 1;
  phyChanged();
  return 0;
}
RAIL_Status_t RAIL_BLE_ConfigPhy2MbpsViterbi(RAIL_Handle_t h) {
  if (!handle(h, "RAIL_BLE_ConfigPhy2MbpsViterbi")) return RAIL_STATUS_INVALID_CALL;
  if (!R.bleOn) { violation("RAIL_BLE_ConfigPhy2MbpsViterbi outside BLE mode"); return RAIL_STATUS_INVALID_CALL; }
  if (!idleNow()) violation("RAIL_BLE_ConfigPhy2MbpsViterbi while the radio is not idle");
  R.phy = STUB_PHY_BLE;
  R.blePhyKind = 2;
  phyChanged();
  return 0;
}
RAIL_Status_t RAIL_BLE_ConfigPhyCoded(RAIL_Handle_t h, RAIL_BLE_Coding_t coding) {
  if (!handle(h, "RAIL_BLE_ConfigPhyCoded")) return RAIL_STATUS_INVALID_CALL;
  if (!R.bleOn) { violation("RAIL_BLE_ConfigPhyCoded outside BLE mode"); return RAIL_STATUS_INVALID_CALL; }
  if (!idleNow()) violation("RAIL_BLE_ConfigPhyCoded while the radio is not idle");
  if (coding > 3) return RAIL_STATUS_INVALID_PARAMETER;
  R.phy = STUB_PHY_BLE;
  R.blePhyKind = 3;
  R.bleCoding = coding;
  phyChanged();
  return 0;
}

/* ---- (1.1.0) IEEE 802.15.4 ---- */
RAIL_Status_t RAIL_IEEE802154_Config2p4GHzRadio(RAIL_Handle_t h) {
  if (!handle(h, "RAIL_IEEE802154_Config2p4GHzRadio")) return RAIL_STATUS_INVALID_CALL;
  if (!idleNow()) violation("RAIL_IEEE802154_Config2p4GHzRadio while the radio is not idle");
  if (R.bleOn) { violation("RAIL_IEEE802154_Config2p4GHzRadio in BLE mode (RAIL_BLE_Deinit first)"); return RAIL_STATUS_INVALID_CALL; }
  R.phy = STUB_PHY_154;
  R.ieeeRadio = true;
  phyChanged();
  return 0;
}
RAIL_Status_t RAIL_IEEE802154_Init(RAIL_Handle_t h, const RAIL_IEEE802154_Config_t* c) {
  if (!handle(h, "RAIL_IEEE802154_Init")) return RAIL_STATUS_INVALID_CALL;
  if (!idleNow()) violation("RAIL_IEEE802154_Init while the radio is not idle");
  if (R.bleOn) violation("RAIL_IEEE802154_Init in BLE mode");
  if (R.ieeeOn) violation("RAIL_IEEE802154_Init twice (RAIL_IEEE802154_Deinit first)");
  /* (1.1.3) with auto-ack off it applies the config's transitions as they are (RAIL_ConfigAutoAck) */
  if (!c->ackConfig.enable && (!rxTransOk(&c->ackConfig.rxTransitions) || !txTransOk(&c->ackConfig.txTransitions))) {
    violation("RAIL_IEEE802154_Init with auto-ack off and an invalid transition (a zeroed one is INACTIVE)");
    return RAIL_STATUS_INVALID_PARAMETER;
  }
  R.ieeeOn = true;
  R.promiscuous = c->promiscuousMode;
  R.autoAck = c->ackConfig.enable;
  R.framesMask = c->framesMask;
  R.searchTimeout = c->timings.rxSearchTimeout;
  return 0;
}
RAIL_Status_t RAIL_IEEE802154_Deinit(RAIL_Handle_t h) {
  if (!handle(h, "RAIL_IEEE802154_Deinit")) return RAIL_STATUS_INVALID_CALL;
  if (!idleNow()) violation("RAIL_IEEE802154_Deinit while the radio is not idle");
  if (!R.ieeeOn) violation("RAIL_IEEE802154_Deinit with 802.15.4 off");
  R.ieeeOn = false;
  return 0;
}
bool RAIL_IEEE802154_IsEnabled(RAIL_Handle_t h) { return R.ieeeOn; }
RAIL_Status_t RAIL_BLE_ConfigPhy1Mbps(RAIL_Handle_t h) {
  handle(h, "RAIL_BLE_ConfigPhy1Mbps");
  R.legacyBleCalls++;
  return RAIL_STATUS_INVALID_CALL;   /* deprecated; not on Series 2: the PHY loaded stays as it was */
}
RAIL_Status_t RAIL_BLE_ConfigChannelRadioParams(RAIL_Handle_t h, uint32_t crcInit, uint32_t aa, uint16_t ch, bool noWhitening) {
  if (!handle(h, "RAIL_BLE_ConfigChannelRadioParams")) return RAIL_STATUS_INVALID_CALL;
  if (!R.bleOn) { violation("RAIL_BLE_ConfigChannelRadioParams outside BLE mode"); return RAIL_STATUS_INVALID_CALL; }
  if (!idleNow()) violation("RAIL_BLE_ConfigChannelRadioParams while the radio is not idle");
  if (ch > 39) return RAIL_STATUS_INVALID_PARAMETER;
  R.bleParams = true;
  R.crcInit = crcInit;
  R.accessAddress = aa;
  R.bleLogical = ch;
  R.whiteningOff = noWhitening;
  return 0;
}
