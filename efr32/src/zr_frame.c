/* ZIGMon radio - framing (see zr_frame.h). */
#include "zr_frame.h"

#include <string.h>

uint16_t zr_crc16(const uint8_t* p, size_t n, uint16_t crc) {
  for (size_t i = 0; i < n; i++) {
    crc ^= (uint16_t)(p[i] << 8);
    for (int b = 0; b < 8; b++) crc = (uint16_t)((crc & 0x8000u) ? ((unsigned)crc << 1) ^ 0x1021u : (unsigned)crc << 1);
  }
  return crc;
}

size_t zr_cobs_encode(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
  if (cap < 1) return 0;
  size_t o = 1, code_at = 0;
  uint8_t code = 1;
  for (size_t i = 0; i < n; i++) {
    if (in[i] == 0) {
      out[code_at] = code;
      code = 1;
      code_at = o++;
      if (o > cap) return 0;
    } else {
      if (o >= cap) return 0;
      out[o++] = in[i];
      code++;
      if (code == 0xFF) {
        out[code_at] = code;
        code = 1;
        code_at = o++;
        if (o > cap) return 0;
      }
    }
  }
  out[code_at] = code;
  return o;
}

size_t zr_cobs_decode(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
  size_t i = 0, o = 0;
  if (n == 0) return 0;
  while (i < n) {
    uint8_t code = in[i++];
    if (code == 0) return 0;
    for (uint8_t k = 1; k < code; k++) {
      if (i >= n || in[i] == 0 || o >= cap) return 0;
      out[o++] = in[i++];
    }
    if (code != 0xFF && i < n) {
      if (o >= cap) return 0;
      out[o++] = 0;
    }
  }
  return o;
}

size_t zr_frame_build(uint8_t type, uint8_t seq, const uint8_t* payload, size_t n, uint8_t* out, size_t cap) {
  uint8_t raw[ZR_MAX_RAW];
  if (n > ZR_MAX_PAYLOAD) return 0;
  raw[0] = type;
  raw[1] = seq;
  if (n) memcpy(raw + 2, payload, n);
  uint16_t c = zr_crc16(raw, n + 2, 0xFFFF);
  raw[n + 2] = (uint8_t)c;
  raw[n + 3] = (uint8_t)(c >> 8);
  size_t e = zr_cobs_encode(raw, n + 4, out, cap ? cap - 1 : 0);
  if (!e) return 0;
  out[e] = 0;
  return e + 1;
}

void zr_rx_init(zr_rx_t* rx) { memset(rx, 0, sizeof *rx); }

bool zr_rx_byte(zr_rx_t* rx, uint8_t b, zr_frame_t* f) {
  if (b != 0) {
    if (rx->n < sizeof rx->enc) rx->enc[rx->n++] = b;
    else rx->overflow = true;
    return false;
  }
  /* the delimiter: one frame (or noise) ends */
  bool ok = false;
  if (rx->n && !rx->overflow) {
    uint8_t raw[ZR_MAX_RAW];
    size_t m = zr_cobs_decode(rx->enc, rx->n, raw, sizeof raw);
    if (m >= 4) {
      uint16_t c = zr_crc16(raw, m - 2, 0xFFFF);
      if ((uint8_t)c == raw[m - 2] && (uint8_t)(c >> 8) == raw[m - 1]) {
        f->type = raw[0];
        f->seq = raw[1];
        f->len = (uint8_t)(m - 4);
        memcpy(f->payload, raw + 2, m - 4);
        ok = true;
      }
    }
    if (!ok) rx->bad++;
  } else if (rx->overflow) {
    rx->bad++;
  }
  rx->n = 0;
  rx->overflow = false;
  return ok;
}
