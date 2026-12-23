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
#include "em_wdog.h"
#include "zr_app.h"
#include "zr_pins.h"
#include "zr_proto.h"
#include "zr_radio.h"
#include "zr_mem.h"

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

static void crashInfo(zr_hwinfo_t* o);

void zh_info(zr_hwinfo_t* o) {
  zr_radio_info(o);
  memcpy(o->pins, g_pins, 4);
  o->flow = g_flow;
  o->resetCause = g_resetCause;
  o->part = DEVINFO->PART;
  o->flashKb = (uint16_t)(DEVINFO->MSIZE & 0xFFFF);
  o->caps = ZR_CAP_BLE_RX | ZR_CAP_BLE_TX | ZR_CAP_GFSK | ZR_CAP_ENERGY | ZR_CAP_250K | ZR_CAP_2M | ZR_CAP_TEMP |
            ZR_CAP_ZB_RX | ZR_CAP_OCCUPANCY | ZR_CAP_BLE_EXT | ZR_CAP_BLE_CODED | ZR_CAP_RANGE | ZR_CAP_BEACON_REQ |
            (g_pins[2] != ZR_PIN_NONE && g_pins[3] != ZR_PIN_NONE ? ZR_CAP_FLOW : 0);
  o->hfxo = (uint8_t)(((HFXO0->STATUS & HFXO_STATUS_RDY) ? 1 : 0) | (CMU_ClockSelectGet(cmuClock_SYSCLK) == cmuSelect_HFXO ? 2 : 0) |
                      ((DCDC->CTRL & DCDC_CTRL_MODE) ? 4 : 0) | ((DCDC->STATUS & DCDC_STATUS_BYPSW) ? 8 : 0));
  o->cpuMhz = (uint8_t)(g_cpuHz / 1000000u);
  o->bootBasepri = g_bootBasepri;
  o->bootPrimask = g_bootPrimask;
  /* (1.1.5) the memory, from the linker script's symbols (efr32mg26_app.ld): the stack at the RAM's start, then bss,
     data and the heap; the program from its vectors to the end of its initialised data */
  {
    extern uint32_t __StackLimit, __StackTop, __HeapBase, __image_end__;
    extern const uint32_t __Vectors[];
    o->ramKb = (uint16_t)(DEVINFO->MSIZE >> 16);
    o->ramUsed = (uint32_t)&__HeapBase - SRAM_BASE;   /* no malloc: the heap the script gives the rest of the RAM stays free */
    o->stackSize = (uint32_t)&__StackTop - (uint32_t)&__StackLimit;
    o->stackFree = zr_stack_untouched((uint32_t)&__StackLimit, (uint32_t)&__StackTop);
    o->imageBytes = (uint32_t)&__image_end__ - (uint32_t)__Vectors;
  }
  crashInfo(o);
}

/* ---- (1.1.1) what ended the last run: a fault or the watchdog ---------------------------------------------------
 * Kept in the backup RAM's last eight registers (BURAM->RET[24..31]): it survives a reset (a system reset, the
 * watchdog's, the pin's), the Gecko bootloader leaves it, and the app reads it once at start (then clears its mark). The
 * crumb (what the main loop is doing, ZR_CRUMB_*) is written there as it goes, so a fault or the watchdog finds it. */
#define CR_MAGIC 0x5A524331u   /* "ZRC1" */
#define CR_REG(i) (BURAM->RET[24 + (i)].REG)
enum { CR_MARK = 0, CR_PC, CR_LR, CR_CFSR, CR_HFSR, CR_ADDR, CR_CRUMB, CR_COUNT };
static uint8_t g_crKind;
static uint32_t g_cr[8];

void zh_crumb(uint32_t c) { CR_REG(CR_CRUMB) = c; }
static bool g_wdogOn;
void zh_feed(void) { if (g_wdogOn) WDOGn_Feed(WDOG0); }

/* the fault, from its handler: the stacked frame's PC and LR, the fault registers; then a system reset */
void zr_fault(uint32_t* frame, uint32_t kind);
void zr_fault(uint32_t* frame, uint32_t kind) {
  uint32_t cfsr = SCB->CFSR;
  CR_REG(CR_PC) = frame ? frame[6] : 0;
  CR_REG(CR_LR) = frame ? frame[5] : 0;
  CR_REG(CR_CFSR) = cfsr;
  CR_REG(CR_HFSR) = SCB->HFSR;
  CR_REG(CR_ADDR) = (cfsr & SCB_CFSR_BFARVALID_Msk) ? SCB->BFAR : (cfsr & SCB_CFSR_MMARVALID_Msk) ? SCB->MMFAR : 0;
  CR_REG(CR_COUNT) = CR_REG(CR_COUNT) + 1;
  CR_REG(CR_MARK) = CR_MAGIC ^ kind;
  NVIC_SystemReset();
}

/* each handler: the frame on the stack that was in use (MSP or PSP, by EXC_RETURN bit 2), and its kind */
#define FAULT_HANDLER(name, kind)                                                     \
  __attribute__((naked)) void name(void) {                                            \
    __asm volatile("tst lr, #4\n ite eq\n mrseq r0, msp\n mrsne r0, psp\n"           \
                   "movs r1, %0\n b zr_fault\n" ::"i"(kind));                         \
  }
FAULT_HANDLER(HardFault_Handler, ZR_CRASH_HARD)
FAULT_HANDLER(MemManage_Handler, ZR_CRASH_MEM)
FAULT_HANDLER(BusFault_Handler, ZR_CRASH_BUS)
FAULT_HANDLER(UsageFault_Handler, ZR_CRASH_USAGE)
FAULT_HANDLER(SecureFault_Handler, ZR_CRASH_SECURE)

/* the watchdog's warning (75 % of its 4 s): where the main loop is stuck - then its reset follows */
void zr_wdog_warn(uint32_t* frame);
void zr_wdog_warn(uint32_t* frame) {
  WDOG0->IF_CLR = WDOG_IF_WARN;
  CR_REG(CR_PC) = frame ? frame[6] : 0;
  CR_REG(CR_LR) = frame ? frame[5] : 0;
  CR_REG(CR_CFSR) = SCB->CFSR;
  CR_REG(CR_HFSR) = SCB->HFSR;
  CR_REG(CR_ADDR) = 0;
  CR_REG(CR_COUNT) = CR_REG(CR_COUNT) + 1;
  CR_REG(CR_MARK) = CR_MAGIC ^ ZR_CRASH_WATCHDOG;
}
__attribute__((naked)) void WDOG0_IRQHandler(void) {
  __asm volatile("tst lr, #4\n ite eq\n mrseq r0, msp\n mrsne r0, psp\n b zr_wdog_warn\n");
}

/* at start: the record of the run before, if it ended in a fault or the watchdog (a watchdog reset with no warning
 * caught still counts, from RSTCAUSE) */
static void crashTake(uint32_t rstcause) {
  CMU_ClockEnable(cmuClock_BURAM, true);
  uint32_t mark = CR_REG(CR_MARK);
  for (int i = 0; i < 8; i++) g_cr[i] = CR_REG(i);
  uint32_t k = mark ^ CR_MAGIC;
  if (k >= ZR_CRASH_HARD && k <= ZR_CRASH_WATCHDOG) {
    g_crKind = (uint8_t)k;
  } else if (rstcause & EMU_RSTCAUSE_WDOG0) {
    g_crKind = ZR_CRASH_WATCHDOG;   /* no warning was caught: where is not known, the crumb is */
    g_cr[CR_PC] = g_cr[CR_LR] = g_cr[CR_CFSR] = g_cr[CR_HFSR] = g_cr[CR_ADDR] = 0;
    CR_REG(CR_COUNT) = CR_REG(CR_COUNT) + 1;
    g_cr[CR_COUNT] = CR_REG(CR_COUNT);
  } else {
    g_crKind = ZR_CRASH_NONE;
  }
  if (g_crKind == ZR_CRASH_NONE && (rstcause & EMU_RSTCAUSE_POR)) CR_REG(CR_COUNT) = 0;   /* power on: counted afresh */
  CR_REG(CR_MARK) = 0;
  zh_crumb(ZR_CRUMB_INIT);
}

static void crashInfo(zr_hwinfo_t* o) {
  o->crashKind = g_crKind;
  if (!g_crKind) return;
  o->crashPc = g_cr[CR_PC];
  o->crashLr = g_cr[CR_LR];
  o->crashCfsr = g_cr[CR_CFSR];
  o->crashHfsr = g_cr[CR_HFSR];
  o->crashAddr = g_cr[CR_ADDR];
  o->crashCrumb = g_cr[CR_CRUMB];
  o->crashCount = g_cr[CR_COUNT];
}

/* the watchdog: 1 s on the LFRCO (32768 periods of 32768 Hz), its warning at 0.75 s - before the gateway, which resets
 * a radio that leaves 3 requests unanswered (about 1.1 s), so a stuck loop is caught where it is. Fed by the main loop
 * and by the loops that run long on purpose (zh_feed). Halted with the core under a debugger. */
static void watchdogStart(void) {
  CMU_ClockSelectSet(cmuClock_WDOG0, cmuSelect_LFRCO);
  CMU_ClockEnable(cmuClock_WDOG0, true);
  WDOG_Init_TypeDef w = WDOG_INIT_DEFAULT;
  w.enable = true;
  w.debugRun = false;
  w.em2Run = true;
  w.em3Run = true;
  w.perSel = wdogPeriod_32k;
  w.warnSel = wdogWarnTime75pct;
  WDOGn_Init(WDOG0, &w);
  WDOG0->IF_CLR = WDOG_IF_WARN;
  WDOG0->IEN_SET = WDOG_IEN_WARN;
  NVIC_SetPriority(WDOG0_IRQn, 0);   /* before anything else: it says where a stuck interrupt is too */
  NVIC_ClearPendingIRQ(WDOG0_IRQn);
  NVIC_EnableIRQ(WDOG0_IRQn);
  g_wdogOn = true;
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
  { extern uint32_t __StackLimit, __StackTop; zr_stack_paint((uint32_t)&__StackLimit, (uint32_t)&__StackTop); }
  uint32_t rst = EMU->RSTCAUSE;
  g_resetCause = (uint8_t)(rst & 0xFF);
  EMU->CMD = EMU_CMD_RSTCAUSECLR;
  crashTake(rst);   /* (1.1.1) what ended the run before */
  cycInit();
  clocks();
  CMU_ClockEnable(cmuClock_GPIO, true);
  CMU_ClockEnable(cmuClock_DCDC, true);   /* read only (INFO): the DCDC as the bootloader left it */
  discoverPins();
  uartInit();
  zr_radio_init();
  zr_init();
  watchdogStart();   /* (1.1.1) */
  for (;;) {
    int b;
    WDOGn_Feed(WDOG0);
    zh_crumb(ZR_CRUMB_UART);
    for (int k = 0; k < 256 && (b = uartGet()) >= 0; k++) zr_uart_byte((uint8_t)b);
    zh_crumb(ZR_CRUMB_DRAIN);
    zr_radio_drain();
    zr_poll();
  }
}
