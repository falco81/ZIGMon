// ZIGMon ESP32 Gateway - (1.14.0, PROTOCOL.md 25) the deck module: see mod_deck.h.
//
// ZIGMon lays the pages out (Settings -> Devices -> the gateway -> Deck pages, from the Stream Deck's items) and
// pushes them: POST /zigmon/v1/m/deck/layout. It sends each tile's state when it changes: POST .../state. A press
// (after a 0.7 s hold for a tile that wants one) is a gateway event "deck_press" {"tile","rev"}: ZIGMon runs the
// item with the deck's grants for this gateway, and sends the new state back. Nothing is kept across a restart:
// ZIGMon pushes the layout again when it finds the gateway (its describe), until then the screen says it waits.
// (1.15.5, PROTOCOL.md 25.4) ZIGMon may send each tile's picture too - the Stream Deck plugin's key drawn for it:
// POST .../image, kept per tile (deck_image.h) and shown in the tile's place; without one the tile is drawn as before.
// (1.4.0) With a microSD card (the M5Stack Core2), the layout and every picture are written to it once each
// (core_sdcard.h, sdlogic's cache files): after a restart the deck shows them from the card at once, the hello says
// which layout it holds (cache.deck), the status which pictures (img.held: ZIGMon's SHA of each) - ZIGMon then sends
// only what changed. Without a card nothing changes. Tile states are never written (they come from ZIGMon anew).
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
#include "backup_logic.h"
#include "deck_image.h"
#include "irrf_common.h"
#include "core_sdcard.h"
#include "sd_logic.h"

#include <mutex>
#if GW_IS_PICO
#  include "zgw_thread.h"
typedef zstd::mutex DeckMutex;   // (Pico) arm-none-eabi's libstdc++ has no std::mutex (esp32/pico/ZigmonPico)
#else
typedef std::mutex DeckMutex;
#endif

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

// (1.15.5) the tiles' pictures from ZIGMon: under their own lock (a blit takes a while; never under g_mux)
DeckMutex g_imx;
deckimg::Store* g_img = nullptr;
uint32_t g_imgsIn = 0;      // pictures completed since the start
#if GW_IS_LINUX
constexpr size_t IMG_BUDGET = 8u << 20;
#else
size_t imgBudget() { return havePsram() ? (1536u << 10) : (48u << 10); }
#endif
deckimg::Store* imgStore() {   // under g_imx
  if (!g_img) {
#if GW_IS_LINUX
    g_img = bigNew<deckimg::Store>(&bigAlloc, &bigFree, IMG_BUDGET);
#else
    g_img = bigNew<deckimg::Store>(&bigAlloc, &bigFree, imgBudget());
#endif
  }
  if (g_img) g_img->spill(sdcard::mounted());
  return g_img;
}

Deck* deckBuf() {
  if (!g_deck) g_deck = bigNew<Deck>();
  return g_deck;
}

// ---- (1.4.0) the card's cache ---------------------------------------------------------------------------------
constexpr char LAYOUT_FILE[] = "/zigmon/deck.bin";
constexpr uint16_t BLOB_DECK = 1;
volatile bool g_fromCard = false;   // the layout shown came from the card (ZIGMon has not sent one since the start)
uint32_t g_cardPics = 0;            // pictures read back from the card since the start
uint32_t g_cardLoadMs = 0;          // how long that took

struct LayoutJob { Deck d; };
void layoutWrite(void* a) {
  LayoutJob* j = (LayoutJob*)a;
  sdcard::mkdirs("/zigmon/deck");
  sdlogic::BlobHead h = sdlogic::blobHead(BLOB_DECK, j->d.rev, &j->d, sizeof j->d);
  if (sdcard::writeAtomic(LAYOUT_FILE, &h, sizeof h, &j->d, sizeof j->d))
    LOGI(MOD, "the layout (rev %lu) written to the card", (unsigned long)j->d.rev);
  bigFree(j);
}
void freeJob(void* a) { bigFree(a); }

struct PicJob {
  sdlogic::PicHead h;
  uint16_t* px;
};
void picWrite(void* a) {
  PicJob* j = (PicJob*)a;
  char path[48];
  sdlogic::picPath(path, sizeof path, j->h.page, j->h.tile);
  size_t n = (size_t)j->h.w * j->h.h * 2;
  if (sdcard::writeAtomic(path, &j->h, sizeof j->h, j->px, n)) {
    std::lock_guard<DeckMutex> g(g_imx);
    if (g_img) g_img->onCard(j->h.page, j->h.tile, j->h.img);
  }
  bigFree(j->px);
  bigFree(j);
}
void picDrop(void* a) {
  PicJob* j = (PicJob*)a;
  bigFree(j->px);
  bigFree(j);
}
struct ClearJob { int page, tile; };
void picRemove(void* a) {
  ClearJob* j = (ClearJob*)a;
  char path[48];
  sdlogic::picPath(path, sizeof path, j->page, j->tile);
  sdcard::remove(path);
  bigFree(j);
}

#if GW_WITH_SDCARD
volatile bool g_loadWant = false;   // the module started: read the card once it is mounted
volatile int g_shown = 0;           // the page the screen shows (the pictures loaded first, kept in PSRAM)

// One picture back from the card: true when it is in PSRAM now (or was already)
bool picLoad(int page, int tile, uint32_t rev, const char* id) {
  char path[48];
  sdlogic::picPath(path, sizeof path, page, tile);
  long len = sdcard::size(path);
  if (len < (long)sizeof(sdlogic::PicHead)) return false;
  FILE* f = sdcard::open(path, "rb");
  if (!f) return false;
  sdlogic::PicHead h;
  bool ok = fread(&h, 1, sizeof h, f) == sizeof h &&
            sdlogic::picHeadOk(h, rev, page, tile, id, (uint32_t)len, deckimg::MAX_SIDE);
  uint16_t* px = nullptr;
  size_t n = ok ? (size_t)h.w * h.h * 2 : 0;
  if (ok) px = (uint16_t*)bigAlloc(n);
  ok = ok && px && fread(px, 1, n, f) == n && sdlogic::crc32(px, n) == h.crc;
  fclose(f);
  if (!ok) {
    if (px) bigFree(px);
    return false;
  }
  std::lock_guard<DeckMutex> g(g_imx);
  return g_img && g_img->adopt(page, tile, h.id, h.img, h.w, h.h, h.sha, px);
}

// The card's task, once after the start: the layout from the card (when ZIGMon has not sent one yet), then its
// pictures - the page shown first, then its neighbours outwards
void cardLoad(void*) {
  uint32_t t0 = millis();
  Deck* d = bigNew<Deck>();
  long len = sdcard::size(LAYOUT_FILE);
  FILE* f = d && len == (long)(sizeof(sdlogic::BlobHead) + sizeof(Deck)) ? sdcard::open(LAYOUT_FILE, "rb") : nullptr;
  bool ok = false;
  if (f) {
    sdlogic::BlobHead h;
    ok = fread(&h, 1, sizeof h, f) == sizeof h && sdlogic::blobHeadOk(h, BLOB_DECK, sizeof(Deck)) &&
         fread(d, 1, sizeof *d, f) == sizeof *d && sdlogic::blobBodyOk(h, d) && d->rev == h.rev &&
         d->nPages <= core2::DECK_MAX_PAGES;
    fclose(f);
  }
  bool took = false;
  if (ok) {
    portENTER_CRITICAL(&g_mux);
    if (!g_have) {
      memcpy(deckBuf(), d, sizeof *d);
      g_have = true;
      g_fromCard = true;
      g_changes++;
      took = true;
    }
    portEXIT_CRITICAL(&g_mux);
  }
  if (took) {
    LOGI(MOD, "pages from the card: %u (rev %lu), %lu ms", (unsigned)d->nPages, (unsigned long)d->rev,
         (unsigned long)(millis() - t0));
    {
      std::lock_guard<DeckMutex> g(g_imx);
      imgStore();
    }
    int order[core2::DECK_MAX_PAGES + 1];
    int sh = g_shown < d->nPages ? g_shown : 0;
    order[0] = sh;
    int n = 1 + sdlogic::prefetchOrder(sh, d->nPages, order + 1, core2::DECK_MAX_PAGES);
    for (int k = 0; k < n; k++) {
      int p = order[k];
      int got = 0;
      for (int t = 0; t < d->pages[p].n; t++) {
        const Tile& tl = d->pages[p].tiles[t];
        if (tl.gap) continue;
        if (!g_fromCard) break;   // ZIGMon's layout came meanwhile: its pictures come from it
        if (picLoad(p, t, d->rev, tl.id)) { got++; g_cardPics++; }
      }
      if (got) {
        portENTER_CRITICAL(&g_mux);
        g_changes++;
        portEXIT_CRITICAL(&g_mux);
      }
    }
    g_cardLoadMs = millis() - t0;
    LOGI(MOD, "%lu tile pictures from the card in %lu ms", (unsigned long)g_cardPics, (unsigned long)g_cardLoadMs);
  }
  if (d) bigFree(d);
}
void cardLoadDrop(void*) { g_loadWant = true; }   // the card went away meanwhile: tried again once it is back

// (1.4.0) a page whose pictures left PSRAM (spilled to the card): read back, on the screen's task, before it is drawn
void pageBack(int page) {
  int miss[core2::DECK_MAX_TILES];
  int n;
  uint32_t rev;
  {
    std::lock_guard<DeckMutex> g(g_imx);
    if (!g_img) return;
    g_img->shown(page);
    n = g_img->missing(page, miss, core2::DECK_MAX_TILES);
  }
  if (!n) return;
  sdcard::Hold h;
  if (!h.ok()) return;
  char id[core2::DECK_ID];
  for (int i = 0; i < n; i++) {
    portENTER_CRITICAL(&g_mux);
    bool okT = page < g_deck->nPages && miss[i] < g_deck->pages[page].n;
    if (okT) memcpy(id, g_deck->pages[page].tiles[miss[i]].id, sizeof id);
    rev = g_deck->rev;
    portEXIT_CRITICAL(&g_mux);
    if (okT) picLoad(page, miss[i], rev, id);
  }
}
#endif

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
      t.longPress = !t.hold && (to["long"] | false);   // (1.16.3)
      t.ro = to["ro"] | false;   // (1.15.3) shows only: the HAT's cursor passes it by, a press runs nothing
      // (1.15.4) "-": an empty slot keeping the grid's positions (never selected, pressed or drawn); the tile's look
      t.gap = core2::isGapId(t.id);
      if (t.gap) { t.ro = true; t.hold = t.longPress = false; t.label[0] = t.icon[0] = t.value[0] = 0; }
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
  const char* version() const override { return "1.4.0"; }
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
#if GW_WITH_SDCARD
    sdcard::want(sdcard::U_DECK, true);   // (1.4.0) the cache: the layout and the pictures back at once
    g_loadWant = true;
    loadAt_ = millis();
#endif
    return true;
  }
  bool stop() override {
    g_on = false;
    g_changes++;
#if GW_WITH_SDCARD
    sdcard::want(sdcard::U_DECK, false);
    g_loadWant = false;
#endif
    return true;
  }
#if GW_WITH_SDCARD
  // (1.4.0) once the card is mounted (it may take a moment after the start): the cache read back, once; the store
  // told whether the card holds what leaves PSRAM
  void loop() override {
    bool m = sdcard::mounted();
    if (m != spillSeen_) {
      spillSeen_ = m;
      std::lock_guard<DeckMutex> g(g_imx);
      if (g_img) g_img->spill(m);
    }
    if (!g_loadWant || !m) {
      if (g_loadWant && millis() - loadAt_ > 30000) g_loadWant = false;   // no card came: as without one
      return;
    }
    g_loadWant = false;
    if (g_have) return;   // ZIGMon's layout came first
    sdcard::post(cardLoad, nullptr, cardLoadDrop);
  }
#endif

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
    else snprintf(t, sizeof t, "%u page%s from %s (rev %lu)", (unsigned)deckBuf()->nPages,
                  deckBuf()->nPages == 1 ? "" : "s", g_fromCard ? "the card" : "ZIGMon", (unsigned long)deckBuf()->rev);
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
      imgStatus(out["img"].to<JsonObject>());   // (1.15.5) the tiles' pictures from ZIGMon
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
          if (t.longPress) to["long"] = true;   // (1.16.3)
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
      imgStatus(out["img"].to<JsonObject>(), true);   // (1.15.5); (1.4.0) the pictures held
      if (g_fromCard) out["from_card"] = true;          // (1.4.0) ZIGMon has not sent a layout since the start
      return 200;
    }
    if (!post) { err = "POST"; return 405; }
    if (!strcmp(call, "image")) return imageCall(in, out, err);   // (1.15.5)
    if (!deckBuf()) { err = "no memory for the deck"; return 503; }
    if (!strcmp(call, "layout")) {
      Deck* d = bigNew<Deck>();
      if (!d) { err = "no memory for the deck"; return 503; }
      if (!parseLayout(in, *d, err)) { bigFree(d); return 400; }
      {
        // (1.15.5) a new layout: the pictures were for the old one's tiles - ZIGMon sends them again
        std::lock_guard<DeckMutex> g(g_imx);
        if (imgStore()) imgStore()->clearAll();
      }
      portENTER_CRITICAL(&g_mux);
      memcpy(deckBuf(), d, sizeof *d);
      g_have = true;
      g_fromCard = false;
      g_changes++;
      portEXIT_CRITICAL(&g_mux);
      LOGI(MOD, "pages from ZIGMon: %u (rev %lu)", (unsigned)d->nPages, (unsigned long)d->rev);
      out["ok"] = true;
      out["rev"] = d->rev;
      // (1.4.0) onto the card, once (the job owns the copy): the next start shows it at once
      if (sdcard::mounted()) {
        LayoutJob* j = (LayoutJob*)bigAlloc(sizeof(LayoutJob));
        if (j) {
          memcpy(&j->d, d, sizeof *d);
          sdcard::post(layoutWrite, j, freeJob);
        }
      }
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
  // (1.15.5) what the pictures take: how many tiles have one, their memory and the most there is
  static void imgStatus(JsonObject o, bool heldToo = false) {
    std::lock_guard<DeckMutex> g(g_imx);
    deckimg::Store* st = imgStore();
    o["fmt"].to<JsonArray>().add("rgb565le");
    o["fmt"].as<JsonArray>().add("rgb565le-rle");
    o["tiles"] = st ? st->count() : 0;
    o["kb"] = st ? (uint32_t)(st->bytes() / 1024) : 0;
#if GW_IS_LINUX
    o["max_kb"] = (uint32_t)(IMG_BUDGET / 1024);
#else
    o["max_kb"] = (uint32_t)(imgBudget() / 1024);
#endif
    o["in"] = g_imgsIn;
    o["sha"] = true;   // (1.4.0) an image piece may carry "sha": ZIGMon's SHA-256 of the key, listed in "held"
    if (sdcard::mounted() || g_cardPics) {
      JsonObject c = o["card"].to<JsonObject>();
      c["mounted"] = sdcard::mounted();
      c["loaded"] = g_cardPics;
      c["load_ms"] = g_cardLoadMs;
      c["spilled"] = st ? st->spilledCount() : 0;
    }
    if (heldToo && st) {   // (1.4.0) [page, tile, sha, w, h] of every picture held (in PSRAM or on the card)
      JsonArray a = o["held"].to<JsonArray>();
      st->held([&](const deckimg::Held& h) {
        JsonArray e = a.add<JsonArray>();
        e.add(h.page);
        e.add(h.tile);
        e.add(String(h.sha));
        e.add(h.w);
        e.add(h.h);
      });
    }
  }

  // (1.15.5, PROTOCOL.md 25.4) POST image: {rev, page, tile, id, img, w, h, y, rows, fmt, data} - rows of a tile's
  // picture; or {rev, page, tile, clear: true} - the tile drawn its own way again.
  static int imageCall(JsonObjectConst in, JsonObject out, String& err) {
    long rev = -1, page = -1, tile = -1;
    if (!jsonLong(in["rev"], &rev) || !jsonLong(in["page"], &page) || !jsonLong(in["tile"], &tile)) {
      err = "rev, page, tile: numbers";
      return 400;
    }
    const char* id = in["id"] | "";
    {
      // only for a tile of the layout shown, at that place: else ZIGMon sends the layout first
      bool match = false;
      portENTER_CRITICAL(&g_mux);
      Deck* d = deckBuf();
      if (g_have && d && (uint32_t)rev == d->rev && page >= 0 && page < d->nPages && tile >= 0 && tile < d->pages[page].n)
        match = in["clear"] == true || !strcmp(d->pages[page].tiles[tile].id, id);
      portEXIT_CRITICAL(&g_mux);
      if (!match) {
        err = "not a tile of the layout shown (send the layout first)";
        return 409;
      }
    }
    if (in["clear"] == true) {
      if (sdcard::mounted()) {   // (1.4.0) its file goes too
        ClearJob* j = (ClearJob*)bigAlloc(sizeof(ClearJob));
        if (j) {
          j->page = (int)page;
          j->tile = (int)tile;
          sdcard::post(picRemove, j, freeJob);
        }
      }
      std::lock_guard<DeckMutex> g(g_imx);
      if (imgStore()) imgStore()->clear((int)page, (int)tile);
      portENTER_CRITICAL(&g_mux);
      g_changes++;
      portEXIT_CRITICAL(&g_mux);
      out["ok"] = true;
      return 200;
    }
    long img = 0, w = 0, h = 0, y = 0, rows = 0;
    if (!jsonLong(in["img"], &img) || !jsonLong(in["w"], &w) || !jsonLong(in["h"], &h) || !jsonLong(in["y"], &y) ||
        !jsonLong(in["rows"], &rows)) {
      err = "img, w, h, y, rows: numbers";
      return 400;
    }
    deckimg::Fmt fmt = deckimg::fmtOf(in["fmt"] | "rgb565le");
    const char* b64 = in["data"] | "";
    size_t n = strlen(b64);
    size_t cap = n / 4 * 3 + 3;
    uint8_t* bin = (uint8_t*)bigAlloc(cap);
    if (!bin) { err = "no memory for the rows"; return 503; }
    size_t len = 0;
    if (!backup::b64Decode(b64, n, bin, cap, &len)) {
      bigFree(bin);
      err = "data: base64";
      return 400;
    }
    const char* why = "";
    bool done = false;
    int st;
    const char* sha = in["sha"] | "";   // (1.4.0) ZIGMon's SHA of the key: kept, listed in the status' img.held
    if (*sha && !sdlogic::validSha(sha)) { bigFree(bin); err = "sha: hex"; return 400; }
    PicJob* job = nullptr;
    {
      std::lock_guard<DeckMutex> g(g_imx);
      deckimg::Store* s = imgStore();
      st = s ? s->put((int)page, (int)tile, id, (uint32_t)img, (int)w, (int)h, (int)y, (int)rows, fmt, bin, len, &why, &done, sha)
             : 507;
      if (!s) why = "no memory for the pictures";
      // (1.4.0) a whole picture: a copy onto the card, once (written by the card's task, then marked as held there)
      if (!st && done && sdcard::mounted()) {
        size_t nb = (size_t)w * (size_t)h * 2;
        job = (PicJob*)bigAlloc(sizeof(PicJob));
        uint16_t* px = job ? (uint16_t*)bigAlloc(nb) : nullptr;
        const deckimg::Image* im = px ? s->image((int)page, (int)tile, id) : nullptr;
        if (im) {
          memcpy(px, im->px, nb);
          job->px = px;
          sdlogic::PicHead& hd = job->h;
          hd.magic = sdlogic::PIC_MAGIC;
          hd.ver = sdlogic::CACHE_VER;
          hd.page = (uint8_t)page;
          hd.tile = (uint8_t)tile;
          hd.w = (uint16_t)w;
          hd.h = (uint16_t)h;
          hd.rev = (uint32_t)rev;
          hd.img = (uint32_t)img;
          hd.crc = sdlogic::crc32(px, nb);
          strncpy(hd.id, id, sizeof hd.id - 1);
          strncpy(hd.sha, sha, sizeof hd.sha - 1);
        } else {
          if (px) bigFree(px);
          if (job) bigFree(job);
          job = nullptr;
        }
      }
    }
    if (job) sdcard::post(picWrite, job, picDrop);
    bigFree(bin);
    if (st) {
      err = why;
      return st;
    }
    if (done) {
      g_imgsIn++;
      portENTER_CRITICAL(&g_mux);
      g_changes++;
      portEXIT_CRITICAL(&g_mux);
    }
    out["ok"] = true;
    out["done"] = done;
    return 200;
  }

  void entState(JsonObject o) {
    o["value"] = g_presses;
    o["available"] = (bool)g_on;
  }
  uint32_t loadAt_ = 0;
  bool spillSeen_ = false;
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
// (1.4.0) the layout's revision when it came from the card (ZIGMon has not sent one since the start), else 0
uint32_t cardRev() { return g_fromCard && g_have && g_deck ? g_deck->rev : 0; }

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

bool tileLong(int page, int tile) {
  if (page < 0 || page >= pages() || tile < 0 || tile >= g_deck->pages[page].n) return false;
  return g_deck->pages[page].tiles[tile].longPress;
}

bool tileHold(int page, int tile) {
  if (page < 0 || page >= pages() || tile < 0 || tile >= g_deck->pages[page].n) return false;
  return g_deck->pages[page].tiles[tile].hold;
}

bool press(int page, int tile, bool held) {
  if (page < 0 || page >= pages() || tile < 0 || tile >= g_deck->pages[page].n) return false;
  char json[96];
  portENTER_CRITICAL(&g_mux);
  Tile& t = g_deck->pages[page].tiles[tile];
  if (!core2::tileRuns(t)) {   // (1.15.3) a reading or a status, (1.15.4) an empty slot: nothing to run, nothing sent
    portEXIT_CRITICAL(&g_mux);
    return false;
  }
  // (1.16.3) "held": a long press of a tile that has one (ZIGMon runs its timer)
  snprintf(json, sizeof json, "{\"tile\":\"%s\",\"rev\":%lu%s}", t.id, (unsigned long)g_deck->rev,
           held && t.longPress ? ",\"held\":1" : "");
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

// (1.15.5) a tile's picture from ZIGMon, under its lock: fn(image, ctx) when there is one for the tile shown there
bool withImage(int page, int tile, void (*fn)(const deckimg::Image&, void*), void* ctx) {
  if (page < 0 || page >= pages() || tile < 0) return false;
  char id[core2::DECK_ID];
  portENTER_CRITICAL(&g_mux);
  bool in = tile < g_deck->pages[page].n && !g_deck->pages[page].tiles[tile].gap;
  if (in) memcpy(id, g_deck->pages[page].tiles[tile].id, sizeof id);
  portEXIT_CRITICAL(&g_mux);
  if (!in) return false;
  std::lock_guard<DeckMutex> g(g_imx);
  const deckimg::Image* im = g_img ? g_img->image(page, tile, id) : nullptr;
  if (!im) return false;
  fn(*im, ctx);
  return true;
}

#if GW_WITH_SCREEN
void draw(m5gfx::M5Canvas& c, int page, int pressed, int holdPct) {
  if (page < 0 || page >= pages()) return;
#if GW_WITH_SDCARD
  if (page != g_shown) {   // (1.4.0) a page switch: its pictures back from the card if they had left PSRAM
    g_shown = page;
    pageBack(page);
  }
#endif
  static Page snap;   // the screen's task only: a copy, so a push mid-draw does not tear it
  portENTER_CRITICAL(&g_mux);
  memcpy(&snap, &g_deck->pages[page], sizeof snap);
  portEXIT_CRITICAL(&g_mux);
  for (int i = 0; i < snap.n; i++) {
    core2::Rect r = core2::tileRect(snap.cols, snap.rows, i);
    const Tile& t = snap.tiles[i];
    if (t.gap) continue;   // (1.15.4) an empty slot: nothing drawn
    // (1.15.5) the Stream Deck key ZIGMon drew for it, when it sent one; the press and its hold ring on top
    struct Ctx { m5gfx::M5Canvas* c; core2::Rect r; } cx{&c, r};
    if (withImage(page, i, [](const deckimg::Image& im, void* p) {
          Ctx* k = (Ctx*)p;
          deckimg::blit(im, k->r.x, k->r.y, k->r.w, k->r.h, [k](int x, int y, uint16_t v) { k->c->drawPixel(x, y, v); });
        }, &cx)) {
      screen::drawTileOver(c, r, i == pressed, i == pressed ? holdPct : 0, t.hold);
      continue;
    }
    screen::drawTile(c, r, t.label, t.icon, t.value, t.state, i == pressed, i == pressed ? holdPct : 0, t.hold, t.style,
                     t.haveAccent, t.accent, t.ro);
  }
}
#endif

}  // namespace deck
}  // namespace gw
