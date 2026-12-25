// ZIGMon ESP32 Gateway - the network worker (see core_worker.h).
#include "core_worker.h"

#include <Arduino.h>

#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "gw_config.h"

// A stack in PSRAM is allowed by the core's configuration only with this option; the classic
// ESP32 is left out on purpose (its PSRAM cache workaround is not applied to all of ESP-IDF).
#if defined(CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY) && !defined(CONFIG_IDF_TARGET_ESP32)
#  define GW_WORKER_PSRAM 1
#else
#  define GW_WORKER_PSRAM 0
#endif

namespace gw {
namespace worker {

struct Item {
  Fn fn;
  void* arg;
};

static QueueHandle_t g_q = nullptr;
static SemaphoreHandle_t g_mx = nullptr;
static volatile bool g_alive = false;    // the transient task exists
static volatile bool g_running = false;
static bool g_psram = false;

#if GW_WORKER_PSRAM   // (1.12.0) only where it is used: a classic ESP32 build has no PSRAM stacks (no unused-function warning)
static void persistentTask(void*) {
  for (;;) {
    Item it;
    if (xQueueReceive(g_q, &it, portMAX_DELAY) != pdTRUE) continue;
    g_running = true;
    it.fn(it.arg);
    g_running = false;
  }
}
#endif

static void transientTask(void*) {
  for (;;) {
    Item it;
    xSemaphoreTake(g_mx, portMAX_DELAY);
    if (xQueueReceive(g_q, &it, 0) != pdTRUE) {
      g_alive = false;
      xSemaphoreGive(g_mx);
      vTaskDelete(nullptr);
      return;
    }
    g_running = true;
    xSemaphoreGive(g_mx);
    it.fn(it.arg);
    g_running = false;
  }
}

void begin() {
  if (g_q) return;
  g_q = xQueueCreate(4, sizeof(Item));
  g_mx = xSemaphoreCreateMutex();
#if GW_WORKER_PSRAM
  if (g_q && havePsram()) {
    StackType_t* stack = (StackType_t*)heap_caps_malloc(GW_WORKER_STACK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    StaticTask_t* tcb = (StaticTask_t*)heap_caps_calloc(1, sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    TaskHandle_t h = nullptr;
    if (stack && tcb) h = xTaskCreateStatic(persistentTask, "gw_net", GW_WORKER_STACK, nullptr, 2, stack, tcb);
    if (h) {
      g_psram = true;
      mem::registerTask("gw_net", h);
      LOGI("worker", "network worker ready (its %u B stack is in PSRAM)", (unsigned)GW_WORKER_STACK);
    } else {
      heap_caps_free(stack);
      heap_caps_free(tcb);
    }
  }
#endif
}

bool submit(Fn fn, void* arg) {
  if (!g_q || !g_mx) return false;
  Item it{fn, arg};
  xSemaphoreTake(g_mx, portMAX_DELAY);
  bool ok = xQueueSend(g_q, &it, 0) == pdTRUE;
  if (ok && !g_psram && !g_alive) {
    if (xTaskCreate(transientTask, "gw_net", GW_WORKER_STACK, nullptr, 2, nullptr) == pdPASS) {
      g_alive = true;
    } else {
      Item drop;
      xQueueReceive(g_q, &drop, 0);  // the queue was empty: this is ours
      ok = false;
      LOGW("worker", "no memory for the network task (%u B stack)", (unsigned)GW_WORKER_STACK);
    }
  }
  xSemaphoreGive(g_mx);
  return ok;
}

bool busy() { return g_running || (g_q && uxQueueMessagesWaiting(g_q) > 0); }
bool stackInPsram() { return g_psram; }
const char* mode() {
  return g_psram ? "one task, stack in PSRAM" : "a task per job, stack in internal RAM";
}

}  // namespace worker
}  // namespace gw
