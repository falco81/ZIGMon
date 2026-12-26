// (Pi) A small drawing surface for the Pirate Audio HAT's 240x240 display: RGB565, anti-aliased shapes (rounded
// rectangles, arcs, discs) and text (TrueType through stb_truetype: DejaVu Sans, which Raspberry Pi OS has; Czech and
// any other Latin text). src/pi_gfx.cpp.
#pragma once
#include <stdint.h>

namespace gfx {
constexpr int W = 240, H = 240;
inline constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)); }
// the web UI's palette (app.css)
constexpr uint16_t BG = rgb(0x0D, 0x11, 0x17), PANEL = rgb(0x16, 0x1B, 0x22), PANEL2 = rgb(0x1B, 0x21, 0x2B),
                   LINE = rgb(0x26, 0x2C, 0x37), LINE2 = rgb(0x33, 0x40, 0x5A), TEXT = rgb(0xE6, 0xE9, 0xEF),
                   DIM = rgb(0x8B, 0x94, 0xA3), OK = rgb(0x3F, 0xB9, 0x50), WARN = rgb(0xD2, 0x99, 0x22),
                   CRIT = rgb(0xF8, 0x51, 0x49), INFO = rgb(0x58, 0xA6, 0xFF), WHITE = 0xFFFF;
enum Align { LEFT = 0, CENTER = 1, RIGHT = 2 };

struct Canvas {
  uint16_t px[W * H];
  void fill(uint16_t c);
  void blend(int x, int y, uint16_t c, uint8_t a);      // a: 0..255
  void rect(int x, int y, int w, int h, uint16_t c);
  void round(int x, int y, int w, int h, int r, uint16_t c);           // filled, anti-aliased corners
  void roundLine(int x, int y, int w, int h, int r, uint16_t c);       // a 1.5 px outline
  void disc(float cx, float cy, float r, uint16_t c);
  // a ring from a0 to a1 degrees (0 = top, clockwise), thickness t
  void arc(float cx, float cy, float r, float t, float a0, float a1, uint16_t c);
  // text at (x, baseline y) in px size; bold; the width drawn (or measured with draw = false)
  int text(int x, int y, const char* s, float size, uint16_t c, Align al = LEFT, bool bold = false, int maxW = 0);
  int measure(const char* s, float size, bool bold = false);
};
bool fontsLoaded();
const char* fontProblem();
}  // namespace gfx
