// (Pi) The drawing surface for the Pirate Audio display (include/linux_gfx.h). Text: stb_truetype (third_party/,
// MIT or public domain, pinned to its commit) with DejaVu Sans and DejaVu Sans Bold from /usr/share/fonts (the
// package fonts-dejavu-core; ZGW_FONT_DIR to look elsewhere); glyphs rendered once per size and kept.
#include "linux_gfx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <mutex>
#include <string>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "third_party/stb_truetype.h"

namespace gfx {
namespace {

struct Font {
  std::vector<unsigned char> data;
  stbtt_fontinfo info;
  bool ok = false;
};
Font g_reg, g_bold;
bool g_tried = false;
std::string g_problem;
std::mutex g_mx;

struct Glyph {
  int w = 0, h = 0, xoff = 0, yoff = 0, adv = 0;
  std::vector<uint8_t> a;
};
std::map<uint64_t, Glyph> g_cache;

bool loadFont(Font& f, const char* name) {
  const char* dirs[] = {getenv("ZGW_FONT_DIR"), "/usr/share/fonts/truetype/dejavu", nullptr};
  for (int i = 0; i < 2; i++) {
    if (!dirs[i]) continue;
    std::string p = std::string(dirs[i]) + "/" + name;
    FILE* fp = fopen(p.c_str(), "rb");
    if (!fp) continue;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (n <= 0 || n > 4 * 1024 * 1024) { fclose(fp); continue; }
    f.data.resize((size_t)n);
    size_t got = fread(f.data.data(), 1, (size_t)n, fp);
    fclose(fp);
    if (got != (size_t)n) continue;
    f.ok = stbtt_InitFont(&f.info, f.data.data(), stbtt_GetFontOffsetForIndex(f.data.data(), 0)) != 0;
    if (f.ok) return true;
  }
  return false;
}
void loadFonts() {
  if (g_tried) return;
  g_tried = true;
  bool a = loadFont(g_reg, "DejaVuSans.ttf");
  bool b = loadFont(g_bold, "DejaVuSans-Bold.ttf");
  if (!a) g_problem = "no DejaVu Sans (sudo apt install fonts-dejavu-core): the display shows no text";
  if (a && !b) g_bold = g_reg;   // bold drawn regular
  (void)b;
}

// the next code point of a UTF-8 string
uint32_t nextCp(const char*& s) {
  const unsigned char* p = (const unsigned char*)s;
  uint32_t c = *p++;
  int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
  if (extra) c &= (0x3F >> extra);
  for (int i = 0; i < extra && *p; i++) c = (c << 6) | (*p++ & 0x3F);
  s = (const char*)p;
  return c;
}

const Glyph& glyph(uint32_t cp, float size, bool bold) {
  uint64_t key = ((uint64_t)cp << 24) | ((uint64_t)(size * 4) << 1) | (bold ? 1 : 0);
  auto it = g_cache.find(key);
  if (it != g_cache.end()) return it->second;
  Glyph& g = g_cache[key];
  Font& f = bold ? g_bold : g_reg;
  if (!f.ok) return g;
  float sc = stbtt_ScaleForPixelHeight(&f.info, size);
  int idx = stbtt_FindGlyphIndex(&f.info, (int)cp);
  int adv, lsb;
  stbtt_GetGlyphHMetrics(&f.info, idx, &adv, &lsb);
  g.adv = (int)lroundf(adv * sc);
  int x0, y0, x1, y1;
  stbtt_GetGlyphBitmapBox(&f.info, idx, sc, sc, &x0, &y0, &x1, &y1);
  g.w = x1 - x0;
  g.h = y1 - y0;
  g.xoff = x0;
  g.yoff = y0;
  if (g.w > 0 && g.h > 0) {
    g.a.resize((size_t)(g.w * g.h));
    stbtt_MakeGlyphBitmap(&f.info, g.a.data(), g.w, g.h, g.w, sc, sc, idx);
  }
  return g;
}

inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

}  // namespace

bool fontsLoaded() { std::lock_guard<std::mutex> l(g_mx); loadFonts(); return g_reg.ok; }
const char* fontProblem() { std::lock_guard<std::mutex> l(g_mx); loadFonts(); return g_problem.c_str(); }

void Canvas::fill(uint16_t c) { for (int i = 0; i < W * H; i++) px[i] = c; }
void Canvas::blend(int x, int y, uint16_t c, uint8_t a) {
  if (x < 0 || y < 0 || x >= W || y >= H || !a) return;
  uint16_t& d = px[y * W + x];
  if (a == 255) { d = c; return; }
  int r1 = (d >> 11) & 31, g1 = (d >> 5) & 63, b1 = d & 31;
  int r2 = (c >> 11) & 31, g2 = (c >> 5) & 63, b2 = c & 31;
  r1 += (r2 - r1) * a / 255;
  g1 += (g2 - g1) * a / 255;
  b1 += (b2 - b1) * a / 255;
  d = (uint16_t)((r1 << 11) | (g1 << 5) | b1);
}
void Canvas::rect(int x, int y, int w, int h, uint16_t c) {
  for (int j = y < 0 ? 0 : y; j < y + h && j < H; j++)
    for (int i = x < 0 ? 0 : x; i < x + w && i < W; i++) px[j * W + i] = c;
}
void Canvas::round(int x, int y, int w, int h, int r, uint16_t c) {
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
void Canvas::roundLine(int x, int y, int w, int h, int r, uint16_t c) {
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
void Canvas::disc(float cx, float cy, float r, uint16_t c) {
  for (int j = (int)(cy - r - 1); j <= (int)(cy + r + 1); j++)
    for (int i = (int)(cx - r - 1); i <= (int)(cx + r + 1); i++) {
      float d = sqrtf((i + 0.5f - cx) * (i + 0.5f - cx) + (j + 0.5f - cy) * (j + 0.5f - cy));
      float a = clamp01(r - d + 0.5f);
      if (a > 0) blend(i, j, c, (uint8_t)(a * 255));
    }
}
void Canvas::arc(float cx, float cy, float r, float t, float a0, float a1, uint16_t c) {
  for (int j = (int)(cy - r - 1); j <= (int)(cy + r + 1); j++)
    for (int i = (int)(cx - r - 1); i <= (int)(cx + r + 1); i++) {
      float dx = i + 0.5f - cx, dy = j + 0.5f - cy;
      float d = sqrtf(dx * dx + dy * dy);
      float cov = clamp01(r - d + 0.5f) * clamp01(d - (r - t) + 0.5f);
      if (cov <= 0) continue;
      float ang = atan2f(dx, -dy) * 180.0f / (float)M_PI;   // 0 = top, clockwise
      if (ang < 0) ang += 360;
      if (ang < a0 || ang > a1) continue;
      blend(i, j, c, (uint8_t)(cov * 255));
    }
}
int Canvas::measure(const char* s, float size, bool bold) {
  std::lock_guard<std::mutex> l(g_mx);
  loadFonts();
  int w = 0;
  while (s && *s) w += glyph(nextCp(s), size, bold).adv;
  return w;
}
int Canvas::text(int x, int y, const char* s, float size, uint16_t c, Align al, bool bold, int maxW) {
  if (!s) return 0;
  // too wide for maxW: cut at a whole character and end with an ellipsis
  std::string t = s;
  int w = measure(t.c_str(), size, bold);
  if (maxW > 0 && w > maxW) {
    while (!t.empty() && measure((t + "…").c_str(), size, bold) > maxW) {
      size_t k = t.size() - 1;
      while (k > 0 && ((unsigned char)t[k] & 0xC0) == 0x80) k--;
      t.resize(k);
    }
    t += "…";
    w = measure(t.c_str(), size, bold);
  }
  if (al == CENTER) x -= w / 2;
  else if (al == RIGHT) x -= w;
  std::lock_guard<std::mutex> l(g_mx);
  loadFonts();
  const char* p = t.c_str();
  int pen = x;
  while (*p) {
    const Glyph& g = glyph(nextCp(p), size, bold);
    for (int j = 0; j < g.h; j++)
      for (int i = 0; i < g.w; i++) {
        uint8_t a = g.a[(size_t)(j * g.w + i)];
        if (a) blend(pen + g.xoff + i, y + g.yoff + j, c, a);
      }
    pen += g.adv;
  }
  return w;
}

}  // namespace gfx
