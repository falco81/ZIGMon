/* ZIGMon radio (TI CC2652P) - the radio on the SimpleLink RF driver (zr_radio_ti.h), the counterpart of
 * efr32/src/zr_radio.c (RAIL). One RF driver client at a time, opened with the setup of the PHY in use:
 *   M_BLE   the BLE5 setup (SysConfig's bt5le1m): BLE advertising-channel receive (CMD_BLE5_GENERIC_RX, 1M or coded),
 *           legacy advertising (CMD_BLE5_ADV / _ADV_SCAN / _ADV_NC), and the RSSI of any 2400 + n MHz (a generic receive
 *           on a custom frequency, n + 100 = 2300 + 100 + n MHz) for the energy scan and the self-test;
 *   M_154   the IEEE 802.15.4 setup: CMD_IEEE_RX with frame filtering off (promiscuous, no auto-ack), CMD_FS + CMD_IEEE_TX;
 *   M_GFSK  a proprietary 2.4 GHz setup built from SysConfig's 250 kbps 2-GFSK one with the asked rate, deviation, sync
 *           word length and preamble (CMD_PROP_RADIO_DIV_SETUP_PA), CMD_FS + CMD_PROP_RX / CMD_PROP_TX, fixed length.
 * A switch closes the client (RF_close: the radio powers down) and opens it again with the other setup (the driver
 * allows two clients, and one client re-running its setup is not in its API). The PA: SysConfig's combined 2.4 GHz
 * table of the LAUNCHXL-CC1352P-2 design (standard PA to 5 dBm, the 20 dBm PA above), set again after every open.
 * Received packets go through a circular RX queue of the RF core; the RF driver's callback (a software interrupt)
 * copies them to our own queue, which the main loop passes on (zr_radio_drain).
 *
 * The INFO / SELFTEST fields keep their RAIL names; here (efr32/src/zr_proto.h's ZR_STEP_* with this meaning):
 *   railInit / radioErr  the step that failed: ZR_STEP_RAIL_INIT RF_open, ZR_STEP_CONFIG_CHANNELS CMD_FS,
 *                        ZR_STEP_SET_TX_POWER RF_setTxPower, ZR_STEP_START_RX / _START_TX the command
 *   lastError            step << 24 | the RF driver's status or the command's status word
 *   radioState           the state of the receive command (its status word's low byte: 2 active, 0 none)
 *   railEvents           the RF driver's callbacks */
#include "zr_radio_ti.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include <ti/devices/DeviceFamily.h>
#include DeviceFamily_constructPath(driverlib/rf_mailbox.h)
#include DeviceFamily_constructPath(driverlib/rf_common_cmd.h)
#include DeviceFamily_constructPath(driverlib/rf_data_entry.h)
#include DeviceFamily_constructPath(driverlib/rf_ble_cmd.h)
#include DeviceFamily_constructPath(driverlib/rf_ble_mailbox.h)
#include DeviceFamily_constructPath(driverlib/rf_ieee_cmd.h)
#include DeviceFamily_constructPath(driverlib/rf_ieee_mailbox.h)
#include DeviceFamily_constructPath(driverlib/rf_prop_cmd.h)
#include DeviceFamily_constructPath(driverlib/rf_prop_mailbox.h)
#include <ti/drivers/rf/RF.h>

#include "zr_proto.h"
#include "zr_ti_phys.h"

#define BLE_ACCESS_ADDRESS 0x8E89BED6u
#define BLE_CRC_INIT 0x55u                /* each of the three bytes */
#define CH_CUSTOM 100u                    /* BLE5 channel n + 100: 2300 + 100 + n MHz, our channel n */

enum { M_NONE = 0, M_BLE, M_GFSK, M_154 };

static RF_Object g_rfObj;
static RF_Handle g_rf;
static uint8_t g_mode = M_NONE, g_loadedPhy = 0xFF, g_err;
static rfc_CMD_BLE5_RADIO_SETUP_PA_t g_setBle;
static rfc_CMD_RADIO_SETUP_PA_t g_set154;
static rfc_CMD_PROP_RADIO_DIV_SETUP_PA_t g_setProp;

static zr_gfsk_cfg_t g_cfg;
static bool g_haveCfg;
static uint32_t g_dev;                  /* the deviation of the GFSK PHY, Hz */
static int16_t g_power = 100;           /* asked, 0.1 dBm */
static int16_t g_txActual = ZR_TX_UNSET;
static uint8_t g_paSt = 0xFF, g_powSt = 0xFF, g_rxSt = 0xFF, g_blePhy, g_rxCh;
static uint32_t g_lastError;
static volatile uint32_t g_rxStarts, g_rxPackets, g_rxCrc, g_events, g_rssiValid, g_zbFcsBad, g_pqLost;

static uint32_t cyc(void) { return zr_cycles(); }
static uint32_t perMs(void) { return zr_cpu_hz() / 1000u; }
static uint8_t st8(uint32_t s) { return (uint8_t)(s > 0xFE ? 0xFE : s); }
static void fail(uint8_t step, uint32_t st) { g_lastError = (uint32_t)step << 24 | (st & 0xFFFFFFu); }

/* ---- received packets: the RF core's queue, then ours --------------------------------------------------------- */
#define NENT 4
#define ENT_DATA 272                                     /* 2 length bytes, a BLE PDU of up to 2 + 255, RSSI, ... */
#define ENT_HDR offsetof(rfc_dataEntryGeneral_t, data)
#define ENT_SIZE ((ENT_HDR + ENT_DATA + 3u) & ~3u)
static uint8_t g_ent[NENT][ENT_SIZE] __attribute__((aligned(4)));
static dataQueue_t g_q;
static uint8_t* g_readEnt;

#define PKTQ 16
typedef struct {
  uint8_t mode, ch, n, phy, lqi;
  bool ok;
  int8_t rssi;
  uint32_t time;
  uint8_t d[2 + 255];
} pkt_t;
static pkt_t g_pq[PKTQ];
static volatile uint8_t g_pqHead, g_pqTail;

/* the receive under way: its command (posted again if it ends on its own) */
static RF_Op* g_rxOp;
static RF_CmdHandle g_rxH;
static volatile bool g_rxOn, g_rxDied, g_stopping;
static RF_Op* g_retryOp;                 /* a receive that ended by itself, posted again at g_retryAt */
static uint32_t g_retryAt;

static void queueInit(void) {
  for (int i = 0; i < NENT; i++) {
    rfc_dataEntryGeneral_t* e = (rfc_dataEntryGeneral_t*)g_ent[i];
    e->pNextEntry = g_ent[(i + 1) % NENT];
    e->status = DATA_ENTRY_PENDING;
    e->config.type = DATA_ENTRY_TYPE_GEN;
    e->config.lenSz = 2;                                 /* each element starts with its length, 2 bytes */
    e->config.irqIntv = 0;
    e->length = ENT_DATA;
  }
  g_q.pCurrEntry = g_ent[0];
  g_q.pLastEntry = NULL;                                 /* circular */
  g_readEnt = g_ent[0];
}

static int8_t clampRssi(int v) { return (int8_t)(v < -127 ? -127 : v > 20 ? 20 : v); }

/* an 802.15.4 LQI from the RSSI, as TI's MAC does: -97 dBm (sensitivity) .. +10 dBm (saturation) to 0..255 */
static uint8_t lqiOf(int8_t rssi) {
  int v = ((int)rssi + 97) * 255 / 107;
  return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

/* one element of a finished entry: what the command was asked to store (see the receive commands below) */
static void take(const uint8_t* el, uint16_t len) {
  uint8_t next = (uint8_t)((g_pqHead + 1) % PKTQ);
  if (next == g_pqTail) { g_pqLost++; return; }
  pkt_t* p = &g_pq[g_pqHead];
  memset(p, 0, offsetof(pkt_t, d));
  p->mode = g_mode;
  p->ch = g_rxCh;
  if (g_mode == M_BLE) {             /* header, length, payload, RSSI (CRC errors flushed by the core) */
    if (len < 3) return;
    uint16_t n = (uint16_t)(len - 1);
    if (2u + el[1] < n) n = (uint16_t)(2u + el[1]);
    p->rssi = (int8_t)el[len - 1];
    p->phy = g_blePhy;
    p->ok = true;
    p->n = (uint8_t)(n > 255 ? 255 : n);
    memcpy(p->d, el, p->n);
    g_rxPackets++;
  } else if (g_mode == M_154) {      /* MPDU without its FCS, RSSI, correlation | CRC error << 7, timestamp (4 MHz) */
    if (len < 6) return;
    uint16_t n = (uint16_t)(len - 6);
    p->rssi = (int8_t)el[n];
    p->ok = (el[n + 1] & 0x80u) == 0;
    p->lqi = lqiOf(p->rssi);
    p->time = ((uint32_t)el[n + 2] | (uint32_t)el[n + 3] << 8 | (uint32_t)el[n + 4] << 16 | (uint32_t)el[n + 5] << 24) / 4u;
    p->n = (uint8_t)(n > ZR_MAX_ZB_FRAME ? ZR_MAX_ZB_FRAME : n);
    memcpy(p->d, el, p->n);
    if (p->ok) g_rxPackets++;
    else { g_rxCrc++; g_zbFcsBad++; }
  } else if (g_mode == M_GFSK) {     /* the fixed-length payload, RSSI */
    if (len < 2) return;
    uint16_t n = (uint16_t)(len - 1);
    p->rssi = (int8_t)el[n];
    p->ok = true;
    p->n = (uint8_t)(n > ZR_MAX_GFSK_LEN ? ZR_MAX_GFSK_LEN : n);
    memcpy(p->d, el, p->n);
    g_rxPackets++;
  } else {
    return;
  }
  g_pqHead = next;
}

/* the finished entries, in order, back to the core */
static void drainEntries(void) {
  for (int k = 0; k < NENT && g_readEnt; k++) {
    rfc_dataEntryGeneral_t* e = (rfc_dataEntryGeneral_t*)g_readEnt;
    if (e->status != DATA_ENTRY_FINISHED && e->status != DATA_ENTRY_UNFINISHED) break;
    if (e->status == DATA_ENTRY_FINISHED) {
      const uint8_t* d = &e->data;
      uint16_t len = (uint16_t)(d[0] | d[1] << 8);
      if (len <= ENT_DATA - 2u) take(d + 2, len);
    }
    e->status = DATA_ENTRY_PENDING;
    g_readEnt = e->pNextEntry;
  }
}

#define RX_END (RF_EventLastCmdDone | RF_EventCmdAborted | RF_EventCmdStopped | RF_EventCmdCancelled)

static void rxCb(RF_Handle h, RF_CmdHandle ch, RF_EventMask e) {
  (void)h;
  g_events++;
  if (e & RF_EventRxEntryDone) drainEntries();
  if ((e & RX_END) && ch == g_rxH && !g_stopping) {
    drainEntries();
    g_rxDied = true;     /* the receive ended by itself (an error): the main loop posts it again */
  }
}

static int postRx(RF_Op* op) {
  g_retryOp = NULL;
  queueInit();
  g_rxStarts++;
  g_rxOp = op;
  g_rxDied = false;
  g_rxH = RF_postCmd(g_rf, op, RF_PriorityNormal, rxCb, RF_EventRxEntryDone);
  if (g_rxH < 0) {
    g_rxSt = 0xFE;
    fail(ZR_STEP_START_RX, (uint32_t)(int32_t)g_rxH);
    g_rxOp = NULL;
    return ZR_ST_RADIO;
  }
  g_rxSt = 0;
  g_rxOn = true;
  return 0;
}

static void stopRx(void) {
  g_retryOp = NULL;
  if (!g_rxOn) return;
  g_stopping = true;
  (void)RF_cancelCmd(g_rf, g_rxH, 0);   /* abort at once */
  (void)RF_pendCmd(g_rf, g_rxH, 0);
  g_rxOn = false;
  g_stopping = false;
  g_rxOp = NULL;
  drainEntries();
}

/* ---- the PA ------------------------------------------------------------------------------------------------------ */
/* the highest entry of the table at or below the power asked (the lowest one when all are above) */
static const RF_TxPowerTable_Entry* paEntry(int16_t ddbm) {
  const RF_TxPowerTable_Entry* t = ZR_TI_PA_TABLE;
  const RF_TxPowerTable_Entry* best = NULL;
  const RF_TxPowerTable_Entry* low = NULL;
  for (; t->power != RF_TxPowerTable_INVALID_DBM; t++) {
    if (!low || t->power < low->power) low = t;
    if ((int16_t)(t->power * 10) <= ddbm && (!best || t->power > best->power)) best = t;
  }
  return best ? best : low;
}

static void applyPower(void) {
  const RF_TxPowerTable_Entry* e = paEntry(g_power);
  if (!g_rf || !e) { g_txActual = ZR_TX_UNSET; return; }
  RF_Stat s = RF_setTxPower(g_rf, e->value);
  g_powSt = g_paSt = st8((uint32_t)s);
  if (s != RF_StatSuccess) {
    fail(ZR_STEP_SET_TX_POWER, (uint32_t)s);
    g_txActual = ZR_TX_UNSET;
  } else {
    g_txActual = (int16_t)(e->power * 10);
  }
}

/* ---- the PHYs ---------------------------------------------------------------------------------------------------- */
/* our GFSK PHYs: the rate, the RX filter (the narrowest of the core's that takes the signal: 2 x (deviation + rate / 2),
 * the 2.4 GHz bandwidths being 1.125 x the listed ones) */
static const struct { uint8_t rate; uint32_t bps; } kPhys[] = {{ZR_RATE_1M, 1000000u}, {ZR_RATE_2M, 2000000u}, {ZR_RATE_250K, 250000u}};
static const struct { uint8_t code; uint32_t khz; } kRxBw[] = {
    {86, 220}, {87, 265}, {88, 307}, {89, 350}, {90, 441}, {91, 530}, {92, 615}, {93, 699}, {94, 882}, {95, 1060},
    {96, 1229}, {97, 1399}, {98, 1763}, {99, 2119}, {100, 2458}, {101, 2797}, {102, 3526}, {103, 4238}};

static uint8_t phyOf(uint8_t rate) {
  for (uint8_t i = 0; i < sizeof kPhys / sizeof kPhys[0]; i++)
    if (kPhys[i].rate == rate) return i;
  return 0xFF;
}

static void propSetup(uint8_t phy) {
  g_setProp = ZR_TI_PROP_SETUP;
  uint32_t bps = kPhys[phy].bps, dev = g_dev;
  g_setProp.symbolRate.preScale = 15;
  g_setProp.symbolRate.rateWord = (uint32_t)(((uint64_t)bps * 15u << 20) / 24000000u);   /* 24 MHz x word / (15 x 2^20) */
  g_setProp.symbolRate.decimMode = 0;
  if (dev <= 511750u) {
    g_setProp.modulation.deviationStepSz = 0;            /* 250 Hz */
    g_setProp.modulation.deviation = (uint16_t)((dev + 125u) / 250u);
  } else {
    g_setProp.modulation.deviationStepSz = 1;            /* 1 kHz */
    g_setProp.modulation.deviation = (uint16_t)((dev + 500u) / 1000u);
  }
  uint32_t need = 2u * (dev + bps / 2u) / 1000u;
  uint8_t bw = kRxBw[sizeof kRxBw / sizeof kRxBw[0] - 1].code;
  for (uint8_t i = 0; i < sizeof kRxBw / sizeof kRxBw[0]; i++)
    if (kRxBw[i].khz >= need) { bw = kRxBw[i].code; break; }
  g_setProp.rxBw = bw;
  if (bps != 250000u) g_setProp.intFreq = (int16_t)0x8000;   /* the core's own IF for the wide filters */
  if (g_haveCfg) {
    g_setProp.formatConf.nSwBits = g_cfg.syncBits;
    g_setProp.formatConf.bBitReversal = 0;
    g_setProp.formatConf.bMsbFirst = 1;                  /* the sync word's top bit first; the payload as EFR32's */
    g_setProp.formatConf.whitenMode = 0;
    g_setProp.formatConf.fecMode = 0;
    uint16_t pb = g_cfg.preambleBits ? (uint16_t)((g_cfg.preambleBits + 7u) / 8u) : 4u;
    g_setProp.preamConf.nPreamBytes = (uint8_t)(pb < 1 ? 1 : pb > 30 ? 30 : pb);
    g_setProp.preamConf.preamMode = 0;
  }
}

/* the client open with the setup of mode m (phy: our GFSK PHY) */
static int openMode(uint8_t m, uint8_t phy) {
  if (g_rf && g_mode == m && (m != M_GFSK || g_loadedPhy == phy)) return 0;
  stopRx();
  if (g_rf) {
    RF_close(g_rf);
    g_rf = NULL;
  }
  g_mode = M_NONE;
  g_loadedPhy = 0xFF;
  RF_Params p;
  RF_Params_init(&p);
  RF_Mode* mode;
  RF_RadioSetup* set;
  if (m == M_BLE) {
    g_setBle = ZR_TI_BLE_SETUP;
    mode = &ZR_TI_BLE_MODE;
    set = (RF_RadioSetup*)&g_setBle;
  } else if (m == M_154) {
    g_set154 = ZR_TI_IEEE_SETUP;
    mode = &ZR_TI_IEEE_MODE;
    set = (RF_RadioSetup*)&g_set154;
  } else {
    propSetup(phy);
    mode = &ZR_TI_PROP_MODE;
    set = (RF_RadioSetup*)&g_setProp;
  }
  g_rf = RF_open(&g_rfObj, mode, set, &p);
  if (!g_rf) {
    g_err = ZR_STEP_RAIL_INIT;
    fail(ZR_STEP_RAIL_INIT, m);
    return ZR_ST_RADIO;
  }
  g_mode = m;
  g_loadedPhy = m == M_GFSK ? phy : 0xFF;
  if (g_err == ZR_STEP_RAIL_INIT) g_err = 0;
  applyPower();
  return 0;
}

/* the synthesizer on mhz (prop and standalone 802.15.4 send) */
static rfc_CMD_FS_t g_fs;
static int fs(uint16_t mhz) {
  memset(&g_fs, 0, sizeof g_fs);
  g_fs.commandNo = CMD_FS;
  g_fs.startTrigger.triggerType = TRIG_NOW;
  g_fs.condition.rule = COND_NEVER;
  g_fs.frequency = mhz;
  g_fs.fractFreq = 0;
  (void)RF_runCmd(g_rf, (RF_Op*)&g_fs, RF_PriorityNormal, NULL, 0);
  if (g_fs.status != DONE_OK) {
    fail(ZR_STEP_CONFIG_CHANNELS, g_fs.status);
    return ZR_ST_RADIO;
  }
  return 0;
}

/* ---- BLE -------------------------------------------------------------------------------------------------------- */
static rfc_CMD_BLE5_GENERIC_RX_t g_bleRx;
static rfc_bleGenericRxPar_t g_bleRxPar;
static rfc_bleGenericRxOutput_t g_bleRxOut;

/* a generic BLE receive on channel (0..39 BLE, 60.. custom), every packet kept (bRepeat), CRC errors dropped;
 * queue NULL: nothing stored (the RSSI only) */
static int bleRx(uint8_t channel, uint8_t phy, bool whiten, dataQueue_t* q) {
  memset(&g_bleRx, 0, sizeof g_bleRx);
  memset(&g_bleRxPar, 0, sizeof g_bleRxPar);
  g_bleRx.commandNo = CMD_BLE5_GENERIC_RX;
  g_bleRx.startTrigger.triggerType = TRIG_NOW;
  g_bleRx.condition.rule = COND_NEVER;
  g_bleRx.channel = channel;
  g_bleRx.whitening.bOverride = whiten ? 0 : 1;          /* init 0: no whitening (a custom frequency) */
  g_bleRx.phyMode.mainMode = phy == ZR_PHY_CODED ? 2 : 0;
  g_bleRx.pParams = &g_bleRxPar;
  g_bleRx.pOutput = &g_bleRxOut;
  g_bleRxPar.pRxQ = q;
  g_bleRxPar.rxConfig.bAutoFlushIgnored = 1;
  g_bleRxPar.rxConfig.bAutoFlushCrcErr = 1;
  g_bleRxPar.rxConfig.bAutoFlushEmpty = 1;
  g_bleRxPar.rxConfig.bIncludeLenByte = 1;
  g_bleRxPar.rxConfig.bAppendRssi = 1;
  g_bleRxPar.bRepeat = 1;
  g_bleRxPar.accessAddress = BLE_ACCESS_ADDRESS;
  g_bleRxPar.crcInit0 = g_bleRxPar.crcInit1 = g_bleRxPar.crcInit2 = BLE_CRC_INIT;
  g_bleRxPar.endTrigger.triggerType = TRIG_NEVER;
  return postRx((RF_Op*)&g_bleRx);
}

void zh_idle(void) { stopRx(); }

int zh_rx_ble(uint8_t advCh, uint8_t phy) {
  if (advCh < 37 || advCh > 39 || (phy != ZR_PHY_1M && phy != ZR_PHY_CODED)) return ZR_ST_BAD_ARG;
  if (openMode(M_BLE, 0)) return ZR_ST_RADIO;
  stopRx();
  g_rxCh = advCh;
  g_blePhy = phy;
  return bleRx(advCh, phy, true, &g_q);
}

/* extended advertising's AuxPtrs are not followed here (no ZR_CAP_BLE_EXT): the ADV_EXT_IND itself still comes */
void zh_ble_ext(bool follow) { (void)follow; }

static rfc_CMD_BLE5_ADV_NC_t g_adv;      /* CMD_BLE5_ADV, _ADV_SCAN and _ADV_NC share this layout */
static rfc_bleAdvPar_t g_advPar;
static rfc_bleAdvOutput_t g_advOut;
static rfc_bleWhiteListEntry_t g_wl;     /* one entry, disabled: no request is answered */
static uint8_t g_advEnt[ENT_HDR + 64] __attribute__((aligned(4)));   /* where a request heard would go (none kept) */
static dataQueue_t g_advQ;
static uint16_t g_advAddr[3];
static uint8_t g_advData[ZR_MAX_ADV_DATA];

/* one legacy advertising PDU (header, length, AdvA, AdvData) on advCh, blocking; 0 or the status word */
static uint32_t advertise(uint8_t advCh, const uint8_t* pdu, uint8_t n) {
  uint8_t type = pdu[0] & 0x0F, dn = (uint8_t)(pdu[1] - 6);
  if (dn > ZR_MAX_ADV_DATA || 8u + dn > n) dn = n > 8 ? (uint8_t)(n - 8) : 0;
  if (dn > ZR_MAX_ADV_DATA) dn = ZR_MAX_ADV_DATA;
  memcpy(g_advAddr, pdu + 2, 6);
  memcpy(g_advData, pdu + 8, dn);
  memset(&g_adv, 0, sizeof g_adv);
  memset(&g_advPar, 0, sizeof g_advPar);
  memset(&g_wl, 0, sizeof g_wl);
  g_wl.size = 1;
  g_adv.commandNo = type == 0 ? CMD_BLE5_ADV : type == 6 ? CMD_BLE5_ADV_SCAN : CMD_BLE5_ADV_NC;
  g_adv.startTrigger.triggerType = TRIG_NOW;
  g_adv.condition.rule = COND_NEVER;
  g_adv.channel = advCh;
  g_adv.phyMode.mainMode = 0;
  g_adv.pParams = &g_advPar;
  g_adv.pOutput = &g_advOut;
  rfc_dataEntryGeneral_t* e = (rfc_dataEntryGeneral_t*)g_advEnt;
  e->pNextEntry = g_advEnt;
  e->status = DATA_ENTRY_PENDING;
  e->config.type = DATA_ENTRY_TYPE_GEN;
  e->config.lenSz = 1;
  e->length = 64;
  g_advQ.pCurrEntry = g_advEnt;
  g_advQ.pLastEntry = NULL;
  g_advPar.pRxQ = &g_advQ;
  g_advPar.rxConfig.bAutoFlushIgnored = 1;
  g_advPar.rxConfig.bAutoFlushCrcErr = 1;
  g_advPar.rxConfig.bAutoFlushEmpty = 1;
  g_advPar.advConfig.advFilterPolicy = 3;                 /* requests only from the (empty) white list */
  g_advPar.advConfig.deviceAddrType = (pdu[0] >> 6) & 1;
  g_advPar.advConfig.chSel = (pdu[0] >> 5) & 1;
  g_advPar.advLen = dn;
  g_advPar.pAdvData = g_advData;
  g_advPar.pDeviceAddress = g_advAddr;
  g_advPar.pWhiteList = &g_wl;
  g_advPar.endTrigger.triggerType = TRIG_NEVER;
  (void)RF_runCmd(g_rf, (RF_Op*)&g_adv, RF_PriorityNormal, NULL, 0);
  return (g_adv.status & 0xFF00u) == BLE_DONE_OK ? 0 : (g_adv.status ? g_adv.status : 0xFFFFu);
}

int zh_tx_ble(uint8_t advCh, const uint8_t* pdu, uint8_t n) {
  if (advCh < 37 || advCh > 39 || n < 8) return ZR_ST_BAD_ARG;
  if (openMode(M_BLE, 0)) return ZR_ST_RADIO;
  stopRx();
  uint32_t st = advertise(advCh, pdu, n);
  if (st) { fail(ZR_STEP_START_TX, st); return ZR_ST_RADIO; }
  return 0;
}

/* ---- 802.15.4 ---------------------------------------------------------------------------------------------------- */
static rfc_CMD_IEEE_RX_t g_ieeeRx;
static rfc_ieeeRxOutput_t g_ieeeOut;
static rfc_CMD_IEEE_TX_t g_ieeeTx;
static uint8_t g_txBuf[ZR_MAX_GFSK_LEN > ZR_MAX_ZB_FRAME ? ZR_MAX_GFSK_LEN : ZR_MAX_ZB_FRAME];

int zh_rx_154(uint8_t ch, bool badFcs) {
  if (ch < ZR_ZB_CH_MIN || ch > ZR_ZB_CH_MAX) return ZR_ST_BAD_ARG;
  if (openMode(M_154, 0)) return ZR_ST_RADIO;
  stopRx();
  memset(&g_ieeeRx, 0, sizeof g_ieeeRx);
  g_ieeeRx.commandNo = CMD_IEEE_RX;
  g_ieeeRx.startTrigger.triggerType = TRIG_NOW;
  g_ieeeRx.condition.rule = COND_NEVER;
  g_ieeeRx.channel = ch;
  g_ieeeRx.rxConfig.bAutoFlushCrc = badFcs ? 0 : 1;
  g_ieeeRx.rxConfig.bAutoFlushIgn = 0;
  g_ieeeRx.rxConfig.bIncludePhyHdr = 0;
  g_ieeeRx.rxConfig.bIncludeCrc = 0;
  g_ieeeRx.rxConfig.bAppendRssi = 1;
  g_ieeeRx.rxConfig.bAppendCorrCrc = 1;
  g_ieeeRx.rxConfig.bAppendSrcInd = 0;
  g_ieeeRx.rxConfig.bAppendTimestamp = 1;
  g_ieeeRx.pRxQ = &g_q;
  g_ieeeRx.pOutput = &g_ieeeOut;
  g_ieeeRx.frameFiltOpt.frameFiltEn = 0;                  /* promiscuous: every frame of every PAN */
  g_ieeeRx.frameFiltOpt.autoAckEn = 0;                    /* nothing acknowledged */
  g_ieeeRx.frameFiltOpt.maxFrameVersion = 3;
  g_ieeeRx.frameTypes.bAcceptFt0Beacon = g_ieeeRx.frameTypes.bAcceptFt1Data = g_ieeeRx.frameTypes.bAcceptFt2Ack = 1;
  g_ieeeRx.frameTypes.bAcceptFt3MacCmd = g_ieeeRx.frameTypes.bAcceptFt4Reserved = 1;
  g_ieeeRx.frameTypes.bAcceptFt5Reserved = g_ieeeRx.frameTypes.bAcceptFt6Reserved = 1;
  g_ieeeRx.frameTypes.bAcceptFt7Reserved = 1;
  g_ieeeRx.ccaOpt.ccaCorrOp = 1;
  g_ieeeRx.ccaOpt.ccaSyncOp = 1;
  g_ieeeRx.ccaRssiThr = (int8_t)0x64;
  g_ieeeRx.endTrigger.triggerType = TRIG_NEVER;
  g_rxCh = ch;
  return postRx((RF_Op*)&g_ieeeRx);
}

int zh_tx_154(uint8_t ch, const uint8_t* mpdu, uint8_t n) {
  if (ch < ZR_ZB_CH_MIN || ch > ZR_ZB_CH_MAX || !n || n > ZR_MAX_ZB_FRAME) return ZR_ST_BAD_ARG;
  if (openMode(M_154, 0)) return ZR_ST_RADIO;
  stopRx();
  if (fs((uint16_t)(2405u + 5u * (ch - 11u)))) return ZR_ST_RADIO;
  memcpy(g_txBuf, mpdu, n);
  memset(&g_ieeeTx, 0, sizeof g_ieeeTx);
  g_ieeeTx.commandNo = CMD_IEEE_TX;
  g_ieeeTx.startTrigger.triggerType = TRIG_NOW;
  g_ieeeTx.condition.rule = COND_NEVER;
  g_ieeeTx.txOpt.bIncludePhyHdr = 0;                     /* the core sends the PHR */
  g_ieeeTx.txOpt.bIncludeCrc = 0;                        /* ... and appends the FCS */
  g_ieeeTx.payloadLen = n;
  g_ieeeTx.pPayload = g_txBuf;
  (void)RF_runCmd(g_rf, (RF_Op*)&g_ieeeTx, RF_PriorityNormal, NULL, 0);
  if (g_ieeeTx.status != IEEE_DONE_OK) { fail(ZR_STEP_START_TX, g_ieeeTx.status); return ZR_ST_RADIO; }
  return 0;
}

/* ---- GFSK ------------------------------------------------------------------------------------------------------- */
static rfc_CMD_PROP_RX_t g_propRx;
static rfc_propRxOutput_t g_propOut;
static rfc_CMD_PROP_TX_t g_propTx;

static uint8_t rev8(uint8_t b) {
  b = (uint8_t)((b & 0xF0) >> 4 | (b & 0x0F) << 4);
  b = (uint8_t)((b & 0xCC) >> 2 | (b & 0x33) << 2);
  return (uint8_t)((b & 0xAA) >> 1 | (b & 0x55) << 1);
}

int zh_gfsk_cfg(const zr_gfsk_cfg_t* c, uint8_t* phy, uint32_t* dev) {
  uint8_t p = phyOf(c->rate);
  if (p == 0xFF || c->syncBits < 8 || c->syncBits > 32 || !c->len || c->len > ZR_MAX_GFSK_LEN) return ZR_ST_UNSUPPORTED;
  uint32_t lo = kPhys[p].bps / 8u, hi = kPhys[p].bps < 2000000u ? kPhys[p].bps / 2u : 1000000u;
  uint32_t d = c->deviation < lo ? lo : c->deviation > hi ? hi : c->deviation;
  d = d <= 511750u ? (d + 125u) / 250u * 250u : (d + 500u) / 1000u * 1000u;
  g_cfg = *c;
  g_haveCfg = true;
  g_dev = d;
  if (g_mode == M_GFSK) g_loadedPhy = 0xFF;   /* opened again with the new setup */
  *phy = p;
  *dev = d;
  return openMode(M_GFSK, p);
}

int zh_rx_gfsk(uint8_t ch) {
  if (!g_haveCfg) return ZR_ST_BUSY;
  if (ch > ZR_CH_MAX) return ZR_ST_BAD_ARG;
  if (openMode(M_GFSK, phyOf(g_cfg.rate))) return ZR_ST_RADIO;
  stopRx();
  if (fs((uint16_t)(2400u + ch))) return ZR_ST_RADIO;
  memset(&g_propRx, 0, sizeof g_propRx);
  g_propRx.commandNo = CMD_PROP_RX;
  g_propRx.startTrigger.triggerType = TRIG_NOW;
  g_propRx.condition.rule = COND_NEVER;
  g_propRx.pktConf.bFsOff = 0;
  g_propRx.pktConf.bRepeatOk = 1;
  g_propRx.pktConf.bRepeatNok = 1;
  g_propRx.pktConf.bUseCrc = 0;                         /* raw: no CRC of ours */
  g_propRx.pktConf.bVarLen = 0;                         /* fixed length */
  g_propRx.pktConf.bChkAddress = 0;
  g_propRx.rxConf.bAutoFlushIgnored = 1;
  g_propRx.rxConf.bAutoFlushCrcErr = 0;
  g_propRx.rxConf.bIncludeHdr = 0;
  g_propRx.rxConf.bIncludeCrc = 0;
  g_propRx.rxConf.bAppendRssi = 1;
  g_propRx.syncWord = g_cfg.sync;
  g_propRx.maxPktLen = g_cfg.len;
  g_propRx.endTrigger.triggerType = TRIG_NEVER;
  g_propRx.pQueue = &g_q;
  g_propRx.pOutput = (uint8_t*)&g_propOut;
  g_rxCh = ch;
  return postRx((RF_Op*)&g_propRx);
}

int zh_tx_gfsk(uint8_t ch, const uint8_t* p, uint8_t n) {
  if (!g_haveCfg || !n || n > ZR_MAX_GFSK_LEN) return ZR_ST_BUSY;
  if (ch > ZR_CH_MAX) return ZR_ST_BAD_ARG;
  if (openMode(M_GFSK, phyOf(g_cfg.rate))) return ZR_ST_RADIO;
  stopRx();
  if (fs((uint16_t)(2400u + ch))) return ZR_ST_RADIO;
  for (uint8_t i = 0; i < n; i++) g_txBuf[i] = (g_cfg.flags & ZR_GFSK_LSB_FIRST) ? rev8(p[i]) : p[i];
  memset(&g_propTx, 0, sizeof g_propTx);
  g_propTx.commandNo = CMD_PROP_TX;
  g_propTx.startTrigger.triggerType = TRIG_NOW;
  g_propTx.condition.rule = COND_NEVER;
  g_propTx.pktConf.bFsOff = 0;
  g_propTx.pktConf.bUseCrc = 0;
  g_propTx.pktConf.bVarLen = 0;
  g_propTx.pktLen = n;
  g_propTx.syncWord = g_cfg.sync;
  g_propTx.pPkt = g_txBuf;
  (void)RF_runCmd(g_rf, (RF_Op*)&g_propTx, RF_PriorityNormal, NULL, 0);
  if (g_propTx.status != PROP_DONE_OK) { fail(ZR_STEP_START_TX, g_propTx.status); return ZR_ST_RADIO; }
  return 0;
}

/* ---- energy, power, the self-test ------------------------------------------------------------------------------ */
/* RSSI on 2400 + ch MHz: a generic BLE receive (1M, about 1 MHz wide) on the custom frequency, nothing stored */
static int rssiOn(uint8_t ch) {
  if (openMode(M_BLE, 0)) return ZR_ST_RADIO;
  stopRx();
  g_rxCh = ch;
  if (bleRx((uint8_t)(CH_CUSTOM + ch), ZR_PHY_1M, false, NULL)) return ZR_ST_RADIO;
  /* the receiver warms up and the AGC has its first RSSI, up to 1 ms */
  for (uint32_t w0 = cyc(), wl = perMs(); cyc() - w0 < wl && RF_getRssi(g_rf) == RF_GET_RSSI_ERROR_VAL;) {}
  return 0;
}

void zh_energy(uint8_t ch, uint16_t us, int8_t busyDbm, int8_t* avg, int8_t* peak, uint8_t* busyPct) {
  *avg = *peak = -127;
  *busyPct = 0;
  if (ch > ZR_CH_MAX || rssiOn(ch)) return;
  int32_t sum = 0, n = 0, mx = -128, busy = 0;
  uint32_t t0 = cyc(), lim = (uint32_t)us * (zr_cpu_hz() / 1000000u);
  while (cyc() - t0 < lim) {
    int8_t r = RF_getRssi(g_rf);
    if (r == RF_GET_RSSI_ERROR_VAL) continue;
    g_rssiValid++;
    sum += r;
    n++;
    if (r > mx) mx = r;
    if (busyDbm && r >= busyDbm) busy++;
  }
  stopRx();
  if (n) {
    *avg = clampRssi(sum / n);
    *peak = clampRssi(mx);
    if (busyDbm) *busyPct = (uint8_t)((busy * 100 + n / 2) / n);
  }
}

int zh_power(int16_t ddbm, uint8_t antenna, int16_t* actual) {
  if (antenna > 1) return ZR_ST_BAD_ARG;
  if (antenna) return ZR_ST_UNSUPPORTED;   /* one 2.4 GHz RF path */
  if (ddbm < -300 || ddbm > 200) return ZR_ST_BAD_ARG;
  if (!g_rf) return ZR_ST_RADIO;
  stopRx();
  g_power = ddbm;
  applyPower();
  *actual = g_txActual;
  return 0;
}

int zh_selftest(uint8_t ch, uint16_t ms, const uint8_t* pdu, uint8_t n, zr_selftest_t* o) {
  uint32_t ev0 = g_events, pk0 = g_rxPackets;
  o->rfPath = 0;
  int32_t sum = 0, mn = 127, mx = -128;
  if (ch > ZR_CH_MAX || rssiOn(ch)) {
    o->rxStatus = 0xFF;
    o->rxStep = g_err ? g_err : ZR_STEP_START_RX;
  } else {
    o->rxStatus = 0;
    o->radioState = (uint8_t)g_bleRx.status;
    uint32_t t0 = cyc(), lim = (uint32_t)ms * perMs();
    while (cyc() - t0 < lim) {
      zh_feed();   /* up to 1.5 s on purpose */
      int8_t r = RF_getRssi(g_rf);
      if (r == RF_GET_RSSI_ERROR_VAL) {
        if (o->invalid < 0xFFFF) o->invalid++;
      } else {
        if (o->valid < 0xFFFF) o->valid++;
        g_rssiValid++;
        sum += r;
        if (r < mn) mn = r;
        if (r > mx) mx = r;
      }
      zh_delay_us(200);
    }
    stopRx();
  }
  o->rssiMin = o->valid ? (int8_t)mn : -128;
  o->rssiMax = o->valid ? (int8_t)mx : -128;
  o->rssiAvg = o->valid ? (int8_t)(sum / (int32_t)o->valid) : -128;
  /* one advertisement on 37 */
  if (openMode(M_BLE, 0) || n < 8) {
    o->txStatus = 0xFF;
    o->txStep = g_err ? g_err : ZR_STEP_START_TX;
  } else {
    uint32_t t0 = cyc();
    uint32_t st = advertise(37, pdu, n);
    o->txStatus = st8(st >> 8);
    o->txDone = st ? 2 : 1;
    o->txMs = (uint16_t)((cyc() - t0) / perMs());
    if (st) fail(ZR_STEP_START_TX, st);
  }
  o->railEvents = g_events - ev0;
  o->rxPackets = g_rxPackets - pk0;
  return 0;
}

/* ---- the rest ------------------------------------------------------------------------------------------------- */
void zr_radio_init(void) {
  g_rf = NULL;
  g_mode = M_NONE;
  g_err = 0;
  g_pqHead = g_pqTail = 0;
  queueInit();
  /* the first PHY: BLE (the gateway's first use is a scan), the PA with it */
  (void)openMode(M_BLE, 0);
}

void zr_radio_info(zr_hwinfo_t* o) {
  o->radioErr = g_err;
  o->railInit = g_err;
  o->calStatus = 0;
  o->paStatus = g_paSt;
  o->powerStatus = g_powSt;
  o->antStatus = 0;
  o->rfPath = 0;
  o->rxStatus = g_rxSt;
  o->radioState = g_rxOn && g_rxOp ? (uint8_t)g_rxOp->status : 0;
  o->rxStarts = g_rxStarts;
  o->rxPackets = g_rxPackets;
  o->rxCrc = g_rxCrc;
  o->rxLost = g_pqLost;
  o->rssiValid = g_rssiValid;
  o->railEvents = g_events;
  o->lastError = g_lastError;
  o->txActual = g_txActual;
  o->zbFcsBad = g_zbFcsBad;
  o->auxScheduled = 0;
  o->auxMissed = 0;
  o->blePhy = g_mode == M_BLE && g_rxOn ? g_blePhy : 0;
}

void zr_radio_drain(void) {
  while (g_pqTail != g_pqHead) {
    pkt_t* p = &g_pq[g_pqTail];
    if (p->mode == M_BLE) {
      zr_on_ble(p->ch, p->phy ? p->phy : ZR_PHY_1M, 0, p->rssi, p->d, p->n);
    } else if (p->mode == M_154) {
      zr_on_154(p->ch, p->rssi, p->lqi, p->ok, p->time, p->d, p->n);
    } else {
      uint8_t d[ZR_MAX_GFSK_LEN];
      uint8_t k = p->n > ZR_MAX_GFSK_LEN ? ZR_MAX_GFSK_LEN : p->n;
      for (uint8_t i = 0; i < k; i++) d[i] = (g_cfg.flags & ZR_GFSK_LSB_FIRST) ? rev8(p->d[i]) : p->d[i];
      zr_on_gfsk(p->ch, p->rssi, d, k);
    }
    g_pqTail = (uint8_t)((g_pqTail + 1) % PKTQ);
  }
  /* a receive that ended by itself: posted again (the same command) at once when it ended normally, after 100 ms when
   * in an error (status 0x0800 bit: 0x08xx, 0x18xx, 0x28xx, 0x38xx; its status kept for INFO) */
  if (g_rxDied && g_rxOn && g_rxOp && !g_stopping) {
    g_rxOn = false;
    g_rxDied = false;
    g_retryOp = g_rxOp;
    g_retryAt = zh_ms() + ((g_rxOp->status & 0x0800u) ? 100u : 0u);
    fail(ZR_STEP_START_RX, g_rxOp->status);
    g_rxSt = st8(g_rxOp->status >> 8);
  }
  if (g_retryOp && !g_rxOn && (int32_t)(zh_ms() - g_retryAt) >= 0) {
    RF_Op* op = g_retryOp;
    g_retryOp = NULL;
    (void)postRx(op);
  }
}
