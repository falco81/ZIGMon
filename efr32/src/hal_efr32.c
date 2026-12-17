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
#include "zr_app.h"
#include "zr_pins.h"
#include "zr_proto.h"
#include "zr_radio.h"

#define CTUNE_TOKEN (*(volatile const uint16_t*)0x0FE00100UL)   /* MFG_CTUNE in the user data page */
#define CTUNE_DEFAULT 140

/* ---- time ------------------------------------------------------------------------------------------ */
/* (1.0.1) Milliseconds from the cycle counter, not an interrupt: whatever a bootloader leaves masked, time goes on.
 * zh_ms is called from the main loop only, far more often than the counter wraps (110 s at 39 MHz). */
static uint32_t g_cpuHz;
static uint8_t g_resetCause, g_bootBasepri, g_bootPrimask;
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

/* ---- the radio: zr_radio.c, on the cycle counter ------------------------------------------------------- */
uint32_t zr_cycles(void) { return cyc(); }
uint32_t zr_cpu_hz(void) { return g_cpuHz ? g_cpuHz : 39000000u; }

int16_t zh_temp_c10(void) {
  float t = EMU_TemperatureGet();
  if (t < -60.0f || t > 150.0f) return 0x7FFF;
  return (int16_t)(t * 10.0f);
}

void zh_info(zr_hwinfo_t* o) {
  zr_radio_info(o);
  memcpy(o->pins, g_pins, 4);
  o->flow = g_flow;
  o->resetCause = g_resetCause;
  o->part = DEVINFO->PART;
  o->flashKb = (uint16_t)(DEVINFO->MSIZE & 0xFFFF);
  o->caps = ZR_CAP_BLE_RX | ZR_CAP_BLE_TX | ZR_CAP_GFSK | ZR_CAP_ENERGY | ZR_CAP_250K | ZR_CAP_2M | ZR_CAP_TEMP |
            ZR_CAP_ZB_RX | ZR_CAP_OCCUPANCY | ZR_CAP_BLE_EXT | ZR_CAP_BLE_CODED | ZR_CAP_RANGE |
            (g_pins[2] != ZR_PIN_NONE && g_pins[3] != ZR_PIN_NONE ? ZR_CAP_FLOW : 0);
  o->hfxo = (uint8_t)(((HFXO0->STATUS & HFXO_STATUS_RDY) ? 1 : 0) | (CMU_ClockSelectGet(cmuClock_SYSCLK) == cmuSelect_HFXO ? 2 : 0) |
                      ((DCDC->CTRL & DCDC_CTRL_MODE) ? 4 : 0) | ((DCDC->STATUS & DCDC_STATUS_BYPSW) ? 8 : 0));
  o->cpuMhz = (uint8_t)(g_cpuHz / 1000000u);
  o->bootBasepri = g_bootBasepri;
  o->bootPrimask = g_bootPrimask;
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
  zr_radio_init();
  zr_init();
  for (;;) {
    int b;
    for (int k = 0; k < 256 && (b = uartGet()) >= 0; k++) zr_uart_byte((uint8_t)b);
    zr_radio_drain();
    zr_poll();
  }
}
