// ZIGMon ESP32 Gateway - (1.14.0) the screen module: the M5Stack Core2's display and touch panel.
//
// Pages, chosen with the three touch buttons under the display (previous / home / next) or a swipe: Home (the clock,
// the gateway's name, its address and Wi-Fi, ZIGMon paired and seen, the modules that warn), the deck's pages (when
// the deck module runs, mod_deck.h), ZIGMon's screens (PROTOCOL.md 26: laid out in ZIGMon, pushed to POST
// /zigmon/v1/m/screen/screens, their values to .../values; a tap on a widget runs its item, a hold for one that asks
// it, X / Y in the top row, the edge arrows or a swipe change the screen), Audio (what plays, the volume, stop, the
// Bluetooth speaker, the sound level, when the audio module runs) and Gateway (firmware, an update's progress, memory,
// the battery); which of them and in which order is the setting "screens". Identify flashes it. The backlight dims
// after a while untouched and wakes on a touch; silent mode can turn it off. Drawn into a sprite in PSRAM and pushed
// whole, only when something on it changed (at most 10 times a second), from loop().
//
// (1.4.0, PROTOCOL.md 26.5) The screen lock with a PIN (core2_pinlock.h): off by default; the switch "Lock with a PIN"
// and a PIN set on the display (the Gateway page's "Screen lock" button, or a long press on the Home page's clock).
// Once the display dims or goes dark it locks: the clock only, a tap opens the keypad, nothing else runs - no tile,
// widget, X / Y, swipe, page change or button under the display. Only a salted hash of the PIN is kept (NVS); the
// gateway's web page shows the lock and may switch it off or remove the PIN, never sees it.
#include "gw_config.h"
#if GW_WITH_SCREEN

#include <Arduino.h>
#include <ArduinoJson.h>
#include <M5GFX.h>
#include <Preferences.h>
#include <stdlib.h>
#include <time.h>

#include <atomic>
#include <mutex>

#include "core2_logic.h"
#include "core2_pinlock.h"
#include "core_config.h"
#include "core_core2.h"
#include "core_events.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_module.h"
#include "core_net.h"
#include "core_ota.h"
#include "core_registry.h"
#include "core_signal.h"
#include "core_silent.h"
#include "core_sys.h"
#include "core_util.h"
#include "irrf_common.h"
#include "core_https.h"
#include "mod_deck.h"
#include "mod_screen.h"
#include "pirate_screens.h"
#include "screen_draw.h"
#include "screen_surface.h"

namespace gw {
Module* screenModule();

namespace {

using namespace screen;
using irrf::jsonLong;
const char* const MOD = "screen";
const char* const NVS = "m_screen";

struct Set {
  uint8_t brightness = 60;    // %
  uint16_t dimS = 60;         // 0 = never
  uint8_t dimLevel = 10;      // % while dimmed
  bool offSilent = true;      // the backlight off while silent mode is on
  bool buzz = true;           // a short buzz on a touch
  core2::ScrList screens = core2::scrDefault();   // (PROTOCOL.md 26) which pages, in which order
};

// What the pages show, gathered under the gateway lock once a second.
struct Snap {
  char name[41];
  char ip[20];
  int rssi;
  bool wifi;
  bool paired;
  bool zigmonSeen;
  char zigmonName[33];
  int warn, crit;             // modules whose overview warns / is critical
  char clock[8];
  char date[24];
  char fw[16];
  char otaState[16];
  int otaPct;
  uint32_t intFree, intTotal, psFree, psTotal;
  uint16_t battMv;
  int battPct;
  bool charging;
  bool audio;                 // the audio module runs
  char audioState[16];
  char audioPeer[33];
  char audioTitle[40];
  bool playing;
  int volume;
  int levelDb;
  bool silent;
  uint32_t idLeft;
};

enum PageKind : uint8_t { P_HOME, P_DECK, P_AUDIO, P_GATEWAY, P_ZIGMON };

class Screen : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Screen"; }
  const char* version() const override { return "1.4.0"; }
  const char* icon() const override { return "monitor"; }
  const char* description() const override {
    return "The M5Stack Core2's display and touch panel: the clock, the gateway's state, the deck's tiles, the screens "
           "laid out in ZIGMon (tap a widget to run its item), the audio and an update's progress. The three buttons "
           "under the display: previous, home, next (or swipe). A PIN can lock it once the display sleeps.";
  }
  bool enabledByDefault() const override { return true; }

  void begin() override {
    Preferences p;
    if (p.begin(NVS, true)) {
      set_.brightness = p.getUChar("bri", 60);
      set_.dimS = p.getUShort("dim", 60);
      set_.dimLevel = p.getUChar("diml", 10);
      set_.offSilent = p.getBool("offs", true);
      set_.buzz = p.getBool("buzz", true);
      char sc[96];
      if (p.getString("scr", sc, sizeof sc) > 0) core2::scrParse(sc, &set_.screens);
      // (1.4.0) the screen lock: the switch, the PIN's salt and hash, the wrong tries in a row
      std::lock_guard<std::mutex> g(pmx_);
      lock_.on = p.getBool("pin_on", false);
      lock_.have = p.getBytesLength("pin_s") == core2lock::SALT_LEN && p.getBytesLength("pin_h") == core2lock::HASH_LEN &&
                   p.getBytes("pin_s", lock_.salt, core2lock::SALT_LEN) == core2lock::SALT_LEN &&
                   p.getBytes("pin_h", lock_.hash, core2lock::HASH_LEN) == core2lock::HASH_LEN;
      if (!lock_.have) lock_.on = false;   // (a restore without its secrets: no PIN, so no lock)
      lock_.fails = p.getUChar("pin_f", 0);
      p.end();
    }
    std::lock_guard<std::mutex> g(pmx_);
    lock_.boot(millis());
    if (lock_.engaged()) LOGI(MOD, "screen PIN lock on: locked until the PIN is entered");
  }
  bool start() override {
    if (!core2hw::ready()) return false;
    if (!canvas_) {
      canvas_ = new M5Canvas(&core2hw::display());
      canvas_->setPsram(true);
      canvas_->setColorDepth(16);
      if (!canvas_->createSprite(core2::SCREEN_W, core2::SCREEN_H)) {
        LOGW(MOD, "no memory for the screen's buffer");
        delete canvas_;
        canvas_ = nullptr;
        return false;
      }
    }
    touchedAt_ = millis();
    dirty_ = true;
    return true;
  }
  bool stop() override {
    core2hw::backlight(0);
    return true;
  }

  void loop() override {
    if (!enabled() || !canvas_) return;
    uint32_t now = millis();
    if (now - lastTick_ < 100) return;
    lastTick_ = now;
    handleTouch(now);
    if (now - lastSnap_ >= 1000 || dirty_) {
      lastSnap_ = now;
      gather();
    }
    applyBacklight(now);
    uint32_t dc = deck::changes();
    if (dc != deckSeen_) {
      deckSeen_ = dc;
      dirty_ = true;
    }
    if (snap_.idLeft) dirty_ = true;   // identify flashes
    if (layChanges_.load() != laySeen_) {   // (PROTOCOL.md 26) new screens or values from ZIGMon
      laySeen_ = layChanges_.load();
      dirty_ = true;
    }
    if (zLive_ && now - lastDraw_ >= 1000) dirty_ = true;   // a clock or a countdown on the screen shown
    {   // (1.4.0) the lock's pages: a shake, a countdown, a message that ends
      std::lock_guard<std::mutex> g(pmx_);
      if (lock_.overlay() && (lock_.shakeOn(now) || now - lastDraw_ >= 1000)) dirty_ = true;
    }
    if (dirty_ && lit_) {
      dirty_ = false;
      zLive_ = false;
      lastDraw_ = now;
      draw();
    }
  }

  // ---- entities: none of its own (the screen shows, it measures nothing) --------------------------------------
  void describe(JsonArray) override {}
  void state(JsonObject) override {}
  bool stateOf(const char*, JsonObject) override { return false; }
  CommandResult command(const char*, const char*, JsonObjectConst) override {
    return CommandResult::fail(404, "unknown entity");
  }
  void overview(JsonObject out) override {
    char t[64];
    bool pin;
    {
      std::lock_guard<std::mutex> g(pmx_);
      pin = lock_.engaged();
    }
    snprintf(t, sizeof t, "%s, backlight %u%%%s%s", core2hw::ready() ? "on" : "no display found",
             (unsigned)set_.brightness, set_.dimS ? "" : ", never dims", pin ? ", PIN lock on" : "");
    out["text"] = t;
    out["level"] = core2hw::ready() ? "ok" : "warn";
  }

  // (PROTOCOL.md 26) ZIGMon's screens: POST screens, POST values, GET status. The two POSTs come with their body
  // parsed outside the gateway's lock (zigmonBig: up to 64 KB, read into PSRAM by api_zigmon.cpp)
  int zigmonCall(const char* call, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(call, "status")) {
      std::lock_guard<std::mutex> g(lmx_);
      out["have"] = layHave_;
      out["rev"] = layHave_ ? lay_->rev : 0;
      out["screens"] = layHave_ ? lay_->n : 0;
      uint8_t v[pscr::MAX_SCREENS];
      out["showing"] = layHave_ ? pscr::visibleList(*lay_, localMinute(), v) : 0;
      out["presses"] = zPresses_;
      out["shown"] = core2::scrHas(set_.screens, core2::SK_ZIGMON);   // "zigmon" in the list of pages
      out["w"] = core2::SCREEN_W;
      out["h"] = core2::SCREEN_H;
      {
        std::lock_guard<std::mutex> pg(pmx_);
        out["pin_lock"] = lock_.engaged();   // (1.4.0) on or off only: never the PIN
      }
      if (layHave_) pscr::summary(*lay_, out["list"].to<JsonArray>());
      return 200;
    }
    if (!post) { err = "POST"; return 405; }
    if (!strcmp(call, "screens")) {
      pscr::Layout* l = (pscr::Layout*)bigAlloc(sizeof(pscr::Layout));   // ~250 KB: PSRAM
      if (!l) { err = "no memory for the screens"; return 503; }
      if (!pscr::parseLayout(in, l, err)) { bigFree(l); return 400; }
      pscr::Layout* old;
      {
        std::lock_guard<std::mutex> g(lmx_);
        old = lay_;
        lay_ = l;
        layHave_ = true;
        layChanges_++;
      }
      bigFree(old);
      LOGI(MOD, "screens from ZIGMon: %u (rev %lu)", (unsigned)l->n, (unsigned long)l->rev);
      out["ok"] = true;
      out["rev"] = l->rev;
      return 200;
    }
    if (!strcmp(call, "values")) {
      if (in["widgets"].isNull() || !in["widgets"].is<JsonArrayConst>()) { err = "widgets: a list"; return 400; }
      std::lock_guard<std::mutex> g(lmx_);
      if (!layHave_) { err = "no screens yet: send them first"; return 409; }
      out["ok"] = true;
      out["updated"] = pscr::applyValues(in, lay_);
      layChanges_++;
      return 200;
    }
    err = "not found";
    return 404;
  }
  // the gateway's own page: the screens' status (GET /api/m/screen/x/screens_status), a layout tried by hand
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "screens") || !strcmp(nm, "values")) return zigmonCall(nm, post, in, out, err);
    if (!strcmp(nm, "screens_status")) return zigmonCall("status", false, in, out, err);
    // (1.4.0) the screen lock: whether a PIN is set and the lock on (never the PIN), and its removal by an administrator
    if (!strcmp(nm, "pin_status")) {
      std::lock_guard<std::mutex> g(pmx_);
      pinStatus(out);
      return 200;
    }
    if (!strcmp(nm, "pin_remove")) {
      if (!post) { err = "POST"; return 405; }
      std::lock_guard<std::mutex> g(pmx_);
      bool had = lock_.have;
      lock_.webRemove();
      persist();
      dirty_ = true;
      if (had) LOGW(MOD, "screen PIN lock removed by web UI");
      out["ok"] = true;
      out["removed"] = had;
      pinStatus(out);
      return 200;
    }
    err = "not found";
    return 404;
  }

  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    numF(f, "brightness", "Brightness", 5, 100, "%", "The backlight while the screen is in use");
    numF(f, "dim_after_s", "Dim after", 0, 3600, "s", "Untouched this long, the backlight dims (0 = never); a touch wakes it");
    numF(f, "dim_level", "Dimmed brightness", 0, 50, "%", "The backlight while dimmed (0 = off)");
    flagF(f, "off_in_silent", "Off in silent mode", "The backlight off while silent mode is on (a touch shows it for a while)");
    flagF(f, "buzz", "Buzz on a touch", "A short buzz of the vibration motor when a button or a tile is pressed");
    JsonObject sc = f.add<JsonObject>();
    sc["key"] = "screens"; sc["label"] = "Screens"; sc["type"] = "text"; sc["max_len"] = 60;
    sc["help"] = "Which pages, in their order, by name: home, deck (all its pages), zigmon (the screens laid out in "
                 "ZIGMon), audio (while the audio module runs), gateway. Example: home,deck,zigmon,audio,gateway";
    flagF(f, "pin_lock", "Lock with a PIN",
          "Once the display dims or goes dark, a PIN typed on it unlocks the touch screen. The PIN is set on the display "
          "(Gateway page, Screen lock); switching on here needs one set there. Off keeps the PIN for later.");
  }
  void settingsGet(JsonObject v) override {
    v["brightness"] = set_.brightness;
    v["dim_after_s"] = set_.dimS;
    v["dim_level"] = set_.dimLevel;
    v["off_in_silent"] = set_.offSilent;
    v["buzz"] = set_.buzz;
    char sc[64];
    core2::scrText(set_.screens, sc, sizeof sc);
    v["screens"] = sc;
    std::lock_guard<std::mutex> g(pmx_);
    v["pin_lock"] = lock_.on;
  }
  bool settingsSet(JsonObjectConst in, String& err) override {
    Set s = set_;
    long n;
    if (!in["brightness"].isNull()) {
      if (!jsonLong(in["brightness"], &n) || n < 5 || n > 100) { err = "brightness: 5 to 100"; return false; }
      s.brightness = (uint8_t)n;
    }
    if (!in["dim_after_s"].isNull()) {
      if (!jsonLong(in["dim_after_s"], &n) || n < 0 || n > 3600) { err = "dim_after_s: 0 to 3600"; return false; }
      s.dimS = (uint16_t)n;
    }
    if (!in["dim_level"].isNull()) {
      if (!jsonLong(in["dim_level"], &n) || n < 0 || n > 50) { err = "dim_level: 0 to 50"; return false; }
      s.dimLevel = (uint8_t)n;
    }
    if (!in["off_in_silent"].isNull()) {
      if (!in["off_in_silent"].is<bool>()) { err = "off_in_silent: true or false"; return false; }
      s.offSilent = in["off_in_silent"].as<bool>();
    }
    if (!in["buzz"].isNull()) {
      if (!in["buzz"].is<bool>()) { err = "buzz: true or false"; return false; }
      s.buzz = in["buzz"].as<bool>();
    }
    if (!in["screens"].isNull()) {
      core2::ScrList l;
      if (!in["screens"].is<const char*>() || !core2::scrParse(in["screens"].as<const char*>(), &l)) {
        err = "screens: names from home, deck, zigmon, audio, gateway, each once (comma between)";
        return false;
      }
      s.screens = l;
    }
    // (1.4.0) the lock's switch: off at any time (no PIN asked: the administrator's), on only with a PIN set
    int pinOn = -1;
    if (!in["pin_lock"].isNull()) {
      if (!in["pin_lock"].is<bool>()) { err = "pin_lock: true or false"; return false; }
      pinOn = in["pin_lock"].as<bool>() ? 1 : 0;
      std::lock_guard<std::mutex> g(pmx_);
      if (pinOn == 1 && !lock_.have) {
        err = "pin_lock: set a PIN on the display first (its Gateway page, Screen lock)";
        return false;
      }
    }
    char sc[64];
    core2::scrText(s.screens, sc, sizeof sc);
    Preferences p;
    if (!p.begin(NVS, false)) { err = "NVS refused"; return false; }
    p.putUChar("bri", s.brightness);
    p.putUShort("dim", s.dimS);
    p.putUChar("diml", s.dimLevel);
    p.putBool("offs", s.offSilent);
    p.putBool("buzz", s.buzz);
    p.putString("scr", sc);
    p.end();
    if (pinOn >= 0) {
      std::lock_guard<std::mutex> g(pmx_);
      bool was = lock_.on;
      lock_.webSetOn(pinOn == 1);
      persist();
      if (was != lock_.on) LOGI(MOD, "screen PIN lock switched %s by web UI", lock_.on ? "on" : "off");
    }
    // a new list of pages starts at its first one
    if (s.screens.n != set_.screens.n || memcmp(s.screens.kind, set_.screens.kind, s.screens.n) != 0) page_ = 0;
    set_ = s;
    touchedAt_ = millis();
    lastLevel_ = 255;   // applied again
    dirty_ = true;
    return true;
  }

 private:
  static void numF(JsonArray f, const char* k, const char* l, long mn, long mx, const char* unit, const char* h) {
    JsonObject o = f.add<JsonObject>();
    o["key"] = k; o["label"] = l; o["type"] = "number"; o["min"] = mn; o["max"] = mx; o["help"] = h;
    if (unit) o["unit"] = unit;
  }
  static void flagF(JsonArray f, const char* k, const char* l, const char* h) {
    JsonObject o = f.add<JsonObject>();
    o["key"] = k; o["label"] = l; o["type"] = "bool"; o["help"] = h;
  }

  // ---- pages --------------------------------------------------------------------------------------------------
  // (PROTOCOL.md 26) the pages of the list "screens": the deck's and ZIGMon's as many as there are now
  int nPages() const { return core2::scrPages(set_.screens, snap_.audio, deck::pages(), zPages()); }
  PageKind kindOf(int page, int* index) const {
    core2::ScrRef r = core2::scrPageAt(set_.screens, page, snap_.audio, deck::pages(), zPages());
    *index = r.index;
    switch (r.kind) {
      case core2::SK_DECK: return P_DECK;
      case core2::SK_ZIGMON: return P_ZIGMON;
      case core2::SK_AUDIO: return P_AUDIO;
      case core2::SK_GATEWAY: return P_GATEWAY;
      default: return P_HOME;
    }
  }

  // ---- (PROTOCOL.md 26) ZIGMon's screens ---------------------------------------------------------------------
  static int localMinute() {
    if (!clockSet()) return 0;
    time_t t = (time_t)nowUnix();
    struct tm lt;
    localtime_r(&t, &lt);
    return lt.tm_hour * 60 + lt.tm_min;
  }
  // how many show now (0 without a layout, or when "zigmon" is not in the list of pages)
  int zPages() const {
    if (!core2::scrHas(set_.screens, core2::SK_ZIGMON)) return 0;
    std::lock_guard<std::mutex> g(lmx_);
    if (!layHave_) return 0;
    uint8_t v[pscr::MAX_SCREENS];
    return pscr::visibleList(*lay_, localMinute(), v);
  }
  // which screen the k-th showing one is (-1: none); lmx_ held
  int screenIndex(int k) const {
    if (!layHave_) return -1;
    uint8_t v[pscr::MAX_SCREENS];
    int n = pscr::visibleList(*lay_, localMinute(), v);
    return k >= 0 && k < n ? v[k] : -1;
  }
  // what a finger at (x, y) is on, on the k-th screen showing; hold: it asks a hold
  int zHit(int k, int x, int y, bool* hold) const {
    std::lock_guard<std::mutex> g(lmx_);
    int i = screenIndex(k);
    if (i < 0) return pscr::HIT_NONE;
    const pscr::Screen& s = lay_->screens[i];
    int h = pscr::hitAt(pscr::geoFor(core2::SCREEN_W, core2::SCREEN_H), s, x, y);
    if (hold) {
      bool hd = false;
      *hold = pscr::hitRun(s, h, nullptr, &hd) && hd;
    }
    return h;
  }
  // a tap (or a hold, held) on what runs: the event "screen_press" to ZIGMon, which runs the item with the deck's
  // grants for this gateway (as the Pi's X / Y: "pirate_press")
  bool screenPress(int k, int hit, bool held) {
    char json[200];
    {
      std::lock_guard<std::mutex> g(lmx_);
      int i = screenIndex(k);
      if (i < 0) return false;
      const pscr::Screen& s = lay_->screens[i];
      const char* run = nullptr;
      if (!pscr::hitRun(s, hit, &run, nullptr)) return false;
      if (hit >= 0)
        snprintf(json, sizeof json, "{\"screen\":\"%s\",\"widget\":\"%s\",\"run\":\"%s\",\"rev\":%lu,\"held_ms\":%u}", s.id,
                 s.widgets[hit].id, run, (unsigned long)lay_->rev, held ? (unsigned)core2::HOLD_MS : 0u);
      else
        snprintf(json, sizeof json, "{\"screen\":\"%s\",\"button\":\"%c\",\"run\":\"%s\",\"rev\":%lu,\"held_ms\":%u}", s.id,
                 hit == pscr::HIT_X ? 'x' : 'y', run, (unsigned long)lay_->rev, held ? (unsigned)core2::HOLD_MS : 0u);
    }
    Guard g;
    zPresses_++;
    events::emitGateway("screen_press", json);
    return true;
  }
  void zigmonPage(M5Canvas& c, int k) {
    if (!zScr_) zScr_ = (pscr::Screen*)bigAlloc(sizeof(pscr::Screen));   // ~10 KB, PSRAM: drawn from a copy
    if (!zScr_) return;
    bool have = false;
    {
      std::lock_guard<std::mutex> g(lmx_);
      int i = screenIndex(k);
      if (i >= 0) { *zScr_ = lay_->screens[i]; have = true; }
    }
    if (!have) return;
    SpriteSurface sf(c);
    if (!sf.ok()) return;
    uint32_t nu = nowUnix();
    pscr::draw(sf, *zScr_, nu, localMinute(), clockSet() ? (int)(nu % 60) : 0);
    if (pressHit_ != pscr::HIT_NONE && pressZPage_ == k) pscr::drawPress(sf, *zScr_, pressHit_, holdPct_);
    zLive_ = false;
    for (int w = 0; w < zScr_->nWidgets; w++)
      if (zScr_->widgets[w].kind == pscr::K_COUNTDOWN || zScr_->widgets[w].kind == pscr::K_CLOCK) zLive_ = true;
  }

  // ---- touch --------------------------------------------------------------------------------------------------
  void handleTouch(uint32_t now) {
    int x = 0, y = 0;
    bool down = core2hw::touch(&x, &y);
    if (down) {
      bool woke = !lit_ || dimmed_;
      touchedAt_ = now;
      if (woke) {   // the first touch only wakes it
        swallow_ = true;
        dirty_ = true;
        return;
      }
    }
    if (lockUi() != core2lock::UI_OPEN) {   // (1.4.0) the lock's pages take every touch: nothing else runs
      lockTouch(now, down, x, y);
      return;
    }
    if (down) {
      if (!wasDown_) {
        wasDown_ = true;
        x0_ = x; y0_ = y; downAt_ = now;
        pressTile_ = -1;
        pressHit_ = pscr::HIT_NONE;
        int dp = -1;
        PageKind pk = swallow_ ? P_HOME : kindOf(page_, &dp);
        if (pk == P_DECK) {
          pressTile_ = deck::tileAt(dp, x, y);
          pressDeckPage_ = dp;
          if (pressTile_ >= 0) { feedback(); dirty_ = true; }
        } else if (pk == P_ZIGMON) {   // (PROTOCOL.md 26) a widget that runs, X, Y or an arrow under the finger
          pressHit_ = zHit(dp, x, y, &pressHold_);
          pressZPage_ = dp;
          if (pressHit_ != pscr::HIT_NONE) { feedback(); dirty_ = true; }
        } else if (pk == P_AUDIO && core2::inside(kSirenRect, x, y)) {
          siren_.begin(now);   // (1.14.0) the siren: held 0.7 s it sounds, let go it stops
          feedback();
          dirty_ = true;
        }
        // (1.4.0) a long press on the Home page's clock: the screen lock's page
        clockPress_ = !swallow_ && pk == P_HOME && core2::inside(core2lock::HOME_CLOCK, x, y);
      }
      x1_ = x; y1_ = y;
      if (clockPress_) {
        if (!core2::inside(core2lock::HOME_CLOCK, x, y) || core2::swipe(x0_, y0_, x, y)) clockPress_ = false;
        else if (now - downAt_ >= core2lock::LONG_PRESS_MS) {
          clockPress_ = false;
          swallow_ = true;   // the lift does nothing more
          openLockMenu();
          return;
        }
      }
      if (siren_.down) {
        sirenEvent(siren_.update(now, core2::inside(kSirenRect, x, y), core2::screenSoundAllowed(snap_.silent)));
        dirty_ = true;
      }
      if (pressHit_ >= 0 || pressHit_ == pscr::HIT_X || pressHit_ == pscr::HIT_Y) {
        bool on = zHit(pressZPage_, x, y, nullptr) == pressHit_;   // still on it
        if (!on) { pressHit_ = pscr::HIT_NONE; holdPct_ = 0; dirty_ = true; }
        else if (pressHold_) {   // one that asks a hold: it runs once held 0.7 s, the ring fills meanwhile
          int pct = (int)((now - downAt_) * 100 / core2::HOLD_MS);
          holdPct_ = pct > 100 ? 100 : pct;
          dirty_ = true;
          if (pct >= 100 && !fired_) {
            fired_ = true;
            if (screenPress(pressZPage_, pressHit_, true)) core2hw::vibrate(60);
          }
        }
      }
      if (pressTile_ >= 0 && deck::tileHold(pressDeckPage_, pressTile_)) {
        int pct = (int)((now - downAt_) * 100 / core2::HOLD_MS);
        holdPct_ = pct > 100 ? 100 : pct;
        dirty_ = true;
        if (pct >= 100 && !fired_) {
          fired_ = true;
          deck::press(pressDeckPage_, pressTile_);
          core2hw::vibrate(60);
        }
      }
      return;
    }
    if (!wasDown_) { swallow_ = false; return; }
    wasDown_ = false;
    clockPress_ = false;
    bool sw = swallow_;
    swallow_ = false;
    int tile = pressTile_;
    pressTile_ = -1;
    int hit = pressHit_;
    bool hitHold = pressHold_;
    pressHit_ = pscr::HIT_NONE;
    holdPct_ = 0;
    bool fired = fired_;
    fired_ = false;
    dirty_ = true;
    bool wasSiren = siren_.down;
    sirenEvent(siren_.end());
    if (sw || wasSiren) return;
    int step = core2::swipe(x0_, y0_, x1_, y1_);
    if (step) { page_ = core2::nextPage(page_, step, nPages()); return; }
    int b = core2::touchButton(x0_, y0_);
    if (b >= 0) {
      feedback();
      page_ = b == 1 ? 0 : core2::nextPage(page_, b == 0 ? -1 : 1, nPages());
      return;
    }
    int dp = -1;
    PageKind k = kindOf(page_, &dp);
    if (k == P_DECK && tile >= 0 && !fired && !deck::tileHold(dp, tile) && deck::tileAt(dp, x1_, y1_) == tile) {
      deck::press(dp, tile);
    } else if (k == P_ZIGMON && hit != pscr::HIT_NONE && zHit(dp, x1_, y1_, nullptr) == hit) {
      if (hit == pscr::HIT_PREV || hit == pscr::HIT_NEXT) page_ = core2::nextPage(page_, hit == pscr::HIT_PREV ? -1 : 1, nPages());
      else if (!fired && !hitHold) screenPress(dp, hit, false);
    } else if (k == P_AUDIO) {
      audioTap(x0_, y0_);
    } else if (k == P_GATEWAY && core2::inside(core2lock::GATEWAY_LOCK_BTN, x0_, y0_) &&
               core2::inside(core2lock::GATEWAY_LOCK_BTN, x1_, y1_)) {
      openLockMenu();   // (1.4.0) the screen lock's page
    }
  }

  // ---- (1.4.0) the screen lock ----------------------------------------------------------------------------------
  core2lock::Ui lockUi() const {
    std::lock_guard<std::mutex> g(pmx_);
    return lock_.ui;
  }
  void openLockMenu() {
    {
      std::lock_guard<std::mutex> g(pmx_);
      lock_.openMenu();
    }
    feedback();
    dirty_ = true;
  }
  // what a finger at (x, y) is on in the lock's page shown (-1: nothing; the locked clock: all of it); pmx_ held
  int lockTarget(int x, int y) const {
    if (lock_.ui == core2lock::UI_PAD) return core2lock::keyAt(x, y);
    if (lock_.ui == core2lock::UI_MENU) return core2lock::menuAt(x, y);
    return lock_.ui == core2lock::UI_LOCKED ? 0 : -1;
  }
  // the lock's pages: the press shown under the finger, run on the lift on the same target
  void lockTouch(uint32_t now, bool down, int x, int y) {
    std::lock_guard<std::mutex> g(pmx_);
    if (down) {
      if (!wasDown_) {
        wasDown_ = true;
        x0_ = x; y0_ = y; downAt_ = now;
        pressKey_ = swallow_ ? -1 : lockTarget(x, y);
        if (pressKey_ >= 0) { feedback(); dirty_ = true; }
      }
      x1_ = x; y1_ = y;
      if (pressKey_ >= 0 && lockTarget(x, y) != pressKey_) { pressKey_ = -1; dirty_ = true; }   // slid off
      return;
    }
    if (!wasDown_) { swallow_ = false; return; }
    wasDown_ = false;
    bool sw = swallow_;
    swallow_ = false;
    int pk = pressKey_;
    pressKey_ = -1;
    dirty_ = true;
    if (sw || pk < 0) return;
    core2lock::Result r = core2lock::R_NONE;
    if (lock_.ui == core2lock::UI_LOCKED) lock_.tapLocked();
    else if (lock_.ui == core2lock::UI_PAD) r = lock_.key(pk, now);
    else if (lock_.ui == core2lock::UI_MENU) r = lock_.menu(pk, now);
    lockResult(r);
    persist();
  }
  void lockResult(core2lock::Result r) {
    bool buzz = core2::screenSoundAllowed(snap_.silent);
    switch (r) {
      case core2lock::R_WRONG:
        if (buzz) core2hw::vibrate(220, 90);
        LOGW(MOD, "a wrong screen PIN (%u in a row)", (unsigned)lock_.fails);   // never the digits
        break;
      case core2lock::R_MISMATCH:
      case core2lock::R_SHORT:
        if (buzz) core2hw::vibrate(150, 80);
        break;
      case core2lock::R_UNLOCKED: LOGI(MOD, "screen unlocked with its PIN"); break;
      case core2lock::R_SAVED: LOGI(MOD, "screen PIN set on the display (lock %s)", lock_.on ? "on" : "off"); break;
      case core2lock::R_ON: LOGI(MOD, "screen PIN lock switched on on the display"); break;
      case core2lock::R_OFF: LOGI(MOD, "screen PIN lock switched off on the display"); break;
      case core2lock::R_REMOVED: LOGI(MOD, "screen PIN removed on the display"); break;
      default: break;
    }
    if (r == core2lock::R_SAVED || r == core2lock::R_ON || r == core2lock::R_UNLOCKED) {
      if (buzz) core2hw::vibrate(40, 70);
    }
  }
  // the record's changes into NVS; pmx_ held
  void persist() {
    uint8_t ch = lock_.changed;
    if (!ch) return;
    lock_.changed = 0;
    Preferences p;
    if (!p.begin(NVS, false)) { LOGW(MOD, "NVS refused the screen lock's record"); return; }
    if (ch & core2lock::CH_ON) p.putBool("pin_on", lock_.on);
    if (ch & core2lock::CH_PIN) {
      if (lock_.have) {
        p.putBytes("pin_s", lock_.salt, core2lock::SALT_LEN);
        p.putBytes("pin_h", lock_.hash, core2lock::HASH_LEN);
      } else {
        p.remove("pin_s");
        p.remove("pin_h");
      }
    }
    if (ch & core2lock::CH_FAILS) p.putUChar("pin_f", lock_.fails);
    p.end();
  }
  // pmx_ held
  void pinStatus(JsonObject out) {
    uint32_t now = millis();
    out["pin_set"] = lock_.have;
    out["pin_lock"] = lock_.on;
    out["engaged"] = lock_.engaged();
    out["locked"] = lock_.blocks();
    out["wrong_tries"] = lock_.fails;
    out["wait_s"] = (lock_.waitLeftMs(now) + 999) / 1000;
  }
  void feedback() {
    if (set_.buzz && core2::screenSoundAllowed(snap_.silent)) core2hw::vibrate(18, 60);
  }
  // (1.14.0) the siren button's start and stop: the audio module's siren (priority 3, the highest volume allowed)
  void sirenEvent(core2::HoldEvent e) {
    if (e == core2::H_NONE) return;
    Module* a = registry::find("audio");
    if (!a || !a->enabled()) return;
    JsonDocument in(jsonAlloc()), out(jsonAlloc());
    in["on"] = e == core2::H_START;
    String err;
    int st;
    {
      Guard g;
      st = a->webCall("siren", true, in.as<JsonObjectConst>(), out.to<JsonObject>(), err);
    }
    if (st != 200) {
      copyStr(sirenErr_, sizeof sirenErr_, err.c_str());
      sirenErrAt_ = millis();
    } else if (e == core2::H_START) {
      sirenErr_[0] = 0;
      core2hw::vibrate(60);
    }
  }

  // the Audio page: the volume bar (y 120..150) and Stop (the button at the right of the title)
  void audioTap(int x, int y) {
    Module* a = registry::find("audio");
    if (!a) return;
    JsonDocument d(jsonAlloc());
    if (core2::inside(core2::Rect{20, 112, 280, 40}, x, y)) {
      int v = (x - 20) * 100 / 280;
      d["value"] = v < 0 ? 0 : v > 100 ? 100 : v;
      Guard g;
      a->command("audio.volume", "set", d.as<JsonObjectConst>());
      feedback();
    } else if (core2::inside(core2::Rect{220, 36, 92, 34}, x, y)) {
      Guard g;
      a->command("audio.stop", "press", d.as<JsonObjectConst>());
      feedback();
    }
  }

  // ---- the backlight ------------------------------------------------------------------------------------------
  void applyBacklight(uint32_t now) {
    bool silentOff = set_.offSilent && snap_.silent && now - touchedAt_ > 15000;
    dimmed_ = set_.dimS && now - touchedAt_ > (uint32_t)set_.dimS * 1000u;
    if (snap_.idLeft) dimmed_ = false, silentOff = false;
    uint8_t pct = silentOff ? 0 : dimmed_ ? set_.dimLevel : set_.brightness;
    lit_ = pct > 0;
    bool asleep = dimmed_ || !lit_;
    if (asleep && !asleep_) {   // (1.4.0) the display sleeps: a keypad or the lock's page closes, the lock engages
      std::lock_guard<std::mutex> g(pmx_);
      lock_.sleep();
      pressKey_ = -1;
      dirty_ = true;
    }
    asleep_ = asleep;
    if (pct != lastLevel_) {
      lastLevel_ = pct;
      core2hw::backlight((uint8_t)(pct * 255 / 100));
      if (lit_) dirty_ = true;
    }
  }

  // ---- gather -------------------------------------------------------------------------------------------------
  void gather() {
    Snap s;
    memset(&s, 0, sizeof s);
    s.volume = -1;
    s.levelDb = -100;
    {
      Guard g;
      const NetConfig& n = config::net();
      copyStr(s.name, sizeof s.name, n.name[0] ? n.name : net::hostname());
      copyStr(s.ip, sizeof s.ip, net::connected() ? net::ip().c_str() : "");
      s.wifi = net::wifiConnected();
      s.rssi = s.wifi ? net::rssi() : 0;
      s.paired = config::paired();
      copyStr(s.zigmonName, sizeof s.zigmonName, s.paired ? config::zigmonName() : "");
      uint32_t ago = signal::zigmonAgoS();
      s.zigmonSeen = s.paired && ago != 0xFFFFFFFFu && ago < 120;
      for (size_t i = 0; i < registry::count(); i++) {
        Module* m = registry::at(i);
        if (!m || m == this || !m->enabled()) continue;
        JsonDocument d(jsonAlloc());
        m->overview(d.to<JsonObject>());
        const char* lv = d["level"] | "";
        if (!strcmp(lv, "crit")) s.crit++;
        else if (!strcmp(lv, "warn")) s.warn++;
      }
      {
        JsonDocument d(jsonAlloc());
        ota::status(d.to<JsonObject>());
        copyStr(s.otaState, sizeof s.otaState, d["state"] | "idle");
        s.otaPct = d["progress"] | 0;
      }
      Module* a = registry::find("audio");
      s.audio = a && a->enabled();
      if (s.audio) {
        JsonDocument d(jsonAlloc());
        a->state(d.to<JsonObject>());
        copyStr(s.audioState, sizeof s.audioState, d["audio.state"]["value"] | "");
        copyStr(s.audioPeer, sizeof s.audioPeer, d["audio.state"]["attrs"]["peer"] | "");
        s.playing = d["audio.playing"]["value"] | false;
        copyStr(s.audioTitle, sizeof s.audioTitle, d["audio.playing"]["attrs"]["title"] | "");
        s.volume = d["audio.volume"]["value"] | -1;
        s.levelDb = d["audio.level"]["value"] | -100;
      }
      s.silent = silent::on();
    }
    s.idLeft = signal::identifyLeftS();
    copyStr(s.fw, sizeof s.fw, GW_FW_VERSION);
    mem::Stats ms = mem::stats();
    s.intFree = ms.intFree;
    s.psFree = ms.psramFree;
    s.psTotal = ms.psramTotal;
    core2hw::battery(&s.battMv, &s.battPct, &s.charging);
    if (clockSet()) {
      time_t t = (time_t)nowUnix();
      struct tm lt;
      localtime_r(&t, &lt);
      strftime(s.clock, sizeof s.clock, "%H:%M", &lt);
      strftime(s.date, sizeof s.date, "%a %d.%m.%Y", &lt);
    } else {
      copyStr(s.clock, sizeof s.clock, "--:--");
      copyStr(s.date, sizeof s.date, "clock not set");
    }
    if (memcmp(&s, &snap_, sizeof s) != 0) {
      snap_ = s;
      dirty_ = true;
    }
    if (page_ >= nPages()) page_ = 0;
  }

  // ---- draw ---------------------------------------------------------------------------------------------------
  void draw() {
    M5Canvas& c = *canvas_;
    if (snap_.idLeft && ((millis() / 250) & 1)) {   // identify: the whole screen flashes
      c.fillScreen(C_TEXT);
      c.setTextDatum(lgfx::middle_center);
      c.setFont(fontMid());
      c.setTextColor(C_BG, C_TEXT);
      c.drawString("ZIGMon", core2::SCREEN_W / 2, core2::SCREEN_H / 2);
      c.pushSprite(0, 0);
      return;
    }
    {   // (1.4.0) the lock's pages instead of the normal ones
      std::unique_lock<std::mutex> g(pmx_);
      if (lock_.overlay()) {
        c.fillScreen(C_BG);
        uint32_t now = millis();
        if (lock_.ui == core2lock::UI_LOCKED) lockedPage(c, now);
        else if (lock_.ui == core2lock::UI_PAD) padPage(c, now);
        else menuPage(c, now);
        g.unlock();
        c.pushSprite(0, 0);
        return;
      }
    }
    c.fillScreen(C_BG);
    int dp = -1;
    PageKind pk = kindOf(page_, &dp);
    if (pk != P_ZIGMON) statusBar(c);   // ZIGMon's screens have their own top row
    switch (pk) {
      case P_ZIGMON: zigmonPage(c, dp); break;
      case P_HOME: home(c); break;
      case P_DECK: deck::draw(c, dp, pressTile_, holdPct_); break;
      case P_AUDIO: audio(c); break;
      case P_GATEWAY: gateway(c); break;
    }
    dots(c);
    c.pushSprite(0, 0);
  }

  void statusBar(M5Canvas& c, const char* over = nullptr) {
    c.fillRect(0, 0, core2::SCREEN_W, 24, C_PANEL);
    c.drawFastHLine(0, 24, core2::SCREEN_W, C_LINE);
    c.setFont(fontSmall());
    c.setTextDatum(lgfx::middle_left);
    c.setTextColor(C_TEXT, C_PANEL);
    char title[40];
    int dp = -1;
    PageKind k = kindOf(page_, &dp);
    if (k == P_DECK) deck::pageName(dp, title, sizeof title);
    else copyStr(title, sizeof title, k == P_HOME ? snap_.name : k == P_AUDIO ? "Audio" : k == P_ZIGMON ? "ZIGMon" : "Gateway");
    if (!title[0]) snprintf(title, sizeof title, "Deck %d", dp + 1);
    if (over) copyStr(title, sizeof title, over);
    c.drawString(title, 8, 13);
    int x = core2::SCREEN_W - 8;
    // battery
    if (core2::battPresent(snap_.battMv)) {
      x -= 26;
      c.drawRoundRect(x, 7, 22, 11, 2, C_DIM);
      c.fillRect(x + 22, 10, 2, 5, C_DIM);
      int w = snap_.battPct * 18 / 100;
      c.fillRect(x + 2, 9, w, 7, snap_.charging ? C_INFO : snap_.battPct < 20 ? C_CRIT : C_OK);
      x -= 6;
    }
    x -= 20;
    wifiBars(c, x, 6, 18, 12, core2::wifiBars(snap_.rssi), snap_.wifi ? C_TEXT : C_DIM, C_LINE2);
    x -= 10;
    c.fillCircle(x, 12, 4, snap_.zigmonSeen ? C_OK : snap_.paired ? C_WARN : C_LINE2);
  }

  void dots(M5Canvas& c) {
    int n = nPages();
    int w = n * 10;
    int x = (core2::SCREEN_W - w) / 2;
    for (int i = 0; i < n; i++) c.fillCircle(x + i * 10 + 5, 233, i == page_ ? 3 : 2, i == page_ ? C_TEXT : C_LINE2);
  }

  void home(M5Canvas& c) {
    c.setTextDatum(lgfx::middle_center);
    c.setFont(fontBig());
    c.setTextColor(C_TEXT, C_BG);
    c.drawString(snap_.clock, core2::SCREEN_W / 2, 72);
    c.setFont(fontText());
    c.setTextColor(C_DIM, C_BG);
    c.drawString(snap_.date, core2::SCREEN_W / 2, 110);
    // chips: ZIGMon, the address, the warnings
    int y = 136;
    char t[48];
    if (!snap_.paired) chipCentered(c, y, "not paired with ZIGMon", C_LINE2);
    else {
      snprintf(t, sizeof t, "%s %s", snap_.zigmonName[0] ? snap_.zigmonName : "ZIGMon", snap_.zigmonSeen ? "online" : "not seen");
      chipCentered(c, y, t, snap_.zigmonSeen ? C_OK : C_WARN);
    }
    y += 26;
    if (snap_.ip[0]) {
      snprintf(t, sizeof t, "%s  %d dBm", snap_.ip, snap_.rssi);
      chipCentered(c, y, t, snap_.wifi ? C_INFO : C_OK);
    } else {
      chipCentered(c, y, "no network", C_CRIT);
    }
    y += 26;
    if (snap_.crit || snap_.warn) {
      snprintf(t, sizeof t, "%d critical, %d warning", snap_.crit, snap_.warn);
      chipCentered(c, y, t, snap_.crit ? C_CRIT : C_WARN);
    } else {
      chipCentered(c, y, deck::waiting() ? "deck: waiting for ZIGMon" : "all good", deck::waiting() ? C_INFO : C_OK);
    }
  }
  void chipCentered(M5Canvas& c, int y, const char* text, uint16_t col) {
    c.setFont(fontSmall());
    int w = c.textWidth(text) + 22;
    chip(c, (core2::SCREEN_W - w) / 2, y, text, col);
  }

  void audio(M5Canvas& c) {
    c.fillRoundRect(8, 32, 304, 72, 12, C_PANEL);
    c.setTextDatum(lgfx::top_left);
    c.setFont(fontTextB());
    c.setTextColor(C_TEXT, C_PANEL);
    c.drawString(snap_.playing ? (snap_.audioTitle[0] ? snap_.audioTitle : "Playing") : "Nothing plays", 18, 42);
    c.setFont(fontSmall());
    c.setTextColor(C_DIM, C_PANEL);
    char t[64];
    snprintf(t, sizeof t, "%s%s%s", snap_.audioState, snap_.audioPeer[0] ? " - " : "", snap_.audioPeer);
    c.drawString(t, 18, 68);
    // Stop
    c.fillRoundRect(220, 40, 84, 30, 15, snap_.playing ? C_CRIT : C_LINE2);
    c.setTextDatum(lgfx::middle_center);
    c.setTextColor(C_TEXT, snap_.playing ? C_CRIT : C_LINE2);
    c.setFont(fontTextB());
    c.drawString("Stop", 262, 56);
    // volume
    c.setTextDatum(lgfx::top_left);
    c.setFont(fontSmall());
    c.setTextColor(C_DIM, C_BG);
    snprintf(t, sizeof t, "Volume %d %%", snap_.volume < 0 ? 0 : snap_.volume);
    c.drawString(t, 20, 112);
    bar(c, 20, 130, 280, 14, snap_.volume, C_INFO);
    if (snap_.volume >= 0) c.fillCircle(20 + 280 * snap_.volume / 100, 137, 9, C_TEXT);
    // the level meter
    snprintf(t, sizeof t, "Sound level %d dBFS", snap_.levelDb);
    c.drawString(t, 20, 162);
    int pct = snap_.levelDb <= -60 ? 0 : snap_.levelDb >= 0 ? 100 : (snap_.levelDb + 60) * 100 / 60;
    bar(c, 20, 180, 280, 10, pct, pct > 85 ? C_CRIT : pct > 60 ? C_WARN : C_OK);
    // (1.14.0) the siren: hold it
    const core2::Rect& r = kSirenRect;
    bool quiet = !core2::screenSoundAllowed(snap_.silent);
    bool on = siren_.started;
    uint16_t bg = on ? C_CRIT : quiet ? C_LINE2 : C_PANEL;
    c.fillRoundRect(r.x, r.y, r.w, r.h, r.h / 2, bg);
    int hp = siren_.pct(millis());
    if (!on && hp > 0) c.fillRoundRect(r.x, r.y, r.w * hp / 100 < r.h ? r.h : r.w * hp / 100, r.h, r.h / 2, C_WARN);
    c.drawRoundRect(r.x, r.y, r.w, r.h, r.h / 2, on ? C_CRIT : C_LINE2);
    c.setTextDatum(lgfx::middle_center);
    c.setFont(fontTextB());
    c.setTextColor(C_TEXT);
    bool err = sirenErr_[0] && millis() - sirenErrAt_ < 4000;
    c.drawString(on ? "Siren - let go to stop" : quiet ? "Siren off: silent mode" : err ? sirenErr_ : "Hold for the siren",
                 r.x + r.w / 2, r.y + r.h / 2);
  }

  void gateway(M5Canvas& c) {
    char t[64];
    c.setTextDatum(lgfx::top_left);
    c.fillRoundRect(8, 32, 304, 64, 12, C_PANEL);
    c.setFont(fontTextB());
    c.setTextColor(C_TEXT, C_PANEL);
    snprintf(t, sizeof t, "Firmware %s", snap_.fw);
    c.drawString(t, 18, 40);
    c.setFont(fontSmall());
    c.setTextColor(C_DIM, C_PANEL);
    bool upd = strcmp(snap_.otaState, "idle") != 0;
    snprintf(t, sizeof t, "%s", upd ? snap_.otaState : "up to date as ZIGMon last said");
    c.drawString(upd ? t : "M5Stack Core2", 18, 62);
    if (upd) bar(c, 120, 66, 180, 10, snap_.otaPct, C_INFO);
    int y = 106;
    c.setTextColor(C_DIM, C_BG);
    snprintf(t, sizeof t, "Internal RAM free %lu KB", (unsigned long)(snap_.intFree / 1024));
    c.drawString(t, 14, y);
    bar(c, 14, y + 16, 292, 8, (int)(snap_.intFree / 1024 * 100 / 320), snap_.intFree < 40000 ? C_WARN : C_OK);
    y += 32;
    if (snap_.psTotal) {
      snprintf(t, sizeof t, "PSRAM free %lu of %lu KB", (unsigned long)(snap_.psFree / 1024), (unsigned long)(snap_.psTotal / 1024));
      c.drawString(t, 14, y);
      bar(c, 14, y + 16, 292, 8, (int)((uint64_t)snap_.psFree * 100 / snap_.psTotal), C_OK);
      y += 32;
    }
    if (core2::battPresent(snap_.battMv)) {
      snprintf(t, sizeof t, "Battery %d %% (%u mV)%s", snap_.battPct, (unsigned)snap_.battMv, snap_.charging ? ", charging" : "");
      c.drawString(t, 14, y);
      bar(c, 14, y + 16, 292, 8, snap_.battPct, snap_.battPct < 20 ? C_CRIT : C_OK);
    } else {
      c.drawString("No battery: on USB power", 14, y);
    }
    // (1.4.0) the screen lock's page
    bool on, have;
    {
      std::lock_guard<std::mutex> g(pmx_);
      on = lock_.engaged();
      have = lock_.have;
    }
    const core2::Rect& r = core2lock::GATEWAY_LOCK_BTN;
    c.fillRoundRect(r.x, r.y, r.w, r.h, r.h / 2, C_PANEL2);
    c.drawRoundRect(r.x, r.y, r.w, r.h, r.h / 2, on ? C_OK : C_LINE2);
    padlock(c, r.x + 20, r.y + r.h / 2, 18, on ? C_OK : C_DIM, C_PANEL2, !on);
    c.setFont(fontSmall());
    c.setTextDatum(lgfx::middle_left);
    c.setTextColor(C_TEXT, C_PANEL2);
    c.drawString(on ? "Screen lock: on (PIN)" : have ? "Screen lock: off" : "Screen lock: off - set a PIN", r.x + 38, r.y + r.h / 2 + 1);
    c.setTextDatum(lgfx::middle_right);
    c.setTextColor(C_DIM, C_PANEL2);
    c.drawString("Open >", r.x + r.w - 14, r.y + r.h / 2 + 1);
  }

  // ---- (1.4.0) the screen lock's pages; pmx_ held -------------------------------------------------------------
  // a padlock centred at (cx, cy), s high; open = its shackle lifted
  static void padlock(M5Canvas& c, int cx, int cy, int s, uint16_t col, uint16_t bg, bool open = false) {
    int bw = s * 8 / 10, bh = s * 55 / 100, by = cy - s / 2 + s * 45 / 100;
    int r = bw * 30 / 100 + 1, sy = by - (open ? s / 8 : 0);
    int th = s / 9 < 2 ? 2 : s / 9;
    c.fillArc(cx, sy, r, r - th, 180, 360, col);
    c.fillRect(cx - r, sy, th, by - sy + 2, col);
    if (!open) c.fillRect(cx + r - th + 1, sy, th, by - sy + 2, col);
    c.fillSmoothRoundRect(cx - bw / 2, by, bw, bh, s / 8 + 1, col);
    int kr = s / 12 + 1;
    c.fillCircle(cx, by + bh * 4 / 10, kr, bg);
    c.fillRect(cx - kr / 2, by + bh * 4 / 10, kr, bh * 35 / 100, bg);
  }
  static void centerText(M5Canvas& c, const char* t, int cx, int y, int maxW) {
    c.setTextDatum(lgfx::middle_center);
    if (c.textWidth(t) <= maxW) { c.drawString(t, cx, y); return; }
    // two lines, cut at the space nearest the middle
    char a[64];
    copyStr(a, sizeof a, t);
    int n = (int)strlen(a), best = -1;
    for (int i = 0; i < n; i++)
      if (a[i] == ' ' && (best < 0 || abs(i - n / 2) < abs(best - n / 2))) best = i;
    if (best < 0) { c.drawString(a, cx, y); return; }
    a[best] = 0;
    int lh = c.fontHeight();
    c.drawString(a, cx, y - lh / 2);
    c.drawString(a + best + 1, cx, y + lh / 2 + 1);
  }
  static void waitText(char* out, size_t cap, uint32_t ms) {
    uint32_t sLeft = (ms + 999) / 1000;
    snprintf(out, cap, "%lu:%02lu", (unsigned long)(sLeft / 60), (unsigned long)(sLeft % 60));
  }
  // the locked clock: the time, the date, a padlock and "Tap to unlock" (or the wait after too many tries)
  void lockedPage(M5Canvas& c, uint32_t now) {
    statusBar(c, snap_.name);
    c.setTextDatum(lgfx::middle_center);
    c.setFont(fontBig());
    c.setTextColor(C_TEXT, C_BG);
    c.drawString(snap_.clock, core2::SCREEN_W / 2, 76);
    c.setFont(fontText());
    c.setTextColor(C_DIM, C_BG);
    c.drawString(snap_.date, core2::SCREEN_W / 2, 114);
    uint32_t w = lock_.waitLeftMs(now);
    padlock(c, core2::SCREEN_W / 2, 158, 34, w ? C_WARN : C_INFO, C_BG);
    char t[48];
    if (w) {
      char m[12];
      waitText(m, sizeof m, w);
      snprintf(t, sizeof t, "Too many tries - wait %s", m);
    }
    chipCentered(c, 196, w ? t : "Tap to unlock", w ? C_WARN : C_INFO);
  }
  // the keypad: the left side the padlock, the title, the dots, a hint and Cancel; the right side twelve round keys
  void padPage(M5Canvas& c, uint32_t now) {
    using namespace core2lock;
    uint32_t w = (lock_.pu == PU_UNLOCK || lock_.pu == PU_CHECK) ? lock_.waitLeftMs(now) : 0;
    bool shake = lock_.shakeOn(now);
    c.fillSmoothRoundRect(6, 6, 116, 228, 14, C_PANEL);
    padlock(c, 64, 30, 30, shake ? C_CRIT : w ? C_WARN : C_INFO, C_PANEL, false);
    c.setFont(fontTextB());
    c.setTextColor(C_TEXT, C_PANEL);
    c.setTextDatum(lgfx::middle_center);
    c.drawString(lock_.title(), 64, 64);
    // the dots: one for each digit typed, at least four places
    int places = lock_.n > PIN_MIN ? lock_.n : PIN_MIN;
    int step = 13, x0 = 64 - (places - 1) * step / 2 + lock_.shakeDx(now);
    for (int i = 0; i < places; i++) {
      int cx = x0 + i * step;
      if (i < lock_.n) c.fillSmoothCircle(cx, 92, 5, shake ? C_CRIT : C_TEXT);
      else { c.fillSmoothCircle(cx, 92, 5, shake ? C_CRIT : C_LINE2); c.fillSmoothCircle(cx, 92, 3, C_PANEL); }
    }
    // the hint, a message or the wait
    c.setFont(fontSmall());
    char t[40];
    if (w) {
      c.setTextColor(C_WARN, C_PANEL);
      centerText(c, "Too many tries", 64, 124, 108);
      c.setFont(fontMid());
      waitText(t, sizeof t, w);
      c.setTextDatum(lgfx::middle_center);
      c.drawString(t, 64, 156);
    } else if (lock_.msgOn(now)) {
      c.setTextColor(lock_.msg == MSG_SAVED || lock_.msg == MSG_ON ? C_OK : C_CRIT, C_PANEL);
      centerText(c, msgText(lock_.msg), 64, 128, 108);
      if (lock_.msg == MSG_WRONG && lock_.triesLeft() > 0 && lock_.triesLeft() < FREE_TRIES) {
        snprintf(t, sizeof t, "%d %s left", lock_.triesLeft(), lock_.triesLeft() == 1 ? "try" : "tries");
        c.setTextColor(C_DIM, C_PANEL);
        centerText(c, t, 64, 158, 108);
      }
    } else {
      c.setTextColor(C_DIM, C_PANEL);
      const char* hint = lock_.pu == PU_NEW ? "4 to 8 digits" : lock_.pu == PU_AGAIN ? "The same once more"
                         : lock_.pu == PU_CHECK ? "To change the lock" : "To use the screen";
      centerText(c, hint, 64, 128, 108);
    }
    // Cancel
    const core2::Rect& cr = CANCEL_RECT;
    bool cp = pressKey_ == KEY_CANCEL;
    c.fillSmoothRoundRect(cr.x, cr.y, cr.w, cr.h, cr.h / 2, cp ? C_LINE2 : C_PANEL2);
    c.drawRoundRect(cr.x, cr.y, cr.w, cr.h, cr.h / 2, C_LINE2);
    c.setFont(fontTextB());
    c.setTextColor(C_TEXT);
    c.setTextDatum(lgfx::middle_center);
    c.drawString("Cancel", cr.x + cr.w / 2, cr.y + cr.h / 2 + 1);
    // the keys
    for (int i = 0; i < 12; i++) {
      int k = keyOfCell(i), cx = keyCx(i), cy = keyCy(i);
      bool pressed = pressKey_ == k && !w;
      bool okKey = k == KEY_OK, ready = lock_.n >= PIN_MIN;
      uint16_t ring = w ? C_LINE : okKey && ready ? C_OK : C_LINE2;
      uint16_t face = pressed ? C_INFO : okKey && ready && !w ? C_OK : C_PANEL2;
      c.fillSmoothCircle(cx, cy, KEY_R, ring);
      c.fillSmoothCircle(cx, cy, KEY_R - 2, face);
      uint16_t fg = w ? C_LINE2 : pressed || (okKey && ready) ? 0xFFFF : C_TEXT;
      c.setTextColor(fg);
      c.setTextDatum(lgfx::middle_center);
      if (k >= 0 && k <= 9) {
        char d[2] = {(char)('0' + k), 0};
        c.setFont(fontMid());
        c.drawString(d, cx, cy + 1);
      } else if (okKey) {
        c.setFont(fontTextB());
        c.drawString("OK", cx, cy + 1);
      } else {   // back: a key cap with an x
        uint16_t g = w ? C_LINE2 : pressed ? 0xFFFF : C_DIM;
        c.fillTriangle(cx - 12, cy, cx - 4, cy - 8, cx - 4, cy + 8, g);
        c.fillRoundRect(cx - 5, cy - 8, 17, 17, 3, g);
        c.drawWideLine(cx - 1, cy - 4, cx + 7, cy + 4, 1.2f, face);
        c.drawWideLine(cx - 1, cy + 4, cx + 7, cy - 4, 1.2f, face);
      }
    }
  }
  void menuButton(M5Canvas& c, const core2::Rect& r, const char* label, bool enabled, bool pressed, uint16_t accent) {
    uint16_t bg = pressed ? C_LINE2 : C_PANEL2;
    c.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 12, bg);
    c.drawRoundRect(r.x, r.y, r.w, r.h, 12, enabled ? accent : C_LINE);
    c.setFont(fontTextB());
    c.setTextDatum(lgfx::middle_center);
    c.setTextColor(enabled ? C_TEXT : C_LINE2, bg);
    c.drawString(label, r.x + r.w / 2, r.y + r.h / 2 + 1);
  }
  // the lock's own page: the switch, Set / Change PIN, Remove PIN, a message, Lock now, Back
  void menuPage(M5Canvas& c, uint32_t now) {
    using namespace core2lock;
    statusBar(c, "Screen lock");
    const core2::Rect& tr = MENU_TOGGLE;
    bool on = lock_.on;
    c.fillSmoothRoundRect(tr.x, tr.y, tr.w, tr.h, 12, pressKey_ == MI_TOGGLE ? C_PANEL2 : C_PANEL);
    padlock(c, tr.x + 24, tr.y + tr.h / 2, 26, lock_.engaged() ? C_OK : C_DIM, pressKey_ == MI_TOGGLE ? C_PANEL2 : C_PANEL, !on);
    c.setTextDatum(lgfx::top_left);
    c.setFont(fontTextB());
    c.setTextColor(C_TEXT);
    c.drawString("Lock with a PIN", tr.x + 48, tr.y + 10);
    c.setFont(fontSmall());
    c.setTextColor(C_DIM);
    c.drawString(on && lock_.have ? "Locks when the display sleeps" : lock_.have ? "Off - the PIN is kept" : "No PIN yet: on sets one",
                 tr.x + 48, tr.y + 34);
    // the switch
    int sx = tr.x + tr.w - 60, sy = tr.y + tr.h / 2 - 12;
    c.fillSmoothRoundRect(sx, sy, 48, 24, 12, on ? C_OK : C_LINE2);
    c.fillSmoothCircle(on ? sx + 36 : sx + 12, sy + 12, 9, 0xFFFF);
    menuButton(c, MENU_CHANGE, lock_.have ? "Change PIN" : "Set a PIN", true, pressKey_ == MI_CHANGE, C_INFO);
    menuButton(c, MENU_REMOVE, "Remove PIN", lock_.have, pressKey_ == MI_REMOVE, C_CRIT);
    // a message, else where this page is
    c.setFont(fontSmall());
    c.setTextDatum(lgfx::middle_center);
    if (lock_.msgOn(now)) {
      Msg m = lock_.msg;
      c.setTextColor(m == MSG_SAVED || m == MSG_ON || m == MSG_OFF || m == MSG_REMOVED ? C_OK : C_WARN);
      c.drawString(msgText(m), core2::SCREEN_W / 2, 162);
    } else {
      c.setTextColor(C_DIM);
      c.drawString("Here also by a long press on the Home clock", core2::SCREEN_W / 2, 156);
      c.drawString("Forgotten? The gateway's web page removes it", core2::SCREEN_W / 2, 172);
    }
    menuButton(c, MENU_LOCKNOW, "Lock now", lock_.engaged(), pressKey_ == MI_LOCKNOW, C_OK);
    menuButton(c, MENU_BACK, "Back", true, pressKey_ == MI_BACK, C_LINE2);
  }

  Set set_;
  Snap snap_ = {};
  M5Canvas* canvas_ = nullptr;
  uint32_t lastTick_ = 0, lastSnap_ = 0, touchedAt_ = 0, downAt_ = 0, deckSeen_ = 0;
  bool dirty_ = true, lit_ = true, dimmed_ = false, wasDown_ = false, swallow_ = false, fired_ = false;
  uint8_t lastLevel_ = 255;
  int page_ = 0, x0_ = 0, y0_ = 0, x1_ = 0, y1_ = 0, pressTile_ = -1, pressDeckPage_ = -1, holdPct_ = 0;
  core2::HoldButton siren_;          // (1.14.0) the Audio page's siren
  // (PROTOCOL.md 26) ZIGMon's screens: the HTTPS task writes them, loop() draws and hit-tests them (lmx_)
  mutable std::mutex lmx_;
  pscr::Layout* lay_ = nullptr;      // PSRAM
  bool layHave_ = false;
  std::atomic<uint32_t> layChanges_{0};
  uint32_t laySeen_ = 0, zPresses_ = 0;
  int pressHit_ = pscr::HIT_NONE, pressZPage_ = -1;
  bool pressHold_ = false, zLive_ = false;
  pscr::Screen* zScr_ = nullptr;     // the one being drawn, copied (PSRAM)
  uint32_t lastDraw_ = 0;
  char sirenErr_[64] = "";
  uint32_t sirenErrAt_ = 0;
  // (1.4.0) the screen lock: loop() and the web page (settings, pin_status, pin_remove) share it (pmx_)
  mutable std::mutex pmx_;
  core2lock::Lock lock_;
  int pressKey_ = -1;                // the key or button under the finger on the lock's pages
  bool clockPress_ = false, asleep_ = false;
  static constexpr core2::Rect kSirenRect = {20, 198, 280, 34};
};

Screen* g_screen = nullptr;

}  // namespace

Module* screenModule() {
  if (!g_screen) g_screen = bigNew<Screen>();
  return g_screen;
}

namespace screen {
// (PROTOCOL.md 26) POST /zigmon/v1/m/screen/screens | values with a body up to 64 KB (read into PSRAM, signature
// checked): parsed here, outside the gateway's lock, nested as deep as screens > widgets > items go
void zigmonBig(const char* call, const uint8_t* body, size_t len, https::Response& r) {
  Module* m = screenModule();
  if (!m || !m->enabled()) { https::error(r, 409, "the module is switched off"); return; }
  if (!body || !len) { https::error(r, 400, "empty body"); return; }
  JsonDocument in(jsonAlloc()), out(jsonAlloc());
  DeserializationError de = deserializeJson(in, (const char*)body, len, DeserializationOption::NestingLimit(10));
  if (de || !in.is<JsonObject>()) { https::error(r, 400, de ? (String("bad JSON: ") + de.c_str()).c_str() : "an object"); return; }
  String err;
  int st = m->zigmonCall(call, true, in.as<JsonObjectConst>(), out.to<JsonObject>(), err);
  if (st >= 400) { https::error(r, st, err.length() ? err.c_str() : "failed"); return; }
  r.status = st;
  serializeJson(out, r.body);
}
}  // namespace screen

}  // namespace gw

#endif
