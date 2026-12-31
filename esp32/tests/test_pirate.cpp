// (Pi) Native tests of the Pirate Audio HAT's portable logic (pirate_logic.h): the buttons' presses, holds, the long
// hold of Y and the A+Y combination with debouncing, the pages (with and without the audio module and the deck), what
// each press does on each page (dark: only waking), the deck cursor, the volume steps and the Y pin setting.
#include <stdio.h>
#include <string.h>

#include <initializer_list>

#include "../ZigmonGateway/pirate_logic.h"

using namespace gw::pirate;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

static Ev runTicks(Buttons& b, uint32_t from, uint32_t to) {
  Ev got = {EV_NONE, 0};
  for (uint32_t t = from; t <= to; t += 20) {
    Ev e = b.tick(t);
    if (e.kind != EV_NONE) return e;
  }
  return got;
}

// a tap shorter than the debounce: its release is dropped as a bounce, the button must not stay down (Y's hold ran a
// hold tile, its long hold stopped every sound, A held made Y's next press the A+Y identify)
static void testShortTap() {
  printf("a tap shorter than the debounce\n");
  Buttons b;
  b.reset();
  CHECK(b.edge(BY, true, 1000).kind == EV_NONE);
  CHECK(b.edge(BY, false, 1015).kind == EV_NONE);    // inside 25 ms: dropped for now
  Ev e = runTicks(b, 1020, 4000);
  CHECK(e.kind == EV_PRESS && e.btn == BY);          // the tap, once the line settled
  CHECK(!b.down(BY));
  CHECK(runTicks(b, 4020, 6000).kind == EV_NONE);    // no hold, no long
  // the next press works as always
  b.edge(BY, true, 7000);
  CHECK(b.edge(BY, false, 7100).kind == EV_PRESS);
  // a bounce burst on a press that ends down: down it stays, a hold as usual
  b.edge(BX, true, 8000);
  b.edge(BX, false, 8003);
  b.edge(BX, true, 8006);
  e = runTicks(b, 8020, 8800);
  CHECK(e.kind == EV_HOLD && e.btn == BX);
  b.edge(BX, false, 9000);
  CHECK(!b.down(BX));
}

static void testButtons() {
  printf("the buttons\n");
  Buttons b;
  b.reset();
  CHECK(b.edge(BA, true, 1000).kind == EV_NONE);
  Ev e = b.edge(BA, false, 1200);
  CHECK(e.kind == EV_PRESS && e.btn == BA);
  // a bounce inside 25 ms is ignored
  CHECK(b.edge(BA, true, 1210).kind == EV_NONE && !b.down(BA));
  CHECK(b.edge(BA, false, 1212).kind == EV_NONE && !b.down(BA));   // the bounce's own release
  CHECK(b.tick(1300).kind == EV_NONE && !b.down(BA));
  // a hold: EV_HOLD once at 700 ms, no press when let go
  b.edge(BY, true, 2000);
  e = runTicks(b, 2020, 2800);
  CHECK(e.kind == EV_HOLD && e.btn == BY);
  e = runTicks(b, 2820, 3600);
  CHECK(e.kind == EV_LONG && e.btn == BY);
  CHECK(runTicks(b, 3620, 5000).kind == EV_NONE);   // once each
  CHECK(b.edge(BY, false, 5000).kind == EV_NONE);
  // X held is a hold, never a long (only Y's long stops everything)
  b.edge(BX, true, 6000);
  CHECK(runTicks(b, 6020, 6800).kind == EV_HOLD);
  CHECK(runTicks(b, 6820, 9000).kind == EV_NONE);
  b.edge(BX, false, 9000);
  // A + Y: the combination at 1.5 s, neither gives a hold, a long or a press
  b.edge(BA, true, 10000);
  b.edge(BY, true, 10050);
  e = runTicks(b, 10060, 11700);
  CHECK(e.kind == EV_COMBO);
  CHECK(runTicks(b, 11720, 13000).kind == EV_NONE);
  CHECK(b.edge(BA, false, 13000).kind == EV_NONE && b.edge(BY, false, 13010).kind == EV_NONE);
  // and after it the buttons work as before
  b.edge(BB, true, 14000);
  CHECK(b.edge(BB, false, 14100).kind == EV_PRESS);
  CHECK(b.heldFor(BB, 15000) == 0);
}

static void testPages() {
  printf("the pages\n");
  CHECK(pageCount(true, 2) == 5 && pageCount(false, 0) == 2 && pageCount(true, 0) == 3);
  CHECK(pageAt(0, true, 2).kind == P_HOME && pageAt(1, true, 2).kind == P_NOW);
  CHECK(pageAt(2, true, 2).kind == P_DECK && pageAt(2, true, 2).deck == 0 && pageAt(3, true, 2).deck == 1);
  CHECK(pageAt(4, true, 2).kind == P_GATEWAY && pageAt(5, true, 2).kind == P_HOME && pageAt(-1, true, 2).kind == P_GATEWAY);
  CHECK(pageAt(1, false, 0).kind == P_GATEWAY && pageAt(1, false, 1).kind == P_DECK);
}

static void testActions() {
  printf("what a press does\n");
  Ev pa = {EV_PRESS, BA}, pb = {EV_PRESS, BB}, px = {EV_PRESS, BX}, py = {EV_PRESS, BY};
  Ev hy = {EV_HOLD, BY}, ly = {EV_LONG, BY}, co = {EV_COMBO, 0}, lx = {EV_LONG, BX};
  CHECK(actionFor(pa, P_HOME, false, false) == A_PAGE_PREV && actionFor(pb, P_GATEWAY, false, false) == A_PAGE_NEXT);
  CHECK(actionFor(px, P_DECK, false, false) == A_TILE_NEXT && actionFor(py, P_DECK, false, false) == A_TILE_RUN);
  CHECK(actionFor(py, P_DECK, false, true) == A_NONE && actionFor(hy, P_DECK, false, true) == A_TILE_HOLD);
  // (1.16.3) a tile with a long press: a short press runs it as always, a hold is its second action
  CHECK(actionFor(py, P_DECK, false, false, false, true) == A_TILE_RUN);
  CHECK(actionFor(hy, P_DECK, false, false, false, true) == A_TILE_HOLD);
  CHECK(actionFor(hy, P_DECK, false, false, false, false) == A_NONE);
  CHECK(actionFor(hy, P_DECK, false, false) == A_NONE);
  CHECK(actionFor(px, P_NOW, false, false) == A_VOL_UP && actionFor(py, P_NOW, false, false) == A_VOL_DOWN);
  CHECK(actionFor(px, P_HOME, false, false) == A_NONE && actionFor(py, P_GATEWAY, false, false) == A_NONE);
  CHECK(actionFor(ly, P_HOME, false, false) == A_STOP_ALL && actionFor(lx, P_HOME, false, false) == A_NONE);
  CHECK(actionFor(co, P_NOW, false, false) == A_IDENTIFY && actionFor(co, P_NOW, true, false) == A_IDENTIFY);
  CHECK(actionFor(pa, P_HOME, true, false) == A_WAKE && actionFor(ly, P_HOME, true, false) == A_NONE);
  CHECK(!strcmp(actionName(A_STOP_ALL), "stop_all") && !strcmp(btnName(BY), "y"));
}

static void testCursorVolume() {
  printf("the cursor, the volume, the Y pin\n");
  CHECK(cursorNext(-1, 4) == 0 && cursorNext(3, 4) == 0 && cursorNext(1, 4) == 2 && cursorNext(0, 0) == -1);
  CHECK(cursorClamp(7, 4) == 3 && cursorClamp(-1, 4) == 0 && cursorClamp(2, 0) == -1);
  CHECK(volumeStep(62, 1, 100) == 65 && volumeStep(62, -1, 100) == 55 && volumeStep(98, 1, 90) == 90 && volumeStep(3, -1, 100) == 0);
  CHECK(volumeStep(-1, 1, 100) == 55);
  CHECK(yPinOf("20") == Y_20 && yPinOf("auto") == Y_AUTO && yPinOf("21") == -1 && !strcmp(yPinName(Y_24), "24"));
}

static void testRotation() {
  printf("the buttons turn with the picture\n");
  // at 270 each button is its own letter's place (the real HAT: the labels sit beside A, B, X, Y)
  CHECK(slotOf(BA, 270) == BA && slotOf(BB, 270) == BB && slotOf(BX, 270) == BX && slotOf(BY, 270) == BY);
  // every rotation is a one-to-one map, and the four together turn round once
  for (int r : {0, 90, 180, 270}) {
    bool seen[4] = {false, false, false, false};
    for (uint8_t b = 0; b < NBTN; b++) seen[slotOf(b, r)] = true;
    CHECK(seen[0] && seen[1] && seen[2] && seen[3]);
  }
  // 180 from 270 (90): opposite corners
  CHECK(slotOf(BA, 90) == BY && slotOf(BY, 90) == BA && slotOf(BB, 90) == BX && slotOf(BX, 90) == BB);
  // and the corner each lands on is the frame corner the panel shows there (pihwFlush's mapping)
  int sx, sy;
  frameOfPanel(0, 0, 239, &sx, &sy);
  CHECK(sx == 0 && sy == 239 && slotOf(BA, 0) == BB);
  frameOfPanel(180, 0, 239, &sx, &sy);
  CHECK(sx == 239 && sy == 0 && slotOf(BA, 180) == BX);
}

static void testScreens() {
  printf("the screens chosen, the night\n");
  ScreenList l;
  CHECK(screensParse("home, clock,deck,system", &l) && l.n == 4 && l.kind[1] == P_CLOCK && l.kind[3] == P_SYSTEM);
  CHECK(!screensParse("home,home", &l) && !screensParse("home,tv", &l) && !screensParse("", &l) && !screensParse(" , ", &l));
  char t[80];
  screensText(l, t, sizeof t);
  CHECK(!strcmp(t, "home,clock,deck,system"));
  ScreenList d = defaultScreens();
  CHECK(pageCount(d, true, 2) == 8 && pageCount(d, false, 0) == 5);
  CHECK(pageAt(d, 1, true, 2).kind == P_NOW && pageAt(d, 2, true, 2).kind == P_DECK && pageAt(d, 3, true, 2).deck == 1);
  CHECK(pageAt(d, 4, true, 2).kind == P_CLOCK && pageAt(d, 1, false, 0).kind == P_CLOCK && pageAt(d, -1, false, 0).kind == P_GATEWAY);
  // (PROTOCOL.md 26) ZIGMon's screens: as many pages as show now, X / Y their own
  ScreenList z;
  CHECK(screensParse("home,zigmon,gateway", &z) && pageCount(z, false, 0, 3) == 5 && pageCount(z, false, 0, 0) == 2);
  CHECK(pageAt(z, 1, false, 0, 3).kind == P_ZIGMON && pageAt(z, 3, false, 0, 3).deck == 2 && pageAt(z, 4, false, 0, 3).kind == P_GATEWAY);
  CHECK(pageAt(z, 1, false, 0, 0).kind == P_GATEWAY);
  CHECK(actionFor(Ev{EV_PRESS, BX}, P_ZIGMON, false, false) == A_SCREEN_X && actionFor(Ev{EV_PRESS, BY}, P_ZIGMON, false, false) == A_SCREEN_Y);
  // (1.15.0) a ZIGMon screen's X that asks a hold: a press does nothing, a hold runs it
  CHECK(actionFor(Ev{EV_PRESS, BX}, P_ZIGMON, false, false, true) == A_NONE);
  CHECK(actionFor(Ev{EV_HOLD, BX}, P_ZIGMON, false, false, true) == A_SCREEN_X);
  CHECK(actionFor(Ev{EV_HOLD, BX}, P_ZIGMON, false, false, false) == A_NONE);
  // (1.15.0) the button map: "fixed" keeps each button as printed whatever the rotation; "turn" is slotOf
  for (int rot : {0, 90, 180, 270})
    for (uint8_t b = 0; b < 4; b++) {
      CHECK(slotFor(b, rot, true) == b);
      CHECK(slotFor(b, rot, false) == slotOf(b, rot));
    }
  CHECK(actionFor(Ev{EV_PRESS, BY}, P_ZIGMON, false, true) == A_NONE && actionFor(Ev{EV_HOLD, BY}, P_ZIGMON, false, true) == A_SCREEN_Y);
  CHECK(defaultScreens().kind[3] == P_ZIGMON);
  CHECK(nightNow(23, 22, 7) && nightNow(3, 22, 7) && !nightNow(12, 22, 7) && nightNow(10, 9, 17) && !nightNow(17, 9, 17) && !nightNow(5, 6, 6));
}

// (1.15.3) the cursor passes the tiles that only show (readings, a status) by; X held goes back
static void testCursorRo() {
  bool ok1[4] = {false, true, false, true};
  CHECK(cursorRunnable(ok1, 4) == 2);
  CHECK(cursorStep(-1, ok1, 4, 1) == 1 && cursorStep(1, ok1, 4, 1) == 3 && cursorStep(3, ok1, 4, 1) == 1);
  CHECK(cursorStep(1, ok1, 4, -1) == 3 && cursorStep(3, ok1, 4, -1) == 1 && cursorStep(-1, ok1, 4, -1) == 3);
  CHECK(cursorKeep(0, ok1, 4) == 1 && cursorKeep(3, ok1, 4) == 3 && cursorKeep(9, ok1, 4) == 1 && cursorKeep(2, ok1, 4) == 3);
  bool none[2] = {false, false};
  CHECK(cursorStep(0, none, 2, 1) == -1 && cursorKeep(0, none, 2) == -1 && cursorRunnable(none, 2) == 0);
  bool one[1] = {true};
  CHECK(cursorStep(0, one, 1, 1) == 0 && cursorKeep(-1, one, 1) == 0);
  CHECK(cursorStep(0, one, 0, 1) == -1);
  CHECK(actionFor(Ev{EV_HOLD, BX}, P_DECK, false, false) == A_TILE_PREV);
  CHECK(actionFor(Ev{EV_PRESS, BX}, P_DECK, false, false) == A_TILE_NEXT);
  CHECK(actionFor(Ev{EV_HOLD, BX}, P_NOW, false, false) == A_NONE);   // the volume pages keep theirs
  CHECK(actionFor(Ev{EV_HOLD, BX}, P_ZIGMON, false, false, true) == A_SCREEN_X);
  CHECK(strcmp(actionName(A_TILE_PREV), "tile_prev") == 0);
}

int main() {
  testRotation();
  testScreens();
  testButtons();
  testShortTap();
  testPages();
  testActions();
  testCursorVolume();
  testCursorRo();
  printf("Pirate Audio: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
