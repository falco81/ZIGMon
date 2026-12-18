/* ZIGMon radio - the protocol logic: requests, events, the receive schedule, the BLE filters and
 * duplicate filter, the advertising slots, the energy sweep (zr_proto.h). Portable C over zr_hal.h. */
#ifndef ZR_APP_H
#define ZR_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "zr_frame.h"
#include "zr_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ZR_VER_MAJOR 1
#define ZR_VER_MINOR 1
#define ZR_VER_PATCH 2

void zr_init(void);           /* after the UART is up: sends ZR_EV_BOOT */
void zr_uart_byte(uint8_t b); /* each received byte, from the main loop */
void zr_poll(void);           /* the main loop */

/* for the tests */
typedef struct {
  uint32_t rxAdv, rxGfsk, tx, dropped, badFrames, dupes, filtered, notAdv;
  uint32_t rxZb, rxExt, extPartial, rtSent, rtHeard;   /* (1.1.0) */
  uint8_t active;             /* ZR_ACT_* */
  uint8_t cur;                /* 0 idle, 1 BLE, 2 GFSK, (1.1.0) 3 802.15.4 */
  uint8_t curCh;
} zr_stats_t;
zr_stats_t zr_stats(void);
/* The duplicate filter's key of an advertisement (FNV-1a over the address and the data). */
uint32_t zr_adv_key(const uint8_t mac[6], const uint8_t* d, uint8_t n);
/* A BLE address against a filter prefix (printed order). */
bool zr_prefix_match(const uint8_t mac[6], const uint8_t* prefix, uint8_t len);

#ifdef __cplusplus
}
#endif
#endif
