// ZIGMon ESP32 Gateway - (1.14.0) the screen module: the M5Stack Core2's display and touch panel.
//
// Pages, chosen with the three touch buttons under the display (previous / home / next) or a swipe: Home (the clock,
// the gateway's name, its address and Wi-Fi, ZIGMon paired and seen, the modules that warn), the deck's pages (when
// the deck module runs, mod_deck.h), Audio (what plays, the volume, stop, the Bluetooth speaker, the sound level, when
// the audio module runs) and Gateway (firmware, an update's progress, memory, the battery). Identify flashes it. The
// backlight dims after a while untouched and wakes on a touch; silent mode can turn it off. Drawn into a sprite in
// PSRAM and pushed whole, only when something on it changed (at most 10 times a second), from loop().
#include "gw_config.h"
#if GW_WITH_SCREEN

#include <Arduino.h>
#include <ArduinoJson.h>
#include <M5GFX.h>
#include <Preferences.h>
#include <time.h>

#include "core2_logic.h"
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
#include "mod_deck.h"
#include "screen_draw.h"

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

enum PageKind : uint8_t { P_HOME, P_DECK, P_AUDIO, P_GATEWAY };

class Screen : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Screen"; }
  const char* version() const override { return "1.2.0"; }
  const char* icon() const override { return "monitor"; }
  const char* description() const override {
    return "The M5Stack Core2's display and touch panel: the clock, the gateway's state, the deck's tiles, the audio "
           "and an update's progress. The three buttons under the display: previous, home, next (or swipe).";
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
      p.end();
    }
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
    if (dirty_ && lit_) {
      dirty_ = false;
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
    snprintf(t, sizeof t, "%s, backlight %u%%%s", core2hw::ready() ? "on" : "no display found",
             (unsigned)set_.brightness, set_.dimS ? "" : ", never dims");
    out["text"] = t;
    out["level"] = core2hw::ready() ? "ok" : "warn";
  }

  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    numF(f, "brightness", "Brightness", 5, 100, "%", "The backlight while the screen is in use");
    numF(f, "dim_after_s", "Dim after", 0, 3600, "s", "Untouched this long, the backlight dims (0 = never); a touch wakes it");
    numF(f, "dim_level", "Dimmed brightness", 0, 50, "%", "The backlight while dimmed (0 = off)");
    flagF(f, "off_in_silent", "Off in silent mode", "The backlight off while silent mode is on (a touch shows it for a while)");
    flagF(f, "buzz", "Buzz on a touch", "A short buzz of the vibration motor when a button or a tile is pressed");
  }
  void settingsGet(JsonObject v) override {
    v["brightness"] = set_.brightness;
    v["dim_after_s"] = set_.dimS;
    v["dim_level"] = set_.dimLevel;
    v["off_in_silent"] = set_.offSilent;
    v["buzz"] = set_.buzz;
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
    Preferences p;
    if (!p.begin(NVS, false)) { err = "NVS refused"; return false; }
    p.putUChar("bri", s.brightness);
    p.putUShort("dim", s.dimS);
    p.putUChar("diml", s.dimLevel);
    p.putBool("offs", s.offSilent);
    p.putBool("buzz", s.buzz);
    p.end();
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
  int nPages() const { return 1 + deck::pages() + (snap_.audio ? 1 : 0) + 1; }
  PageKind kindOf(int page, int* deckPage) const {
    int d = deck::pages();
    if (page <= 0) return P_HOME;
    if (page <= d) { *deckPage = page - 1; return P_DECK; }
    if (snap_.audio && page == d + 1) return P_AUDIO;
    return P_GATEWAY;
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
      if (!wasDown_) {
        wasDown_ = true;
        x0_ = x; y0_ = y; downAt_ = now;
        pressTile_ = -1;
        int dp = -1;
        PageKind pk = swallow_ ? P_HOME : kindOf(page_, &dp);
        if (pk == P_DECK) {
          pressTile_ = deck::tileAt(dp, x, y);
          pressDeckPage_ = dp;
          if (pressTile_ >= 0) { feedback(); dirty_ = true; }
        } else if (pk == P_AUDIO && core2::inside(kSirenRect, x, y)) {
          siren_.begin(now);   // (1.14.0) the siren: held 0.7 s it sounds, let go it stops
          feedback();
          dirty_ = true;
        }
      }
      x1_ = x; y1_ = y;
      if (siren_.down) {
        sirenEvent(siren_.update(now, core2::inside(kSirenRect, x, y), core2::screenSoundAllowed(snap_.silent)));
        dirty_ = true;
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
    bool sw = swallow_;
    swallow_ = false;
    int tile = pressTile_;
    pressTile_ = -1;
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
    } else if (k == P_AUDIO) {
      audioTap(x0_, y0_);
    }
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
    c.fillScreen(C_BG);
    statusBar(c);
    int dp = -1;
    switch (kindOf(page_, &dp)) {
      case P_HOME: home(c); break;
      case P_DECK: deck::draw(c, dp, pressTile_, holdPct_); break;
      case P_AUDIO: audio(c); break;
      case P_GATEWAY: gateway(c); break;
    }
    dots(c);
    c.pushSprite(0, 0);
  }

  void statusBar(M5Canvas& c) {
    c.fillRect(0, 0, core2::SCREEN_W, 24, C_PANEL);
    c.drawFastHLine(0, 24, core2::SCREEN_W, C_LINE);
    c.setFont(fontSmall());
    c.setTextDatum(lgfx::middle_left);
    c.setTextColor(C_TEXT, C_PANEL);
    char title[40];
    int dp = -1;
    PageKind k = kindOf(page_, &dp);
    if (k == P_DECK) deck::pageName(dp, title, sizeof title);
    else copyStr(title, sizeof title, k == P_HOME ? snap_.name : k == P_AUDIO ? "Audio" : "Gateway");
    if (!title[0]) snprintf(title, sizeof title, "Deck %d", dp + 1);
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
  }

  Set set_;
  Snap snap_ = {};
  M5Canvas* canvas_ = nullptr;
  uint32_t lastTick_ = 0, lastSnap_ = 0, touchedAt_ = 0, downAt_ = 0, deckSeen_ = 0;
  bool dirty_ = true, lit_ = true, dimmed_ = false, wasDown_ = false, swallow_ = false, fired_ = false;
  uint8_t lastLevel_ = 255;
  int page_ = 0, x0_ = 0, y0_ = 0, x1_ = 0, y1_ = 0, pressTile_ = -1, pressDeckPage_ = -1, holdPct_ = 0;
  core2::HoldButton siren_;          // (1.14.0) the Audio page's siren
  char sirenErr_[64] = "";
  uint32_t sirenErrAt_ = 0;
  static constexpr core2::Rect kSirenRect = {20, 198, 280, 34};
};

Screen* g_screen = nullptr;

}  // namespace

Module* screenModule() {
  if (!g_screen) g_screen = bigNew<Screen>();
  return g_screen;
}

}  // namespace gw

#endif
