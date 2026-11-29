/* ZIGMon radio - which EFR32 pin is which UART line (zr_proto.h, "pin discovery"). Portable C.
 *
 * The UART pins of the EFR32 on the SMLIGHT SLZB-06Mg26U are not published. Instead of guessing
 * (and driving a pin that may be wired to something else), the firmware keeps every free pin an
 * input at boot and counts edges while the ESP32 drives a square wave of its own frequency on each
 * line it may drive (ZR_DISC_HZ_*). zr_pins_classify() turns the edge counts of one window into
 * the four roles. */
#ifndef ZR_PINS_H
#define ZR_PINS_H

#include <stdbool.h>
#include <stdint.h>

#include "zr_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ZR_ROLE_RX 0
#define ZR_ROLE_TX 1
#define ZR_ROLE_CTS 2
#define ZR_ROLE_RTS 3
#define ZR_ROLES 4

/* counts[i]: edges seen on candidate pin ids[i] (port << 4 | pin) in window_ms. Fills roles[]
 * (ZR_PIN_NONE where no pin matched). True when at least RX and TX were found (the UART can start).
 * A pin matches a role when its count is within 30 % of the role's expected count (2 edges per
 * period); a role matched by two pins, or a pin matching two roles, is left unknown. */
bool zr_pins_classify(const uint8_t* ids, const uint16_t* counts, int n, uint16_t window_ms, uint8_t roles[ZR_ROLES]);
uint32_t zr_pins_role_hz(int role);

#ifdef __cplusplus
}
#endif
#endif
