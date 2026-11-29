/* ZIGMon radio - a recording RAIL that enforces the documented order (tests/rail_stub.h). */
#include "rail_stub.h"

#include <stdio.h>
#include <string.h>

#include "stub/pa_conversions_efr32.h"
#include "stub/rail_ble.h"
#include "stub/rail_config.h"

rail_stub_t R;
static int g_handle;
#define H_OK ((RAIL_Handle_t)&g_handle)

/* our PHYs, as radio/rail_config.c: 2400 + n MHz, n 0..83 */
static const RAIL_ChannelConfig_t kOurs[4] = {
    {2400000000u, 1000000u, 0, 83}, {2400000000u, 1000000u, 0, 83}, {2400000000u, 1000000u, 0, 83}, {2400000000u, 1000000u, 0, 83}};
const RAIL_ChannelConfig_t* channelConfigs[] = {&kOurs[0], &kOurs[1], &kOurs[2], &kOurs[3], NULL};
/* BLE's 1 Mbps PHY: 2402 + 2n MHz, n 0..39 */
static const RAIL_ChannelConfig_t kBle = {2402000000u, 2000000u, 0, 39};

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
  return R.phy == STUB_PHY_BLE ? &kBle : R.phy == STUB_PHY_OURS ? R.cfg : NULL;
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
RAIL_Status_t RAIL_SetRxTransitions(RAIL_Handle_t h, const RAIL_StateTransitions_t* t) { return handle(h, "RAIL_SetRxTransitions") ? 0 : RAIL_STATUS_INVALID_CALL; }
RAIL_Status_t RAIL_SetTxTransitions(RAIL_Handle_t h, const RAIL_StateTransitions_t* t) { return handle(h, "RAIL_SetTxTransitions") ? 0 : RAIL_STATUS_INVALID_CALL; }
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
  return handle(h, "RAIL_ConfigRxOptions") ? 0 : RAIL_STATUS_INVALID_CALL;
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
  return n;
}
int16_t RAIL_GetRssi(RAIL_Handle_t h, bool wait) {
  if (R.state != RAIL_RF_STATE_RX) return RAIL_RSSI_INVALID;
  return R.rssiAt ? R.rssiAt(R.lastRxMhz) : (int16_t)(-95 * 4);
}
RAIL_RadioState_t RAIL_GetRadioState(RAIL_Handle_t h) { return R.state; }
RAIL_RxPacketHandle_t RAIL_GetRxPacketInfo(RAIL_Handle_t h, RAIL_RxPacketHandle_t ph, RAIL_RxPacketInfo_t* info) {
  memset(info, 0, sizeof *info);
  return RAIL_RX_PACKET_HANDLE_INVALID;
}
RAIL_Status_t RAIL_GetRxPacketDetailsAlt(RAIL_Handle_t h, RAIL_RxPacketHandle_t ph, RAIL_RxPacketDetails_t* d) {
  return RAIL_STATUS_INVALID_CALL;
}
void RAIL_CopyRxPacket(uint8_t* pDest, const RAIL_RxPacketInfo_t* info) {
  if (info->firstPortionData) memcpy(pDest, info->firstPortionData, info->firstPortionBytes);
}

/* ---- BLE ---- */
RAIL_Status_t RAIL_BLE_Init(RAIL_Handle_t h) {
  if (!handle(h, "RAIL_BLE_Init")) return RAIL_STATUS_INVALID_CALL;
  if (!idleNow()) violation("RAIL_BLE_Init while the radio is not idle");
  R.bleOn = true;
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
  phyChanged();
  return 0;
}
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
