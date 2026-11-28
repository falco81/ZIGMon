// ZIGMon ESP32 Gateway - Yeelock job steps, timings, the kept address and connection (portable).
#include "yeelock_fast.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace yeelock {

const char* stepName(uint8_t s) {
  static const char* const k[] = {"", "scanning", "connecting", "sending", "waiting", "battery"};
  return s < sizeof k / sizeof k[0] ? k[s] : "";
}

static void put(char* out, size_t cap, size_t* len, const char* fmt, uint32_t v, const char* name = nullptr) {
  if (*len >= cap) return;
  int n = name ? snprintf(out + *len, cap - *len, fmt, *len ? ", " : "", name, (unsigned long)v)
               : snprintf(out + *len, cap - *len, fmt, *len ? ", " : "", (unsigned long)v);
  if (n > 0) *len = *len + (size_t)n >= cap ? cap - 1 : *len + (size_t)n;
}

void timingText(const Timing& t, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  size_t len = 0;
  if (t.scanMs) put(out, cap, &len, "%sscan %lu ms", t.scanMs);
  if (t.reused) put(out, cap, &len, "%skept connection", 0);
  else if (t.connectMs) put(out, cap, &len, "%sconnect %lu ms", t.connectMs);
  if (t.discoverMs) put(out, cap, &len, "%sdiscover %lu ms", t.discoverMs);
  if (t.sendMs) put(out, cap, &len, "%ssend %lu ms", t.sendMs);
  if (t.answer[0]) put(out, cap, &len, "%s%s after %lu ms", t.answerMs, t.answer);
  else if (t.sendMs) put(out, cap, &len, "%sno answer", 0);
  if (t.batteryMs) put(out, cap, &len, "%sbattery %lu ms", t.batteryMs);
  if (len < cap) {
    int n = t.totalMs < 10000 ? snprintf(out + len, cap - len, "%stotal %lu.%lu s", len ? ", " : "", (unsigned long)(t.totalMs / 1000),
                                         (unsigned long)(t.totalMs % 1000 / 100))
                              : snprintf(out + len, cap - len, "%stotal %lu s", len ? ", " : "", (unsigned long)((t.totalMs + 500) / 1000));
    (void)n;
  }
  out[cap - 1] = 0;
}

static int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool packAddr(const char* a, uint8_t type, uint8_t out[ADDR_RECORD]) {
  if (!a || strlen(a) != 17 || type > 3) return false;
  for (int i = 0; i < 6; i++) {
    const char* q = a + i * 3;
    if (i < 5 && q[2] != ':') return false;
    int hi = hexv(q[0]), lo = hexv(q[1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = (uint8_t)(hi << 4 | lo);
  }
  out[6] = type;
  return true;
}

bool unpackAddr(const uint8_t in[ADDR_RECORD], char out[18], uint8_t* type) {
  if (in[6] > 3) return false;
  bool zero = true;
  for (int i = 0; i < 6; i++) zero = zero && in[i] == 0;
  if (zero) return false;
  snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", in[0], in[1], in[2], in[3], in[4], in[5]);
  *type = in[6];
  return true;
}

bool batteryDue(bool everRead, uint32_t lastMs, uint32_t nowMs, uint32_t maxAgeMs) {
  return !everRead || nowMs - lastMs >= maxAgeMs;
}

void KeepWindow::open(const char* lockId, uint32_t nowMs, uint32_t windowMs) {
  if (!windowMs || !lockId) { close(); return; }
  snprintf(id_, sizeof id_, "%s", lockId);
  until_ = nowMs + windowMs;
  on_ = true;
}

void KeepWindow::close() {
  on_ = false;
  id_[0] = 0;
}

bool KeepWindow::canReuse(const char* lockId, uint32_t nowMs) const {
  return on_ && lockId && strcmp(lockId, id_) == 0 && !expired(nowMs);
}

bool KeepWindow::expired(uint32_t nowMs) const { return on_ && (int32_t)(nowMs - until_) >= 0; }

uint32_t KeepWindow::leftMs(uint32_t nowMs) const {
  if (!on_ || expired(nowMs)) return 0;
  return until_ - nowMs;
}

}  // namespace yeelock
}  // namespace gw
