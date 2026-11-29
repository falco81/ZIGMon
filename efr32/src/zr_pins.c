/* ZIGMon radio - pin discovery (see zr_pins.h). */
#include "zr_pins.h"

uint32_t zr_pins_role_hz(int role) {
  switch (role) {
    case ZR_ROLE_RX: return ZR_DISC_HZ_RX;
    case ZR_ROLE_TX: return ZR_DISC_HZ_TX;
    case ZR_ROLE_CTS: return ZR_DISC_HZ_CTS;
    case ZR_ROLE_RTS: return ZR_DISC_HZ_RTS;
    default: return 0;
  }
}

bool zr_pins_classify(const uint8_t* ids, const uint16_t* counts, int n, uint16_t window_ms, uint8_t roles[ZR_ROLES]) {
  for (int r = 0; r < ZR_ROLES; r++) {
    uint32_t want = 2u * zr_pins_role_hz(r) * window_ms / 1000u;
    uint32_t lo = want * 7u / 10u, hi = want * 13u / 10u;
    int found = -1, hits = 0;
    for (int i = 0; i < n; i++)
      if (counts[i] >= lo && counts[i] <= hi) {
        found = i;
        hits++;
      }
    roles[r] = hits == 1 ? ids[found] : ZR_PIN_NONE;
  }
  /* a pin can only be one line */
  for (int a = 0; a < ZR_ROLES; a++)
    for (int b = a + 1; b < ZR_ROLES; b++)
      if (roles[a] != ZR_PIN_NONE && roles[a] == roles[b]) roles[a] = roles[b] = ZR_PIN_NONE;
  return roles[ZR_ROLE_RX] != ZR_PIN_NONE && roles[ZR_ROLE_TX] != ZR_PIN_NONE;
}
