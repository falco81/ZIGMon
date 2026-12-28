// ZIGMon ESP32 Gateway - (PROTOCOL.md 26) the M5Stack Core2's screen sprite as a surface for ZIGMon's screens
// (pscr_canvas.h): the shapes drawn pixel by pixel into the sprite's own buffer (in PSRAM, RGB565 with its bytes
// swapped, as M5GFX keeps a 16-bit sprite), the text through M5GFX's fonts: efont (Czech and any Latin) up to 18 px,
// FreeSans / FreeSansBold above for text in ASCII (a degree sign drawn as a small ring), efont scaled for the rest.
// Only the fonts the Core2's own pages already use plus the small FreeSans ones: no new efont size (each is 200-500 KB
// of flash). Only in a Core2 build.
#pragma once

#include "gw_config.h"
#if GW_WITH_SCREEN && GW_WITH_PSCREENS

#include <M5GFX.h>
#include <string.h>

#include "pscr_canvas.h"

namespace gw {
namespace screen {

class SpriteSurface : public pscr::Surface {
 public:
  explicit SpriteSurface(M5Canvas& c) : c_(c), buf_((uint16_t*)c.getBuffer()), w_((int)c.width()), h_((int)c.height()) {}
  bool ok() const { return buf_ != nullptr; }
  int width() const override { return w_; }
  int height() const override { return h_; }
  void blend(int x, int y, uint16_t c, uint8_t a) override {
    if (x < 0 || y < 0 || x >= w_ || y >= h_ || !a || !buf_) return;
    uint16_t& d = buf_[y * w_ + x];
    d = sw(pscr::blend565(sw(d), c, a));
  }
  void fill(uint16_t c) override { rect(0, 0, w_, h_, c); }
  void rect(int x, int y, int w, int h, uint16_t c) override {
    if (!buf_) return;
    uint16_t v = sw(c);
    int x0 = x < 0 ? 0 : x, x1 = x + w > w_ ? w_ : x + w, y0 = y < 0 ? 0 : y, y1 = y + h > h_ ? h_ : y + h;
    for (int j = y0; j < y1; j++)
      for (int i = x0; i < x1; i++) buf_[j * w_ + i] = v;
  }
  int measure(const char* s, float size, bool bold) override { return run(0, 0, s, size, 0, bold, false); }
  int text(int x, int y, const char* s, float size, uint16_t c, pscr::Align al, bool bold, int maxW) override {
    if (!s || !*s) return 0;
    char t[128];
    strncpy(t, s, sizeof t - 1);
    t[sizeof t - 1] = 0;
    int w = measure(t, size, bold);
    if (maxW > 0 && w > maxW) {   // too wide: cut at a whole character, end with dots
      size_t n = strlen(t);
      while (n > 0) {
        do { n--; } while (n > 0 && ((unsigned char)t[n] & 0xC0) == 0x80);
        if (n + 4 > sizeof t) continue;
        memcpy(t + n, "...", 4);
        if ((w = measure(t, size, bold)) <= maxW) break;
      }
      if (!n) return 0;
    }
    int x0 = al == pscr::AL_CENTER ? x - w / 2 : al == pscr::AL_RIGHT ? x - w : x;
    return run(x0, y, t, size, c, bold, true);
  }

 private:
  static uint16_t sw(uint16_t v) { return (uint16_t)((v << 8) | (v >> 8)); }
  // the font for a size: the efont the Core2 has up to 18 px, else FreeSans (ASCII); its scale
  struct Pick {
    const lgfx::IFont* f;
    float scale;
    bool fakeBold;   // efont 12 has no bold in the build: drawn twice, a pixel apart
  };
  static bool ascii(const char* s) {
    for (const unsigned char* p = (const unsigned char*)s; *p; p++)
      if (*p >= 0x80 && !(p[0] == 0xC2 && p[1] == 0xB0)) return false;   // the degree sign is drawn
      else if (*p == 0xC2) p++;
    return true;
  }
  static Pick pick(const char* s, float size, bool bold) {
    if (size < 14.5f) return Pick{&fonts::efontCN_12, 1, bold};
    if (size < 19.0f) return Pick{bold ? (const lgfx::IFont*)&fonts::efontCN_16_b : &fonts::efontCN_16, 1, false};
    if (!ascii(s)) {   // Czech in a big value: efont 16, scaled to the size
      float k = size / 17.0f;
      return Pick{bold ? (const lgfx::IFont*)&fonts::efontCN_16_b : &fonts::efontCN_16, k > 3 ? 3 : k, false};
    }
    // FreeSans at the Pi's size (the size is DejaVu's height: its capitals are 0.63 of it): 9 / 12 / 18 / 24 pt
    if (size < 25) return Pick{bold ? (const lgfx::IFont*)&fonts::FreeSansBold9pt7b : &fonts::FreeSans9pt7b, 1, false};
    if (size < 34) return Pick{bold ? (const lgfx::IFont*)&fonts::FreeSansBold12pt7b : &fonts::FreeSans12pt7b, 1, false};
    if (size < 48) return Pick{bold ? (const lgfx::IFont*)&fonts::FreeSansBold18pt7b : &fonts::FreeSans18pt7b, 1, false};
    float k = size / 53.0f;
    return Pick{bold ? (const lgfx::IFont*)&fonts::FreeSansBold24pt7b : &fonts::FreeSans24pt7b, k < 1 ? 1 : k > 2 ? 2 : k, false};
  }
  // s at (x, baseline y): measured (draw false) or drawn; its width. A degree sign between the pieces as a ring.
  int run(int x, int y, const char* s, float size, uint16_t c, bool bold, bool draw) {
    Pick p = pick(s, size, bold);
    c_.setFont(p.f);
    c_.setTextSize(p.scale);
    c_.setTextDatum(lgfx::baseline_left);
    c_.setTextColor(c);
    bool ring = p.f != &fonts::efontCN_12 && p.f != &fonts::efontCN_16 && p.f != &fonts::efontCN_16_b;
    int at = x;
    char piece[128];
    const char* q = s;
    while (*q) {
      const char* e = ring ? strstr(q, "\xC2\xB0") : nullptr;
      size_t n = e ? (size_t)(e - q) : strlen(q);
      if (n >= sizeof piece) n = sizeof piece - 1;
      memcpy(piece, q, n);
      piece[n] = 0;
      if (n) {
        if (draw) {
          c_.drawString(piece, at, y);
          if (p.fakeBold) c_.drawString(piece, at + 1, y);
        }
        at += (int)c_.textWidth(piece) + (p.fakeBold ? 1 : 0);
      }
      if (!e) break;
      float r = size * 0.09f + 1.0f;   // the degree sign
      if (draw) arc(at + r + 1.5f, y - size * 0.6f + r, r, r * 0.55f + 0.6f, 0, 360, c);
      at += (int)(2 * r + 4);
      q = e + 2;
    }
    c_.setTextSize(1);
    return at - x;
  }
  M5Canvas& c_;
  uint16_t* buf_;
  int w_, h_;
};

}  // namespace screen
}  // namespace gw

#endif
