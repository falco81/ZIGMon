// ZIGMon ESP32 Gateway - health and recovery (see health_logic.h). Portable.
#include "health_logic.h"

#include <string.h>

namespace gw {
namespace health {

BootRecord onBoot(BootRecord last, uint8_t resetKind, bool* safe) {
  BootRecord r;
  // the last boot ended by a crash before it was stable: one more in a row; anything else starts again
  if (last.running && resetKind == RK_CRASH) r.early = (uint8_t)(last.early < 250 ? last.early + 1 : 250);
  else r.early = 0;
  r.running = true;
  *safe = r.early >= SAFE_AFTER;
  return r;
}

BootRecord onStable(BootRecord cur) {
  cur.early = 0;
  cur.running = false;
  return cur;
}

bool weeklyDue(const Weekly& w, bool clockSet, int wday, int minuteOfDay, uint32_t dayNumber, uint32_t uptimeS,
               uint32_t lastSlot, uint32_t* slot) {
  if (!w.on || !clockSet || wday < 0 || wday > 6 || !(w.days & (1u << wday))) return false;
  if (minuteOfDay != (int)w.minute) return false;
  if (uptimeS < 3600) return false;
  uint32_t s = dayNumber * 1440u + w.minute;
  if (s == lastSlot) return false;
  if (slot) *slot = s;
  return true;
}

static const char* const kWatch[3] = {"off", "network", "zigmon"};
const char* watchName(uint8_t w) { return w < 3 ? kWatch[w] : "off"; }
int parseWatch(const char* s) {
  for (int i = 0; s && i < 3; i++)
    if (strcmp(s, kWatch[i]) == 0) return i;
  return -1;
}

uint32_t watchWaitS(const Watchdog& w, uint8_t streak) {
  uint32_t s = (uint32_t)w.minutes * 60u;
  for (uint8_t i = 0; i < streak && s < 86400u; i++) s *= 2;
  return s > 86400u ? 86400u : s;
}

bool watchDue(const Watchdog& w, uint32_t missingS, uint8_t streak) {
  if (w.what == W_OFF || !w.minutes || !missingS) return false;
  return missingS >= watchWaitS(w, streak);
}

}  // namespace health
}  // namespace gw
