// ZIGMon ESP32 Gateway - (Pi, PROTOCOL.md 26) screens that ZIGMon lays out for the Pirate Audio HAT's display: the
// model, its checks, which ones show now, and drawing them. ZIGMon pushes them (POST /zigmon/v1/m/pirateaudio/screens)
// and then their values (POST .../values) every screen's refresh; the module shows them where "zigmon" is in its list
// of screens. A screen is a 6 x 6 grid of widgets under its name; X and Y can run a ZIGMon item each.
#pragma once
#include "gw_config.h"
#if GW_IS_LINUX

#include <ArduinoJson.h>
#include <stdint.h>

#include "linux_gfx.h"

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
// one screen into the canvas: its name on top, the widgets in the 6 x 6 grid below; nowUnix and the local time for the
// clocks and countdowns
void draw(gfx::Canvas& cv, const Screen& s, uint32_t nowUnix, int localMinute, int localSecond);
// (1.15.4) a deck tile in a look (Style) in (x, y, w, h): the "Lamp + state" widget - the lamp in the colour col (Col)
// or the accent, the name and its value
void drawLook(gfx::Canvas& cv, int x, int y, int w, int h, const char* label, const char* value, int col, int style,
              bool haveAccent, uint16_t accent);

}  // namespace pscr
}  // namespace gw

#endif  // GW_IS_LINUX
