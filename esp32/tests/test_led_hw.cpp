// The LED write layer (led_write.h), built twice by tests/run.sh: once as Arduino core 3.1+
// (rgbLedWrite) on an S3 board with no RGB_BUILTIN, once as core 2.x (neopixelWrite) on a C3
// board whose RGB_BUILTIN is SOC_GPIO_PIN_COUNT + 8. LED_HW_TAG names the functions.
#include <stdint.h>

void rgbLedWrite(uint8_t pin, uint8_t r, uint8_t g, uint8_t b);     // recording stubs: test_main.cpp
void neopixelWrite(uint8_t pin, uint8_t r, uint8_t g, uint8_t b);
void pinMode(uint8_t pin, uint8_t mode);                            // (1.0.2) the second LED
void digitalWrite(uint8_t pin, uint8_t val);
#define INPUT 0x01
#define OUTPUT 0x03
#define HIGH 0x1
#define LOW 0x0

#if LED_HW_OLD
#  define ESP_ARDUINO_VERSION_MAJOR 2
#  define ESP_ARDUINO_VERSION_MINOR 0
#  define CONFIG_IDF_TARGET_ESP32C3 1
#  define SOC_GPIO_PIN_COUNT 22
#  define RGB_BUILTIN (SOC_GPIO_PIN_COUNT + 8)
#  define FN(x) x##Old
#else
#  define ESP_ARDUINO_VERSION_MAJOR 3
#  define ESP_ARDUINO_VERSION_MINOR 1
#  define CONFIG_IDF_TARGET_ESP32S3 1
#  define FN(x) x##New
#endif

#include "../ZigmonGateway/led_write.h"

static gw::led::Out g_out;
static gw::led::Out2 g_out2;

int FN(ledDefaultPin)() { return gw::led::defaultPin(); }
void FN(ledOut)(int pin, uint8_t r, uint8_t g, uint8_t b) { g_out.write(pin, r, g, b); }
void FN(ledOutForget)() { g_out.forget(); }
void FN(led2Write)(int pin, bool low, bool lit) { g_out2.write(pin, low, lit); }
void FN(led2Level)(int pin, bool high) { g_out2.level(pin, high); }
void FN(led2Release)() { g_out2.release(); }
void FN(led2Hold)(int pin) { g_out2.hold(pin); }
