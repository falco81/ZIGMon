// ZIGMon ESP32 Gateway - local events (see core_localevents.h). Portable.
#include "core_localevents.h"

namespace gw {
namespace localevents {

namespace {
struct Sub {
  Fn fn;
  void* ctx;
};
Sub g_subs[MAX_SUBSCRIBERS];
size_t g_n = 0;
uint32_t g_count = 0;
}  // namespace

const char* kindName(uint8_t k) {
  switch (k) {
    case K_PRESS: return "press";
    case K_BINARY: return "binary";
    case K_DIMMER: return "dimmer";
    case K_COMMAND: return "command";
    case K_STATE: return "state";
    default: return "";
  }
}

bool subscribe(Fn fn, void* ctx) {
  if (!fn) return false;
  for (size_t i = 0; i < g_n; i++)
    if (g_subs[i].fn == fn && g_subs[i].ctx == ctx) return false;
  if (g_n >= MAX_SUBSCRIBERS) return false;
  g_subs[g_n++] = Sub{fn, ctx};
  return true;
}

void unsubscribe(Fn fn, void* ctx) {
  for (size_t i = 0; i < g_n; i++) {
    if (g_subs[i].fn != fn || g_subs[i].ctx != ctx) continue;
    for (size_t k = i + 1; k < g_n; k++) g_subs[k - 1] = g_subs[k];
    g_n--;
    return;
  }
}

size_t publish(const Event& e) {
  g_count++;
  if (!e.entity || !e.word) return 0;
  // a copy of the table: a subscriber may unsubscribe itself while it runs
  Sub now[MAX_SUBSCRIBERS];
  size_t n = g_n;
  for (size_t i = 0; i < n; i++) now[i] = g_subs[i];
  for (size_t i = 0; i < n; i++) now[i].fn(e, now[i].ctx);
  return n;
}

size_t subscribers() { return g_n; }
uint32_t published() { return g_count; }

}  // namespace localevents
}  // namespace gw
