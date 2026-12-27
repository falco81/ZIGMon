// ZIGMon ESP32 Gateway - (Pi, PROTOCOL.md 26) the screens ZIGMon lays out for the Pirate Audio HAT: see pirate_screens.h.
#include "pirate_screens.h"
#if GW_IS_LINUX

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace gw {
namespace pscr {
namespace {

const char* const KINDS[K_KINDS] = {"big", "gauge", "spark", "bar", "list", "grid", "text", "qr", "clock", "countdown"};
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
uint16_t colRgb(int c) {
  switch (c) {
    case C_DIM: return gfx::DIM;
    case C_OK: return gfx::OK;
    case C_WARN: return gfx::WARN;
    case C_CRIT: return gfx::CRIT;
    case C_INFO: return gfx::INFO;
    default: return gfx::TEXT;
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
      if (k < 0) { err = String("widget ") + wid + ": kind big, gauge, spark, bar, list, grid, text, qr, clock or countdown"; return false; }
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
const int GX = 6, GY = 30, CW = 38, CH = 32;   // the grid: 6 columns of 38 px from x 6, 6 rows of 32 px from y 30

// the largest size from `big` down at which s fits w
float fit(gfx::Canvas& cv, const char* s, float big, int w, bool bold) {
  float sz = big;
  while (sz > 9 && cv.measure(s, sz, bold) > w) sz -= 1;
  return sz;
}

void wrap(gfx::Canvas& cv, int x, int y, int w, int h, const char* s, float sz, uint16_t c) {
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
    char trial[200];
    snprintf(trial, sizeof trial, "%s%s%s", line, line[0] ? " " : "", word);
    if (line[0] && cv.measure(trial, sz) > w) {
      cv.text(x, yy, line, sz, c);
      yy += (int)(sz * 1.25f);
      snprintf(line, sizeof line, "%s", word);
    } else {
      snprintf(line, sizeof line, "%s", trial);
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

void drawWidget(gfx::Canvas& cv, const Widget& w, uint32_t nowUnix, int localMinute, int localSecond) {
  int x = GX + w.x * CW + 2, y = GY + w.y * CH + 2, ww = w.w * CW - 4, hh = w.h * CH - 4;
  uint16_t c = colRgb(w.col);
  char t[64];
  cv.round(x, y, ww, hh, 8, gfx::PANEL);
  switch (w.kind) {
    case K_BIG: {
      int top = w.label[0] ? 14 : 0;
      if (w.label[0]) cv.text(x + 6, y + 13, w.label, 10.5f, gfx::DIM, gfx::LEFT, false, ww - 12);
      snprintf(t, sizeof t, "%s%s%s", w.value, w.unit[0] ? " " : "", w.unit);
      float sz = fit(cv, t, (float)(hh - top) * 0.62f, ww - 10, true);
      cv.text(x + ww / 2, y + top + (hh - top) / 2 + (int)(sz * 0.36f), t, sz, c, gfx::CENTER, true);
      break;
    }
    case K_GAUGE: {
      float r = (ww < hh - 12 ? ww : hh - 12) / 2.0f - 4, cx = x + ww / 2.0f, cy = y + 4 + r + 2;
      float th = r > 30 ? 7 : 5, f = w.haveNum ? (w.num - w.min) / (w.max - w.min) : 0;
      if (f < 0) f = 0;
      if (f > 1) f = 1;
      cv.arc(cx, cy, r, th, 225, 360, gfx::LINE);
      cv.arc(cx, cy, r, th, 0, 135, gfx::LINE);
      float end = 225 + 270 * f;
      if (f > 0) {
        if (end <= 360) cv.arc(cx, cy, r, th, 225, end, c);
        else { cv.arc(cx, cy, r, th, 225, 360, c); cv.arc(cx, cy, r, th, 0, end - 360, c); }
      }
      snprintf(t, sizeof t, "%s%s", w.value, w.unit);
      float sz = fit(cv, t, r * 0.6f, (int)(r * 1.5f), true);
      cv.text((int)cx, (int)(cy + sz * 0.36f), t, sz, gfx::TEXT, gfx::CENTER, true);
      if (w.label[0]) cv.text(x + ww / 2, y + hh - 4, w.label, 10, gfx::DIM, gfx::CENTER, false, ww - 6);
      break;
    }
    case K_SPARK: {
      int top = 15, bot = 4;
      cv.text(x + 6, y + 12, w.label, 10.5f, gfx::DIM, gfx::LEFT, false, ww / 2);
      if (w.value[0]) {
        snprintf(t, sizeof t, "%s%s", w.value, w.unit);
        cv.text(x + ww - 6, y + 12, t, 11, c, gfx::RIGHT, true);
      }
      if (w.nVals >= 2) {
        float lo = w.vals[0], hi = w.vals[0];
        for (int i = 1; i < w.nVals; i++) { if (w.vals[i] < lo) lo = w.vals[i]; if (w.vals[i] > hi) hi = w.vals[i]; }
        if (hi - lo < 1e-6f) { hi += 1; lo -= 1; }
        float px0 = 0, py0 = 0;
        for (int i = 0; i < w.nVals; i++) {
          float px = x + 5 + (ww - 10) * (float)i / (w.nVals - 1);
          float py = y + top + (hh - top - bot) * (1 - (w.vals[i] - lo) / (hi - lo));
          if (i) {
            float d = hypotf(px - px0, py - py0);
            for (float s = 0; s <= d; s += 0.6f) cv.disc(px0 + (px - px0) * s / d, py0 + (py - py0) * s / d, 1.1f, c);
          }
          px0 = px;
          py0 = py;
        }
        cv.disc(px0, py0, 2.5f, c);
      }
      break;
    }
    case K_BAR: {
      float f = w.haveNum ? (w.num - w.min) / (w.max - w.min) : 0;
      if (f < 0) f = 0;
      if (f > 1) f = 1;
      cv.text(x + 6, y + 13, w.label, 10.5f, gfx::DIM, gfx::LEFT, false, ww - 60);
      snprintf(t, sizeof t, "%s%s", w.value, w.unit);
      cv.text(x + ww - 6, y + 13, t, 11, gfx::TEXT, gfx::RIGHT, true);
      int bh = hh - 22 > 12 ? 12 : (hh - 22 < 4 ? 4 : hh - 22);
      cv.round(x + 6, y + hh - bh - 5, ww - 12, bh, bh / 2, gfx::LINE);
      int fw = (int)((ww - 12) * f);
      if (fw > 0) cv.round(x + 6, y + hh - bh - 5, fw < bh ? bh : fw, bh, bh / 2, c);
      break;
    }
    case K_LIST: {
      int rows = w.nItems, top = 0;
      if (w.label[0]) { cv.text(x + 6, y + 12, w.label, 10.5f, gfx::DIM, gfx::LEFT, false, ww - 12); top = 14; }
      int rh = rows ? (hh - top - 2) / rows : 0;
      if (rh > 24) rh = 24;
      for (int i = 0; i < rows && rh >= 10; i++) {
        const Item& it = w.items[i];
        int ry = y + top + 2 + i * rh;
        float sz = rh >= 18 ? 12 : rh - 5.0f;
        cv.disc(x + 9, ry + rh / 2.0f, 3.5f, colRgb(it.col));
        cv.text(x + 18, ry + rh / 2 + (int)(sz * 0.36f), it.label, sz, gfx::TEXT, gfx::LEFT, false, it.value[0] ? ww - 80 : ww - 24);
        if (it.value[0]) cv.text(x + ww - 6, ry + rh / 2 + (int)(sz * 0.36f), it.value, sz, colRgb(it.col == C_TEXT ? (int)C_DIM : (int)it.col), gfx::RIGHT);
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
        cv.round(cx + 1, cy + 1, cw - 2, ch - 2, 6, gfx::PANEL2);
        cv.round(cx + 1, cy + 1, 4, ch - 2, 2, ic);
        float vs = fit(cv, it.value, ch * 0.42f, cw - 10, true);
        if (it.value[0]) cv.text(cx + cw / 2 + 2, cy + ch / 2 + (int)(vs * 0.2f), it.value, vs, gfx::TEXT, gfx::CENTER, true);
        cv.text(cx + cw / 2 + 2, cy + ch - 4, it.label, ch > 40 ? 10 : 8.5f, gfx::DIM, gfx::CENTER, false, cw - 8);
      }
      break;
    }
    case K_TEXT: {
      float sz = w.h >= 2 ? 13 : 11.5f;
      if (w.label[0]) {
        cv.text(x + 6, y + 13, w.label, 10.5f, gfx::DIM, gfx::LEFT, false, ww - 12);
        wrap(cv, x + 6, y + 16, ww - 12, hh - 18, w.text, sz, c);
      } else {
        wrap(cv, x + 6, y + 2, ww - 12, hh - 4, w.text, sz, c);
      }
      break;
    }
    case K_QR: {
      if (!w.qrN) break;
      int quiet = 2, n = w.qrN + quiet * 2;
      int side = ww < hh ? ww - 4 : hh - 4, mod = side / n;
      if (mod < 1) mod = 1;
      int sx = x + (ww - mod * n) / 2, sy = y + (hh - mod * n) / 2;
      cv.rect(sx, sy, mod * n, mod * n, gfx::WHITE);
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
      if (w.label[0]) cv.text(x + ww / 2, y + 13, w.label, 10.5f, gfx::DIM, gfx::CENTER, false, ww - 8);
      float sz = fit(cv, t, (hh - top) * 0.6f, ww - 10, true);
      cv.text(x + ww / 2, y + top + (hh - top) / 2 + (int)(sz * 0.36f), t, sz, c, gfx::CENTER, true);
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
      if (w.label[0]) cv.text(x + ww / 2, y + 13, w.label, 10.5f, gfx::DIM, gfx::CENTER, false, ww - 8);
      float sz = fit(cv, t, (hh - top) * 0.55f, ww - 10, true);
      cv.text(x + ww / 2, y + top + (hh - top) / 2 + (int)(sz * 0.36f), t, sz, left ? c : gfx::OK, gfx::CENTER, true);
      break;
    }
  }
}
}  // namespace

void draw(gfx::Canvas& cv, const Screen& s, uint32_t nowUnix, int localMinute, int localSecond) {
  cv.text(120, 22, s.name, 14, gfx::TEXT, gfx::CENTER, true, 150);
  for (int i = 0; i < s.nWidgets; i++) drawWidget(cv, s.widgets[i], nowUnix, localMinute, localSecond);
  if (!s.nWidgets) cv.text(120, 126, "Nothing on this screen yet", 13, gfx::DIM, gfx::CENTER);
}

}  // namespace pscr
}  // namespace gw

#endif  // GW_IS_LINUX
