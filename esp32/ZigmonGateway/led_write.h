// ZIGMon ESP32 Gateway - writing the addressable (WS2812) RGB LED.
//
// Arduino core for ESP32 3.1+ has rgbLedWrite(pin, r, g, b); 2.x and 3.0.x have
// neopixelWrite(pin, r, g, b) (3.1+ keeps it as a deprecated alias). Which one is used is
// decided at compile time; force it with -DGW_LED_RGBLEDWRITE=0 or =1.
//
// The board's own LED: RGB_BUILTIN (pins_arduino.h; on the core's boards it is
// SOC_GPIO_PIN_COUNT + the GPIO, so digitalWrite() knows it is the RGB LED) and PIN_RGB_LED
// (the plain GPIO). GW_LED_BOARD_PIN is the plain GPIO, or -1 when the board names none.
//
// Header only, in an unnamed namespace: each translation unit gets its own copy (the native
// tests build it against both APIs, with rgbLedWrite/neopixelWrite stubs that record calls).
#pragma once

#if __has_include(<Arduino.h>)
#  include <Arduino.h>
#endif
#include <stdint.h>

#include "core_board.h"
#if __has_include("esp_arduino_version.h")
#  include "esp_arduino_version.h"
#endif

#ifndef GW_LED_RGBLEDWRITE
#  if defined(ESP_ARDUINO_VERSION_MAJOR) && \
      (ESP_ARDUINO_VERSION_MAJOR > 3 || (ESP_ARDUINO_VERSION_MAJOR == 3 && ESP_ARDUINO_VERSION_MINOR >= 1))
#    define GW_LED_RGBLEDWRITE 1
#  else
#    define GW_LED_RGBLEDWRITE 0
#  endif
#endif

#ifndef GW_LED_BOARD_PIN
#  if defined(PIN_RGB_LED)
#    define GW_LED_BOARD_PIN (PIN_RGB_LED)
#  elif defined(RGB_BUILTIN) && defined(SOC_GPIO_PIN_COUNT)
#    define GW_LED_BOARD_PIN ((RGB_BUILTIN) >= (SOC_GPIO_PIN_COUNT) ? (RGB_BUILTIN) - (SOC_GPIO_PIN_COUNT) : (RGB_BUILTIN))
#  elif defined(RGB_BUILTIN)
#    define GW_LED_BOARD_PIN (RGB_BUILTIN)
#  else
#    define GW_LED_BOARD_PIN (-1)
#  endif
#endif

namespace gw {
namespace led {
namespace {

// The default pin of this build: the board's RGB LED, else GPIO 48 on the S3 (the
// ESP32-S3-DevKitC-1 and most N16R8 clones; some use 38), else none. (Ethernet) A board profile
// without a WS2812 (the SLZB-06Mg26U: GPIO 48 switches its PoE power to USB) has none.
inline int defaultPin() {
#if GW_SLZB_U
  return -1;
#endif
  if (GW_LED_BOARD_PIN >= 0) return GW_LED_BOARD_PIN;
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  return 48;
#else
  return -1;
#endif
}

inline void hwWrite(int pin, uint8_t r, uint8_t g, uint8_t b) {
  if (pin < 0) return;
#if GW_IS_WROOM32
  // (1.12.0) the WROOM-32 profile has no WS2812 (and no RGB settings): the RMT driver is left out of its image - its
  // interrupt code would take IRAM, which Wi-Fi and Bluetooth Classic fill on a classic ESP32
  (void)r; (void)g; (void)b;
#elif GW_LED_RGBLEDWRITE
  rgbLedWrite((uint8_t)pin, r, g, b);
#else
  neopixelWrite((uint8_t)pin, r, g, b);
#endif
}

// Writes only what changed; a pin change darkens the old pin first.
class Out {
 public:
  void write(int pin, uint8_t r, uint8_t g, uint8_t b) {
    if (pin != pin_) {
      if (pin_ >= 0) hwWrite(pin_, 0, 0, 0);
      pin_ = pin;
      known_ = false;
    }
    if (pin < 0) return;
    if (known_ && r == r_ && g == g_ && b == b_) return;
    hwWrite(pin, r, g, b);
    r_ = r; g_ = g; b_ = b;
    known_ = true;
  }
  void forget() { known_ = false; }
  int pin() const { return pin_; }

 private:
  int pin_ = -1;
  bool known_ = false;
  uint8_t r_ = 0, g_ = 0, b_ = 0;
};

// (1.0.2) The second LED: a plain GPIO, active-high or active-low. Writes only what changed; a
// pin change releases the old pin (dark, then an input again, as at reset), so a pin that was
// only tried does not stay driven.
class Out2 {
 public:
  void write(int pin, bool activeLow, bool lit) {
    // (1.12.0) a pin shared with the serial console's TX (the WROOM-32 DevKit's LED on GPIO 1): taken only while lit,
    // handed back to UART0 when dark
    if (pin >= 0 && pin == console_) {
      if (pin_ != pin) { release(); pin_ = pin; low_ = activeLow; known_ = false; taken_ = false; }
      low_ = activeLow;
      if (lit && !taken_) {
#if defined(ESP_PLATFORM)
        Serial.flush();
#endif
        digitalWrite((uint8_t)pin, activeLow ? LOW : HIGH);
        pinMode((uint8_t)pin, OUTPUT);
        taken_ = true;
      } else if (lit) {
        digitalWrite((uint8_t)pin, activeLow ? LOW : HIGH);
      } else if (taken_) {
        giveBack(pin);
      }
      lit_ = lit;
      known_ = true;
      return;
    }
    if (pin != pin_ || activeLow != low_) {
      release();
      pin_ = pin;
      low_ = activeLow;
      known_ = false;
      if (pin < 0) return;
      // (1.7.2) the level into the output register first, then the output: a pin that turns output at the
      // register's 0 flashes an active-low LED for a moment
      digitalWrite((uint8_t)pin, lit != activeLow ? HIGH : LOW);
      pinMode((uint8_t)pin, OUTPUT);
    }
    if (pin < 0) return;
    if (known_ && lit == lit_) return;
    digitalWrite((uint8_t)pin, lit != activeLow ? HIGH : LOW);
    lit_ = lit;
    known_ = true;
  }
  // Drives a level as such (the pin finder: either polarity blinks).
  void level(int pin, bool high) {
    if (pin != pin_) {
      release();
      pin_ = pin;
      low_ = false;
      if (pin < 0) return;
      pinMode((uint8_t)pin, OUTPUT);
      known_ = false;
    }
    if (pin < 0) return;
    if (known_ && high == lit_) return;
    digitalWrite((uint8_t)pin, high ? HIGH : LOW);
    lit_ = high;
    known_ = true;
  }
  void release() {
    if (pin_ >= 0 && pin_ == console_) {   // (1.12.0) the console's TX: back to UART0
      if (taken_) giveBack(pin_);
      pin_ = -1;
      known_ = false;
      return;
    }
    if (pin_ >= 0) {
      digitalWrite((uint8_t)pin_, low_ ? HIGH : LOW);
      // (1.7.0) the board's own LED is never let go: on the SLZB-06Mg26U its GPIO 45/46 are strapping
      // pins with a pull-down at reset, and its LEDs are active low, so an input there lights the LED
      if (pin_ != hold_) pinMode((uint8_t)pin_, INPUT);
    }
    pin_ = -1;
    known_ = false;
  }
  // (1.7.0) The board's own LED on this pin: release() keeps it an output, dark.
  void hold(int pin) { hold_ = pin; }
  // (1.12.0) This pin is UART0 TX: write() drives it only while lit (see above).
  void shareConsole(int pin) { console_ = pin; }
  int pin() const { return pin_; }

 private:
  void giveBack(int pin) {
    digitalWrite((uint8_t)pin, low_ ? HIGH : LOW);
#if defined(ESP_PLATFORM) && GW_IS_WROOM32   // (a classic ESP32: Serial is UART0, never USB CDC)
    Serial.setPins(-1, (int8_t)pin);   // UART0's TX on it again (-1: RX stays where it is)
#endif
    taken_ = false;
  }
  int hold_ = -1;
  int console_ = -1;
  bool taken_ = false;
  int pin_ = -1;
  bool low_ = false, lit_ = false, known_ = false;
};

}  // namespace
}  // namespace led
}  // namespace gw
