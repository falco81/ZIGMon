/* ZIGMon radio (TI CC2652P) - the radio half of zr_hal.h on the SimpleLink RF driver (zr_radio_ti.c). */
#ifndef ZR_RADIO_TI_H
#define ZR_RADIO_TI_H

#include <stdint.h>

#include "zr_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* from the chip (hal_cc26xx.c) */
uint32_t zr_cycles(void);   /* the free-running cycle counter (DWT) */
uint32_t zr_cpu_hz(void);

void zr_radio_init(void);              /* the RF driver up with the first PHY (BLE), the PA */
void zr_radio_info(zr_hwinfo_t* o);    /* the radio's fields of INFO */
void zr_radio_drain(void);             /* the packets received since, to zr_on_ble / zr_on_154 / zr_on_gfsk */

#ifdef __cplusplus
}
#endif
#endif
