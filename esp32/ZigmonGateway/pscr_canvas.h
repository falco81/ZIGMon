// ZIGMon ESP32 Gateway - (PROTOCOL.md 26) the drawing surface ZIGMon's screens (pirate_screens.cpp) draw on, whatever
// the display: RGB565, anti-aliased shapes (rounded rectangles, arcs, discs) and text at a pixel size. Each display
// gives its own: the Raspberry Pi's Pirate Audio HAT (240 x 240, linux_gfx.h: pirate_screens.h wraps its canvas), the
// M5Stack Core2 (320 x 240, M5GFX: screen_surface.h). A surface only has to blend a pixel and draw text; the shapes
// here are drawn through blend() exactly as the Pi's own canvas draws them (esp32/linux/src/pi_gfx.cpp), so a screen
// looks the same on both. Portable: no Arduino, no display library.
#pragma once
#include <math.h>
#include <stdint.h>

namespace gw {
namespace pscr {

inline constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
// the web UI's palette (app.css), the same as the Pi's (linux_gfx.h) and the Core2's (screen_draw.h)
namespace pal {
constexpr uint16_t BG = rgb(0x0D, 0x11, 0x17), PANEL = rgb(0x16, 0x1B, 0x22), PANEL2 = rgb(0x1B, 0x21, 0x2B),
                   LINE = rgb(0x26, 0x2C, 0x37), LINE2 = rgb(0x33, 0x40, 0x5A), TEXT = rgb(0xE6, 0xE9, 0xEF),
                   DIM = rgb(0x8B, 0x94, 0xA3), OK = rgb(0x3F, 0xB9, 0x50), WARN = rgb(0xD2, 0x99, 0x22),
                   CRIT = rgb(0xF8, 0x51, 0x49), INFO = rgb(0x58, 0xA6, 0xFF), WHITE = 0xFFFF;
}  // namespace pal
enum Align : uint8_t { AL_LEFT = 0, AL_CENTER = 1, AL_RIGHT = 2 };

class Surface {
 public:
  virtual ~Surface() {}
  virtual int width() const = 0;
  virtual int height() const = 0;
  // a pixel: c over what is there, a 0..255 (outside: nothing)
  virtual void blend(int x, int y, uint16_t c, uint8_t a) = 0;
  // text at (x, baseline y) in px size, bold; cut with an ellipsis to maxW (0: no limit); the width drawn
  virtual int text(int x, int y, const char* s, float size, uint16_t c, Align al = AL_LEFT, bool bold = false, int maxW = 0) = 0;
  virtual int measure(const char* s, float size, bool bold = false) = 0;

  virtual void fill(uint16_t c) { rect(0, 0, width(), height(), c); }
  virtual void rect(int x, int y, int w, int h, uint16_t c) {
    for (int j = y < 0 ? 0 : y; j < y + h && j < height(); j++)
      for (int i = x < 0 ? 0 : x; i < x + w && i < width(); i++) blend(i, j, c, 255);
  }
  // filled, anti-aliased corners
  virtual void round(int x, int y, int w, int h, int r, uint16_t c) {
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    for (int j = 0; j < h; j++)
      for (int i = 0; i < w; i++) {
        float dx = 0, dy = 0;
        if (i < r) dx = r - i - 0.5f; else if (i >= w - r) dx = i - (w - r) + 0.5f;
        if (j < r) dy = r - j - 0.5f; else if (j >= h - r) dy = j - (h - r) + 0.5f;
        float a = 1;
        if (dx > 0 && dy > 0) a = clamp01(r - sqrtf(dx * dx + dy * dy) + 0.5f);
        if (a > 0) blend(x + i, y + j, c, (uint8_t)(a * 255));
      }
  }
  // a 1.5 px outline
  virtual void roundLine(int x, int y, int w, int h, int r, uint16_t c) {
    for (int j = 0; j < h; j++)
      for (int i = 0; i < w; i++) {
        float dx = 0, dy = 0;
        if (i < r) dx = r - i - 0.5f; else if (i >= w - r) dx = i - (w - r) + 0.5f;
        if (j < r) dy = r - j - 0.5f; else if (j >= h - r) dy = j - (h - r) + 0.5f;
        float d;   // the distance in from the outer edge
        if (dx > 0 && dy > 0) d = r - sqrtf(dx * dx + dy * dy);
        else {
          float ex = fminf((float)i + 0.5f, (float)(w - i) - 0.5f), ey = fminf((float)j + 0.5f, (float)(h - j) - 0.5f);
          d = fminf(ex, ey);
          if (dx > 0) d = fminf(d, r - dx);
          if (dy > 0) d = fminf(d, r - dy);
        }
        float a = clamp01(d + 0.5f) * clamp01(2.0f - d);
        if (a > 0) blend(x + i, y + j, c, (uint8_t)(a * 255));
      }
  }
  virtual void disc(float cx, float cy, float r, uint16_t c) {
    for (int j = (int)(cy - r - 1); j <= (int)(cy + r + 1); j++)
      for (int i = (int)(cx - r - 1); i <= (int)(cx + r + 1); i++) {
        float d = sqrtf((i + 0.5f - cx) * (i + 0.5f - cx) + (j + 0.5f - cy) * (j + 0.5f - cy));
        float a = clamp01(r - d + 0.5f);
        if (a > 0) blend(i, j, c, (uint8_t)(a * 255));
      }
  }
  // a ring from a0 to a1 degrees (0 = top, clockwise), thickness t
  virtual void arc(float cx, float cy, float r, float t, float a0, float a1, uint16_t c) {
    for (int j = (int)(cy - r - 1); j <= (int)(cy + r + 1); j++)
      for (int i = (int)(cx - r - 1); i <= (int)(cx + r + 1); i++) {
        float dx = i + 0.5f - cx, dy = j + 0.5f - cy;
        float d = sqrtf(dx * dx + dy * dy);
        float cov = clamp01(r - d + 0.5f) * clamp01(d - (r - t) + 0.5f);
        if (cov <= 0) continue;
        float ang = atan2f(dx, -dy) * 180.0f / 3.14159265358979f;   // 0 = top, clockwise
        if (ang < 0) ang += 360;
        if (ang < a0 || ang > a1) continue;
        blend(i, j, c, (uint8_t)(cov * 255));
      }
  }

 protected:
  static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
};

// an RGB565 pixel blended over another, a 0..255 (the Pi's canvas does the same)
inline uint16_t blend565(uint16_t d, uint16_t c, uint8_t a) {
  if (a == 255) return c;
  int r1 = (d >> 11) & 31, g1 = (d >> 5) & 63, b1 = d & 31;
  int r2 = (c >> 11) & 31, g2 = (c >> 5) & 63, b2 = c & 31;
  r1 += (r2 - r1) * a / 255;
  g1 += (g2 - g1) * a / 255;
  b1 += (b2 - b1) * a / 255;
  return (uint16_t)((r1 << 11) | (g1 << 5) | b1);
}

}  // namespace pscr
}  // namespace gw
