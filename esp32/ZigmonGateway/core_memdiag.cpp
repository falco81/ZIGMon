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
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"
#include <string.h>
#ifndef configMAX_TASK_NAME_LEN
#  define configMAX_TASK_NAME_LEN 16
#endif

#if GW_IS_PICO
extern volatile uint32_t g_gwPicoHttpsStackLow;   // httpd.cpp
#endif

namespace gw {
namespace mem {

static bool g_tlsPsram = false;
static const char* g_tlsAlloc = "internal (the core's default)";
static char g_warn[200];

// (1.3.0) the lowest point the banner names, and the samples over time
static char g_lowWhere[40] = "";
static uint32_t g_lowFree = 0, g_lowLargest = 0, g_lowAt = 0;   // g_lowAt: monoS(), 0 = never low
static bool g_lowNow = false;
static memwatch::Watch g_watch;
static memwatch::Costs g_costs;
static uint32_t g_lastSample = 0;
static bool g_declineLogged = false;

// ---- (1.3.0) failed allocations -------------------------------------------------------------------------
// Called by the heap on any failed heap_caps_*alloc (also our own PSRAM-first attempts that then fall
// back to internal RAM: those count apart, as "PSRAM"). In the allocating task: no locks, no allocation.
static volatile uint32_t g_failInt = 0, g_failPsram = 0, g_failLogged = 0;
static volatile uint32_t g_failSize = 0, g_failCaps = 0, g_failAt = 0;
static char g_failTask[16] = "";

static void onAllocFailed(size_t size, uint32_t caps, const char* fn) {
  (void)fn;
  if ((caps & MALLOC_CAP_SPIRAM) && !(caps & MALLOC_CAP_INTERNAL)) {
    g_failPsram = g_failPsram + 1;
    return;
  }
  g_failSize = (uint32_t)size;
  g_failCaps = caps;
  g_failAt = monoS();
  const char* t = xPortInIsrContext() ? "an interrupt" : pcTaskGetName(nullptr);
  copyStr(g_failTask, sizeof g_failTask, t ? t : "?");
  g_failInt = g_failInt + 1;
}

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

// ---- (1.12.2) boards without PSRAM: the HTTPS sessions' record buffers kept from the start ----------
// A TLS session takes two record buffers of about 16.7 KB each (MBEDTLS_SSL_MAX_CONTENT_LEN is 16384 in
// the core's precompiled mbedTLS). Taken from the heap while the gateway runs, they rarely find a free
// block that big once Wi-Fi and the modules have cut the heap up: the session then fails and the browser
// or ZIGMon sees "connection reset". So they are taken here, first thing, while the heap is in one piece,
// and handed to mbedTLS for each new session: one session (the buffers of two left Wi-Fi 1 KB on the
// hardware); another connection closes the idle one (lru_purge). Everything else stays on the heap.
static constexpr size_t TLS_SLOT = 16800;       // one record buffer (16 717 B on this core), rounded up
static constexpr size_t TLS_SLOT_MIN = 16000;   // smaller requests are not record buffers
#if GW_IS_PICO
// (Pico) 520 KB of SRAM, about 265 KB free with Wi-Fi and the server up: three sessions - ZIGMon's two kept connections
// and one for a browser (more wait for the least recently used to close). Its Mbed TLS sends in 4 KB records (MBEDTLS_SSL_OUT_CONTENT_LEN, zgw_pico_mbedtls.h), so a
// session takes one 16.7 KB buffer (the incoming records); the outgoing one, the context and the connection's task stack
// (16 KB) come from the heap - about 40 KB a session in all.
static constexpr int TLS_SLOTS_MAX = 3;   // (test-4) four did not fit: about 46 KB a session in use, 69 KB left with two
static constexpr int TLS_SLOTS_PER_SESSION = 1;
#else
static constexpr int TLS_SLOTS_MAX = 2;   // one session: two did not fit beside Wi-Fi (1 KB left)
static constexpr int TLS_SLOTS_PER_SESSION = 2;
#endif
static void* g_slot[TLS_SLOTS_MAX];
static bool g_slotUsed[TLS_SLOTS_MAX];
static int g_slots = 0;
static portMUX_TYPE g_slotMux = portMUX_INITIALIZER_UNLOCKED;

static void* poolCalloc(size_t n, size_t size) {
  if (size && n > SIZE_MAX / size) return nullptr;
  size_t t = n * size;
  if (t >= TLS_SLOT_MIN && t <= TLS_SLOT) {
    void* got = nullptr;
    portENTER_CRITICAL(&g_slotMux);
    for (int i = 0; i < g_slots; i++)
      if (!g_slotUsed[i]) {
        g_slotUsed[i] = true;
        got = g_slot[i];
        break;
      }
    portEXIT_CRITICAL(&g_slotMux);
    if (got) {
      memset(got, 0, t);
      return got;
    }
  }
  return heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

static void poolFree(void* p) {
  if (!p) return;
  portENTER_CRITICAL(&g_slotMux);
  for (int i = 0; i < g_slots; i++)
    if (g_slot[i] == p) {
      g_slotUsed[i] = false;
      portEXIT_CRITICAL(&g_slotMux);
      return;
    }
  portEXIT_CRITICAL(&g_slotMux);
  heap_caps_free(p);
}

static void poolBegin() {
  for (int i = 0; i < TLS_SLOTS_MAX; i++) {
    void* p = heap_caps_malloc(TLS_SLOT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) break;
    g_slot[g_slots++] = p;
  }
  g_slots -= g_slots % TLS_SLOTS_PER_SESSION;   // whole sessions only
  if (g_slots && mbedtls_platform_set_calloc_free(poolCalloc, poolFree) == 0) {
    static char what[96];
    snprintf(what, sizeof what, "internal, record buffers for %d HTTPS session%s kept from the start (no PSRAM)",
             g_slots / TLS_SLOTS_PER_SESSION, g_slots == TLS_SLOTS_PER_SESSION ? "" : "s");
    g_tlsAlloc = what;
    return;
  }
  for (int i = 0; i < g_slots; i++) heap_caps_free(g_slot[i]);
  g_slots = 0;
  g_tlsAlloc = "internal (no PSRAM on this board)";
}
#else
#  define GW_TLS_ALLOC_HOOK 0
#endif

void begin() {
  heap_caps_register_failed_alloc_callback(onAllocFailed);
#if GW_TLS_ALLOC_HOOK
  if (havePsram()) {
    if (mbedtls_platform_set_calloc_free(tlsCalloc, tlsFree) == 0) {
      g_tlsPsram = true;
      g_tlsAlloc = "PSRAM first, then internal";
    } else {
      g_tlsAlloc = "internal (mbedtls_platform_set_calloc_free refused)";
    }
  } else {
    poolBegin();
  }
#else
  g_tlsAlloc = "internal (this core's mbedTLS has no MBEDTLS_PLATFORM_MEMORY)";
#endif
}

void afterBoot() {
  // Small allocations stay internal (the core's drivers' control blocks); a String body, a vector,
  // a NimBLE-Arduino object list, a frame of the W5500 go to PSRAM: internal RAM stays in one piece.
  size_t t = mallocToPsramAbove(GW_MALLOC_PSRAM_ABOVE);
  if (havePsram() && !GW_IS_LINUX) LOGI("mem", "malloc() above %u bytes: PSRAM first", (unsigned)t);
}

bool tlsInPsram() { return g_tlsPsram; }
#if GW_TLS_ALLOC_HOOK
int tlsSessionsKept() { return g_slots / TLS_SLOTS_PER_SESSION; }
int tlsSessionsInUse() {
  int n = 0;
  portENTER_CRITICAL(&g_slotMux);
  for (int i = 0; i < g_slots; i++) n += g_slotUsed[i] ? 1 : 0;
  portEXIT_CRITICAL(&g_slotMux);
  return (n + TLS_SLOTS_PER_SESSION - 1) / TLS_SLOTS_PER_SESSION;
}
#else
int tlsSessionsKept() { return 0; }
int tlsSessionsInUse() { return 0; }
#endif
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
#if GW_IS_LINUX
  // (Pi) one pool: Linux's (MemAvailable of MemTotal)
  LOGI(tag, "mem %s: RAM %lu MB available of %lu MB", where, (unsigned long)(s.intFree / 1048576),
       (unsigned long)(heap_caps_get_total_size(MALLOC_CAP_8BIT) / 1048576));
  return;
#endif
  if (s.psramTotal)
    LOGI(tag, "mem %s: internal %lu KB free, largest %lu KB, min %lu KB; PSRAM %lu KB free",
         where, (unsigned long)(s.intFree / 1024), (unsigned long)(s.intLargest / 1024),
         (unsigned long)(s.intMin / 1024), (unsigned long)(s.psramFree / 1024));
  else
    LOGI(tag, "mem %s: internal %lu KB free, largest %lu KB, min %lu KB", where,
         (unsigned long)(s.intFree / 1024), (unsigned long)(s.intLargest / 1024),
         (unsigned long)(s.intMin / 1024));
}

// The banner from what is known: low now, or the last low point and now.
static void renewBanner(const Stats& s) {
  if (g_lowNow) {
    memwatch::bannerText(g_warn, sizeof g_warn, true, g_lowWhere, s.intFree, s.intLargest, g_tlsPsram, 0, s.intFree, s.intLargest);
  } else if (g_lowAt) {
    memwatch::bannerText(g_warn, sizeof g_warn, false, g_lowWhere, g_lowFree, g_lowLargest, g_tlsPsram, monoS() - g_lowAt,
                         s.intFree, s.intLargest);
  } else {
    g_warn[0] = 0;
  }
}

static bool check(const char* where, const Stats& s, bool logIt) {
  bool low = memwatch::low(s.intFree, s.intLargest, g_tlsPsram || tlsSessionsKept() > 0);
  if (low) {
    // the lowest point is what the banner keeps naming
    if (!g_lowAt || s.intFree < g_lowFree) {
      copyStr(g_lowWhere, sizeof g_lowWhere, where);
      g_lowFree = s.intFree;
      g_lowLargest = s.intLargest;
      g_lowAt = monoS();
    }
    if (logIt || !g_lowNow)
      LOGW("mem", "low internal RAM %s: %lu KB free, largest block %lu KB (TLS: %s)", where,
           (unsigned long)(s.intFree / 1024), (unsigned long)(s.intLargest / 1024),
           g_tlsPsram ? "PSRAM" : tlsSessionsKept() ? "buffers kept" : "internal RAM");
  } else if (g_lowNow) {
    LOGI("mem", "internal RAM back: %lu KB free, largest block %lu KB", (unsigned long)(s.intFree / 1024),
         (unsigned long)(s.intLargest / 1024));
  }
  g_lowNow = low;
  renewBanner(s);
  return !low;
}

bool selfCheck(const char* where) { return check(where, stats(), true); }

const char* warning() { return g_warn; }

void loop() {
  uint32_t now = monoS();
  if (g_lastSample && now - g_lastSample < 5) return;
  g_lastSample = now;
  Stats s = stats();
  g_watch.sample(now, s.intFree, s.intLargest);
  check("while running", s, false);
  uint32_t f = g_failInt;
  if (f != g_failLogged) {
    g_failLogged = f;
    LOGW("mem", "an allocation of %lu bytes failed in task %s (internal RAM: %lu KB free, largest block %lu KB; %lu failed "
         "so far)", (unsigned long)g_failSize, g_failTask, (unsigned long)(s.intFree / 1024),
         (unsigned long)(s.intLargest / 1024), (unsigned long)f);
  }
  uint32_t perHour = 0;
  if (!g_declineLogged && g_watch.declining(6, 12 * 1024, &perHour)) {
    g_declineLogged = true;
    LOGW("mem", "internal RAM has fallen for 6 hours in a row (about %lu KB an hour): see System > Memory",
         (unsigned long)(perHour / 1024));
  }
}

// ---- what a start takes ---------------------------------------------------------------------------------

uint32_t costBefore() { return (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }

void costAfter(uint8_t cost, uint32_t before) {
  uint32_t after = costBefore();
  g_costs.note(cost, before, after);
  if (after < before)
    LOGI("mem", "%s took %lu KB of internal RAM (%lu KB free now)", memwatch::costName(cost),
         (unsigned long)((before - after) / 1024), (unsigned long)(after / 1024));
}

uint32_t costOf(uint8_t cost) { return g_costs.of(cost); }

bool fits(uint8_t cost, uint32_t extraBytes, char* why, size_t cap) {
  uint32_t freeB = costBefore();
  uint32_t need = g_costs.of(cost) + extraBytes;
  if (!memwatch::shortBy(freeB, need)) return true;
  memwatch::shortText(why, cap, memwatch::costName(cost), freeB, need);
  LOGW("mem", "%s", why);
  return false;
}

// ---- task stacks --------------------------------------------------------------------------------

struct TaskRef {
  const char* name;
  TaskHandle_t h;
};
static TaskRef g_tasks[10];
static size_t g_nTasks = 0;

void registerTask(const char* name, void* handle) {
  for (size_t i = 0; i < g_nTasks; i++)
    if (strcmp(g_tasks[i].name, name) == 0) { g_tasks[i].h = (TaskHandle_t)handle; return; }
  if (g_nTasks < sizeof g_tasks / sizeof g_tasks[0]) g_tasks[g_nTasks++] = {name, (TaskHandle_t)handle};
}

// Tasks of the core and of ESP-IDF, found by name (INCLUDE_xTaskGetHandle is on in ESP-IDF).
// (1.3.0) also the modules' own (when running) and ESP-IDF's network tasks
static const char* const kSystemTasks[] = {"loopTask", "main", "wdfeed", "httpd", "nimble_host", "efr32", "gw_wsniff", "gw_hid", "gw_bproxy",
                                           "gw_github", "tiT", "w5500_tsk", "sys_evt"};
static const size_t MAX_LINES = 20;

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
    bool dup = false;
    for (size_t i = 0; i < n && !dup; i++) dup = strcmp(out[i].name, name) == 0;
    if (dup) continue;
    // (Pico) FreeRTOS asserts on a name longer than its configMAX_TASK_NAME_LEN - 1 (arduino-pico: 9): "nimble_host"
    // stopped the gateway with interrupts off (`mem`, the System page) - such a name is no task there anyway
    if (strlen(name) >= configMAX_TASK_NAME_LEN) continue;
    TaskHandle_t h = xTaskGetHandle(name);
    if (h) out[n++] = {name, (uint32_t)uxTaskGetStackHighWaterMark(h)};
  }
  return n;
}

void tasks(JsonArray out) {
  TaskLine t[MAX_LINES];
  size_t n = collect(t, MAX_LINES);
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
  o["tls_kept"] = tlsSessionsKept();          // (1.12.2) sessions whose record buffers are kept (no PSRAM)
  o["tls_in_use"] = tlsSessionsInUse();
  o["malloc_psram_above"] = havePsram() ? (uint32_t)mallocThreshold() : 0;
  o["warning"] = g_warn;
  o["low_now"] = g_lowNow;
  // (1.3.0) the lowest sample and when (uptime s), the minimum of each hour (oldest first)
  if (g_watch.any()) {
    JsonObject l = o["lowest"].to<JsonObject>();
    l["free"] = g_watch.lowFree();
    l["free_at"] = g_watch.lowFreeAt();
    l["largest"] = g_watch.lowLargest();
    l["largest_at"] = g_watch.lowLargestAt();
    uint32_t f[memwatch::Watch::HOURS], b[memwatch::Watch::HOURS];
    size_t n = g_watch.hours(f, b, memwatch::Watch::HOURS);
    JsonArray h = o["hours"].to<JsonArray>();
    for (size_t i = 0; i < n; i++) {
      JsonArray r = h.add<JsonArray>();
      r.add(f[i]);
      r.add(b[i]);
    }
    uint32_t perHour = 0;
    o["declining"] = g_watch.declining(6, 12 * 1024, &perHour);
    o["decline_per_hour"] = perHour;
  }
  JsonObject fa = o["failed"].to<JsonObject>();
  fa["count"] = (uint32_t)g_failInt;
  fa["psram_first"] = (uint32_t)g_failPsram;   // a PSRAM-first attempt that fell back to internal RAM
  if (g_failInt) {
    fa["size"] = (uint32_t)g_failSize;
    fa["caps"] = (uint32_t)g_failCaps;
    fa["task"] = g_failTask;
    fa["at"] = (uint32_t)g_failAt;
  }
  JsonArray c = o["costs"].to<JsonArray>();
  for (uint8_t i = 0; i < memwatch::C_COUNT; i++) {
    JsonObject e = c.add<JsonObject>();
    e["what"] = memwatch::costName(i);
    e["bytes"] = g_costs.of(i);
    e["measured"] = g_costs.measured(i);
  }
  o["reserve"] = memwatch::RESERVE;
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
  if (tlsSessionsKept())
    p.printf("  TLS       %d of %d kept sessions in use\n", tlsSessionsInUse(), tlsSessionsKept());
  if (havePsram()) p.printf("  malloc    above %u bytes: PSRAM first\n", (unsigned)mallocThreshold());
  if (g_watch.any())
    p.printf("  sampled   lowest %lu KB free (at %lu s), smallest largest block %lu KB (at %lu s)\n",
             (unsigned long)(g_watch.lowFree() / 1024), (unsigned long)g_watch.lowFreeAt(),
             (unsigned long)(g_watch.lowLargest() / 1024), (unsigned long)g_watch.lowLargestAt());
  if (g_failInt)
    p.printf("  failed    %lu allocations; the last: %lu bytes in task %s at %lu s\n", (unsigned long)g_failInt,
             (unsigned long)g_failSize, g_failTask, (unsigned long)g_failAt);
  p.print("  costs    ");
  for (uint8_t i = 0; i < memwatch::C_COUNT; i++)
    p.printf(" %s %lu KB%s%s", memwatch::costName(i), (unsigned long)(g_costs.of(i) / 1024), g_costs.measured(i) ? "" : " (est.)",
             i + 1 < memwatch::C_COUNT ? "," : "\n");
  if (g_warn[0]) p.printf("  WARNING   %s\n", g_warn);
#if GW_IS_PICO
  if (::g_gwPicoHttpsStackLow != 0xffffffffu)
    p.printf("  httpsc    %lu B of an HTTPS connection's stack never used\n", (unsigned long)::g_gwPicoHttpsStackLow);
#endif
  TaskLine t[MAX_LINES];
  size_t n = collect(t, MAX_LINES);
  if (n) {
    p.print("  stacks (never used so far):");
    for (size_t i = 0; i < n; i++) p.printf(" %s %lu B%s", t[i].name, (unsigned long)t[i].freeBytes, i + 1 < n ? "," : "");
    p.println();
  }
}

}  // namespace mem
}  // namespace gw
