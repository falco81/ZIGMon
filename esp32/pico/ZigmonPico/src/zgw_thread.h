// (Pico) The few C++ threading pieces the platform layer needs (the Linux layer's std::thread, std::mutex and
// std::condition_variable), on FreeRTOS: arm-none-eabi's libstdc++ has no thread support (no gthreads).
#pragma once
#include <FreeRTOS.h>
#include <semphr.h>
#include <task.h>
#include <stdint.h>
#include <chrono>
#include <functional>
#include <mutex>   // std::lock_guard, std::unique_lock (templates, no gthreads needed)

namespace zstd {

class mutex {
 public:
  mutex() { h_ = xSemaphoreCreateMutex(); }
  ~mutex() { if (h_) vSemaphoreDelete(h_); }
  mutex(const mutex&) = delete;
  mutex& operator=(const mutex&) = delete;
  void lock() { xSemaphoreTake(h_, portMAX_DELAY); }
  bool try_lock() { return xSemaphoreTake(h_, 0) == pdTRUE; }
  void unlock() { xSemaphoreGive(h_); }
 private:
  SemaphoreHandle_t h_;
};

class recursive_mutex {
 public:
  recursive_mutex() { h_ = xSemaphoreCreateRecursiveMutex(); }
  ~recursive_mutex() { if (h_) vSemaphoreDelete(h_); }
  recursive_mutex(const recursive_mutex&) = delete;
  recursive_mutex& operator=(const recursive_mutex&) = delete;
  void lock() { xSemaphoreTakeRecursive(h_, portMAX_DELAY); }
  bool try_lock() { return xSemaphoreTakeRecursive(h_, 0) == pdTRUE; }
  void unlock() { xSemaphoreGiveRecursive(h_); }
 private:
  SemaphoreHandle_t h_;
};

enum class cv_status { no_timeout, timeout };

// A condition variable over a counting semaphore per waiter generation: notify_all wakes every task waiting now.
class condition_variable {
 public:
  condition_variable();
  ~condition_variable();
  condition_variable(const condition_variable&) = delete;
  void notify_one();
  void notify_all();
  void wait(std::unique_lock<mutex>& lk);
  template <class P> void wait(std::unique_lock<mutex>& lk, P pred) { while (!pred()) wait(lk); }
  cv_status wait_ms(std::unique_lock<mutex>& lk, uint32_t ms);
  template <class R, class Per>
  cv_status wait_for(std::unique_lock<mutex>& lk, const std::chrono::duration<R, Per>& d) {
    return wait_ms(lk, (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(d).count());
  }
  template <class R, class Per, class P>
  bool wait_for(std::unique_lock<mutex>& lk, const std::chrono::duration<R, Per>& d, P pred) {
    TickType_t end = xTaskGetTickCount() + pdMS_TO_TICKS(std::chrono::duration_cast<std::chrono::milliseconds>(d).count());
    while (!pred()) {
      TickType_t now = xTaskGetTickCount();
      if ((int32_t)(end - now) <= 0) return pred();
      wait_ms(lk, (uint32_t)((end - now) * portTICK_PERIOD_MS));
    }
    return true;
  }
  template <class C, class D, class P>
  bool wait_until(std::unique_lock<mutex>& lk, const std::chrono::time_point<C, D>& t, P pred) {
    auto left = t - C::now();
    if (left.count() < 0) return pred();
    return wait_for(lk, left, pred);
  }
 private:
  SemaphoreHandle_t sem_;
  volatile uint32_t waiters_ = 0;
};

// a task running fn; stack in bytes. join() waits for its end.
class thread {
 public:
  thread() {}
  explicit thread(std::function<void()> fn, uint32_t stackBytes = 8192, const char* name = "zgw", int prio = 1);
  thread(thread&& o) noexcept { st_ = o.st_; o.st_ = nullptr; }
  thread& operator=(thread&& o) noexcept { if (this != &o) { detach(); st_ = o.st_; o.st_ = nullptr; } return *this; }
  ~thread() { detach(); }
  bool joinable() const { return st_ != nullptr; }
  void join();
  void detach();
  struct State;
 private:
  State* st_ = nullptr;
};

void sleep_ms(uint32_t ms);
template <class R, class Per> void sleep_for(const std::chrono::duration<R, Per>& d) {
  sleep_ms((uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(d).count());
}

}  // namespace zstd
