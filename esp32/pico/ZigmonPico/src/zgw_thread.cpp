// (Pico) zgw_thread.h on FreeRTOS.
#include "zgw_thread.h"

#include <time.h>
#include <errno.h>

namespace zstd {

condition_variable::condition_variable() { sem_ = xSemaphoreCreateCounting(64, 0); }
condition_variable::~condition_variable() { if (sem_) vSemaphoreDelete(sem_); }
void condition_variable::notify_one() {
  taskENTER_CRITICAL();
  bool any = waiters_ > 0;
  if (any) waiters_--;
  taskEXIT_CRITICAL();
  if (any) xSemaphoreGive(sem_);
}
void condition_variable::notify_all() {
  taskENTER_CRITICAL();
  uint32_t n = waiters_;
  waiters_ = 0;
  taskEXIT_CRITICAL();
  while (n--) xSemaphoreGive(sem_);
}
cv_status condition_variable::wait_ms(std::unique_lock<mutex>& lk, uint32_t ms) {
  taskENTER_CRITICAL();
  waiters_++;
  taskEXIT_CRITICAL();
  lk.unlock();
  bool got = xSemaphoreTake(sem_, ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(ms ? ms : 1)) == pdTRUE;
  if (!got) {
    // timed out: take back our count unless a notify consumed it meanwhile (then swallow that give)
    taskENTER_CRITICAL();
    bool mine = waiters_ > 0;
    if (mine) waiters_--;
    taskEXIT_CRITICAL();
    if (!mine) xSemaphoreTake(sem_, portMAX_DELAY);
  }
  lk.lock();
  return got ? cv_status::no_timeout : cv_status::timeout;
}
void condition_variable::wait(std::unique_lock<mutex>& lk) { wait_ms(lk, UINT32_MAX); }

struct thread::State {
  std::function<void()> fn;
  SemaphoreHandle_t done;
  volatile int refs;   // the task and the thread object
};

static void release(thread::State* s) {
  taskENTER_CRITICAL();
  int r = --s->refs;
  taskEXIT_CRITICAL();
  if (r == 0) {
    vSemaphoreDelete(s->done);
    delete s;
  }
}

static void runner(void* p) {
  thread::State* s = (thread::State*)p;
  s->fn();
  s->fn = nullptr;
  xSemaphoreGive(s->done);
  release(s);
  vTaskDelete(nullptr);
}

thread::thread(std::function<void()> fn, uint32_t stackBytes, const char* name, int prio) {
  State* s = new State();
  s->fn = std::move(fn);
  s->done = xSemaphoreCreateBinary();
  s->refs = 2;
  if (xTaskCreate(runner, name, (stackBytes + 3) / 4, s, prio, nullptr) != pdPASS) {
    vSemaphoreDelete(s->done);
    delete s;
    return;
  }
  st_ = s;
}
void thread::join() {
  if (!st_) return;
  xSemaphoreTake(st_->done, portMAX_DELAY);
  release(st_);
  st_ = nullptr;
}
void thread::detach() {
  if (!st_) return;
  release(st_);
  st_ = nullptr;
}

void sleep_ms(uint32_t ms) { vTaskDelay(ms ? pdMS_TO_TICKS(ms) : 1); }

}  // namespace zstd

extern "C" int nanosleep(const struct timespec* req, struct timespec* rem) {
  if (!req) { errno = EINVAL; return -1; }
  uint64_t ms = (uint64_t)req->tv_sec * 1000u + (uint64_t)req->tv_nsec / 1000000u;
  zstd::sleep_ms((uint32_t)(ms ? ms : 1));
  if (rem) { rem->tv_sec = 0; rem->tv_nsec = 0; }
  return 0;
}
