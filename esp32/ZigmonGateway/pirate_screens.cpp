// ZIGMon ESP32 Gateway - (PROTOCOL.md 26) the screens ZIGMon lays out for a gateway's display (the Pi's Pirate Audio
// HAT, the M5Stack Core2): see pirate_screens.h.
#include "pirate_screens.h"
#if GW_WITH_PSCREENS

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace gw {
namespace pscr {
namespace {

const char* const KINDS[K_KINDS] = {"big", "gauge", "spark", "bar", "list", "grid", "text", "qr", "clock", "countdown",
                                    "ring", "state", "trend"};
const char* const STYLES[S_STYLES] = {"classic", "minimal", "fill", "neon", "split", "glass", "label", "dot", "light", "contrast"};
const char* const COLS[C_COLS] = {"text", "dim", "ok", "warn", "crit", "info"};

// UTF-8 text cut at a character, never in the middle of one
void copyText(char* out, size_t cap, const char* s) {
  size_t n = 0;
  if (s)
    while (s[n] && n + 1 < cap) n++;
  while (n > 0 && s && (s[n] & 0xC0) == 0x80 && n < strlen(s)) n--;   // back to a character's start
  if (s) memcpy(out, s, n);
  out[n] = 0;
}
bool validId(const char* s, size_t max) {
  size_t n = strlen(s);
  if (!n || n > max) return false;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == ':'))
      return false;
  }
  return true;
}
bool hhmm(const char* s, uint16_t* out) {
  int h, m;
  if (!s || sscanf(s, "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59 || strlen(s) != 5) return false;
  *out = (uint16_t)(h * 60 + m);
  return true;
}
bool num(JsonVariantConst v, float* out) {
  if (!v.is<float>() && !v.is<long>() && !v.is<double>()) return false;
  double d = v.as<double>();
  if (!isfinite(d)) return false;
  *out = (float)d;
  return true;
}
int colOf(const char* s) {
  for (int i = 0; i < C_COLS; i++)
    if (!strcmp(COLS[i], s)) return i;
  return -1;
}
bool parseItems(JsonArrayConst a, Widget& w, String& err) {
  if (a.size() > (size_t)MAX_ITEMS) { err = "items: at most 8"; return false; }
  w.nItems = 0;
  for (JsonObjectConst io : a) {
    Item& it = w.items[w.nItems++];
    copyText(it.label, sizeof it.label, io["label"] | "");
    copyText(it.value, sizeof it.value, io["value"] | "");
    int c = colOf(io["color"] | "text");
    if (c < 0) { err = "an item's color: text, dim, ok, warn, crit or info"; return false; }
    it.col = (uint8_t)c;
  }
  return true;
}
bool parseVals(JsonArrayConst a, Widget& w, String& err) {
  if (a.size() > (size_t)MAX_VALUES) { err = "values: at most 48"; return false; }
  w.nVals = 0;
  for (JsonVariantConst v : a) {
    float f;
    if (!num(v, &f)) { err = "values: numbers"; return false; }
    w.vals[w.nVals++] = f;
  }
  return true;
}
bool parseQr(JsonObjectConst wo, Widget& w, String& err) {
  long n = wo["modules"] | 0L;
  const char* hex = wo["bits"] | "";
  if (n < 21 || n > QR_MAX || (n - 17) % 4) { err = "qr: modules 21-57 (a QR version's size)"; return false; }
  size_t bytes = ((size_t)(n * n) + 7) / 8;
  if (strlen(hex) != bytes * 2) { err = "qr: bits, modules x modules bits in hex, rows first"; return false; }
  for (size_t i = 0; i < bytes; i++) {
    unsigned v;
    if (sscanf(hex + i * 2, "%2x", &v) != 1) { err = "qr: bits in hex"; return false; }
    w.qr[i] = (uint8_t)v;
  }
  w.qrN = (uint8_t)n;
  return true;
}
// a widget's data (also what POST values may change)
bool parseData(JsonObjectConst wo, Widget& w, String& err) {
  if (!wo["label"].isNull()) copyText(w.label, sizeof w.label, wo["label"] | "");
  if (!wo["value"].isNull()) {
    if (wo["value"].is<const char*>()) copyText(w.value, sizeof w.value, wo["value"] | "");
    else if (num(wo["value"], &w.num)) { w.haveNum = true; snprintf(w.value, sizeof w.value, "%g", w.num); }
    else { err = "value: text or a number"; return false; }
  }
  if (!wo["num"].isNull()) {
    if (!num(wo["num"], &w.num)) { err = "num: a number"; return false; }
    w.haveNum = true;
  }
  if (!wo["unit"].isNull()) copyText(w.unit, sizeof w.unit, wo["unit"] | "");
  if (!wo["color"].isNull()) {
    int c = colOf(wo["color"] | "");
    if (c < 0) { err = "color: text, dim, ok, warn, crit or info"; return false; }
    w.col = (uint8_t)c;
  }
  if (!wo["values"].isNull() && !parseVals(wo["values"].as<JsonArrayConst>(), w, err)) return false;
  if (!wo["items"].isNull() && !parseItems(wo["items"].as<JsonArrayConst>(), w, err)) return false;
  if (!wo["text"].isNull()) copyText(w.text, sizeof w.text, wo["text"] | "");
  if (!wo["until"].isNull()) {
    float f;
    if (!num(wo["until"], &f) || f < 0) { err = "until: a Unix time"; return false; }
    w.until = (uint32_t)f;
  }
  if (!wo["bits"].isNull() && !parseQr(wo, w, err)) return false;
  if (!wo["sub"].isNull()) copyText(w.sub, sizeof w.sub, wo["sub"] | "");
  if (!wo["style"].isNull()) w.style = (uint8_t)styleOf(wo["style"] | "");
  if (!wo["accent"].isNull()) {   // "#rrggbb"; anything else leaves the state's colour
    unsigned r, g, b;
    const char* a = wo["accent"] | "";
    if (strlen(a) == 7 && a[0] == '#' && sscanf(a + 1, "%2x%2x%2x", &r, &g, &b) == 3) {
      w.accent = rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
      w.haveAccent = true;
    } else {
      w.haveAccent = false;
    }
  }
  return true;
}
bool parseAct(JsonVariantConst v, Act& a, String& err) {
  memset(&a, 0, sizeof a);
  if (v.isNull()) return true;
  const char* run = v["run"] | "";
  if (!validId(run, 47)) { err = "x / y: {\"run\": a ZIGMon item id}"; return false; }
  copyText(a.run, sizeof a.run, run);
  copyText(a.label, sizeof a.label, v["label"] | "run");
  a.hold = v["hold"] | false;
  return true;
}

}  // namespace

const char* kindName(int k) { return k >= 0 && k < K_KINDS ? KINDS[k] : ""; }
int kindOf(const char* s) {
  for (int i = 0; i < K_KINDS; i++)
    if (!strcmp(KINDS[i], s)) return i;
  return -1;
}
const char* colName(int c) { return c >= 0 && c < C_COLS ? COLS[c] : "text"; }
const char* styleName(int st) { return st >= 0 && st < S_STYLES ? STYLES[st] : "classic"; }
int styleOf(const char* st) {
  for (int i = 0; i < S_STYLES; i++)
    if (!strcmp(STYLES[i], st)) return i;
  return S_CLASSIC;
}
uint16_t colRgb(int c) {
  switch (c) {
    case C_DIM: return pal::DIM;
    case C_OK: return pal::OK;
    case C_WARN: return pal::WARN;
    case C_CRIT: return pal::CRIT;
    case C_INFO: return pal::INFO;
    default: return pal::TEXT;
  }
}

bool parseLayout(JsonObjectConst in, Layout* out, String& err) {
  Layout& l = *out;
  memset(&l, 0, sizeof l);
  long rev = in["rev"] | -1L;
  if (rev < 0) { err = "rev: a number"; return false; }
  l.rev = (uint32_t)rev;
  JsonArrayConst scr = in["screens"].as<JsonArrayConst>();
  if (scr.isNull()) { err = "screens: a list"; return false; }
  if (scr.size() > (size_t)MAX_SCREENS) { err = "screens: at most 24"; return false; }
  for (JsonObjectConst so : scr) {
    Screen& s = l.screens[l.n];
    const char* id = so["id"] | "";
    if (!validId(id, 23)) { err = "a screen's id: [A-Za-z0-9:._-], 1-23"; return false; }
    for (int i = 0; i < l.n; i++)
      if (!strcmp(l.screens[i].id, id)) { err = String("screen ") + id + ": the id twice"; return false; }
    copyText(s.id, sizeof s.id, id);
    copyText(s.name, sizeof s.name, so["name"] | "");
    long rf = so["refresh_s"] | 30L;
    if (rf < 2 || rf > 3600) { err = "refresh_s: 2-3600"; return false; }
    s.refreshS = (uint16_t)rf;
    JsonObjectConst wh = so["when"].as<JsonObjectConst>();
    if (!wh.isNull()) {
      if (!wh["from"].isNull() || !wh["to"].isNull()) {
        if (!hhmm(wh["from"] | "", &s.fromMin) || !hhmm(wh["to"] | "", &s.toMin)) { err = "when: from / to as HH:MM"; return false; }
        s.haveTime = true;
      }
      if (!wh["widget"].isNull()) {
        const char* wid = wh["widget"] | "";
        if (!validId(wid, 23)) { err = "when.widget: a widget's id"; return false; }
        copyText(s.condWidget, sizeof s.condWidget, wid);
        if (!wh["above"].isNull()) { s.condOp = OP_ABOVE; if (!num(wh["above"], &s.condNum)) { err = "when.above: a number"; return false; } }
        else if (!wh["below"].isNull()) { s.condOp = OP_BELOW; if (!num(wh["below"], &s.condNum)) { err = "when.below: a number"; return false; } }
        else if (!wh["equals"].isNull()) { s.condOp = OP_EQUALS; if (!num(wh["equals"], &s.condNum)) { err = "when.equals: a number"; return false; } }
        else if (wh["alert"] | false) s.condOp = OP_ALERT;
        else { err = "when: above, below, equals or alert with a widget"; return false; }
      }
    }
    if (!parseAct(so["x"], s.x, err) || !parseAct(so["y"], s.y, err)) return false;
    JsonArrayConst ws = so["widgets"].as<JsonArrayConst>();
    if (ws.size() > (size_t)MAX_WIDGETS) { err = "a screen: at most 8 widgets"; return false; }
    for (JsonObjectConst wo : ws) {
      Widget& w = s.widgets[s.nWidgets];
      memset(&w, 0, sizeof w);
      w.tzMin = 0x7FFF;
      const char* wid = wo["id"] | "";
      if (!validId(wid, 23)) { err = "a widget's id: [A-Za-z0-9:._-], 1-23"; return false; }
      copyText(w.id, sizeof w.id, wid);
      int k = kindOf(wo["kind"] | "");
      if (k < 0) { err = String("widget ") + wid + ": kind big, gauge, spark, bar, list, grid, text, qr, clock, countdown, ring, state or trend"; return false; }
      w.kind = (uint8_t)k;
      JsonArrayConst at = wo["at"].as<JsonArrayConst>();
      long x = at.size() == 4 ? at[0].as<long>() : -1, y = at.size() == 4 ? at[1].as<long>() : -1;
      long ww = at.size() == 4 ? at[2].as<long>() : 0, hh = at.size() == 4 ? at[3].as<long>() : 0;
      if (x < 0 || y < 0 || ww < 1 || hh < 1 || x + ww > 6 || y + hh > 6) {
        err = String("widget ") + wid + ": at [x, y, w, h] inside the 6 x 6 grid";
        return false;
      }
      w.x = (uint8_t)x; w.y = (uint8_t)y; w.w = (uint8_t)ww; w.h = (uint8_t)hh;
      w.min = 0;
      w.max = 100;
      if (!wo["min"].isNull() && !num(wo["min"], &w.min)) { err = "min: a number"; return false; }
      if (!wo["max"].isNull() && !num(wo["max"], &w.max)) { err = "max: a number"; return false; }
      if (w.max <= w.min) { err = String("widget ") + wid + ": max above min"; return false; }
      if (!wo["tz_min"].isNull()) {
        long tz = wo["tz_min"] | 0L;
        if (tz < -720 || tz > 840) { err = "tz_min: -720 to 840"; return false; }
        w.tzMin = (int16_t)tz;
      }
      if (!parseData(wo, w, err)) { err = String("widget ") + wid + ": " + err; return false; }
      if (w.kind == K_QR && !w.qrN) { err = String("widget ") + wid + ": a qr needs modules and bits"; return false; }
      if (!wo["run"].isNull()) {   // (26.4) a touch display: a tap runs this item
        const char* run = wo["run"] | "";
        if (!validId(run, 47)) { err = String("widget ") + wid + ": run, a ZIGMon item id"; return false; }
        copyText(w.run, sizeof w.run, run);
        w.hold = wo["hold"] | false;
      }
      s.nWidgets++;
    }
    l.n++;
  }
  return true;
}

int applyValues(JsonObjectConst in, Layout* l) {
  int hit = 0;
  for (JsonObjectConst wo : in["widgets"].as<JsonArrayConst>()) {
    const char* id = wo["id"] | "";
    for (int s = 0; s < l->n; s++)
      for (int i = 0; i < l->screens[s].nWidgets; i++) {
        Widget& w = l->screens[s].widgets[i];
        if (strcmp(w.id, id)) continue;
        Widget copy = w;   // a bad value leaves the widget as it was
        String err;
        if (parseData(wo, copy, err)) { w = copy; hit++; }
      }
  }
  return hit;
}

bool visible(const Screen& s, int minute) {
  if (s.haveTime && s.fromMin != s.toMin) {
    bool in = s.fromMin < s.toMin ? (minute >= s.fromMin && minute < s.toMin) : (minute >= s.fromMin || minute < s.toMin);
    if (!in) return false;
  }
  if (s.condOp != OP_NONE) {
    const Widget* w = nullptr;
    for (int i = 0; i < s.nWidgets; i++)
      if (!strcmp(s.widgets[i].id, s.condWidget)) w = &s.widgets[i];
    if (!w) return false;
    switch (s.condOp) {
      case OP_ABOVE: return w->haveNum && w->num > s.condNum;
      case OP_BELOW: return w->haveNum && w->num < s.condNum;
      case OP_EQUALS: return w->haveNum && fabsf(w->num - s.condNum) < 1e-6f;
      case OP_ALERT: {
        if (w->col == C_CRIT || w->col == C_WARN) return true;
        for (int i = 0; i < w->nItems; i++)
          if (w->items[i].col == C_CRIT || w->items[i].col == C_WARN) return true;
        return false;
      }
    }
  }
  return true;
}

int visibleList(const Layout& l, int minute, uint8_t out[MAX_SCREENS]) {
  int n = 0;
  for (int i = 0; i < l.n; i++)
    if (visible(l.screens[i], minute)) out[n++] = (uint8_t)i;
  return n;
}

void summary(const Layout& l, JsonArray out) {
  for (int i = 0; i < l.n; i++) {
    JsonObject o = out.add<JsonObject>();
    o["id"] = l.screens[i].id;
    o["name"] = l.screens[i].name;
    o["widgets"] = l.screens[i].nWidgets;
  }
}

// ---- drawing ------------------------------------------------------------------------------------------------------
namespace {
// (touch) the top row: the arrows at the edges, the X / Y chips inside them
constexpr int16_t ARROW_W = 26, CHIP_X0 = 30, CHIP_W = 74;

// the largest size from `big` down at which s fits w
float fit(Surface& cv, const char* s, float big, int w, bool bold) {
  float sz = big;
  while (sz > 9 && cv.measure(s, sz, bold) > w) sz -= 1;
  return sz;
}

void wrap(Surface& cv, int x, int y, int w, int h, const char* s, float sz, uint16_t c) {
  char line[200], word[64];
  line[0] = 0;
  int yy = y + (int)sz;
  const char* p = s;
  while (*p && yy <= y + h) {
    int n = 0;
    while (*p == ' ') p++;
    while (p[n] && p[n] != ' ' && p[n] != '\n' && n < 63) n++;
    memcpy(word, p, n);
    word[n] = 0;
    char trial[272];   // a line, a space and a word: never cut
    snprintf(trial, sizeof trial, "%s%s%s", line, line[0] ? " " : "", word);
    if (line[0] && cv.measure(trial, sz) > w) {
      cv.text(x, yy, line, sz, c);
      yy += (int)(sz * 1.25f);
      snprintf(line, sizeof line, "%s", word);
    } else {   // (the text is at most 119 bytes: never cut here)
      size_t tl = strnlen(trial, sizeof line - 1);
      memcpy(line, trial, tl);
      line[tl] = 0;
    }
    p += n;
    if (*p == '\n') {
      cv.text(x, yy, line, sz, c);
      yy += (int)(sz * 1.25f);
      line[0] = 0;
      p++;
    }
  }
  if (line[0] && yy <= y + h) cv.text(x, yy, line, sz, c);
}

// (1.15.2) a widget's look: its card and the colours the kinds below draw with
struct Pal {
  uint16_t fg, dim, track, tile, val, acc;
};
uint16_t mix(uint16_t a, uint16_t b, int t) {   // t 0..255 of b over a
  int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31, br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
  return (uint16_t)(((ar + (br - ar) * t / 255) << 11) | ((ag + (bg - ag) * t / 255) << 5) | (ab + (bb - ab) * t / 255));
}
const uint16_t PAPER = rgb(0xE9, 0xED, 0xF2), INK = rgb(0x14, 0x18, 0x1F), INK_DIM = rgb(0x5B, 0x63, 0x70),
               PAPER_LINE = rgb(0xC9, 0xD0, 0xDA), NEAR_BLACK = rgb(0x05, 0x07, 0x0A);

Pal card(Surface& cv, const Widget& w, int x, int y, int ww, int hh) {
  uint16_t st = colRgb(w.col), acc = w.haveAccent ? w.accent : (w.col == C_TEXT ? pal::INFO : st);
  bool lit = w.col != C_DIM;
  Pal p = {pal::TEXT, pal::DIM, pal::LINE, pal::PANEL2, st, w.haveAccent ? w.accent : st};
  switch (w.style) {
    case S_MINIMAL:
      break;
    case S_FILL:
      cv.round(x, y, ww, hh, 8, lit ? mix(pal::PANEL, acc, 200) : pal::PANEL2);
      p.fg = pal::WHITE; p.dim = mix(pal::WHITE, acc, 60); p.val = pal::WHITE; p.acc = pal::WHITE;
      p.track = mix(acc, pal::BG, 110); p.tile = mix(acc, pal::BG, 70);
      break;
    case S_NEON: {
      uint16_t edge = lit ? acc : mix(NEAR_BLACK, acc, 90);
      cv.round(x, y, ww, hh, 9, mix(NEAR_BLACK, edge, 40));        // the glow
      cv.round(x + 2, y + 2, ww - 4, hh - 4, 7, NEAR_BLACK);
      cv.roundLine(x + 1, y + 1, ww - 2, hh - 2, 8, edge);
      p.val = edge; p.acc = edge; p.track = mix(NEAR_BLACK, edge, 55); p.tile = mix(NEAR_BLACK, edge, 30);
      break;
    }
    case S_SPLIT: {
      int band = hh / 3 < 16 ? (hh < 20 ? hh / 2 : 16) : hh / 3;
      if (band > 22) band = 22;
      cv.round(x, y, ww, hh, 8, pal::PANEL);
      cv.round(x, y, ww, band + 8, 8, lit ? mix(pal::PANEL, acc, 190) : pal::LINE);
      cv.rect(x, y + band, ww, 8, pal::PANEL);
      p.dim = pal::WHITE;   // the label sits in the band
      break;
    }
    case S_GLASS: {
      cv.round(x, y, ww, hh, 8, mix(pal::PANEL2, acc, lit ? 40 : 10));
      for (int yy = y + 2; yy < y + hh * 2 / 5; yy++)
        for (int xx = x + 3; xx < x + ww - 3; xx++) cv.blend(xx, yy, pal::WHITE, 14);
      cv.roundLine(x, y, ww, hh, 8, mix(pal::LINE2, pal::WHITE, 70));
      break;
    }
    case S_LIGHT:
      cv.round(x, y, ww, hh, 8, PAPER);
      p.fg = INK; p.dim = INK_DIM; p.track = PAPER_LINE; p.tile = mix(PAPER, INK, 20);
      if (w.col == C_TEXT || w.col == C_DIM) p.val = INK;
      break;
    case S_CONTRAST:
      cv.round(x, y, ww, hh, 6, pal::WHITE);
      cv.round(x + 2, y + 2, ww - 4, hh - 4, 5, 0);
      p.fg = pal::WHITE; p.dim = pal::WHITE; p.val = pal::WHITE; p.acc = pal::WHITE; p.track = rgb(0x40, 0x40, 0x40);
      p.tile = rgb(0x20, 0x20, 0x20);
      break;
    case S_DOT:
      cv.round(x, y, ww, hh, 8, pal::PANEL);
      cv.disc(x + ww - 9, y + 9, 3.5f, lit ? acc : pal::LINE2);
      break;
    case S_LABEL:
    default:
      cv.round(x, y, ww, hh, 8, pal::PANEL);
      break;
  }
  return p;
}

// a line through the values, in (x, y, w, h)
void sparkLine(Surface& cv, const Widget& w, int x, int y, int ww, int hh, uint16_t c) {
  if (w.nVals < 2 || hh < 3) return;
  float lo = w.vals[0], hi = w.vals[0];
  for (int i = 1; i < w.nVals; i++) { if (w.vals[i] < lo) lo = w.vals[i]; if (w.vals[i] > hi) hi = w.vals[i]; }
  if (hi - lo < 1e-6f) { hi += 1; lo -= 1; }
  float px0 = 0, py0 = 0;
  for (int i = 0; i < w.nVals; i++) {
    float px = x + ww * (float)i / (w.nVals - 1);
    float py = y + hh * (1 - (w.vals[i] - lo) / (hi - lo));
    if (i) {
      float d = hypotf(px - px0, py - py0);
      for (float s = 0; s <= d; s += 0.6f) cv.disc(px0 + (px - px0) * s / d, py0 + (py - py0) * s / d, 1.1f, c);
    }
    px0 = px;
    py0 = py;
  }
  cv.disc(px0, py0, 2.5f, c);
}
// -1 down, 0 flat, 1 up: the last value against the first (1 % of the span counts)
int trendOf(const Widget& w) {
  if (w.nVals < 2) return 0;
  float a = w.vals[0], b = w.vals[w.nVals - 1], span = fabsf(a) > fabsf(b) ? fabsf(a) : fabsf(b);
  if (span < 1e-6f) span = 1;
  if (b - a > span * 0.01f) return 1;
  if (a - b > span * 0.01f) return -1;
  return 0;
}
// a filled triangle pointing up (dir 1) or down (-1), a dash when flat; sz its height, centred on (cx, cy)
void arrow(Surface& cv, float cx, float cy, float sz, int dir, uint16_t c) {
  if (!dir) { cv.rect((int)(cx - sz / 2), (int)cy - 1, (int)sz, 3, c); return; }
  for (int r = 0; r < (int)sz; r++) {
    float half = (dir > 0 ? r : (sz - 1 - r)) * 0.6f;
    cv.rect((int)(cx - half), (int)(cy - sz / 2) + r, (int)(half * 2) + 1, 1, c);
  }
}

void drawWidgetAt(Surface& cv, const Widget& w, int x, int y, int ww, int hh, uint32_t nowUnix, int localMinute,
                  int localSecond) {
  Pal p = card(cv, w, x, y, ww, hh);
  uint16_t c = p.val;
  bool bigLabel = w.style == S_LABEL;
  char t[64];
  switch (w.kind) {
    case K_BIG: {
      int top = w.label[0] ? (bigLabel ? 20 : 14) : 0, bot = w.sub[0] && hh >= 44 ? 12 : 0;
      if (w.label[0]) cv.text(x + 6, y + (bigLabel ? 17 : 13), w.label, bigLabel ? 14.5f : 10.5f, bigLabel ? p.fg : p.dim, AL_LEFT, bigLabel, ww - 12);
      snprintf(t, sizeof t, "%s%s%s", w.value, w.unit[0] ? " " : "", w.unit);
      float sz = fit(cv, t, (float)(hh - top - bot) * 0.62f, ww - 10, true);
      cv.text(x + ww / 2, y + top + (hh - top - bot) / 2 + (int)(sz * 0.36f), t, sz, c, AL_CENTER, true);
      if (bot) cv.text(x + ww / 2, y + hh - 4, w.sub, 9.5f, p.dim, AL_CENTER, false, ww - 8);
      break;
    }
    case K_GAUGE: {
      float r = (ww < hh - 12 ? ww : hh - 12) / 2.0f - 4, cx = x + ww / 2.0f, cy = y + 4 + r + 2;
      float th = r > 30 ? 7 : 5, f = w.haveNum ? (w.num - w.min) / (w.max - w.min) : 0;
      if (f < 0) f = 0;
      if (f > 1) f = 1;
      uint16_t fc = w.haveAccent || w.style ? p.acc : c;
      cv.arc(cx, cy, r, th, 225, 360, p.track);
      cv.arc(cx, cy, r, th, 0, 135, p.track);
      float end = 225 + 270 * f;
      if (f > 0) {
        if (end <= 360) cv.arc(cx, cy, r, th, 225, end, fc);
        else { cv.arc(cx, cy, r, th, 225, 360, fc); cv.arc(cx, cy, r, th, 0, end - 360, fc); }
      }
      snprintf(t, sizeof t, "%s%s", w.value, w.unit);
      float sz = fit(cv, t, r * 0.6f, (int)(r * 1.5f), true);
      cv.text((int)cx, (int)(cy + sz * 0.36f), t, sz, p.fg, AL_CENTER, true);
      if (w.label[0]) cv.text(x + ww / 2, y + hh - 4, w.label, 10, p.dim, AL_CENTER, false, ww - 6);
      break;
    }
    case K_RING: {
      int lab = w.label[0] && hh >= 52 ? 13 : 0;
      float r = (ww < hh - lab ? ww : hh - lab) / 2.0f - 4, cx = x + ww / 2.0f, cy = y + 3 + r + 1;
      float th = r > 30 ? 7 : (r > 18 ? 5 : 3.5f), f = w.haveNum ? (w.num - w.min) / (w.max - w.min) : (w.col == C_OK ? 1.0f : 0.0f);
      if (f < 0) f = 0;
      if (f > 1) f = 1;
      cv.arc(cx, cy, r, th, 0, 360, p.track);
      if (f > 0) cv.arc(cx, cy, r, th, 0, 360 * f, p.acc);
      snprintf(t, sizeof t, "%s%s", w.value, w.unit);
      float sz = fit(cv, t, r * 0.62f, (int)(r * 1.45f), true);
      cv.text((int)cx, (int)(cy + sz * 0.36f - (w.sub[0] && r > 26 ? 5 : 0)), t, sz, p.fg, AL_CENTER, true);
      if (w.sub[0] && r > 26) cv.text((int)cx, (int)(cy + sz * 0.36f + 9), w.sub, 9, p.dim, AL_CENTER, false, (int)(r * 1.4f));
      if (lab) cv.text(x + ww / 2, y + hh - 3, w.label, 10, p.dim, AL_CENTER, false, ww - 6);
      break;
    }
    case K_STATE: {
      uint16_t lamp = w.col == C_DIM ? p.track : (w.haveAccent ? w.accent : colRgb(w.col == C_TEXT ? (int)C_INFO : (int)w.col));
      if (w.style == S_CONTRAST || w.style == S_FILL) lamp = w.col == C_DIM ? p.track : pal::WHITE;
      const char* name = w.label[0] ? w.label : w.value;
      if (hh >= 56 && ww >= 56) {   // tall: the lamp on top, the name and its state under it
        float r = (hh - 34) / 2.0f;
        if (r > ww / 4.0f) r = ww / 4.0f;
        if (r > 17) r = 17;
        float cx = x + ww / 2.0f, cy = y + (hh - 34) / 2.0f + 4;
        if (w.col != C_DIM) cv.disc(cx, cy, r + 4, mix(p.tile, lamp, 70));
        cv.disc(cx, cy, r, lamp);
        cv.text(x + ww / 2, y + hh - 18, name, 12, p.fg, AL_CENTER, true, ww - 8);
        cv.text(x + ww / 2, y + hh - 5, w.label[0] ? w.value : w.sub, 10, w.col == C_DIM ? p.dim : (w.style == S_LIGHT ? p.fg : lamp),
                AL_CENTER, false, ww - 8);
      } else {   // a row: the lamp, the name, its state at the right
        float r = hh / 4.0f > 9 ? 9 : hh / 4.0f;
        float cx = x + 8 + r, cy = y + hh / 2.0f;
        if (w.col != C_DIM) cv.disc(cx, cy, r + 3, mix(p.tile, lamp, 70));
        cv.disc(cx, cy, r, lamp);
        int tx = (int)(cx + r + 7);
        float sz = hh >= 26 ? 12 : 10.5f;
        int vw = w.label[0] && w.value[0] ? cv.measure(w.value, sz) + 8 : 0;
        if (vw > ww / 2) vw = ww / 2;
        cv.text(tx, y + hh / 2 + (int)(sz * 0.36f), name, sz, p.fg, AL_LEFT, true, x + ww - 6 - vw - tx);
        if (vw) cv.text(x + ww - 6, y + hh / 2 + (int)(sz * 0.36f), w.value, sz, w.col == C_DIM ? p.dim : (w.style == S_LIGHT ? p.fg : lamp),
                        AL_RIGHT, false, vw);
      }
      break;
    }
    case K_TREND: {
      int dir = trendOf(w);
      if (w.label[0]) cv.text(x + 6, y + 12, w.label, 10.5f, p.dim, AL_LEFT, false, ww - 12);
      int top = w.label[0] ? 14 : 2;
      snprintf(t, sizeof t, "%s%s%s", w.value, w.unit[0] ? " " : "", w.unit);
      int lineH = hh >= 60 ? (hh - top) / 3 : 0, subH = w.sub[0] && hh - top - lineH >= 34 ? 12 : 0;
      int vh = hh - top - lineH - subH;
      float sz = fit(cv, t, vh * 0.7f, ww - 26, true);
      int base = y + top + vh / 2 + (int)(sz * 0.36f);
      int tw = cv.text(x + 6, base, t, sz, c, AL_LEFT, true, ww - 26);
      uint16_t ac = dir > 0 ? pal::WARN : (dir < 0 ? pal::INFO : p.dim);
      if (w.style == S_CONTRAST || w.style == S_FILL) ac = p.fg;
      arrow(cv, x + 6 + tw + 9, base - sz * 0.36f, sz * 0.45f > 12 ? 12 : sz * 0.45f, dir, ac);
      if (subH) cv.text(x + 6, y + top + vh + 9, w.sub, 9.5f, p.dim, AL_LEFT, false, ww - 12);
      if (lineH) sparkLine(cv, w, x + 6, y + hh - lineH, ww - 12, lineH - 6, p.acc);
      break;
    }
    case K_SPARK: {
      int top = 15, bot = 4;
      cv.text(x + 6, y + 12, w.label, 10.5f, p.dim, AL_LEFT, false, ww / 2);
      if (w.value[0]) {
        snprintf(t, sizeof t, "%s%s", w.value, w.unit);
        cv.text(x + ww - 6, y + 12, t, 11, c, AL_RIGHT, true);
      }
      sparkLine(cv, w, x + 5, y + top, ww - 10, hh - top - bot, w.haveAccent || w.style ? p.acc : c);
      break;
    }
    case K_BAR: {
      float f = w.haveNum ? (w.num - w.min) / (w.max - w.min) : 0;
      if (f < 0) f = 0;
      if (f > 1) f = 1;
      cv.text(x + 6, y + 13, w.label, 10.5f, p.dim, AL_LEFT, false, ww - 60);
      snprintf(t, sizeof t, "%s%s", w.value, w.unit);
      cv.text(x + ww - 6, y + 13, t, 11, p.fg, AL_RIGHT, true);
      int bh = hh - 22 > 12 ? 12 : (hh - 22 < 4 ? 4 : hh - 22);
      cv.round(x + 6, y + hh - bh - 5, ww - 12, bh, bh / 2, p.track);
      int fw = (int)((ww - 12) * f);
      if (fw > 0) cv.round(x + 6, y + hh - bh - 5, fw < bh ? bh : fw, bh, bh / 2, w.haveAccent || w.style ? p.acc : c);
      break;
    }
    case K_LIST: {
      int rows = w.nItems, top = 0;
      if (w.label[0]) { cv.text(x + 6, y + 12, w.label, 10.5f, p.dim, AL_LEFT, false, ww - 12); top = 14; }
      int rh = rows ? (hh - top - 2) / rows : 0;
      if (rh > 24) rh = 24;
      for (int i = 0; i < rows && rh >= 10; i++) {
        const Item& it = w.items[i];
        int ry = y + top + 2 + i * rh;
        float sz = rh >= 18 ? 12 : rh - 5.0f;
        cv.disc(x + 9, ry + rh / 2.0f, 3.5f, colRgb(it.col));
        cv.text(x + 18, ry + rh / 2 + (int)(sz * 0.36f), it.label, sz, p.fg, AL_LEFT, false, it.value[0] ? ww - 80 : ww - 24);
        if (it.value[0]) cv.text(x + ww - 6, ry + rh / 2 + (int)(sz * 0.36f), it.value, sz, it.col == C_TEXT ? p.dim : colRgb(it.col), AL_RIGHT);
      }
      break;
    }
    case K_GRID: {
      int n = w.nItems, cols = n <= 1 ? 1 : n <= 4 ? 2 : n <= 6 ? 3 : 4, rows = (n + cols - 1) / cols;
      if (!n) break;
      int cw = (ww - 4) / cols, ch = (hh - 4) / rows;
      for (int i = 0; i < n; i++) {
        const Item& it = w.items[i];
        int cx = x + 2 + (i % cols) * cw, cy = y + 2 + (i / cols) * ch;
        uint16_t ic = colRgb(it.col);
        cv.round(cx + 1, cy + 1, cw - 2, ch - 2, 6, p.tile);
        cv.round(cx + 1, cy + 1, 4, ch - 2, 2, ic);
        float vs = fit(cv, it.value, ch * 0.42f, cw - 10, true);
        if (it.value[0]) cv.text(cx + cw / 2 + 2, cy + ch / 2 + (int)(vs * 0.2f), it.value, vs, p.fg, AL_CENTER, true);
        cv.text(cx + cw / 2 + 2, cy + ch - 4, it.label, ch > 40 ? 10 : 8.5f, p.dim, AL_CENTER, false, cw - 8);
      }
      break;
    }
    case K_TEXT: {
      float sz = w.h >= 2 ? 13 : 11.5f;
      uint16_t tc = w.col == C_TEXT ? p.fg : c;
      if (w.label[0]) {
        cv.text(x + 6, y + 13, w.label, 10.5f, p.dim, AL_LEFT, false, ww - 12);
        wrap(cv, x + 6, y + 16, ww - 12, hh - 18, w.text, sz, tc);
      } else {
        wrap(cv, x + 6, y + 2, ww - 12, hh - 4, w.text, sz, tc);
      }
      break;
    }
    case K_QR: {
      if (!w.qrN) break;
      int quiet = 2, n = w.qrN + quiet * 2;
      int side = ww < hh ? ww - 4 : hh - 4, mod = side / n;
      if (mod < 1) mod = 1;
      int sx = x + (ww - mod * n) / 2, sy = y + (hh - mod * n) / 2;
      cv.rect(sx, sy, mod * n, mod * n, pal::WHITE);
      for (int r = 0; r < w.qrN; r++)
        for (int k = 0; k < w.qrN; k++) {
          int bit = r * w.qrN + k;
          if (w.qr[bit >> 3] & (0x80 >> (bit & 7))) cv.rect(sx + (k + quiet) * mod, sy + (r + quiet) * mod, mod, mod, 0);
        }
      break;
    }
    case K_CLOCK: {
      int m = localMinute;
      if (w.tzMin != 0x7FFF) {
        uint32_t u = nowUnix + (int32_t)w.tzMin * 60;
        m = (int)((u / 60) % 1440);
      }
      snprintf(t, sizeof t, "%02d:%02d", m / 60, m % 60);
      int top = w.label[0] ? 14 : 0;
      if (w.label[0]) cv.text(x + ww / 2, y + 13, w.label, 10.5f, p.dim, AL_CENTER, false, ww - 8);
      float sz = fit(cv, t, (hh - top) * 0.6f, ww - 10, true);
      cv.text(x + ww / 2, y + top + (hh - top) / 2 + (int)(sz * 0.36f), t, sz, w.col == C_TEXT ? p.fg : c, AL_CENTER, true);
      (void)localSecond;
      break;
    }
    case K_COUNTDOWN: {
      long left = (long)w.until - (long)nowUnix;
      if (left < 0) left = 0;
      long d = left / 86400, h = left / 3600 % 24, mi = left / 60 % 60, s = left % 60;
      if (d) snprintf(t, sizeof t, "%ldd %02ld:%02ld", d, h, mi);
      else snprintf(t, sizeof t, "%02ld:%02ld:%02ld", h, mi, s);
      int top = w.label[0] ? 14 : 0;
      if (w.label[0]) cv.text(x + ww / 2, y + 13, w.label, 10.5f, p.dim, AL_CENTER, false, ww - 8);
      float sz = fit(cv, t, (hh - top) * 0.55f, ww - 10, true);
      cv.text(x + ww / 2, y + top + (hh - top) / 2 + (int)(sz * 0.36f), t, sz, left ? c : pal::OK, AL_CENTER, true);
      break;
    }
  }
}

void drawWidget(Surface& cv, const Geo& g, const Widget& w, uint32_t nowUnix, int localMinute, int localSecond) {
  Box b = widgetBox(g, w);
  drawWidgetAt(cv, w, b.x, b.y, b.w, b.h, nowUnix, localMinute, localSecond);
}

// (touch) the top row: an arrow at each edge, X's and Y's chips beside the name
void arrowHead(Surface& cv, const Box& b, int dir, uint16_t c) {   // a chevron, its tip towards dir (-1 left, 1 right)
  float cx = b.x + b.w / 2.0f, cy = b.y + b.h / 2.0f, tip = cx + 3.0f * dir, end = cx - 3.0f * dir;
  for (int i = 0; i <= 10; i++) {
    float t = i / 10.0f, x = tip + (end - tip) * t;
    cv.disc(x, cy - 6.0f * t, 1.2f, c);
    cv.disc(x, cy + 6.0f * t, 1.2f, c);
  }
}
void chip(Surface& cv, const Box& b, const Act& a, char letter) {
  char t[24];
  snprintf(t, sizeof t, "%c  %s", letter, a.label[0] ? a.label : "run");
  cv.round(b.x, b.y, b.w, b.h, b.h / 2, pal::PANEL2);
  cv.roundLine(b.x, b.y, b.w, b.h, b.h / 2, a.hold ? pal::WARN : pal::LINE2);
  cv.text(b.x + b.w / 2, b.y + b.h / 2 + 4, t, 11, pal::TEXT, AL_CENTER, true, b.w - 10);
}
}  // namespace

// ---- where things are (26.3) ----------------------------------------------------------------------------------------
Geo geoFor(int w, int h) {
  Geo g;
  g.w = (int16_t)w;
  g.h = (int16_t)h;
  if (w == 240 && h == 240) {   // the Pi's Pirate Audio HAT: the grid as it always was
    g.gx = 6; g.gy = 30; g.cw = 38; g.ch = 32;
    g.titleX = 120; g.titleY = 22; g.titleMaxW = 150; g.emptyY = 126;
    g.touch = false;
    return g;
  }
  // the Core2 (320 x 240), and any other: 6 columns over the width, the rows under a 28 px top row, 8 px left at the
  // bottom (the screen's page dots)
  g.cw = (int16_t)((w - 8) / 6);
  g.gx = (int16_t)((w - g.cw * 6) / 2);
  g.gy = 28;
  g.ch = (int16_t)((h - 28 - 14) / 6);
  g.titleX = (int16_t)(w / 2);
  g.titleY = 20;
  g.titleMaxW = (int16_t)(w - 2 * (CHIP_X0 + CHIP_W + 6));
  g.emptyY = (int16_t)(h / 2 + 6);
  g.touch = true;
  return g;
}
Box widgetBox(const Geo& g, const Widget& w) {
  return Box{(int16_t)(g.gx + w.x * g.cw + 2), (int16_t)(g.gy + w.y * g.ch + 2), (int16_t)(w.w * g.cw - 4), (int16_t)(w.h * g.ch - 4)};
}
Box hitBox(const Geo& g, const Screen& s, int hit) {
  if (!g.touch) return Box{0, 0, 0, 0};
  if (hit >= 0 && hit < s.nWidgets) return widgetBox(g, s.widgets[hit]);
  switch (hit) {
    case HIT_PREV: return Box{0, 0, ARROW_W, 26};
    case HIT_NEXT: return Box{(int16_t)(g.w - ARROW_W), 0, ARROW_W, 26};
    case HIT_X: return s.x.run[0] ? Box{CHIP_X0, 3, CHIP_W, 20} : Box{0, 0, 0, 0};
    case HIT_Y: return s.y.run[0] ? Box{(int16_t)(g.w - CHIP_X0 - CHIP_W), 3, CHIP_W, 20} : Box{0, 0, 0, 0};
  }
  return Box{0, 0, 0, 0};
}
int hitAt(const Geo& g, const Screen& s, int x, int y) {
  if (!g.touch) return HIT_NONE;
  const int top[] = {HIT_X, HIT_Y, HIT_PREV, HIT_NEXT};
  for (int h : top) {
    Box b = hitBox(g, s, h);
    // the top row's targets a little larger than drawn (a fingertip)
    if (b.w && x >= b.x - 3 && x < b.x + b.w + 3 && y >= 0 && y < b.y + b.h + 4) return h;
  }
  for (int i = s.nWidgets - 1; i >= 0; i--)
    if (s.widgets[i].run[0] && inBox(widgetBox(g, s.widgets[i]), x, y)) return i;
  return HIT_NONE;
}
bool hitRun(const Screen& s, int hit, const char** run, bool* hold) {
  const char* r = nullptr;
  bool h = false;
  if (hit >= 0 && hit < s.nWidgets) { r = s.widgets[hit].run; h = s.widgets[hit].hold; }
  else if (hit == HIT_X) { r = s.x.run; h = s.x.hold; }
  else if (hit == HIT_Y) { r = s.y.run; h = s.y.hold; }
  if (!r || !r[0]) return false;
  if (run) *run = r;
  if (hold) *hold = h;
  return true;
}

void drawPress(Surface& cv, const Screen& s, int hit, int holdPct) {
  Geo g = geoFor(cv.width(), cv.height());
  Box b = hitBox(g, s, hit);
  if (!b.w) return;
  int r = hit >= 0 ? 8 : b.h / 2;
  cv.roundLine(b.x - 1, b.y - 1, b.w + 2, b.h + 2, r + 1, pal::INFO);
  cv.roundLine(b.x, b.y, b.w, b.h, r, pal::INFO);
  if (holdPct > 0) {
    if (holdPct > 100) holdPct = 100;
    if (hit >= 0) {   // a ring round the widget's middle
      float rr = (b.w < b.h ? b.w : b.h) / 2.0f - 4;
      if (rr > 22) rr = 22;
      cv.arc(b.x + b.w / 2.0f, b.y + b.h / 2.0f, rr, 4, 0, 360 * holdPct / 100.0f, pal::WARN);
    } else {          // a chip: a line under it
      cv.rect(b.x + b.h / 2, b.y + b.h - 3, (b.w - b.h) * holdPct / 100, 3, pal::WARN);
    }
  }
}

// (1.15.4) a deck tile in one of the looks: drawn as the screens' "Lamp + state" widget (the lamp lit in the state's
// colour or the accent, the name and its value), in (x, y, w, h)
void drawLook(Surface& cv, int x, int y, int w, int h, const char* label, const char* value, int col, int style,
              bool haveAccent, uint16_t accent) {
  static Widget wd;   // the drawing task only; large (the values and the QR buffer)
  memset(&wd, 0, sizeof wd);
  wd.kind = K_STATE;
  wd.col = (uint8_t)(col >= 0 && col < C_COLS ? col : C_DIM);
  wd.style = (uint8_t)(style >= 0 && style < S_STYLES ? style : S_CLASSIC);
  wd.haveAccent = haveAccent;
  wd.accent = accent;
  copyText(wd.label, sizeof wd.label, label);
  copyText(wd.value, sizeof wd.value, value);
  if (wd.style == S_LABEL || wd.style == S_DOT) {
    // the name is the tile ("label": large, its value under it; "dot": the state as a dot in the corner, the name and
    // value centred) - the lamp widget would draw these two as classic
    uint16_t lamp = wd.col == C_DIM ? pal::LINE2 : (haveAccent && wd.col != C_CRIT ? accent : colRgb(wd.col));
    cv.round(x, y, w, h, 8, pal::PANEL);
    if (wd.style == S_LABEL) {
      cv.rect(x + 6, y + 5, w - 12, 3, lamp);
      float sz = fit(cv, wd.label, h >= 60 ? 19.0f : 15.0f, w - 10, true);
      cv.text(x + w / 2, y + h / 2 + (wd.value[0] ? 0 : (int)(sz * 0.36f)), wd.label, sz, pal::TEXT, AL_CENTER, true, w - 10);
      if (wd.value[0]) cv.text(x + w / 2, y + h / 2 + (int)sz + 2, wd.value, 11, wd.col == C_DIM ? pal::DIM : lamp, AL_CENTER, false, w - 10);
    } else {
      cv.disc(x + w - 10, y + 10, 5, lamp);
      cv.text(x + w / 2, y + h / 2 + 3, wd.label, h >= 60 ? 13.5f : 12, pal::TEXT, AL_CENTER, true, w - 22);
      if (wd.value[0]) cv.text(x + w / 2, y + h / 2 + 19, wd.value, 11, pal::DIM, AL_CENTER, false, w - 12);
    }
    return;
  }
  drawWidgetAt(cv, wd, x, y, w, h, 0, 0, 0);
}

void draw(Surface& cv, const Screen& s, uint32_t nowUnix, int localMinute, int localSecond) {
  Geo g = geoFor(cv.width(), cv.height());
  cv.text(g.titleX, g.titleY, s.name, 14, pal::TEXT, AL_CENTER, true, g.titleMaxW);
  for (int i = 0; i < s.nWidgets; i++) drawWidget(cv, g, s.widgets[i], nowUnix, localMinute, localSecond);
  if (!s.nWidgets) cv.text(g.titleX, g.emptyY, "Nothing on this screen yet", 13, pal::DIM, AL_CENTER);
  if (g.touch) {   // the top row: the arrows, X and Y
    arrowHead(cv, hitBox(g, s, HIT_PREV), -1, pal::DIM);
    arrowHead(cv, hitBox(g, s, HIT_NEXT), 1, pal::DIM);
    if (s.x.run[0]) chip(cv, hitBox(g, s, HIT_X), s.x, 'X');
    if (s.y.run[0]) chip(cv, hitBox(g, s, HIT_Y), s.y, 'Y');
  }
}

}  // namespace pscr
}  // namespace gw

#endif  // GW_WITH_PSCREENS
