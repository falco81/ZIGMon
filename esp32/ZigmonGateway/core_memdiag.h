// ZIGMon ESP32 Gateway - where the RAM goes (1.0.2).
//
// Internal RAM (~320 KB usable on an ESP32-S3) is shared by Wi-Fi, lwIP, the BLE controller and
// NimBLE, every task's stack and mbedTLS. Each TLS session (the web server's incoming ones and the
// outgoing call to the Yeelock cloud) needs ~35-40 KB, most of it two record buffers of 16 KB
// that mbedtls_ssl_setup() allocates in one go: when they don't fit, it fails with -0x7F00
// (MBEDTLS_ERR_SSL_ALLOC_FAILED). With PSRAM, begin() moves mbedTLS's allocations there.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

namespace gw {
namespace mem {

struct Stats {
  uint32_t intFree;       // internal RAM free now
  uint32_t intLargest;    // the largest internal block (what one allocation can get)
  uint32_t intMin;        // internal free, the lowest since boot
  uint32_t psramFree;
  uint32_t psramTotal;
  uint32_t psramLargest;
  uint32_t heapMin;       // ESP.getMinFreeHeap(): all heaps, the lowest since boot
};

// First thing in setup(): routes mbedTLS's calloc/free to PSRAM (then internal) when the core's
// mbedTLS is built with MBEDTLS_PLATFORM_MEMORY and the board has PSRAM.
void begin();
bool tlsInPsram();
const char* tlsAllocator();   // "PSRAM first", "internal (the core's default)", ...

Stats stats();
// One log line: internal free / largest block (and PSRAM free), tagged with where it was taken.
void log(const char* tag, const char* where);
// Warns (log + System page) when internal RAM is below the thresholds. Returns true if OK.
bool selfCheck(const char* where);
const char* warning();        // "" when fine

// Our tasks' unused stack (high-water marks), for `mem` and the System page.
void registerTask(const char* name, void* handle);   // TaskHandle_t
void tasks(JsonArray out);
void print(Print& p);
void toJson(JsonObject o);

}  // namespace mem
}  // namespace gw
