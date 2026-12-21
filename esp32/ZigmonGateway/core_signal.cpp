// ZIGMon ESP32 Gateway - gateway-level signals.
#include "core_signal.h"

#include "core_log.h"
#include "core_sys.h"

namespace gw {
namespace signal {

static IdentifyFn g_run = nullptr;
static AvailableFn g_avail = nullptr;
static IdentifyFn g_fb = nullptr;          // (1.7.3) the board's own LEDs
static AvailableFn g_fbAvail = nullptr;
static volatile bool g_idOn = false;
static volatile uint32_t g_idStart = 0, g_idDur = 0;
static volatile uint32_t g_zigmonS = 0, g_failMs = 0;
static volatile bool g_zigmonSeen = false, g_failSeen = false, g_https = false;

void setIdentify(IdentifyFn run, AvailableFn available) {
  g_run = run;
  g_avail = available;
}

void setIdentifyFallback(IdentifyFn run, AvailableFn available) {
  g_fb = run;
  g_fbAvail = available;
}

static bool modAvail() { return g_run && (!g_avail || g_avail()); }
static bool fbAvail() { return g_fb && (!g_fbAvail || g_fbAvail()); }
bool identifyAvailable() { return modAvail() || fbAvail(); }

bool identify(uint32_t seconds, const char* by, String& err) {
  const char* who = by && *by ? by : "?";
  if (seconds == 0) {   // (1.7.3) stop: whichever runs it
    String e;
    if (g_run) g_run(0, e);
    if (g_fb) g_fb(0, e);
    if (g_idOn) LOGI("identify", "stopped (%s)", who);
    g_idOn = false;
    return true;
  }
  if (seconds > IDENTIFY_MAX_S) seconds = IDENTIFY_MAX_S;
  IdentifyFn fn = modAvail() ? g_run : fbAvail() ? g_fb : nullptr;
  if (!fn) {
    err = "this gateway has nothing to identify itself with";
    return false;
  }
  if (fn == g_run && g_fb) { String e; g_fb(0, e); }   // one of them at a time
  if (!fn(seconds, err)) return false;
  g_idOn = true;
  g_idStart = millis();
  g_idDur = seconds * 1000u;
  LOGI("identify", "blinking for %lu s (%s)", (unsigned long)seconds, who);
  return true;
}

uint32_t identifyLeftS() {
  if (!g_idOn) return 0;
  const uint32_t gone = millis() - g_idStart;
  if (gone >= g_idDur) { g_idOn = false; return 0; }
  return (g_idDur - gone + 999) / 1000;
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
