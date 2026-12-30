// Native unit tests of the boot crumbs and rescue mode (boot_logic, the Pico 2 W): the crumbs packed into the two
// scratch words and read back, what is not ours refused, where the last start stopped, two stops in a row at the same
// stage making rescue mode (that stage and what needs it skipped), a power cycle or a restart that was asked for
// starting normally, a loop stage's owner, the console's own stages never skipped. Run with esp32/tests/run.sh.
#include <stdio.h>
#include <string.h>

#include <string>

#include "../ZigmonGateway/boot_logic.h"

using namespace gw::bootcrumb;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                              \
  do {                                                                           \
    if (cond) g_pass++;                                                          \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

static uint32_t B(uint8_t s) { return 1u << s; }

// One start: the last start's words, how it ended, where this one stops (S_NONE: it runs). The new words back.
struct Words { uint32_t w0 = 0, w1 = 0; };
static Decision start(Words& w, StartKind k, uint8_t stopsAt) {
  Crumbs last;
  bool valid = unpack(w.w0, w.w1, &last);
  Decision d = onStart(valid, last, k);
  Crumbs c = d.now;
  c.cur = stopsAt;
  w.w0 = packW0(c);
  w.w1 = c.skip;
  return d;
}

int main() {
  // ---- the words ----
  Crumbs c;
  c.cur = S_NET;
  c.lastStop = S_CERT;
  c.repeat = 3;
  c.skip = B(S_NET) | B(S_HTTPS);
  Crumbs r;
  CHECK(unpack(packW0(c), c.skip, &r));
  CHECK(r.cur == S_NET && r.lastStop == S_CERT && r.repeat == 3 && r.skip == c.skip);
  CHECK(!unpack(0, 0, &r));                                   // power on: the registers are 0
  CHECK(!unpack(0xb007c0d3u, 0, &r));                         // the SDK's reboot magic, not ours
  CHECK(!unpack(packW0(c) | 1u, c.skip, &r));                 // flag bits set
  CHECK(!unpack(packW0(c), B(S_CLI), &r));                    // the console never skipped
  CHECK(!unpack(packW0(c), 1u << 30, &r));                    // no such stage
  Crumbs big = c;
  big.cur = S_COUNT;
  CHECK(!unpack(packW0(big), 0, &r));

  // ---- names and owners ----
  CHECK(std::string(stageKey(S_NET)) == "net");
  CHECK(std::string(stageKey(S_L_MODULES)) == "loop.modules");
  CHECK(std::string(stageName(S_NONE)) == "none");
  CHECK(std::string(stageName(200)) == "?");
  for (uint8_t s = 1; s < S_COUNT; s++) {
    if (!isSetupStage(s) && s < S_L_CLI) continue;
    CHECK(std::string(stageName(s)) != "?");   // every stage has a name
  }
  CHECK(S_SETUP_LAST < 32);                     // a setup stage's bit fits the mask
  CHECK(owner(S_L_NET) == S_NET);
  CHECK(owner(S_L_MODULES) == S_MODULES);
  CHECK(owner(S_CERT) == S_CERT);
  CHECK(owner(S_L_CLI) == S_NONE && owner(S_L_IDLE) == S_NONE && owner(S_L_DEFERRED) == S_NONE);
  CHECK(skipMaskFor(S_SERIAL) == 0 && skipMaskFor(S_LOG) == 0 && skipMaskFor(S_CLI) == 0 && skipMaskFor(S_NONE) == 0);
  CHECK(skipMaskFor(S_NET) == (B(S_NET) | B(S_ANNOUNCE) | B(S_GHUPDATE) | B(S_CERT) | B(S_HTTPS)));
  CHECK(skipMaskFor(S_MODULES) == (B(S_MODULES) | B(S_FALLBACK)));
  CHECK(skipMaskFor(S_CERT) == (B(S_CERT) | B(S_HTTPS)));
  CHECK((skipMaskFor(S_CONFIG) & B(S_CLI)) == 0 && (skipMaskFor(S_CONFIG) & B(S_HTTPS)) && (skipMaskFor(S_CONFIG) & B(S_NET)));
  for (uint8_t s = 1; s <= S_SETUP_LAST; s++) {
    uint32_t m = skipMaskFor(s);
    CHECK(!(m & (B(S_SERIAL) | B(S_LOG) | B(S_CLI))));   // never the console's own
    if (m) CHECK(m & B(s));                                // a skipped stage is in its own mask
  }

  // ---- starts ----
  {
    Words w;
    Decision d = start(w, SK_POWER, S_MODULES);          // the first start (nothing kept) stops at the modules
    CHECK(!d.rescue && d.stoppedAt == S_NONE);
    d = start(w, SK_CRASH, S_MODULES);                    // the watchdog: stopped there once
    CHECK(d.stoppedAt == S_MODULES && d.repeat == 1 && !d.rescue && d.newlySkipped == 0);
    d = start(w, SK_CRASH, S_NONE);                       // twice: rescue mode, the modules and the fallback skipped
    CHECK(d.stoppedAt == S_MODULES && d.repeat == 2 && d.rescue);
    CHECK(d.now.skip == (B(S_MODULES) | B(S_FALLBACK)) && d.newlySkipped == d.now.skip);
    char names[100];
    skippedNames(d.now.skip, names, sizeof names);
    CHECK(std::string(names) == "modules, fallback");
    // it now runs (S_NONE kept at the end of the loop?) - a crash later at the network: rescue kept, counted anew
    d = start(w, SK_CRASH, S_L_NET);
    CHECK(d.rescue && d.stoppedAt == S_NONE && d.now.skip == (B(S_MODULES) | B(S_FALLBACK)));
    d = start(w, SK_CRASH, S_L_NET);
    CHECK(d.stoppedAt == S_L_NET && d.repeat == 1 && d.rescue);
    d = start(w, SK_CRASH, S_NONE);
    CHECK(d.repeat == 2 && (d.now.skip & B(S_NET)) && (d.now.skip & B(S_MODULES)) && d.newlySkipped == skipMaskFor(S_NET));
    // a restart that was asked for (boot normal, an update): normal again
    d = start(w, SK_SOFTWARE, S_NONE);
    CHECK(!d.rescue && d.now.skip == 0 && d.stoppedAt == S_NONE);
  }
  {
    Words w;
    start(w, SK_POWER, S_CERT);
    Decision d = start(w, SK_CRASH, S_NET);               // stopped at the certificate, then at the network
    CHECK(d.stoppedAt == S_CERT && d.repeat == 1);
    d = start(w, SK_CRASH, S_CERT);                       // different stages: no rescue
    CHECK(d.stoppedAt == S_NET && d.repeat == 1 && !d.rescue);
    d = start(w, SK_POWER, S_NONE);                       // a power cycle forgets all
    CHECK(!d.rescue && d.stoppedAt == S_NONE && d.now.skip == 0);
  }
  {
    Words w;
    start(w, SK_POWER, S_L_IDLE);                         // another task crashed while the loop slept: nothing to skip
    start(w, SK_CRASH, S_L_IDLE);
    Decision d = start(w, SK_CRASH, S_L_IDLE);
    CHECK(d.stoppedAt == S_L_IDLE && d.repeat == 2 && !d.rescue && d.now.skip == 0);
    for (int i = 0; i < 20; i++) d = start(w, SK_CRASH, S_L_IDLE);
    CHECK(d.repeat == 15);                                // the count saturates in its 4 bits
  }
  {
    Words w;
    start(w, SK_POWER, S_SERIAL);                         // the console's own stage: counted, never skipped
    start(w, SK_CRASH, S_SERIAL);
    Decision d = start(w, SK_CRASH, S_NONE);
    CHECK(d.stoppedAt == S_SERIAL && d.repeat == 2 && !d.rescue);
  }
  {
    // crumbs not ours after a watchdog reset (another program ran): a normal start
    Crumbs last;
    Decision d = onStart(false, last, SK_CRASH);
    CHECK(!d.rescue && d.stoppedAt == S_NONE);
  }
  printf("boot crumbs: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
