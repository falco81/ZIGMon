// ZIGMon ESP32 Gateway - local events (see core_localevents.h). Portable.
#include "core_localevents.h"

#include <string.h>

namespace gw {
namespace localevents {

namespace {
Event g_ring[RING];
uint32_t g_seq = 0;

void put(char* dst, size_t cap, const char* src) {
  size_t n = src ? strlen(src) : 0;
  if (n >= cap) n = cap - 1;
  if (n) memcpy(dst, src, n);
  dst[n] = 0;
}
}  // namespace

uint32_t publish(const char* entity, const char* kind, uint32_t nowMs) {
  Event& e = g_ring[g_seq % RING];
  g_seq++;
  if (g_seq == 0) g_seq = 1;
  e.seq = g_seq;
  e.atMs = nowMs;
  put(e.entity, sizeof e.entity, entity);
  put(e.kind, sizeof e.kind, kind);
  return g_seq;
}

bool next(uint32_t* cursor, Event* out, bool* lost) {
  if (lost) *lost = false;
  if (!cursor || *cursor >= g_seq) return false;
  uint32_t want = *cursor + 1;
  uint32_t oldest = g_seq > RING ? g_seq - RING + 1 : 1;
  if (want < oldest) {
    want = oldest;
    if (lost) *lost = true;
  }
  const Event& e = g_ring[(want - 1) % RING];
  if (e.seq != want) return false;
  if (out) *out = e;
  *cursor = want;
  return true;
}

uint32_t last() { return g_seq; }

void reset() {
  memset(g_ring, 0, sizeof g_ring);
  g_seq = 0;
}

}  // namespace localevents
}  // namespace gw
