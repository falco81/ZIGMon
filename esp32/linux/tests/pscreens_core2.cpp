// (PROTOCOL.md 26.3 / 26.4) ZIGMon's screens on any display (ZigmonGateway/pirate_screens.cpp over pscr_canvas.h): the
// M5Stack Core2's 320 x 240 touch screen beside the Pi's 240 x 240. Checked: the grid on each (the Pi's as it always
// was), a widget's "run" / "hold" taken (and a bad one refused), what a finger hits (a widget that runs, X, Y, the edge
// arrows; never a widget that runs nothing), a screen drawn on a 320 x 240 surface - each widget in its Core2 cell,
// the top row's arrows and chips, a finger's ring - and the surface's own shapes drawing the very pixels the Pi's
// canvas draws (pi_gfx.cpp), so a screen looks the same on both. PSCR_DUMP=dir writes the Core2 screen as a PPM.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pirate_screens.h"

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

// a plain RGB565 surface of any size; text as blocks (0.5 x size per byte), so it is measured and seen
struct MemSurface : pscr::Surface {
  int w, h;
  uint16_t* px;
  MemSurface(int w_, int h_) : w(w_), h(h_), px(new uint16_t[w_ * h_]) {}
  ~MemSurface() { delete[] px; }
  int width() const override { return w; }
  int height() const override { return h; }
  void blend(int x, int y, uint16_t c, uint8_t a) override {
    if (x < 0 || y < 0 || x >= w || y >= h || !a) return;
    px[y * w + x] = pscr::blend565(px[y * w + x], c, a);
  }
  int measure(const char* s, float size, bool) override { return (int)(strlen(s) * size * 0.5f); }
  int text(int x, int y, const char* s, float size, uint16_t c, pscr::Align al, bool b, int maxW) override {
    int tw = measure(s, size, b);
    if (maxW > 0 && tw > maxW) tw = maxW;
    int x0 = al == pscr::AL_CENTER ? x - tw / 2 : al == pscr::AL_RIGHT ? x - tw : x;
    rect(x0, y - (int)(size * 0.6f), tw, (int)(size * 0.6f), c);
    return tw;
  }
  int inked(int x, int y, int ww, int hh) const {
    int n = 0;
    for (int j = y; j < y + hh; j++)
      for (int i = x; i < x + ww; i++)
        if (i >= 0 && j >= 0 && i < w && j < h && px[j * w + i] != pscr::pal::BG) n++;
    return n;
  }
  int count(int x, int y, int ww, int hh, uint16_t c) const {
    int n = 0;
    for (int j = y; j < y + hh; j++)
      for (int i = x; i < x + ww; i++)
        if (i >= 0 && j >= 0 && i < w && j < h && px[j * w + i] == c) n++;
    return n;
  }
};

static bool parse(const char* js, pscr::Layout* l, String& err) {
  JsonDocument d;
  if (deserializeJson(d, js)) { err = "json"; return false; }
  return pscr::parseLayout(d.as<JsonObjectConst>(), l, err);
}

int main() {
  static pscr::Layout L;
  String err;
  // ---- the grids ---------------------------------------------------------------------------------------------------
  pscr::Geo pi = pscr::geoFor(240, 240), c2 = pscr::geoFor(320, 240);
  ok(pi.gx == 6 && pi.gy == 30 && pi.cw == 38 && pi.ch == 32 && !pi.touch && pi.titleX == 120 && pi.titleY == 22,
     "the Pi's grid as it always was: 6 columns of 38 from x 6, rows of 32 from y 30");
  ok(c2.gx == 4 && c2.gy == 28 && c2.cw == 52 && c2.ch == 33 && c2.touch && c2.titleX == 160,
     "the Core2's grid: 6 columns of 52 from x 4, rows of 33 from y 28, touch");
  ok(c2.gx + 6 * c2.cw <= 320 && c2.gy + 6 * c2.ch <= 240 - 8, "the Core2's grid inside the screen, room for the page dots");

  const char* js = R"({"rev":4,"screens":[
    {"id":"home","name":"Obývák","x":{"run":"esp:gw:led.status","label":"LED"},"y":{"run":"plug:a","label":"Fan","hold":true},"widgets":[
      {"id":"v","kind":"big","at":[0,0,3,3],"label":"Outside","value":"21.5","unit":"°C","num":21.5,"run":"esp:gw:led.status"},
      {"id":"l","kind":"state","at":[3,0,3,3],"label":"Lamp","value":"on","color":"ok","style":"glass","run":"plug:a","hold":true},
      {"id":"g","kind":"list","at":[0,3,6,2],"label":"Gateways","items":[{"label":"Hall","value":"online","color":"ok"}]},
      {"id":"t","kind":"trend","at":[0,5,6,1],"value":"412","unit":"W","values":[300,350,412]}]},
    {"id":"bare","name":"Bare","widgets":[{"id":"r","kind":"ring","at":[0,0,6,6],"value":"40","num":40}]}]})";
  ok(parse(js, &L, err), (String("the layout parsed: ") + err).c_str());
  const pscr::Screen& s = L.screens[0];
  ok(!strcmp(s.widgets[0].run, "esp:gw:led.status") && !s.widgets[0].hold && !strcmp(s.widgets[1].run, "plug:a") &&
     s.widgets[1].hold && !s.widgets[2].run[0], "a widget's run and hold taken; none without");
  ok(!parse(R"({"rev":1,"screens":[{"id":"a","widgets":[{"id":"w","kind":"big","at":[0,0,1,1],"run":"no spaces"}]}]})", &L, err) &&
     err.indexOf("run") >= 0, "a run that is not an item id: refused in words");
  parse(js, &L, err);

  // ---- where a widget is, what a finger hits -----------------------------------------------------------------------
  pscr::Box b = pscr::widgetBox(c2, s.widgets[1]);
  ok(b.x == 4 + 3 * 52 + 2 && b.y == 28 + 2 && b.w == 3 * 52 - 4 && b.h == 3 * 33 - 4, "the lamp's card on the Core2");
  pscr::Box bp = pscr::widgetBox(pi, s.widgets[1]);
  ok(bp.x == 6 + 3 * 38 + 2 && bp.y == 30 + 2 && bp.w == 3 * 38 - 4 && bp.h == 3 * 32 - 4, "the lamp's card on the Pi");
  ok(pscr::hitAt(c2, s, b.x + 10, b.y + 10) == 1 && pscr::hitAt(c2, s, 60, 70) == 0, "a finger on the lamp, on the value");
  ok(pscr::hitAt(c2, s, 100, 28 + 3 * 33 + 20) == pscr::HIT_NONE, "a finger on the gateways list: nothing (it runs nothing)");
  ok(pscr::hitAt(c2, s, 5, 10) == pscr::HIT_PREV && pscr::hitAt(c2, s, 315, 10) == pscr::HIT_NEXT, "the edge arrows");
  ok(pscr::hitAt(c2, s, 60, 12) == pscr::HIT_X && pscr::hitAt(c2, s, 250, 12) == pscr::HIT_Y, "X and Y in the top row");
  ok(pscr::hitAt(c2, L.screens[1], 60, 12) == pscr::HIT_NONE && pscr::hitAt(c2, L.screens[1], 160, 120) == pscr::HIT_NONE,
     "a screen without X / Y and a widget that runs nothing: nothing to hit but the arrows");
  ok(pscr::hitAt(pi, s, b.x + 10, b.y + 10) == pscr::HIT_NONE, "the Pi has no touch: nothing hit");
  const char* run = nullptr;
  bool hold = false;
  ok(pscr::hitRun(s, 1, &run, &hold) && !strcmp(run, "plug:a") && hold, "the lamp runs plug:a, held");
  ok(pscr::hitRun(s, pscr::HIT_X, &run, &hold) && !strcmp(run, "esp:gw:led.status") && !hold, "X runs the LED");
  ok(pscr::hitRun(s, pscr::HIT_Y, &run, &hold) && hold, "Y asks a hold");
  ok(!pscr::hitRun(s, 2, &run, &hold) && !pscr::hitRun(s, pscr::HIT_PREV, &run, &hold), "the list and the arrows run nothing");

  // ---- a screen drawn on the Core2's 320 x 240 ----------------------------------------------------------------------
  MemSurface cv(320, 240);
  cv.fill(pscr::pal::BG);
  pscr::draw(cv, s, 1900000000u, 600, 0);
  for (int i = 0; i < s.nWidgets; i++) {
    pscr::Box wb = pscr::widgetBox(c2, s.widgets[i]);
    char m[64];
    snprintf(m, sizeof m, "widget %s drawn in its Core2 cell", s.widgets[i].id);
    ok(cv.inked(wb.x, wb.y, wb.w, wb.h) > wb.w * wb.h / 3, m);
  }
  ok(cv.count(b.x, b.y, b.w, b.h, pscr::pal::OK) > 60, "the lit lamp green");
  ok(cv.inked(0, 0, 26, 26) > 10 && cv.inked(294, 0, 26, 26) > 10, "the edge arrows drawn");
  ok(cv.inked(30, 3, 74, 20) > 600 && cv.count(216, 3, 74, 20, pscr::pal::WARN) > 20, "X's chip; Y's with a hold's amber edge");
  ok(cv.inked(0, 230, 320, 10) == 0, "the bottom 10 px left to the page dots");
  ok(cv.inked(316, 28, 4, 200) == 0, "nothing past the grid's right edge");
  const char* dir = getenv("PSCR_DUMP");
  if (dir) {
    char path[512];
    snprintf(path, sizeof path, "%s/core2.ppm", dir);
    FILE* f = fopen(path, "wb");
    if (f) {
      fprintf(f, "P6\n320 240\n255\n");
      for (int i = 0; i < 320 * 240; i++) {
        uint16_t p = cv.px[i];
        unsigned char rgb[3] = {(unsigned char)(((p >> 11) & 31) * 255 / 31), (unsigned char)(((p >> 5) & 63) * 255 / 63), (unsigned char)((p & 31) * 255 / 31)};
        fwrite(rgb, 1, 3, f);
      }
      fclose(f);
    }
  }
  // a finger on the lamp: its outline lit, a hold's ring
  static uint16_t before[320 * 240];
  memcpy(before, cv.px, sizeof before);
  pscr::drawPress(cv, s, 1, 60);
  ok(cv.count(b.x - 1, b.y - 1, b.w + 2, 3, pscr::pal::INFO) > 50, "the finger's outline in the highlight colour");
  ok(cv.count(b.x, b.y, b.w, b.h, pscr::pal::WARN) > 40, "a hold's ring in amber");
  int changed = 0;
  for (int i = 0; i < 320 * 240; i++) changed += cv.px[i] != before[i];
  ok(changed > 100, "drawPress changed the picture");
  // the Pi draws no top row (its X / Y hints are its module's)
  MemSurface pv(240, 240);
  pv.fill(pscr::pal::BG);
  pscr::draw(pv, s, 1900000000u, 600, 0);
  ok(pv.inked(0, 0, 26, 26) == 0 && pv.inked(214, 0, 26, 26) == 0, "the Pi: no arrows, no chips");

  // ---- the surface's own shapes draw the Pi canvas's pixels -------------------------------------------------------
  static gfx::Canvas g;
  MemSurface m(240, 240);
  g.fill(gfx::BG);
  m.fill(pscr::pal::BG);
  for (pscr::Surface* sf : {(pscr::Surface*)&m}) {
    sf->round(10, 10, 100, 60, 8, pscr::pal::PANEL);
    sf->roundLine(20, 80, 90, 50, 9, pscr::pal::INFO);
    sf->disc(170, 60, 23.5f, pscr::pal::OK);
    sf->arc(160, 170, 50, 7, 225, 360, pscr::pal::WARN);
    sf->arc(160, 170, 50, 7, 0, 135, pscr::pal::CRIT);
    sf->rect(5, 200, 100, 30, pscr::pal::LINE2);
  }
  g.round(10, 10, 100, 60, 8, gfx::PANEL);
  g.roundLine(20, 80, 90, 50, 9, gfx::INFO);
  g.disc(170, 60, 23.5f, gfx::OK);
  g.arc(160, 170, 50, 7, 225, 360, gfx::WARN);
  g.arc(160, 170, 50, 7, 0, 135, gfx::CRIT);
  g.rect(5, 200, 100, 30, gfx::LINE2);
  ok(!memcmp(g.px, m.px, sizeof g.px), "a surface's rounded card, outline, disc, arcs and rectangle: the Pi canvas's very pixels");
  ok(pscr::pal::BG == gfx::BG && pscr::pal::INFO == gfx::INFO && pscr::pal::WHITE == gfx::WHITE, "the same palette");

  printf("pscreens on the Core2: %d checks, %d failed\n", checked, bad);
  return bad ? 1 : 0;
}
