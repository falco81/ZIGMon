// ZIGMon Gateway - (Pi) the pirateaudio module: the Pimoroni Pirate Audio HAT (headphone amplifier / speaker on a
// pHAT with a 1.3" 240x240 display and four buttons) on the Raspberry Pi.
//
// Pages, chosen with A (previous) and B (next): Home (the clock, the gateway's name, Wi-Fi, ZIGMon, warnings), Now
// playing (when the audio module runs: a volume ring, what plays and where, the sound level; X louder, Y quieter),
// the deck's pages (when the deck module runs: X moves the highlight, Y runs the tile, a hold tile held 0.7 s) and
// Gateway (firmware, RAM, the SD card, the CPU's temperature, uptime). Y held 1.5 s stops every sound; A + Y held
// 1.5 s identifies. The screen goes dark after a while untouched (and in silent mode), the first press wakes it.
// Identify flashes it. Each press is also the entity pirateaudio.button's event in ZIGMon.
//
// Switching it on puts the HAT's lines in config.txt through the root helper (dtoverlay=hifiberry-dac, SPI,
// gpio=25 for the amplifier); a reboot makes them work. The HAT's DAC is then the audio module's "Headphones / DAC".
// pirate_logic.h has the buttons and pages (host tests); esp32/linux/src/pi_hw.cpp the GPIO, SPI and ST7789 and
// pi_gfx.cpp the drawing.
#include "gw_config.h"
#if GW_IS_LINUX

#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>

#include <math.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>

#include "core2_logic.h"
#include "core_config.h"
#include "core_events.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_module.h"
#include "core_net.h"
#include "core_ota.h"
#include "core_pins.h"
#include "core_registry.h"
#include "core_signal.h"
#include "core_silent.h"
#include "core_util.h"
#include "irrf_common.h"
#include "linux_gfx.h"
#include "linux_pihw.h"
#include "linux_platform.h"
#include "mod_deck.h"
#include "pirate_screens.h"
#include "backlight_logic.h"
#include "pirate_logic.h"

namespace gw {
Module* pirateaudioModule();

namespace {

using namespace pirate;
using irrf::jsonLong;
const char* const MOD = "pirateaudio";
const char* const NVS = "m_pirate";
const char* const EID = "pirateaudio.button";

struct Set {
  int16_t rotation = 270;     // the buttons' places on screen beside the buttons A, B, X, Y (any other: the buttons turn too)
  uint8_t yPin = Y_AUTO;
  bool fixedMap = false;      // (1.15.0) the buttons as printed, not turned with the picture
  uint16_t darkS = 120;       // dimmed after this long untouched (0 = never)
  bool offSilent = true;
  uint8_t brightness = 80;    // % (PWM; without it: on/off)
  uint8_t dimLevel = 0;       // % while dimmed (0 = dark: the first press only wakes it)
  ScreenList screens = defaultScreens();   // which screens, in which order
  uint8_t rotateS = 0;        // the next screen by itself every this many seconds untouched (0 = never)
  int8_t nightFrom = 22, nightTo = 7;      // hours: dimmed to nightLevel between them (equal = never)
  uint8_t nightLevel = 10;
  uint8_t deckStyle = 0;      // 0 tiles, 1 a list, 2 one big value at a time
  uint8_t ipBig = 0;          // reserved
};

struct Snap {
  char name[41], ip[20], clock[8], date[24], fw[16], otaState[16];
  int rssi, otaPct, warn, crit;
  bool wifi, paired, zigmonSeen, audio, playing, silent;
  char zigmonName[33], audioState[16], audioPeer[33], audioTitle[40], output[16];
  int volume, levelDb;
  uint32_t idLeft;
  uint64_t ramTotal, ramAvail, diskTotal, diskFree;
  float tempC;
  uint32_t piUp, gwUp;
  char ssid[33], host[40];
  int load10;   // the 1-minute load x 10
};

class Pirate : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Pirate Audio"; }
  const char* version() const override { return "1.6.1"; }
  const char* icon() const override { return "monitor"; }
  const char* description() const override {
    return "The Pimoroni Pirate Audio HAT: its 240x240 display shows the clock, what plays, the deck's tiles and the "
           "gateway; its four buttons choose the page (A, B), move and run (X, Y) or set the volume. Its DAC plays "
           "the audio module's sounds.";
  }
  // on by itself when the HAT's DAC is there (or its lines already are in config.txt)
  bool enabledByDefault() const override { return pihwDacCard() || pihwConfigured(); }

  void begin() override {
    Preferences p;
    if (p.begin(NVS, true)) {
      set_.rotation = (int16_t)p.getUShort("rot", 270);
      set_.yPin = p.getUChar("ypin", Y_AUTO);
      set_.fixedMap = p.getBool("bfix", false);
      set_.darkS = p.getUShort("dark", 120);
      set_.offSilent = p.getBool("offs", true);
      set_.brightness = p.getUChar("bri", 80);
      set_.dimLevel = p.getUChar("diml", 0);
      char sc[96] = "";
      if (p.getString("scr", sc, sizeof sc) > 0) screensParse(sc, &set_.screens);
      set_.rotateS = p.getUChar("rot_s", 0);
      set_.nightFrom = (int8_t)p.getChar("nfrom", 22);
      set_.nightTo = (int8_t)p.getChar("nto", 7);
      set_.nightLevel = p.getUChar("nlvl", 10);
      set_.deckStyle = p.getUChar("dstyle", 0);
      p.end();
    }
  }
  bool start() override {
    problem_[0] = 0;
    if (th_.joinable()) return true;   // (1.15.0) already started: a second start never replaces a running thread
    reboot_ = false;
    {   // the HAT's pins, so the GPIO module (and the others) do not take them
      pins::Claim cl[sizeof kPins / sizeof kPins[0]];
      size_t n = 0;
      for (const auto& c : kPins) cl[n++] = pins::Claim{(int8_t)c.pin, false, c.role, false};
      pins::set(MOD, cl, n);
    }
    if (!getenv("ZGW_PI_FAKE") && (!pihwConfigured() || !pihwConfiguredPwm())) {   // the HAT's lines in config.txt, once (again for the PWM)
      JsonDocument a(jsonAlloc());
      a["on"] = true;
      bool rb = false;
      char why[160];
      if (gwLinuxHelper("pirate-audio", a.as<JsonObjectConst>(), &rb, why, sizeof why)) reboot_ = rb;
      else copyStr(problem_, sizeof problem_, why);
    }
    char why[200] = "";
    int y = set_.yPin == Y_20 ? 20 : 24;
    retryAt_ = millis();
    frames_ = 0;
    if (!pihwOpen(y, why, sizeof why)) {
      if (!problem_[0]) copyStr(problem_, sizeof problem_, rebootNeeded() ? "reboot the Pi once to switch the HAT on: its lines are in config.txt, the kernel does not have them yet" : why);
      LOGW(MOD, "%s", problem_);
    } else {
      if (!gfx::fontsLoaded()) LOGW(MOD, "%s", gfx::fontProblem());
      LOGI(MOD, "the display and the buttons are ready");
    }
    btns_.reset();
    touchedAt_ = millis();
    dirty_ = true;
    lit_ = true;
    blSet_ = false;
    memset(swallow_, 0, sizeof swallow_);
    stopThread_ = false;
    th_ = std::thread([this] { readButtons(); });
    return true;
  }
  bool stop() override {
    pins::clear(MOD);
    stopThread_ = true;
    if (th_.joinable()) th_.join();
    if (pihwOpened()) {
      pihwBacklight(false);
      pihwClose();
    }
    return true;
  }

  void loop() override {
    if (!enabled()) return;
    uint32_t now = millis();
    // the button edges the reader thread queued
    for (;;) {
      int b;
      bool d;
      uint32_t at;
      {
        std::lock_guard<std::mutex> g(qmx_);
        if (q_.empty()) break;
        b = q_.front().b; d = q_.front().d; at = q_.front().at;
        q_.pop_front();
      }
      if (b < 0 || b >= NBTN) continue;
      if (d) lastPhys_ = (uint8_t)b;
      b = slotFor((uint8_t)b, rotationNow(), set_.fixedMap);   // the label next to the button says what it does
      if (d) {
        if (!lit_) swallow_[b] = true;   // the screen was dark: this press only wakes it, its release does nothing
        touchedAt_ = now;
        dirty_ = true;
      }
      Ev e = btns_.edge((uint8_t)b, d, at);
      if (!d && b >= 0 && b < NBTN && swallow_[b]) { swallow_[b] = false; continue; }
      handle(e, now);
    }
    {
      Ev t = btns_.tick(now);   // a press there: a tap's release dropped as a bounce, taken once the line settled
      if (t.kind == EV_PRESS && t.btn < NBTN && swallow_[t.btn]) swallow_[t.btn] = false;
      else handle(t, now);
    }
    if (!pihwOpened() && now - retryAt_ > 30000) {   // the display not open: tried again every 30 s, logged when the reason changes
      retryAt_ = now;
      char why[200] = "";
      int y = set_.yPin == Y_20 ? 20 : 24;
      if (pihwOpen(y, why, sizeof why)) {
        problem_[0] = 0;
        LOGI(MOD, "the display and the buttons are ready");
        blSet_ = false;
        dirty_ = true;
      } else if (strcmp(why, problem_) != 0 && !rebootNeeded()) {
        copyStr(problem_, sizeof problem_, why);
        LOGW(MOD, "%s", why);
      }
    }
    if (backlight::advanceDue(set_.rotateS, lit_, now - touchedAt_, now - rotatedAt_)) {   // (shared with the Core2)
      rotatedAt_ = now;   // the next screen by itself (a deck page with a tile held stays)
      if (!btns_.down(BY) && nPages() > 1) { page_ = (page_ + 1) % nPages(); cursor_ = 0; dirty_ = true; }
    }
    if (now - lastTick_ < 66) return;   // at most 15 frames a second
    lastTick_ = now;
    if (now - lastSnap_ >= 1000) {
      lastSnap_ = now;
      gather();
    }
    uint32_t dc = deck::changes();
    if (dc != deckSeen_) { deckSeen_ = dc; dirty_ = true; }
    if (pendId_[0]) pendingRun(now);
    if (layChanges_ != laySeen_) { laySeen_ = layChanges_; dirty_ = true; }
    if (snap_.idLeft) dirty_ = true;
    // a hold tile's ring fills while Y is held
    if (btns_.down(BY) && curKind() == P_DECK) dirty_ = true;
    applyBacklight(now);
    if (dirty_ && lit_ && pihwOpened()) {
      dirty_ = false;
      draw();
      if (pihwFlush(cv_.px, rotationNow())) {
        if (!frames_++) LOGI(MOD, "the first frame is on the display (backlight %s)", lit_ ? "on" : "off");
      }
      else if (!flushWarned_) { flushWarned_ = true; LOGW(MOD, "the display did not take a frame (SPI write failed)"); }
    }
  }

  // ---- the entity: the buttons as presses in ZIGMon -----------------------------------------------------------
  void describe(JsonArray out) override {
    JsonObject e = out.add<JsonObject>();
    e["id"] = EID;
    e["module"] = MOD;
    e["type"] = "button";
    e["input"] = true;
    e["name"] = "Pirate Audio buttons";
    e["actions"].to<JsonArray>();
    JsonArray pr = e["presses"].to<JsonArray>();
    for (const char* p : {"a", "b", "x", "y", "a_hold", "b_hold", "x_hold", "y_hold", "y_long", "a_y"}) pr.add(p);
    JsonArray at = e["attrs"].to<JsonArray>();
    attr(at, "press", "Last press", "string");
    attr(at, "page", "Page", "string");
    attr(at, "presses", "Presses", "number");
    e["confirm"].to<JsonArray>();
  }
  void state(JsonObject out) override { fill(out[EID].to<JsonObject>()); }
  bool stateOf(const char* eid, JsonObject out) override {
    if (strcmp(eid, EID) != 0) return false;
    fill(out);
    return true;
  }
  CommandResult command(const char* eid, const char*, JsonObjectConst) override {
    if (strcmp(eid, EID) != 0) return CommandResult::fail(404, "unknown entity");
    return CommandResult::fail(400, "the Pirate Audio buttons are pressed on the HAT itself");
  }
  void overview(JsonObject out) override {
    char t[220];
    bool dac = pihwDacCard();
    bool rn = rebootNeeded(), live = rn && pihwOpened();
    if (live) snprintf(t, sizeof t, "%s", "the HAT runs; a reboot applies its new settings in config.txt");
    else if (rn) snprintf(t, sizeof t, "%s", "reboot needed to switch the HAT on (its settings are in config.txt)");
    else if (problem_[0]) snprintf(t, sizeof t, "%s", problem_);
    else snprintf(t, sizeof t, "display and buttons ready%s, %lu presses", dac ? ", its DAC plays the sounds" : "", (unsigned long)presses_);
    out["text"] = t;
    out["level"] = problem_[0] ? "warn" : "ok";
    out["detected"] = dac;
    out["reboot_needed"] = rn;
    out["reboot_apply"] = live;   // (1.15.3) it runs already: the reboot only applies changed lines
  }

  // (PROTOCOL.md 26) ZIGMon's screens: POST screens, POST values, GET status
  int zigmonCall(const char* call, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(call, "status")) {
      std::lock_guard<std::mutex> g(lmx_);
      out["have"] = layHave_;
      out["rev"] = layHave_ ? lay_->rev : 0;
      out["screens"] = layHave_ ? lay_->n : 0;
      uint8_t v[pscr::MAX_SCREENS];
      out["showing"] = layHave_ ? pscr::visibleList(*lay_, hour_ * 60 + min_, v) : 0;
      out["presses"] = zPresses_;
      if (layHave_) pscr::summary(*lay_, out["list"].to<JsonArray>());
      return 200;
    }
    if (!post) { err = "POST"; return 405; }
    if (!strcmp(call, "screens")) {
      pscr::Layout* l = new (std::nothrow) pscr::Layout();
      if (!l) { err = "no memory"; return 503; }
      if (!pscr::parseLayout(in, l, err)) { delete l; return 400; }
      {
        std::lock_guard<std::mutex> g(lmx_);
        delete lay_;
        lay_ = l;
        layHave_ = true;
        layChanges_++;
      }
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

  // the module page's status (GET /api/m/pirateaudio/x/status) and its backlight test (POST .../x/backlight)
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    // (PROTOCOL.md 26) the screens as ZIGMon sends them, also from the gateway's own admin (a layout tried by hand)
    if (!strcmp(nm, "screens") || !strcmp(nm, "values")) return zigmonCall(nm, post, in, out, err);
    if (!strcmp(nm, "screens_status")) return zigmonCall("status", false, in, out, err);
    if (!strcmp(nm, "status")) {
      out["detected"] = pihwDacCard();
      out["configured"] = pihwConfigured();
      out["spi"] = pihwSpiPresent();
      out["reboot_needed"] = rebootNeeded();
      out["display"] = pihwOpened();
      out["reboot_apply"] = rebootNeeded() && pihwOpened();   // (1.15.3) the HAT runs: a reboot applies new lines
      out["page"] = pageName();
      out["cursor"] = cursor_;        // (1.15.3) the deck's highlighted tile (-1: none that runs)
      out["last_run"] = lastRun_;     // sent / refused / nothing
      out["toast"] = millis() - toastAt_ < 2000 ? toast_ : "";
      out["font"] = gfx::fontsLoaded();
      if (!gfx::fontsLoaded()) out["font_problem"] = gfx::fontProblem();
      out["problem"] = problem_;
      out["frames"] = frames_;
      out["lit"] = lit_;
      out["pwm"] = pihwPwm();
      // (1.15.1) how the brightness is made: "pwm" (hardware), "soft" (software PWM on the line: works at once, no reboot)
      out["backlight_mode"] = pihwBacklightMode();
      out["pwm_problem"] = pihwPwmProblem();
      out["pwm_configured"] = pihwConfiguredPwm();
      out["level"] = blLevel_;
      out["preview"] = previewing(millis());
      out["page"] = pageName();
      out["press"] = lastPress_;
      out["physical"] = btnName(lastPhys_);
      out["action"] = lastAction_;
      out["presses"] = presses_;
      out["can_reboot"] = gwLinuxCanReboot();
      JsonArray pins = out["pins"].to<JsonArray>();
      for (const auto& c : kPins) {
        JsonObject o = pins.add<JsonObject>();
        o["gpio"] = c.pin;
        o["role"] = c.role;
      }
      return 200;
    }
    // (1.15.1) the page's sliders: a value tried at once, not saved; back to the saved settings after a while untouched
    // {"brightness": 1-100} or {"level": 0-100} the backlight at that level; {"rotation": 0|90|180|270} the picture
    // turned so; {"end": true} back now. Saving the settings ends it too.
    if (!strcmp(nm, "preview") && post) {
      uint32_t now = millis();
      if (in["end"] | false) { previewUntil_ = 0; prevLevel_ = -1; prevRot_ = -1; blSet_ = false; dirty_ = true; return 200; }
      long n;
      bool any = false;
      for (const char* k : {"brightness", "level"}) {
        if (in[k].isNull()) continue;
        if (!jsonLong(in[k], &n) || n < 0 || n > 100) { err = String(k) + ": 0 to 100"; return 400; }
        prevLevel_ = (int)n;
        any = true;
      }
      if (!in["rotation"].isNull()) {
        const char* rv = in["rotation"].is<const char*>() ? in["rotation"].as<const char*>() : nullptr;
        long v = rv ? atol(rv) : (jsonLong(in["rotation"], &n) ? n : -1);
        if (v != 0 && v != 90 && v != 180 && v != 270) { err = "rotation: 0, 90, 180 or 270"; return 400; }
        prevRot_ = (int)v;
        dirty_ = true;
        any = true;
      }
      if (!any) { err = "brightness, level, rotation or end"; return 400; }
      previewUntil_ = now + previewMs();
      if (!previewUntil_) previewUntil_ = 1;
      touchedAt_ = now;
      out["until_ms"] = previewMs();
      return 200;
    }
    if (!strcmp(nm, "backlight") && post) {
      if (!pihwOpened()) { err = problem_[0] ? problem_ : "the display is not open"; return 409; }
      touchedAt_ = millis();
      blSet_ = false;   // applied again on the next frame: lit, and drawn
      dirty_ = true;
      return 200;
    }
    err = "not found";
    return 404;
  }

  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    JsonObject r = f.add<JsonObject>();
    r["key"] = "rotation"; r["label"] = "Rotation"; r["type"] = "select";
    JsonArray ro = r["options"].to<JsonArray>();
    for (const char* o : {"0", "90", "180", "270"}) { JsonObject x = ro.add<JsonObject>(); x["value"] = o; x["label"] = o; }
    r["help"] = "How the picture is turned on the panel. 270: the labels on screen sit next to the buttons A, B, X, Y; with another "
                "rotation the buttons turn with the picture (each does what the label next to it says)";
    JsonObject y = f.add<JsonObject>();
    y["key"] = "y_pin"; y["label"] = "Y button"; y["type"] = "select";
    JsonArray yo = y["options"].to<JsonArray>();
    for (const char* o : {"auto", "24", "20"}) {
      JsonObject x = yo.add<JsonObject>();
      x["value"] = o;
      x["label"] = !strcmp(o, "auto") ? "auto (GPIO 24)" : !strcmp(o, "24") ? "GPIO 24" : "GPIO 20 (before 2020)";
    }
    y["help"] = "GPIO 24 on today's HATs, GPIO 20 on those from before 23 Jan 2020 (GPIO 20 is also the DAC's I2S line: "
                "on such a board Y works only while the DAC is off)";
    JsonObject bm = f.add<JsonObject>();
    bm["key"] = "button_map"; bm["label"] = "Buttons"; bm["type"] = "select";
    JsonArray bmo = bm["options"].to<JsonArray>();
    for (const char* o : {"turn", "fixed"}) {
      JsonObject x = bmo.add<JsonObject>();
      x["value"] = o;
      x["label"] = !strcmp(o, "turn") ? "turn with the picture" : "as printed on the board";
    }
    bm["help"] = "Turn with the picture: each button does what the label on screen next to it says. As printed: A, B, X and Y do "
                 "their own thing whatever the rotation (if the labels and the buttons disagree on your panel)";
    JsonObject b = f.add<JsonObject>();
    b["key"] = "brightness"; b["label"] = "Brightness"; b["type"] = "number"; b["min"] = 1; b["max"] = 100; b["unit"] = "%";
    b["help"] = "The backlight while the screen is in use";
    JsonObject d = f.add<JsonObject>();
    d["key"] = "dark_after_s"; d["label"] = "Dim after"; d["type"] = "number"; d["min"] = 0; d["max"] = 3600; d["unit"] = "s";
    d["help"] = "Untouched this long, the backlight dims to the level below (0 = never); a press wakes it";
    JsonObject dl = f.add<JsonObject>();
    dl["key"] = "dim_level"; dl["label"] = "Dimmed brightness"; dl["type"] = "number"; dl["min"] = 0; dl["max"] = 50; dl["unit"] = "%";
    dl["help"] = "0 = dark (then the first press only wakes it)";
    JsonObject sc = f.add<JsonObject>();
    sc["key"] = "screens"; sc["label"] = "Screens"; sc["type"] = "text"; sc["max_len"] = 90;
    sc["help"] = "Which screens, in their order, by name: home, now (what plays), deck (all its pages), zigmon (the screens "
                 "laid out in ZIGMon), clock, network, system, gateway. Example: home,now,deck,zigmon,clock,network,system,gateway";
    JsonObject rs = f.add<JsonObject>();
    rs["key"] = "rotate_s"; rs["label"] = "Next screen by itself"; rs["type"] = "number"; rs["min"] = 0; rs["max"] = 60; rs["unit"] = "s";
    rs["help"] = "Untouched this long, the next screen shows (0 = never; 5 to 60 s)";
    JsonObject ds = f.add<JsonObject>();
    ds["key"] = "deck_style"; ds["label"] = "Deck pages as"; ds["type"] = "select";
    JsonArray dso = ds["options"].to<JsonArray>();
    for (const char* const* o2 : {(const char* const[]){"tiles", "Tiles (the deck's grid)"}, (const char* const[]){"list", "A list"},
                                  (const char* const[]){"big", "One big value at a time"}}) {
      JsonObject x = dso.add<JsonObject>();
      x["value"] = o2[0];
      x["label"] = o2[1];
    }
    ds["help"] = "How the deck's pages show; X moves, Y runs as always";
    JsonObject nf = f.add<JsonObject>();
    nf["key"] = "night_from"; nf["label"] = "Night from"; nf["type"] = "number"; nf["min"] = 0; nf["max"] = 23; nf["unit"] = "h";
    nf["help"] = "From this hour the backlight is at the night level (the same hour in both = no night)";
    JsonObject nt = f.add<JsonObject>();
    nt["key"] = "night_to"; nt["label"] = "Night until"; nt["type"] = "number"; nt["min"] = 0; nt["max"] = 23; nt["unit"] = "h";
    JsonObject nl = f.add<JsonObject>();
    nl["key"] = "night_level"; nl["label"] = "Night brightness"; nl["type"] = "number"; nl["min"] = 0; nl["max"] = 50; nl["unit"] = "%";
    nl["help"] = "0 = dark at night (a press shows it for a while)";
    JsonObject o = f.add<JsonObject>();
    o["key"] = "off_in_silent"; o["label"] = "Off in silent mode"; o["type"] = "bool";
    o["help"] = "The backlight off while silent mode is on (a press shows it for 15 s)";
  }
  void settingsGet(JsonObject v) override {
    char r[8];
    snprintf(r, sizeof r, "%d", set_.rotation);
    v["rotation"] = r;
    v["y_pin"] = yPinName(set_.yPin);
    v["button_map"] = set_.fixedMap ? "fixed" : "turn";
    v["dark_after_s"] = set_.darkS;
    v["brightness"] = set_.brightness;
    v["dim_level"] = set_.dimLevel;
    char sc[96];
    screensText(set_.screens, sc, sizeof sc);
    v["screens"] = sc;
    v["rotate_s"] = set_.rotateS;
    v["deck_style"] = set_.deckStyle == 1 ? "list" : set_.deckStyle == 2 ? "big" : "tiles";
    v["night_from"] = set_.nightFrom;
    v["night_to"] = set_.nightTo;
    v["night_level"] = set_.nightLevel;
    v["off_in_silent"] = set_.offSilent;
  }
  bool settingsSet(JsonObjectConst in, String& err) override {
    Set s = set_;
    long n;
    if (!in["rotation"].isNull()) {
      const char* rv = in["rotation"].is<const char*>() ? in["rotation"].as<const char*>() : nullptr;
      long v = rv ? atol(rv) : (jsonLong(in["rotation"], &n) ? n : -1);
      if (v != 0 && v != 90 && v != 180 && v != 270) { err = "rotation: 0, 90, 180 or 270"; return false; }
      s.rotation = (int16_t)v;
    }
    if (!in["button_map"].isNull()) {
      const char* m = in["button_map"] | "";
      if (strcmp(m, "turn") != 0 && strcmp(m, "fixed") != 0) { err = "button_map: turn or fixed"; return false; }
      s.fixedMap = !strcmp(m, "fixed");
    }
    if (!in["y_pin"].isNull()) {
      int y = yPinOf(in["y_pin"].as<const char*>());
      if (y < 0) { err = "y_pin: auto, 24 or 20"; return false; }
      s.yPin = (uint8_t)y;
    }
    if (!in["dark_after_s"].isNull()) {
      if (!jsonLong(in["dark_after_s"], &n) || n < 0 || n > 3600) { err = "dark_after_s: 0 to 3600"; return false; }
      s.darkS = (uint16_t)n;
    }
    if (!in["brightness"].isNull()) {
      if (!jsonLong(in["brightness"], &n) || n < 1 || n > 100) { err = "brightness: 1 to 100"; return false; }
      s.brightness = (uint8_t)n;
    }
    if (!in["dim_level"].isNull()) {
      if (!jsonLong(in["dim_level"], &n) || n < 0 || n > 50) { err = "dim_level: 0 to 50"; return false; }
      s.dimLevel = (uint8_t)n;
    }
    if (!in["screens"].isNull()) {
      ScreenList l;
      if (!in["screens"].is<const char*>() || !screensParse(in["screens"].as<const char*>(), &l)) {
        err = "screens: names from home, now, deck, zigmon, clock, network, system, gateway, each once (comma between)";
        return false;
      }
      s.screens = l;
    }
    if (!in["rotate_s"].isNull()) {
      if (!jsonLong(in["rotate_s"], &n) || n < 0 || n > 60 || (n > 0 && n < 5)) { err = "rotate_s: 0, or 5 to 60"; return false; }
      s.rotateS = (uint8_t)n;
    }
    if (!in["deck_style"].isNull()) {
      const char* d = in["deck_style"] | "";
      if (strcmp(d, "tiles") && strcmp(d, "list") && strcmp(d, "big")) { err = "deck_style: tiles, list or big"; return false; }
      s.deckStyle = !strcmp(d, "list") ? 1 : !strcmp(d, "big") ? 2 : 0;
    }
    if (!in["night_from"].isNull()) {
      if (!jsonLong(in["night_from"], &n) || n < 0 || n > 23) { err = "night_from: 0 to 23"; return false; }
      s.nightFrom = (int8_t)n;
    }
    if (!in["night_to"].isNull()) {
      if (!jsonLong(in["night_to"], &n) || n < 0 || n > 23) { err = "night_to: 0 to 23"; return false; }
      s.nightTo = (int8_t)n;
    }
    if (!in["night_level"].isNull()) {
      if (!jsonLong(in["night_level"], &n) || n < 0 || n > 50) { err = "night_level: 0 to 50"; return false; }
      s.nightLevel = (uint8_t)n;
    }
    if (!in["off_in_silent"].isNull()) {
      if (!in["off_in_silent"].is<bool>()) { err = "off_in_silent: true or false"; return false; }
      s.offSilent = in["off_in_silent"].as<bool>();
    }
    Preferences p;
    if (!p.begin(NVS, false)) { err = "NVS refused"; return false; }
    p.putUShort("rot", (uint16_t)s.rotation);
    p.putUChar("ypin", s.yPin);
    p.putBool("bfix", s.fixedMap);
    p.putUShort("dark", s.darkS);
    p.putBool("offs", s.offSilent);
    p.putUChar("bri", s.brightness);
    p.putUChar("diml", s.dimLevel);
    char sc[96];
    screensText(s.screens, sc, sizeof sc);
    p.putString("scr", sc);
    p.putUChar("rot_s", s.rotateS);
    p.putChar("nfrom", s.nightFrom);
    p.putChar("nto", s.nightTo);
    p.putUChar("nlvl", s.nightLevel);
    p.putUChar("dstyle", s.deckStyle);
    p.end();
    bool reopen = s.yPin != set_.yPin;
    // (1.15.0) a new list of screens starts at its first one (not wherever the old list's index lands)
    bool newList = s.screens.n != set_.screens.n || memcmp(s.screens.kind, set_.screens.kind, s.screens.n) != 0;
    set_ = s;
    if (newList) { page_ = 0; cursor_ = 0; }
    touchedAt_ = millis();
    previewUntil_ = 0; prevLevel_ = -1; prevRot_ = -1;   // (1.15.1) saved: what was tried is now the setting
    blSet_ = false;   // and applied on the next frame (66 ms), not when the level happens to change
    dirty_ = true;
    if (reopen && enabled() && pihwOpened()) {
      char why[160];
      pihwOpen(s.yPin == Y_20 ? 20 : 24, why, sizeof why);
    }
    return true;
  }

 private:
  struct Edge { int b; bool d; uint32_t at; };
  struct PinUse { int pin; const char* role; };
  // Pimoroni's pinout: the display on SPI0 (7 CS, 9 D/C, 10 MOSI, 11 SCLK, 13 backlight), the buttons, the DAC's
  // I2S (18, 19, 21) and the amplifier's enable (25)
  static constexpr PinUse kPins[] = {{5, "button A"}, {6, "button B"}, {16, "button X"}, {24, "button Y"},
                                     {7, "display CS"}, {9, "display D/C"}, {10, "display MOSI"}, {11, "display SCLK"},
                                     {13, "display backlight"}, {18, "DAC I2S BCLK"}, {19, "DAC I2S LRCLK"}, {20, "I2S DIN (held by the DAC)"},
                                     {21, "DAC I2S DATA"},
                                     {25, "amplifier enable"}};
  // config.txt changed since this boot (the helper writes down the boot's id) or its lines are not in effect
  bool rebootNeeded() const {
    if (const char* fk = getenv("ZGW_PI_FAKE")) {   // the tests: a "reboot-pending" file in the fake says one is due
      std::string p = std::string(fk) + "/reboot-pending";
      return access(p.c_str(), F_OK) == 0;
    }
    if (!pihwConfigured()) return false;
    auto rd = [](const std::string& p) {
      FILE* f = fopen(p.c_str(), "r");
      char b[64] = "";
      if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
      return std::string(b);
    };
    std::string mark = rd(std::string(gwLinuxDataDir()) + "/helper/reboot-pending");
    if (!mark.empty() && mark == rd("/proc/sys/kernel/random/boot_id")) return true;
    return !pihwSpiPresent() || !pihwDacCard();
  }

  static void attr(JsonArray at, const char* k, const char* l, const char* t) {
    JsonObject a = at.add<JsonObject>();
    a["key"] = k; a["label"] = l; a["type"] = t;
  }
  void fill(JsonObject o) {
    o["value"] = lastPress_[0] ? lastPress_ : "";
    JsonObject a = o["attrs"].to<JsonObject>();
    a["press"] = lastPress_;
    a["page"] = pageName();
    a["presses"] = presses_;
  }

  void readButtons() {
    while (!stopThread_) {
      int b;
      bool d;
      if (!pihwButton(&b, &d, 50)) continue;
      std::lock_guard<std::mutex> g(qmx_);
      if (q_.size() < 64) q_.push_back(Edge{b, d, (uint32_t)millis()});
    }
  }

  // ---- what a press does ----------------------------------------------------------------------------------
  int nPages() const { return pageCount(set_.screens, snap_.audio, deck::pages(), zPages()); }
  PageKind curKind() const { return pageAt(set_.screens, page_, snap_.audio, deck::pages(), zPages()).kind; }
  const char* pageName() const {
    PageRef r = pageAt(set_.screens, page_, snap_.audio, deck::pages(), zPages());
    return r.kind == P_NOW ? "now playing" : pageKindName(r.kind);
  }
  // (1.15.0) a ZIGMon screen's X that wants a hold
  bool xHoldNow() {
    PageRef r = pageAt(set_.screens, page_, snap_.audio, deck::pages(), zPages());
    if (r.kind != P_ZIGMON) return false;
    pscr::Act x, y;
    return screenActs(r.deck, &x, &y) && x.hold;
  }
  bool tileHoldNow() {
    PageRef r = pageAt(set_.screens, page_, snap_.audio, deck::pages(), zPages());
    if (r.kind == P_ZIGMON) {
      pscr::Act x, y;
      return screenActs(r.deck, &x, &y) && y.hold;
    }
    if (r.kind != P_DECK) return false;
    core2::Page p;
    if (!deck::pageCopy(r.deck, &p)) return false;
    bool ok[core2::DECK_MAX_TILES];
    runnable(p, ok);
    cursor_ = cursorKeep(cursor_, ok, p.n);
    return cursor_ >= 0 && p.tiles[cursor_].hold;
  }
  // (1.16.3) the tile under the cursor has a long press (ZIGMon's timer)
  bool tileLongNow() {
    PageRef r = pageAt(set_.screens, page_, snap_.audio, deck::pages(), zPages());
    if (r.kind != P_DECK) return false;
    core2::Page p;
    if (!deck::pageCopy(r.deck, &p)) return false;
    bool ok[core2::DECK_MAX_TILES];
    runnable(p, ok);
    int c = cursorKeep(cursor_, ok, p.n);
    return c >= 0 && p.tiles[c].longPress;
  }
  // (1.15.3) the tiles X stops on: those that do something, not a reading or a status (ZIGMon's "ro"); "one big value"
  // shows every tile in turn, so there it stops on all of them. Returns how many.
  int runnable(const core2::Page& p, bool* ok) const {
    // (1.15.4) never an empty slot, in any style
    for (int i = 0; i < p.n && i < core2::DECK_MAX_TILES; i++) ok[i] = !p.tiles[i].gap && (set_.deckStyle == 2 || !p.tiles[i].ro);
    return cursorRunnable(ok, p.n);
  }
  static int runCount(const core2::Page& p) {
    int c = 0;
    for (int i = 0; i < p.n; i++) c += core2::tileRuns(p.tiles[i]) ? 1 : 0;
    return c;
  }
  // the X and Y corners of a deck page: X only when it has somewhere to go, Y what a press does here
  void deckHints(const core2::Page& p) {
    int runs = runCount(p);
    bool ok[core2::DECK_MAX_TILES];
    int stops = runnable(p, ok);
    if (stops >= 2) hint(2, "next");
    if (!shown(p)) return;
    if (cursor_ >= 0 && cursor_ < p.n && p.tiles[cursor_].ro) hint(3, runs ? "shows only" : "only readings");
    else hint(3, !runs ? "only readings" : cursor_ >= 0 && cursor_ < p.n && p.tiles[cursor_].hold ? "hold: run" : "run");
  }
  // (1.15.4) the tiles a page shows: not its empty slots
  static int shown(const core2::Page& p) {
    int c = 0;
    for (int i = 0; i < p.n; i++) c += p.tiles[i].gap ? 0 : 1;
    return c;
  }
  // (1.15.4) the tile's state as the screens' colour (pscr::Col): lit on, an alert, busy; off and unknown dim
  static int lookCol(uint8_t st) {
    return st == core2::T_ON ? pscr::C_OK : st == core2::T_ALERT ? pscr::C_CRIT : st == core2::T_BUSY ? pscr::C_INFO : pscr::C_DIM;
  }
  static uint16_t accent565(uint32_t v) { return gfx::rgb((uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v); }
  void handle(const Ev& e, uint32_t now) {
    if (e.kind == EV_NONE) return;
    if (e.kind != EV_COMBO && e.btn < NBTN && swallow_[e.btn]) return;   // held after waking the screen
    bool dark = !lit_;
    Action a = actionFor(e, curKind(), dark, tileHoldNow(), xHoldNow(), tileLongNow());
    if (a == A_NONE) return;
    touchedAt_ = now;
    dirty_ = true;
    PageRef r = pageAt(set_.screens, page_, snap_.audio, deck::pages(), zPages());
    switch (a) {
      case A_WAKE: break;
      case A_PAGE_PREV: page_ = (page_ - 1 + nPages()) % nPages(); cursor_ = 0; break;
      case A_PAGE_NEXT: page_ = (page_ + 1) % nPages(); cursor_ = 0; break;
      case A_TILE_NEXT:
      case A_TILE_PREV: {   // (1.15.3) only the tiles that do something; X held: the one before
        core2::Page p;
        if (deck::pageCopy(r.deck, &p)) {
          bool ok[core2::DECK_MAX_TILES];
          if (!runnable(p, ok)) toast(shown(p) ? "Nothing to run: only readings" : "No tiles on this page", now);
          cursor_ = cursorStep(cursor_, ok, p.n, a == A_TILE_PREV ? -1 : 1);
        }
        break;
      }
      case A_TILE_RUN:
      case A_TILE_HOLD: {
        core2::Page p;
        p.n = 0;
        bool ok[core2::DECK_MAX_TILES];
        if (!deck::pageCopy(r.deck, &p) || !runnable(p, ok) || cursor_ < 0 || cursor_ >= p.n || !core2::tileRuns(p.tiles[cursor_])) {
          toast(!shown(p) ? "No tiles on this page" : runCount(p) ? "Only a reading" : "Nothing to run: only readings", now);
          lastRun_ = "nothing";
          break;
        }
        if (deck::press(r.deck, cursor_, a == A_TILE_HOLD && p.tiles[cursor_].longPress)) {
          // (1.15.3) what it did, said on the screen: "Sent", then the tile's new state when ZIGMon answers
          copyStr(pendId_, sizeof pendId_, p.tiles[cursor_].id);
          copyStr(pendLabel_, sizeof pendLabel_, p.tiles[cursor_].label);
          pendAt_ = now;
          toast("Sent", now);
          lastRun_ = "sent";
        } else {
          toast(deck::on() ? "Not run" : "The deck is off", now);
          lastRun_ = "refused";
        }
        flashAt_ = now;
        break;
      }
      case A_SCREEN_X:
      case A_SCREEN_Y:
        if (screenPress(r.deck, a == A_SCREEN_X ? 'x' : 'y', e.kind == EV_HOLD)) flashAt_ = now;
        break;
      case A_VOL_UP:
      case A_VOL_DOWN: audioCmd("audio.volume", "set", volumeStep(snap_.volume, a == A_VOL_UP ? 1 : -1, 100)); break;
      case A_STOP_ALL: audioCmd("audio.stop", "press", -1); toast("Stopped", now); break;
      case A_IDENTIFY: {
        String err;
        Guard g;
        signal::identify(10, "the Pirate Audio buttons", err);
        break;
      }
      default: break;
    }
    if (a != A_WAKE) {
      // the entity's press
      const char* p = e.kind == EV_COMBO ? "a_y" : nullptr;
      char buf[12];
      if (!p) {
        snprintf(buf, sizeof buf, "%s%s", btnName(e.btn), e.kind == EV_HOLD ? "_hold" : e.kind == EV_LONG ? "_long" : "");
        p = buf;
      }
      copyStr(lastPress_, sizeof lastPress_, p);
      copyStr(lastAction_, sizeof lastAction_, actionName(a));
      presses_++;
      char js[80];
      snprintf(js, sizeof js, "{\"press\":\"%s\",\"action\":\"%s\"}", lastPress_, actionName(a));
      Guard g;
      events::emitEntityWith(EID, "press", js);
    }
  }
  void audioCmd(const char* eid, const char* act, int value) {
    Module* m = registry::find("audio");
    if (!m || !m->enabled()) return;
    JsonDocument d(jsonAlloc());
    if (value >= 0) d["value"] = value;
    Guard g;
    m->command(eid, act, d.as<JsonObjectConst>());
    if (value >= 0) snap_.volume = value;
  }
  // (1.15.3) the tile run by Y: ZIGMon's answer (its new state) said on the screen, or that none came in 8 s
  void pendingRun(uint32_t now) {
    core2::Page p;
    for (int pg = 0; pg < deck::pages(); pg++) {
      if (!deck::pageCopy(pg, &p)) continue;
      for (int i = 0; i < p.n; i++) {
        const core2::Tile& t = p.tiles[i];
        if (strcmp(t.id, pendId_) || t.state == core2::T_BUSY) continue;
        char m[48];
        const char* st = t.state == core2::T_ON ? "on" : t.state == core2::T_ALERT ? "alarm" : t.state == core2::T_OFF ? "off" : "done";
        snprintf(m, sizeof m, "%s: %s", t.label[0] ? t.label : pendLabel_, t.value[0] ? t.value : st);
        toast(m, now);
        pendId_[0] = 0;
        dirty_ = true;
        return;
      }
    }
    if (now - pendAt_ > 8000) {
      toast("No answer from ZIGMon", now);
      pendId_[0] = 0;
      dirty_ = true;
    }
  }
  void toast(const char* t, uint32_t now) { copyStr(toast_, sizeof toast_, t); toastAt_ = now; }

  // (1.15.1) a value the page's slider tries (x/preview): until previewUntil_
  bool previewing(uint32_t now) {
    if (!previewUntil_) return false;
    if ((int32_t)(previewUntil_ - now) > 0) return true;
    previewUntil_ = 0; prevLevel_ = -1;
    if (prevRot_ >= 0) { prevRot_ = -1; dirty_ = true; }
    return false;
  }
  static uint32_t previewMs() {
    const char* e = getenv("ZGW_PIRATE_PREVIEW_MS");
    long v = e && *e ? atol(e) : 0;
    return v > 0 ? (uint32_t)v : 10000u;
  }
  int rotationNow() const { return prevRot_ >= 0 ? prevRot_ : set_.rotation; }
  void applyBacklight(uint32_t now) {
    if (previewing(now) && prevLevel_ >= 0) {
      if (prevLevel_ != blLevel_ || !blSet_) {
        bool wasLit = lit_;
        lit_ = prevLevel_ > 0;
        blSet_ = true;
        blLevel_ = prevLevel_;
        if (pihwOpened()) pihwBacklightLevel(prevLevel_);
        if (lit_ && !wasLit) dirty_ = true;
      }
      return;
    }
    // (backlight_logic.h, shared with the Core2's screen) in use, night, dimmed, off in silent mode, identify
    backlight::Set bs{set_.brightness, set_.dimLevel, set_.nightLevel, set_.darkS, set_.nightFrom, set_.nightTo, set_.offSilent};
    int level = backlight::level(bs, hour_, now - touchedAt_, snap_.silent, snap_.idLeft != 0).level;
    bool want = level > 0;
    if (level != blLevel_ || !blSet_) {
      bool wasLit = lit_;
      lit_ = want;
      blSet_ = true;
      blLevel_ = level;
      if (pihwOpened()) pihwBacklightLevel(level);
      if (want && !wasLit) dirty_ = true;
    }
  }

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
      copyStr(s.ssid, sizeof s.ssid, s.wifi ? net::ssid().c_str() : "");
      copyStr(s.host, sizeof s.host, net::hostname());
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
        JsonDocument v(jsonAlloc());
        a->settingsGet(v.to<JsonObject>());
        copyStr(s.output, sizeof s.output, v["output"] | "");
      }
      s.silent = silent::on();
    }
    s.idLeft = signal::identifyLeftS();
    copyStr(s.fw, sizeof s.fw, GW_FW_VERSION);
    JsonDocument h(jsonAlloc());
    gwLinuxHostJson(h.to<JsonObject>());
    s.ramTotal = h["ram_total"] | 0ULL;
    s.ramAvail = h["ram_avail"] | 0ULL;
    s.diskTotal = h["disk_total"] | 0ULL;
    s.diskFree = h["disk_free"] | 0ULL;
    s.tempC = h["temp_c"].isNull() ? -100.0f : h["temp_c"].as<float>();
    s.piUp = h["uptime"] | 0u;
    s.load10 = h["load"].is<JsonArray>() ? (int)(h["load"][0].as<double>() * 10 + 0.5) : -1;
    s.gwUp = (uint32_t)(millis() / 1000);
    if (clockSet()) {
      time_t t = (time_t)nowUnix();
      struct tm lt;
      localtime_r(&t, &lt);
      strftime(s.clock, sizeof s.clock, "%H:%M", &lt);
      hour_ = lt.tm_hour;
      sec_ = lt.tm_sec;
      min_ = lt.tm_min;
      strftime(s.date, sizeof s.date, "%a %d.%m.%Y", &lt);
    } else {
      copyStr(s.clock, sizeof s.clock, "--:--");
      copyStr(s.date, sizeof s.date, "clock not set");
    }
    s.gwUp = s.gwUp / 60;   // compared by the minute: a redraw a minute, not a second
    s.piUp = s.piUp / 60;
    s.ramAvail /= 1048576 * 4;   // by 4 MB
    s.ramAvail *= 1048576ULL * 4;
    s.diskFree /= 1048576 * 16;
    s.diskFree *= 1048576ULL * 16;
    s.tempC = roundf(s.tempC);
    if (memcmp(&s, &snap_, sizeof s) != 0) {
      snap_ = s;
      dirty_ = true;
    }
    if (page_ >= nPages()) page_ = 0;
  }

  // ---- drawing ------------------------------------------------------------------------------------------------
  void hint(int corner, const char* t) {   // the button's corner: 0 A top-left, 1 B bottom-left, 2 X top-right, 3 Y bottom-right
    if (!t || !*t) return;
    int w = cv_.measure(t, 11) + 12, x = corner >= 2 ? 240 - w - 4 : 4, y = (corner & 1) ? 214 : 4;
    cv_.round(x, y, w, 20, 10, gfx::PANEL2);
    cv_.text(x + w / 2, y + 14, t, 11, gfx::DIM, gfx::CENTER);
  }
  void dots() {
    int n = nPages();
    int w = n * 10;
    for (int i = 0; i < n; i++) cv_.disc(120 - w / 2 + 5 + i * 10, 229, i == page_ ? 3.2f : 2.2f, i == page_ ? gfx::TEXT : gfx::LINE2);
  }
  static void mb(char* out, size_t cap, uint64_t b) { snprintf(out, cap, "%llu MB", (unsigned long long)(b / 1048576)); }
  void bar(int x, int y, int w, int h, int pct, uint16_t c) {
    cv_.round(x, y, w, h, h / 2, gfx::LINE);
    if (pct > 0) cv_.round(x, y, w * (pct > 100 ? 100 : pct) / 100 < h ? h : w * (pct > 100 ? 100 : pct) / 100, h, h / 2, c);
  }

  void draw() {
    if (snap_.idLeft && ((millis() / 250) & 1)) { cv_.fill(gfx::WHITE); return; }
    cv_.fill(gfx::BG);
    PageRef r = pageAt(set_.screens, page_, snap_.audio, deck::pages(), zPages());
    if (r.kind == P_HOME) home();
    else if (r.kind == P_NOW) now();
    else if (r.kind == P_DECK) { if (set_.deckStyle == 1) deckList(r.deck); else if (set_.deckStyle == 2) deckBig(r.deck); else deckPage(r.deck); }
    else if (r.kind == P_CLOCK) clockPage();
    else if (r.kind == P_NETWORK) networkPage();
    else if (r.kind == P_SYSTEM) systemPage();
    else if (r.kind == P_ZIGMON) zigmonPage(r.deck);
    else gatewayPage();
    dots();
    if (toast_[0] && millis() - toastAt_ < 2000) {
      int w = cv_.measure(toast_, 15, true) + 28;
      if (w > 232) w = 232;   // (1.15.3) a tile's name in it: kept on the screen
      cv_.round(120 - w / 2, 104, w, 32, 16, gfx::INFO);
      cv_.text(120, 126, toast_, 15, gfx::BG, gfx::CENTER, true, w - 20);
      dirty_ = true;
    }
  }
  void home() {
    char t[64];
    hint(0, "‹");
    hint(1, "›");
    cv_.text(120, 96, snap_.clock, 58, gfx::TEXT, gfx::CENTER, true);
    cv_.text(120, 120, snap_.date, 14, gfx::DIM, gfx::CENTER);
    cv_.round(16, 136, 208, 70, 14, gfx::PANEL);
    cv_.text(28, 158, snap_.name, 15, gfx::TEXT, gfx::LEFT, true, 184);
    // Wi-Fi bars
    int bars = !snap_.wifi ? 0 : snap_.rssi > -55 ? 4 : snap_.rssi > -67 ? 3 : snap_.rssi > -78 ? 2 : 1;
    for (int i = 0; i < 4; i++) cv_.round(196 + i * 6, 156 - 4 - i * 3, 4, 4 + i * 3, 1, i < bars ? gfx::OK : gfx::LINE2);
    cv_.text(28, 178, snap_.ip[0] ? snap_.ip : "no network", 12, gfx::DIM);
    uint16_t zc = !snap_.paired ? gfx::DIM : snap_.zigmonSeen ? gfx::OK : gfx::WARN;
    cv_.disc(32, 194, 4, zc);
    snprintf(t, sizeof t, "%s", !snap_.paired ? "not paired with ZIGMon" : snap_.zigmonSeen ? snap_.zigmonName : "ZIGMon not seen lately");
    cv_.text(42, 198, t, 12, gfx::DIM, gfx::LEFT, false, 120);
    if (snap_.crit || snap_.warn) {
      snprintf(t, sizeof t, "%d %s", snap_.crit + snap_.warn, snap_.crit ? "critical" : "warn");
      int w = cv_.measure(t, 11, true) + 14;
      cv_.round(214 - w, 186, w, 18, 9, snap_.crit ? gfx::CRIT : gfx::WARN);
      cv_.text(214 - w / 2, 199, t, 11, gfx::BG, gfx::CENTER, true);
    }
  }
  void now() {
    char t[64];
    hint(2, "+");
    hint(3, "−  hold: stop");
    int v = snap_.volume < 0 ? 0 : snap_.volume;
    // the ring: 270° from bottom-left round to bottom-right
    cv_.arc(120, 104, 74, 10, 225, 360, gfx::LINE);
    cv_.arc(120, 104, 74, 10, 0, 135, gfx::LINE);
    float end = 225 + 270.0f * v / 100;
    uint16_t rc = snap_.playing ? gfx::OK : gfx::INFO;
    if (end <= 360) cv_.arc(120, 104, 74, 10, 225, end, rc);
    else { cv_.arc(120, 104, 74, 10, 225, 360, rc); cv_.arc(120, 104, 74, 10, 0, end - 360, rc); }
    snprintf(t, sizeof t, "%d", v);
    cv_.text(120, 118, t, 44, gfx::TEXT, gfx::CENTER, true);
    cv_.text(120, 138, "volume %", 11, gfx::DIM, gfx::CENTER);
    // what plays
    cv_.text(120, 186, snap_.playing ? (snap_.audioTitle[0] ? snap_.audioTitle : "Playing") : "Nothing plays", 15,
             snap_.playing ? gfx::TEXT : gfx::DIM, gfx::CENTER, true, 200);
    const char* where = !strcmp(snap_.output, "bluetooth") ? (snap_.audioPeer[0] ? snap_.audioPeer : "Bluetooth speaker")
                        : !strcmp(snap_.output, "both") ? "the HAT + Bluetooth" : "the HAT's headphones";
    snprintf(t, sizeof t, "to %s", where);
    cv_.text(120, 204, t, 11, gfx::DIM, gfx::CENTER, false, 200);
    int pct = snap_.levelDb <= -60 ? 0 : snap_.levelDb >= 0 ? 100 : (snap_.levelDb + 60) * 100 / 60;
    if (snap_.playing) bar(70, 150, 100, 5, pct, pct > 85 ? gfx::CRIT : pct > 60 ? gfx::WARN : gfx::OK);
  }
  void deckPage(int dp) {
    core2::Page p;
    if (!deck::pageCopy(dp, &p)) return;
    bool okT[core2::DECK_MAX_TILES];
    runnable(p, okT);
    cursor_ = cursorKeep(cursor_, okT, p.n);
    cv_.text(120, 22, p.name, 14, gfx::TEXT, gfx::CENTER, true, 150);
    deckHints(p);
    int cols = p.cols ? p.cols : 2, rows = p.rows ? p.rows : 2;
    if (cols > 3) cols = 3;
    if (rows > 3) rows = 3;
    int top = 32, bottom = 208, gap = 6, x0 = 8;
    int cw = (224 - gap * (cols - 1)) / cols, ch = (bottom - top - gap * (rows - 1)) / rows;
    for (int i = 0; i < p.n && i < cols * rows; i++) {
      const core2::Tile& tl = p.tiles[i];
      if (tl.gap) continue;   // (1.15.4) an empty slot: its place kept, nothing drawn
      int x = x0 + (i % cols) * (cw + gap), y = top + (i / cols) * (ch + gap);
      bool sel = i == cursor_;
      bool flash = sel && millis() - flashAt_ < 250;
      // (1.15.5) the Stream Deck key ZIGMon drew for this tile, when it sent one: blitted in its place, the cursor's
      // ring (and a press's flash) over it; without one the tile is drawn as before
      struct Ctx { gfx::Canvas* cv; int x, y, w, h; } bc{&cv_, x, y, cw, ch};
      if (!flash && deck::withImage(dp, i, [](const deckimg::Image& im, void* c) {
            Ctx* k = (Ctx*)c;
            deckimg::blit(im, k->x, k->y, k->w, k->h, [k](int px, int py, uint16_t v) {
              if (px >= 0 && py >= 0 && px < gfx::W && py < gfx::H) k->cv->px[py * gfx::W + px] = v;
            });
          }, &bc)) {
        if (sel) { cv_.roundLine(x - 1, y - 1, cw + 2, ch + 2, 12, gfx::INFO); cv_.roundLine(x - 2, y - 2, cw + 4, ch + 4, 13, gfx::INFO); }
      } else if (tl.style != core2::TS_CLASSIC || tl.haveAccent) {
        // (1.15.4) a look of the Stream Deck plugin's, drawn as the screens' lamp widget; the cursor's ring over it
        if (flash) cv_.round(x, y, cw, ch, 12, gfx::INFO);
        else pscr::drawLook(cv_, x, y, cw, ch, tl.label, tl.value, tl.ro ? pscr::C_DIM : lookCol(tl.state), tl.style,
                            tl.haveAccent, accent565(tl.accent));
        if (tl.ro && !flash) for (int yy = y; yy < y + ch; yy++) for (int xx = x; xx < x + cw; xx++) cv_.blend(xx, yy, gfx::BG, 90);
        if (sel) { cv_.roundLine(x - 1, y - 1, cw + 2, ch + 2, 12, gfx::INFO); cv_.roundLine(x - 2, y - 2, cw + 4, ch + 4, 13, gfx::INFO); }
      } else {
        uint16_t bg = tl.state == core2::T_ON ? gfx::rgb(0x1F, 0x4D, 0x2B) : tl.state == core2::T_ALERT ? gfx::rgb(0x5C, 0x1E, 0x1E)
                      : tl.state == core2::T_BUSY ? gfx::rgb(0x1E, 0x33, 0x52) : gfx::PANEL;
        if (tl.ro) bg = gfx::rgb(0x11, 0x15, 0x1B);   // (1.15.3) shows only: quieter, never ringed
        cv_.round(x, y, cw, ch, 12, flash ? gfx::INFO : bg);
        if (sel) cv_.roundLine(x, y, cw, ch, 12, gfx::INFO);
        uint16_t dot = tl.state == core2::T_ON ? gfx::OK : tl.state == core2::T_ALERT ? gfx::CRIT : tl.state == core2::T_BUSY ? gfx::INFO : gfx::LINE2;
        cv_.disc(x + 13, y + 13, 4, dot);
        float ls = ch > 60 ? 14 : 12;
        cv_.text(x + cw / 2, y + ch / 2 + (tl.value[0] ? 0 : 5), tl.label, ls, gfx::TEXT, gfx::CENTER, true, cw - 12);
        if (tl.value[0]) cv_.text(x + cw / 2, y + ch / 2 + 18, tl.value, 12, gfx::DIM, gfx::CENTER, false, cw - 12);
      }
      if (sel && tl.hold && btns_.down(BY)) {
        int pct = (int)(btns_.heldFor(BY, millis()) * 100 / HOLD_MS);
        cv_.arc(x + cw - 15, y + 15, 9, 3, 0, 360.0f * (pct > 100 ? 100 : pct) / 100, gfx::WARN);
      }
    }
    if (!shown(p)) cv_.text(120, 120, "No tiles on this page", 13, gfx::DIM, gfx::CENTER);
  }
  // ---- (Pi) more screens: a clock face, the network, the system; the deck's pages as a list or one big value ----------
  void clockPage() {
    const float cx = 120, cy = 108, r = 86;
    cv_.disc(cx, cy, r, gfx::PANEL);
    for (int i = 0; i < 60; i++) {   // the minute marks, every fifth longer
      float a = i * 6.0f * (float)M_PI / 180.0f, l = i % 5 ? 5.0f : 11.0f, w = i % 5 ? 1.0f : 2.2f;
      for (float t = r - 4 - l; t < r - 4; t += 0.5f) cv_.disc(cx + sinf(a) * t, cy - cosf(a) * t, w / 2, i % 5 ? gfx::LINE2 : gfx::DIM);
    }
    auto hand = [&](float deg, float len, float wid, uint16_t c) {
      float a = deg * (float)M_PI / 180.0f;
      for (float t = -8; t < len; t += 0.6f) cv_.disc(cx + sinf(a) * t, cy - cosf(a) * t, wid / 2, c);
    };
    int h = hour_ < 0 ? 0 : hour_ % 12, m = min_, sec = sec_;
    hand(h * 30.0f + m * 0.5f, 46, 6, gfx::TEXT);
    hand(m * 6.0f + sec * 0.1f, 68, 4, gfx::TEXT);
    hand(sec * 6.0f, 74, 1.6f, gfx::CRIT);
    cv_.disc(cx, cy, 5, gfx::CRIT);
    cv_.text(120, 214, snap_.date, 14, gfx::DIM, gfx::CENTER);
    dirty_ = true;   // the second hand: redrawn as the frames allow (15 a second at most)
  }
  void networkPage() {
    char t[64];
    cv_.text(120, 26, "Network", 15, gfx::TEXT, gfx::CENTER, true);
    int bars = !snap_.wifi ? 0 : snap_.rssi > -55 ? 4 : snap_.rssi > -67 ? 3 : snap_.rssi > -78 ? 2 : 1;
    for (int i = 0; i < 4; i++) cv_.round(84 + i * 20, 92 - 12 - i * 12, 14, 12 + i * 12, 3, i < bars ? gfx::OK : gfx::LINE2);
    snprintf(t, sizeof t, "%s", snap_.wifi ? snap_.ssid : "no Wi-Fi");
    cv_.text(120, 116, t, 15, gfx::TEXT, gfx::CENTER, true, 220);
    if (snap_.wifi) {
      snprintf(t, sizeof t, "%d dBm", snap_.rssi);
      cv_.text(120, 134, t, 12, gfx::DIM, gfx::CENTER);
    }
    cv_.round(14, 142, 212, 74, 12, gfx::PANEL);
    cv_.text(120, 166, snap_.ip[0] ? snap_.ip : "no address", 20, gfx::TEXT, gfx::CENTER, true);
    snprintf(t, sizeof t, "%s.local", snap_.host);
    cv_.text(120, 186, t, 12, gfx::DIM, gfx::CENTER, false, 200);
    uint16_t zc = !snap_.paired ? gfx::DIM : snap_.zigmonSeen ? gfx::OK : gfx::WARN;
    const char* zt = !snap_.paired ? "ZIGMon: not paired" : snap_.zigmonSeen ? snap_.zigmonName : "ZIGMon not seen lately";
    int zw = cv_.measure(zt, 11);
    cv_.disc(120 - zw / 2 - 8, 202, 4, zc);
    cv_.text(120 + 4, 206, zt, 11, gfx::DIM, gfx::CENTER, false, 180);
  }
  void systemPage() {
    char t[64], a[24], b[24];
    cv_.text(120, 26, "System", 15, gfx::TEXT, gfx::CENTER, true);
    // the CPU's temperature as a ring (30-85 °C)
    float tc = snap_.tempC;
    int pct = tc < 30 ? 0 : tc > 85 ? 100 : (int)((tc - 30) * 100 / 55);
    uint16_t rc = tc >= 75 ? gfx::CRIT : tc >= 65 ? gfx::WARN : gfx::OK;
    cv_.arc(70, 96, 46, 8, 225, 360, gfx::LINE);
    cv_.arc(70, 96, 46, 8, 0, 135, gfx::LINE);
    float end = 225 + 270.0f * pct / 100;
    if (tc <= -50 || pct <= 0) {}
    else if (end <= 360) cv_.arc(70, 96, 46, 8, 225, end, rc);
    else { cv_.arc(70, 96, 46, 8, 225, 360, rc); cv_.arc(70, 96, 46, 8, 0, end - 360, rc); }
    snprintf(t, sizeof t, "%.0f\xC2\xB0", tc > -50 ? tc : 0.0f);
    cv_.text(70, 104, tc > -50 ? t : "-", 22, gfx::TEXT, gfx::CENTER, true);
    cv_.text(70, 150, "CPU", 11, gfx::DIM, gfx::CENTER);
    // the load and the uptime beside it
    snprintf(t, sizeof t, "%d.%d", snap_.load10 / 10, snap_.load10 % 10);
    cv_.text(176, 86, snap_.load10 >= 0 ? t : "-", 22, gfx::TEXT, gfx::CENTER, true);
    cv_.text(176, 102, "load", 11, gfx::DIM, gfx::CENTER);
    snprintf(t, sizeof t, "%ud %02uh", snap_.piUp / 1440, snap_.piUp / 60 % 24);
    cv_.text(176, 132, t, 15, gfx::TEXT, gfx::CENTER, true);
    cv_.text(176, 148, "up", 11, gfx::DIM, gfx::CENTER);
    mb(a, sizeof a, snap_.ramAvail);
    mb(b, sizeof b, snap_.ramTotal);
    snprintf(t, sizeof t, "RAM %s free of %s", a, b);
    cv_.text(16, 176, t, 11, gfx::DIM);
    bar(16, 182, 208, 6, snap_.ramTotal ? (int)((snap_.ramTotal - snap_.ramAvail) * 100 / snap_.ramTotal) : 0, gfx::INFO);
    if (snap_.diskTotal) {
      mb(a, sizeof a, snap_.diskFree);
      snprintf(t, sizeof t, "SD card %s free", a);
      cv_.text(16, 204, t, 11, gfx::DIM);
      bar(16, 210, 208, 6, (int)((snap_.diskTotal - snap_.diskFree) * 100 / snap_.diskTotal), snap_.diskFree < 256ULL * 1048576 ? gfx::WARN : gfx::INFO);
    }
  }
  static uint16_t tileColour(uint8_t st) {
    return st == core2::T_ON ? gfx::OK : st == core2::T_ALERT ? gfx::CRIT : st == core2::T_BUSY ? gfx::INFO : gfx::LINE2;
  }
  void deckList(int dp) {   // the deck's page as rows: the dot, the label, the value; the highlight on the cursor's row
    core2::Page p;
    if (!deck::pageCopy(dp, &p)) return;
    bool okT[core2::DECK_MAX_TILES];
    runnable(p, okT);
    cursor_ = cursorKeep(cursor_, okT, p.n);
    cv_.text(120, 22, p.name, 14, gfx::TEXT, gfx::CENTER, true, 150);
    deckHints(p);
    // (1.15.4) the rows: the tiles it shows (an empty slot is no row), the cursor's row kept in sight
    int idx[core2::DECK_MAX_TILES], n = 0, at = 0;
    for (int i = 0; i < p.n && n < core2::DECK_MAX_TILES; i++) {
      if (p.tiles[i].gap) continue;
      if (i == cursor_) at = n;
      idx[n++] = i;
    }
    int rows = n < 6 ? n : 6, first = at >= rows ? at - rows + 1 : 0;
    for (int k = 0; k < rows; k++) {
      int i = idx[first + k];
      const core2::Tile& tl = p.tiles[i];
      int y = 34 + k * 30;
      bool sel = i == cursor_;
      cv_.round(10, y, 220, 26, 10, sel ? gfx::PANEL2 : tl.ro ? gfx::rgb(0x11, 0x15, 0x1B) : gfx::PANEL);
      if (sel) cv_.roundLine(10, y, 220, 26, 10, gfx::INFO);
      cv_.disc(24, y + 13, 4.5f, tileColour(tl.state));
      cv_.text(36, y + 18, tl.label, 13, gfx::TEXT, gfx::LEFT, true, tl.value[0] ? 110 : 180);
      if (tl.value[0]) cv_.text(222, y + 18, tl.value, 13, gfx::DIM, gfx::RIGHT, false, 80);
    }
    if (!n) cv_.text(120, 120, "No tiles on this page", 13, gfx::DIM, gfx::CENTER);
  }
  void deckBig(int dp) {   // one tile at a time, big: its value (or state), its label; X the next, Y runs it
    core2::Page p;
    if (!deck::pageCopy(dp, &p)) return;
    bool okT[core2::DECK_MAX_TILES];
    runnable(p, okT);
    cursor_ = cursorKeep(cursor_, okT, p.n);
    if (cursor_ < 0) { cv_.text(120, 120, "No tiles on this page", 13, gfx::DIM, gfx::CENTER); return; }
    const core2::Tile& tl = p.tiles[cursor_];
    deckHints(p);
    char t[32];
    int nth = 0;   // (1.15.4) its place among the tiles shown (empty slots not counted)
    for (int i = 0; i <= cursor_ && i < p.n; i++) nth += p.tiles[i].gap ? 0 : 1;
    snprintf(t, sizeof t, "%s \xC2\xB7 %d/%d", p.name, nth, shown(p));
    cv_.text(120, 40, t, 12, gfx::DIM, gfx::CENTER, false, 200);
    uint16_t c = tileColour(tl.state);
    cv_.round(20, 56, 200, 132, 22, gfx::PANEL);
    cv_.roundLine(20, 56, 200, 132, 22, c);
    const char* big = tl.value[0] ? tl.value : tl.state == core2::T_ON ? "On" : tl.state == core2::T_OFF ? "Off"
                      : tl.state == core2::T_ALERT ? "Alert" : tl.state == core2::T_BUSY ? "..." : "-";
    cv_.text(120, 134, big, tl.value[0] ? 34 : 40, tl.value[0] ? gfx::TEXT : c, gfx::CENTER, true, 190);
    cv_.text(120, 172, tl.label, 15, gfx::DIM, gfx::CENTER, false, 190);
  }

  // ---- (PROTOCOL.md 26) ZIGMon's screens --------------------------------------------------------------------------------
  int zPages() const {
    std::lock_guard<std::mutex> g(lmx_);
    if (!layHave_) return 0;
    uint8_t v[pscr::MAX_SCREENS];
    return pscr::visibleList(*lay_, hour_ < 0 ? 0 : hour_ * 60 + min_, v);
  }
  // which screen the k-th showing one is (-1: none)
  int screenIndex(int k) const {
    if (!layHave_) return -1;
    uint8_t v[pscr::MAX_SCREENS];
    int n = pscr::visibleList(*lay_, hour_ < 0 ? 0 : hour_ * 60 + min_, v);
    return k >= 0 && k < n ? v[k] : -1;
  }
  bool screenActs(int k, pscr::Act* x, pscr::Act* y) {
    std::lock_guard<std::mutex> g(lmx_);
    int i = screenIndex(k);
    if (i < 0) return false;
    *x = lay_->screens[i].x;
    *y = lay_->screens[i].y;
    return true;
  }
  // held: the press was a hold (core2::HOLD_MS): ZIGMon runs an item that asks a hold only then
  bool screenPress(int k, char which, bool held) {
    char json[184];
    {
      std::lock_guard<std::mutex> g(lmx_);
      int i = screenIndex(k);
      if (i < 0) return false;
      const pscr::Screen& s = lay_->screens[i];
      const pscr::Act& a = which == 'x' ? s.x : s.y;
      if (!a.run[0]) return false;
      snprintf(json, sizeof json, "{\"screen\":\"%s\",\"button\":\"%c\",\"run\":\"%s\",\"rev\":%lu,\"held_ms\":%u}", s.id,
               which, a.run, (unsigned long)lay_->rev, held ? (unsigned)core2::HOLD_MS : 0u);
    }
    Guard g;
    zPresses_++;
    events::emitGateway("pirate_press", json);
    return true;
  }
  void zigmonPage(int k) {
    pscr::Screen* s = new (std::nothrow) pscr::Screen();
    if (!s) return;
    bool have = false;
    {
      std::lock_guard<std::mutex> g(lmx_);
      int i = screenIndex(k);
      if (i >= 0) { *s = lay_->screens[i]; have = true; }
    }
    if (have) {
      pscr::draw(cv_, *s, nowUnix(), hour_ < 0 ? 0 : hour_ * 60 + min_, sec_);
      if (s->x.run[0]) hint(2, s->x.label);
      if (s->y.run[0]) hint(3, s->y.hold ? (std::string("hold: ") + s->y.label).c_str() : s->y.label);
      for (int w = 0; w < s->nWidgets; w++)
        if (s->widgets[w].kind == pscr::K_COUNTDOWN || s->widgets[w].kind == pscr::K_CLOCK) dirty_ = true;
      if (millis() - flashAt_ < 300) cv_.roundLine(2, 2, 236, 236, 14, gfx::INFO);
    }
    delete s;
  }

  void gatewayPage() {
    char t[64], a[24], b[24];
    cv_.text(120, 26, "Gateway", 15, gfx::TEXT, gfx::CENTER, true);
    cv_.round(14, 38, 212, 44, 12, gfx::PANEL);
    snprintf(t, sizeof t, "Firmware %s", snap_.fw);
    cv_.text(24, 56, t, 13, gfx::TEXT, gfx::LEFT, true);
    bool upd = strcmp(snap_.otaState, "idle") != 0;
    cv_.text(24, 74, upd ? snap_.otaState : "Raspberry Pi Zero 2 W", 11, gfx::DIM);
    if (upd) bar(120, 68, 96, 6, snap_.otaPct, gfx::INFO);
    int y = 102;
    mb(a, sizeof a, snap_.ramAvail);
    mb(b, sizeof b, snap_.ramTotal);
    snprintf(t, sizeof t, "RAM %s free of %s", a, b);
    cv_.text(16, y, t, 12, gfx::DIM);
    bar(16, y + 6, 208, 6, snap_.ramTotal ? (int)(snap_.ramAvail * 100 / snap_.ramTotal) : 0, snap_.ramAvail < 48ULL * 1048576 ? gfx::WARN : gfx::OK);
    y += 30;
    if (snap_.diskTotal) {
      mb(a, sizeof a, snap_.diskFree);
      snprintf(t, sizeof t, "SD card %s free", a);
      cv_.text(16, y, t, 12, gfx::DIM);
      bar(16, y + 6, 208, 6, (int)(snap_.diskFree * 100 / snap_.diskTotal), snap_.diskFree < 256ULL * 1048576 ? gfx::WARN : gfx::OK);
      y += 30;
    }
    if (snap_.tempC > -50) {
      snprintf(t, sizeof t, "CPU %.0f °C", snap_.tempC);
      cv_.text(16, y, t, 12, snap_.tempC >= 75 ? gfx::CRIT : snap_.tempC >= 65 ? gfx::WARN : gfx::DIM);
    }
    snprintf(t, sizeof t, "up %ud %02uh", snap_.piUp / 1440, snap_.piUp / 60 % 24);
    cv_.text(224, y, t, 12, gfx::DIM, gfx::RIGHT);
  }

  Set set_;
  Snap snap_ = {};
  gfx::Canvas cv_;
  Buttons btns_;
  std::thread th_;
  std::atomic<bool> stopThread_{false};
  std::mutex qmx_;
  mutable std::mutex lmx_;          // ZIGMon's screens: the HTTPS thread writes, the drawing thread reads
  pscr::Layout* lay_ = nullptr;
  bool layHave_ = false;
  uint32_t layChanges_ = 0, laySeen_ = 0, zPresses_ = 0;
  std::deque<Edge> q_;
  uint32_t lastTick_ = 0, lastSnap_ = 0, touchedAt_ = 0, deckSeen_ = 0, flashAt_ = 0, toastAt_ = 0, presses_ = 0;
  bool dirty_ = true, lit_ = false, blSet_ = false, reboot_ = false;
  bool swallow_[NBTN] = {};
  int blLevel_ = -1;
  bool flushWarned_ = false;
  uint32_t rotatedAt_ = 0;
  int hour_ = -1, min_ = 0, sec_ = 0;
  uint32_t previewUntil_ = 0;   // (1.15.1) x/preview
  int prevLevel_ = -1, prevRot_ = -1;
  uint8_t lastPhys_ = 0;
  char lastAction_[16] = "";
  uint32_t frames_ = 0, retryAt_ = 0;
  int page_ = 0, cursor_ = 0;
  char lastPress_[12] = "";
  char toast_[48] = "";
  char problem_[200] = "";
  // (1.15.3) a tile run from the buttons: its new state said on the screen when ZIGMon answers (8 s at most)
  char pendId_[core2::DECK_ID] = "";
  char pendLabel_[24] = "";
  uint32_t pendAt_ = 0;
  const char* lastRun_ = "";   // the status' last_run: sent / refused / nothing (the tests)
};

Pirate* g_mod = nullptr;

}  // namespace

Module* pirateaudioModule() {
  if (!g_mod) g_mod = new Pirate();
  return g_mod;
}

}  // namespace gw

#endif
