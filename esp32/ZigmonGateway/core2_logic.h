// ZIGMon ESP32 Gateway - (1.14.0) the M5Stack Core2's portable logic: its power chip's registers (an AXP192 on
// v1.0, an AXP2101 on v1.1), the battery from their ADC bytes, the screen's layout and the deck's pages
// (PROTOCOL.md 25). No hardware here: core_core2.cpp does the I2C, mod_screen.cpp and mod_deck.cpp draw.
// Unit-tested in esp32/tests/test_core2.cpp.
//
// The registers: M5Unified 0.3.2 (utility/Power_Class.inl, utility/power/AXP192_Class.inl, AXP2101_Class.inl) and
// M5GFX 0.3.2 (board_detect/m5/pmic_ops.hpp), which bring the display, its backlight and the touch panel up
// themselves. What is left to the gateway: the speaker's amplifier (AXP192 GPIO2, AXP2101 ALDO3), the vibration
// motor (AXP192 LDO3, AXP2101 DLDO1), the green LED (AXP192 GPIO1 as PWM, AXP2101 CHGLED) and the battery.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace gw {
namespace core2 {

// ---- the power chip --------------------------------------------------------------------------------------------
constexpr uint8_t PMIC_ADDR = 0x34;      // both chips answer here
constexpr uint8_t REG_CHIP_ID = 0x03;    // AXP192: 0x03, AXP2101: 0x4A
enum Pmic : uint8_t { PMIC_NONE = 0, PMIC_AXP192 = 1, PMIC_AXP2101 = 2 };

inline Pmic pmicFromId(int id) { return id == 0x03 ? PMIC_AXP192 : id == 0x4A ? PMIC_AXP2101 : PMIC_NONE; }
inline const char* pmicName(Pmic p) { return p == PMIC_AXP192 ? "AXP192" : p == PMIC_AXP2101 ? "AXP2101" : "none"; }

// One register write: new = (old & keep) | set. keep 0 = the whole register written.
struct RegOp {
  uint8_t reg;
  uint8_t set;
  uint8_t keep;
};
constexpr size_t MAX_OPS = 4;

// The speaker's amplifier (the NS4168's enable): AXP192 GPIO2 floating (on) or low (off), AXP2101 ALDO3 3.3 V.
inline size_t speakerOps(Pmic p, bool on, RegOp* out) {
  if (p == PMIC_AXP192) {
    out[0] = {0x93, (uint8_t)(on ? 0x06 : 0x05), 0x00};
    return 1;
  }
  if (p == PMIC_AXP2101) {
    out[0] = {0x94, 28, 0x00};                                   // ALDO3: (3300 - 500) / 100
    out[1] = {0x90, (uint8_t)(on ? 0x04 : 0x00), (uint8_t)(on ? 0xFF : 0xFB)};
    return 2;
  }
  return 0;
}

// The vibration motor: AXP192 LDO3 (reg 0x28 low nibble, enable 0x12 bit 3), AXP2101 DLDO1 (0x99, enable 0x90 bit 7).
// strength 0 = off, 1..100 = its voltage between the motor's least and most.
inline size_t vibrationOps(Pmic p, uint8_t strength, RegOp* out) {
  if (strength > 100) strength = 100;
  if (p == PMIC_AXP192) {
    // 2.0 .. 3.3 V: (mV - 1800) / 100 in the low nibble
    uint8_t v = strength ? (uint8_t)(2 + (strength * 13 + 50) / 100) : 0;   // 2..15
    if (v > 15) v = 15;
    out[0] = {0x28, v, 0xF0};
    out[1] = {0x12, (uint8_t)(strength ? 0x08 : 0x00), (uint8_t)(strength ? 0xFF : 0xF7)};
    return 2;
  }
  if (p == PMIC_AXP2101) {
    // 1.0 .. 3.3 V: (mV - 500) / 100, at most 0x1C
    uint8_t v = strength ? (uint8_t)(5 + (strength * 23 + 50) / 100) : 0;   // 5..28
    if (v > 0x1C) v = 0x1C;
    out[0] = {0x99, v, 0x00};
    out[1] = {0x90, (uint8_t)(strength ? 0x80 : 0x00), (uint8_t)(strength ? 0xFF : 0x7F)};
    return 2;
  }
  return 0;
}

// The green LED: AXP192 GPIO1 as PWM (0x92 = 0x02, duty in 0x9A, 255 = dark: the LED is on the low side),
// AXP2101 CHGLED (0x69: 0x05 = dark, 0x35 = lit, no brightness in between).
inline size_t ledOps(Pmic p, uint8_t brightness, RegOp* out) {
  if (p == PMIC_AXP192) {
    out[0] = {0x92, 0x02, 0x00};
    out[1] = {0x9A, (uint8_t)(255 - brightness), 0x00};
    return 2;
  }
  if (p == PMIC_AXP2101) {
    out[0] = {0x69, (uint8_t)(brightness ? 0x35 : 0x05), 0x00};
    return 1;
  }
  return 0;
}

// The ADC channels the battery needs: AXP192 0x82 bit 7 (battery voltage), AXP2101 0x30 (all of them).
inline size_t adcOps(Pmic p, RegOp* out) {
  if (p == PMIC_AXP192) { out[0] = {0x82, 0x80, 0xFF}; return 1; }
  if (p == PMIC_AXP2101) { out[0] = {0x30, 0x3F, 0x00}; return 1; }
  return 0;
}

// Where the battery is read: the voltage's two ADC bytes and the status byte.
inline uint8_t battVoltReg(Pmic p) { return p == PMIC_AXP192 ? 0x78 : p == PMIC_AXP2101 ? 0x34 : 0; }
inline uint8_t statusReg(Pmic p) { return p == PMIC_AXP192 ? 0x00 : p == PMIC_AXP2101 ? 0x01 : 0; }

// The battery's voltage in mV from its two ADC bytes: AXP192 12 bits, 1.1 mV a step; AXP2101 14 bits, 1 mV a step.
inline uint16_t battMv(Pmic p, uint8_t hi, uint8_t lo) {
  if (p == PMIC_AXP192) return (uint16_t)((((uint32_t)hi << 4) | (lo & 0x0F)) * 11u / 10u);
  if (p == PMIC_AXP2101) return (uint16_t)((((uint32_t)hi & 0x3F) << 8) | lo);
  return 0;
}
// Charging, from the status byte: AXP192 reg 0x00 bit 2 (the battery's current direction), AXP2101 reg 0x01 bits 6:5 = 01.
inline bool charging(Pmic p, uint8_t status) {
  if (p == PMIC_AXP192) return (status & 0x04) != 0;
  if (p == PMIC_AXP2101) return (status & 0x60) == 0x20;
  return false;
}
// No battery (or not read): under 2.5 V. A Core2's LiPo: 3.3 V empty .. 4.15 V full, about linear between.
inline bool battPresent(uint16_t mv) { return mv >= 2500; }
inline int battPercent(uint16_t mv) {
  if (!battPresent(mv)) return -1;
  if (mv <= 3300) return 0;
  if (mv >= 4150) return 100;
  return (int)((mv - 3300) * 100u / 850u);
}

// ---- the screen (320 x 240) ------------------------------------------------------------------------------------
constexpr int SCREEN_W = 320;
constexpr int SCREEN_H = 240;
// The three touch buttons under the panel: the touch area runs below the display (y 240..279); each a third wide.
constexpr int TOUCH_BTN_Y = 240;
inline int touchButton(int x, int y) {     // 0..2, -1 = not a button
  if (y < TOUCH_BTN_Y || x < 0 || x >= SCREEN_W) return -1;
  return x * 3 / SCREEN_W;
}
// A swipe across the screen: dx at least 60 px and twice as long as dy. +1 = to the next page (finger to the left).
inline int swipe(int x0, int y0, int x1, int y1) {
  int dx = x1 - x0, dy = y1 - y0;
  int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
  if (ax < 60 || ax < 2 * ay) return 0;
  return dx < 0 ? 1 : -1;
}
inline int nextPage(int page, int step, int pages) {
  if (pages <= 0) return 0;
  int p = (page + step) % pages;
  return p < 0 ? p + pages : p;
}
// Wi-Fi bars from the RSSI: 0..4.
inline int wifiBars(int rssi) {
  if (rssi == 0 || rssi < -90) return 0;
  return rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1;
}

// (PROTOCOL.md 26) The screen's pages, chosen and ordered (the module's setting "screens"), as the Pi's Pirate Audio HAT
// has them: home, deck (all its pages), zigmon (the screens laid out in ZIGMon that show now), audio (only while the
// audio module runs), gateway.
enum ScrKind : uint8_t { SK_HOME = 0, SK_DECK, SK_ZIGMON, SK_AUDIO, SK_GATEWAY, SK_KINDS };
inline const char* scrKindName(int k) {
  static const char* const N[SK_KINDS] = {"home", "deck", "zigmon", "audio", "gateway"};
  return k >= 0 && k < SK_KINDS ? N[k] : "";
}
inline int scrKindOf(const char* s, size_t n) {
  for (int k = 0; k < SK_KINDS; k++)
    if (strlen(scrKindName(k)) == n && !strncmp(scrKindName(k), s, n)) return k;
  return -1;
}
struct ScrList {
  uint8_t kind[SK_KINDS];
  uint8_t n;
};
inline ScrList scrDefault() {
  ScrList l;
  const uint8_t k[] = {SK_HOME, SK_DECK, SK_ZIGMON, SK_AUDIO, SK_GATEWAY};
  l.n = sizeof k;
  for (int i = 0; i < l.n; i++) l.kind[i] = k[i];
  return l;
}
// "home,deck,zigmon,audio,gateway": false (and out untouched) for a name not known, one twice, none
inline bool scrParse(const char* s, ScrList* out) {
  ScrList l;
  l.n = 0;
  if (!s) return false;
  const char* p = s;
  while (*p) {
    while (*p == ' ' || *p == ',') p++;
    if (!*p) break;
    const char* e = p;
    while (*e && *e != ',' && *e != ' ') e++;
    int k = scrKindOf(p, (size_t)(e - p));
    if (k < 0 || l.n >= SK_KINDS) return false;
    for (int i = 0; i < l.n; i++)
      if (l.kind[i] == k) return false;
    l.kind[l.n++] = (uint8_t)k;
    p = e;
  }
  if (!l.n) return false;
  *out = l;
  return true;
}
inline void scrText(const ScrList& l, char* out, size_t cap) {
  size_t at = 0;
  if (cap) out[0] = 0;
  for (int i = 0; i < l.n && at + 10 < cap; i++)
    at += (size_t)snprintf(out + at, cap - at, "%s%s", i ? "," : "", scrKindName(l.kind[i]));
}
inline bool scrHas(const ScrList& l, int kind) {
  for (int i = 0; i < l.n; i++)
    if (l.kind[i] == kind) return true;
  return false;
}
struct ScrRef {
  ScrKind kind;
  int index;   // SK_DECK: which deck page; SK_ZIGMON: which of ZIGMon's screens that show now
};
inline int scrKindPages(uint8_t k, bool audio, int deckPages, int zPages) {
  return k == SK_AUDIO ? (audio ? 1 : 0) : k == SK_DECK ? (deckPages > 0 ? deckPages : 0)
         : k == SK_ZIGMON ? (zPages > 0 ? zPages : 0) : 1;
}
// the pages now: at least one (a list of only kinds with nothing to show still shows home)
inline int scrPages(const ScrList& l, bool audio, int deckPages, int zPages) {
  int n = 0;
  for (int i = 0; i < l.n; i++) n += scrKindPages(l.kind[i], audio, deckPages, zPages);
  return n > 0 ? n : 1;
}
inline ScrRef scrPageAt(const ScrList& l, int page, bool audio, int deckPages, int zPages) {
  int n = 0;
  for (int i = 0; i < l.n; i++) n += scrKindPages(l.kind[i], audio, deckPages, zPages);
  if (n <= 0) return ScrRef{SK_HOME, 0};
  page = ((page % n) + n) % n;
  for (int i = 0; i < l.n; i++) {
    int c = scrKindPages(l.kind[i], audio, deckPages, zPages);
    if (page < c) return ScrRef{(ScrKind)l.kind[i], (l.kind[i] == SK_DECK || l.kind[i] == SK_ZIGMON) ? page : 0};
    page -= c;
  }
  return ScrRef{SK_HOME, 0};
}
// the page a kind starts at (-1: not in the list, or nothing of it shows now) - where the home button goes
inline int scrFirstOf(const ScrList& l, int kind, bool audio, int deckPages, int zPages) {
  int at = 0;
  for (int i = 0; i < l.n; i++) {
    int c = scrKindPages(l.kind[i], audio, deckPages, zPages);
    if (l.kind[i] == kind) return c ? at : -1;
    at += c;
  }
  return -1;
}

// A rectangle.
struct Rect {
  int16_t x, y, w, h;
};
inline bool inside(const Rect& r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

// The deck's grid: cols x rows tiles in the area under the status bar (y 28..236), a gap between them.
constexpr int DECK_TOP = 28;
constexpr int DECK_BOTTOM = 236;
constexpr int DECK_GAP = 6;
inline Rect tileRect(int cols, int rows, int index) {
  if (cols < 1) cols = 1;
  if (rows < 1) rows = 1;
  int c = index % cols, r = index / cols;
  int w = (SCREEN_W - DECK_GAP * (cols + 1)) / cols;
  int h = (DECK_BOTTOM - DECK_TOP - DECK_GAP * (rows - 1)) / rows;
  return Rect{(int16_t)(DECK_GAP + c * (w + DECK_GAP)), (int16_t)(DECK_TOP + r * (h + DECK_GAP)), (int16_t)w, (int16_t)h};
}
inline int tileAt(int cols, int rows, int x, int y) {
  for (int i = 0; i < cols * rows; i++)
    if (inside(tileRect(cols, rows, i), x, y)) return i;
  return -1;
}

// ---- the deck's pages (PROTOCOL.md 25) -------------------------------------------------------------------------
constexpr int DECK_MAX_PAGES = 8;
constexpr int DECK_MAX_TILES = 12;      // a page: 1x1 .. 4x3
constexpr size_t DECK_ID = 48;          // a tile's id: ZIGMon's item id, [A-Za-z0-9:._-]
constexpr size_t DECK_LABEL = 24;
constexpr size_t DECK_ICON = 16;
constexpr size_t DECK_VALUE = 16;

enum TileState : uint8_t { T_UNKNOWN = 0, T_OFF = 1, T_ON = 2, T_ALERT = 3, T_BUSY = 4 };
inline const char* tileStateName(TileState s) {
  return s == T_OFF ? "off" : s == T_ON ? "on" : s == T_ALERT ? "alert" : s == T_BUSY ? "busy" : "unknown";
}
inline TileState tileStateOf(const char* s) {
  if (!s) return T_UNKNOWN;
  if (strcmp(s, "off") == 0) return T_OFF;
  if (strcmp(s, "on") == 0) return T_ON;
  if (strcmp(s, "alert") == 0) return T_ALERT;
  if (strcmp(s, "busy") == 0) return T_BUSY;
  return T_UNKNOWN;
}

struct Tile {
  char id[DECK_ID];
  char label[DECK_LABEL];
  char icon[DECK_ICON];
  char value[DECK_VALUE];   // a reading ("21.5 °C"), "" = none
  uint8_t state;            // TileState
  bool hold;                // a press must be held 0.7 s (alarms, sirens)
  bool ro;                  // (1.15.3) shows only (a reading, a status): nothing to run, the cursor passes it by
  // (1.15.4) the id "-": an empty slot that keeps the grid's positions - nothing drawn, never selected or pressed
  bool gap;
  // (1.15.4) the tile's look: the Stream Deck plugin's looks by name (TileStyle) and its colour ("#rrggbb")
  uint8_t style;
  bool haveAccent;
  uint32_t accent;          // 0xRRGGBB
};
struct Page {
  char name[DECK_LABEL];
  uint8_t cols, rows;
  uint8_t n;
  Tile tiles[DECK_MAX_TILES];
};
struct Deck {
  uint8_t nPages;
  uint32_t rev;             // ZIGMon's revision of the layout
  Page pages[DECK_MAX_PAGES];
};

// (1.15.4) a tile's look: the Stream Deck plugin's looks, the same names as the Pi display's widgets (PROTOCOL.md 26);
// one not known is classic (today's tile)
enum TileStyle : uint8_t { TS_CLASSIC = 0, TS_MINIMAL, TS_FILL, TS_NEON, TS_SPLIT, TS_GLASS, TS_LABEL, TS_DOT, TS_LIGHT,
                           TS_CONTRAST, TS_STYLES };
inline const char* tileStyleName(int s) {
  static const char* const N[TS_STYLES] = {"classic", "minimal", "fill", "neon", "split", "glass", "label", "dot", "light",
                                           "contrast"};
  return s >= 0 && s < TS_STYLES ? N[s] : N[0];
}
inline uint8_t tileStyleOf(const char* s) {
  if (s)
    for (int i = 0; i < TS_STYLES; i++)
      if (strcmp(s, tileStyleName(i)) == 0) return (uint8_t)i;
  return TS_CLASSIC;
}
// "#rrggbb" into 0xRRGGBB; anything else false (the tile keeps its state's colours)
inline bool tileAccentOf(const char* s, uint32_t* out) {
  if (!s || strlen(s) != 7 || s[0] != '#') return false;
  uint32_t v = 0;
  for (int i = 1; i < 7; i++) {
    char c = s[i];
    int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (d < 0) return false;
    v = v << 4 | (uint32_t)d;
  }
  *out = v;
  return true;
}
// (1.15.4) the empty slot's id
inline bool isGapId(const char* s) { return s && s[0] == '-' && s[1] == 0; }
// a tile a press may run: not an empty slot, not "shows only"
inline bool tileRuns(const Tile& t) { return !t.gap && !t.ro; }

// (1.15.4) a tile's colours in its look (0xRRGGBB; NONE: not drawn), for the Core2's screen: the state still reads
// (lit tiles in their colour, an alert red), the accent replaces the look's colour, "shows only" is quieter
constexpr uint32_t LOOK_NONE = 0xFFFFFFFFu;
struct TileLook {
  uint32_t bg, border, fg, dim, bar, band, dot;
  bool bigLabel;   // "label": the name large, no icon
};
inline uint32_t mix24(uint32_t a, uint32_t b, int t) {   // t 0..255 of b over a
  uint32_t o = 0;
  for (int sh = 16; sh >= 0; sh -= 8) {
    int x = (int)((a >> sh) & 0xFF), y = (int)((b >> sh) & 0xFF);
    o |= (uint32_t)(x + (y - x) * t / 255) << sh;
  }
  return o;
}
inline TileLook tileLook(const Tile& t) {
  const uint32_t BG = 0x0D1117, PANEL = 0x161B22, PANEL2 = 0x1B212B, LINE = 0x262C37, LINE2 = 0x33405A, TEXT = 0xE6E9EF,
                 DIM = 0x8B94A3, OK = 0x3FB950, CRIT = 0xF85149, INFO = 0x58A6FF, WHITE = 0xFFFFFF, NEAR = 0x05070A,
                 PAPER = 0xE9EDF2, INK = 0x14181F, INK_DIM = 0x5B6370, PAPER_LINE = 0xC9D0DA;
  bool lit = t.state == T_ON || t.state == T_ALERT || t.state == T_BUSY;
  uint32_t sc = t.state == T_ON ? OK : t.state == T_ALERT ? CRIT : t.state == T_BUSY ? INFO : LINE2;
  uint32_t acc = t.state == T_ALERT ? CRIT : t.haveAccent ? (t.accent & 0xFFFFFF) : lit ? sc : INFO;
  TileLook k = {PANEL, t.state == T_ON ? OK : LINE, TEXT, DIM, sc, LOOK_NONE, LOOK_NONE, false};
  switch (t.style) {
    case TS_MINIMAL: k.bg = BG; k.border = lit ? acc : BG; k.bar = LOOK_NONE; k.dot = lit ? acc : LINE2; break;
    case TS_FILL: k.bg = lit ? mix24(PANEL, acc, 200) : PANEL2; k.border = k.bg; k.fg = WHITE; k.dim = mix24(WHITE, acc, 60);
                  k.bar = LOOK_NONE; break;
    case TS_NEON: k.bg = NEAR; k.border = lit ? acc : mix24(NEAR, acc, 90); k.bar = k.border; k.dim = mix24(DIM, acc, 80); break;
    case TS_SPLIT: k.band = lit ? mix24(PANEL, acc, 190) : LINE; k.bar = LOOK_NONE; k.border = LINE; break;
    case TS_GLASS: k.bg = mix24(PANEL2, acc, lit ? 40 : 10); k.border = mix24(LINE2, WHITE, 70); k.bar = lit ? acc : LOOK_NONE; break;
    case TS_LABEL: k.bigLabel = true; k.bar = lit ? acc : LOOK_NONE; k.border = lit ? acc : LINE; break;
    case TS_DOT: k.dot = lit ? acc : LINE2; k.bar = LOOK_NONE; k.border = LINE; break;
    case TS_LIGHT: k.bg = PAPER; k.border = lit ? acc : PAPER_LINE; k.fg = INK; k.dim = INK_DIM; k.bar = lit ? acc : PAPER_LINE; break;
    case TS_CONTRAST: k.bg = 0x000000; k.border = WHITE; k.fg = WHITE; k.dim = WHITE; k.bar = lit ? WHITE : LOOK_NONE; break;
    default:   // classic: today's tile, its bar in the accent when one is given
      if (t.haveAccent) { k.bar = lit ? acc : mix24(PANEL, acc, 120); if (t.state == T_ON) k.border = acc; }
      break;
  }
  if (t.ro) { k.bg = mix24(k.bg, BG, 110); k.fg = mix24(k.fg, k.bg, 60); }   // shows only: quieter
  return k;
}

inline bool validTileId(const char* s) {
  size_t n = s ? strlen(s) : 0;
  if (n < 1 || n >= DECK_ID) return false;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ':' || c == '.' ||
          c == '_' || c == '-'))
      return false;
  }
  return true;
}
// Printable text only, cut to the field (UTF-8 kept whole: a cut never splits a character).
inline void copyText(char* dst, size_t cap, const char* src) {
  size_t o = 0;
  if (src)
    for (size_t i = 0; src[i] && o + 1 < cap; i++) {
      unsigned char c = (unsigned char)src[i];
      if (c < 0x20 || c == 0x7F) continue;
      if (c >= 0x80) {   // a UTF-8 sequence: all of it or none
        size_t len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (o + len >= cap) break;
        for (size_t k = 0; k < len && src[i + k]; k++) dst[o++] = src[i + k];
        i += len - 1;
        continue;
      }
      dst[o++] = (char)c;
    }
  dst[o] = 0;
}
inline bool validGrid(int cols, int rows) { return cols >= 1 && cols <= 4 && rows >= 1 && rows <= 3; }

// ---- (1.14.0) hold-to-act buttons: deck hold tiles and the Audio page's siren ------------------------------------
constexpr uint32_t HOLD_MS = 700;        // a hold tile or the siren acts after this long under the finger
enum HoldEvent : uint8_t { H_NONE = 0, H_START, H_STOP };
// One press at a time: begin() on the touch-down inside the button, update() while it stays down (inside: still on
// it), end() on the lift. START once the hold reaches HOLD_MS (and only when allowed); STOP on the lift or when the
// finger slides off, only after a START. pct() is the ring around the button (0..100).
struct HoldButton {
  bool down = false, started = false;
  uint32_t at = 0;
  void begin(uint32_t now) { down = true; started = false; at = now; }
  int pct(uint32_t now) const {
    if (!down) return 0;
    uint32_t d = now - at;
    return d >= HOLD_MS ? 100 : (int)(d * 100 / HOLD_MS);
  }
  HoldEvent update(uint32_t now, bool inside, bool allowed) {
    if (!down) return H_NONE;
    if (!inside) return end();
    if (!started && allowed && now - at >= HOLD_MS) { started = true; return H_START; }
    return H_NONE;
  }
  HoldEvent end() {
    bool was = down && started;
    down = false;
    started = false;
    return was ? H_STOP : H_NONE;
  }
};
// The screen's own sounds (the touch buzz, the siren button) stay quiet while silent mode is on.
inline bool screenSoundAllowed(bool silent) { return !silent; }

// ---- (1.14.0) the built-in microphone (an SPM1423 PDM microphone: CLK GPIO 0 shared with the speaker's WS, DATA 34) --
constexpr int MIC_PDM_CLK = 0;
constexpr int MIC_PDM_DATA = 34;
constexpr int MIC_GAIN = 16;             // M5Unified's magnification for this microphone
// Record from the built-in microphone or from the Bluetooth link (a TV or a phone sends its sound).
enum RecordFrom : uint8_t { REC_BUILTIN = 0, REC_BLUETOOTH = 1 };
inline const char* recordFromName(RecordFrom r) { return r == REC_BLUETOOTH ? "bluetooth" : "builtin"; }
inline int recordFromOf(const char* s) {
  if (!s) return -1;
  return !strcmp(s, "builtin") ? REC_BUILTIN : !strcmp(s, "bluetooth") ? REC_BLUETOOTH : -1;
}
// nullptr when a recording may start, else why. The built-in microphone records in any role but off; the Bluetooth
// link needs the headphones role and Bluetooth running.
inline const char* recordProblem(RecordFrom from, bool roleOff, bool roleListens, bool btOk) {
  if (from == REC_BUILTIN) return roleOff ? "the role is off: set it to speaker or headphones" : nullptr;
  if (!roleListens) return "the role does not listen: set it to headphones (a TV sends its sound here)";
  if (!btOk) return "Bluetooth is not running";
  return nullptr;
}
// The PDM samples to 16-bit PCM for ZIGMon: the DC taken off (a one-pole high-pass at ~2.5 Hz at 16 kHz), then
// MIC_GAIN, clipped.
struct MicFilter {
  int32_t dc = 0;   // the running mean, Q16
  int16_t step(int16_t x) {
    dc += (((int32_t)x << 16) - dc) >> 10;
    int32_t v = ((int32_t)x - (dc >> 16)) * MIC_GAIN;
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
  }
};

}  // namespace core2
}  // namespace gw
