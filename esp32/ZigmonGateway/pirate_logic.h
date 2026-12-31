// ZIGMon Gateway - (Pi) the Pimoroni Pirate Audio HAT's logic, portable and host-tested (esp32/tests/test_pirate.cpp):
// the four buttons' presses, holds and the A+Y combination, which page shows, the deck cursor, and what each press
// does there. The module (mod_pirateaudio.cpp) feeds it the GPIO edges and acts on the answers.
//
// The buttons (Pimoroni's pinout, active low): A = GPIO 5, B = GPIO 6, X = GPIO 16, Y = GPIO 24 (boards before
// 23 Jan 2020: GPIO 20). Their default meaning:
//   A / B   the previous / next page
//   X       on a deck page: the next tile; on Now playing: louder
//   Y       on a deck page: run the tile (a hold tile: held 0.7 s); on Now playing: quieter; held 1.5 s anywhere: stop
//           every sound
//   A + Y   held together 1.5 s: identify
//   any     while the screen is dark, the first press only wakes it
#pragma once
#include <stdint.h>
#include <string.h>

#include "backlight_logic.h"

namespace gw {
namespace pirate {

enum Btn : uint8_t { BA = 0, BB = 1, BX = 2, BY = 3, NBTN = 4 };
inline const char* btnName(int b) { return b == BA ? "a" : b == BB ? "b" : b == BX ? "x" : b == BY ? "y" : "?"; }

constexpr uint32_t HOLD_MS = 700;        // a hold tile, as the Core2's deck
constexpr uint32_t STOP_HOLD_MS = 1500;  // Y held: stop every sound
constexpr uint32_t COMBO_MS = 1500;      // A + Y held: identify
constexpr uint32_t DEBOUNCE_MS = 25;

enum EvKind : uint8_t { EV_NONE = 0, EV_PRESS, EV_HOLD, EV_LONG, EV_COMBO };
struct Ev {
  EvKind kind;
  uint8_t btn;
};

// The buttons: edges in (down/up with the time), events out. A press is a release before HOLD_MS; EV_HOLD fires once
// when a button has been down HOLD_MS, EV_LONG once at STOP_HOLD_MS (Y), EV_COMBO once when A and Y are both down
// COMBO_MS (and then neither gives a press when let go).
class Buttons {
 public:
  void reset() { memset(this, 0, sizeof *this); }
  // an edge; returns an event (EV_NONE when it gives none)
  Ev edge(uint8_t b, bool down, uint32_t now) {
    Ev e = {EV_NONE, b};
    if (b >= NBTN) return e;
    level_[b] = down;   // the line's level now: the last edge says it
    if (down == down_[b]) return e;
    if (now - last_[b] < DEBOUNCE_MS && last_[b]) return e;   // a bounce (tick() takes the level once it settled)
    last_[b] = now;
    down_[b] = down;
    if (down) {
      since_[b] = now;
      held_[b] = longd_[b] = false;
      return e;
    }
    bool wasCombo = combo_;
    if (!down_[BA] && !down_[BY]) combo_ = false;
    if (wasCombo && (b == BA || b == BY)) return e;            // the combination's buttons give nothing more
    if (!held_[b]) e.kind = EV_PRESS;
    return e;
  }
  // called often (every 20-50 ms): the holds, the long hold, the combination
  Ev tick(uint32_t now) {
    Ev e = {EV_NONE, 0};
    // an edge dropped as a bounce that was the last one (a tap shorter than DEBOUNCE_MS): the button follows its line
    // once it has settled - else it stayed down, and its hold (a hold tile) and Y's long (stop every sound) fired
    for (uint8_t b = 0; b < NBTN; b++)
      if (level_[b] != down_[b] && now - last_[b] >= DEBOUNCE_MS) {
        e = edge(b, level_[b], now);
        if (e.kind != EV_NONE) return e;
      }
    if (down_[BA] && down_[BY] && !combo_ && now - since_[BA] >= COMBO_MS && now - since_[BY] >= COMBO_MS) {
      combo_ = true;
      held_[BA] = held_[BY] = longd_[BY] = true;
      e.kind = EV_COMBO;
      return e;
    }
    if (combo_) return e;
    for (uint8_t b = 0; b < NBTN; b++) {
      if (!down_[b]) continue;
      // A is held for the combination: Y's own holds wait while A is down too
      if (b == BY && down_[BA]) continue;
      if (b == BA && down_[BY]) continue;
      if (!held_[b] && now - since_[b] >= HOLD_MS) {
        held_[b] = true;
        e.kind = EV_HOLD;
        e.btn = b;
        return e;
      }
      if (b == BY && !longd_[b] && now - since_[b] >= STOP_HOLD_MS) {
        longd_[b] = true;
        e.kind = EV_LONG;
        e.btn = b;
        return e;
      }
    }
    return e;
  }
  bool down(uint8_t b) const { return b < NBTN && down_[b]; }
  uint32_t heldFor(uint8_t b, uint32_t now) const { return b < NBTN && down_[b] ? now - since_[b] : 0; }

 private:
  bool down_[NBTN];
  bool level_[NBTN];
  bool held_[NBTN];
  bool longd_[NBTN];
  uint32_t since_[NBTN];
  uint32_t last_[NBTN];
  bool combo_;
};

// ---- the pages -------------------------------------------------------------------------------------------------
enum PageKind : uint8_t { P_HOME = 0, P_NOW, P_DECK, P_GATEWAY, P_CLOCK, P_NETWORK, P_SYSTEM, P_ZIGMON, P_KINDS };
inline const char* pageKindName(int k) {
  static const char* const N[P_KINDS] = {"home", "now", "deck", "gateway", "clock", "network", "system", "zigmon"};
  return k >= 0 && k < P_KINDS ? N[k] : "";
}
inline int pageKindOf(const char* s, size_t n) {
  for (int k = 0; k < P_KINDS; k++)
    if (strlen(pageKindName(k)) == n && !strncmp(pageKindName(k), s, n)) return k;
  return -1;
}
// The screens chosen, in their order ("home,now,deck,clock,network,system,gateway"): "deck" stands for all the deck's
// pages, "now" shows only while the audio module runs. False (and out untouched) for an unknown name, a repeat, none.
constexpr int MAX_SCREENS = P_KINDS;
struct ScreenList {
  uint8_t kind[MAX_SCREENS];
  uint8_t n;
};
inline bool screensParse(const char* s, ScreenList* out) {
  ScreenList l;
  l.n = 0;
  if (!s) return false;
  const char* p = s;
  while (*p) {
    while (*p == ' ' || *p == ',') p++;
    if (!*p) break;
    const char* e = p;
    while (*e && *e != ',' && *e != ' ') e++;
    int k = pageKindOf(p, (size_t)(e - p));
    if (k < 0 || l.n >= MAX_SCREENS) return false;
    for (int i = 0; i < l.n; i++) if (l.kind[i] == k) return false;
    l.kind[l.n++] = (uint8_t)k;
    p = e;
  }
  if (!l.n) return false;
  *out = l;
  return true;
}
inline void screensText(const ScreenList& l, char* out, size_t cap) {
  size_t at = 0;
  out[0] = 0;
  for (int i = 0; i < l.n && at + 10 < cap; i++) at += (size_t)snprintf(out + at, cap - at, "%s%s", i ? "," : "", pageKindName(l.kind[i]));
}
inline ScreenList defaultScreens() {
  ScreenList l;
  const uint8_t k[] = {P_HOME, P_NOW, P_DECK, P_ZIGMON, P_CLOCK, P_NETWORK, P_SYSTEM, P_GATEWAY};
  l.n = sizeof k;
  for (int i = 0; i < l.n; i++) l.kind[i] = k[i];
  return l;
}
struct PageRef {
  PageKind kind;
  int deck;    // P_DECK: which deck page; P_ZIGMON: which of ZIGMon's screens that show now
};
// the pages of a screen list: "now" only with the audio module on, "deck" as many as the deck has, "zigmon" as many
// of ZIGMon's screens as show now (none: left out)
inline int kindPages(uint8_t kind, bool audio, int deckPages, int zPages) {
  return kind == P_NOW ? (audio ? 1 : 0) : kind == P_DECK ? (deckPages > 0 ? deckPages : 0)
         : kind == P_ZIGMON ? (zPages > 0 ? zPages : 0) : 1;
}
inline int pageCount(const ScreenList& l, bool audio, int deckPages, int zPages = 0) {
  int n = 0;
  for (int i = 0; i < l.n; i++) n += kindPages(l.kind[i], audio, deckPages, zPages);
  return n;
}
inline PageRef pageAt(const ScreenList& l, int i, bool audio, int deckPages, int zPages = 0) {
  int n = pageCount(l, audio, deckPages, zPages);
  if (n <= 0) return PageRef{P_HOME, 0};
  i = ((i % n) + n) % n;
  for (int k = 0; k < l.n; k++) {
    int c = kindPages(l.kind[k], audio, deckPages, zPages);
    if (i < c) return PageRef{(PageKind)l.kind[k], (l.kind[k] == P_DECK || l.kind[k] == P_ZIGMON) ? i : 0};
    i -= c;
  }
  return PageRef{P_HOME, 0};
}
// (the first set: home, now playing, the deck's pages, the gateway)
inline int pageCount(bool audio, int deckPages) {
  ScreenList l = {{P_HOME, P_NOW, P_DECK, P_GATEWAY}, 4};
  return pageCount(l, audio, deckPages);
}
inline PageRef pageAt(int i, bool audio, int deckPages) {
  ScreenList l = {{P_HOME, P_NOW, P_DECK, P_GATEWAY}, 4};
  return pageAt(l, i, audio, deckPages);
}

// ---- the night: dimmed between from and to (hours, local; equal = never), across midnight too ---------------------
inline bool nightNow(int hour, int from, int to) { return backlight::nightNow(hour, from, to); }   // backlight_logic.h

enum Action : uint8_t {
  A_NONE = 0, A_PAGE_PREV, A_PAGE_NEXT, A_TILE_NEXT, A_TILE_RUN, A_TILE_HOLD, A_VOL_UP, A_VOL_DOWN, A_STOP_ALL, A_IDENTIFY,
  A_WAKE, A_SCREEN_X, A_SCREEN_Y, A_TILE_PREV
};
inline const char* actionName(Action a) {
  switch (a) {
    case A_PAGE_PREV: return "page_prev";
    case A_PAGE_NEXT: return "page_next";
    case A_TILE_NEXT: return "tile_next";
    case A_TILE_RUN: return "tile_run";
    case A_TILE_HOLD: return "tile_hold";
    case A_VOL_UP: return "volume_up";
    case A_VOL_DOWN: return "volume_down";
    case A_STOP_ALL: return "stop_all";
    case A_IDENTIFY: return "identify";
    case A_WAKE: return "wake";
    case A_SCREEN_X: return "screen_x";
    case A_SCREEN_Y: return "screen_y";
    case A_TILE_PREV: return "tile_prev";
    default: return "none";
  }
}
// What an event does on a page. dark: the screen is off (the first press only wakes it); tileHold: the tile under
// the cursor wants a 0.7 s hold. (1.15.0) xHold: on a ZIGMon screen, its X wants a hold too (a lock's unlock under
// "hold to confirm": a short press must not run it)
inline Action actionFor(const Ev& e, PageKind page, bool dark, bool tileHold, bool xHold = false, bool tileLong = false) {
  if (e.kind == EV_NONE) return A_NONE;
  if (e.kind == EV_COMBO) return A_IDENTIFY;
  if (dark) return e.kind == EV_PRESS || e.kind == EV_HOLD ? A_WAKE : A_NONE;
  if (e.kind == EV_LONG) return e.btn == BY ? A_STOP_ALL : A_NONE;
  if (e.kind == EV_HOLD) {
    // (1.16.3) tileLong: the tile's long press (ZIGMon's timer) - a short press still runs it as always
    if (page == P_DECK && e.btn == BY && (tileHold || tileLong)) return A_TILE_HOLD;
    if (page == P_DECK && e.btn == BX) return A_TILE_PREV;   // (1.15.3) X held: the tile before
    if (page == P_ZIGMON && e.btn == BY && tileHold) return A_SCREEN_Y;   // tileHold: the screen's Y wants a hold
    if (page == P_ZIGMON && e.btn == BX && xHold) return A_SCREEN_X;
    return A_NONE;
  }
  // EV_PRESS
  switch (e.btn) {
    case BA: return A_PAGE_PREV;
    case BB: return A_PAGE_NEXT;
    case BX: return page == P_DECK ? A_TILE_NEXT : page == P_NOW ? A_VOL_UP
                    : page == P_ZIGMON ? (xHold ? A_NONE : A_SCREEN_X) : A_NONE;
    case BY: return page == P_DECK ? (tileHold ? A_NONE : A_TILE_RUN) : page == P_NOW ? A_VOL_DOWN
                    : page == P_ZIGMON ? (tileHold ? A_NONE : A_SCREEN_Y) : A_NONE;
  }
  return A_NONE;
}

// ---- the deck cursor: the tile highlighted on a deck page, kept inside its tiles ---------------------------------
inline int cursorNext(int cur, int tiles) { return tiles <= 0 ? -1 : (cur < 0 ? 0 : (cur + 1) % tiles); }
inline int cursorClamp(int cur, int tiles) { return tiles <= 0 ? -1 : cur < 0 ? 0 : cur >= tiles ? tiles - 1 : cur; }
// (1.15.3) the cursor only on tiles that do something: ok[i] false for a reading or a status (ZIGMon's "ro"). dir +1
// the next, -1 the one before, around the end; none to run: -1. The count of those that run: cursorRunnable.
inline int cursorRunnable(const bool* ok, int tiles) {
  int c = 0;
  for (int i = 0; i < tiles; i++) c += ok[i] ? 1 : 0;
  return c;
}
inline int cursorStep(int cur, const bool* ok, int tiles, int dir) {
  if (tiles <= 0 || !cursorRunnable(ok, tiles)) return -1;
  int i = cur < 0 || cur >= tiles ? (dir > 0 ? -1 : 0) : cur;
  for (int k = 0; k < tiles; k++) {
    i = ((i + (dir > 0 ? 1 : -1)) % tiles + tiles) % tiles;
    if (ok[i]) return i;
  }
  return -1;
}
// kept where it is when it may run, else the next that runs (a layout that changed under it), -1 when none
inline int cursorKeep(int cur, const bool* ok, int tiles) {
  if (tiles <= 0 || !cursorRunnable(ok, tiles)) return -1;
  if (cur >= 0 && cur < tiles && ok[cur]) return cur;
  return cursorStep(cur < 0 || cur >= tiles ? -1 : cur, ok, tiles, 1);
}

// ---- the volume a press moves to (5 % steps, within 0..max) --------------------------------------------------------
inline int volumeStep(int now, int dir, int maxV) {
  int v = (now < 0 ? 50 : now) + (dir > 0 ? 5 : -5);
  v = v / 5 * 5;
  if (v < 0) v = 0;
  if (v > maxV) v = maxV;
  return v;
}

// ---- the buttons turn with the picture -------------------------------------------------------------------------
// The four buttons sit at fixed corners of the panel (in its own pixel order: A bottom-left, B bottom-right, X top-left,
// Y top-right); the picture is turned by `rotation` on the way to the panel (pi_hw.cpp pihwFlush: the panel's (x, y)
// shows the frame's (sx, sy)). A button does what the label in the frame corner next to it says: frame corners
// 0 top-left (the "A" place: previous page), 1 bottom-left ("B": next), 2 top-right ("X"), 3 bottom-right ("Y").
// At 270 every button lands on its own letter's place.
inline void frameOfPanel(int rotation, int x, int y, int* sx, int* sy) {
  *sx = x; *sy = y;
  if (rotation == 90) { *sx = y; *sy = 239 - x; }
  else if (rotation == 180) { *sx = 239 - x; *sy = 239 - y; }
  else if (rotation == 270) { *sx = 239 - y; *sy = x; }
}
// physical button (BA..BY) -> the logical slot (the frame corner next to it) for this rotation
inline uint8_t slotOf(uint8_t physical, int rotation) {
  static const int px[4] = {0, 239, 0, 239}, py[4] = {239, 239, 0, 0};   // A BL, B BR, X TL, Y TR (panel)
  if (physical >= NBTN) return physical;
  int sx, sy;
  frameOfPanel(rotation, px[physical], py[physical], &sx, &sy);
  bool right = sx > 120, bottom = sy > 120;
  return right ? (bottom ? BY : BX) : (bottom ? BB : BA);
}
// (1.15.0) the button map the user chose: "turn" (the buttons turn with the picture, slotOf) or "fixed" (each button
// does what is printed next to it on the board, whatever the rotation) - a way out should a panel turn otherwise
inline uint8_t slotFor(uint8_t physical, int rotation, bool fixedMap) { return fixedMap ? physical : slotOf(physical, rotation); }

// ---- the Y button's pin: 24, or 20 on the boards before 23 Jan 2020 -----------------------------------------------
enum YPin : uint8_t { Y_AUTO = 0, Y_24 = 1, Y_20 = 2 };
inline const char* yPinName(int y) { return y == Y_24 ? "24" : y == Y_20 ? "20" : "auto"; }
inline int yPinOf(const char* s) {
  if (!s) return -1;
  if (!strcmp(s, "auto")) return Y_AUTO;
  if (!strcmp(s, "24")) return Y_24;
  if (!strcmp(s, "20")) return Y_20;
  return -1;
}

}  // namespace pirate
}  // namespace gw
