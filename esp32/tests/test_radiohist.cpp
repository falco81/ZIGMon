// ZIGMon ESP32 Gateway - (1.5.0) native tests: the radio's history (radiohist_logic) - minutes and hours, the rates
// from running totals, a span read back in at most N points.
#include <stdio.h>
#include <string.h>

#include "../ZigmonGateway/radiohist_logic.h"

using namespace gw::radiohist;

static int g_fail, g_pass;
#define CHECK(c)                                                         \
  do {                                                                   \
    if (c) g_pass++;                                                     \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } \
  } while (0)

static History g_h;
static Point g_out[400];

int main() {
  printf("radio history: a point a minute and an hour, rates from totals, spans read back merged\n");
  g_h.reset();
  const uint32_t T0 = 1800000000u / 3600 * 3600;   // on an hour
  Sample x;
  memset(&x, 0, sizeof x);
  uint32_t ble = 0, zb = 0;
  // 3 days, a sample every 10 s: channel 15 louder in the afternoons, 600 BLE adverts and 120 Zigbee frames a minute
  for (uint32_t t = 0; t < 3 * 86400; t += 10) {
    x.s = T0 + t;
    x.temp = (int16_t)(400 + (t / 3600) % 24);
    for (int i = 0; i < 16; i++) { x.noise[i] = -95; x.busy[i] = 3; }
    if ((t / 3600) % 24 >= 12 && (t / 3600) % 24 < 18) { x.noise[4] = -75; x.busy[4] = 50; }
    x.noise[15] = NONE;   // channel 26 never measured
    x.busy[15] = NO_BUSY;
    x.floor = -97;
    ble += 100;
    zb += 20;
    x.ble = ble;
    x.zb = zb;
    x.ext = 0;
    g_h.add(x);
  }
  CHECK(g_h.minutes() == MINUTES && g_h.hours() == 3 * 24 - 1);
  uint32_t end = T0 + 3 * 86400;
  // the last hour: 60 minutes
  size_t n = g_h.read(end - 3600, end, g_out, 400);
  CHECK(n == 59 || n == 60);
  CHECK(g_out[0].ble == 600 && g_out[0].zb == 120 && g_out[0].noise[15] == NONE && g_out[0].busy[15] == NO_BUSY && g_out[0].floor == -97);
  // the whole day in 96 points (15 minutes each): the afternoon louder
  n = g_h.read(end - 86400, end, g_out, 96);
  CHECK(n <= 96 && n >= 90);
  int loud = 0;
  for (size_t i = 0; i < n; i++) loud += g_out[i].noise[4] > -80;
  CHECK(loud >= 22 && loud <= 26 && g_out[n / 2].ble == 600);
  // 3 days back: hours where the minutes do not reach, then the minutes; times in order
  n = g_h.read(T0, end, g_out, 400);
  bool ordered = true;
  for (size_t i = 1; i < n; i++) ordered &= g_out[i].s > g_out[i - 1].s;
  CHECK(n <= 400 && n > 150 && ordered && g_out[0].s >= T0 && g_out[0].temp >= 400 && g_out[0].ble >= 590 && g_out[0].ble <= 600);
  // a counter that went back (ZIGMon radio restarted): no negative rate
  x.s = end + 5;
  x.ble = 3;
  g_h.add(x);
  x.s = end + 70;
  x.ble = 603;
  g_h.add(x);
  n = g_h.read(end, end + 200, g_out, 10);
  CHECK(n >= 1 && g_out[0].ble <= 600);
  // nothing in a span: none
  CHECK(g_h.read(T0 - 7200, T0 - 3700, g_out, 10) == 0 && g_h.read(end, end - 5, g_out, 10) == 0);
  // merge
  Point a[2];
  memset(a, 0, sizeof a);
  a[0].n = a[1].n = 1;
  a[0].temp = 400; a[1].temp = NO_TEMP;
  for (int i = 0; i < 16; i++) { a[0].noise[i] = -90; a[1].noise[i] = -70; a[0].busy[i] = 10; a[1].busy[i] = NO_BUSY; }
  a[0].ble = 100; a[1].ble = 300;
  Point m = merge(a, 2);
  CHECK(m.temp == 400 && m.noise[0] == -80 && m.busy[0] == 10 && m.ble == 200 && m.n == 2);
  printf("\nradio history: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
