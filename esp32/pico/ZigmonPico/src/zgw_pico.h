// (Pico) The ESP32 Arduino core and ESP-IDF as the gateway uses them, on arduino-pico (RP2350, FreeRTOS SMP).
// gw_config.h includes this first on the Pico, so every file sees the same names: FreeRTOS with ESP-IDF's
// conventions (stack sizes in bytes, pinned tasks, portMUX critical sections), ESP, log_*, the ESP Arduino extras.
#pragma once
#if defined(ARDUINO_ARCH_RP2040)
#include <Arduino.h>
#include <FreeRTOS.h>
#include <task.h>
#include <semphr.h>
#include <queue.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#include "esp_idf_version.h"
#include "esp_arduino_version.h"
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif
// ESP-IDF counts a task's stack in bytes, FreeRTOS in words: the gateway's numbers are bytes
BaseType_t zgwTaskCreate(TaskFunction_t fn, const char* name, uint32_t stackBytes, void* param, UBaseType_t prio,
                         TaskHandle_t* created, BaseType_t core);
UBaseType_t zgwStackHighWater(TaskHandle_t t);   // bytes
#ifdef __cplusplus
}
#endif
#define xTaskCreatePinnedToCore(fn, name, stack, param, prio, created, core) \
  zgwTaskCreate((fn), (name), (stack), (param), (prio), (created), (core))
#undef xTaskCreate
#define xTaskCreate(fn, name, stack, param, prio, created) \
  zgwTaskCreate((fn), (name), (stack), (param), (prio), (created), -1)
#define xTaskCreateWithCaps(fn, name, stack, param, prio, created, caps) \
  zgwTaskCreate((fn), (name), (stack), (param), (prio), (created), -1)
#define vTaskDeleteWithCaps(t) vTaskDelete(t)
#define uxTaskGetStackHighWaterMark(t) zgwStackHighWater(t)
#ifndef tskNO_AFFINITY
#define tskNO_AFFINITY -1
#endif
// portMUX critical sections (ESP-IDF's spinlocks): a FreeRTOS critical section on the RP2350
typedef struct { volatile uint32_t owner; uint32_t count; } portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED {0, 0}
// (FreeRTOS's own portENTER_CRITICAL() takes no argument: one macro for both, the SMP kernel's critical section)
#undef portENTER_CRITICAL
#undef portEXIT_CRITICAL
#define portENTER_CRITICAL(...) vTaskEnterCritical()
#define portEXIT_CRITICAL(...) vTaskExitCritical()
#define portENTER_CRITICAL_ISR(...) vTaskEnterCritical()
#define portEXIT_CRITICAL_ISR(...) vTaskExitCritical()
#ifdef __cplusplus
extern "C" BaseType_t xPortInIsrContext(void);
#endif
#ifndef IRAM_ATTR
#define IRAM_ATTR
#endif
#ifndef DRAM_ATTR
#define DRAM_ATTR
#endif
#ifndef EXT_RAM_BSS_ATTR
#define EXT_RAM_BSS_ATTR
#endif
#ifndef RTC_NOINIT_ATTR
#define RTC_NOINIT_ATTR __attribute__((section(".uninitialized_data")))
#endif

#ifdef __cplusplus
// ESP's class, as the ESP32 core has it (the parts the gateway calls)
typedef enum { FM_QIO = 0x00, FM_QOUT = 0x01, FM_DIO = 0x02, FM_DOUT = 0x03, FM_FAST_READ = 0x04, FM_SLOW_READ = 0x05,
               FM_UNKNOWN = 0xff } FlashMode_t;
class EspClass {
 public:
  void restart();
  uint32_t getFreeHeap();
  uint32_t getHeapSize();
  uint32_t getMinFreeHeap();
  uint32_t getMaxAllocHeap();
  uint32_t getFlashChipSize();
  uint32_t getFlashChipSpeed();
  FlashMode_t getFlashChipMode();
  uint32_t getPsramSize() { return 0; }
  uint32_t getFreePsram() { return 0; }
  uint32_t getMaxAllocPsram() { return 0; }
  uint32_t getMinFreePsram() { return 0; }
  const char* getSdkVersion();
  const char* getChipModel() { return "RP2350"; }
  uint8_t getChipRevision();
  uint8_t getChipCores() { return 2; }
  uint32_t getCpuFreqMHz();
  uint64_t getEfuseMac();
  uint32_t getSketchSize();
  uint32_t getFreeSketchSpace();
};
extern EspClass ESP;
#endif

// the ESP32 core's extras
#ifdef __cplusplus
extern "C" {
#endif
uint32_t analogReadMilliVolts(uint8_t pin);
float temperatureRead(void);
bool psramFound(void);
#ifdef __cplusplus
}
#endif
#ifdef __cplusplus
bool ledcAttach(uint8_t pin, uint32_t freq, uint8_t resolution);
bool ledcWrite(uint8_t pin, uint32_t duty);
bool ledcDetach(uint8_t pin);
void attachInterruptArg(uint8_t pin, void (*userFunc)(void*), void* arg, int mode);
void configTzTime(const char* tz, const char* server1, const char* server2 = nullptr, const char* server3 = nullptr);
#endif
#define log_e(fmt, ...) ((void)0)
#define log_w(fmt, ...) ((void)0)
#define log_i(fmt, ...) ((void)0)
#define log_d(fmt, ...) ((void)0)
#define log_v(fmt, ...) ((void)0)
#endif  // ARDUINO_ARCH_RP2040

// ---- (Pico) the ESP32 core's network classes, by their ESP names (zgw_wifi.h, zgw_client.h) ----------------------
#if defined(ARDUINO_ARCH_RP2040) && defined(__cplusplus)
#include <WiFi.h>
#undef configTime
void configTime(long gmtOffset_sec, int daylightOffset_sec, const char* server1, const char* server2 = nullptr,
                const char* server3 = nullptr);
#include "zgw_wifi.h"
#include "zgw_client.h"
#define WiFi ZgwWiFi
#define WiFiClient ZgwWiFiClient
#define WiFiClientSecure ZgwWiFiClientSecure
#endif
// (Pico) the USB console with "\r\n" line ends (zgw_console.h)
#if defined(ARDUINO_ARCH_RP2040) && defined(__cplusplus)
#include "zgw_console.h"
#define Serial gwConsole
#endif
#if defined(ARDUINO_ARCH_RP2040)
#ifndef OUTPUT_OPEN_DRAIN
#define OUTPUT_OPEN_DRAIN OUTPUT_OPENDRAIN
#endif
#endif
