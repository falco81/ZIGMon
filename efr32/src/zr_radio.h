/* ZIGMon radio - the radio half of zr_hal.h on RAIL (zr_radio.c): the BLE 1M PHY of the RAIL library in BLE mode
 * for the advertising channels, our own GFSK PHYs (radio/rail_config.c) in generic mode for the rest and the energy
 * scan. Portable over RAIL's API: hal_efr32.c links it with the RAIL library, tests/test_radio.c with a RAIL stub
 * that records every call and enforces the order the RAIL documentation asks for (tests/stub/). */
#ifndef ZR_RADIO_H
#define ZR_RADIO_H

#include <stdint.h>

#include "zr_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* from the chip (hal_efr32.c; the test's clock) */
uint32_t zr_cycles(void);   /* a free-running cycle counter */
uint32_t zr_cpu_hz(void);

void zr_radio_init(void);              /* RAIL up, the PA, the RF path, the first PHY (ours, PHY 0) */
void zr_radio_info(zr_hwinfo_t* o);    /* the radio's fields of INFO (railInit .. txActual but hfxo, cpuMhz, boot*) */
void zr_radio_drain(void);             /* the packets received since, to zr_on_ble / zr_on_gfsk (the main loop) */

/* for the tests: what is loaded (0 none, 1 BLE, 2 one of our GFSK PHYs) and which of ours */
uint8_t zr_radio_mode(void);
uint8_t zr_radio_phy(void);

#ifdef __cplusplus
}
#endif
#endif
