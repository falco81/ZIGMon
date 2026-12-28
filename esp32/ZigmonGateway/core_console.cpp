// ZIGMon ESP32 Gateway - the web console's rules (see core_console.h).
#include "core_console.h"

#include <stdio.h>
#include <string.h>

#include "core_mem.h"
#include "core_util.h"
#include "gw_config.h"

#if defined(ESP_PLATFORM) || GW_IS_PICO
#  include <Arduino.h>
#  include "freertos/FreeRTOS.h"
#  include "freertos/task.h"
#else
#  include <chrono>
#  include <mutex>
#  include <thread>
#endif

namespace gw {
namespace console {

namespace {

bool is(const char* a, const char* b) { return a && strcmp(a, b) == 0; }

int g_live = 0;

Policy plain() { return Policy{Kind::Plain, nullptr, nullptr, false}; }
Policy refused(const char* why) { return Policy{Kind::Plain, why, nullptr, false}; }
Policy confirm(Kind k, const char* word) { return Policy{k, nullptr, word, false}; }

}  // namespace

Policy classify(int argc, char* const* argv) {
  if (argc <= 0) return plain();
  const char* c = argv[0];
  const char* a1 = argc >= 2 ? argv[1] : "";
  const char* a2 = argc >= 3 ? argv[2] : "";
  // First run only, and interactive: never over the web.
  if (is(c, "webinit"))
    return refused("webinit re-opens the first-run password page of a new gateway: it is for the serial console only");
  if (is(c, "password"))
    return refused("password asks for the new password on the serial console: change it on System > Password");
  if (is(c, "yeelock") && is(a1, "fetch"))
    return refused("yeelock fetch asks for the Yeelock account password: use Import from the Yeelock cloud on the Yeelock page");
  // (secret dumps) nothing of the CLI prints a key in full (they are masked as on the web UI); a command that would
  // print the TLS private key or a module's keys is refused here by name, and scrub() withholds a PEM private key
  if ((is(c, "cert") || is(c, "tls")) && (is(a1, "key") || is(a1, "export") || is(a1, "private")))
    return refused("the TLS private key never leaves the gateway");
  if (is(a1, "export") || is(a1, "dump") || (is(a1, "key") && (is(a2, "show") || is(a2, "export"))))
    return refused("keys are not shown over the web: the web UI's pages show what can be shown (masked)");
  // Restarts and erasures: a typed confirmation first; the answer goes out before the gateway restarts.
  if (is(c, "reboot")) return confirm(Kind::Reboot, "reboot");
  if (is(c, "factory-reset")) {
    Policy p = confirm(Kind::FactoryReset, "FACTORY RESET");
    p.password = true;
    return p;
  }
  if (is(c, "fw") && is(a1, "rollback")) return confirm(Kind::Plain, "rollback");
  if (is(c, "fw") && is(a1, "boot-other")) return confirm(Kind::Plain, "boot-other");
  if (is(c, "fw") && is(a1, "github") && is(a2, "install")) return confirm(Kind::Plain, "install");
  if (is(c, "datafs") && is(a1, "on")) return confirm(Kind::Plain, "erase");
  if (is(c, "wifi") && is(a1, "forget")) return confirm(Kind::Plain, "forget");
  if (is(c, "unpair")) return confirm(Kind::Plain, "unpair");
  // Network tests: started here, their result follows (core_nettest): the answer waits for it.
  if (is(c, "net") && ((is(a1, "test") && argc >= 3 && !is(a2, "last")) || is(a1, "ping") || (is(a1, "ntp") && is(a2, "sync"))))
    return Policy{Kind::Waits, nullptr, nullptr, false};
  return plain();
}

bool confirmed(const Policy& p, const char* typed) {
  if (!p.confirm) return true;
  return typed && strcmp(typed, p.confirm) == 0;
}

// ---- the capture ----------------------------------------------------------------------------------------------

bool Capture::begin(size_t cap) {
  end();
  buf_ = (char*)bigAlloc(cap + 1);
  if (!buf_) return false;
  g_live++;
  cap_ = cap;
  len_ = 0;
  cut_ = false;
  return true;
}

void Capture::end() {
  if (!buf_) return;
  secureZero(buf_, cap_ + 1);
  bigFree(buf_);
  buf_ = nullptr;
  g_live--;
  len_ = cap_ = 0;
  cut_ = false;
}

void Capture::write(const char* s, size_t n) {
  if (!buf_ || !s) return;
  size_t room = cap_ - len_;
  if (n > room) {
    cut_ = true;
    n = room;
  }
  memcpy(buf_ + len_, s, n);
  len_ += n;
  buf_[len_] = 0;
}

const char* Capture::finish() {
  if (!buf_) return "";
  len_ = scrub(buf_, len_, cap_);
  if (cut_) {
    size_t nl = strlen(TRUNC_NOTE);
    size_t at = len_ + nl > cap_ ? cap_ - nl : len_;
    memcpy(buf_ + at, TRUNC_NOTE, nl);
    len_ = at + nl;
    buf_[len_] = 0;
  }
  return buf_;
}

void Capture::swap(Capture& o) {
  char* b = buf_; size_t l = len_, c = cap_; bool u = cut_;
  buf_ = o.buf_; len_ = o.len_; cap_ = o.cap_; cut_ = o.cut_;
  o.buf_ = b; o.len_ = l; o.cap_ = c; o.cut_ = u;
}

int Capture::live() { return g_live; }

size_t scrub(char* s, size_t len, size_t cap) {
  static const char BEGIN[] = "-----BEGIN ";
  static const char END[] = "-----END ";
  static const char PK[] = "PRIVATE KEY-----";
  const size_t wl = strlen(WITHHELD);
  size_t i = 0;
  while (i < len) {
    char* b = strstr(s + i, BEGIN);
    if (!b || (size_t)(b - s) >= len) break;
    size_t at = (size_t)(b - s);
    // the BEGIN line must name a private key
    char* eol = strchr(b, '\n');
    size_t lineEnd = eol ? (size_t)(eol - s) : len;
    bool pk = false;
    for (size_t k = at; k + sizeof PK - 1 <= lineEnd; k++)
      if (memcmp(s + k, PK, sizeof PK - 1) == 0) { pk = true; break; }
    if (!pk) { i = at + 1; continue; }
    // up to the end of the END line (or the end of the text)
    size_t stop = len;
    char* e = strstr(b + 1, END);
    if (e && (size_t)(e - s) < len) {
      char* e2 = strstr(e, PK);
      if (e2) stop = (size_t)(e2 - s) + sizeof PK - 1;
      if (stop > len) stop = len;
    }
    // the block replaced by the note: in place, growing into the room the buffer has (a short, cut block)
    size_t blk = stop - at;
    secureZero(s + at, blk);
    if (wl <= blk || len - blk + wl <= cap) {
      memmove(s + at + wl, s + stop, len - stop);
      memcpy(s + at, WITHHELD, wl);
      len = len - blk + wl;
      i = at + wl;
    } else {   // no room for the note: the block is dropped
      memmove(s + at, s + stop, len - stop);
      len -= blk;
      i = at;
    }
    s[len] = 0;
  }
  return len;
}

// ---- the hand-off ------------------------------------------------------------------------------------------------

const char* volatile g_loopStage = nullptr;

enum : uint8_t { J_QUEUED, J_RUNNING, J_WAITING, J_DONE };
struct Job {
  char line[GW_CLI_LINE_MAX + 1];
  Capture cap;
  uint8_t state = J_QUEUED;
  bool abandoned = false;   // the answer went out at the time limit: the loop task frees the job when it is done
  bool asked = false;       // the command wanted a secret typed (interactive): cancelled
  uint32_t tag = 0;         // what its answer waits for (waitFor)
};

namespace {

Job* volatile g_job = nullptr;   // the busy flag: set while a line is queued, runs or waits for its result

#if defined(ESP_PLATFORM) || GW_IS_PICO
portMUX_TYPE g_jobMux = portMUX_INITIALIZER_UNLOCKED;
// Short: only pointers, flags and the capture's memcpy happen under it (never a call that may block or allocate).
struct Lock {
  Lock() { portENTER_CRITICAL(&g_jobMux); }
  ~Lock() { portEXIT_CRITICAL(&g_jobMux); }
};
uint32_t nowMs() { return (uint32_t)millis(); }
void sleepMs(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }   // the HTTPS task sleeps: the loop task runs meanwhile
#else
std::mutex g_jobMx;
struct Lock {
  Lock() { g_jobMx.lock(); }
  ~Lock() { g_jobMx.unlock(); }
};
uint32_t nowMs() {
  return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}
void sleepMs(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
#endif

void freeJob(Job* j) {
  if (!j) return;
  secureZero(j->line, sizeof j->line);
  j->~Job();
  bigFree(j);
}

}  // namespace

int submit(const char* line, uint32_t limitMs, Capture& out, bool* timedOut, bool* asked, Why* why, size_t capBytes) {
  out.end();
  *timedOut = *asked = false;
  *why = Why();
  Job* j = bigNew<Job>();
  if (!j) {
    why->fail = Fail::NoMemory;
    why->bytes = sizeof(Job);
    return 503;
  }
  if (!j->cap.begin(capBytes)) {
    freeJob(j);
    why->fail = Fail::NoMemory;
    why->bytes = capBytes + 1;
    return 503;
  }
  copyStr(j->line, sizeof j->line, line ? line : "");
  bool busy;
  {
    Lock l;
    busy = g_job != nullptr;
    if (!busy) g_job = j;
  }
  if (busy) {
    freeJob(j);
    return 409;
  }
  // The wait, polled every 20 ms (only while a command runs: the console has no task or timer of its own). What the
  // loop task is in is sampled too, so a line it never took says where it was ("busy: <module>").
  uint32_t t0 = nowMs(), now = t0, since = t0;
  const char* stage = g_loopStage;
  bool done = false, started = false;
  for (;;) {
    {
      Lock l;
      done = j->state == J_DONE;
    }
    now = nowMs();
    const char* s = g_loopStage;
    if (s != stage) {
      stage = s;
      since = now;
    }
    if (done || now - t0 >= limitMs) break;
    sleepMs(20);
  }
  {
    Lock l;
    done = j->state == J_DONE;
    started = j->state != J_QUEUED;
    if (done || !started) g_job = nullptr;   // free again (a job never started is taken back)
    else j->abandoned = true;                // still running: the loop task frees it when it is done
    if (started) {
      out.swap(j->cap);                      // the output so far is the answer's; later output is dropped
      *asked = j->asked;
    }
  }
  if (done || !started) freeJob(j);
  if (!started) {
    why->fail = Fail::LoopLate;
    why->stage = stage;
    why->stageMs = now - since;
    return 503;
  }
  *timedOut = !done;
  out.finish();
  return 200;
}

bool pending() { return g_job != nullptr; }

Job* take(char* line, size_t n) {
  Job* j = nullptr;
  {
    Lock l;
    if (g_job && g_job->state == J_QUEUED) {
      j = g_job;
      j->state = J_RUNNING;
    }
  }
  if (!j) return nullptr;
  // its line is the loop task's now (the HTTPS task touches only the state, the flags and the capture, under the lock)
  copyStr(line, n, j->line);
  secureZero(j->line, sizeof j->line);
  return j;
}

Job* waiting(uint32_t* tag, bool* abandoned) {
  Lock l;
  Job* j = g_job;
  if (!j || j->state != J_WAITING) return nullptr;
  *tag = j->tag;
  *abandoned = j->abandoned;
  return j;
}

void print(const char* s, size_t n) {
  Lock l;
  Job* j = g_job;
  if (j && !j->abandoned && (j->state == J_RUNNING || j->state == J_WAITING)) j->cap.write(s, n);
}

void waitFor(Job* j, uint32_t tag, bool asked) {
  Lock l;
  j->asked = j->asked || asked;
  j->tag = tag;
  j->state = J_WAITING;
}

void finish(Job* j, bool asked) {
  bool drop;
  {
    Lock l;
    j->asked = j->asked || asked;
    j->state = J_DONE;
    drop = j->abandoned;
    if (drop) g_job = nullptr;
  }
  if (drop) freeJob(j);
}

void failText(const Why& w, uint32_t limitMs, const char* loopState, char* out, size_t n) {
  if (!out || !n) return;
  out[0] = 0;
  if (w.fail == Fail::NoMemory) {
    snprintf(out, n, "out of memory: the console could not allocate %llu bytes for this command (System > Memory shows "
             "what is free): try again", (unsigned long long)w.bytes);
  } else if (w.fail == Fail::LoopLate) {
    char busy[80];
    if (!w.stage) snprintf(busy, sizeof busy, "%s", "busy: not known");
    else if (w.stageMs + 100 >= limitMs) snprintf(busy, sizeof busy, "busy: %s, the whole time", w.stage);
    else snprintf(busy, sizeof busy, "busy: %s, for the last %u ms", w.stage, (unsigned)w.stageMs);
    bool st = loopState && *loopState;
    snprintf(out, n, "the gateway's main loop did not pick the command up within %u s (%s%s%s): try again",
             (unsigned)((limitMs + 500) / 1000), busy, st ? "; " : "", st ? loopState : "");
  }
}

// ---- the rate limit and the gate -------------------------------------------------------------------------------

bool rateTake(Rate& r, uint32_t nowMs) {
  if (!r.started) {
    r.started = true;
    r.tokens = RATE_BURST;
    r.atMs = nowMs;
  }
  uint32_t el = nowMs - r.atMs;
  if (el >= RATE_REFILL_MS) {
    uint32_t add = el / RATE_REFILL_MS;
    uint32_t t = r.tokens + add;
    r.tokens = (uint8_t)(t > RATE_BURST ? RATE_BURST : t);
    r.atMs += add * RATE_REFILL_MS;
    if (r.tokens == RATE_BURST) r.atMs = nowMs;
  }
  if (!r.tokens) return false;
  r.tokens--;
  return true;
}

int gate(bool session, bool csrfOk, Rate& r, uint32_t nowMs, const char** err) {
  const char* dummy;
  if (!err) err = &dummy;
  if (!session) { *err = "log in first"; return 401; }
  if (!csrfOk) { *err = "bad CSRF token: reload the page"; return 403; }
  if (!rateTake(r, nowMs)) { *err = "too many commands: wait a moment"; return 429; }
  *err = nullptr;
  return 0;
}

}  // namespace console
}  // namespace gw
