// stub: IRremoteESP8266 2.8.x src/IRrecv.h: decode_results and IRrecv, the parts the ir module uses.
#pragma once
#include "IRremoteESP8266.h"

const uint16_t kRawTick = 2;          // rawbuf[] counts in 2 µs ticks
const uint16_t kRawBuf = 100;
const uint8_t kTimeoutMs = 15;
const uint8_t kTolerance = 25;
#if defined(ESP32)
const uint8_t kDefaultESP32Timer = 3;
#endif

class decode_results {
 public:
  decode_type_t decode_type;
  union {
    struct {
      uint64_t value;
      uint32_t address;
      uint32_t command;
    };
    uint8_t state[kStateSizeMax];
  };
  uint16_t bits;
  volatile uint16_t *rawbuf;
  uint16_t rawlen;
  bool overflow;
  bool repeat;
};

struct irparams_t;

class IRrecv {
 public:
#if defined(ESP32)
  explicit IRrecv(const uint16_t recvpin, const uint16_t bufsize = kRawBuf, const uint8_t timeout = kTimeoutMs,
                  const bool save_buffer = false, const uint8_t timer_num = kDefaultESP32Timer);
#else
  explicit IRrecv(const uint16_t recvpin, const uint16_t bufsize = kRawBuf, const uint8_t timeout = kTimeoutMs,
                  const bool save_buffer = false);
#endif
  ~IRrecv();
  void setTolerance(const uint8_t percent = kTolerance);
  uint8_t getTolerance();
  bool decode(decode_results *results, irparams_t *save = NULL, uint8_t max_skip = 0, uint16_t noise_floor = 0);
  void enableIRIn(const bool pullup = false);
  void disableIRIn();
  void pause();
  void resume();
  uint16_t getBufSize();
  void setUnknownThreshold(const uint16_t length);
};
