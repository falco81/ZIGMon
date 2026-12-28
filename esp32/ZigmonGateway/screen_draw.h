// ZIGMon ESP32 Gateway - (1.14.0) the M5Stack Core2 screen's look: the gateway web page's palette (web/app.css), the
// fonts, a few drawn icons and the parts the screen and the deck share (a tile, a chip, a bar). Only in a Core2 build.
#pragma once

#include "gw_config.h"
#if GW_WITH_SCREEN

#include <M5GFX.h>
#include <string.h>

#include "core2_logic.h"

namespace gw {
namespace screen {

// web/app.css :root, as RGB565
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
constexpr uint16_t C_BG = rgb(0x0D, 0x11, 0x17);
constexpr uint16_t C_PANEL = rgb(0x16, 0x1B, 0x22);
constexpr uint16_t C_PANEL2 = rgb(0x1B, 0x21, 0x2B);
constexpr uint16_t C_LINE = rgb(0x26, 0x2C, 0x37);
constexpr uint16_t C_LINE2 = rgb(0x33, 0x40, 0x5A);
constexpr uint16_t C_TEXT = rgb(0xE6, 0xE9, 0xEF);
constexpr uint16_t C_DIM = rgb(0x8B, 0x94, 0xA3);
constexpr uint16_t C_OK = rgb(0x3F, 0xB9, 0x50);
constexpr uint16_t C_WARN = rgb(0xD2, 0x99, 0x22);
constexpr uint16_t C_CRIT = rgb(0xF8, 0x51, 0x49);
constexpr uint16_t C_INFO = rgb(0x58, 0xA6, 0xFF);

// Labels may be Czech (č, ř, ž): efont covers Latin Extended. Big digits: FreeSansBold.
inline const lgfx::IFont* fontSmall() { return &fonts::efontCN_12; }
inline const lgfx::IFont* fontText() { return &fonts::efontCN_16; }
inline const lgfx::IFont* fontTextB() { return &fonts::efontCN_16_b; }
inline const lgfx::IFont* fontBig() { return &fonts::FreeSansBold24pt7b; }
inline const lgfx::IFont* fontMid() { return &fonts::FreeSansBold12pt7b; }

inline uint16_t stateColor(uint8_t st) {
  return st == core2::T_ON ? C_OK : st == core2::T_ALERT ? C_CRIT : st == core2::T_BUSY ? C_INFO : C_LINE2;
}

// A drawn icon in a size x size box at (x, y): plug, light, power, thermo, lock, bell, speaker, scene, shield, door,
// fan, wifi, battery, grid; anything else a dot.
inline void icon(M5Canvas& c, const char* name, int x, int y, int s, uint16_t col) {
  int cx = x + s / 2, cy = y + s / 2, r = s / 2 - 1;
  if (!name) name = "";
  if (!strcmp(name, "light") || !strcmp(name, "bulb")) {
    c.fillCircle(cx, cy - s / 8, r * 6 / 10, col);
    c.fillRect(cx - r / 4, cy + r * 4 / 10, r / 2 + 1, r / 3, col);
  } else if (!strcmp(name, "plug") || !strcmp(name, "socket")) {
    c.drawCircle(cx, cy, r, col);
    c.fillCircle(cx - r / 3, cy, r / 6 + 1, col);
    c.fillCircle(cx + r / 3, cy, r / 6 + 1, col);
  } else if (!strcmp(name, "power")) {
    c.drawArc(cx, cy, r, r - 2, 300, 240, col);
    c.fillRect(cx - 1, cy - r, 3, r, col);
  } else if (!strcmp(name, "thermo") || !strcmp(name, "heat")) {
    c.fillRoundRect(cx - r / 5, y + 1, r * 2 / 5 + 1, s * 6 / 10, r / 5, col);
    c.fillCircle(cx, cy + r / 2, r / 3 + 1, col);
  } else if (!strcmp(name, "lock")) {
    c.drawArc(cx, cy - r / 4, r / 2, r / 2 - 2, 180, 360, col);
    c.fillRoundRect(cx - r * 6 / 10, cy - r / 6, r * 12 / 10, r * 8 / 10, 3, col);
  } else if (!strcmp(name, "bell") || !strcmp(name, "alarm")) {
    c.fillTriangle(cx, y + 2, cx - r * 7 / 10, cy + r / 2, cx + r * 7 / 10, cy + r / 2, col);
    c.fillCircle(cx, cy + r * 7 / 10, r / 5 + 1, col);
  } else if (!strcmp(name, "speaker") || !strcmp(name, "sound") || !strcmp(name, "siren")) {
    c.fillRect(x + s / 6, cy - r / 3, r / 2, r * 2 / 3, col);
    c.fillTriangle(x + s / 6 + r / 2, cy - r / 3, x + s / 6 + r / 2, cy + r / 3, cx + r / 6, cy, col);
    c.fillTriangle(x + s / 6 + r / 4, cy, cx + r / 6, y + 2, cx + r / 6, y + s - 2, col);
    c.drawArc(cx + r / 6, cy, r * 7 / 10, r * 7 / 10 - 2, 300, 60, col);
  } else if (!strcmp(name, "scene") || !strcmp(name, "star")) {
    for (int k = 0; k < 5; k++) {
      float a0 = -1.5708f + k * 1.2566f, a1 = a0 + 2.5133f;
      c.fillTriangle(cx, cy, cx + (int)(r * cosf(a0)), cy + (int)(r * sinf(a0)), cx + (int)(r * cosf(a1)),
                     cy + (int)(r * sinf(a1)), col);
    }
  } else if (!strcmp(name, "shield") || !strcmp(name, "security")) {
    c.fillTriangle(x + 2, y + 2, x + s - 2, y + 2, cx, y + s - 1, col);
    c.fillRect(x + 2, y + 2, s - 4, s / 3, col);
  } else if (!strcmp(name, "door") || !strcmp(name, "window")) {
    c.drawRect(x + s / 4, y + 1, s / 2, s - 2, col);
    c.fillCircle(x + s * 2 / 3 - 2, cy, 2, col);
  } else if (!strcmp(name, "fan")) {
    for (int k = 0; k < 3; k++) {
      float a = k * 2.094f;
      c.fillCircle(cx + (int)(r / 2 * cosf(a)), cy + (int)(r / 2 * sinf(a)), r / 3 + 1, col);
    }
    c.fillCircle(cx, cy, r / 6 + 1, C_BG);
  } else if (!strcmp(name, "grid")) {
    int q = s / 2 - 2;
    for (int k = 0; k < 4; k++) c.fillRoundRect(x + 1 + (k % 2) * (q + 2), y + 1 + (k / 2) * (q + 2), q, q, 2, col);
  } else {
    c.fillCircle(cx, cy, r / 2, col);
  }
}

// Wi-Fi bars (0..4) in a w x h box.
inline void wifiBars(M5Canvas& c, int x, int y, int w, int h, int bars, uint16_t on, uint16_t off) {
  int bw = (w - 6) / 4;
  for (int i = 0; i < 4; i++) {
    int bh = h * (i + 1) / 4;
    c.fillRoundRect(x + i * (bw + 2), y + h - bh, bw, bh, 1, i < bars ? on : off);
  }
}

// A rounded chip: a dot of its colour and its text.
inline int chip(M5Canvas& c, int x, int y, const char* text, uint16_t col) {
  c.setFont(fontSmall());
  int w = c.textWidth(text) + 22;
  c.fillRoundRect(x, y, w, 18, 9, C_PANEL2);
  c.drawRoundRect(x, y, w, 18, 9, C_LINE2);
  c.fillCircle(x + 9, y + 9, 3, col);
  c.setTextColor(C_TEXT, C_PANEL2);
  c.setTextDatum(lgfx::middle_left);
  c.drawString(text, x + 16, y + 10);
  return w;
}

// A bar: value of max, its colour by thresholds the caller picked.
inline void bar(M5Canvas& c, int x, int y, int w, int h, int pct, uint16_t col) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  c.fillRoundRect(x, y, w, h, h / 2, C_LINE);
  if (pct) c.fillRoundRect(x, y, (w * pct) / 100 < h ? h : (w * pct) / 100, h, h / 2, col);
}

// A deck tile: its panel, a state stripe, the icon, the label, the value; pressed = lit; a hold ring.
inline uint16_t rgb24(uint32_t v) { return rgb((uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v); }
// a tile in its look (1.15.4: the Stream Deck plugin's looks, core2::tileLook): its card, the state's bar or band or
// dot, the icon, the label (large in "label") and the value; pressed lights it, a hold fills a ring round it
inline void drawTile(M5Canvas& c, const core2::Rect& r, const char* label, const char* iconName, const char* value,
                     uint8_t st, bool pressed, int holdPct, bool hold, uint8_t style = core2::TS_CLASSIC,
                     bool haveAccent = false, uint32_t accent = 0, bool ro = false) {
  core2::Tile t{};
  t.state = st;
  t.style = style;
  t.haveAccent = haveAccent;
  t.accent = accent;
  t.ro = ro;
  core2::TileLook k = core2::tileLook(t);
  uint16_t bg = pressed ? C_LINE2 : rgb24(k.bg);
  c.fillRoundRect(r.x, r.y, r.w, r.h, 10, bg);
  if (k.band != core2::LOOK_NONE) {   // "split": a coloured band on top
    int band = r.h / 4 < 12 ? 12 : r.h / 4;
    c.fillRoundRect(r.x, r.y, r.w, band + 8, 10, rgb24(k.band));
    c.fillRect(r.x, r.y + band, r.w, 8, bg);
  }
  if (k.border != core2::LOOK_NONE) {
    c.drawRoundRect(r.x, r.y, r.w, r.h, 10, rgb24(k.border));
    if (style == core2::TS_NEON || style == core2::TS_CONTRAST) c.drawRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 9, rgb24(k.border));
  }
  if (k.bar != core2::LOOK_NONE) c.fillRoundRect(r.x + 8, r.y + 6, r.w - 16, 3, 1, rgb24(k.bar));
  if (k.dot != core2::LOOK_NONE) c.fillCircle(r.x + r.w - 10, r.y + 10, 4, rgb24(k.dot));
  uint16_t fg = rgb24(k.fg), dim = rgb24(k.dim);
  if (!k.bigLabel) {
    int is = r.h >= 90 ? 30 : r.h >= 64 ? 24 : 18;
    uint16_t ic = st == core2::T_ALERT ? C_CRIT : style == core2::TS_CLASSIC && st == core2::T_ON ? C_OK
                  : st == core2::T_ON && k.bar != core2::LOOK_NONE ? rgb24(k.bar) : fg;
    icon(c, iconName, r.x + (r.w - is) / 2, r.y + 14, is, ic);
  }
  c.setTextDatum(k.bigLabel ? lgfx::middle_center : lgfx::bottom_center);
  c.setTextColor(fg, bg);
  c.setFont(k.bigLabel || r.w >= 90 ? fontText() : fontSmall());
  // a label wider than the tile: cut at a character (UTF-8 kept whole)
  char buf[core2::DECK_LABEL];
  strncpy(buf, label ? label : "", sizeof buf - 1);
  buf[sizeof buf - 1] = 0;
  while (buf[0] && c.textWidth(buf) > r.w - 10) {
    size_t n = strlen(buf);
    do { n--; } while (n && ((unsigned char)buf[n] & 0xC0) == 0x80);
    buf[n] = 0;
  }
  int ly = k.bigLabel ? r.y + r.h / 2 - (value && *value ? 8 : 0) : r.y + r.h - (value && *value ? 22 : 8);
  c.drawString(buf, r.x + r.w / 2, ly);
  if (value && *value) {
    c.setTextDatum(lgfx::bottom_center);
    c.setFont(fontSmall());
    c.setTextColor(dim, bg);
    c.drawString(value, r.x + r.w / 2, r.y + r.h - 6);
  }
  if (hold && pressed && holdPct > 0) {
    int rr = (r.h < r.w ? r.h : r.w) / 2 - 4;
    c.drawArc(r.x + r.w / 2, r.y + r.h / 2, rr, rr - 3, 270, 270 + holdPct * 360 / 100, C_WARN);
  }
}

// (1.15.5) over a tile drawn from ZIGMon's picture: the finger on it (a ring in the highlight colour) and a hold's
// progress, as drawTile draws them
inline void drawTileOver(M5Canvas& c, const core2::Rect& r, bool pressed, int holdPct, bool hold) {
  if (pressed) {
    c.drawRoundRect(r.x, r.y, r.w, r.h, 10, C_INFO);
    c.drawRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 9, C_INFO);
  }
  if (hold && pressed && holdPct > 0) {
    int rr = (r.h < r.w ? r.h : r.w) / 2 - 4;
    c.drawArc(r.x + r.w / 2, r.y + r.h / 2, rr, rr - 3, 270, 270 + holdPct * 360 / 100, C_WARN);
  }
}

}  // namespace screen
}  // namespace gw

#endif
