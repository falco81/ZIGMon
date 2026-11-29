/* ZIGMon radio - framing: COBS, CRC-16/CCITT-FALSE, the frame decoder (zr_proto.h). Portable C. */
#ifndef ZR_FRAME_H
#define ZR_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "zr_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

uint16_t zr_crc16(const uint8_t* p, size_t n, uint16_t crc);   /* start with 0xFFFF */

/* COBS: n bytes in, the encoded bytes out (no 0x00 in them, no delimiter); 0 if cap is short. */
size_t zr_cobs_encode(const uint8_t* in, size_t n, uint8_t* out, size_t cap);
/* Back; 0 on a malformed input or a short cap (an empty frame is malformed here). */
size_t zr_cobs_decode(const uint8_t* in, size_t n, uint8_t* out, size_t cap);

/* A whole frame for the wire (COBS + the 0x00 delimiter); 0 if it does not fit. */
size_t zr_frame_build(uint8_t type, uint8_t seq, const uint8_t* payload, size_t n, uint8_t* out, size_t cap);

typedef struct {
  uint8_t enc[ZR_MAX_WIRE];
  uint16_t n;
  bool overflow;
  uint32_t bad;           /* frames dropped: too long, bad COBS, bad CRC, too short */
} zr_rx_t;

typedef struct {
  uint8_t type, seq;
  uint8_t len;
  uint8_t payload[ZR_MAX_PAYLOAD];
} zr_frame_t;

void zr_rx_init(zr_rx_t* rx);
/* One byte from the wire: true when it completed a valid frame (in *f). */
bool zr_rx_byte(zr_rx_t* rx, uint8_t b, zr_frame_t* f);

/* Little-endian helpers */
static inline uint16_t zr_le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t zr_le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void zr_put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void zr_put32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

#ifdef __cplusplus
}
#endif
#endif
