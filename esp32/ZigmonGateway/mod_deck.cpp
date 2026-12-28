// ZIGMon ESP32 Gateway - (1.14.0, PROTOCOL.md 25) the deck module: see mod_deck.h.
//
// ZIGMon lays the pages out (Settings -> Devices -> the gateway -> Deck pages, from the Stream Deck's items) and
// pushes them: POST /zigmon/v1/m/deck/layout. It sends each tile's state when it changes: POST .../state. A press
// (after a 0.7 s hold for a tile that wants one) is a gateway event "deck_press" {"tile","rev"}: ZIGMon runs the
// item with the deck's grants for this gateway, and sends the new state back. Nothing is kept across a restart:
// ZIGMon pushes the layout again when it finds the gateway (its describe), until then the screen says it waits.
#include "mod_deck.h"

#include <Arduino.h>
#include <ArduinoJson.h>

#include "core_events.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_module.h"
#include "core_sys.h"
#include "core_util.h"
#include "irrf_common.h"

#if GW_WITH_SCREEN
#include <M5GFX.h>
#include "screen_draw.h"
#endif

namespace gw {
namespace {

using irrf::entityOut;
using irrf::jsonLong;
const char* const MOD = "deck";
using core2::Deck;
using core2::Page;
using core2::Tile;

Deck* g_deck = nullptr;          // bigNew'd: PSRAM
bool g_have = false;             // a layout came
volatile bool g_on = false;
uint32_t g_changes = 1;   // read by the screen's loop, written under g_mux
uint32_t g_presses = 0;
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;   // the screen's task reads while a call writes

Deck* deckBuf() {
  if (!g_deck) g_deck = bigNew<Deck>();
  return g_deck;
}

// Parses ZIGMon's layout into `d`. false + err on anything wrong (nothing changes then).
bool parseLayout(JsonObjectConst in, Deck& d, String& err) {
  memset(&d, 0, sizeof d);
  long rev = 0;
  if (!jsonLong(in["rev"], &rev) || rev < 0) { err = "rev: a number"; return false; }
  d.rev = (uint32_t)rev;
  JsonArrayConst pages = in["pages"].as<JsonArrayConst>();
  if (pages.isNull()) { err = "pages: a list"; return false; }
  if (pages.size() > (size_t)core2::DECK_MAX_PAGES) { err = "pages: at most 8"; return false; }
  for (JsonObjectConst po : pages) {
    Page& p = d.pages[d.nPages];
    long cols = 0, rows = 0;
    if (!jsonLong(po["cols"], &cols) || !jsonLong(po["rows"], &rows) || !core2::validGrid((int)cols, (int)rows)) {
      err = "a page: cols 1-4, rows 1-3";
      return false;
    }
    p.cols = (uint8_t)cols;
    p.rows = (uint8_t)rows;
    core2::copyText(p.name, sizeof p.name, po["name"] | "");
    JsonArrayConst tiles = po["tiles"].as<JsonArrayConst>();
    if (tiles.size() > (size_t)(cols * rows)) { err = "a page has more tiles than its grid"; return false; }
    for (JsonObjectConst to : tiles) {
      Tile& t = p.tiles[p.n];
      const char* id = to["id"] | "";
      if (!core2::validTileId(id)) { err = "a tile's id: [A-Za-z0-9:._-], 1-47"; return false; }
      strncpy(t.id, id, sizeof t.id - 1);
      core2::copyText(t.label, sizeof t.label, to["label"] | "");
      core2::copyText(t.icon, sizeof t.icon, to["icon"] | "");
      core2::copyText(t.value, sizeof t.value, to["value"] | "");
      t.state = core2::tileStateOf(to["state"] | "");
      t.hold = to["hold"] | false;
      t.ro = to["ro"] | false;   // (1.15.3) shows only: the HAT's cursor passes it by, a press runs nothing
      // (1.15.4) "-": an empty slot keeping the grid's positions (never selected, pressed or drawn); the tile's look
      t.gap = core2::isGapId(t.id);
      if (t.gap) { t.ro = true; t.hold = false; t.label[0] = t.icon[0] = t.value[0] = 0; }
      t.style = core2::tileStyleOf(to["style"] | "classic");
      t.haveAccent = core2::tileAccentOf(to["accent"] | "", &t.accent);
      p.n++;
    }
    d.nPages++;
  }
  return true;
}

class DeckMod : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Deck"; }
  const char* version() const override { return "1.2.0"; }
  const char* icon() const override { return "grid"; }
  const char* description() const override {
    return "Touch tiles on the screen that run what you choose in ZIGMon (Settings -> Devices -> this gateway -> Deck "
           "pages): plugs, lights, scenes, heating, the alarm, sounds - the Stream Deck's items, each with its state. "
           "ZIGMon pushes the pages and runs a press with the deck's grants for this gateway.";
  }
  void begin() override {}
  bool start() override {
    if (!deckBuf()) return false;
    g_on = true;
    g_changes++;
    return true;
  }
  bool stop() override {
    g_on = false;
    g_changes++;
    return true;
  }

  void describe(JsonArray out) override {
    JsonObject e = entityOut(out, "deck.presses", MOD, "sensor", "Deck presses");
    e["actions"].to<JsonArray>();
  }
  void state(JsonObject out) override { entState(out["deck.presses"].to<JsonObject>()); }
  bool stateOf(const char* eid, JsonObject out) override {
    if (strcmp(eid, "deck.presses")) return false;
    entState(out);
    return true;
  }
  CommandResult command(const char*, const char*, JsonObjectConst) override {
    return CommandResult::fail(400, "a sensor has no actions");
  }
  void overview(JsonObject out) override {
    char t[80];
    if (!g_have) snprintf(t, sizeof t, "waiting for ZIGMon's pages");
    else snprintf(t, sizeof t, "%u page%s from ZIGMon (rev %lu)", (unsigned)deckBuf()->nPages,
                  deckBuf()->nPages == 1 ? "" : "s", (unsigned long)deckBuf()->rev);
    out["text"] = t;
    out["level"] = g_have ? "ok" : "info";
  }
  void settingsSchema(JsonObject s) override {
    s["note"] = "The pages are laid out in ZIGMon: Settings -> Devices -> ESP32 gateways -> this gateway -> Deck pages.";
    s["settings"].to<JsonArray>();
  }
  void settingsGet(JsonObject) override {}
  bool settingsSet(JsonObjectConst, String&) override { return true; }

  // (1.15.3) the module page (GET /api/m/deck/x/layout): the layout as ZIGMon pushed it, live - every page with its
  // tiles (label, value, state, hold, ro), the revision and the presses. POST layout / state: one tried by hand
  // (the gateway's admin; ZIGMon's next push replaces it), as the Pirate Audio module's screens.
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "layout") && !post) {
      out["on"] = (bool)g_on;
      out["have"] = g_have;
      out["presses"] = g_presses;
      Deck* d = g_have ? bigNew<Deck>() : nullptr;
      if (g_have && !d) { err = "no memory"; return 503; }
      if (d) {
        portENTER_CRITICAL(&g_mux);
        memcpy(d, deckBuf(), sizeof *d);
        portEXIT_CRITICAL(&g_mux);
      }
      out["rev"] = d ? d->rev : 0;
      out["changes"] = g_changes;
      JsonArray pa = out["pages"].to<JsonArray>();
      for (int p = 0; d && p < d->nPages; p++) {
        const Page& pg = d->pages[p];
        JsonObject po = pa.add<JsonObject>();
        po["name"] = String(pg.name);   // copied: the buffer is freed before the answer goes
        po["cols"] = pg.cols;
        po["rows"] = pg.rows;
        JsonArray ta = po["tiles"].to<JsonArray>();
        for (int i = 0; i < pg.n; i++) {
          const Tile& t = pg.tiles[i];
          JsonObject to = ta.add<JsonObject>();
          to["id"] = String(t.id);
          to["label"] = String(t.label);
          to["icon"] = String(t.icon);
          to["value"] = String(t.value);
          to["state"] = core2::tileStateName((core2::TileState)t.state);
          to["hold"] = t.hold;
          to["ro"] = t.ro;
          if (t.gap) to["gap"] = true;                                      // (1.15.4)
          if (t.style) to["style"] = core2::tileStyleName(t.style);
          if (t.haveAccent) {
            char a[8];
            snprintf(a, sizeof a, "#%06lx", (unsigned long)(t.accent & 0xFFFFFF));
            to["accent"] = String(a);
          }
        }
      }
      if (d) bigFree(d);
      return 200;
    }
    if (!strcmp(nm, "layout") || !strcmp(nm, "state")) return zigmonCall(nm, post, in, out, err);
    err = "not found";
    return 404;
  }

  // PROTOCOL.md 25: POST layout, POST state, GET status
  int zigmonCall(const char* call, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(call, "status")) {
      out["on"] = (bool)g_on;
      out["have"] = g_have;
      out["rev"] = g_have ? deckBuf()->rev : 0;
      out["pages"] = g_have ? deckBuf()->nPages : 0;
      out["presses"] = g_presses;
      return 200;
    }
    if (!post) { err = "POST"; return 405; }
    if (!deckBuf()) { err = "no memory for the deck"; return 503; }
    if (!strcmp(call, "layout")) {
      Deck* d = bigNew<Deck>();
      if (!d) { err = "no memory for the deck"; return 503; }
      if (!parseLayout(in, *d, err)) { bigFree(d); return 400; }
      portENTER_CRITICAL(&g_mux);
      memcpy(deckBuf(), d, sizeof *d);
      g_have = true;
      g_changes++;
      portEXIT_CRITICAL(&g_mux);
      LOGI(MOD, "pages from ZIGMon: %u (rev %lu)", (unsigned)d->nPages, (unsigned long)d->rev);
      out["ok"] = true;
      out["rev"] = d->rev;
      bigFree(d);
      return 200;
    }
    if (!strcmp(call, "state")) {
      // [{"id","state","value"?,"label"?}]: every tile with that id, on any page
      JsonArrayConst tiles = in["tiles"].as<JsonArrayConst>();
      if (tiles.isNull()) { err = "tiles: a list"; return 400; }
      size_t hit = 0;
      for (JsonObjectConst to : tiles) {
        const char* id = to["id"] | "";
        if (!core2::validTileId(id) || core2::isGapId(id)) continue;   // (1.15.4) an empty slot has no state
        portENTER_CRITICAL(&g_mux);
        Deck* d = deckBuf();
        for (int p = 0; p < d->nPages; p++)
          for (int i = 0; i < d->pages[p].n; i++) {
            Tile& t = d->pages[p].tiles[i];
            if (strcmp(t.id, id)) continue;
            if (!to["state"].isNull()) t.state = core2::tileStateOf(to["state"] | "");
            if (!to["value"].isNull()) core2::copyText(t.value, sizeof t.value, to["value"] | "");
            if (!to["label"].isNull()) core2::copyText(t.label, sizeof t.label, to["label"] | "");
            if (!to["ro"].isNull()) t.ro = to["ro"] | false;
            hit++;
          }
        g_changes++;
        portEXIT_CRITICAL(&g_mux);
      }
      out["ok"] = true;
      out["updated"] = (uint32_t)hit;
      return 200;
    }
    err = "not found";
    return 404;
  }

 private:
  void entState(JsonObject o) {
    o["value"] = g_presses;
    o["available"] = (bool)g_on;
  }
};

DeckMod* g_mod = nullptr;

}  // namespace

Module* deckModule() {
  if (!g_mod) g_mod = bigNew<DeckMod>();
  return g_mod;
}

namespace deck {

bool on() { return g_on; }
bool waiting() { return g_on && !g_have; }
int pages() { return g_on && g_have && g_deck ? g_deck->nPages : 0; }
uint32_t changes() { return g_changes; }

void pageName(int page, char* out, size_t cap) {
  out[0] = 0;
  if (page < 0 || page >= pages()) return;
  portENTER_CRITICAL(&g_mux);
  strncpy(out, g_deck->pages[page].name, cap - 1);
  out[cap - 1] = 0;
  portEXIT_CRITICAL(&g_mux);
}

int tileAt(int page, int x, int y) {
  if (page < 0 || page >= pages()) return -1;
  const Page& p = g_deck->pages[page];
  int i = core2::tileAt(p.cols, p.rows, x, y);
  return i >= 0 && i < p.n && !p.tiles[i].gap ? i : -1;   // (1.15.4) a touch on an empty slot is no tile
}

bool tileRo(int page, int tile) {
  if (page < 0 || page >= pages() || tile < 0 || tile >= g_deck->pages[page].n) return false;
  return g_deck->pages[page].tiles[tile].ro;
}

bool tileHold(int page, int tile) {
  if (page < 0 || page >= pages() || tile < 0 || tile >= g_deck->pages[page].n) return false;
  return g_deck->pages[page].tiles[tile].hold;
}

bool press(int page, int tile) {
  if (page < 0 || page >= pages() || tile < 0 || tile >= g_deck->pages[page].n) return false;
  char json[96];
  portENTER_CRITICAL(&g_mux);
  Tile& t = g_deck->pages[page].tiles[tile];
  if (!core2::tileRuns(t)) {   // (1.15.3) a reading or a status, (1.15.4) an empty slot: nothing to run, nothing sent
    portEXIT_CRITICAL(&g_mux);
    return false;
  }
  snprintf(json, sizeof json, "{\"tile\":\"%s\",\"rev\":%lu}", t.id, (unsigned long)g_deck->rev);
  t.state = core2::T_BUSY;   // until ZIGMon sends what it is now
  g_changes++;
  portEXIT_CRITICAL(&g_mux);
  {
    Guard g;
    g_presses++;
    events::emitGateway("deck_press", json);
    events::emitEntity("deck.presses", "state");
  }
  return true;
}

// (Pi) a copy of a page, for a screen that draws its own way (the Pirate Audio HAT's)
bool pageCopy(int page, core2::Page* out) {
  if (page < 0 || page >= pages()) return false;
  portENTER_CRITICAL(&g_mux);
  memcpy(out, &g_deck->pages[page], sizeof *out);
  portEXIT_CRITICAL(&g_mux);
  return true;
}

#if GW_WITH_SCREEN
void draw(m5gfx::M5Canvas& c, int page, int pressed, int holdPct) {
  if (page < 0 || page >= pages()) return;
  static Page snap;   // the screen's task only: a copy, so a push mid-draw does not tear it
  portENTER_CRITICAL(&g_mux);
  memcpy(&snap, &g_deck->pages[page], sizeof snap);
  portEXIT_CRITICAL(&g_mux);
  for (int i = 0; i < snap.n; i++) {
    core2::Rect r = core2::tileRect(snap.cols, snap.rows, i);
    const Tile& t = snap.tiles[i];
    if (t.gap) continue;   // (1.15.4) an empty slot: nothing drawn
    screen::drawTile(c, r, t.label, t.icon, t.value, t.state, i == pressed, i == pressed ? holdPct : 0, t.hold, t.style,
                     t.haveAccent, t.accent, t.ro);
  }
}
#endif

}  // namespace deck
}  // namespace gw
