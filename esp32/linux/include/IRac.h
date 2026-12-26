// stub: IRremoteESP8266 2.8.x src/IRac.h, the parts the ir module uses.
#pragma once
#include "IRremoteESP8266.h"
#include "IRsend.h"

class IRac {
 public:
  explicit IRac(const uint16_t pin, const bool inverted = false, const bool use_modulation = true);
  static bool isProtocolSupported(const decode_type_t protocol);
  bool sendAc(const stdAc::state_t desired, const stdAc::state_t *prev = NULL);
  bool sendAc(void);
  stdAc::state_t next;
};
