// ZIGMon ESP32 Gateway - where the RAM goes (see core_memdiag.h).
#include "core_memdiag.h"

#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#if __has_include("mbedtls/platform.h")
#  include "mbedtls/platform.h"   // pulls in the core's mbedTLS configuration
#endif

#include "core_log.h"
#include "core_mem.h"
#include "core_util.h"
#include "gw_config.h"

namespace gw {
namespace mem {

static bool g_tlsPsram = false;
static const char* g_tlsAlloc = "internal (the core's default)";
static char g_warn[160];

// ---- mbedTLS to PSRAM ---------------------------------------------------------------------------
// mbedtls_platform_set_calloc_free() exists when the library is built with MBEDTLS_PLATFORM_MEMORY
// and without fixed calloc/free macros. ESP-IDF builds it that way unless
// CONFIG_MBEDTLS_DEFAULT_MEM_ALLOC is chosen; Arduino-ESP32 3.x picks "internal" memory, which is
// why the TLS sessions compete with Wi-Fi and BLE for internal RAM.
#if defined(MBEDTLS_PLATFORM_MEMORY) && \
    !(defined(MBEDTLS_PLATFORM_CALLOC_MACRO) && defined(MBEDTLS_PLATFORM_FREE_MACRO))
#  define GW_TLS_ALLOC_HOOK 1
static void* tlsCalloc(size_t n, size_t size) {
  if (size && n > SIZE_MAX / size) return nullptr;
  // PSRAM first (the 16 KB record buffers, the certificate chain), internal when it is full.
  void* p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  return p;
}
// Frees memory from either allocator: also what the default allocator handed out before begin().
static void tlsFree(void* p) { heap_caps_free(p); }
#else
#  define GW_TLS_ALLOC_HOOK 0
#endif

void begin() {
#if GW_TLS_ALLOC_HOOK
  if (havePsram()) {
    if (mbedtls_platform_set_calloc_free(tlsCalloc, tlsFree) == 0) {
      g_tlsPsram = true;
      g_tlsAlloc = "PSRAM first, then internal";
    } else {
      g_tlsAlloc = "internal (mbedtls_platform_set_calloc_free refused)";
    }
  } else {
    g_tlsAlloc = "internal (no PSRAM on this board)";
  }
#else
  g_tlsAlloc = "internal (this core's mbedTLS has no MBEDTLS_PLATFORM_MEMORY)";
#endif
}

bool tlsInPsram() { return g_tlsPsram; }
const char* tlsAllocator() { return g_tlsAlloc; }

Stats stats() {
  Stats s;
  const uint32_t INT = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  s.intFree = (uint32_t)heap_caps_get_free_size(INT);
  s.intLargest = (uint32_t)heap_caps_get_largest_free_block(INT);
  s.intMin = (uint32_t)heap_caps_get_minimum_free_size(INT);
  s.psramTotal = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
  s.psramFree = s.psramTotal ? (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM) : 0;
  s.psramLargest = s.psramTotal ? (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) : 0;
  s.heapMin = (uint32_t)ESP.getMinFreeHeap();
  return s;
}

void log(const char* tag, const char* where) {
  Stats s = stats();
  if (s.psramTotal)
    LOGI(tag, "mem %s: internal %lu KB free, largest %lu KB, min %lu KB; PSRAM %lu KB free",
         where, (unsigned long)(s.intFree / 1024), (unsigned long)(s.intLargest / 1024),
         (unsigned long)(s.intMin / 1024), (unsigned long)(s.psramFree / 1024));
  else
    LOGI(tag, "mem %s: internal %lu KB free, largest %lu KB, min %lu KB", where,
         (unsigned long)(s.intFree / 1024), (unsigned long)(s.intLargest / 1024),
         (unsigned long)(s.intMin / 1024));
}

bool selfCheck(const char* where) {
  Stats s = stats();
  // A TLS session needs ~40 KB in internal RAM unless mbedTLS uses PSRAM; Wi-Fi and lwIP need
  // some internal RAM anyway (their buffers are internal-only).
  uint32_t needFree = g_tlsPsram ? GW_MEM_WARN_FREE : GW_MEM_WARN_FREE + 40 * 1024;
  uint32_t needBlock = g_tlsPsram ? GW_MEM_WARN_BLOCK : 20 * 1024;
  if (s.intFree >= needFree && s.intLargest >= needBlock) return true;
  snprintf(g_warn, sizeof g_warn, "low internal RAM %s: %lu KB free, largest block %lu KB (TLS: %s)", where,
           (unsigned long)(s.intFree / 1024), (unsigned long)(s.intLargest / 1024),
           g_tlsPsram ? "PSRAM" : "internal RAM");
  LOGW("mem", "%s", g_warn);
  return false;
}

const char* warning() { return g_warn; }

// ---- task stacks --------------------------------------------------------------------------------

struct TaskRef {
  const char* name;
  TaskHandle_t h;
};
static TaskRef g_tasks[8];
static size_t g_nTasks = 0;

void registerTask(const char* name, void* handle) {
  for (size_t i = 0; i < g_nTasks; i++)
    if (strcmp(g_tasks[i].name, name) == 0) { g_tasks[i].h = (TaskHandle_t)handle; return; }
  if (g_nTasks < sizeof g_tasks / sizeof g_tasks[0]) g_tasks[g_nTasks++] = {name, (TaskHandle_t)handle};
}

// Tasks of the core and of ESP-IDF, found by name (INCLUDE_xTaskGetHandle is on in ESP-IDF).
static const char* const kSystemTasks[] = {"loopTask", "httpd", "nimble_host"};

struct TaskLine {
  const char* name;
  uint32_t freeBytes;  // the stack's high-water mark: never used so far
};

static size_t collect(TaskLine* out, size_t cap) {
  size_t n = 0;
  for (size_t i = 0; i < g_nTasks && n < cap; i++)
    if (g_tasks[i].h) out[n++] = {g_tasks[i].name, (uint32_t)uxTaskGetStackHighWaterMark(g_tasks[i].h)};
  for (const char* name : kSystemTasks) {
    if (n >= cap) break;
    TaskHandle_t h = xTaskGetHandle(name);
    if (h) out[n++] = {name, (uint32_t)uxTaskGetStackHighWaterMark(h)};
  }
  return n;
}

void tasks(JsonArray out) {
  TaskLine t[12];
  size_t n = collect(t, 12);
  for (size_t i = 0; i < n; i++) {
    JsonObject o = out.add<JsonObject>();
    o["name"] = t[i].name;
    o["free"] = t[i].freeBytes;
  }
}

void toJson(JsonObject o) {
  Stats s = stats();
  o["int_total"] = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  o["int_free"] = s.intFree;
  o["int_largest"] = s.intLargest;
  o["int_min"] = s.intMin;
  o["psram_free"] = s.psramFree;
  o["psram_total"] = s.psramTotal;
  o["psram_largest"] = s.psramLargest;
  o["heap_min"] = s.heapMin;
  o["tls_psram"] = g_tlsPsram;
  o["tls_alloc"] = g_tlsAlloc;
  o["warning"] = g_warn;
  tasks(o["tasks"].to<JsonArray>());
}

void print(Print& p) {
  Stats s = stats();
  p.printf("  internal  %6lu KB free, largest block %lu KB, lowest since boot %lu KB\n",
           (unsigned long)(s.intFree / 1024), (unsigned long)(s.intLargest / 1024), (unsigned long)(s.intMin / 1024));
  if (s.psramTotal)
    p.printf("  PSRAM     %6lu KB free of %lu KB, largest block %lu KB\n", (unsigned long)(s.psramFree / 1024),
             (unsigned long)(s.psramTotal / 1024), (unsigned long)(s.psramLargest / 1024));
  else
    p.println("  PSRAM     none (in the Arduino IDE: Tools > PSRAM > OPI PSRAM for an N16R8)");
  p.printf("  all heaps lowest since boot %lu KB\n", (unsigned long)(s.heapMin / 1024));
  p.printf("  mbedTLS   %s\n", g_tlsAlloc);
  if (g_warn[0]) p.printf("  WARNING   %s\n", g_warn);
  TaskLine t[12];
  size_t n = collect(t, 12);
  if (n) {
    p.print("  stacks (never used so far):");
    for (size_t i = 0; i < n; i++) p.printf(" %s %lu B%s", t[i].name, (unsigned long)t[i].freeBytes, i + 1 < n ? "," : "");
    p.println();
  }
}

}  // namespace mem
}  // namespace gw
