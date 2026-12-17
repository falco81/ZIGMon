// ZIGMon ESP32 Gateway - (1.5.0) native tests: the Interference guard's logic (rfguard_logic) - the baseline, the
// interference and jamming alarms with their hold times, the minute points, the channel to move to.
#include <stdio.h>
#include <string.h>

#include "../ZigmonGateway/rfguard_logic.h"

using namespace gw::rfguard;

static int g_fail, g_pass;
#define CHECK(c)                                                         \
  do {                                                                   \
    if (c) g_pass++;                                                     \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } \
  } while (0)

// the band: -95 everywhere, Wi-Fi 6 loud over 17..19 (-70), channel 25 the quietest (-99)
static Sweep band(uint32_t s, int8_t ch15 = -95, uint8_t busy15 = 3, int8_t floor = -97, int8_t all = 0) {
  Sweep w;
  w.s = s;
  for (int i = 0; i < 16; i++) {
    uint8_t ch = (uint8_t)(11 + i);
    w.noise[i] = (int8_t)((ch >= 17 && ch <= 19 ? -70 : ch == 25 ? -99 : -95) + all);
    w.busy[i] = ch >= 17 && ch <= 19 ? 45 : 2;
  }
  w.noise[4] = (int8_t)(ch15 + all);
  w.busy[4] = busy15;
  w.floor = (int8_t)(floor + all);
  return w;
}

int main() {
  printf("Interference guard: the baseline, interference and jamming with their hold times, the minute points, the best channel\n");
  Guard g;
  g.reset();
  g.cfg().channel = 15;
  uint32_t s = 100000;
  for (int i = 0; i < 300; i++) CHECK(g.add(band(s++)) == E_NONE);
  CHECK(!g.interference() && !g.jamming() && g.baseline() == -95 && g.floorBaseline() == -97);
  int gain = 0;
  CHECK(g.best(&gain) == 25 && gain >= 3 && g.chanAvg(18) == -70 && g.chanBusy(18) >= 40);
  // a microwave oven on channel 15: 20 dB up. Not for 29 s, then interference; the baseline does not follow it
  Event e = E_NONE;
  uint32_t t0 = s;
  int on = -1;
  for (int i = 0; i < 40; i++) { e = g.add(band(s++, -75)); if (e == E_INTERFERENCE_ON && on < 0) on = i; }
  CHECK(on == 30 && g.interference() && !g.jamming() && g.since() == t0 && g.baseline() <= -93);
  for (int i = 0; i < 30; i++) CHECK(g.add(band(s++)) == E_NONE);
  CHECK(g.interference());
  CHECK(g.add(band(s++)) == E_INTERFERENCE_OFF && !g.interference() && g.since() == 0);
  // busy without being loud (many frames of others): interference too
  for (int i = 0; i < 31; i++) e = g.add(band(s++, -92, 60));
  CHECK(g.interference());
  for (int i = 0; i < 31; i++) g.add(band(s++));
  CHECK(!g.interference());
  // jamming: the whole band up 25 dB; after 10 s
  on = -1;
  for (int i = 0; i < 15; i++) { e = g.add(band(s++, -95, 3, -97, 25)); if (e == E_JAM_ON && on < 0) on = i; }
  CHECK(on == 10 && g.jamming());
  for (int i = 0; i < 40; i++) g.add(band(s++));
  CHECK(!g.jamming() && !g.interference());
  // the minute points: one per minute, the alarms marked in them
  CHECK(g.points() >= 4 && g.points() <= HIST);
  bool marked = false;
  for (size_t i = 0; i < g.points(); i++) marked |= (g.point(i).state & 1) != 0;
  CHECK(marked && g.point(0).noise <= -70 && g.point(0).base == -95);
  // a whole day: at most HIST points, the oldest go
  for (int i = 0; i < 4 * 3600; i++) g.add(band(s++));
  CHECK(g.points() == HIST && g.point(HIST - 1).s > g.point(0).s && g.events() >= 6);
  // an unmeasured channel is never the best
  Sweep w = band(s++);
  for (int i = 0; i < 16; i++) w.noise[i] = NONE;
  Guard h;
  h.reset();
  h.add(w);
  CHECK(h.best(&gain) == 0 && gain == 0 && h.baseline() == NONE);
  printf("\nInterference guard: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
