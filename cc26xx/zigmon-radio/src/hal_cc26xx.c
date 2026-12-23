/* ZIGMon radio (TI CC2652P) - zr_hal.h on the CC2652P of the SMLIGHT SLZB-06U, the counterpart of
 * efr32/src/hal_efr32.c: time from the cycle counter, the UART to the ESP32 (UART2 driver, DIO12 RX / DIO13 TX, the
 * pins of the CC1352P-2 LaunchPad that Koenkk's Z-Stack images use on this board, 460800 8N1, no flow control), the
 * chip's facts for INFO, the crash record and the watchdog. The radio is zr_radio_ti.c. NoRTOS: the RF and UART2
 * drivers run on the DPL of kernel/nortos (their callbacks in software interrupts); the main loop is ours.
 *
 * The bootloader: SysConfig's CCFG keeps the ROM bootloader and its backdoor (DIO15, active low) on, as Koenkk's
 * images do - the gateway reinstalls the chip through it (cc26xx/build-zigmon-radio.sh checks BL_CONFIG). */
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include <ti/devices/DeviceFamily.h>
#include DeviceFamily_constructPath(inc/hw_types.h)
#include DeviceFamily_constructPath(inc/hw_memmap.h)
#include DeviceFamily_constructPath(inc/hw_fcfg1.h)
#include DeviceFamily_constructPath(inc/hw_ints.h)
#include DeviceFamily_constructPath(inc/hw_nvic.h)
#include DeviceFamily_constructPath(driverlib/aon_batmon.h)
#include DeviceFamily_constructPath(driverlib/interrupt.h)
#include DeviceFamily_constructPath(driverlib/osc.h)
#include DeviceFamily_constructPath(driverlib/sys_ctrl.h)
#include DeviceFamily_constructPath(driverlib/watchdog.h)
#include <ti/drivers/UART2.h>
#include <ti/drivers/dpl/HwiP.h>
#include <ti/drivers/utils/RingBuf.h>
#include <NoRTOS.h>

#include "ti_drivers_config.h"
#include "zr_app.h"
#include "zr_proto.h"
#include "zr_radio_ti.h"
#include "zr_mem.h"

#define CPU_HZ 48000000u
#define PIN_RX 12u                 /* DIO12: the ESP32's TX */
#define PIN_TX 13u                 /* DIO13: the ESP32's RX */
#define FLASH_KB 352u

/* ---- time ------------------------------------------------------------------------------------------------------ */
#define DEMCR (*(volatile uint32_t*)0xE000EDFCu)
#define DWT_CTRL (*(volatile uint32_t*)0xE0001000u)
#define DWT_CYCCNT (*(volatile uint32_t*)0xE0001004u)

static uint32_t g_lastCyc;
static uint64_t g_cycTotal;
static uint8_t g_resetCause, g_bootBasepri, g_bootPrimask;

static void cycInit(void) {
  DEMCR |= 1u << 24;               /* TRCENA */
  DWT_CYCCNT = 0;
  DWT_CTRL |= 1u;                  /* CYCCNTENA */
}
static inline uint32_t cyc(void) { return DWT_CYCCNT; }
uint32_t zr_cycles(void) { return cyc(); }
uint32_t zr_cpu_hz(void) { return CPU_HZ; }

/* milliseconds from the cycle counter (wraps every 89 s; the main loop calls this far more often) */
uint32_t zh_ms(void) {
  uint32_t c = cyc();
  g_cycTotal += (uint32_t)(c - g_lastCyc);
  g_lastCyc = c;
  return (uint32_t)(g_cycTotal / (CPU_HZ / 1000u));
}

void zh_delay_us(uint32_t us) {
  uint32_t t0 = cyc(), n = us * (CPU_HZ / 1000000u);
  while (cyc() - t0 < n) {}
}

/* ---- the UART ---------------------------------------------------------------------------------------------------
 * UART2 in nonblocking mode both ways: received bytes wait in its RX ring (SysConfig: 2048 bytes) for the main loop;
 * a frame goes whole into its TX ring (4096 bytes), which its DMA empties, or not at all. */
static UART2_Handle g_uart;

bool zh_uart_send(const uint8_t* p, size_t n) {
  if (!g_uart || !n) return false;
  UART2_Object* o = (UART2_Object*)g_uart->object;
  uintptr_t key = HwiP_disable();
  size_t room = RingBuf_space(&o->txBuffer);
  HwiP_restore(key);
  if (n > room) return false;
  size_t wrote = 0;
  int_fast16_t st = UART2_write(g_uart, p, n, &wrote);
  return st == UART2_STATUS_SUCCESS && wrote == n;
}

/* no RTS / CTS between the CC2652P and the ESP32 here: ZR_CAP_FLOW is not offered */
void zh_set_flow(bool on) { (void)on; }

static void uartInit(void) {
  UART2_Params p;
  UART2_Params_init(&p);
  p.baudRate = ZR_BAUD;
  p.dataLength = UART2_DataLen_8;
  p.stopBits = UART2_StopBits_1;
  p.parityType = UART2_Parity_NONE;
  p.readMode = UART2_Mode_NONBLOCKING;
  p.writeMode = UART2_Mode_NONBLOCKING;
  g_uart = UART2_open(CONFIG_UART2_ZR, &p);
  if (g_uart) UART2_rxEnable(g_uart);
}

/* ---- the chip ---------------------------------------------------------------------------------------------------- */
int16_t zh_temp_c10(void) {
  int32_t t = AONBatMonTemperatureGetDegC();
  if (t < -60 || t > 150) return 0x7FFF;
  return (int16_t)(t * 10);
}

static void crashInfo(zr_hwinfo_t* o);

void zh_info(zr_hwinfo_t* o) {
  zr_radio_info(o);
  o->pins[0] = PIN_RX;
  o->pins[1] = PIN_TX;
  o->pins[2] = ZR_PIN_NONE;
  o->pins[3] = ZR_PIN_NONE;
  o->flow = 0;
  o->resetCause = g_resetCause;
  o->part = HWREG(FCFG1_BASE + FCFG1_O_ICEPICK_DEVICE_ID);   /* the CC13x2/CC26x2 wafer 0xBB41 in bits 27:12 */
  o->flashKb = FLASH_KB;
  o->caps = ZR_CAP_BLE_RX | ZR_CAP_BLE_TX | ZR_CAP_GFSK | ZR_CAP_ENERGY | ZR_CAP_250K | ZR_CAP_2M | ZR_CAP_TEMP |
            ZR_CAP_ZB_RX | ZR_CAP_OCCUPANCY | ZR_CAP_BLE_CODED | ZR_CAP_RANGE | ZR_CAP_BEACON_REQ;
  /* bit 0: the 48 MHz crystal runs, bit 1: it clocks the system (HF clock source XOSC_HF) */
  bool xosc = OSCClockSourceGet(OSC_SRC_CLK_HF) == OSC_XOSC_HF;
  o->hfxo = (uint8_t)(xosc ? 3 : 0);
  o->cpuMhz = (uint8_t)(CPU_HZ / 1000000u);
  o->bootBasepri = g_bootBasepri;
  o->bootPrimask = g_bootPrimask;
  /* (1.1.5) the memory, from the linker's symbols (cc13x2_cc26x2_zigmon.cmd): data, bss and the heap from the RAM's
     start, the stack at its top; the program to the end of its code, constants and initialisation tables */
  {
    extern uint8_t __STACK_END, __STACK_SIZE, zr_bss_end, zr_sysmem_end, zr_text_end, zr_const_end, zr_cinit_end;
    uint32_t top = (uint32_t)&__STACK_END, sz = (uint32_t)&__STACK_SIZE;
    uint32_t ram = (uint32_t)&zr_bss_end > (uint32_t)&zr_sysmem_end ? (uint32_t)&zr_bss_end : (uint32_t)&zr_sysmem_end;
    uint32_t img = (uint32_t)&zr_text_end;
    if ((uint32_t)&zr_const_end > img) img = (uint32_t)&zr_const_end;
    if ((uint32_t)&zr_cinit_end > img) img = (uint32_t)&zr_cinit_end;
    o->ramKb = 80;
    o->ramUsed = ram - 0x20000000u + sz;
    o->stackSize = sz;
    o->stackFree = zr_stack_untouched(top - sz, top);
    o->imageBytes = img;
  }
  crashInfo(o);
}

/* ---- what ended the last run: a fault or the watchdog -----------------------------------------------------------
 * Kept in RAM the C start-up leaves alone (.TI.noinit): it survives a system reset and the watchdog's (the SRAM is
 * retained), not a power cycle (then counted afresh). The crumb (what the main loop is doing) is written as it goes. */
#define CR_MAGIC 0x5A524331u   /* "ZRC1" */
#define CR_VALID 0x5A525631u   /* "ZRV1": the record itself is ours */
typedef struct {
  uint32_t valid, mark, pc, lr, cfsr, hfsr, addr, crumb, count;
} crash_t;
#if defined(__ti_version__) || defined(__TI_COMPILER_VERSION__)
static crash_t g_cr __attribute__((noinit));
#else
static crash_t g_cr __attribute__((section(".noinit")));
#endif
static uint8_t g_crKind;
static crash_t g_crWas;
static bool g_wdogOn;

void zh_crumb(uint32_t c) { g_cr.crumb = c; }
void zh_feed(void) { if (g_wdogOn) WatchdogIntClear(); }

void zr_fault(uint32_t* frame, uint32_t kind);
void zr_fault(uint32_t* frame, uint32_t kind) {
  uint32_t cfsr = HWREG(NVIC_FAULT_STAT);
  g_cr.pc = frame ? frame[6] : 0;
  g_cr.lr = frame ? frame[5] : 0;
  g_cr.cfsr = cfsr;
  g_cr.hfsr = HWREG(NVIC_HFAULT_STAT);
  g_cr.addr = (cfsr & 0x8000u) ? HWREG(NVIC_FAULT_ADDR) : (cfsr & 0x80u) ? HWREG(NVIC_MM_ADDR) : 0;
  g_cr.count++;
  g_cr.mark = CR_MAGIC ^ kind;
  g_cr.valid = CR_VALID;
  SysCtrlSystemReset();
}

/* each handler: the frame on the stack that was in use (MSP or PSP, by EXC_RETURN bit 2), and its kind */
#define FAULT_HANDLER(name, kind)                                                     \
  __attribute__((naked)) static void name(void) {                                     \
    __asm volatile("tst lr, #4\n ite eq\n mrseq r0, msp\n mrsne r0, psp\n"           \
                   "movs r1, %0\n b zr_fault\n" ::"i"(kind));                         \
  }
FAULT_HANDLER(hardFault, ZR_CRASH_HARD)
FAULT_HANDLER(memFault, ZR_CRASH_MEM)
FAULT_HANDLER(busFault, ZR_CRASH_BUS)
FAULT_HANDLER(usageFault, ZR_CRASH_USAGE)
FAULT_HANDLER(wdogIrq, ZR_CRASH_WATCHDOG)   /* the watchdog's first time-out: where the loop is stuck, then a reset */

static void faultsInit(void) {
  IntRegister(INT_HARD_FAULT, hardFault);
  IntRegister(INT_MEMMANAGE_FAULT, memFault);
  IntRegister(INT_BUS_FAULT, busFault);
  IntRegister(INT_USAGE_FAULT, usageFault);
  HWREG(NVIC_SYS_HND_CTRL) |= NVIC_SYS_HND_CTRL_USAGE | NVIC_SYS_HND_CTRL_BUS | NVIC_SYS_HND_CTRL_MEM;
}

/* at start: the record of the run before (a power-on clears it) */
static void crashTake(uint32_t rst) {
  if (g_cr.valid != CR_VALID || rst == RSTSRC_PWR_ON) {
    memset(&g_cr, 0, sizeof g_cr);
    g_cr.valid = CR_VALID;
  }
  g_crWas = g_cr;
  uint32_t k = g_cr.mark ^ CR_MAGIC;
  g_crKind = (uint8_t)(k >= ZR_CRASH_HARD && k <= ZR_CRASH_WATCHDOG ? k : ZR_CRASH_NONE);
  g_cr.mark = 0;
  zh_crumb(ZR_CRUMB_INIT);
}

static void crashInfo(zr_hwinfo_t* o) {
  o->crashKind = g_crKind;
  if (!g_crKind) return;
  o->crashPc = g_crWas.pc;
  o->crashLr = g_crWas.lr;
  o->crashCfsr = g_crWas.cfsr;
  o->crashHfsr = g_crWas.hfsr;
  o->crashAddr = g_crWas.addr;
  o->crashCrumb = g_crWas.crumb;
  o->crashCount = g_crWas.count;
}

/* the watchdog: 0.75 s (it counts the 48 MHz clock / 32), then its interrupt records where the main loop is and resets
 * the chip - before the gateway, which resets a radio that leaves 3 requests unanswered (about 1.1 s). Fed by the main
 * loop and the loops that run long on purpose (zh_feed). Stalled while a debugger halts the core. */
static void watchdogStart(void) {
  WatchdogUnlock();
  WatchdogReloadSet(CPU_HZ / 32u * 3u / 4u);
  WatchdogStallEnable();
  WatchdogResetEnable();
  WatchdogIntClear();
  IntRegister(INT_WDT_IRQ, wdogIrq);
  IntPrioritySet(INT_WDT_IRQ, INT_PRI_LEVEL0);
  IntEnable(INT_WDT_IRQ);
  WatchdogEnable();   /* left unlocked: a locked watchdog ignores the clears that feed it */
  g_wdogOn = true;
}

/* ---- start-up and the main loop -------------------------------------------------------------------------------- */
static uint32_t primask(void) {
  uint32_t r;
  __asm volatile("mrs %0, primask" : "=r"(r));
  return r;
}
static uint32_t basepri(void) {
  uint32_t r;
  __asm volatile("mrs %0, basepri" : "=r"(r));
  return r;
}

int main(void) {
  g_bootBasepri = (uint8_t)basepri();
  g_bootPrimask = (uint8_t)primask();
  { extern uint8_t __STACK_END, __STACK_SIZE; zr_stack_paint((uint32_t)&__STACK_END - (uint32_t)&__STACK_SIZE, (uint32_t)&__STACK_END); }
  uint32_t rst = SysCtrlResetSourceGet();
  g_resetCause = (uint8_t)rst;
  crashTake(rst);
  Board_init();
  NoRTOS_start();
  cycInit();
  faultsInit();
  AONBatMonEnable();
  uartInit();
  zr_radio_init();
  zr_init();
  watchdogStart();
  uint8_t buf[64];
  for (;;) {
    zh_feed();
    zh_crumb(ZR_CRUMB_UART);
    for (int k = 0; k < 8; k++) {
      size_t n = 0;
      if (!g_uart || UART2_read(g_uart, buf, sizeof buf, &n) != UART2_STATUS_SUCCESS || !n) break;
      for (size_t i = 0; i < n; i++) zr_uart_byte(buf[i]);
    }
    zh_crumb(ZR_CRUMB_DRAIN);
    zr_radio_drain();
    zr_poll();
  }
}
