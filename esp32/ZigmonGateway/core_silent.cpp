// ZIGMon ESP32 Gateway - (1.6.3) Silent mode (core_silent.h).
#include "core_silent.h"

#include <Preferences.h>
#include <atomic>

#include "core_board_hw.h"
#include "core_log.h"
#include "gw_config.h"

namespace gw {
namespace silent {
namespace {
const char* const K_SILENT = "silent";
std::atomic<int8_t> g_on{-1};   // -1: not read yet
}  // namespace

bool on() {
  int8_t v = g_on.load();
  if (v < 0) {
    bool s = false;
    Preferences p;
    if (p.begin(GW_NVS_NAMESPACE, true)) {
      s = p.getBool(K_SILENT, false);
      p.end();
    }
    v = s ? 1 : 0;
    g_on.store(v);
  }
  return v == 1;
}

void set(bool o) {
  if (on() == o) return;
  g_on.store(o ? 1 : 0);
  Preferences p;
  if (p.begin(GW_NVS_NAMESPACE, false)) {
    p.putBool(K_SILENT, o);
    p.end();
  }
  board::ledsApply();
  LOGI("system", "silent mode %s: %s", o ? "on" : "off", o ? "every LED dark" : "the LEDs as set");
}

}  // namespace silent
}  // namespace gw
