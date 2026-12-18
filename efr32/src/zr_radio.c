/* ZIGMon radio - the radio on RAIL (zr_radio.h).
 *
 * (1.1.0) A third kind: the IEEE 802.15.4 PHY (RAIL_IEEE802154_Config2p4GHzRadio + RAIL_IEEE802154_Init, promiscuous,
 * no auto-ack) for the Zigbee band's frames and the range test; out of it with RAIL_IEEE802154_Deinit. In BLE mode the
 * PHY may also be the coded one (long range) or, for an AuxPtr followed from the interrupt, 2M.
 * Two kinds of PHY share the radio:
 *   - BLE: RAIL's BLE mode with the library's BLE 1 Mbps Viterbi PHY (the only 1 Mbps BLE PHY of Series 2: the legacy
 *     non-Viterbi RAIL_BLE_ConfigPhy1Mbps is not there on the xG26 and refuses). In BLE mode the channel numbers are
 *     RAIL's BLE channel configuration's, 0..39 at 2402 + 2n MHz (advertising 37, 38, 39 = 0, 12, 39);
 *   - ours (radio/rail_config.c): generic mode, 2400 + n MHz for n 0..83, for GFSK and the energy scan.
 * Every switch goes through bleMode() / gfskMode(), in the order the RAIL documentation asks for:
 *   to BLE:  RAIL_Idle, RAIL_BLE_Init, RAIL_BLE_ConfigPhy1MbpsViterbi, RAIL_SetStateTiming (no RX search timeout,
 *            as the SDK's rail_util_protocol: BLE's default one would end every RX after a while), the pending
 *            calibrations, the PA (RAIL_ConfigTxPower, RAIL_SetTxPowerDbm); then per channel
 *            RAIL_BLE_ConfigChannelRadioParams(CRC init 0x555555, access address 0x8E89BED6, the logical channel for
 *            the whitening) and RAIL_StartRx / RAIL_StartTx on the physical channel;
 *   to ours: RAIL_Idle, RAIL_BLE_Deinit (when BLE was on), RAIL_ConfigChannels, every channel 0..83 checked, the
 *            timing, RX options, sync word and length, the pending calibrations, the PA.
 * A step that fails leaves nothing half-loaded: BLE is de-initialised again and the mode is "none", so the next use
 * loads its PHY from the start. (1.0.1 kept "our PHY loaded" after RAIL_BLE_Init had replaced it with BLE's and
 * RAIL_BLE_ConfigPhy1Mbps had refused: the energy scan then ran on BLE's channels - 0..39, every other one
 * refused with RAIL_STATUS_INVALID_PARAMETER (33) - and BLE never received.) */
#include "zr_radio.h"

#include <stdbool.h>
#include <string.h>

#include "rail.h"
#include "rail_ble.h"
#include "rail_ieee802154.h"
#include "rail_config.h"
#include "pa_conversions_efr32.h"

#include "zr_ext.h"
#include "zr_proto.h"

#define BLE_CRC_INIT 0x555555u
#define BLE_ACCESS_ADDRESS 0x8E89BED6u

enum { M_NONE = 0, M_BLE, M_GFSK, M_154 };
static RAIL_Handle_t g_rail;
static uint8_t g_mode = M_NONE, g_loadedPhy = 0xFF, g_err;
static bool g_bleOn;                 /* RAIL is in BLE mode (RAIL_BLE_Init done, no RAIL_BLE_Deinit since) */
static bool g_154On;                 /* (1.1.0) RAIL_IEEE802154_Init done, no RAIL_IEEE802154_Deinit since */
static uint8_t g_blePhy;             /* (1.1.0) the BLE PHY loaded: ZR_PHY_1M / 2M / CODED, 0 none */
static bool g_extFollow;             /* (1.1.0) AuxPtrs are followed */
static volatile uint8_t g_hop;       /* the hop the receive now is for: 0 a primary channel, 1.. an AuxPtr's */
static volatile uint8_t g_auxCh, g_auxPhy;
static volatile bool g_following, g_resume;
static uint8_t g_primCh, g_primPhy;  /* the primary channel and PHY to go back to */
static volatile uint32_t g_auxScheduled, g_auxMissed, g_zbFcsBad;
static zr_gfsk_cfg_t g_cfg;
static bool g_haveCfg;
static uint8_t g_rxCh;               /* the channel listened on (BLE: 37..39) */
static uint8_t g_txFifo[512] __attribute__((aligned(4)));
static volatile bool g_txDone, g_txFail;
static int16_t g_power = 100;
static uint8_t g_calSt, g_paSt = 0xFF, g_powSt = 0xFF, g_antSt = 0xFF, g_rfPath, g_rxSt = 0xFF;
static volatile uint32_t g_rxStarts, g_rxPackets, g_rxCrc, g_railEvents, g_rssiValid;
static uint32_t g_lastError;
static int16_t g_txActual = ZR_TX_UNSET;

/* a RAIL status in a byte: 0xFF stays "no PHY" (SELFTEST) */
static uint8_t st8(RAIL_Status_t st) { return (uint8_t)(st > 0xFE ? 0xFE : st); }
static void railErr(uint8_t step, RAIL_Status_t st) {
  if (st != RAIL_STATUS_NO_ERROR) g_lastError = (uint32_t)step << 24 | ((uint32_t)st & 0xFFFFFFu);
}
/* a PHY loaded: a set-up failure of an earlier switch is over (RAIL_Init's and RAIL_ConfigCal's stay) */
static void setupOk(void) {
  if (g_err != ZR_STEP_RAIL_INIT && g_err != ZR_STEP_CONFIG_CAL) g_err = 0;
}

static uint32_t cyc(void) { return zr_cycles(); }
static uint32_t perMs(void) { return zr_cpu_hz() / 1000u; }

/* the power the radio took: ZR_TX_UNSET when it has no valid one */
static int16_t txNow(void) {
  RAIL_TxPower_t p = g_rail ? RAIL_GetTxPowerDbm(g_rail) : RAIL_TX_POWER_MIN;
  return p == RAIL_TX_POWER_MIN || p < -400 || p > 300 ? (int16_t)ZR_TX_UNSET : (int16_t)p;
}
static void setPower(int16_t ddbm) {
  RAIL_Status_t st = RAIL_SetTxPowerDbm(g_rail, ddbm);
  g_powSt = st8(st);
  railErr(ZR_STEP_SET_TX_POWER, st);
  g_txActual = txNow();
}

/* received packets, from RAIL's callback to the main loop */
#define PKTQ 16
typedef struct {
  uint8_t mode, ch, n, phy, hop, lqi;
  bool ok;
  int8_t rssi;
  uint32_t time;
  uint8_t d[2 + 255];   /* (1.1.0) a BLE PDU of up to 255 bytes of payload, an 802.15.4 PHR + MPDU */
} pkt_t;
static pkt_t g_pq[PKTQ];
static volatile uint8_t g_pqHead, g_pqTail;
static volatile uint32_t g_pqLost;

/* our PHYs (radio/zigmon.radioconf): their rate and deviation, in channelConfigs[] order */
static const struct { uint8_t rate; uint32_t dev; } kPhys[] = {
    {ZR_RATE_1M, 250000}, {ZR_RATE_1M, 200000}, {ZR_RATE_2M, 400000}, {ZR_RATE_250K, 160000}};

static uint8_t rev8(uint8_t b) {
  b = (uint8_t)((b & 0xF0) >> 4 | (b & 0x0F) << 4);
  b = (uint8_t)((b & 0xCC) >> 2 | (b & 0x33) << 2);
  return (uint8_t)((b & 0xAA) >> 1 | (b & 0x55) << 1);
}

static RAIL_Status_t blePhyLoad(uint8_t phy);
static int txWait(void);
static void follow(const zr_ext_t* x, RAIL_RxPacketHandle_t ph, uint16_t bytes);

static void railEvents(RAIL_Handle_t h, RAIL_Events_t ev) {
  g_railEvents++;
  if (ev & RAIL_EVENT_RX_PACKET_RECEIVED) {
    RAIL_RxPacketInfo_t info;
    RAIL_RxPacketHandle_t ph = RAIL_GetRxPacketInfo(h, RAIL_RX_PACKET_HANDLE_NEWEST, &info);
    if (ph != RAIL_RX_PACKET_HANDLE_INVALID) {
      if (info.packetStatus == RAIL_RX_PACKET_READY_SUCCESS) g_rxPackets++;
      else if (info.packetStatus == RAIL_RX_PACKET_READY_CRC_ERROR) { g_rxCrc++; if (g_mode == M_154) g_zbFcsBad++; }
    }
    if (ph != RAIL_RX_PACKET_HANDLE_INVALID && (info.packetStatus == RAIL_RX_PACKET_READY_SUCCESS ||
                                                info.packetStatus == RAIL_RX_PACKET_READY_CRC_ERROR)) {
      uint8_t next = (uint8_t)((g_pqHead + 1) % PKTQ);
      if (next == g_pqTail) {
        g_pqLost++;
      } else {
        pkt_t* p = &g_pq[g_pqHead];
        uint16_t n = info.packetBytes > sizeof p->d ? (uint16_t)sizeof p->d : info.packetBytes;
        uint16_t total = info.packetBytes;
        if (info.firstPortionBytes >= n) info.firstPortionBytes = n;
        info.packetBytes = n;
        RAIL_CopyRxPacket(p->d, &info);
        RAIL_RxPacketDetails_t det;
        memset(&det, 0, sizeof det);
        int8_t rssi = -127;
        if (RAIL_GetRxPacketDetailsAlt(h, ph, &det) == RAIL_STATUS_NO_ERROR) {
          rssi = det.rssi;
        } else {
          /* no details: the channel's RSSI now, so the RSSI filter does not drop it as -127 */
          int16_t r = RAIL_GetRssi(h, false);
          if (r != RAIL_RSSI_INVALID) rssi = (int8_t)(r / 4);
        }
        bool ok = info.packetStatus == RAIL_RX_PACKET_READY_SUCCESS;
        p->mode = g_mode;
        p->ch = g_hop ? g_auxCh : g_rxCh;
        p->phy = g_hop ? g_auxPhy : g_blePhy;
        p->hop = g_hop;
        p->n = (uint8_t)(n > 255 ? 255 : n);
        p->rssi = rssi;
        p->lqi = det.lqi;
        p->ok = ok;
        p->time = det.timeReceived.packetTime;
        /* BLE: only good CRCs (the BLE PHY checks them); GFSK has no CRC of its own here; 802.15.4 both (the app
         * decides) */
        if (g_mode == M_GFSK || g_mode == M_154 || ok) g_pqHead = next;
        /* (1.1.0) an extended advertisement's AuxPtr: received where and when it points, from here (in time) */
        if (g_mode == M_BLE && ok) {
          zr_ext_t x;
          bool ext = g_extFollow && n >= 3 && (p->d[0] & 0x0F) == ZR_PDU_ADV_EXT && zr_ext_parse(p->d, (uint8_t)p->n, &x);
          if (ext && x.hasAux && g_hop < ZR_EXT_HOPS) {
            follow(&x, ph, total);
          } else if (g_hop) {
            g_following = false;
            g_resume = true;   /* the chain ended: the main loop goes back to the primary channel */
          }
        }
      }
    }
  }
  if (ev & RAIL_EVENT_RX_SCHEDULED_RX_END) {
    if (g_following) g_auxMissed++;   /* nothing came in its window */
    g_following = false;
    g_resume = true;
  }
  if (ev & RAIL_EVENT_TX_PACKET_SENT) g_txDone = true;
  if (ev & (RAIL_EVENT_TX_ABORTED | RAIL_EVENT_TX_BLOCKED | RAIL_EVENT_TX_UNDERFLOW)) { g_txFail = true; g_txDone = true; }
  if (ev & RAIL_EVENT_CAL_NEEDED) (void)RAIL_Calibrate(h, NULL, RAIL_CAL_ALL_PENDING);
}

static RAIL_Config_t g_railCfg = {.eventsCallback = &railEvents};

/* the 2.4 GHz RF path (RAIL_ConfigAntenna's default path): what an SLC project's rail_util_rf_path does with its
 * default (path 0); 1 for the other RF2G4 port */
static RAIL_Status_t rfPath(uint8_t path) {
  RAIL_AntennaConfig_t ac;
  memset(&ac, 0, sizeof ac);
  ac.defaultPath = path;
  RAIL_Status_t st = RAIL_ConfigAntenna(g_rail, &ac);
  g_antSt = st8(st);
  railErr(ZR_STEP_CONFIG_ANTENNA, st);
  if (st == RAIL_STATUS_NO_ERROR) g_rfPath = path;
  return st;
}

/* The PA for the PHY loaded, as an SLC project's channel-config-change callback does
 * (sl_rail_util_pa_on_channel_config_change): the 2.4 GHz PA of sl_rail_util_pa_config.h (the 20 dBm one of the
 * B420), the highest one there is when that one is refused. After RAIL_Init and after every PHY change. */
static void paConfig(void) {
  RAIL_TxPowerConfig_t pc = *sl_rail_util_pa_get_tx_power_config_2p4ghz();
  RAIL_Status_t st = RAIL_ConfigTxPower(g_rail, &pc);
  if (st != RAIL_STATUS_NO_ERROR) {
    pc.mode = RAIL_TX_POWER_MODE_2P4GIG_HIGHEST;
    st = RAIL_ConfigTxPower(g_rail, &pc);
  }
  g_paSt = st8(st);
  railErr(ZR_STEP_CONFIG_TX_POWER, st);
}

/* RX stays in RX after a packet (and after an error), TX goes back to idle */
static void transitions(void) {
  RAIL_StateTransitions_t rx = {RAIL_RF_STATE_RX, RAIL_RF_STATE_RX};
  RAIL_StateTransitions_t tx = {RAIL_RF_STATE_IDLE, RAIL_RF_STATE_IDLE};
  RAIL_SetRxTransitions(g_rail, &rx);
  RAIL_SetTxTransitions(g_rail, &tx);
}

/* after a PHY change: its pending calibrations (IR), the state transitions (a protocol's init may set its own), the
 * PA and the power again */
static void afterPhy(void) {
  (void)RAIL_Calibrate(g_rail, NULL, RAIL_CAL_ALL_PENDING);
  transitions();
  paConfig();
  setPower(g_power);
}

/* the transition times of RAIL's defaults, and no RX search timeout: a receive runs until we stop it */
static RAIL_Status_t timing(void) {
  RAIL_StateTiming_t t;
  memset(&t, 0, sizeof t);
  t.idleToRx = 100;
  t.txToRx = 150;
  t.idleToTx = 100;
  t.rxToTx = 150;
  t.rxSearchTimeout = 0;
  t.txToRxSearchTimeout = 0;
  RAIL_Status_t st = RAIL_SetStateTiming(g_rail, &t);
  railErr(ZR_STEP_STATE_TIMING, st);
  return st;
}

static void idle(void) {
  if (g_rail) RAIL_Idle(g_rail, RAIL_IDLE_ABORT, true);
}

static void bleOff(void) {
  g_blePhy = 0;
  if (!g_bleOn) return;
  RAIL_Status_t st = RAIL_BLE_Deinit(g_rail);
  railErr(ZR_STEP_BLE_DEINIT, st);
  g_bleOn = false;
}

/* (1.1.0) out of 802.15.4 mode (its address filter, auto-ack, timings), when it was on */
static void off154(void) {
  if (!g_154On) return;
  RAIL_Status_t st = RAIL_IEEE802154_Deinit(g_rail);
  railErr(ZR_STEP_154_DEINIT, st);
  g_154On = false;
}

/* a follow under way ends (another mode, a stop): counted as missed */
static void followOff(void) {
  if (g_following) g_auxMissed++;
  g_following = false;
  g_resume = false;
  g_hop = 0;
}

static int bleMode(void) {
  if (!g_rail) return ZR_ST_RADIO;
  if (g_mode == M_BLE) return 0;
  idle();
  off154();
  g_mode = M_NONE;     /* whatever was loaded is about to go */
  g_loadedPhy = 0xFF;
  RAIL_ConfigRxOptions(g_rail, RAIL_RX_OPTIONS_ALL, RAIL_RX_OPTIONS_DEFAULT);
  uint8_t step = ZR_STEP_BLE_INIT;
  RAIL_Status_t st = RAIL_BLE_Init(g_rail);
  if (st == RAIL_STATUS_NO_ERROR) {
    g_bleOn = true;
    step = ZR_STEP_BLE_PHY;
    st = RAIL_BLE_ConfigPhy1MbpsViterbi(g_rail);
    if (st == RAIL_STATUS_NO_ERROR) g_blePhy = ZR_PHY_1M;
  }
  if (st == RAIL_STATUS_NO_ERROR) {
    step = ZR_STEP_STATE_TIMING;
    st = timing();
  }
  if (st != RAIL_STATUS_NO_ERROR) {
    railErr(step, st);
    g_err = step;
    bleOff();            /* nothing half-loaded: the next user loads its PHY from the start */
    return ZR_ST_RADIO;
  }
  g_mode = M_BLE;
  setupOk();
  afterPhy();
  return 0;
}

static uint8_t pickPhy(uint8_t rate, uint32_t dev) {
  uint8_t best = 0xFF;
  uint32_t bestD = 0xFFFFFFFFu;
  for (uint8_t i = 0; i < sizeof kPhys / sizeof kPhys[0]; i++) {
    if (kPhys[i].rate != rate) continue;
    uint32_t d = kPhys[i].dev > dev ? kPhys[i].dev - dev : dev - kPhys[i].dev;
    if (d < bestD) { bestD = d; best = i; }
  }
  return best;
}

static uint32_t revBits(uint32_t v, uint8_t n) {
  uint32_t r = 0;
  for (uint8_t i = 0; i < n; i++) r |= ((v >> i) & 1u) << (n - 1 - i);
  return r;
}

/* the generic-mode PHY `phy`, with the sync word and length of g_cfg (or the defaults) */
static int gfskMode(uint8_t phy) {
  if (!g_rail || phy >= sizeof kPhys / sizeof kPhys[0]) return ZR_ST_RADIO;
  if (g_mode == M_GFSK && g_loadedPhy == phy) return 0;
  idle();
  followOff();
  bleOff();
  off154();
  g_mode = M_NONE;
  g_loadedPhy = 0xFF;
  /* RAIL_ConfigChannels answers the first channel of the configuration (0 for ours); a failure is a channel of
   * ours RAIL does not take after it - both ends checked, so a configuration that is not ours shows */
  (void)RAIL_ConfigChannels(g_rail, channelConfigs[phy], NULL);
  RAIL_Status_t vs = RAIL_IsValidChannel(g_rail, 0);
  if (vs == RAIL_STATUS_NO_ERROR) vs = RAIL_IsValidChannel(g_rail, ZR_CH_MAX);
  if (vs != RAIL_STATUS_NO_ERROR) {
    railErr(ZR_STEP_CONFIG_CHANNELS, vs);
    g_err = ZR_STEP_CONFIG_CHANNELS;
    return ZR_ST_RADIO;
  }
  if (timing() != RAIL_STATUS_NO_ERROR) { g_err = ZR_STEP_STATE_TIMING; return ZR_ST_RADIO; }
  RAIL_ConfigRxOptions(g_rail, RAIL_RX_OPTIONS_ALL, RAIL_RX_OPTION_IGNORE_CRC_ERRORS);
  if (g_haveCfg) {
    /* RAIL sends the sync word least significant bit first: ours has its first bit on top */
    RAIL_SyncWordConfig_t sw = {.syncWordBits = g_cfg.syncBits,
                                .syncWord1 = revBits(g_cfg.sync, g_cfg.syncBits),
                                .syncWord2 = revBits(g_cfg.sync, g_cfg.syncBits)};
    RAIL_Status_t st = RAIL_ConfigSyncWords(g_rail, &sw);
    if (st != RAIL_STATUS_NO_ERROR) {
      railErr(ZR_STEP_SYNC_WORDS, st);
      g_err = ZR_STEP_SYNC_WORDS;
      return ZR_ST_RADIO;
    }
    RAIL_SetFixedLength(g_rail, g_cfg.len);
    if (g_cfg.preambleBits) RAIL_SetTxAltPreambleLength(g_rail, g_cfg.preambleBits);
  }
  g_mode = M_GFSK;
  g_loadedPhy = phy;
  setupOk();
  afterPhy();
  return 0;
}

static RAIL_Status_t startRx(uint16_t ch) {
  g_rxStarts++;
  RAIL_Status_t st = RAIL_StartRx(g_rail, ch, NULL);
  g_rxSt = st8(st);
  railErr(ZR_STEP_START_RX, st);
  return st;
}

/* RAIL's BLE channel numbers are physical: 2402 + 2n MHz (37 -> 0, 38 -> 12, 39 -> 39) */
static uint16_t blePhys(uint8_t advCh) { return advCh == 37 ? 0 : advCh == 38 ? 12 : 39; }

/* BLE on an advertising channel, idle, ready for RX or TX */
static RAIL_Status_t bleChannel(uint8_t advCh) {
  idle();
  RAIL_Status_t st = RAIL_BLE_ConfigChannelRadioParams(g_rail, BLE_CRC_INIT, BLE_ACCESS_ADDRESS, advCh, false);
  railErr(ZR_STEP_BLE_PARAMS, st);
  return st;
}

/* (1.1.0) a BLE PHY in BLE mode (the radio idle): 1M (Viterbi), 2M (Viterbi) or coded (125 kbps with dynamic
 * switching: S8 and S2 both received). The pending calibrations and the PA follow in afterPhy() (not from the
 * interrupt: a receive needs neither at once). */
static RAIL_Status_t blePhyLoad(uint8_t phy) {
  if (g_blePhy == phy) return RAIL_STATUS_NO_ERROR;
  RAIL_Status_t st = phy == ZR_PHY_CODED ? RAIL_BLE_ConfigPhyCoded(g_rail, RAIL_BLE_Coding_125kbps_DSA)
                     : phy == ZR_PHY_2M  ? RAIL_BLE_ConfigPhy2MbpsViterbi(g_rail)
                                         : RAIL_BLE_ConfigPhy1MbpsViterbi(g_rail);
  railErr(ZR_STEP_BLE_CODED, st);
  g_blePhy = st == RAIL_STATUS_NO_ERROR ? phy : 0;
  return st;
}

/* (1.1.0) an AuxPtr followed, from the interrupt that received its PDU: the secondary channel's radio parameters, its
 * PHY, and a scheduled receive around the time it points to (Core Vol 6 Part B 4.4.2.2: the auxiliary packet starts
 * within [offset, offset + unit] of this one's start, plus the clocks' drift, here 500 ppm on both sides). */
static void follow(const zr_ext_t* x, RAIL_RxPacketHandle_t ph, uint16_t bytes) {
  RAIL_RxPacketDetails_t det;
  memset(&det, 0, sizeof det);
  if (RAIL_GetRxPacketDetailsAlt(g_rail, ph, &det) != RAIL_STATUS_NO_ERROR) { g_auxMissed++; return; }
  det.timeReceived.totalPacketBytes = bytes;
  if (RAIL_GetRxTimePreambleStartAlt(g_rail, &det) != RAIL_STATUS_NO_ERROR) { g_auxMissed++; return; }
  uint32_t widen = x->auxOffsetUs / 1000u + 32u;   /* 1000 ppm of the offset, and the radio's own settling */
  RAIL_Time_t start = det.timeReceived.packetTime + x->auxOffsetUs - widen;
  uint8_t phys = zr_ble_data_phys(x->auxCh);
  RAIL_Idle(g_rail, RAIL_IDLE, true);
  g_hop = (uint8_t)(g_hop + 1);
  g_auxCh = x->auxCh;
  g_auxPhy = x->auxPhy;
  if (blePhyLoad(x->auxPhy) != RAIL_STATUS_NO_ERROR ||
      RAIL_BLE_ConfigChannelRadioParams(g_rail, BLE_CRC_INIT, BLE_ACCESS_ADDRESS, x->auxCh, false) != RAIL_STATUS_NO_ERROR) {
    g_auxMissed++;
    g_following = false;
    g_resume = true;
    return;
  }
  RAIL_ScheduleRxConfig_t c;
  memset(&c, 0, sizeof c);
  c.start = start;
  c.startMode = RAIL_TIME_ABSOLUTE;
  c.end = start + 2u * widen + x->auxUnitUs + 64u;   /* a packet begun by then is received whole */
  c.endMode = RAIL_TIME_ABSOLUTE;
  c.rxTransitionEndSchedule = 0;
  c.hardWindowEnd = 0;
  RAIL_Status_t st = RAIL_ScheduleRx(g_rail, phys, &c, NULL);
  railErr(ZR_STEP_SCHEDULE_RX, st);
  if (st != RAIL_STATUS_NO_ERROR) {   /* its time has passed already, or the channel was refused */
    g_auxMissed++;
    g_following = false;
    g_resume = true;
    return;
  }
  g_auxScheduled++;
  g_following = true;
}

/* (1.1.0) 802.15.4 on 2.4 GHz: the IEEE PHY, promiscuous (every frame of every PAN), no auto-ack, every frame kind */
static int mode154(void) {
  if (!g_rail) return ZR_ST_RADIO;
  if (g_mode == M_154) return 0;
  idle();
  followOff();
  bleOff();
  g_mode = M_NONE;
  g_loadedPhy = 0xFF;
  RAIL_Status_t st = RAIL_IEEE802154_Config2p4GHzRadio(g_rail);
  if (st == RAIL_STATUS_NO_ERROR) {
    RAIL_IEEE802154_Config_t c;
    memset(&c, 0, sizeof c);
    c.addresses = NULL;
    c.ackConfig.enable = false;
    /* (1.1.3) with auto-ack off RAIL_IEEE802154_Init applies all four transitions: left at 0 (RAIL_RF_STATE_INACTIVE)
     * it fails with RAIL_STATUS_INVALID_PARAMETER - the ones transitions() sets: back to RX after a receive, IDLE after
     * a send */
    c.ackConfig.ackTimeout = 672;
    c.ackConfig.rxTransitions.success = RAIL_RF_STATE_RX;
    c.ackConfig.rxTransitions.error = RAIL_RF_STATE_RX;
    c.ackConfig.txTransitions.success = RAIL_RF_STATE_IDLE;
    c.ackConfig.txTransitions.error = RAIL_RF_STATE_IDLE;
    c.timings.idleToRx = 100;
    c.timings.idleToTx = 100;
    c.timings.rxToTx = 192;
    c.timings.txToRx = 192;
    c.framesMask = RAIL_IEEE802154_ACCEPT_STANDARD_FRAMES | RAIL_IEEE802154_ACCEPT_ACK_FRAMES |
                   RAIL_IEEE802154_ACCEPT_MULTIPURPOSE_FRAMES;
    c.promiscuousMode = true;
    c.isPanCoordinator = false;
    if (!g_154On) st = RAIL_IEEE802154_Init(g_rail, &c);
    if (st == RAIL_STATUS_NO_ERROR) g_154On = true;
  }
  if (st != RAIL_STATUS_NO_ERROR) {
    railErr(ZR_STEP_154_INIT, st);
    g_err = ZR_STEP_154_INIT;
    off154();
    return ZR_ST_RADIO;
  }
  RAIL_ConfigRxOptions(g_rail, RAIL_RX_OPTIONS_ALL, RAIL_RX_OPTIONS_DEFAULT);
  g_mode = M_154;
  setupOk();
  afterPhy();
  transitions();
  return 0;
}

/* RX began: the receiver warms up and the AGC has its first RSSI, up to 1 ms */
static void rssiWait(void) {
  for (uint32_t w0 = cyc(), wl = perMs(); cyc() - w0 < wl && RAIL_GetRssi(g_rail, false) == RAIL_RSSI_INVALID;) {}
}

void zh_idle(void) { idle(); }

int zh_rx_ble(uint8_t advCh, uint8_t phy) {
  if (advCh < 37 || advCh > 39 || (phy != ZR_PHY_1M && phy != ZR_PHY_CODED)) return ZR_ST_BAD_ARG;
  if (g_mode == M_BLE && g_following) {   /* an AuxPtr is being followed: back to this one when it is done */
    g_primCh = advCh;
    g_primPhy = phy;
    return 0;
  }
  int st = bleMode();
  if (st) return st;
  idle();
  g_hop = 0;
  g_resume = false;
  g_primCh = advCh;
  g_primPhy = phy;
  if (g_blePhy != phy) {
    if (blePhyLoad(phy) != RAIL_STATUS_NO_ERROR) return ZR_ST_RADIO;
    afterPhy();
  }
  if (bleChannel(advCh) != RAIL_STATUS_NO_ERROR) return ZR_ST_RADIO;
  g_rxCh = advCh;
  return startRx(blePhys(advCh)) == RAIL_STATUS_NO_ERROR ? 0 : ZR_ST_RADIO;
}

void zh_ble_ext(bool follow) { g_extFollow = follow; }

int zh_rx_154(uint8_t ch, bool badFcs) {
  if (ch < ZR_ZB_CH_MIN || ch > ZR_ZB_CH_MAX) return ZR_ST_BAD_ARG;
  int st = mode154();
  if (st) return st;
  idle();
  RAIL_ConfigRxOptions(g_rail, RAIL_RX_OPTION_IGNORE_CRC_ERRORS, badFcs ? RAIL_RX_OPTION_IGNORE_CRC_ERRORS : 0);
  g_rxCh = ch;
  return startRx(ch) == RAIL_STATUS_NO_ERROR ? 0 : ZR_ST_RADIO;
}

int zh_tx_154(uint8_t ch, const uint8_t* mpdu, uint8_t n) {
  if (ch < ZR_ZB_CH_MIN || ch > ZR_ZB_CH_MAX || !n || n > ZR_MAX_ZB_FRAME) return ZR_ST_BAD_ARG;
  int st = mode154();
  if (st) return st;
  idle();
  uint8_t phr = (uint8_t)(n + 2);   /* the PHR counts the FCS the radio appends */
  RAIL_WriteTxFifo(g_rail, &phr, 1, true);
  RAIL_WriteTxFifo(g_rail, mpdu, n, false);
  g_txDone = g_txFail = false;
  RAIL_Status_t ts = RAIL_StartTx(g_rail, ch, RAIL_TX_OPTIONS_DEFAULT, NULL);
  railErr(ZR_STEP_START_TX, ts);
  return ts == RAIL_STATUS_NO_ERROR ? txWait() : ZR_ST_RADIO;
}

int zh_gfsk_cfg(const zr_gfsk_cfg_t* c, uint8_t* phy, uint32_t* dev) {
  uint8_t p = pickPhy(c->rate, c->deviation);
  if (p == 0xFF) return ZR_ST_UNSUPPORTED;
  g_cfg = *c;
  g_haveCfg = true;
  if (g_mode == M_GFSK) { g_mode = M_NONE; g_loadedPhy = 0xFF; }   /* re-apply the sync word and length */
  int st = gfskMode(p);
  *phy = p;
  *dev = kPhys[p].dev;
  return st;
}

int zh_rx_gfsk(uint8_t ch) {
  if (!g_haveCfg) return ZR_ST_BUSY;
  int st = gfskMode(pickPhy(g_cfg.rate, g_cfg.deviation));
  if (st) return st;
  idle();
  g_rxCh = ch;
  return startRx(ch) == RAIL_STATUS_NO_ERROR ? 0 : ZR_ST_RADIO;
}

static int txWait(void) {
  uint32_t t0 = cyc(), lim = 10u * perMs();
  while (!g_txDone && cyc() - t0 < lim) {}
  return g_txDone && !g_txFail ? 0 : ZR_ST_RADIO;
}

int zh_tx_ble(uint8_t advCh, const uint8_t* pdu, uint8_t n) {
  if (advCh < 37 || advCh > 39) return ZR_ST_BAD_ARG;
  int st = bleMode();
  if (st) return st;
  idle();
  followOff();
  if (g_blePhy != ZR_PHY_1M) {   /* (1.1.0) legacy advertising is 1M */
    if (blePhyLoad(ZR_PHY_1M) != RAIL_STATUS_NO_ERROR) return ZR_ST_RADIO;
    afterPhy();
  }
  if (bleChannel(advCh) != RAIL_STATUS_NO_ERROR) return ZR_ST_RADIO;
  RAIL_WriteTxFifo(g_rail, pdu, n, true);
  g_txDone = g_txFail = false;
  RAIL_Status_t ts = RAIL_StartTx(g_rail, blePhys(advCh), RAIL_TX_OPTIONS_DEFAULT, NULL);
  railErr(ZR_STEP_START_TX, ts);
  if (ts != RAIL_STATUS_NO_ERROR) return ZR_ST_RADIO;
  return txWait();
}

int zh_tx_gfsk(uint8_t ch, const uint8_t* p, uint8_t n) {
  if (!g_haveCfg || n > 64) return ZR_ST_BUSY;
  int st = gfskMode(pickPhy(g_cfg.rate, g_cfg.deviation));
  if (st) return st;
  idle();
  uint8_t d[64];
  for (uint8_t i = 0; i < n; i++) d[i] = (g_cfg.flags & ZR_GFSK_LSB_FIRST) ? rev8(p[i]) : p[i];
  RAIL_SetFixedLength(g_rail, n);
  RAIL_WriteTxFifo(g_rail, d, n, true);
  g_txDone = g_txFail = false;
  RAIL_TxOptions_t opt = RAIL_TX_OPTION_REMOVE_CRC | (g_cfg.preambleBits ? RAIL_TX_OPTION_ALT_PREAMBLE_LEN : 0);
  RAIL_Status_t ts = RAIL_StartTx(g_rail, ch, opt, NULL);
  railErr(ZR_STEP_START_TX, ts);
  st = ts == RAIL_STATUS_NO_ERROR ? txWait() : ZR_ST_RADIO;
  RAIL_SetFixedLength(g_rail, g_cfg.len);
  return st;
}

void zh_energy(uint8_t ch, uint16_t us, int8_t busyDbm, int8_t* avg, int8_t* peak, uint8_t* busyPct) {
  *avg = *peak = -127;
  *busyPct = 0;
  if (ch > ZR_CH_MAX) return;
  uint8_t phy = g_haveCfg ? pickPhy(g_cfg.rate, g_cfg.deviation) : 0;
  if (g_haveCfg && g_cfg.rate != ZR_RATE_1M) phy = 0;   /* the 1 Mbps PHY: about 1.5 MHz wide */
  if (gfskMode(phy)) return;
  idle();
  if (startRx(ch) != RAIL_STATUS_NO_ERROR) return;
  rssiWait();
  int32_t sum = 0, n = 0, mx = -128 * 4, busy = 0, thr = (int32_t)busyDbm * 4;
  uint32_t t0 = cyc(), lim = (uint32_t)us * (zr_cpu_hz() / 1000000u);
  while (cyc() - t0 < lim) {
    int16_t r = RAIL_GetRssi(g_rail, false);   /* quarter dBm */
    if (r == RAIL_RSSI_INVALID) continue;
    g_rssiValid++;
    sum += r;
    n++;
    if (r > mx) mx = r;
    if (busyDbm && r >= thr) busy++;
  }
  idle();
  if (n) {
    int32_t a = sum / n / 4, p = mx / 4;
    *avg = (int8_t)(a < -127 ? -127 : a > 20 ? 20 : a);
    *peak = (int8_t)(p < -127 ? -127 : p > 20 ? 20 : p);
    if (busyDbm) *busyPct = (uint8_t)((busy * 100 + n / 2) / n);
  }
}

int zh_power(int16_t ddbm, uint8_t antenna, int16_t* actual) {
  if (antenna > 1) return ZR_ST_BAD_ARG;   /* the RF path: 0 or 1 */
  if (ddbm < -300 || ddbm > 200) return ZR_ST_BAD_ARG;
  if (!g_rail) return ZR_ST_RADIO;
  idle();
  if (antenna != g_rfPath && rfPath(antenna) != RAIL_STATUS_NO_ERROR) return ZR_ST_RADIO;
  g_power = ddbm;
  setPower(ddbm);
  *actual = g_txActual;
  return 0;
}

int zh_selftest(uint8_t ch, uint16_t ms, const uint8_t* pdu, uint8_t n, zr_selftest_t* o) {
  if (!g_rail) return ZR_ST_RADIO;
  uint32_t ev0 = g_railEvents, pk0 = g_rxPackets;
  o->rfPath = g_rfPath;
  int32_t sum = 0, mn = 127 * 4, mx = -128 * 4;
  if (gfskMode(0)) {   /* the 1 Mbps PHY, as the energy scan */
    o->rxStatus = 0xFF;
    o->rxStep = g_err ? g_err : ZR_STEP_CONFIG_CHANNELS;
  } else {
    idle();
    RAIL_Status_t st = ch <= ZR_CH_MAX ? startRx(ch) : RAIL_STATUS_INVALID_PARAMETER;
    o->rxStatus = st8(st);
    if (st != RAIL_STATUS_NO_ERROR) {
      o->rxStep = ZR_STEP_START_RX;
    } else {
      rssiWait();
      o->radioState = (uint8_t)RAIL_GetRadioState(g_rail);
      uint32_t t0 = cyc(), lim = (uint32_t)ms * perMs();
      while (cyc() - t0 < lim) {
        zh_feed();   /* (1.1.1) up to 1.5 s on purpose */
        int16_t r = RAIL_GetRssi(g_rail, false);
        if (r == RAIL_RSSI_INVALID) {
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
    }
    idle();
  }
  o->rssiMin = o->valid ? (int8_t)(mn / 4) : -128;
  o->rssiMax = o->valid ? (int8_t)(mx / 4) : -128;
  o->rssiAvg = o->valid ? (int8_t)(sum / (int32_t)o->valid / 4) : -128;
  /* one advertisement on 37, and its TX done event */
  followOff();
  if (bleMode() || (g_blePhy != ZR_PHY_1M && blePhyLoad(ZR_PHY_1M) != RAIL_STATUS_NO_ERROR)) {
    o->txStatus = 0xFF;
    o->txStep = g_err ? g_err : g_blePhy != ZR_PHY_1M ? ZR_STEP_BLE_CODED : ZR_STEP_BLE_INIT;
  } else {
    afterPhy();
    RAIL_Status_t ps = bleChannel(37);
    if (ps != RAIL_STATUS_NO_ERROR) {
      o->txStatus = st8(ps);
      o->txStep = ZR_STEP_BLE_PARAMS;
    } else {
      RAIL_WriteTxFifo(g_rail, pdu, n, true);
      g_txDone = g_txFail = false;
      uint32_t t0 = cyc();
      RAIL_Status_t ts = RAIL_StartTx(g_rail, blePhys(37), RAIL_TX_OPTIONS_DEFAULT, NULL);
      o->txStatus = st8(ts);
      railErr(ZR_STEP_START_TX, ts);
      if (ts == RAIL_STATUS_NO_ERROR) {
        uint32_t lim = 20u * perMs();
        while (!g_txDone && cyc() - t0 < lim) {}
        o->txDone = g_txDone ? (g_txFail ? 2 : 1) : 0;
        o->txMs = (uint16_t)((cyc() - t0) / perMs());
      } else {
        o->txStep = ZR_STEP_START_TX;
      }
    }
  }
  o->railEvents = g_railEvents - ev0;
  o->rxPackets = g_rxPackets - pk0;
  return 0;
}

void zr_radio_init(void) {
  g_rail = NULL;
  g_mode = M_NONE;
  g_loadedPhy = 0xFF;
  g_err = 0;
  g_bleOn = g_haveCfg = false;
  g_154On = g_extFollow = g_following = g_resume = false;
  g_blePhy = 0;
  g_hop = 0;
  g_auxScheduled = g_auxMissed = g_zbFcsBad = 0;
  g_lastError = 0;
  g_rxStarts = g_rxPackets = g_rxCrc = g_railEvents = g_rssiValid = g_pqLost = 0;
  g_pqHead = g_pqTail = 0;
  /* the PA's power curves first (an SLC project's sl_rail_util_pa_init): without them no power converts and
   * RAIL_GetTxPowerDbm says RAIL_TX_POWER_MIN */
  sl_rail_util_pa_init();
  g_rail = RAIL_Init(&g_railCfg, NULL);
  if (!g_rail) { g_err = ZR_STEP_RAIL_INIT; railErr(ZR_STEP_RAIL_INIT, RAIL_STATUS_INVALID_STATE); return; }
  RAIL_Status_t st = RAIL_ConfigCal(g_rail, RAIL_CAL_ALL);
  g_calSt = st8(st);
  railErr(ZR_STEP_CONFIG_CAL, st);
  if (st != RAIL_STATUS_NO_ERROR) g_err = ZR_STEP_CONFIG_CAL;
  st = RAIL_ConfigEvents(g_rail, RAIL_EVENTS_ALL,
                         RAIL_EVENT_RX_PACKET_RECEIVED | RAIL_EVENT_TX_PACKET_SENT | RAIL_EVENT_TX_ABORTED |
                             RAIL_EVENT_TX_BLOCKED | RAIL_EVENT_TX_UNDERFLOW | RAIL_EVENT_CAL_NEEDED |
                             RAIL_EVENT_RX_SCHEDULED_RX_END);
  railErr(ZR_STEP_CONFIG_EVENTS, st);
  if (st != RAIL_STATUS_NO_ERROR && !g_err) g_err = ZR_STEP_CONFIG_EVENTS;
  rfPath(0);
  RAIL_SetTxFifo(g_rail, g_txFifo, 0, sizeof g_txFifo);
  transitions();
  /* (1.0.2) a PHY from the start (ours, PHY 0), and the PA for it */
  if (gfskMode(0)) {
    paConfig();
    setPower(g_power);
  }
}

void zr_radio_info(zr_hwinfo_t* o) {
  o->radioErr = g_err;
  o->railInit = g_err;
  o->calStatus = g_calSt;
  o->paStatus = g_paSt;
  o->powerStatus = g_powSt;
  o->antStatus = g_antSt;
  o->rfPath = g_rfPath;
  o->rxStatus = g_rxSt;
  o->radioState = g_rail ? (uint8_t)RAIL_GetRadioState(g_rail) : 0;
  o->rxStarts = g_rxStarts;
  o->rxPackets = g_rxPackets;
  o->rxCrc = g_rxCrc;
  o->rxLost = g_pqLost;
  o->rssiValid = g_rssiValid;
  o->railEvents = g_railEvents;
  o->lastError = g_lastError;
  o->txActual = g_txActual;
  o->zbFcsBad = g_zbFcsBad;
  o->auxScheduled = g_auxScheduled;
  o->auxMissed = g_auxMissed;
  o->blePhy = g_mode == M_BLE ? g_blePhy : 0;
}

void zr_radio_drain(void) {
  while (g_pqTail != g_pqHead) {
    pkt_t* p = &g_pq[g_pqTail];
    if (p->mode == M_BLE) {
      zr_on_ble(p->ch, p->phy ? p->phy : ZR_PHY_1M, p->hop, p->rssi, p->d, p->n);
    } else if (p->mode == M_154) {
      /* the PHR first (the MPDU's length with its FCS), then the MPDU; the FCS is not stored */
      uint8_t k = p->n ? (uint8_t)(p->n - 1) : 0;
      if (p->n && p->d[0] >= 2 && (uint8_t)(p->d[0] - 2) < k) k = (uint8_t)(p->d[0] - 2);
      if (p->n) zr_on_154(p->ch, p->rssi, p->lqi, p->ok, p->time, p->d + 1, k);
    } else {
      uint8_t d[64];
      uint8_t k = p->n > 64 ? 64 : p->n;
      for (uint8_t i = 0; i < k; i++) d[i] = (g_cfg.flags & ZR_GFSK_LSB_FIRST) ? rev8(p->d[i]) : p->d[i];
      zr_on_gfsk(p->ch, p->rssi, d, k);
    }
    g_pqTail = (uint8_t)((g_pqTail + 1) % PKTQ);
  }
  /* (1.1.0) a followed chain ended (or its window passed): back to the primary channel */
  if (g_resume && g_mode == M_BLE) {
    g_resume = false;
    g_hop = 0;
    (void)zh_rx_ble(g_primCh ? g_primCh : 37, g_primPhy ? g_primPhy : ZR_PHY_1M);
  }
}

uint8_t zr_radio_mode(void) { return g_mode; }
uint8_t zr_radio_phy(void) { return g_loadedPhy; }
