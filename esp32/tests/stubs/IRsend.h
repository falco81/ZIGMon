// stub: IRremoteESP8266 2.8.x src/IRsend.h: stdAc and IRsend, the parts the ir module uses.
#pragma once
#include "IRremoteESP8266.h"

namespace stdAc {
enum class opmode_t { kOff = -1, kAuto = 0, kCool = 1, kHeat = 2, kDry = 3, kFan = 4, kLastOpmodeEnum = kFan };
enum class fanspeed_t { kAuto = 0, kMin = 1, kLow = 2, kMedium = 3, kHigh = 4, kMax = 5, kMediumHigh = 6,
                        kLastFanspeedEnum = kMediumHigh };
enum class swingv_t { kOff = -1, kAuto = 0, kHighest = 1, kHigh = 2, kMiddle = 3, kLow = 4, kLowest = 5,
                      kUpperMiddle = 6, kLastSwingvEnum = kUpperMiddle };
enum class swingh_t { kOff = -1, kAuto = 0, kLeftMax = 1, kLeft = 2, kMiddle = 3, kRight = 4, kRightMax = 5,
                      kWide = 6, kLastSwinghEnum = kWide };
enum class ac_command_t { kControlCommand = 0, kSensorTempReport, kTimerCommand, kConfigCommand,
                          kLastAcCommandEnum = kConfigCommand };

struct state_t {
  decode_type_t protocol = decode_type_t::UNKNOWN;
  int16_t model = -1;
  bool power = false;
  stdAc::opmode_t mode = stdAc::opmode_t::kOff;
  float degrees = 25;
  bool celsius = true;
  stdAc::fanspeed_t fanspeed = stdAc::fanspeed_t::kAuto;
  stdAc::swingv_t swingv = stdAc::swingv_t::kOff;
  stdAc::swingh_t swingh = stdAc::swingh_t::kOff;
  bool quiet = false;
  bool turbo = false;
  bool econo = false;
  bool light = false;
  bool filter = false;
  bool clean = false;
  bool beep = false;
  int16_t sleep = -1;
  int16_t clock = -1;
  stdAc::ac_command_t command = stdAc::ac_command_t::kControlCommand;
  bool iFeel = false;
  float sensorTemperature = -100.0;
};
}  // namespace stdAc

class IRsend {
 public:
  explicit IRsend(uint16_t IRsendPin, bool inverted = false, bool use_modulation = true);
  void begin();
  void enableIROut(uint32_t freq, uint8_t duty = 50);
  void sendRaw(const uint16_t buf[], const uint16_t len, const uint16_t hz);
  bool send(const decode_type_t type, const uint64_t data, const uint16_t nbits,
            const uint16_t repeat = kNoRepeat);
  bool send(const decode_type_t type, const uint8_t *state, const uint16_t nbytes);
  static uint16_t defaultBits(const decode_type_t protocol);
  static uint16_t minRepeats(const decode_type_t protocol);
};
