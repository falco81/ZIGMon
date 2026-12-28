// ZIGMon ESP32 Gateway - (PROTOCOL.md 26) screens that ZIGMon lays out for a gateway's display: the model, its checks,
// which ones show now, and drawing them. The Pi's Pirate Audio HAT (240 x 240, mod_pirateaudio.cpp: POST
// /zigmon/v1/m/pirateaudio/screens) and the M5Stack Core2 (320 x 240, touch, mod_screen.cpp: POST
// /zigmon/v1/m/screen/screens); then their values (POST .../values) every screen's refresh; the module shows them where
// "zigmon" is in its list of screens. A screen is a 6 x 6 grid of widgets under its name; X and Y can run a ZIGMon item
// each, and (26.4) on a touch display a widget with "run" runs its item when tapped.
// The drawing goes through a Surface (pscr_canvas.h): the Pi's canvas or the Core2's sprite.
#pragma once
#include "gw_config.h"
#if GW_WITH_PSCREENS

#include <ArduinoJson.h>
#include <stdint.h>

#include "pscr_canvas.h"
#if GW_IS_LINUX
#include "linux_gfx.h"
#endif

namespace gw {
namespace pscr {

constexpr int MAX_SCREENS = 24, MAX_WIDGETS = 8, MAX_ITEMS = 8, MAX_VALUES = 48, QR_MAX = 57;
// (1.15.2) ring (a whole ring that fills), state (a lamp, the name and its state), trend (the value, an arrow, a line
// and a small second line): ZIGMon sends them only to a gateway that has them (an older one gets gauge / big / spark)
enum Kind : uint8_t { K_BIG = 0, K_GAUGE, K_SPARK, K_BAR, K_LIST, K_GRID, K_TEXT, K_QR, K_CLOCK, K_COUNTDOWN,
                      K_RING, K_STATE, K_TREND, K_KINDS };
// (1.15.2) how a widget looks, the Stream Deck plugin's looks by name; one not known draws as classic
enum Style : uint8_t { S_CLASSIC = 0, S_MINIMAL, S_FILL, S_NEON, S_SPLIT, S_GLASS, S_LABEL, S_DOT, S_LIGHT, S_CONTRAST, S_STYLES };
enum Col : uint8_t { C_TEXT = 0, C_DIM, C_OK, C_WARN, C_CRIT, C_INFO, C_COLS };
enum Op : uint8_t { OP_NONE = 0, OP_ABOVE, OP_BELOW, OP_EQUALS, OP_ALERT };

struct Item {
  char label[24];
  char value[16];
  uint8_t col;
};
struct Widget {
  char id[24];
  uint8_t kind, x, y, w, h, col;
  char label[32], value[24], unit[8];
  float num, min, max;
  bool haveNum;
  float vals[MAX_VALUES];
  uint8_t nVals;
  Item items[MAX_ITEMS];
  uint8_t nItems;
  char text[120];
  uint32_t until;         // countdown: Unix time
  int16_t tzMin;          // clock: minutes from UTC (-720..840); 0x7FFF: the gateway's own zone
  uint8_t qrN;            // qr: modules per side (21..57), 0 none
  uint8_t qr[(QR_MAX * QR_MAX + 7) / 8];
  uint8_t style;          // (1.15.2) Style
  bool haveAccent;
  uint16_t accent;        // (1.15.2) "#rrggbb": the colour of its ring, line, bar or outline (else its state's)
  char sub[24];           // (1.15.2) a small second line (energy today, the room)
  char run[48];           // (26.4) a touch display: the ZIGMon item a tap runs; "" none
  bool hold;              // ... the tap must be held 0.7 s (ZIGMon asks a hold for that item)
};
struct Act {
  char run[48];           // a ZIGMon item id; "" none
  char label[16];         // the hint next to the button
  bool hold;
};
struct Screen {
  char id[24], name[24];
  uint16_t refreshS;
  bool haveTime;
  uint16_t fromMin, toMin;   // shown only between (local minutes of the day; across midnight too)
  char condWidget[24];
  uint8_t condOp;
  float condNum;
  Act x, y;
  Widget widgets[MAX_WIDGETS];
  uint8_t nWidgets;
};
struct Layout {
  uint32_t rev;
  Screen screens[MAX_SCREENS];
  uint8_t n;
};

const char* kindName(int k);
int kindOf(const char* s);
const char* colName(int c);
const char* styleName(int s);
int styleOf(const char* s);   // S_CLASSIC for one not known
uint16_t colRgb(int c);

// ZIGMon's layout into `out` (nothing kept on an error: err says why)
bool parseLayout(JsonObjectConst in, Layout* out, String& err);
// {"widgets":[{"id","value"?,"num"?,"values"?,"items"?,"label"?,"color"?,"text"?,"until"?}]}: the widgets with those
// ids on every screen; the count updated
int applyValues(JsonObjectConst in, Layout* l);
// whether screen s shows at this local minute of the day
bool visible(const Screen& s, int minuteOfDay);
// the screens that show now, in order: their indices; the count
int visibleList(const Layout& l, int minuteOfDay, uint8_t out[MAX_SCREENS]);
// the layout as ZIGMon sent it, for the gateway's own page (the editor's preview there): names and kinds
void summary(const Layout& l, JsonArray out);

// ---- where things are on a display (26.3) ---------------------------------------------------------------------------
// The grid under the name: 6 columns of cw px from x gx, 6 rows of ch px from y gy. The Pi's 240 x 240: (6, 30, 38, 32);
// the Core2's 320 x 240: (4, 28, 52, 33), the name between the X / Y chips and the edge arrows of its top row (touch).
struct Geo {
  int16_t w, h, gx, gy, cw, ch;
  int16_t titleX, titleY, titleMaxW, emptyY;
  bool touch;
};
Geo geoFor(int w, int h);
struct Box {
  int16_t x, y, w, h;
};
inline bool inBox(const Box& b, int x, int y) { return x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h; }
// a widget's card in pixels
Box widgetBox(const Geo& g, const Widget& w);
// (touch) what a finger at (x, y) is on: a widget that runs (its index), X, Y, the arrows; HIT_NONE for anything else
enum Hit : int { HIT_NONE = -1, HIT_X = 100, HIT_Y = 101, HIT_PREV = 102, HIT_NEXT = 103 };
Box hitBox(const Geo& g, const Screen& s, int hit);   // {0,0,0,0} for none
int hitAt(const Geo& g, const Screen& s, int x, int y);
// what a hit runs (a widget's run or X's / Y's): false for nothing (the arrows, a widget without one)
bool hitRun(const Screen& s, int hit, const char** run, bool* hold);

// one screen onto the surface: its name on top, the widgets in the 6 x 6 grid below; nowUnix and the local time for the
// clocks and countdowns. On a touch display (geo.touch) also its top row: the arrows and the X / Y chips.
void draw(Surface& cv, const Screen& s, uint32_t nowUnix, int localMinute, int localSecond);
// (touch) a finger on a hit: its outline lit, and a hold's progress (0..100) as a ring round it
void drawPress(Surface& cv, const Screen& s, int hit, int holdPct);
// (1.15.4) a deck tile in a look (Style) in (x, y, w, h): the "Lamp + state" widget - the lamp in the colour col (Col)
// or the accent, the name and its value
void drawLook(Surface& cv, int x, int y, int w, int h, const char* label, const char* value, int col, int style,
              bool haveAccent, uint16_t accent);

#if GW_IS_LINUX
// (Pi) the Pirate Audio HAT's canvas as a surface: every call its own (the pixels exactly as before)
class GfxSurface : public Surface {
 public:
  explicit GfxSurface(gfx::Canvas& c) : c_(c) {}
  int width() const override { return gfx::W; }
  int height() const override { return gfx::H; }
  void blend(int x, int y, uint16_t c, uint8_t a) override { c_.blend(x, y, c, a); }
  int text(int x, int y, const char* s, float size, uint16_t c, Align al, bool bold, int maxW) override {
    return c_.text(x, y, s, size, c, (gfx::Align)al, bold, maxW);
  }
  int measure(const char* s, float size, bool bold) override { return c_.measure(s, size, bold); }
  void fill(uint16_t c) override { c_.fill(c); }
  void rect(int x, int y, int w, int h, uint16_t c) override { c_.rect(x, y, w, h, c); }
  void round(int x, int y, int w, int h, int r, uint16_t c) override { c_.round(x, y, w, h, r, c); }
  void roundLine(int x, int y, int w, int h, int r, uint16_t c) override { c_.roundLine(x, y, w, h, r, c); }
  void disc(float cx, float cy, float r, uint16_t c) override { c_.disc(cx, cy, r, c); }
  void arc(float cx, float cy, float r, float t, float a0, float a1, uint16_t c) override { c_.arc(cx, cy, r, t, a0, a1, c); }

 private:
  gfx::Canvas& c_;
};
inline void draw(gfx::Canvas& cv, const Screen& s, uint32_t nowUnix, int localMinute, int localSecond) {
  GfxSurface g(cv);
  draw((Surface&)g, s, nowUnix, localMinute, localSecond);
}
inline void drawLook(gfx::Canvas& cv, int x, int y, int w, int h, const char* label, const char* value, int col, int style,
                     bool haveAccent, uint16_t accent) {
  GfxSurface g(cv);
  drawLook((Surface&)g, x, y, w, h, label, value, col, style, haveAccent, accent);
}
#endif

}  // namespace pscr
}  // namespace gw

#endif  // GW_WITH_PSCREENS
