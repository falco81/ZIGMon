// ZIGMon ESP32 Gateway - gateway-level signals.
#include "core_signal.h"

#include "core_log.h"
#include "core_sys.h"

namespace gw {
namespace signal {

static IdentifyFn g_run = nullptr;
static AvailableFn g_avail = nullptr;
static volatile uint32_t g_zigmonS = 0, g_failMs = 0;
static volatile bool g_zigmonSeen = false, g_failSeen = false, g_https = false;

void setIdentify(IdentifyFn run, AvailableFn available) {
  g_run = run;
  g_avail = available;
}

bool identifyAvailable() { return g_run && (!g_avail || g_avail()); }

bool identify(uint32_t seconds, const char* by, String& err) {
  if (!g_run) {
    err = "this gateway has nothing to identify itself with";
    return false;
  }
  if (!g_run(seconds, err)) return false;
  LOGI("identify", "blinking for %lu s (%s)", (unsigned long)seconds, by && *by ? by : "?");
  return true;
}

static ToggleFn g_toggle = nullptr;
static volatile uint8_t g_hold = 0, g_holdLeft = 0;

void setLedToggle(ToggleFn fn) { g_toggle = fn; }
bool ledToggle() { return g_toggle && g_toggle(); }
void setHold(uint8_t stage, uint8_t secondsLeft) {
  g_hold = stage;
  g_holdLeft = secondsLeft;
}
uint8_t holdStage() { return g_hold; }
uint8_t holdLeft() { return g_holdLeft; }

void zigmonContact() {
  g_zigmonS = monoS();
  g_zigmonSeen = true;
}
uint32_t zigmonAgoS() { return g_zigmonSeen ? monoS() - g_zigmonS : 0xFFFFFFFFu; }

void jobFailed() {
  g_failMs = (uint32_t)millis();
  g_failSeen = true;
}
uint32_t jobFailAgoMs() { return g_failSeen ? (uint32_t)millis() - g_failMs : 0xFFFFFFFFu; }

void setHttpsUp(bool up) { g_https = up; }
bool httpsUp() { return g_https; }

}  // namespace signal
}  // namespace gw
