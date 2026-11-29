// Native unit tests of the internal-RAM watch (core_memwatch, 1.3.0): the warning thresholds, what a start
// takes (estimated, then measured), the reserve that must stay free, the lowest point and when, the hour
// minima and a slow decline, the banner's wording (low now / was low); and core_mem's PSRAM objects.
// Run with esp32/tests/run.sh.
#include <stdio.h>
#include <string.h>

#include <string>

#include "../ZigmonGateway/core_mem.h"
#include "../ZigmonGateway/core_memwatch.h"

using namespace gw;
using namespace gw::memwatch;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                  \
  do {                                                                               \
    if (cond) g_pass++;                                                              \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); }     \
  } while (0)
#define CHECK_STR(a, b)                                                                   \
  do {                                                                                    \
    std::string _a = (a), _b = (b);                                                       \
    if (_a == _b) g_pass++;                                                               \
    else { g_fail++; printf("  FAIL %s:%d: %s\n    got  %s\n    want %s\n", __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); } \
  } while (0)

static const uint32_t KB = 1024;

static void testLow() {
  printf("low: 40 KB free and a 16 KB block with TLS in PSRAM, 80 KB / 20 KB without\n");
  CHECK(!low(40 * KB, 16 * KB, true));
  CHECK(low(40 * KB - 1, 64 * KB, true));
  CHECK(low(100 * KB, 16 * KB - 1, true));
  // the SLZB-06Mg26U after NimBLE started (the report): 33 KB free, largest 24 KB
  CHECK(low(33 * KB, 24 * KB, true));
  CHECK(low(60 * KB, 32 * KB, false));
  CHECK(!low(80 * KB, 20 * KB, false));
}

static void testCosts() {
  printf("what a start takes: estimated, then measured; it must leave RESERVE free\n");
  Costs c;
  CHECK(c.of(C_NIMBLE) == costEstimate(C_NIMBLE) && !c.measured(C_NIMBLE));
  CHECK(costEstimate(C_NIMBLE) >= 32 * KB && costEstimate(C_WIFI) >= 32 * KB && costEstimate(C_SNIFFER) > 0 && costEstimate(C_HIDSERVER) > 0);
  c.note(C_NIMBLE, 150 * KB, 98 * KB);   // NimBLE took 52 KB on this boot
  CHECK(c.measured(C_NIMBLE) && c.of(C_NIMBLE) == 52 * KB);
  c.note(C_WIFI, 50 * KB, 60 * KB);      // free grew meanwhile (something else freed): not a measurement
  CHECK(!c.measured(C_WIFI) && c.of(C_WIFI) == costEstimate(C_WIFI));
  CHECK(c.of(C_COUNT) == 0);
  CHECK_STR(costName(C_SNIFFER), "the Wi-Fi sniffer");
  // fits: need + RESERVE
  CHECK(RESERVE == 32 * KB);
  CHECK(shortBy(100 * KB, 40 * KB) == 0);
  CHECK(shortBy(72 * KB, 40 * KB) == 0);
  CHECK(shortBy(72 * KB - 1, 40 * KB) == 1);
  // the SLZB with 24 KB free: the sniffer (10 KB) does not fit, 18 KB are missing
  CHECK(shortBy(24 * KB, 10 * KB) == 18 * KB);
  CHECK(shortBy(0, 0xFFFFFFF0u) > 0);   // no overflow
  char b[220];
  shortText(b, sizeof b, costName(C_SNIFFER), 24 * KB, 10 * KB);
  CHECK_STR(std::string(b).substr(0, 89), "not enough internal RAM for the Wi-Fi sniffer: 24 KB free, it takes about 10 KB and 32 KB");
  CHECK(strstr(b, "restart the gateway") != nullptr);
}

static void testWatch() {
  printf("the watch: the lowest point and when, hour minima, a slow decline\n");
  Watch w;
  CHECK(!w.any());
  w.sample(10, 140 * KB, 96 * KB);
  w.sample(15, 120 * KB, 90 * KB);
  w.sample(20, 130 * KB, 80 * KB);
  CHECK(w.any() && w.lowFree() == 120 * KB && w.lowFreeAt() == 15 && w.lowLargest() == 80 * KB && w.lowLargestAt() == 20);
  uint32_t f[Watch::HOURS], l[Watch::HOURS];
  CHECK(w.hours(f, l, Watch::HOURS) == 1 && f[0] == 120 * KB && l[0] == 80 * KB);
  CHECK(!w.declining(6, 12 * KB, nullptr));
  // the generic board's report: from 140 KB down by ~10 KB an hour for hours
  Watch d;
  for (uint32_t h = 0; h < 8; h++)
    for (uint32_t s = 0; s < 3600; s += 600) d.sample(h * 3600 + s + 1, (140 - 10 * h) * KB - s, 96 * KB);
  size_t n = d.hours(f, l, Watch::HOURS);
  CHECK(n == 8 && f[0] == 140 * KB - 3000 && f[7] == 70 * KB - 3000);
  uint32_t per = 0;
  CHECK(d.declining(6, 12 * KB, &per) && per == 10 * KB);
  // a recovery in one of the hours: no steady decline
  Watch r;
  for (uint32_t h = 0; h < 8; h++) r.sample(h * 3600 + 5, (h == 4 ? 150 : 140 - 10 * h) * KB, 96 * KB);
  CHECK(!r.declining(6, 12 * KB, &per) && per == 0);
  // a decline too small to matter
  Watch s;
  for (uint32_t h = 0; h < 8; h++) s.sample(h * 3600 + 5, (140 * KB) - h * 100, 96 * KB);
  CHECK(!s.declining(6, 12 * KB, nullptr));
  // more hours than the ring: the last 24, oldest first
  Watch big;
  for (uint32_t h = 0; h < 30; h++) big.sample(h * 3600 + 1, (200 + h) * KB, 50 * KB);
  CHECK(big.hours(f, l, Watch::HOURS) == Watch::HOURS && f[0] == 206 * KB && f[23] == 229 * KB);
  CHECK(big.hours(f, l, 3) == 3 && f[0] == 227 * KB && f[2] == 229 * KB);
}

static void testBanner() {
  printf("the banner: low now, or was low (when) and now\n");
  char b[220];
  bannerText(b, sizeof b, true, "after NimBLE started", 33 * KB, 24 * KB, true, 0, 33 * KB, 24 * KB);
  CHECK_STR(b, "low internal RAM after NimBLE started: 33 KB free, largest block 24 KB (TLS: PSRAM)");
  bannerText(b, sizeof b, false, "while running", 4 * KB, 2 * KB, true, 720, 80 * KB, 40 * KB);
  CHECK_STR(b, "internal RAM was low while running (4 KB free, largest block 2 KB, 12 min ago); now 80 KB free, largest block 40 KB");
  bannerText(b, sizeof b, false, "at boot", 30 * KB, 10 * KB, false, 7200, 90 * KB, 50 * KB);
  CHECK(strstr(b, "2 h ago") != nullptr);
  bannerText(b, sizeof b, true, "at boot", 30 * KB, 10 * KB, false, 0, 30 * KB, 10 * KB);
  CHECK(strstr(b, "(TLS: internal RAM)") != nullptr);
}

struct Big {
  int a = 7;
  double d = 1.5;   // alignof 8
  char pad[3000];
};
struct alignas(16) Wide {
  uint8_t v[48];
};

static void testBigNew() {
  printf("core_mem: objects and scratch buffers on the heap (PSRAM on the board), made once\n");
  Big* b = bigStatic<Big>();
  CHECK(b && b->a == 7 && b->d == 1.5 && b->pad[2999] == 0);
  CHECK(bigStatic<Big>() == b);   // the same object every time
  CHECK(((uintptr_t)b % alignof(Big)) == 0);
  Wide* w = bigNew<Wide>();
  CHECK(w && ((uintptr_t)w % 16) == 0 && w->v[47] == 0);
  w->~Wide();
  bigFree(w);
  uint16_t* s1 = bigScratch<uint16_t, 400>();
  CHECK(s1 && s1 == (bigScratch<uint16_t, 400>()) && s1[399] == 0);
  CHECK((void*)(bigScratch<uint8_t, 400>()) != (void*)s1);
  void* p = bigAllocAligned(1, 0);   // at least 4-aligned, never NULL for 0 bytes
  CHECK(p && ((uintptr_t)p % 4) == 0);
  bigFree(p);
  CHECK(mem::mallocThreshold() == 4096);   // the host has no PSRAM: unchanged
  CHECK(mem::mallocToPsramAbove(256) == 4096);
}

int main() {
  testLow();
  testCosts();
  testWatch();
  testBanner();
  testBigNew();
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
