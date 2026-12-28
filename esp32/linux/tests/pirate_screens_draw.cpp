// (Pi, 1.15.2) The Pirate Audio display's screens from ZIGMon (ZigmonGateway/pirate_screens.cpp): the new kinds (ring,
// state, trend) and the looks (the Stream Deck plugin's: neon, glass, two-tone, light, high contrast...) parsed and drawn
// into the 240 x 240 canvas: each widget draws in its cell, each look changes its card, an accent colours its ring, a
// look not known draws as classic, an old layout still draws as it did. With PSCR_DUMP=dir the drawn screens are written
// there as PPM images (the screenshot of the firmware's own drawing).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pirate_screens.h"

// what arduino.cpp asks of the gateway's Linux layer, not linked here
uint64_t gwLinuxMemAvailable() { return 0; }
const char* gwLinuxKernel() { return "test"; }
void gwLinuxMac(uint8_t mac[6]) { for (int i = 0; i < 6; i++) mac[i] = (uint8_t)i; }
void gwLinuxRestart() { abort(); }

using namespace gw;
static int bad = 0, checked = 0;
static void ok(bool c, const char* what) {
  checked++;
  if (!c) { bad++; printf("FAIL  %s\n", what); }
}
static gfx::Canvas cv;
static void dump(const char* name) {
  const char* dir = getenv("PSCR_DUMP");
  if (!dir) return;
  char path[512];
  snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
  FILE* f = fopen(path, "wb");
  if (!f) return;
  fprintf(f, "P6\n240 240\n255\n");
  for (int i = 0; i < 240 * 240; i++) {
    uint16_t p = cv.px[i];
    unsigned char rgb[3] = {(unsigned char)(((p >> 11) & 31) * 255 / 31), (unsigned char)(((p >> 5) & 63) * 255 / 63),
                            (unsigned char)((p & 31) * 255 / 31)};
    fwrite(rgb, 1, 3, f);
  }
  fclose(f);
}
// pixels in the rectangle that are not the background
static int inked(int x, int y, int w, int h) {
  int n = 0;
  for (int yy = y; yy < y + h; yy++)
    for (int xx = x; xx < x + w; xx++)
      if (cv.px[yy * 240 + xx] != gfx::BG) n++;
  return n;
}
static int count(int x, int y, int w, int h, uint16_t c, int tol = 0) {
  int n = 0;
  for (int yy = y; yy < y + h; yy++)
    for (int xx = x; xx < x + w; xx++) {
      uint16_t p = cv.px[yy * 240 + xx];
      int dr = abs(((p >> 11) & 31) - ((c >> 11) & 31)), dg = abs(((p >> 5) & 63) - ((c >> 5) & 63)) / 2, db = abs((p & 31) - (c & 31));
      if (dr <= tol && dg <= tol && db <= tol) n++;
    }
  return n;
}
static bool parse(const char* js, pscr::Layout* l, String& err) {
  JsonDocument d;
  if (deserializeJson(d, js)) { err = "json"; return false; }
  return pscr::parseLayout(d.as<JsonObjectConst>(), l, err);
}
// the cell of grid place (x, y) w x h, in pixels, as pirate_screens.cpp lays it out
static void cell(int x, int y, int w, int h, int* px, int* py, int* pw, int* ph) {
  *px = 6 + x * 38 + 2; *py = 30 + y * 32 + 2; *pw = w * 38 - 4; *ph = h * 32 - 4;
}

int main() {
  static pscr::Layout L;
  String err;
  ok(gfx::fontsLoaded(), "the fonts (DejaVu Sans)");
  const char* js = R"({"rev":3,"screens":[
    {"id":"power","name":"Power","widgets":[
      {"id":"r","kind":"ring","at":[0,0,3,3],"label":"House","value":"412","unit":"W","num":412,"min":0,"max":3000,"accent":"#ffb020","style":"neon","sub":"2.8 kWh"},
      {"id":"s","kind":"state","at":[3,0,3,3],"label":"Lamp","value":"on","color":"ok","style":"glass"},
      {"id":"t","kind":"trend","at":[0,3,6,3],"label":"Outside","value":"23.5","unit":"C","values":[20,21,21.5,22,23,23.5],"sub":"max 24.1","style":"split","accent":"#58a6ff"}]},
    {"id":"looks","name":"Looks","widgets":[
      {"id":"a","kind":"big","at":[0,0,3,2],"label":"Light","value":"21","style":"light"},
      {"id":"b","kind":"big","at":[3,0,3,2],"label":"Contrast","value":"21","style":"contrast"},
      {"id":"c","kind":"state","at":[0,2,3,2],"label":"Fan","value":"off","color":"dim","style":"fill"},
      {"id":"d","kind":"state","at":[3,2,3,2],"label":"Heater","value":"on","color":"warn","style":"fill"},
      {"id":"e","kind":"big","at":[0,4,3,2],"label":"Odd","value":"7","style":"no-such-look"},
      {"id":"f","kind":"gauge","at":[3,4,3,2],"value":"40","num":40,"style":"dot","color":"ok"}]},
    {"id":"old","name":"Old","widgets":[
      {"id":"g","kind":"gauge","at":[0,0,6,6],"value":"50","num":50,"color":"ok"}]}]})";
  ok(parse(js, &L, err), (String("the layout parsed: ") + err).c_str());
  ok(L.n == 3 && L.screens[0].nWidgets == 3 && L.screens[1].nWidgets == 6, "three screens and their widgets");
  const pscr::Widget& r = L.screens[0].widgets[0];
  ok(r.kind == pscr::K_RING && r.style == pscr::S_NEON && r.haveAccent && r.accent == gfx::rgb(0xff, 0xb0, 0x20) && !strcmp(r.sub, "2.8 kWh"),
     "the ring: kind, look, accent, second line");
  ok(L.screens[0].widgets[1].kind == pscr::K_STATE && L.screens[0].widgets[2].kind == pscr::K_TREND, "state and trend");
  ok(L.screens[1].widgets[4].style == pscr::S_CLASSIC, "a look not known is classic");

  // the power screen: each widget draws in its cell
  cv.fill(gfx::BG);
  pscr::draw(cv, L.screens[0], 1900000000u, 600, 0);
  dump("power");
  int x, y, w, h;
  cell(0, 0, 3, 3, &x, &y, &w, &h);
  ok(inked(x, y, w, h) > w * h / 3, "the ring draws");
  ok(count(x, y, w, h, gfx::rgb(0xff, 0xb0, 0x20), 1) > 40, "the ring fills in its accent");
  cell(3, 0, 3, 3, &x, &y, &w, &h);
  ok(count(x, y, w, h, gfx::OK, 1) > 80, "the lit state's lamp is green");
  cell(0, 3, 6, 3, &x, &y, &w, &h);
  ok(count(x, y, w, h, gfx::WARN, 2) > 6, "the trend's arrow points up in amber");
  ok(count(x, y + h * 2 / 3, w, h / 3, gfx::rgb(0x58, 0xa6, 0xff), 2) > 30, "the trend's line in its accent");
  ok(inked(0, 30, 240, 210) > 0 && count(60, 110, 120, 30, gfx::DIM, 0) < 400, "no \"Nothing on this screen yet\"");

  // the looks
  cv.fill(gfx::BG);
  pscr::draw(cv, L.screens[1], 1900000000u, 600, 0);
  dump("looks");
  cell(0, 0, 3, 2, &x, &y, &w, &h);
  ok(count(x + 4, y + 4, w - 8, h - 8, gfx::rgb(0xE9, 0xED, 0xF2), 1) > w * h / 3, "light: bright paper");
  cell(3, 0, 3, 2, &x, &y, &w, &h);
  ok(count(x, y, w, h, gfx::WHITE, 0) > 100 && count(x + 4, y + 4, w - 8, h - 8, 0, 0) > w * h / 3, "high contrast: black with a white edge");
  int fanLit, heatLit;
  cell(0, 2, 3, 2, &x, &y, &w, &h);
  fanLit = count(x + 4, y + 4, w - 8, h - 8, gfx::PANEL2, 0);
  cell(3, 2, 3, 2, &x, &y, &w, &h);
  heatLit = count(x + 4, y + 4, w - 8, h - 8, gfx::PANEL2, 0);
  ok(fanLit > w * h / 3 && heatLit < w * h / 10, "solid fill: lit fills, unlit stays dark");
  cell(0, 4, 3, 2, &x, &y, &w, &h);
  ok(count(x + 2, y + 2, 10, 10, gfx::PANEL, 0) > 50, "a look not known: the classic card");
  cell(3, 4, 3, 2, &x, &y, &w, &h);
  ok(count(x + w - 14, y + 4, 10, 10, gfx::OK, 1) > 10, "status dot: the lamp at the top right");

  // an old layout (no looks, no new kinds) draws as it did: the classic card, the state's colour
  cv.fill(gfx::BG);
  pscr::draw(cv, L.screens[2], 1900000000u, 600, 0);
  dump("old");
  ok(count(10, 34, 20, 10, gfx::PANEL, 0) > 150 && count(0, 30, 240, 210, gfx::OK, 1) > 200, "an old gauge: classic card, green ring");

  // a kind not known is still refused (as before: ZIGMon never sends one to a gateway without it)
  ok(!parse(R"({"rev":1,"screens":[{"id":"x","widgets":[{"id":"a","kind":"pie","at":[0,0,1,1]}]}]})", &L, err) &&
     err.indexOf("ring, state or trend") >= 0, "a kind not known: refused in words");
  // values update the second line and the accent stays
  static pscr::Layout V;
  parse(js, &V, err);
  JsonDocument vd;
  deserializeJson(vd, R"({"widgets":[{"id":"r","value":"990","num":990,"sub":"3.1 kWh"}]})");
  ok(pscr::applyValues(vd.as<JsonObjectConst>(), &V) == 1 && !strcmp(V.screens[0].widgets[0].sub, "3.1 kWh") &&
     V.screens[0].widgets[0].haveAccent, "values: the second line taken, the accent kept");
  // (1.15.4) a deck tile in every look (drawLook): each draws, differently from classic; the lamp in the accent
  {
    static uint16_t ref[240 * 240];
    cv.fill(gfx::BG);
    pscr::drawLook(cv, 20, 40, 100, 80, "Shed plug", "on", pscr::C_OK, pscr::S_CLASSIC, false, 0);
    memcpy(ref, cv.px, sizeof ref);
    ok(inked(20, 40, 100, 80) > 100 * 80 / 3 && count(20, 40, 100, 80, gfx::OK, 1) > 40, "a classic deck tile: drawn, its lamp green");
    for (int st = 1; st < pscr::S_STYLES; st++) {
      cv.fill(gfx::BG);
      pscr::drawLook(cv, 20, 40, 100, 80, "Shed plug", "on", pscr::C_OK, st, false, 0);
      int diff = 0;
      for (int i = 0; i < 240 * 240; i++) diff += cv.px[i] != ref[i];
      char m[64];
      snprintf(m, sizeof m, "a deck tile in the look %s: drawn, unlike classic", pscr::styleName(st));
      // (minimal has no card: only its lamp and words)
      ok((st == pscr::S_MINIMAL || inked(20, 40, 100, 80) > 100 * 80 / 4) && diff > 200, m);
    }
    cv.fill(gfx::BG);
    pscr::drawLook(cv, 20, 40, 100, 80, "Shed plug", "on", pscr::C_OK, pscr::S_NEON, true, gfx::rgb(0xa3, 0x71, 0xf7));
    ok(count(20, 40, 100, 80, gfx::rgb(0xa3, 0x71, 0xf7), 1) > 40, "the accent drawn in the neon look");
    cv.fill(gfx::BG);
    pscr::drawLook(cv, 20, 40, 100, 80, "Siren", "alert", pscr::C_CRIT, pscr::S_GLASS, false, 0);
    ok(count(20, 40, 100, 80, gfx::CRIT, 2) > 30, "an alert stays red in a look");
  }
  printf("pirate screens draw: %d checks, %d failed\n", checked, bad);
  return bad ? 1 : 0;
}
