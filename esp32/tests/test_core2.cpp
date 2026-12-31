// (1.14.0) Native tests of the M5Stack Core2's portable logic (core2_logic.h): the power chip's register writes for
// the speaker's amplifier, the vibration motor and the LED (AXP192 and AXP2101, as M5Unified writes them), the
// battery from the ADC bytes, the touch buttons and swipes, the deck's grid and its tile ids and texts.
#include <stdio.h>
#include <string.h>

#include <string>

#include "../ZigmonGateway/backlight_logic.h"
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
  // (screen 1.4.0) 1..100 = 2.5 .. 3.3 V on both (the motor starts at about 2.3 V): AXP192 7..15, AXP2101 20..28
  CHECK(vibrationOps(PMIC_AXP192, 1, o) == 2 && o[0].set == 7 && vibrationOps(PMIC_AXP192, 50, o) && o[0].set == 11);
  CHECK(vibrationOps(PMIC_AXP2101, 1, o) == 2 && o[0].set == 20 && vibrationOps(PMIC_AXP2101, 50, o) && o[0].set == 24);
  for (int st = 1; st <= 100; st++) {
    vibrationOps(PMIC_AXP2101, (uint8_t)st, o);
    CHECK(o[0].set >= 20 && o[0].set <= 28);   // never under 2.5 V
  }
  uint16_t seg[HAP_MAX];
  CHECK(hapticPattern(HAP_TAP, seg) == 1 && seg[0] >= 35 && seg[0] <= 50);
  CHECK(hapticPattern(HAP_HOLD, seg) == 3 && seg[0] >= 35 && seg[2] >= 35 && seg[1] > 0);
  CHECK(hapticPattern(HAP_ALERT, seg) == 5 && seg[0] > 100 && seg[4] > 100);
  // the charger: 4.2 V, 190 mA (AXP192, 0x33 = 0xC1, its end current kept), the RTC's cell, a 6 s power off
  CHECK(chargerOps(PMIC_AXP192, o) == 3 && o[0].reg == 0x33 && o[0].set == 0xC1 && o[0].keep == 0x10 && o[1].reg == 0x35 &&
        o[1].set == 0xA2 && o[2].reg == 0x36 && (o[2].set & 0x03) == 0x01 && (o[2].set & 0x08));
  CHECK(chargerOps(PMIC_AXP2101, o) == 3 && o[0].reg == 0x62 && o[0].set == 0x08 && o[1].reg == 0x64 && o[1].set == 0x03 &&
        o[2].reg == 0x27 && o[2].set == 0x01 && chargerOps(PMIC_NONE, o) == 0);
  CHECK(vibrationOps(PMIC_AXP2101, 100, o) == 2 && o[0].reg == 0x99 && o[0].set == 28 && o[1].reg == 0x90 &&
        o[1].set == 0x80);
  CHECK(vibrationOps(PMIC_AXP2101, 0, o) == 2 && o[1].keep == 0x7F);
  // the LED: AXP192 PWM on GPIO1 (255 = dark), AXP2101 CHGLED on/off only
  CHECK(ledOps(PMIC_AXP192, 0, o) == 2 && o[0].reg == 0x92 && o[0].set == 0x02 && o[1].reg == 0x9A && o[1].set == 255);
  CHECK(ledOps(PMIC_AXP192, 255, o) == 2 && o[1].set == 0);
  CHECK(ledOps(PMIC_AXP2101, 1, o) == 1 && o[0].reg == 0x69 && o[0].set == 0x35);
  CHECK(ledOps(PMIC_AXP2101, 0, o) == 1 && o[0].set == 0x05);
  // (screen 1.4.0) AXP192: the battery's voltage and current, ACIN, VBUS (0x82 bits 7..2), the chip's temperature (0x83 bit 7)
  CHECK(adcOps(PMIC_AXP192, o) == 3 && o[0].reg == 0x82 && o[0].set == 0xFF && o[0].keep == 0 && o[1].reg == 0x83 &&
        o[1].set == 0x80 && o[1].keep == 0xFF && o[2].reg == 0xB8 && o[2].set == 0x80);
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
  // (screen 1.4.0) the AXP192's charge status 0x01 bit 6 (0x00 bit 2 is only the current's direction)
  CHECK(statusReg(PMIC_AXP192) == 0x01 && charging(PMIC_AXP192, 0x40) && !charging(PMIC_AXP192, 0x04) && !charging(PMIC_AXP192, 0x00));
  CHECK(battConnected(PMIC_AXP192, 0x00, 0x20) && !battConnected(PMIC_AXP192, 0xFF, 0xDF));
  CHECK(battConnected(PMIC_AXP2101, 0x08, 0x00) && !battConnected(PMIC_AXP2101, 0xF7, 0xFF) && !battConnected(PMIC_NONE, 0xFF, 0xFF));
  CHECK(charging(PMIC_AXP2101, 0x20) && !charging(PMIC_AXP2101, 0x40) && !charging(PMIC_AXP2101, 0x00));
  CHECK(battPercent(0) == -1 && battPercent(3300) == 0 && battPercent(4150) == 100 && battPercent(4200) == 100);
  // (screen 1.4.0) a Li-ion curve, not a straight line: 3.80 V is half, 3.70 V a fifth, 4.05 V nine tenths
  CHECK(battPercent(3800) == 50 && battPercent(3700) == 20 && battPercent(4050) == 90 && battPercent(3400) == 2);
  for (int mv = 3300; mv < 4200; mv += 7) CHECK(battPercent((uint16_t)mv) <= battPercent((uint16_t)(mv + 7)));   // never down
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
  // (1.16.3) a press on a deck tile: kept while the finger stays on it; slid off or swiped, it ends
  CHECK(pressKept(2, 2, 100, 100, 104, 98));
  CHECK(!pressKept(3, 2, 100, 100, 180, 100) && !pressKept(-1, 2, 100, 100, 100, 230));
  CHECK(!pressKept(2, 2, 100, 100, 30, 105));   // a swipe that has not left the (wide) tile yet
  CHECK(!pressKept(2, -1, 100, 100, 100, 100));
  MicFilter m;   // a microphone stuck at its lowest, then a full-scale step: the mean does not wrap round
  for (int i = 0; i < 40000; i++) m.step(-32768);
  int16_t last = 0;
  for (int i = 0; i < 200; i++) last = m.step(32767);
  CHECK(last == 32767);   // (it wrapped: the mean jumped to the top and the step came out silent)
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
  printf("the screen's pages: home, deck, zigmon, audio, gateway, battery\n");
  ScrList d = scrDefault(), l0;
  char t[64];
  scrText(d, t, sizeof t);
  CHECK(!strcmp(t, "home,deck,zigmon,audio,gateway,battery"));
  CHECK(scrParse("battery,home", &l0) && l0.n == 2 && l0.kind[0] == SK_BATTERY && !strcmp(scrKindName(SK_BATTERY), "battery"));
  ScrList l = d;
  CHECK(scrParse("zigmon, home,gateway", &l) && l.n == 3 && l.kind[0] == SK_ZIGMON && l.kind[2] == SK_GATEWAY);
  ScrList keep = l;
  CHECK(!scrParse("home,home", &l) && !scrParse("home,clock", &l) && !scrParse("", &l) && !scrParse(" , ", &l) &&
        l.n == keep.n && l.kind[0] == keep.kind[0]);   // refused: untouched
  // the default with 2 deck pages, 3 of ZIGMon's screens showing, the audio module off: home, 2 deck, 3 zigmon, gateway,
  // battery
  CHECK(scrPages(d, false, 2, 3) == 8);
  CHECK(scrPageAt(d, 0, false, 2, 3).kind == SK_HOME);
  CHECK(scrPageAt(d, 2, false, 2, 3).kind == SK_DECK && scrPageAt(d, 2, false, 2, 3).index == 1);
  CHECK(scrPageAt(d, 3, false, 2, 3).kind == SK_ZIGMON && scrPageAt(d, 3, false, 2, 3).index == 0);
  CHECK(scrPageAt(d, 5, false, 2, 3).kind == SK_ZIGMON && scrPageAt(d, 5, false, 2, 3).index == 2);
  CHECK(scrPageAt(d, 6, false, 2, 3).kind == SK_GATEWAY && scrPageAt(d, 7, false, 2, 3).kind == SK_BATTERY &&
        scrPageAt(d, 8, false, 2, 3).kind == SK_HOME);   // around
  CHECK(scrPages(d, true, 2, 3) == 9 && scrPageAt(d, 6, true, 2, 3).kind == SK_AUDIO);
  // none of ZIGMon's screens show (none sent, or none in their hours): the kind takes no page
  CHECK(scrPages(d, false, 0, 0) == 3 && scrPageAt(d, 1, false, 0, 0).kind == SK_GATEWAY);
  CHECK(scrFirstOf(d, SK_ZIGMON, false, 2, 3) == 3 && scrFirstOf(d, SK_ZIGMON, false, 2, 0) == -1);
  // "zigmon" taken out: the ZIGMon screens are off
  CHECK(scrParse("home,deck,gateway", &l) && !scrHas(l, SK_ZIGMON) && scrPages(l, false, 1, 5) == 3);
  // a list with nothing to show now still has a page: home
  CHECK(scrParse("zigmon", &l) && scrPages(l, false, 0, 0) == 1 && scrPageAt(l, 0, false, 0, 0).kind == SK_HOME);
}

// (screen 1.4.0) the power chip in full: the Battery page's values, estimates, texts, the chart's ring
static void testPower() {
  printf("the power chip in full (the Battery page)\n");
  // AXP192: VBUS 5000 mV = 2941 steps of 1.7 mV = 0xB7D (hi 0xB7, lo 0x0D); 0.375 mA steps; 13-bit 0.5 mA currents
  CHECK(adc12(0xB7, 0x0D) == 0xB7D && axp192Mv17(0xB7, 0x0D) == 4999);
  CHECK(axp192VbusMa(0x32, 0x00) == 300 && axp192AcinMa(0x10, 0x00) == 160);
  CHECK(adc13(0x0F, 0x00) == 480 && axp192BattMa(0x0F, 0x00) == 240 && axp192BattMa(0x0F, 0xE0) == 240);   // low 5 bits only
  // the chip's temperature: 0.1 C from -144.7 C (raw 0x6E0 = 1760 -> 31.3 C)
  CHECK(axp192TempC10(0x6E, 0x00) == 313);
  // AXP2101: 14 bits; its die 22 C + (7274 - raw) / 20 (raw 7074 -> 32 C)
  CHECK(adc14(0xDB, 0xA2) == 0x1BA2 && axp2101TempC10(0x1B, 0xA2) == 320);
  Power p{};
  p.pmic = PMIC_AXP192;
  p.battMv = 4000;
  p.haveBattMa = true;
  p.battMa = -150;
  int32_t mw = 0;
  CHECK(battMw(p, &mw) && mw == -600);
  p.haveBattMa = false;
  CHECK(!battMw(p, &mw));   // the AXP2101: no current, no power
  p.vbus = true;
  p.charging = true;
  CHECK(!strcmp(powerSource(p), "USB, charging"));
  p.charging = false;
  CHECK(!strcmp(powerSource(p), "USB, battery full"));
  p.vbus = false;
  CHECK(!strcmp(powerSource(p), "Battery"));
  p.battMv = 0;
  CHECK(!strcmp(powerSource(p), "Unknown"));
  // estimates: 390 mAh; discharging 50 % at 195 mA = 1 h; charging slows past 80 %
  CHECK(etaFromCurrent(50, -195, false) == 60);
  CHECK(etaFromCurrent(50, 195, false) == -1 && etaFromCurrent(50, 0, false) == -1 && etaFromCurrent(-1, -100, false) == -1);
  CHECK(etaFromCurrent(50, 390, true) == 30 + 12);    // half the battery in 30 min, the last fifth counted twice (12)
  CHECK(etaFromCurrent(90, 390, true) == 6 + 6);
  CHECK(etaFromCurrent(100, 390, true) == -1 && etaFromCurrent(50, -100, true) == -1);
  // from the trend (no current): 80 -> 78 % in 10 min: 78 % left = 390 min
  CHECK(etaFromTrend(80, 78, 600, false) == 390);
  CHECK(etaFromTrend(60, 62, 600, true) == 190);
  CHECK(etaFromTrend(80, 80, 600, false) == -1 && etaFromTrend(80, 82, 600, false) == -1 && etaFromTrend(80, 70, 60, false) == -1);
  char t[32];
  etaText(45, t, sizeof t);
  CHECK(!strcmp(t, "45 min"));
  etaText(80, t, sizeof t);
  CHECK(!strcmp(t, "1 h 20 min"));
  etaText(3000, t, sizeof t);
  CHECK(!strcmp(t, "50 h"));
  etaText(-1, t, sizeof t);
  CHECK(!t[0]);
  voltText(4097, t, sizeof t);
  CHECK(!strcmp(t, "4.09 V"));
  tempText(313, t, sizeof t);
  CHECK(!strcmp(t, "31.3 \xC2\xB0" "C"));
  tempText(-55, t, sizeof t);
  CHECK(!strcmp(t, "-5.5 \xC2\xB0" "C"));
  // the AXP192's burst 0x56..0x7F: VBUS 5 V (0xB7D), 300 mA, the chip 31.3 C, the battery 3.7 V, charging 240 mA, APS 4.9 V
  uint8_t bu[AXP192_BURST_LEN] = {0};
  auto put = [&](uint8_t reg, uint8_t hi, uint8_t lo) { bu[reg - AXP192_BURST_AT] = hi; bu[reg - AXP192_BURST_AT + 1] = lo; };
  put(0x5A, 0xB7, 0x0D); put(0x5C, 0x32, 0x00); put(0x5E, 0x6E, 0x00); put(0x78, 0xD2, 0x04); put(0x7A, 0x0F, 0x00);
  put(0x7E, 0xDA, 0x0C);   // 3500 x 1.4 mV
  CHECK(AXP192_BURST_LEN == 42);
  Axp192Adc ad = axp192Burst(bu);
  CHECK(ad.vbusMv == 4999 && ad.vbusMa == 300 && ad.tempC10 == 313 && ad.battMv == 3700 && ad.chargeMa == 240 && ad.dischargeMa == 0 &&
        ad.apsMv == 4900 && ad.acinMv == 0);
  // the coulomb counter: 0.364 mAh a count (65536 x 0.5 / 3600 / 25): 9890 more in than out = 3600 mAh, 11 = 4 mAh
  uint8_t cc[8] = {0, 0, 0x26, 0xA2, 0, 0, 0, 0};
  CHECK(axp192CoulombMah(cc) == 3600);
  uint8_t cd[8] = {0, 0, 0, 0x0B + 5, 0, 0, 0, 0x0B + 5 + 11};
  CHECK(axp192CoulombMah(cd) == -4);
  // the RTC (BM8563): BCD, VL, the century; 2026-12-30 13:45:07 UTC (a Wednesday)
  int64_t u = 0;
  uint8_t rt[7];
  int64_t when = daysFromCivil(2026, 12, 30) * 86400 + 13 * 3600 + 45 * 60 + 7;
  CHECK(daysFromCivil(1970, 1, 1) == 0 && daysFromCivil(2000, 3, 1) == 11017);
  rtcEncode(when, rt);
  CHECK(rt[0] == 0x07 && rt[1] == 0x45 && rt[2] == 0x13 && rt[3] == 0x30 && rt[4] == 3 && rt[5] == 0x12 && rt[6] == 0x26);
  CHECK(rtcDecode(rt, &u) && u == when);
  rt[0] |= 0x80;   // VL: lost its supply
  CHECK(!rtcDecode(rt, &u));
  uint8_t bad[7] = {0x00, 0x00, 0x25, 0x01, 0, 0x01, 0x24};   // hour 25
  CHECK(!rtcDecode(bad, &u));
  rtcEncode(daysFromCivil(2028, 2, 29) * 86400, rt);   // a leap day
  CHECK(rt[3] == 0x29 && rt[5] == 0x02 && rt[6] == 0x28 && rtcDecode(rt, &u) && u == daysFromCivil(2028, 2, 29) * 86400);
  // the ring: the last 60, the oldest first; the ranges of what was measured
  static PowerRing r;
  uint16_t lo = 0, hi = 0;
  int16_t alo = 0, ahi = 0;
  CHECK(!r.mvRange(&lo, &hi) && !r.maRange(&alo, &ahi));
  for (int i = 0; i < 70; i++) r.push(PowerSample{(uint16_t)(3900 + i), (int16_t)(i % 2 ? INT16_MIN : -100 - i), 50, 0});
  CHECK(r.n == POWER_SAMPLES && r.at(0).mv == 3910 && r.at(POWER_SAMPLES - 1).mv == 3969);
  CHECK(r.mvRange(&lo, &hi) && lo == 3910 && hi == 3969);
  CHECK(r.maRange(&alo, &ahi) && alo == -168 && ahi == -110);
  // the power button: AXP192 0x46 bit 1 a click, bit 0 a long press; AXP2101 0x49 bit 3 / bit 2
  RegOp o[MAX_OPS];
  CHECK(pekStatusReg(PMIC_AXP192) == 0x46 && pekStatusReg(PMIC_AXP2101) == 0x49 && pekStatusReg(PMIC_NONE) == 0);
  CHECK(pekOf(PMIC_AXP192, 0x02) == PEK_SHORT && pekOf(PMIC_AXP192, 0x01) == PEK_LONG && pekOf(PMIC_AXP192, 0xFC) == PEK_NONE);
  CHECK(pekOf(PMIC_AXP2101, 0x08) == PEK_SHORT && pekOf(PMIC_AXP2101, 0x04) == PEK_LONG && pekOf(PMIC_AXP2101, 0x03) == PEK_NONE);
  CHECK(pekOf(PMIC_AXP192, 0x03) == PEK_SHORT);   // both at once: the click counts
  CHECK(pekEnableOps(PMIC_AXP192, o) == 1 && o[0].reg == 0x42 && o[0].set == 0x03 && o[0].keep == 0xFF);
  CHECK(pekEnableOps(PMIC_AXP2101, o) == 1 && o[0].reg == 0x41 && o[0].set == 0x0C && pekEnableOps(PMIC_NONE, o) == 0);
}

// (screen 1.4.0) the backlight, as the Pi's (backlight_logic.h, shared with mod_pirateaudio.cpp)
static void testBacklight() {
  printf("the backlight: in use, dimmed, night, silent, identify; the next page by itself; the power button; 180 degrees\n");
  namespace bl = gw::backlight;
  bl::Set s{60, 10, 5, 60, 22, 7, true};
  CHECK(bl::level(s, 12, 0, false, false).level == 60 && !bl::level(s, 12, 0, false, false).idle);
  // untouched past "Dim after": dimmed (the display sleeps)
  CHECK(bl::level(s, 12, 60001, false, false).level == 10 && bl::level(s, 12, 60001, false, false).idle);
  CHECK(bl::level(s, 12, 59999, false, false).level == 60);
  // night 22 -> 7: after 15 s untouched the night's level, across midnight
  CHECK(bl::level(s, 23, 16000, false, false).level == 5 && bl::level(s, 3, 16000, false, false).level == 5);
  CHECK(bl::level(s, 23, 14000, false, false).level == 60 && bl::level(s, 7, 16000, false, false).level == 60);
  // dimmed brighter than the night: the night stays
  CHECK(bl::level(s, 23, 70000, false, false).level == 5);
  // silent mode: off after 15 s
  CHECK(bl::level(s, 12, 16000, true, false).level == 0 && bl::level(s, 12, 14000, true, false).level == 60);
  s.offSilent = false;
  CHECK(bl::level(s, 12, 16000, true, false).level == 60);
  // identify: full, never idle
  CHECK(bl::level(s, 12, 999999, true, true).level == 100 && !bl::level(s, 12, 999999, true, true).idle);
  // no night (same hour), never dims (0), the clock not set
  bl::Set n{60, 0, 0, 0, 0, 0, false};
  CHECK(bl::level(n, 23, 9999999, false, false).level == 60 && !bl::level(n, 23, 9999999, false, false).idle);
  CHECK(!bl::nightNow(-1, 22, 7) && bl::nightNow(22, 22, 7) && !bl::nightNow(12, 22, 7) && bl::nightNow(10, 9, 17));
  // dimmed to 0: dark
  n.darkS = 30;
  CHECK(bl::level(n, 12, 30001, false, false).level == 0 && bl::level(n, 12, 30001, false, false).idle);
  // the power button put it to sleep: dark and idle until a touch
  CHECK(bl::level(s, 12, 0, false, false, true).level == 0 && bl::level(s, 12, 0, false, false, true).idle);
  bl::PowerKey k;
  CHECK(k.press(true, false) == bl::K_SLEEP && k.forced);
  CHECK(k.press(true, true) == bl::K_WAKE && !k.forced);
  CHECK(k.press(true, true) == bl::K_WAKE);   // dark by the timeout: a press wakes it too
  CHECK(k.press(true, false) == bl::K_SLEEP);
  k.touched();
  CHECK(!k.forced);
  CHECK(k.press(false, false) == bl::K_NONE && !k.forced);   // the switch off: the button does nothing
  // the next page by itself
  CHECK(!bl::advanceDue(0, true, 999999, 999999) && !bl::advanceDue(10, false, 99999, 99999));
  CHECK(bl::advanceDue(10, true, 10001, 10001) && !bl::advanceDue(10, true, 9000, 99999) && !bl::advanceDue(10, true, 99999, 9000));
  CHECK(bl::validRotateS(0) && bl::validRotateS(5) && bl::validRotateS(60) && !bl::validRotateS(3) && !bl::validRotateS(61));
  // M5GFX's 0..255
  CHECK(bl::core2Duty(0) == 0 && bl::core2Duty(1) == 3 && bl::core2Duty(50) == 128 && bl::core2Duty(100) == 255 &&
        bl::core2Duty(150) == 255);
  // 180 degrees: the picture's point, the buttons mirrored
  int x = 10, y = 20;
  bl::touchMap(false, 320, 240, &x, &y);
  CHECK(x == 10 && y == 20);
  bl::touchMap(true, 320, 240, &x, &y);
  CHECK(x == 309 && y == 219);
  x = 5; y = 260;   // the left button under the display, seen from the other side: the right one
  bl::touchMap(true, 320, 240, &x, &y);
  CHECK(x == 314 && y == 260 && touchButton(x, y) == 2);
}

// (screen 1.5.0) the CPU's clock: 80 MHz only while dark, saving, nothing playing or recording, no update coming
static void testCpu() {
  CHECK(cpuMhzFor(true, true, 0, false) == 80);
  CHECK(cpuMhzFor(false, true, 0, false) == 240);    // lit
  CHECK(cpuMhzFor(true, false, 0, false) == 240);    // the setting off
  CHECK(cpuMhzFor(true, true, 1, false) == 240);     // a sound plays (a boost held)
  CHECK(cpuMhzFor(true, true, 2, false) == 240 && cpuMhzFor(true, true, -1, false) == 80);
  CHECK(cpuMhzFor(true, true, 0, true) == 240);      // a firmware update comes in
}

// (screen 1.6.0) the battery's entities: told when something changed, not at every reading (the log showed both every 10 s)
static void testBattEmit() {
  printf("the battery's events\n");
  BattSent s;
  BattEmit e = battEmit(s, false, true, 4100, 90, 1000);
  CHECK(e.battery && e.charging);                       // the first reading: told
  e = battEmit(s, false, true, 4100, 90, 11000);
  CHECK(!e.battery && !e.charging);                     // nothing changed
  e = battEmit(s, false, true, 4140, 91, 21000);
  CHECK(!e.battery && !e.charging);                     // the level moved, but within a minute of the last
  e = battEmit(s, false, true, 4140, 91, 61000);
  CHECK(e.battery && !e.charging);                      // a minute later: the level told, charging not
  e = battEmit(s, false, true, 4141, 90, 71000);
  CHECK(!e.battery && !e.charging);                     // a 99/100 flicker within the minute: quiet
  e = battEmit(s, true, true, 4141, 90, 72000);
  CHECK(e.battery && e.charging);                       // charging started: at once
  e = battEmit(s, true, true, 4200, 90, 200000);
  CHECK(!e.battery && !e.charging);                     // 59 mV more, the same level: not before 5 minutes
  e = battEmit(s, true, true, 4200, 90, 372000);
  CHECK(e.battery && !e.charging);                      // 5 minutes after: the voltage told
  e = battEmit(s, true, true, 4210, 90, 900000);
  CHECK(!e.battery && !e.charging);                     // under 50 mV: never
  e = battEmit(s, true, false, 4210, 90, 901000);
  CHECK(e.battery && e.charging);                       // USB pulled: at once
  e = battEmit(s, true, false, 0, -1, 902000);
  CHECK(e.battery && e.charging);                       // the battery gone
  // 50 s of 10 s readings with a level flickering 99/100 and the voltage +-30 mV: quiet after the first
  BattSent w;
  battEmit(w, false, true, 4150, 100, 0);
  int nb = 0, nc = 0;
  for (int i = 1; i <= 5; i++) {
    BattEmit x = battEmit(w, false, true, (uint16_t)(i & 1 ? 4120 : 4180), i & 1 ? 99 : 100, (uint32_t)i * 10000);
    nb += x.battery; nc += x.charging;
  }
  CHECK(nb == 0 && nc == 0);
}

// (audio 1.4.0) the Audio page's one choice on a Core2 and the settings it stands for
static void testAudioMode() {
  printf("the audio mode\n");
  AudioMode m;
  CHECK(audioModeSettings("builtin", &m) && !strcmp(m.role, "speaker") && !strcmp(m.output, "builtin") && !strcmp(m.recordFrom, "builtin"));
  CHECK(audioModeSettings("bluetooth", &m) && !strcmp(m.role, "speaker") && !strcmp(m.output, "bluetooth") && !strcmp(m.recordFrom, "builtin"));
  CHECK(audioModeSettings("tv", &m) && !strcmp(m.role, "headphones") && !strcmp(m.recordFrom, "bluetooth"));
  CHECK(audioModeSettings("off", &m) && !strcmp(m.role, "off"));
  CHECK(!audioModeSettings("speaker", &m) && !audioModeSettings(nullptr, &m) && !audioModeSettings("", &m));
  for (const char* k : {"builtin", "bluetooth", "tv", "off"}) {   // there and back
    CHECK(audioModeSettings(k, &m));
    CHECK(!strcmp(audioModeOf(m.role, !strcmp(m.output, "builtin"), !strcmp(m.recordFrom, "builtin")), k));
  }
  CHECK(!strcmp(audioModeOf("both", true, true), "builtin") && !strcmp(audioModeOf("both", false, true), "bluetooth"));
  CHECK(audioModeBt("bluetooth") && audioModeBt("tv") && !audioModeBt("builtin") && !audioModeBt("off") && !audioModeBt(nullptr));
}

// (1.16.1) the backlight over its full range, written to the power chip: 0 = rail off; 1 = just above the LEDs'
// threshold (M5GFX started at 2.5 V, well lit); 255 = 3.3 V; more steps on the AXP192 than M5GFX's 32
static void testBacklightRange() {
  RegOp ops[MAX_OPS];
  size_t n = backlightOps(PMIC_AXP192, 0, ops);
  CHECK(n == 1 && ops[0].reg == 0x12 && ops[0].set == 0 && ops[0].keep == (uint8_t)~0x02);
  n = backlightOps(PMIC_AXP192, 1, ops);
  CHECK(n == 2 && ops[0].reg == 0x27 && ops[0].set == 64 && ops[0].keep == 0x80 && ops[1].reg == 0x12 && ops[1].set == 0x02);
  CHECK(700 + 25 * backlightStep(PMIC_AXP192, 1) == 2300);           // 2.3 V: below M5GFX's 2.5 V
  CHECK(700 + 25 * backlightStep(PMIC_AXP192, 255) == 3300);         // 3.3 V
  CHECK(500 + 100 * backlightStep(PMIC_AXP2101, 1) == 2200);
  CHECK(500 + 100 * backlightStep(PMIC_AXP2101, 255) == 3300);
  n = backlightOps(PMIC_AXP2101, 128, ops);
  CHECK(n == 2 && ops[0].reg == 0x96 && ops[0].set > 17 && ops[0].set < 28 && ops[1].reg == 0x90 && ops[1].set == 0x10);
  CHECK(backlightOps(PMIC_AXP2101, 0, ops) == 1 && ops[0].reg == 0x90 && ops[0].keep == (uint8_t)~0x10);
  int distinct = 0, last = -1;
  for (int l = 1; l <= 255; l++) {
    int v = backlightStep(PMIC_AXP192, (uint8_t)l);
    CHECK(v >= last);
    if (v != last) distinct++;
    last = v;
  }
  CHECK(distinct == 41);
  CHECK(backlightOps(PMIC_NONE, 100, ops) == 0);
}

int main() {
  testBacklightRange();
  printf("== the M5Stack Core2 (core2_logic.h)\n");
  testCpu();
  testScreenList();
  testLooks();
  testPmic();
  testBattery();
  testScreen();
  testDeck();
  testHoldAndMic();
  testPower();
  testBacklight();
  testBattEmit();
  testAudioMode();
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
