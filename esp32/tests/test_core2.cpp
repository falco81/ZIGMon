// (1.14.0) Native tests of the M5Stack Core2's portable logic (core2_logic.h): the power chip's register writes for
// the speaker's amplifier, the vibration motor and the LED (AXP192 and AXP2101, as M5Unified writes them), the
// battery from the ADC bytes, the touch buttons and swipes, the deck's grid and its tile ids and texts.
#include <stdio.h>
#include <string.h>

#include <string>

#include "../ZigmonGateway/core2_logic.h"

using namespace gw::core2;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

static void testPmic() {
  printf("the power chip\n");
  CHECK(pmicFromId(0x03) == PMIC_AXP192 && pmicFromId(0x4A) == PMIC_AXP2101 && pmicFromId(0x00) == PMIC_NONE);
  RegOp o[MAX_OPS];
  // AXP192 GPIO2: 0x06 floating = the amplifier on, 0x05 low = off (M5Unified AXP192_Class::_set_GPIO0_2)
  CHECK(speakerOps(PMIC_AXP192, true, o) == 1 && o[0].reg == 0x93 && o[0].set == 0x06 && o[0].keep == 0);
  CHECK(speakerOps(PMIC_AXP192, false, o) == 1 && o[0].set == 0x05);
  // AXP2101 ALDO3 at 3.3 V: 0x94 = 28, enable 0x90 bit 2 (AXP2101_Class::_set_LDO num 2)
  CHECK(speakerOps(PMIC_AXP2101, true, o) == 2 && o[0].reg == 0x94 && o[0].set == 28 && o[1].reg == 0x90 &&
        o[1].set == 0x04 && o[1].keep == 0xFF);
  CHECK(speakerOps(PMIC_AXP2101, false, o) == 2 && o[1].set == 0x00 && o[1].keep == 0xFB);
  CHECK(speakerOps(PMIC_NONE, true, o) == 0);
  // the motor: AXP192 LDO3 (0x28 low nibble, 0x12 bit 3), AXP2101 DLDO1 (0x99, 0x90 bit 7)
  CHECK(vibrationOps(PMIC_AXP192, 100, o) == 2 && o[0].reg == 0x28 && o[0].set == 15 && o[0].keep == 0xF0 &&
        o[1].reg == 0x12 && o[1].set == 0x08);
  CHECK(vibrationOps(PMIC_AXP192, 0, o) == 2 && o[0].set == 0 && o[1].set == 0 && o[1].keep == 0xF7);
  CHECK(vibrationOps(PMIC_AXP2101, 100, o) == 2 && o[0].reg == 0x99 && o[0].set == 28 && o[1].reg == 0x90 &&
        o[1].set == 0x80);
  CHECK(vibrationOps(PMIC_AXP2101, 0, o) == 2 && o[1].keep == 0x7F);
  // the LED: AXP192 PWM on GPIO1 (255 = dark), AXP2101 CHGLED on/off only
  CHECK(ledOps(PMIC_AXP192, 0, o) == 2 && o[0].reg == 0x92 && o[0].set == 0x02 && o[1].reg == 0x9A && o[1].set == 255);
  CHECK(ledOps(PMIC_AXP192, 255, o) == 2 && o[1].set == 0);
  CHECK(ledOps(PMIC_AXP2101, 1, o) == 1 && o[0].reg == 0x69 && o[0].set == 0x35);
  CHECK(ledOps(PMIC_AXP2101, 0, o) == 1 && o[0].set == 0x05);
  CHECK(adcOps(PMIC_AXP192, o) == 1 && o[0].reg == 0x82 && o[0].set == 0x80);
  CHECK(adcOps(PMIC_AXP2101, o) == 1 && o[0].reg == 0x30);
}

static void testBattery() {
  printf("the battery\n");
  // AXP192: 12 bits x 1.1 mV (0x78 hi, 0x79 low nibble): 3700 mV = 3364 steps = 0xD24
  CHECK(battVoltReg(PMIC_AXP192) == 0x78 && battVoltReg(PMIC_AXP2101) == 0x34);
  CHECK(battMv(PMIC_AXP192, 0xD2, 0x04) == 3700);
  // AXP2101: 14 bits, 1 mV (0x34 hi & 0x3F, 0x35)
  CHECK(battMv(PMIC_AXP2101, 0x0F, 0xA0) == 4000);
  CHECK(battMv(PMIC_AXP2101, 0xC0 | 0x0F, 0xA0) == 4000);   // the top two bits are not the voltage
  CHECK(charging(PMIC_AXP192, 0x04) && !charging(PMIC_AXP192, 0x00));
  CHECK(charging(PMIC_AXP2101, 0x20) && !charging(PMIC_AXP2101, 0x40) && !charging(PMIC_AXP2101, 0x00));
  CHECK(battPercent(0) == -1 && battPercent(3300) == 0 && battPercent(4150) == 100 && battPercent(4200) == 100);
  CHECK(battPercent(3725) == 50);
}

static void testScreen() {
  printf("the screen\n");
  CHECK(touchButton(10, 250) == 0 && touchButton(160, 260) == 1 && touchButton(310, 270) == 2);
  CHECK(touchButton(160, 200) == -1 && touchButton(-1, 250) == -1);
  CHECK(swipe(250, 100, 100, 110) == 1 && swipe(100, 100, 250, 90) == -1);
  CHECK(swipe(100, 100, 140, 100) == 0 && swipe(100, 100, 200, 200) == 0);
  CHECK(nextPage(0, 1, 3) == 1 && nextPage(2, 1, 3) == 0 && nextPage(0, -1, 3) == 2 && nextPage(0, 1, 0) == 0);
  CHECK(wifiBars(0) == 0 && wifiBars(-50) == 4 && wifiBars(-60) == 3 && wifiBars(-70) == 2 && wifiBars(-85) == 1 &&
        wifiBars(-95) == 0);
  // the deck's grid: 3 x 2 tiles inside the screen, under the status bar, not overlapping
  Rect a = tileRect(3, 2, 0), b = tileRect(3, 2, 1), f = tileRect(3, 2, 5);
  CHECK(a.x == DECK_GAP && a.y == DECK_TOP && a.w > 90 && a.h > 90);
  CHECK(b.x >= a.x + a.w && f.x + f.w <= SCREEN_W && f.y + f.h <= DECK_BOTTOM);
  CHECK(tileAt(3, 2, a.x + 5, a.y + 5) == 0 && tileAt(3, 2, f.x + 5, f.y + 5) == 5 && tileAt(3, 2, 1, 1) == -1);
  Rect one = tileRect(1, 1, 0);
  CHECK(one.w == SCREEN_W - 2 * DECK_GAP && one.h == DECK_BOTTOM - DECK_TOP);
}

static void testDeck() {
  printf("the deck's pages\n");
  CHECK(validTileId("plug:Kitchen-1") && validTileId("calc:sum.power_x") && !validTileId("") && !validTileId("a b") &&
        !validTileId("a/b"));
  char id48[49];
  memset(id48, 'a', 48);
  id48[48] = 0;
  CHECK(!validTileId(id48));
  id48[47] = 0;
  CHECK(validTileId(id48));
  CHECK(validGrid(1, 1) && validGrid(4, 3) && !validGrid(5, 1) && !validGrid(1, 4) && !validGrid(0, 1));
  char out[8];
  copyText(out, sizeof out, "Ku\xc4\x8d" "hyn\xc4\x9b");   // "Kuchyně": a cut never splits the e-caron
  CHECK(strcmp(out, "Ku\xc4\x8dhyn") == 0);
  copyText(out, sizeof out, "a\tb\x01" "c");
  CHECK(strcmp(out, "abc") == 0);
  CHECK(tileStateOf("on") == T_ON && tileStateOf("alert") == T_ALERT && tileStateOf("?") == T_UNKNOWN &&
        !strcmp(tileStateName(T_BUSY), "busy"));
}

static void testHoldAndMic() {
  printf("the siren's hold button, the built-in microphone\n");
  HoldButton h;
  CHECK(h.update(100, true, true) == H_NONE && h.pct(100) == 0);   // not pressed: nothing
  h.begin(1000);
  CHECK(h.update(1000 + HOLD_MS - 1, true, true) == H_NONE && h.pct(1000 + HOLD_MS / 2) == 50);
  CHECK(h.update(1000 + HOLD_MS, true, true) == H_START && h.pct(1000 + HOLD_MS) == 100);
  CHECK(h.update(1000 + HOLD_MS + 50, true, true) == H_NONE);       // starts once
  CHECK(h.end() == H_STOP && h.end() == H_NONE);                    // the lift stops it, once
  h.begin(0);
  CHECK(h.update(HOLD_MS - 100, true, true) == H_NONE && h.end() == H_NONE);   // a short tap: nothing
  h.begin(0);
  CHECK(h.update(HOLD_MS + 10, true, false) == H_NONE && h.end() == H_NONE);   // not allowed (silent): no siren
  h.begin(0);
  CHECK(h.update(HOLD_MS, true, true) == H_START && h.update(HOLD_MS + 5, false, true) == H_STOP);   // slid off
  CHECK(HOLD_MS == 700 && screenSoundAllowed(false) && !screenSoundAllowed(true));
  CHECK(recordFromOf("builtin") == REC_BUILTIN && recordFromOf("bluetooth") == REC_BLUETOOTH &&
        recordFromOf("mic") == -1 && recordFromOf(nullptr) == -1 && !strcmp(recordFromName(REC_BLUETOOTH), "bluetooth"));
  CHECK(recordProblem(REC_BUILTIN, false, false, false) == nullptr);   // speaker role, Bluetooth down: the mic records
  CHECK(recordProblem(REC_BUILTIN, true, false, true) != nullptr);
  CHECK(recordProblem(REC_BLUETOOTH, false, false, true) != nullptr && recordProblem(REC_BLUETOOTH, false, true, false) != nullptr &&
        recordProblem(REC_BLUETOOTH, false, true, true) == nullptr);
  CHECK(MIC_PDM_CLK == 0 && MIC_PDM_DATA == 34);
  MicFilter f;
  int16_t y = 0;
  for (int i = 0; i < 20000; i++) y = f.step(1000);   // a constant (DC) dies away
  CHECK(y > -200 && y < 200);
  MicFilter g;
  CHECK(g.step(100) == 100 * MIC_GAIN);   // the gain on a fresh step (the mean still 0)
  MicFilter c;
  CHECK(c.step(30000) == 32767 && c.step(-30000) == -32768);       // clipped, not wrapped
}

// (1.15.4) empty slots, the tile's look and its accent
static void testLooks() {
  CHECK(isGapId("-") && !isGapId("--") && !isGapId("") && !isGapId(nullptr) && validTileId("-"));
  Tile t{};
  t.gap = true;
  CHECK(!tileRuns(t));
  t.gap = false;
  CHECK(tileRuns(t));
  t.ro = true;
  CHECK(!tileRuns(t));
  CHECK(tileStyleOf("neon") == TS_NEON && tileStyleOf("contrast") == TS_CONTRAST && tileStyleOf("classic") == TS_CLASSIC);
  CHECK(tileStyleOf("sparkly") == TS_CLASSIC && tileStyleOf(nullptr) == TS_CLASSIC && tileStyleOf("") == TS_CLASSIC);
  for (int i = 0; i < TS_STYLES; i++) CHECK(tileStyleOf(tileStyleName(i)) == i);
  CHECK(strcmp(tileStyleName(99), "classic") == 0);
  uint32_t a = 0;
  CHECK(tileAccentOf("#3fB950", &a) && a == 0x3FB950);
  CHECK(!tileAccentOf("3fb950", &a) && !tileAccentOf("#3fb95", &a) && !tileAccentOf("#3fb95g", &a) && !tileAccentOf(nullptr, &a));
  // each look differs from classic and the state still reads
  Tile on{};
  on.state = T_ON;
  TileLook classic = tileLook(on);
  CHECK(classic.border == 0x3FB950 && classic.bar == 0x3FB950 && classic.bg == 0x161B22);   // today's tile
  for (int s = 1; s < TS_STYLES; s++) {
    Tile x = on;
    x.style = (uint8_t)s;
    TileLook k = tileLook(x);
    CHECK(k.bg != classic.bg || k.border != classic.border || k.bar != classic.bar || k.band != classic.band
          || k.dot != classic.dot || k.bigLabel != classic.bigLabel);
    Tile off = x;
    off.state = T_OFF;
    TileLook ko = tileLook(off);
    CHECK(ko.bg != k.bg || ko.border != k.border || ko.bar != k.bar || ko.band != k.band || ko.dot != k.dot);   // on vs off
    Tile al = x;
    al.state = T_ALERT;
    al.haveAccent = true;
    al.accent = 0x123456;
    TileLook ka = tileLook(al);   // an alert stays red whatever the accent
    CHECK(ka.border == 0xF85149 || ka.bar == 0xF85149 || ka.band != LOOK_NONE || ka.dot == 0xF85149 || s == TS_CONTRAST
          || s == TS_FILL);
  }
  Tile acc = on;
  acc.style = TS_NEON;
  acc.haveAccent = true;
  acc.accent = 0xA371F7;
  CHECK(tileLook(acc).border == 0xA371F7);   // the accent replaces the look's colour
  Tile ro = on;
  ro.ro = true;
  CHECK(tileLook(ro).bg != classic.bg);   // shows only: quieter
}

// (PROTOCOL.md 26) the screen's pages chosen and ordered, ZIGMon's screens among them as on the Pi's HAT
static void testScreenList() {
  printf("the screen's pages: home, deck, zigmon, audio, gateway\n");
  ScrList d = scrDefault();
  char t[64];
  scrText(d, t, sizeof t);
  CHECK(!strcmp(t, "home,deck,zigmon,audio,gateway"));
  ScrList l = d;
  CHECK(scrParse("zigmon, home,gateway", &l) && l.n == 3 && l.kind[0] == SK_ZIGMON && l.kind[2] == SK_GATEWAY);
  ScrList keep = l;
  CHECK(!scrParse("home,home", &l) && !scrParse("home,clock", &l) && !scrParse("", &l) && !scrParse(" , ", &l) &&
        l.n == keep.n && l.kind[0] == keep.kind[0]);   // refused: untouched
  // the default with 2 deck pages, 3 of ZIGMon's screens showing, the audio module off: home, 2 deck, 3 zigmon, gateway
  CHECK(scrPages(d, false, 2, 3) == 7);
  CHECK(scrPageAt(d, 0, false, 2, 3).kind == SK_HOME);
  CHECK(scrPageAt(d, 2, false, 2, 3).kind == SK_DECK && scrPageAt(d, 2, false, 2, 3).index == 1);
  CHECK(scrPageAt(d, 3, false, 2, 3).kind == SK_ZIGMON && scrPageAt(d, 3, false, 2, 3).index == 0);
  CHECK(scrPageAt(d, 5, false, 2, 3).kind == SK_ZIGMON && scrPageAt(d, 5, false, 2, 3).index == 2);
  CHECK(scrPageAt(d, 6, false, 2, 3).kind == SK_GATEWAY && scrPageAt(d, 7, false, 2, 3).kind == SK_HOME);   // around
  CHECK(scrPages(d, true, 2, 3) == 8 && scrPageAt(d, 6, true, 2, 3).kind == SK_AUDIO);
  // none of ZIGMon's screens show (none sent, or none in their hours): the kind takes no page
  CHECK(scrPages(d, false, 0, 0) == 2 && scrPageAt(d, 1, false, 0, 0).kind == SK_GATEWAY);
  CHECK(scrFirstOf(d, SK_ZIGMON, false, 2, 3) == 3 && scrFirstOf(d, SK_ZIGMON, false, 2, 0) == -1);
  // "zigmon" taken out: the ZIGMon screens are off
  CHECK(scrParse("home,deck,gateway", &l) && !scrHas(l, SK_ZIGMON) && scrPages(l, false, 1, 5) == 3);
  // a list with nothing to show now still has a page: home
  CHECK(scrParse("zigmon", &l) && scrPages(l, false, 0, 0) == 1 && scrPageAt(l, 0, false, 0, 0).kind == SK_HOME);
}

int main() {
  printf("== the M5Stack Core2 (core2_logic.h)\n");
  testScreenList();
  testLooks();
  testPmic();
  testBattery();
  testScreen();
  testDeck();
  testHoldAndMic();
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
