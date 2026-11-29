/* ZIGMon radio - zr_hal.h on the EFR32MG26: clocks, the UART pins found by discovery, USART0
 * with interrupt-driven rings, and RAIL (the BLE 1M PHY of the RAIL library in BLE mode for the
 * advertising channels; our own GFSK PHYs, radio/rail_config.c, in generic mode for the rest).
 *
 * Uncertain on the real board (efr32/README.md "What is not verified"): the UART pins (found at
 * boot, see zr_pins.h), the 39 MHz crystal and its CTUNE (the MFG_CTUNE token in the user data
 * page when SMLIGHT wrote one, else 140), the PA (the 20 dBm PA mode, 3.3 V supply). */
#include <stdbool.h>
#include <string.h>

#include "em_chip.h"
#include "em_cmu.h"
#include "em_device.h"
#include "em_emu.h"
#include "em_gpio.h"
#include "em_usart.h"
#include "rail.h"
#include "rail_ble.h"
#include "rail_config.h"
#include "pa_conversions_efr32.h"

#include "zr_app.h"
#include "zr_pins.h"
#include "zr_proto.h"

#define CTUNE_TOKEN (*(volatile const uint16_t*)0x0FE00100UL)   /* MFG_CTUNE in the user data page */
#define CTUNE_DEFAULT 140

/* ---- time ------------------------------------------------------------------------------------------ */
/* (1.0.1) Milliseconds from the cycle counter, not an interrupt: whatever a bootloader leaves masked, time goes on.
 * zh_ms is called from the main loop only, far more often than the counter wraps (110 s at 39 MHz). */
static uint32_t g_cpuHz;
static uint32_t g_lastCyc;
static uint64_t g_cycTotal;
uint32_t zh_ms(void) {
  uint32_t c = DWT->CYCCNT;
  g_cycTotal += (uint32_t)(c - g_lastCyc);
  g_lastCyc = c;
  uint32_t perMs = g_cpuHz ? g_cpuHz / 1000u : 39000u;
  return (uint32_t)(g_cycTotal / perMs);
}

static void cycInit(void) {
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}
static inline uint32_t cyc(void) { return DWT->CYCCNT; }
void zh_delay_us(uint32_t us) {
  uint32_t t0 = cyc(), n = us * (g_cpuHz / 1000000u);
  while (cyc() - t0 < n) {}
}

/* ---- pins ---------------------------------------------------------------------------------------------- */
static uint8_t g_pins[4] = {ZR_PIN_NONE, ZR_PIN_NONE, ZR_PIN_NONE, ZR_PIN_NONE};   /* rx, tx, rts, cts */
static bool g_flow;

static bool candidate(unsigned port, unsigned pin) {
  static const uint32_t masks[4] = {_GPIO_PORT_A_PIN_MASK, _GPIO_PORT_B_PIN_MASK, _GPIO_PORT_C_PIN_MASK, _GPIO_PORT_D_PIN_MASK};
  if (port > 3 || !(masks[port] & (1u << pin))) return false;
  if (port == 0 && (pin == 1 || pin == 2)) return false;   /* SWCLK / SWDIO: left to the debugger */
  return true;
}

/* All candidate pins inputs; count edges for a window; classify. Until it works (the ESP32 drives
 * the patterns right after it releases RESET, and again whenever it does not hear us). */
static void discoverPins(void) {
  uint8_t ids[64];
  int n = 0;
  for (unsigned port = 0; port < 4; port++)
    for (unsigned pin = 0; pin < 16; pin++)
      if (candidate(port, pin) && n < 64) {
        GPIO_PinModeSet((GPIO_Port_TypeDef)port, pin, gpioModeInput, 0);
        ids[n++] = (uint8_t)(port << 4 | pin);
      }
  for (;;) {
    uint16_t counts[64];
    memset(counts, 0, sizeof counts);
    uint32_t prev[4];
    for (int p = 0; p < 4; p++) prev[p] = GPIO->P[p].DIN;
    uint32_t t0 = cyc(), win = ZR_DISC_WINDOW_MS * (g_cpuHz / 1000u);
    while (cyc() - t0 < win) {
      for (int p = 0; p < 4; p++) {
        uint32_t v = GPIO->P[p].DIN, d = v ^ prev[p];
        if (!d) continue;
        prev[p] = v;
        for (int i = 0; i < n; i++)
          if ((ids[i] >> 4) == p && (d & (1u << (ids[i] & 15))) && counts[i] < 0xFFFF) counts[i]++;
      }
    }
    uint8_t roles[ZR_ROLES];
    if (zr_pins_classify(ids, counts, n, ZR_DISC_WINDOW_MS, roles)) {
      g_pins[0] = roles[ZR_ROLE_RX];
      g_pins[1] = roles[ZR_ROLE_TX];
      g_pins[2] = roles[ZR_ROLE_RTS];
      g_pins[3] = roles[ZR_ROLE_CTS];
      break;
    }
  }
  /* wait for the patterns to stop: the RX line quiet (an idle UART line) for 5 ms */
  unsigned rp = g_pins[0] >> 4, rb = g_pins[0] & 15;
  uint32_t quietFrom = cyc(), last = GPIO->P[rp].DIN & (1u << rb);
  while (cyc() - quietFrom < 5u * (g_cpuHz / 1000u)) {
    uint32_t v = GPIO->P[rp].DIN & (1u << rb);
    if (v != last) { last = v; quietFrom = cyc(); }
  }
}

/* ---- the UART: USART0 on the pins found, interrupt-driven rings ----------------------------------------- */
#define RXQ 1024u
#define TXQ 4096u
static volatile uint8_t g_rxq[RXQ];
static volatile uint16_t g_rxHead, g_rxTail;
static volatile uint8_t g_txq[TXQ];
static volatile uint16_t g_txHead, g_txTail;

void USART0_RX_IRQHandler(void) {
  while (USART0->STATUS & USART_STATUS_RXDATAV) {
    uint8_t b = (uint8_t)USART0->RXDATA;
    uint16_t h = (uint16_t)((g_rxHead + 1) % RXQ);
    if (h != g_rxTail) { g_rxq[g_rxHead] = b; g_rxHead = h; }
  }
}

void USART0_TX_IRQHandler(void) {
  while ((USART0->STATUS & USART_STATUS_TXBL) && g_txTail != g_txHead) {
    USART0->TXDATA = g_txq[g_txTail];
    g_txTail = (uint16_t)((g_txTail + 1) % TXQ);
  }
  if (g_txTail == g_txHead) USART_IntDisable(USART0, USART_IEN_TXBL);
}

bool zh_uart_send(const uint8_t* p, size_t n) {
  uint16_t used = (uint16_t)((g_txHead + TXQ - g_txTail) % TXQ);
  if (n >= TXQ - 1u - used) return false;
  for (size_t i = 0; i < n; i++) {
    g_txq[g_txHead] = p[i];
    g_txHead = (uint16_t)((g_txHead + 1) % TXQ);
  }
  USART_IntEnable(USART0, USART_IEN_TXBL);
  return true;
}

static int uartGet(void) {
  if (g_rxTail == g_rxHead) return -1;
  uint8_t b = g_rxq[g_rxTail];
  g_rxTail = (uint16_t)((g_rxTail + 1) % RXQ);
  return b;
}

static void routePin(volatile uint32_t* reg, uint8_t id) {
  *reg = ((uint32_t)(id >> 4) << _GPIO_USART_TXROUTE_PORT_SHIFT) | ((uint32_t)(id & 15) << _GPIO_USART_TXROUTE_PIN_SHIFT);
}

void zh_set_flow(bool on) {
  bool can = g_pins[2] != ZR_PIN_NONE && g_pins[3] != ZR_PIN_NONE;
  g_flow = on && can;
  uint32_t en = GPIO_USART_ROUTEEN_TXPEN | GPIO_USART_ROUTEEN_RXPEN;
  if (g_flow) {
    GPIO_PinModeSet((GPIO_Port_TypeDef)(g_pins[2] >> 4), g_pins[2] & 15, gpioModePushPull, 0);   /* RTS low: send */
    GPIO_PinModeSet((GPIO_Port_TypeDef)(g_pins[3] >> 4), g_pins[3] & 15, gpioModeInputPull, 0);
    routePin(&GPIO->USARTROUTE[0].RTSROUTE, g_pins[2]);
    routePin(&GPIO->USARTROUTE[0].CTSROUTE, g_pins[3]);
    en |= GPIO_USART_ROUTEEN_RTSPEN;
    USART0->CTRLX |= USART_CTRLX_CTSEN;
  } else {
    USART0->CTRLX &= ~USART_CTRLX_CTSEN;
    if (g_pins[2] != ZR_PIN_NONE) GPIO_PinModeSet((GPIO_Port_TypeDef)(g_pins[2] >> 4), g_pins[2] & 15, gpioModeInput, 0);
  }
  GPIO->USARTROUTE[0].ROUTEEN = en;
}

static void uartInit(void) {
  CMU_ClockEnable(cmuClock_USART0, true);
  USART_InitAsync_TypeDef init = USART_INITASYNC_DEFAULT;
  init.baudrate = ZR_BAUD;
  USART_InitAsync(USART0, &init);
  GPIO_PinModeSet((GPIO_Port_TypeDef)(g_pins[1] >> 4), g_pins[1] & 15, gpioModePushPull, 1);
  GPIO_PinModeSet((GPIO_Port_TypeDef)(g_pins[0] >> 4), g_pins[0] & 15, gpioModeInputPull, 1);
  routePin(&GPIO->USARTROUTE[0].TXROUTE, g_pins[1]);
  routePin(&GPIO->USARTROUTE[0].RXROUTE, g_pins[0]);
  zh_set_flow(false);
  USART_IntClear(USART0, _USART_IF_MASK);
  USART_IntEnable(USART0, USART_IEN_RXDATAV);
  NVIC_ClearPendingIRQ(USART0_RX_IRQn);
  NVIC_ClearPendingIRQ(USART0_TX_IRQn);
  NVIC_EnableIRQ(USART0_RX_IRQn);
  NVIC_EnableIRQ(USART0_TX_IRQn);
}

/* ---- RAIL ----------------------------------------------------------------------------------------------- */
enum { M_NONE = 0, M_BLE, M_GFSK };
static RAIL_Handle_t g_rail;
static uint8_t g_mode = M_NONE, g_loadedPhy = 0xFF, g_err;
static zr_gfsk_cfg_t g_cfg;
static bool g_haveCfg;
static uint8_t g_rxCh;               /* the channel listened on (BLE: 37..39) */
static uint8_t g_txFifo[512] __attribute__((aligned(4)));
static volatile bool g_txDone, g_txFail;
static int16_t g_power = 100;
/* (1.0.1) what INFO reports of the radio (zr_hwinfo_t) */
static uint8_t g_calSt, g_paSt = 0xFF, g_powSt = 0xFF, g_antSt = 0xFF, g_rfPath, g_rxSt = 0xFF;
static uint8_t g_bootBasepri, g_bootPrimask;
static volatile uint32_t g_rxStarts, g_rxPackets, g_rxCrc, g_railEvents, g_rssiValid;
static uint32_t g_lastError;
static int16_t g_txActual = ZR_TX_UNSET;
static void railErr(uint8_t step, RAIL_Status_t st) {
  if (st != RAIL_STATUS_NO_ERROR) g_lastError = (uint32_t)step << 24 | (uint32_t)st;
}
/* the power the radio took: ZR_TX_UNSET when it has no valid one */
static int16_t txNow(void) {
  RAIL_TxPower_t p = g_rail ? RAIL_GetTxPowerDbm(g_rail) : RAIL_TX_POWER_MIN;
  return p == RAIL_TX_POWER_MIN || p < -400 || p > 300 ? (int16_t)ZR_TX_UNSET : (int16_t)p;
}
static void setPower(int16_t ddbm) {
  RAIL_Status_t st = RAIL_SetTxPowerDbm(g_rail, ddbm);
  g_powSt = (uint8_t)st;
  railErr(6, st);
  g_txActual = txNow();
}

/* received packets, from RAIL's callback to the main loop */
#define PKTQ 16
typedef struct {
  uint8_t mode, ch, n;
  int8_t rssi;
  uint8_t d[64];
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

static void railEvents(RAIL_Handle_t h, RAIL_Events_t ev) {
  g_railEvents++;
  if (ev & RAIL_EVENT_RX_PACKET_RECEIVED) {
    RAIL_RxPacketInfo_t info;
    RAIL_RxPacketHandle_t ph = RAIL_GetRxPacketInfo(h, RAIL_RX_PACKET_HANDLE_NEWEST, &info);
    if (ph != RAIL_RX_PACKET_HANDLE_INVALID) {
      if (info.packetStatus == RAIL_RX_PACKET_READY_SUCCESS) g_rxPackets++;
      else if (info.packetStatus == RAIL_RX_PACKET_READY_CRC_ERROR) g_rxCrc++;
    }
    if (ph != RAIL_RX_PACKET_HANDLE_INVALID && (info.packetStatus == RAIL_RX_PACKET_READY_SUCCESS ||
                                                info.packetStatus == RAIL_RX_PACKET_READY_CRC_ERROR)) {
      uint8_t next = (uint8_t)((g_pqHead + 1) % PKTQ);
      if (next == g_pqTail) {
        g_pqLost++;
      } else {
        pkt_t* p = &g_pq[g_pqHead];
        uint16_t n = info.packetBytes > sizeof p->d ? (uint16_t)sizeof p->d : info.packetBytes;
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
        p->mode = g_mode;
        p->ch = g_rxCh;
        p->n = (uint8_t)n;
        p->rssi = rssi;
        /* BLE: only good CRCs (the BLE PHY checks them); GFSK has no CRC of its own here */
        if (g_mode == M_GFSK || info.packetStatus == RAIL_RX_PACKET_READY_SUCCESS) g_pqHead = next;
      }
    }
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
  g_antSt = (uint8_t)st;
  railErr(7, st);
  if (st == RAIL_STATUS_NO_ERROR) g_rfPath = path;
  return st;
}

/* The PA for the PHY loaded, as an SLC project's channel-config-change callback does
 * (sl_rail_util_pa_on_channel_config_change): the 2.4 GHz PA of sl_rail_util_pa_config.h (the 20 dBm one of the
 * B420), the highest one there is when that one is refused. Called after RAIL_Init and after every PHY change. */
static void paConfig(void) {
  RAIL_TxPowerConfig_t pc = *sl_rail_util_pa_get_tx_power_config_2p4ghz();
  RAIL_Status_t st = RAIL_ConfigTxPower(g_rail, &pc);
  if (st != RAIL_STATUS_NO_ERROR) {
    pc.mode = RAIL_TX_POWER_MODE_2P4GIG_HIGHEST;
    st = RAIL_ConfigTxPower(g_rail, &pc);
  }
  g_paSt = (uint8_t)st;
  railErr(3, st);
}

static void railInit(void) {
  /* (1.0.1) the PA's power curves first (an SLC project's sl_rail_util_pa_init): without them no power converts
   * and RAIL_GetTxPowerDbm says RAIL_TX_POWER_MIN (the -3276.8 dBm seen on the board) */
  sl_rail_util_pa_init();
  g_rail = RAIL_Init(&g_railCfg, NULL);
  if (!g_rail) { g_err = 1; return; }
  RAIL_Status_t st = RAIL_ConfigCal(g_rail, RAIL_CAL_ALL);
  g_calSt = (uint8_t)st;
  railErr(1, st);
  if (st != RAIL_STATUS_NO_ERROR) g_err = 2;
  railErr(2, RAIL_ConfigEvents(g_rail, RAIL_EVENTS_ALL,
                               RAIL_EVENT_RX_PACKET_RECEIVED | RAIL_EVENT_TX_PACKET_SENT | RAIL_EVENT_TX_ABORTED |
                                   RAIL_EVENT_TX_BLOCKED | RAIL_EVENT_TX_UNDERFLOW | RAIL_EVENT_CAL_NEEDED));
  rfPath(0);
  RAIL_SetTxFifo(g_rail, g_txFifo, 0, sizeof g_txFifo);
  RAIL_StateTransitions_t rx = {RAIL_RF_STATE_RX, RAIL_RF_STATE_RX};
  RAIL_StateTransitions_t tx = {RAIL_RF_STATE_IDLE, RAIL_RF_STATE_IDLE};
  RAIL_SetRxTransitions(g_rail, &rx);
  RAIL_SetTxTransitions(g_rail, &tx);
  paConfig();
  setPower(g_power);
}

static void idle(void) {
  if (g_rail) RAIL_Idle(g_rail, RAIL_IDLE_ABORT, true);
}

static int bleMode(void) {
  if (!g_rail || g_err == 1) return ZR_ST_RADIO;
  if (g_mode == M_BLE) return 0;
  idle();
  RAIL_ConfigRxOptions(g_rail, RAIL_RX_OPTIONS_ALL, RAIL_RX_OPTIONS_DEFAULT);
  RAIL_SetFixedLength(g_rail, RAIL_SETFIXEDLENGTH_INVALID);
  if (RAIL_BLE_Init(g_rail) != RAIL_STATUS_NO_ERROR || RAIL_BLE_ConfigPhy1Mbps(g_rail) != RAIL_STATUS_NO_ERROR) {
    g_err = 4;
    return ZR_ST_RADIO;
  }
  g_mode = M_BLE;
  g_loadedPhy = 0xFF;
  (void)RAIL_Calibrate(g_rail, NULL, RAIL_CAL_ALL_PENDING);   /* a new PHY: its pending calibrations (IR) */
  paConfig();
  setPower(g_power);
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
  if (!g_rail || g_err == 1) return ZR_ST_RADIO;
  if (g_mode == M_GFSK && g_loadedPhy == phy) return 0;
  idle();
  if (g_mode == M_BLE) RAIL_BLE_Deinit(g_rail);
  g_mode = M_NONE;   /* BLE is gone: bleMode() sets it up again, whatever happens here */
  g_loadedPhy = 0xFF;
  /* (1.0.1) RAIL_ConfigChannels answers the first channel of the configuration - 0 for ours (2400 + n MHz, n from
   * 0), which 1.0.0 took for a failure: no GFSK PHY ever loaded, so the energy scan read nothing (-110 on every
   * channel) and the BLE PHY, already de-initialised, was never set up again. A failure is a channel RAIL does not
   * take. */
  (void)RAIL_ConfigChannels(g_rail, channelConfigs[phy], NULL);
  RAIL_Status_t vs = RAIL_IsValidChannel(g_rail, 0);
  railErr(5, vs);
  if (vs != RAIL_STATUS_NO_ERROR) { g_err = 5; return ZR_ST_RADIO; }
  RAIL_ConfigRxOptions(g_rail, RAIL_RX_OPTIONS_ALL, RAIL_RX_OPTION_IGNORE_CRC_ERRORS);
  g_mode = M_GFSK;
  g_loadedPhy = phy;
  if (g_haveCfg) {
    /* RAIL sends the sync word least significant bit first: ours has its first bit on top */
    RAIL_SyncWordConfig_t sw = {.syncWordBits = g_cfg.syncBits,
                                .syncWord1 = revBits(g_cfg.sync, g_cfg.syncBits),
                                .syncWord2 = revBits(g_cfg.sync, g_cfg.syncBits)};
    if (RAIL_ConfigSyncWords(g_rail, &sw) != RAIL_STATUS_NO_ERROR) return ZR_ST_RADIO;
    RAIL_SetFixedLength(g_rail, g_cfg.len);
    if (g_cfg.preambleBits) RAIL_SetTxAltPreambleLength(g_rail, g_cfg.preambleBits);
  }
  (void)RAIL_Calibrate(g_rail, NULL, RAIL_CAL_ALL_PENDING);
  paConfig();
  setPower(g_power);
  return 0;
}

static int startRx(uint16_t ch) {
  g_rxStarts++;
  RAIL_Status_t st = RAIL_StartRx(g_rail, ch, NULL);
  g_rxSt = (uint8_t)st;
  railErr(8, st);
  return st == RAIL_STATUS_NO_ERROR ? 0 : ZR_ST_RADIO;
}

void zh_idle(void) { idle(); }

int zh_rx_ble(uint8_t advCh) {
  int st = bleMode();
  if (st) return st;
  idle();
  if (RAIL_BLE_ConfigChannelRadioParams(g_rail, 0x555555, 0x8E89BED6, advCh, false) != RAIL_STATUS_NO_ERROR) return ZR_ST_RADIO;
  g_rxCh = advCh;
  /* the RAIL BLE channel numbers are physical: 2402 + 2n MHz (37 -> 0, 38 -> 12, 39 -> 39) */
  uint16_t phys = advCh == 37 ? 0 : advCh == 38 ? 12 : 39;
  return startRx(phys);
}

int zh_gfsk_cfg(const zr_gfsk_cfg_t* c, uint8_t* phy, uint32_t* dev) {
  uint8_t p = pickPhy(c->rate, c->deviation);
  if (p == 0xFF) return ZR_ST_UNSUPPORTED;
  g_cfg = *c;
  g_haveCfg = true;
  g_loadedPhy = 0xFF;           /* re-apply the sync word and length */
  if (g_mode == M_GFSK) g_mode = M_NONE;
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
  return startRx(ch);
}

static int txWait(void) {
  uint32_t t0 = cyc(), lim = 10u * (g_cpuHz / 1000u);
  while (!g_txDone && cyc() - t0 < lim) {}
  return g_txDone && !g_txFail ? 0 : ZR_ST_RADIO;
}

int zh_tx_ble(uint8_t advCh, const uint8_t* pdu, uint8_t n) {
  int st = bleMode();
  if (st) return st;
  idle();
  if (RAIL_BLE_ConfigChannelRadioParams(g_rail, 0x555555, 0x8E89BED6, advCh, false) != RAIL_STATUS_NO_ERROR) return ZR_ST_RADIO;
  RAIL_WriteTxFifo(g_rail, pdu, n, true);
  g_txDone = g_txFail = false;
  uint16_t phys = advCh == 37 ? 0 : advCh == 38 ? 12 : 39;
  if (RAIL_StartTx(g_rail, phys, RAIL_TX_OPTIONS_DEFAULT, NULL) != RAIL_STATUS_NO_ERROR) return ZR_ST_RADIO;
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
  st = RAIL_StartTx(g_rail, ch, opt, NULL) == RAIL_STATUS_NO_ERROR ? txWait() : ZR_ST_RADIO;
  RAIL_SetFixedLength(g_rail, g_cfg.len);
  return st;
}

void zh_energy(uint8_t ch, uint16_t us, int8_t* avg, int8_t* peak) {
  *avg = *peak = -127;
  uint8_t phy = g_haveCfg ? pickPhy(g_cfg.rate, g_cfg.deviation) : 0;
  if (g_haveCfg && g_cfg.rate != ZR_RATE_1M) phy = 0;   /* the 1 Mbps PHY: about 1.5 MHz wide */
  if (gfskMode(phy)) return;
  idle();
  if (startRx(ch)) return;
  /* (1.0.1) the receiver warms up and the AGC has its first RSSI: up to 1 ms before the dwell begins */
  for (uint32_t w0 = cyc(), wl = g_cpuHz / 1000u; cyc() - w0 < wl && RAIL_GetRssi(g_rail, false) == RAIL_RSSI_INVALID;) {}
  int32_t sum = 0, n = 0, mx = -128 * 4;
  uint32_t t0 = cyc(), lim = (uint32_t)us * (g_cpuHz / 1000000u);
  while (cyc() - t0 < lim) {
    int16_t r = RAIL_GetRssi(g_rail, false);   /* quarter dBm */
    if (r == RAIL_RSSI_INVALID) continue;
    g_rssiValid++;
    sum += r;
    n++;
    if (r > mx) mx = r;
  }
  idle();
  if (n) {
    int32_t a = sum / n / 4, p = mx / 4;
    *avg = (int8_t)(a < -127 ? -127 : a > 20 ? 20 : a);
    *peak = (int8_t)(p < -127 ? -127 : p > 20 ? 20 : p);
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
  int st = gfskMode(0);   /* the 1 Mbps PHY, as the energy scan */
  o->rxStatus = (uint8_t)st;
  int32_t sum = 0, mn = 127 * 4, mx = -128 * 4;
  if (!st) {
    idle();
    st = startRx(ch);
    o->rxStatus = g_rxSt;
    if (!st) {
      for (uint32_t w0 = cyc(), wl = g_cpuHz / 1000u; cyc() - w0 < wl && RAIL_GetRssi(g_rail, false) == RAIL_RSSI_INVALID;) {}
      o->radioState = (uint8_t)RAIL_GetRadioState(g_rail);
      uint32_t t0 = cyc(), lim = (uint32_t)ms * (g_cpuHz / 1000u);
      while (cyc() - t0 < lim) {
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
  /* one advertisement, and its TX done event */
  int tst = bleMode();
  if (!tst) {
    idle();
    tst = RAIL_BLE_ConfigChannelRadioParams(g_rail, 0x555555, 0x8E89BED6, 37, false) == RAIL_STATUS_NO_ERROR ? 0 : ZR_ST_RADIO;
  }
  if (!tst) {
    RAIL_WriteTxFifo(g_rail, pdu, n, true);
    g_txDone = g_txFail = false;
    uint32_t t0 = cyc();
    RAIL_Status_t ts = RAIL_StartTx(g_rail, 0, RAIL_TX_OPTIONS_DEFAULT, NULL);
    o->txStatus = (uint8_t)ts;
    railErr(9, ts);
    if (ts == RAIL_STATUS_NO_ERROR) {
      uint32_t lim = 20u * (g_cpuHz / 1000u);
      while (!g_txDone && cyc() - t0 < lim) {}
      o->txDone = g_txDone ? (g_txFail ? 2 : 1) : 0;
      o->txMs = (uint16_t)((cyc() - t0) / (g_cpuHz / 1000u));
    }
  } else {
    o->txStatus = 0xFF;
  }
  o->railEvents = g_railEvents - ev0;
  o->rxPackets = g_rxPackets - pk0;
  return 0;
}

int16_t zh_temp_c10(void) {
  float t = EMU_TemperatureGet();
  if (t < -60.0f || t > 150.0f) return 0x7FFF;
  return (int16_t)(t * 10.0f);
}

static uint8_t g_resetCause;

void zh_info(zr_hwinfo_t* o) {
  memcpy(o->pins, g_pins, 4);
  o->flow = g_flow;
  o->radioErr = g_err;
  o->resetCause = g_resetCause;
  o->part = DEVINFO->PART;
  o->flashKb = (uint16_t)(DEVINFO->MSIZE & 0xFFFF);
  o->caps = ZR_CAP_BLE_RX | ZR_CAP_BLE_TX | ZR_CAP_GFSK | ZR_CAP_ENERGY | ZR_CAP_250K | ZR_CAP_2M | ZR_CAP_TEMP |
            (g_pins[2] != ZR_PIN_NONE && g_pins[3] != ZR_PIN_NONE ? ZR_CAP_FLOW : 0);
  o->railInit = g_err;
  o->calStatus = g_calSt;
  o->paStatus = g_paSt;
  o->powerStatus = g_powSt;
  o->antStatus = g_antSt;
  o->rfPath = g_rfPath;
  o->rxStatus = g_rxSt;
  o->radioState = g_rail ? (uint8_t)RAIL_GetRadioState(g_rail) : 0;
  o->hfxo = (uint8_t)(((HFXO0->STATUS & HFXO_STATUS_RDY) ? 1 : 0) | (CMU_ClockSelectGet(cmuClock_SYSCLK) == cmuSelect_HFXO ? 2 : 0) |
                      ((DCDC->CTRL & DCDC_CTRL_MODE) ? 4 : 0) | ((DCDC->STATUS & DCDC_STATUS_BYPSW) ? 8 : 0));
  o->cpuMhz = (uint8_t)(g_cpuHz / 1000000u);
  o->bootBasepri = g_bootBasepri;
  o->bootPrimask = g_bootPrimask;
  o->rxStarts = g_rxStarts;
  o->rxPackets = g_rxPackets;
  o->rxCrc = g_rxCrc;
  o->rxLost = g_pqLost;
  o->rssiValid = g_rssiValid;
  o->railEvents = g_railEvents;
  o->lastError = g_lastError;
  o->txActual = g_txActual;
}

/* ---- start-up and the main loop -------------------------------------------------------------------------- */
static void clocks(void) {
  CMU_HFXOInit_TypeDef hfxo = CMU_HFXOINIT_DEFAULT;
  int ctune = CTUNE_TOKEN != 0xFFFF ? (int)CTUNE_TOKEN : CTUNE_DEFAULT;
  int max = (int)(_HFXO_XTALCTRL_CTUNEXOANA_MASK >> _HFXO_XTALCTRL_CTUNEXOANA_SHIFT);
  if (ctune > max) ctune = CTUNE_DEFAULT;
  hfxo.ctuneXiAna = (uint8_t)ctune;
  ctune += CMU_HFXOCTuneDeltaGet();
  hfxo.ctuneXoAna = (uint8_t)(ctune < 0 ? 0 : ctune > max ? max : ctune);
  SystemHFXOClockSet(39000000UL);
  CMU_HFXOInit(&hfxo);
  CMU_HFXOPrecisionSet(50);   /* as sl_device_init_hfxo (the crystal's ppm, for RAIL's timing) */
  CMU_ClockSelectSet(cmuClock_SYSCLK, cmuSelect_HFXO);
  CMU_ClockSelectSet(cmuClock_EM01GRPACLK, cmuSelect_HFXO);
  g_cpuHz = SystemCoreClockGet();
}

int main(void) {
  /* (1.0.1) whatever the bootloader left masked: every interrupt open (the radio's, the UART's) */
  g_bootBasepri = (uint8_t)__get_BASEPRI();
  g_bootPrimask = (uint8_t)__get_PRIMASK();
  __set_BASEPRI(0);
  __enable_irq();
  CHIP_Init();
  g_resetCause = (uint8_t)(EMU->RSTCAUSE & 0xFF);
  EMU->CMD = EMU_CMD_RSTCAUSECLR;
  cycInit();
  clocks();
  CMU_ClockEnable(cmuClock_GPIO, true);
  CMU_ClockEnable(cmuClock_DCDC, true);   /* read only (INFO): the DCDC as the bootloader left it */
  discoverPins();
  uartInit();
  railInit();
  zr_init();
  for (;;) {
    int b;
    for (int k = 0; k < 256 && (b = uartGet()) >= 0; k++) zr_uart_byte((uint8_t)b);
    while (g_pqTail != g_pqHead) {
      pkt_t* p = &g_pq[g_pqTail];
      if (p->mode == M_BLE) {
        zr_on_ble(p->ch, p->rssi, p->d, p->n);
      } else {
        uint8_t d[64];
        for (uint8_t i = 0; i < p->n; i++) d[i] = (g_cfg.flags & ZR_GFSK_LSB_FIRST) ? rev8(p->d[i]) : p->d[i];
        zr_on_gfsk(p->ch, p->rssi, d, p->n);
      }
      g_pqTail = (uint8_t)((g_pqTail + 1) % PKTQ);
    }
    zr_poll();
  }
}
