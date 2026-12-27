// (1.15.3) The Pirate Audio backlight's duty for a brightness: a perceptual curve (pihwDutyOf), so the low end of the
// slider reaches barely lit (it was linear: 17 % looked nearly full and nothing darker was there), 0 off, 100 full.
#include <stdio.h>
#include "linux_pihw.h"

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

int main() {
  CHECK(pihwDutyOf(0) == 0);
  CHECK(pihwDutyOf(-5) == 0);
  CHECK(pihwDutyOf(100) == 10000);
  CHECK(pihwDutyOf(150) == 10000);
  CHECK(pihwDutyOf(1) > 0 && pihwDutyOf(1) <= 10);          // barely lit, never off
  CHECK(pihwDutyOf(17) < 300);                              // the user's 17 %: well under 3 % of the light now
  CHECK(pihwDutyOf(50) > 1500 && pihwDutyOf(50) < 2500);    // half way on the slider: about a fifth of the light
  for (int p = 1; p < 100; p++) CHECK(pihwDutyOf(p) <= pihwDutyOf(p + 1));   // never darker for more
  printf("pihw_duty: %d passed, %d failed\n", checks - fails, fails);
  return fails ? 1 : 0;
}
