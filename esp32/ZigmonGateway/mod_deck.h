// ZIGMon ESP32 Gateway - (1.14.0, PROTOCOL.md 25) the deck: pages of touch tiles on the M5Stack Core2's screen,
// laid out in ZIGMon (the Stream Deck's items) and pushed here; a press goes back to ZIGMon as an event, which runs it.
#pragma once

#include <stdint.h>

#include "core2_logic.h"
#include "deck_image.h"
#include "gw_config.h"

#if GW_WITH_SCREEN
namespace m5gfx { class M5Canvas; }
#endif

namespace gw {
class Module;
Module* deckModule();

namespace deck {
// For the screen (its own task): the module on, the layout ZIGMon pushed.
bool on();
bool waiting();                 // on, but no layout from ZIGMon yet
int pages();
void pageName(int page, char* out, size_t cap);
#if GW_WITH_SCREEN
// Draws page `page` into the canvas (the area under the status bar); `pressed` = the tile being held (-1 none),
// `holdPct` how far a hold-to-confirm tile is (0..100).
void draw(m5gfx::M5Canvas& c, int page, int pressed, int holdPct);
#endif
int tileAt(int page, int x, int y);        // -1 = none
bool tileHold(int page, int tile);         // the tile wants a 0.7 s hold
bool tileRo(int page, int tile);           // (1.15.3) shows only: a reading or a status, nothing to run
// A tile pressed (after its hold, when it wants one): the event to ZIGMon. false = nothing there / not on / shows only.
bool press(int page, int tile, bool held = false);
// (1.16.3) a long press (0.7 s) is the tile's second action: ZIGMon's timer
bool tileLong(int page, int tile);
bool pageCopy(int page, core2::Page* out);  // (Pi) a page's copy: its grid, tiles, labels, values and states
uint32_t changes();                        // bumps whenever the layout or a tile's state changed (the screen redraws)
uint32_t cardRev();                        // (1.4.0) the layout's revision when it came from the microSD card, else 0
// (1.15.5) a tile's picture from ZIGMon (the Stream Deck key drawn for it): fn(image, ctx) under its lock, true when
// the tile has one; false: none (draw the tile the own way)
bool withImage(int page, int tile, void (*fn)(const deckimg::Image&, void*), void* ctx);
}  // namespace deck
}  // namespace gw
