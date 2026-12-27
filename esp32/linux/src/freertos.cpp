// (Pi) FreeRTOS as the firmware uses it, over POSIX threads: tasks, queues, mutexes, task notifications and the
// critical sections (one process-wide recursive mutex: on Linux nothing runs in an interrupt).
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <pthread.h>
#include <setjmp.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <list>
#include <mutex>
#include <string>
#include <vector>

struct tskTaskControlBlock {
  pthread_t th{};
  std::string name;
  uint32_t stack = 0;
  TaskFunction_t fn = nullptr;
  void* arg = nullptr;
  std::mutex mx;
  std::condition_variable cv;
  uint32_t notify = 0;
  bool done = false;
};

static std::mutex g_tasksMx;
static std::list<tskTaskControlBlock*> g_tasks;
static thread_local tskTaskControlBlock* t_self = nullptr;
// vTaskDelete(nullptr) never returns, as in FreeRTOS: back to runTask() without unwinding (no destructors run there
// either). pthread_exit() would force an unwind, which ends the whole process when it meets a noexcept frame.
static thread_local jmp_buf t_exit;
static thread_local bool t_exitSet = false;

static tskTaskControlBlock* mainTask() {
  static tskTaskControlBlock* m = [] {
    auto* t = new tskTaskControlBlock();
    t->th = pthread_self();
    t->name = "loopTask";
    t->stack = 10240;
    std::lock_guard<std::mutex> g(g_tasksMx);
    g_tasks.push_back(t);
    return t;
  }();
  return m;
}
static tskTaskControlBlock* self() {
  if (!t_self) t_self = mainTask();
  return t_self;
}

static void* runTask(void* p) {
  auto* t = (tskTaskControlBlock*)p;
  t_self = t;
  pthread_setname_np(pthread_self(), t->name.substr(0, 15).c_str());
  t_exitSet = true;
  if (setjmp(t_exit) == 0) t->fn(t->arg);
  t->done = true;   // ended by vTaskDelete(nullptr), or (FreeRTOS would abort) by returning: here it just ends
  return nullptr;
}

static std::chrono::milliseconds ms(TickType_t t) { return std::chrono::milliseconds(t); }

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char* name, uint32_t stackDepth, void* param,
                                   UBaseType_t, TaskHandle_t* created, BaseType_t) {
  (void)self();   // the main task registered first
  auto* t = new tskTaskControlBlock();
  t->name = name ? name : "task";
  t->stack = stackDepth;
  t->fn = fn;
  t->arg = param;
  {
    std::lock_guard<std::mutex> g(g_tasksMx);
    g_tasks.push_back(t);
  }
  pthread_attr_t a;
  pthread_attr_init(&a);
  // the ESP sizes are bytes for one task's work; Linux needs more for libc, mbedTLS and the kernel's guard pages
  size_t st = stackDepth * 4u < 256u * 1024u ? 256u * 1024u : stackDepth * 4u;
  pthread_attr_setstacksize(&a, st);
  pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
  int rc = pthread_create(&t->th, &a, runTask, t);
  pthread_attr_destroy(&a);
  if (rc != 0) {
    std::lock_guard<std::mutex> g(g_tasksMx);
    g_tasks.remove(t);
    delete t;
    return pdFAIL;
  }
  if (created) *created = t;
  return pdPASS;
}
BaseType_t xTaskCreate(TaskFunction_t fn, const char* name, uint32_t stackDepth, void* param, UBaseType_t prio,
                       TaskHandle_t* created) {
  return xTaskCreatePinnedToCore(fn, name, stackDepth, param, prio, created, 0);
}
BaseType_t xTaskCreateWithCaps(TaskFunction_t fn, const char* name, uint32_t stackDepth, void* param, UBaseType_t prio,
                               TaskHandle_t* created, uint32_t) {
  return xTaskCreatePinnedToCore(fn, name, stackDepth, param, prio, created, 0);
}
TaskHandle_t xTaskCreateStatic(TaskFunction_t fn, const char* const name, const uint32_t stackDepth, void* const param,
                               UBaseType_t prio, StackType_t* const, StaticTask_t* const) {
  TaskHandle_t h = nullptr;
  xTaskCreatePinnedToCore(fn, name, stackDepth, param, prio, &h, 0);
  return h;
}
TaskHandle_t xTaskGetHandle(const char* name) {
  (void)self();
  std::lock_guard<std::mutex> g(g_tasksMx);
  for (auto* t : g_tasks)
    if (!t->done && name && t->name == name) return t;
  return nullptr;
}
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return self(); }
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t t) {
  // Linux does not track it per thread; half the ESP figure keeps the System page's bars meaningful-ish
  if (!t) t = self();
  return t->stack / 2;
}
void vTaskDelete(TaskHandle_t t) {
  if (!t || t == self()) {
    self()->done = true;
    if (t_exitSet) longjmp(t_exit, 1);
    for (;;) pause();   // the main task: it never deletes itself
  }
  t->done = true;   // another task: the firmware only deletes tasks that are about to return anyway
}
void vTaskDeleteWithCaps(TaskHandle_t t) { vTaskDelete(t); }
void vTaskSuspend(TaskHandle_t t) {
  if (!t || t == self()) for (;;) pause();
}
BaseType_t xTaskNotifyGive(TaskHandle_t t) {
  if (!t) return pdFAIL;
  {
    std::lock_guard<std::mutex> g(t->mx);
    t->notify++;
  }
  t->cv.notify_all();
  return pdPASS;
}
uint32_t ulTaskNotifyTake(BaseType_t clearOnExit, TickType_t wait) {
  auto* t = self();
  std::unique_lock<std::mutex> g(t->mx);
  auto ready = [&] { return t->notify > 0; };
  if (wait == portMAX_DELAY) t->cv.wait(g, ready);
  else t->cv.wait_for(g, ms(wait), ready);
  uint32_t v = t->notify;
  if (v) t->notify = clearOnExit ? 0 : v - 1;
  return v;
}
void vTaskDelay(TickType_t t) { usleep((useconds_t)t * 1000u); }
char* pcTaskGetName(TaskHandle_t t) {
  if (!t) t = self();
  return (char*)t->name.c_str();
}
eTaskState eTaskGetState(TaskHandle_t t) {
  if (!t) return eInvalid;
  if (t->done) return eDeleted;
  return t == self() ? eRunning : eBlocked;
}

// ---- queues --------------------------------------------------------------------------------------------------------
struct QueueDefinition {
  // a queue, or (kind != 0) a mutex
  int kind = 0;   // 0 queue, 1 mutex, 2 recursive mutex
  size_t len = 0, item = 0;
  std::deque<std::vector<uint8_t>> q;
  std::mutex mx;
  std::condition_variable cv;
  std::timed_mutex tm;
  std::recursive_timed_mutex rtm;
};
QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t itemSize) {
  auto* q = new QueueDefinition();
  q->len = length;
  q->item = itemSize;
  return q;
}
BaseType_t xQueueSend(QueueHandle_t q, const void* item, TickType_t wait) {
  std::unique_lock<std::mutex> g(q->mx);
  auto room = [&] { return q->q.size() < q->len; };
  if (!room()) {
    if (wait == 0) return pdFALSE;
    if (wait == portMAX_DELAY) q->cv.wait(g, room);
    else if (!q->cv.wait_for(g, ms(wait), room)) return pdFALSE;
  }
  q->q.emplace_back((const uint8_t*)item, (const uint8_t*)item + q->item);
  q->cv.notify_all();
  return pdTRUE;
}
BaseType_t xQueueReceive(QueueHandle_t q, void* item, TickType_t wait) {
  std::unique_lock<std::mutex> g(q->mx);
  auto some = [&] { return !q->q.empty(); };
  if (!some()) {
    if (wait == 0) return pdFALSE;
    if (wait == portMAX_DELAY) q->cv.wait(g, some);
    else if (!q->cv.wait_for(g, ms(wait), some)) return pdFALSE;
  }
  memcpy(item, q->q.front().data(), q->item);
  q->q.pop_front();
  q->cv.notify_all();
  return pdTRUE;
}
BaseType_t xQueueReset(QueueHandle_t q) {
  std::lock_guard<std::mutex> g(q->mx);
  q->q.clear();
  q->cv.notify_all();
  return pdPASS;
}
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) {
  std::lock_guard<std::mutex> g(q->mx);
  return (UBaseType_t)q->q.size();
}

// ---- mutexes -------------------------------------------------------------------------------------------------------
SemaphoreHandle_t xSemaphoreCreateMutex(void) { auto* m = new QueueDefinition(); m->kind = 1; return m; }
SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) { auto* m = new QueueDefinition(); m->kind = 2; return m; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t wait) {
  if (m->kind == 2) return xSemaphoreTakeRecursive(m, wait);
  if (wait == portMAX_DELAY) { m->tm.lock(); return pdTRUE; }
  return m->tm.try_lock_for(ms(wait)) ? pdTRUE : pdFALSE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t m) {
  if (m->kind == 2) return xSemaphoreGiveRecursive(m);
  m->tm.unlock();
  return pdTRUE;
}
BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t m, TickType_t wait) {
  if (wait == portMAX_DELAY) { m->rtm.lock(); return pdTRUE; }
  return m->rtm.try_lock_for(ms(wait)) ? pdTRUE : pdFALSE;
}
BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t m) { m->rtm.unlock(); return pdTRUE; }

// ---- critical sections ---------------------------------------------------------------------------------------------
static std::recursive_mutex g_crit;
void vPortEnterCritical(portMUX_TYPE*) { g_crit.lock(); }
void vPortExitCritical(portMUX_TYPE*) { g_crit.unlock(); }
BaseType_t xPortInIsrContext(void) { return pdFALSE; }
