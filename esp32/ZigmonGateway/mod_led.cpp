// ZIGMon ESP32 Gateway - the Status LED module (PROTOCOL.md section 9).
//
// The board's addressable RGB LED (WS2812): GPIO 48 on the ESP32-S3-DevKitC-1 and most
// N16R8 boards, GPIO 38 on some revisions and clones. Three modes:
//   off     dark (the default), except while identify runs;
//   status  a quiet signal of how the gateway is (see led_logic.h, Signal);
//   manual  the colour ZIGMon (or the CLI, or the web UI) set.
// Entities: led.status (switch), led.mode (select), led.color (select), led.brightness (number).
// Settings live in NVS namespace m_led; changes from ZIGMon are saved debounced (at most once
// every 2 s, always after the last change).
//
// (1.0.2) A second output: a plain GPIO LED (pin2, active-high or low), with its own mode: off,
// on, status (blink patterns) or identify. Entities led.red (switch) and led.red_mode (select).
// On most ESP32-S3 N16R8 boards the red LED is the power LED (3V3, not switchable); the pin
// finder (`led red find`, the web UI) blinks every allowed GPIO in turn to find out.
//
// The LED is written only from the loop task (setup(), loop(), the CLI); the HTTPS task only
// changes the settings, under the gateway lock.
#include "mod_led.h"

#include <Preferences.h>

#include "core_mem.h"
#include "core_ble.h"
#include "core_board.h"
#include "core_board_hw.h"
#include "core_config.h"
#include "core_events.h"
#include "core_jobs.h"
#include "core_json.h"
#include "core_log.h"
#include "core_net.h"
#include "core_pairing.h"
#include "core_pins.h"
#include "core_signal.h"
#include "core_silent.h"
#include "core_sys.h"
#include "core_util.h"
#include "led_logic.h"
#include "led_write.h"

namespace gw {
namespace {

const char* const MOD_ID = "led";
const uint32_t FRAME_MS = 20;      // the LED is recomputed this often
const uint32_t INPUTS_MS = 100;    // the status facts are gathered this often
const uint32_t TEST_MS = 3000;     // a test colour shows this long

enum Ent : uint8_t { E_STATUS = 0, E_MODE, E_COLOR, E_BRIGHT, E_RED, E_RED_MODE, E_LINK, N_ENT };
const char* const kEntIds[N_ENT] = {"led.status", "led.mode", "led.color", "led.brightness", "led.red", "led.red_mode",
                                    "led.link"};

// (1.3.0) The board's link LED (the SLZB's LED2): what it shows. "link" = the Ethernet link (core_board_hw,
// the default); the others as the second LED's modes.
enum LinkMode : uint8_t { LM_LINK = 0, LM_OFF, LM_ON, LM_STATUS, LM_IDENTIFY, N_LINK_MODES };
const char* const kLinkModes[N_LINK_MODES] = {"link", "off", "on", "status", "identify"};
int parseLinkMode(const char* s) {
  for (int i = 0; s && i < N_LINK_MODES; i++)
    if (strcmp(s, kLinkModes[i]) == 0) return i;
  return -1;
}
bool haveLink() { return board::current().linkLed >= 0; }
// The second LED's name on this board: the board's own status LED ("LED1 (status)"), else "Second LED".
const char* led2Name() {
  const char* n = board::statusLedName(board::current());
  return n ? n : "Second LED";
}

// While the board button is held long (core_signal.h): the LEDs count down. Stage 2 (the reboot zone):
// a blink a second; stage 3 (the factory reset zone): fast flashing.
bool holdLit(uint32_t now) {
  const uint8_t st = signal::holdStage();
  if (st == 3) return (now / 80) % 2 == 0;
  if (st == 2) return (now % 1000) < 200;
  return false;
}

// NVS record (version 1).
struct Settings {
  uint8_t ver;
  int8_t pin;          // -1 = no LED
  uint8_t brightness;  // 1-255
  uint8_t mode;        // led::Mode
  uint8_t colour;      // led::Colour, the manual colour (never C_OFF)
};

// (1.0.2) The second LED, its own NVS record ("cfg2", version 1), so a 1.0.1 record stays valid.
struct Settings2 {
  uint8_t ver;
  int8_t pin;          // -1 = none (the default)
  uint8_t activeLow;   // 0 / 1
  uint8_t mode;        // led::Mode2
};

// (1.3.0) The board's link LED, its own record ("cfg3", version 1).
struct Settings3 {
  uint8_t ver;
  uint8_t linkMode;    // LinkMode
};

struct Last {
  bool have;
  char action[8];
  bool ok;
  uint32_t at;
  char msg[48];
};

bool loadSettings(Settings& s) {
  Preferences p;
  if (!p.begin("m_led", true)) return false;
  bool ok = p.getBytesLength("cfg") == sizeof(Settings);
  Settings r;
  if (ok) {
    p.getBytes("cfg", &r, sizeof r);
    ok = r.ver == 1;
  }
  p.end();
  if (!ok) return false;
  if (led::pinProblem(r.pin, led::buildTarget(), GW_LED_BOARD_PIN)) r.pin = -1;
  if (!led::brightnessOk(r.brightness)) r.brightness = led::BRIGHT_DEFAULT;
  if (r.mode >= led::N_MODES) r.mode = led::M_OFF;
  if (r.colour == led::C_OFF || r.colour >= led::N_COLOURS) r.colour = led::C_WHITE;
  s = r;
  return true;
}

bool loadSettings2(Settings2& s, int rgbPin) {
  Preferences p;
  if (!p.begin("m_led", true)) return false;
  bool ok = p.getBytesLength("cfg2") == sizeof(Settings2);
  Settings2 r;
  if (ok) {
    p.getBytes("cfg2", &r, sizeof r);
    ok = r.ver == 1;
  }
  p.end();
  if (!ok) return false;
  if (led::pin2Problem(r.pin, led::buildTarget(), rgbPin)) r.pin = -1;
  r.activeLow = r.activeLow ? 1 : 0;
  if (r.mode >= led::N_MODES2) r.mode = led::M2_OFF;
  s = r;
  return true;
}

// (1.7.2) The second LED's polarity: on the board's own status LED (the SLZB-06Mg26U's LED1) the board's setting
// (board::statusLedLow, the LEDs page), not the one this module saved with its pin before.
bool low2Of(const Settings2& s2) {
  const board::Profile& p = board::current();
  return (p.statusLed >= 0 && s2.pin == p.statusLed) ? board::statusLedLow() : s2.activeLow != 0;
}

// (Ethernet) a board's own status LED (the SLZB-06Mg26U's LED1) is the second LED, showing the status
Settings2 defaults2() {
  const board::Profile& p = board::current();
  if (p.statusLed >= 0)
    return Settings2{1, p.statusLed, (uint8_t)(p.statusLedLow ? 1 : 0), (uint8_t)(p.statusLedMode < led::N_MODES2 ? p.statusLedMode : 0)};
  // (1.12.0) a board's user LED on a GPIO that is a setting (the WROOM-32 DevKit: GPIO 1): Identify - dark until it blinks
  if (p.userLed >= 0) return Settings2{1, p.userLed, 0, (uint8_t)led::M2_IDENTIFY};
  return Settings2{1, -1, 0, (uint8_t)led::M2_OFF};
}

Settings defaults() {
  int pin = led::defaultPin();
  if (led::pinProblem(pin, led::buildTarget(), GW_LED_BOARD_PIN)) pin = -1;
  return Settings{1, (int8_t)pin, (uint8_t)led::BRIGHT_DEFAULT, (uint8_t)led::M_OFF, (uint8_t)led::C_WHITE};
}

// A number from JSON: an int, a float (rounded) or a numeric string.
bool numberOf(JsonVariantConst v, long* out) {
  if (v.isNull()) return false;
  if (v.is<int>()) { *out = v.as<int>(); return true; }
  if (v.is<float>()) { float f = v.as<float>(); *out = (long)(f < 0 ? f - 0.5f : f + 0.5f); return true; }
  if (v.is<const char*>()) {
    const char* s = v.as<const char*>();
    if (!s || !*s) return false;
    char* end = nullptr;
    long x = strtol(s, &end, 10);
    if (*end) return false;
    *out = x;
    return true;
  }
  return false;
}

class Led;
Led* g_self = nullptr;

class Led : public Module {
 public:
  const char* id() const override { return MOD_ID; }
  const char* name() const override { return "Status LED"; }
  const char* version() const override { return "1.0.2"; }
  const char* icon() const override { return "bolt"; }
  const char* description() const override {
    return board::hasRgb() ? "The board's RGB LED and a second LED: a status signal, a colour set from ZIGMon, identify."
                           : "The board's own LEDs: a status signal, the Ethernet link, identify.";
  }

  void begin() override {
    g_self = this;
    set_ = defaults();
    loadSettings(set_);
    set2_ = defaults2();
    loadSettings2(set2_, set_.pin);
    set3_ = Settings3{1, LM_LINK};
    {
      Preferences pr;
      if (pr.begin("m_led", true)) {
        Settings3 r;
        if (pr.getBytesLength("cfg3") == sizeof r && pr.getBytes("cfg3", &r, sizeof r) == sizeof r && r.ver == 1 &&
            r.linkMode < N_LINK_MODES)
          set3_ = r;
        pr.end();
      }
    }
    memset(last_, 0, sizeof last_);
    LOGI(MOD_ID, "pin %d, mode %s, brightness %u; second LED pin %d%s, mode %s", set_.pin, led::modeName(set_.mode),
         set_.brightness, set2_.pin, set2_.activeLow ? " (active low)" : "", led::mode2Name(set2_.mode));
  }

  // (1.1.0) On by default, as before; switched off, both LEDs go dark and identify has no LED.
  bool enabledByDefault() const override { return true; }
  bool cliOwnsOnOff() const override { return true; }   // "led off" is the mode: "led disable" switches it
  bool start() override {
    out2_.hold(board::current().statusLed);   // (1.7.0) the board's status LED stays driven dark when let go
    // (1.12.0) the WROOM-32 DevKit's LED on UART0 TX: driven only while lit, the console's pin otherwise
    if (board::current().userLedOnConsole) out2_.shareConsole(board::current().userLed);
    out_.write(set_.pin, 0, 0, 0);
    out2_.write(set2_.pin, low2Of(set2_), false);
    signal::setIdentify(&Led::identifyThunk, &Led::availableThunk);
    signal::setLedToggle(&Led::toggleThunk);   // (1.3.0) the board button's "toggle the status LED"
    claimPins();
    dark_ = false;
    return true;
  }
  bool stop() override {
    signal::setIdentify(nullptr, nullptr);
    signal::setLedToggle(nullptr);
    board::setLinkOverride(-1);
    ident_.stop();
    testOn_ = test2On_ = false;
    if (finder_.active()) finder_.stop();
    pins::set(MOD_ID, nullptr, 0);   // its GPIOs are free for the other modules
    return true;   // loop() darkens the pins on the loop task
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    if (now - lastFrame_ < FRAME_MS) return;
    lastFrame_ = now;
    led::Rgb c;
    int pin, pin2, findPin = -1, findStep = -1;
    bool low2, lit2, findHigh = false;
    {
      Guard g;
      if (!enabled()) {          // switched off at run time: dark once, then nothing
        pin = set_.pin;
        if (!dark_) {
          out_.write(pin, 0, 0, 0);
          out2_.release();
          finding_ = false;
          dark_ = true;
        }
        return;
      }
      if (!haveIn_ || now - lastIn_ >= INPUTS_MS) gather(now);
      if (ident_.ended(now)) {
        events::emitEntity(kEntIds[E_STATUS], "state");
        events::emitEntity(kEntIds[E_RED], "state");
      }
      if (testOn_ && now - testStart_ >= TEST_MS) testOn_ = false;
      if (test2On_ && now - test2Start_ >= led::TEST2_MS) test2On_ = false;
      if (deb_.due(now)) {
        save();
        deb_.saved(now);
      }
      c = frame(now);
      pin = set_.pin;
      pin2 = set2_.pin;
      low2 = low2Of(set2_);
      lit2 = test2On_ ? led::testLit(now - test2Start_) : led::render2(set2_.mode, ident_, in_, now);
      // (1.3.0) the board button held long: the LEDs count down over everything else
      const bool holding = signal::holdStage() >= 2;
      if (holding) {
        lit2 = holdLit(now);
        if (pin >= 0) c = holdLit(now) ? led::colourRgb(signal::holdStage() == 3 ? led::C_RED : led::C_ORANGE, 96) : led::BLACK;
      }
      // (1.6.3) silent mode: dark, except what is asked for on purpose and only for a while
      // (1.6.4) unless the status LEDs are kept; identify and the tests only when "keep_brief"; the
      // button's countdown (a factory reset) always shows
      // (1.7.3) identify always: it is asked for on purpose, to find the board - and it blinks fast, on and off,
      // the RGB LED in its identify colours and the plain LEDs with it
      const bool identOn = ident_.active(now) && !holding;
      if (identOn) {
        const bool ph = ((now / 125) & 1) != 0;
        c = ph ? ident_.colour(now) : led::BLACK;
        lit2 = ph;
      }
      const bool asked = holding || identOn || (silent::brief() && (testOn_ || test2On_));
      const bool quiet = silent::dark(silent::K_STATUS) && !asked;
      if (quiet) {
        c = led::BLACK;
        lit2 = false;
      }
      const bool quietLink = silent::dark(silent::K_LINK) && !asked;
      // (1.3.0) the board's link LED, when its mode is not "link" (then core_board_hw follows the link)
      if (haveLink()) {
        int8_t o = -1;
        if (holding) o = holdLit(now) ? 1 : 0;
        else if (identOn) o = ((now / 125) & 1) ? 1 : 0;
        else if (quietLink) o = -1;   // core_board_hw keeps it dark in silent mode
        else if (set3_.linkMode != LM_LINK) {
          static const uint8_t kAs2[N_LINK_MODES] = {led::M2_OFF, led::M2_OFF, led::M2_ON, led::M2_STATUS, led::M2_IDENTIFY};
          o = led::render2(kAs2[set3_.linkMode], ident_, in_, now) ? 1 : 0;
        }
        board::setLinkOverride(o);
      }
      if (finder_.active()) {
        findStep = finder_.step(now);
        if (findStep >= 0) {
          findPin = finder_.pinAt(findStep);
          findHigh = finder_.high(now);
        } else {
          findEnded();
        }
        if (findStep != findLast_) {
          findLast_ = findStep;
          if (findStep >= 0) {
            LOGI(MOD_ID, "pin finder: GPIO %d (%d of %d)", findPin, findStep + 1, finder_.count());
            if (findCli_) Serial.printf("GPIO %2d  (%d of %d) blinking...\n", findPin, findStep + 1, finder_.count());
          }
        }
      }
    }
    out_.write(pin, c.r, c.g, c.b);
    if (findPin >= 0) {
      out2_.level(findPin, findHigh);
      finding_ = true;
    } else {
      if (finding_) {            // the finder ended or was stopped: let go of the pin it tried
        out2_.release();
        finding_ = false;
      }
      out2_.write(pin2, low2, lit2);
    }
  }

  // ---- entities ------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    JsonObject s = entity(out, E_STATUS, "switch", "Status LED");
    JsonArray a = s["actions"].to<JsonArray>();
    a.add("on");
    a.add("off");
    JsonArray at = s["attrs"].to<JsonArray>();
    attr(at, "mode", "Mode", "string", nullptr);
    attr(at, "color", "Colour", "string", nullptr);
    attr(at, "brightness", "Brightness", "number", nullptr);
    attr(at, "pin", "GPIO", "number", nullptr);
    attr(at, "identify", "Identify", "number", "s");

    JsonObject m = entity(out, E_MODE, "select", "LED mode");
    m["actions"].to<JsonArray>().add("set");
    JsonArray mo = m["options"].to<JsonArray>();
    for (int i = 0; i < led::N_MODES; i++) mo.add(led::modeName(i));

    JsonObject c = entity(out, E_COLOR, "select", "LED colour");
    c["actions"].to<JsonArray>().add("set");
    JsonArray co = c["options"].to<JsonArray>();
    for (int i = 0; i < led::N_COLOURS; i++) co.add(led::colourName(i));

    JsonObject b = entity(out, E_BRIGHT, "number", "LED brightness");
    b["actions"].to<JsonArray>().add("set");
    b["min"] = led::BRIGHT_MIN;
    b["max"] = led::BRIGHT_MAX;
    b["step"] = 1;

    JsonObject r = entity(out, E_RED, "switch", led2Name());
    JsonArray ra = r["actions"].to<JsonArray>();
    ra.add("on");
    ra.add("off");
    JsonArray rt = r["attrs"].to<JsonArray>();
    attr(rt, "mode", "Mode", "string", nullptr);
    attr(rt, "pin", "GPIO", "number", nullptr);
    attr(rt, "active_low", "Active low", "bool", nullptr);

    JsonObject rm = entity(out, E_RED_MODE, "select", (String(led2Name()) + " mode").c_str());
    rm["actions"].to<JsonArray>().add("set");
    JsonArray rmo = rm["options"].to<JsonArray>();
    for (int i = 0; i < led::N_MODES2; i++) rmo.add(led::mode2Name(i));

    if (haveLink()) {   // (1.3.0) the board's link LED (the SLZB's LED2)
      JsonObject lk = entity(out, E_LINK, "select", (String(board::linkLedName(board::current())) + " mode").c_str());
      lk["actions"].to<JsonArray>().add("set");
      JsonArray lo = lk["options"].to<JsonArray>();
      for (int i = 0; i < N_LINK_MODES; i++) lo.add(kLinkModes[i]);
    }
  }

  void state(JsonObject out) override {
    for (int i = 0; i < N_ENT; i++)
      if (i != E_LINK || haveLink()) fillState((Ent)i, out[kEntIds[i]].to<JsonObject>());
  }

  bool stateOf(const char* eid, JsonObject out) override {
    int e = entOf(eid);
    if (e < 0) return false;
    fillState((Ent)e, out);
    return true;
  }

  CommandResult command(const char* eid, const char* action, JsonObjectConst args) override {
    int e = entOf(eid);
    if (e < 0) return CommandResult::fail(404, "unknown entity");
    Settings s = set_;
    Settings2 s2 = set2_;
    Settings3 s3 = set3_;
    char msg[48] = "";
    if (e == E_LINK) {
      if (strcmp(action, "set") != 0) return CommandResult::fail(400, "unknown action (set)");
      JsonVariantConst v = args.isNull() ? JsonVariantConst() : args["value"];
      int m = v.is<const char*>() ? parseLinkMode(v.as<const char*>()) : -1;
      if (m < 0) return CommandResult::fail(400, "value: link, off, on, status or identify");
      s3.linkMode = (uint8_t)m;
      snprintf(msg, sizeof msg, "link LED %s", kLinkModes[m]);
    } else if (e == E_RED) {
      if (strcmp(action, "on") == 0) s2.mode = led::M2_ON;
      else if (strcmp(action, "off") == 0) s2.mode = led::M2_OFF;
      else return CommandResult::fail(400, "unknown action (on, off)");
      snprintf(msg, sizeof msg, "second LED %s", led::mode2Name(s2.mode));
    } else if (e == E_RED_MODE) {
      if (strcmp(action, "set") != 0) return CommandResult::fail(400, "unknown action (set)");
      JsonVariantConst v = args.isNull() ? JsonVariantConst() : args["value"];
      int m = v.is<const char*>() ? led::parseMode2(v.as<const char*>()) : -1;
      if (m < 0) return CommandResult::fail(400, "value: off, on, status or identify");
      s2.mode = (uint8_t)m;
      snprintf(msg, sizeof msg, "second LED mode %s", led::mode2Name(m));
    } else if (e == E_STATUS) {
      if (strcmp(action, "on") == 0) s.mode = led::M_MANUAL;
      else if (strcmp(action, "off") == 0) s.mode = led::M_OFF;
      else return CommandResult::fail(400, "unknown action (on, off)");
      snprintf(msg, sizeof msg, "mode %s", led::modeName(s.mode));
    } else {
      if (strcmp(action, "set") != 0) return CommandResult::fail(400, "unknown action (set)");
      JsonVariantConst v = args.isNull() ? JsonVariantConst() : args["value"];
      if (e == E_MODE) {
        int m = v.is<const char*>() ? led::parseMode(v.as<const char*>()) : -1;
        if (m < 0) return CommandResult::fail(400, "value: off, status or manual");
        s.mode = (uint8_t)m;
        snprintf(msg, sizeof msg, "mode %s", led::modeName(m));
      } else if (e == E_COLOR) {
        int c = v.is<const char*>() ? led::parseColour(v.as<const char*>()) : -1;
        if (c < 0) return CommandResult::fail(400, "value: off, white, red, green, blue, yellow, cyan, magenta, orange");
        if (c == led::C_OFF) s.mode = led::M_OFF;
        else { s.colour = (uint8_t)c; s.mode = led::M_MANUAL; }
        snprintf(msg, sizeof msg, "colour %s", led::colourName(c));
      } else {
        long x = 0;
        if (!numberOf(v, &x) || !led::brightnessOk(x)) return CommandResult::fail(400, "value: 1 to 255");
        s.brightness = (uint8_t)x;
        snprintf(msg, sizeof msg, "brightness %ld", x);
      }
    }
    set_ = s;
    set2_ = s2;
    set3_ = s3;
    deb_.changed();            // saved to NVS by loop(), debounced
    char job[12];
    jobs::create(eid, action, job);
    Last& l = last_[e];
    l.have = true;
    copyStr(l.action, sizeof l.action, action);
    l.ok = true;
    l.at = nowUnix();
    copyStr(l.msg, sizeof l.msg, msg);
    for (int i = 0; i < N_ENT; i++)
      if (i != e && (i != E_LINK || haveLink())) events::emitEntity(kEntIds[i], "state");
    jobs::finish(job, true, msg);  // the result event of this entity, with its job id
    return CommandResult::accepted(job);
  }

  void overview(JsonObject out) override {
    char t[64];
    if (!board::hasRgb() && set2_.pin >= 0) {   // (1.3.0) the board's own LEDs (the SLZB's LED1/LED2)
      snprintf(t, sizeof t, "%s: %s%s%s", led2Name(), led::mode2Name(set2_.mode), haveLink() ? ", LED2: " : "",
               haveLink() ? kLinkModes[set3_.linkMode] : "");
      out["text"] = t;
      out["level"] = set2_.mode == led::M2_OFF ? "info" : "ok";
      return;
    }
    if (set_.pin < 0) snprintf(t, sizeof t, "No LED pin set");
    else if (set_.mode == led::M_MANUAL)
      snprintf(t, sizeof t, "Manual: %s, GPIO %d", led::colourName(set_.colour), set_.pin);
    else if (set_.mode == led::M_STATUS)
      snprintf(t, sizeof t, "Status: %s, GPIO %d", led::signalName(led::statusSignal(in_)), set_.pin);
    else snprintf(t, sizeof t, "Off, GPIO %d", set_.pin);
    out["text"] = t;
    out["level"] = set_.pin < 0 ? "warn" : set_.mode == led::M_OFF ? "info" : "ok";
  }

  // ---- settings ------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    const board::Profile& bp = board::current();
    // (1.3.0) the web UI draws the board's own LEDs by name; a board without a WS2812 has no RGB fields
    s["rgb"] = board::hasRgb(bp);
    JsonArray bl = s["board_leds"].to<JsonArray>();
    if (bp.statusLed >= 0) {
      JsonObject o = bl.add<JsonObject>();
      o["key"] = "led1"; o["name"] = board::statusLedName(bp); o["pin"] = bp.statusLed; o["active_low"] = board::statusLedLow();
      o["role"] = "status"; o["setting"] = "mode2";
    }
    if (bp.linkLed >= 0) {
      JsonObject o = bl.add<JsonObject>();
      o["key"] = "led2"; o["name"] = board::linkLedName(bp); o["pin"] = bp.linkLed; o["active_low"] = board::linkLedLow();
      o["role"] = "link"; o["setting"] = "link_mode";
    }
    if (!board::hasRgb(bp)) { boardSchema(f, bp); return; }
    JsonObject p = f.add<JsonObject>();
    p["key"] = "pin"; p["label"] = "GPIO"; p["type"] = "number"; p["min"] = -1; p["max"] = 48;
    p["help"] = "The LED's data pin: 48 on the ESP32-S3-DevKitC-1 and most N16R8 boards, 38 on some "
                "revisions and clones. -1 = no LED. Strapping, flash/PSRAM and console pins are refused.";
    JsonObject m = f.add<JsonObject>();
    m["key"] = "mode"; m["label"] = "Mode"; m["type"] = "select";
    m["help"] = "Off (dark except for identify), Status (Wi-Fi, pairing, jobs: see the legend in the "
                "README) or Manual (the colour below, or set from ZIGMon).";
    JsonArray mo = m["options"].to<JsonArray>();
    option(mo, "off", "Off");
    option(mo, "status", "Status");
    option(mo, "manual", "Manual");
    JsonObject b = f.add<JsonObject>();
    b["key"] = "brightness"; b["label"] = "Brightness"; b["type"] = "number"; b["min"] = 1; b["max"] = 255;
    b["help"] = "1-255; every colour and signal is scaled by it. 32 is plenty indoors.";
    JsonObject c = f.add<JsonObject>();
    c["key"] = "color"; c["label"] = "Manual colour"; c["type"] = "select";
    JsonArray co = c["options"].to<JsonArray>();
    for (int i = 1; i < led::N_COLOURS; i++) option(co, led::colourName(i), nullptr);
    JsonObject t = f.add<JsonObject>();
    t["key"] = "test"; t["label"] = "Test colour"; t["type"] = "select";
    t["config"] = false;   // (1.0.3) a one-off, not a setting: left out of ZIGMon's remote configuration
    t["help"] = "Shown for 3 s when you save, to check the pin. If nothing lights, try GPIO 38 (or 48).";
    JsonArray to = t["options"].to<JsonArray>();
    option(to, "", "(none)");
    for (int i = 1; i < led::N_COLOURS; i++) option(to, led::colourName(i), nullptr);

    JsonObject p2 = f.add<JsonObject>();
    p2["key"] = "pin2"; p2["label"] = "Second LED GPIO"; p2["type"] = "number"; p2["min"] = -1; p2["max"] = 48;
    p2["help"] = "A plain (single-colour) LED on a GPIO, -1 = none. On most ESP32-S3 N16R8 boards the red LED "
                 "is the power LED and no GPIO switches it; some clones have a user LED on 2 or 21. "
                 "Use Find the pin to see.";
    JsonObject l2 = f.add<JsonObject>();
    l2["key"] = "pin2_active_low"; l2["label"] = "Second LED is active low"; l2["type"] = "bool";
    l2["help"] = "On when the pin is LOW (the LED wired from 3V3 to the pin).";
    JsonObject m2 = f.add<JsonObject>();
    m2["key"] = "mode2"; m2["label"] = "Second LED mode"; m2["type"] = "select";
    m2["help"] = "Off, On, Status (slow blink: Wi-Fi connecting; a flash: a job; fast blink: an error) "
                 "or Identify (dark except while identify runs).";
    JsonArray mo2 = m2["options"].to<JsonArray>();
    option(mo2, "off", "Off");
    option(mo2, "on", "On");
    option(mo2, "status", "Status");
    option(mo2, "identify", "Identify");
  }

  // (1.3.0) a board without a WS2812: its own LEDs only, by name, at their fixed pins
  void boardSchema(JsonArray f, const board::Profile& bp) {
    if (bp.userLed >= 0) {   // (1.12.0) a user LED whose GPIO is a setting (the WROOM-32 DevKit: GPIO 1)
      JsonObject p2 = f.add<JsonObject>();
      p2["key"] = "pin2"; p2["label"] = "LED GPIO"; p2["type"] = "number"; p2["min"] = -1; p2["max"] = 39;
      p2["help"] = String("The board's LED: GPIO ") + bp.userLed + " by default, -1 = none. " +
                   (bp.userLedOnConsole ? "GPIO 1 is also UART0 TX (the serial console): the LED takes it only while it is lit "
                                          "(the console prints nothing then), so Identify (the default) keeps the console. "
                                        : "") +
                   "Many DEVKIT V1 boards have their blue LED on GPIO 2: set 2 there.";
      JsonObject l2 = f.add<JsonObject>();
      l2["key"] = "pin2_active_low"; l2["label"] = "LED is active low"; l2["type"] = "bool";
      l2["help"] = "On when the pin is LOW (the LED wired from 3V3 to the pin).";
      JsonObject m2 = f.add<JsonObject>();
      m2["key"] = "mode2"; m2["label"] = "LED mode"; m2["type"] = "select";
      m2["help"] = "Off, On, Status (slow blink: Wi-Fi connecting; a flash: a job; fast blink: an error) "
                   "or Identify (dark except while identify runs - the default).";
      JsonArray mo2 = m2["options"].to<JsonArray>();
      option(mo2, "off", "Off");
      option(mo2, "on", "On");
      option(mo2, "status", "Status");
      option(mo2, "identify", "Identify");
      return;
    }
    if (bp.statusLed >= 0) {
      JsonObject m2 = f.add<JsonObject>();
      m2["key"] = "mode2"; m2["label"] = String(board::statusLedName(bp)) + " mode"; m2["type"] = "select";
      m2["help"] = String("GPIO ") + bp.statusLed + (board::statusLedLow() ? ", lit at LOW" : ", lit at HIGH") +
                   ". Status: slow blink while connecting, a flash for a job, fast blink on an error, steady when all is well.";
      JsonArray mo2 = m2["options"].to<JsonArray>();
      option(mo2, "off", "Off");
      option(mo2, "on", "On");
      option(mo2, "status", "Status");
      option(mo2, "identify", "Identify");
    }
    if (bp.linkLed >= 0) {
      JsonObject lm = f.add<JsonObject>();
      lm["key"] = "link_mode"; lm["label"] = String(board::linkLedName(bp)) + " mode"; lm["type"] = "select";
      lm["help"] = String("GPIO ") + bp.linkLed + ". Link: lit while the Ethernet cable has a link (the default).";
      JsonArray lo = lm["options"].to<JsonArray>();
      option(lo, "link", "Ethernet link");
      option(lo, "off", "Off");
      option(lo, "on", "On");
      option(lo, "status", "Status");
      option(lo, "identify", "Identify");
    }
  }

  void settingsGet(JsonObject v) override {
    if (!board::hasRgb()) {   // (1.3.0) the board's own LEDs
      v["mode2"] = led::mode2Name(set2_.mode);
      if (haveLink()) v["link_mode"] = kLinkModes[set3_.linkMode];
      v["pin2"] = set2_.pin;
      if (board::current().userLed >= 0) v["pin2_active_low"] = set2_.activeLow != 0;   // (1.12.0)
      return;
    }
    v["pin"] = set_.pin;
    v["mode"] = led::modeName(set_.mode);
    v["brightness"] = set_.brightness;
    v["color"] = led::colourName(set_.colour);
    v["test"] = "";
    v["pin2"] = set2_.pin;
    v["pin2_active_low"] = set2_.activeLow != 0;
    v["mode2"] = led::mode2Name(set2_.mode);
    if (haveLink()) v["link_mode"] = kLinkModes[set3_.linkMode];
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    Settings s = set_;
    long x;
    if (!in["pin"].isNull()) {
      if (!numberOf(in["pin"], &x)) { err = "pin: a number"; return false; }
      const char* why = led::pinProblem((int)x, led::buildTarget(), GW_LED_BOARD_PIN);
      if (!why) why = usedElsewhere((int)x);   // (1.1.0) the pin registry
      if (x < -1 || x > 127 || why) { err = String("pin ") + x + ": " + (why ? why : "no such GPIO"); return false; }
      s.pin = (int8_t)x;
    }
    if (!in["brightness"].isNull()) {
      if (!numberOf(in["brightness"], &x) || !led::brightnessOk(x)) { err = "brightness: 1 to 255"; return false; }
      s.brightness = (uint8_t)x;
    }
    if (!in["mode"].isNull()) {
      int m = led::parseMode(in["mode"].as<const char*>());
      if (m < 0) { err = "mode: off, status or manual"; return false; }
      s.mode = (uint8_t)m;
    }
    if (!in["color"].isNull()) {
      int c = led::parseColour(in["color"].as<const char*>());
      if (c <= 0) { err = "color: white, red, green, blue, yellow, cyan, magenta or orange"; return false; }
      s.colour = (uint8_t)c;
    }
    Settings2 s2 = set2_;
    if (!in["pin2"].isNull()) {
      if (!numberOf(in["pin2"], &x)) { err = "pin2: a number"; return false; }
      const char* why = led::pin2Problem((int)x, led::buildTarget(), s.pin);
      if (!why) why = usedElsewhere((int)x);
      if (x < -1 || x > 127 || why) { err = String("pin2 ") + x + ": " + (why ? why : "no such GPIO"); return false; }
      s2.pin = (int8_t)x;
    } else if (s2.pin >= 0 && s2.pin == s.pin) {
      err = "pin: the second LED uses that GPIO";
      return false;
    }
    if (!in["pin2_active_low"].isNull()) {
      JsonVariantConst lv = in["pin2_active_low"];
      if (!lv.is<bool>()) { err = "pin2_active_low: true or false"; return false; }
      s2.activeLow = lv.as<bool>() ? 1 : 0;
    }
    if (!in["mode2"].isNull()) {
      int m = led::parseMode2(in["mode2"].as<const char*>());
      if (m < 0) { err = "mode2: off, on, status or identify"; return false; }
      s2.mode = (uint8_t)m;
    }
    Settings3 s3 = set3_;
    if (!in["link_mode"].isNull()) {
      int m = haveLink() ? parseLinkMode(in["link_mode"].as<const char*>()) : -1;
      if (m < 0) { err = haveLink() ? "link_mode: link, off, on, status or identify" : "link_mode: this board has no link LED"; return false; }
      s3.linkMode = (uint8_t)m;
    }
    bool test2 = !in["test2"].isNull() && in["test2"].as<bool>();
    int test = 0;
    const char* tv = in["test"].isNull() ? "" : in["test"].as<const char*>();
    if (tv && *tv) {
      test = led::parseColour(tv);
      if (test <= 0) { err = "test: a colour"; return false; }
    }
    set_ = s;
    set2_ = s2;
    set3_ = s3;
    claimPins();
    save();
    deb_.saved((uint32_t)millis());
    if (test > 0) startTest(test);
    if (test2) startTest2();
    for (int i = 0; i < N_ENT; i++)
      if (i != E_LINK || haveLink()) events::emitEntity(kEntIds[i], "state");
    return true;
  }

  // ---- CLI -----------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("led info                        the LED's pin, mode, brightness and colour");
    p.println("led off|status|manual           the mode (off is the default)");
    p.println("led pin <gpio>                  the data pin: 48 or 38 on an S3 board, -1 = none");
    p.println("led bright <1-255>              the brightness");
    p.println("led color <name>                manual colour (white red green blue yellow cyan magenta orange)");
    p.println("led test [colour]               red, green, blue, white for 3 s (or one colour)");
    p.println("led red info                    the second (plain GPIO) LED: pin, polarity, mode");
    p.println("led red on|off|status|identify  its mode (identify: dark except while identify runs)");
    p.println("led red pin <gpio> [low]        its GPIO (-1 = none); low = active low");
    p.println("led red test                    blink it for 3 s");
    p.println("led red find                    blink every allowed GPIO for 2 s each, to find the LED");
    p.println("identify [s]                    blink the LED white/cyan for s seconds (default 10)");
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    if (argc < 2 || strcmp(argv[1], "info") == 0) {
      p.printf("pin %d%s, mode %s, brightness %u, colour %s\n", set_.pin, set_.pin < 0 ? " (none)" : "",
               led::modeName(set_.mode), set_.brightness, led::colourName(set_.colour));
      if (set_.mode == led::M_STATUS) p.printf("status now: %s\n", led::signalName(led::statusSignal(in_)));
      return true;
    }
    const char* sub = argv[1];
    if (strcmp(sub, "red") == 0) return cliRed(p, argc, argv);
    JsonDocument d(jsonAlloc());
    if (led::parseMode(sub) >= 0 && argc == 2) d["mode"] = sub;
    else if (strcmp(sub, "pin") == 0 && argc == 3) d["pin"] = argv[2];
    else if ((strcmp(sub, "bright") == 0 || strcmp(sub, "brightness") == 0) && argc == 3) d["brightness"] = argv[2];
    else if ((strcmp(sub, "color") == 0 || strcmp(sub, "colour") == 0) && argc == 3) {
      d["color"] = argv[2];
      d["mode"] = "manual";
    } else if (strcmp(sub, "test") == 0 && argc <= 3) {
      if (set_.pin < 0) { p.println("no LED pin set: led pin 48 (or 38)"); return true; }
      if (argc == 3) {
        int c = led::parseColour(argv[2]);
        if (c <= 0) { p.println("a colour: white red green blue yellow cyan magenta orange"); return true; }
        startTest(c);
      } else {
        startTest(-1);
      }
      p.printf("testing on GPIO %d for 3 s; if nothing lights, try `led pin 38` (or 48)\n", set_.pin);
      return true;
    } else {
      return false;
    }
    String err;
    if (!settingsSet(d.as<JsonObjectConst>(), err)) p.println(err);
    else cliCommand(p, 1, argv);
    return true;
  }

  // ---- identify ------------------------------------------------------------------------------
  bool identifyNow(uint32_t seconds, String& err) {
    if (seconds == 0) {   // (1.7.3) stopped
      if (ident_.active((uint32_t)millis())) ident_.stop();
      return true;
    }
    if (!canIdentify()) {
      err = "no LED pin set (led pin 48, or 38)";
      return false;
    }
    ident_.start((uint32_t)millis(), seconds);
    events::emitEntity(kEntIds[E_STATUS], "state");
    events::emitEntity(kEntIds[E_RED], "state");
    return true;
  }
  bool canIdentify() const { return set_.pin >= 0 || (set2_.pin >= 0 && set2_.mode != led::M2_OFF); }
  static bool identifyThunk(uint32_t s, String& err) { return g_self && g_self->identifyNow(s, err); }
  // (1.3.0) the board button: the status LED's mode off <-> status (the board's own LED1 where there is
  // no RGB LED, else the RGB LED)
  static bool toggleThunk() {
    if (!g_self) return false;
    Led& l = *g_self;
    if (!board::hasRgb() || l.set_.pin < 0) {
      if (l.set2_.pin < 0) return false;
      l.set2_.mode = l.set2_.mode == led::M2_OFF ? led::M2_STATUS : led::M2_OFF;
    } else {
      l.set_.mode = l.set_.mode == led::M_OFF ? led::M_STATUS : led::M_OFF;
    }
    l.deb_.changed();
    for (int i = 0; i < N_ENT; i++)
      if (i != E_LINK || haveLink()) events::emitEntity(kEntIds[i], "state");
    return true;
  }
  static bool availableThunk() { return g_self && g_self->canIdentify(); }

  void earlyPin(int pin, int pin2, bool low2) {
    // (1.12.1) the console's TX known before the first write: the WROOM-32 DevKit's LED (GPIO 1) dark at boot
    // means UART0's, never a plain output - that silenced the serial console (the USB set-up) after the bootloader
    if (board::current().userLedOnConsole) out2_.shareConsole(board::current().userLed);
    out_.write(pin, 0, 0, 0);
    out2_.write(pin2, low2, false);
  }

  // ---- web calls (1.0.2): the second LED's test blink and the pin finder ----------------------
  // POST x/test2: blink it 3 s. GET x/find: the finder's state; POST x/find {"stop":true} stops
  // it, else starts it.
  int webCall(const char* name, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (strcmp(name, "test2") == 0 && post) {
      if (set2_.pin < 0) { err = "no second LED pin set"; return 409; }
      startTest2();
      out["seconds"] = led::TEST2_MS / 1000;
      return 200;
    }
    if (strcmp(name, "find") == 0) {
      if (post) {
        if (!in["stop"].isNull() && in["stop"].as<bool>()) stopFind();
        else if (!startFind(false)) { err = "no GPIO to try on this chip"; return 409; }
      }
      findState(out);
      return 200;
    }
    err = "not found";
    return 404;
  }

 private:
  Settings set_;
  Settings2 set2_;
  Settings3 set3_;
  led::Out2 out2_;
  bool test2On_ = false;
  uint32_t test2Start_ = 0;
  led::PinFinder finder_;
  int findLast_ = -1;
  bool dark_ = false;          // (1.1.0) off: the pins were darkened
  bool finding_ = false;       // loop task only: out2_ drives a pin the finder tries
  bool findCli_ = false;
  Last last_[N_ENT];
  led::Identify ident_;
  led::SaveDebounce deb_;
  led::StatusIn in_;
  led::Out out_;
  bool haveIn_ = false;
  uint32_t lastIn_ = 0, lastFrame_ = 0;
  bool testOn_ = false;
  int testColour_ = 0;          // -1 = the red, green, blue, white cycle
  uint32_t testStart_ = 0;

  static int entOf(const char* eid) {
    for (int i = 0; eid && i < N_ENT; i++)
      if (strcmp(eid, kEntIds[i]) == 0) return i == E_LINK && !haveLink() ? -1 : i;
    return -1;
  }

  static JsonObject entity(JsonArray out, Ent e, const char* type, const char* name) {
    JsonObject o = out.add<JsonObject>();
    o["id"] = kEntIds[e];
    o["module"] = MOD_ID;
    o["type"] = type;
    o["name"] = name;
    return o;
  }
  static void attr(JsonArray at, const char* key, const char* label, const char* type, const char* unit) {
    JsonObject o = at.add<JsonObject>();
    o["key"] = key;
    o["label"] = label;
    o["type"] = type;
    if (unit) o["unit"] = unit;
  }
  static void option(JsonArray a, const char* value, const char* label) {
    JsonObject o = a.add<JsonObject>();
    o["value"] = value;
    o["label"] = label ? label : value;
  }

  void fillState(Ent e, JsonObject st) {
    uint32_t now = (uint32_t)millis();
    st["available"] = e == E_LINK ? haveLink() : (e == E_RED || e == E_RED_MODE) ? set2_.pin >= 0 : set_.pin >= 0;
    st["busy"] = false;
    switch (e) {
      case E_RED: {
        st["value"] = set2_.mode == led::M2_OFF ? "off" : "on";
        JsonObject a = st["attrs"].to<JsonObject>();
        a["mode"] = led::mode2Name(set2_.mode);
        a["pin"] = set2_.pin;
        a["active_low"] = set2_.activeLow != 0;
        break;
      }
      case E_RED_MODE: st["value"] = led::mode2Name(set2_.mode); break;
      case E_LINK: st["value"] = kLinkModes[set3_.linkMode]; break;
      case E_STATUS: {
        st["value"] = set_.mode == led::M_OFF ? "off" : "on";
        JsonObject a = st["attrs"].to<JsonObject>();
        a["mode"] = led::modeName(set_.mode);
        a["color"] = led::colourName(set_.colour);
        a["brightness"] = set_.brightness;
        a["pin"] = set_.pin;
        a["identify"] = ident_.remainingS(now);
        break;
      }
      case E_MODE: st["value"] = led::modeName(set_.mode); break;
      case E_COLOR: st["value"] = set_.mode == led::M_MANUAL ? led::colourName(set_.colour) : "off"; break;
      case E_BRIGHT: st["value"] = set_.brightness; break;
      default: break;
    }
    const Last& l = last_[e];
    if (l.have) {
      JsonObject o = st["last"].to<JsonObject>();
      o["action"] = l.action;
      o["ok"] = l.ok;
      o["at"] = l.at;
      o["msg"] = l.msg;
    } else {
      st["last"] = nullptr;
    }
  }

  void gather(uint32_t now) {
    in_.httpsUp = signal::httpsUp();
    in_.pairingOpen = pairing::active();
    in_.jobFailAgoMs = signal::jobFailAgoMs();
    in_.wifiConnected = net::connected();
    in_.bleBusy = ble::busy();
    in_.paired = config::paired();
    in_.zigmonAgoS = signal::zigmonAgoS();
    lastIn_ = now;
    haveIn_ = true;
  }

  // (1.1.0) The LEDs' GPIOs in the pin registry (core_pins.h), so the ir and rf433 modules refuse them.
  void claimPins() {
    pins::Claim c[2] = {{set_.pin, false, "RGB LED"}, {set2_.pin, false, "second LED"}};
    pins::set(MOD_ID, c, 2);
  }
  static bool takenByOther(int pin) { return pins::ownerOf(pin, MOD_ID) != nullptr; }
  static const char* usedElsewhere(int pin) {
    static char buf[64];
    const char* role = nullptr;
    const char* who = pins::ownerOf(pin, MOD_ID, &role);
    if (!who) return nullptr;
    snprintf(buf, sizeof buf, "used by %s (%s)", who, role ? role : "?");
    return buf;
  }

  void startTest2() {
    test2On_ = true;
    test2Start_ = (uint32_t)millis();
  }

  bool startFind(bool fromCli) {
    if (!finder_.start((uint32_t)millis(), led::buildTarget(), set_.pin, &Led::takenByOther)) return false;
    findLast_ = -1;
    findCli_ = fromCli;
    LOGI(MOD_ID, "pin finder: %d GPIOs, %lu s each", finder_.count(), (unsigned long)(led::PinFinder::STEP_MS / 1000));
    return true;
  }
  void stopFind() {
    if (!finder_.active()) return;
    finder_.stop();
    findLast_ = -1;
    if (findCli_) Serial.println("pin finder stopped");
    findCli_ = false;          // loop() lets go of the pin (the LED is written from the loop task only)
  }
  void findEnded() {
    findLast_ = -1;
    if (findCli_) {
      Serial.println("done. If one blinked, set it: led red pin <gpio> (add `low` if it lit when LOW).");
      Serial.println("If none lit it, the red LED is the power LED and cannot be switched.");
    }
    findCli_ = false;
    LOGI(MOD_ID, "pin finder: done");
  }
  void findState(JsonObject out) {
    uint32_t now = (uint32_t)millis();
    int i = finder_.at(now);    // read only: loop() advances and ends it
    out["running"] = i >= 0;
    out["pin"] = i >= 0 ? finder_.pinAt(i) : -1;
    out["index"] = i;
    out["count"] = finder_.count();
    out["step_ms"] = led::PinFinder::STEP_MS;
    out["left_ms"] = finder_.leftMs(now);
    JsonArray ps = out["pins"].to<JsonArray>();
    for (int k = 0; k < finder_.count(); k++) ps.add(finder_.pinAt(k));
  }

  // led red ...
  bool cliRed(Print& p, int argc, char** argv) {
    const char* w = argc >= 3 ? argv[2] : "info";
    if (strcmp(w, "info") == 0 && argc <= 3) {
      if (set2_.pin < 0) p.println("second LED: no pin set (led red find, then led red pin <gpio>)");
      else p.printf("second LED: GPIO %d, active %s, mode %s\n", set2_.pin, set2_.activeLow ? "low" : "high",
                    led::mode2Name(set2_.mode));
      return true;
    }
    if (strcmp(w, "find") == 0 && argc == 3) {
      if (finder_.active()) { stopFind(); return true; }
      if (!startFind(true)) { p.println("no GPIO to try on this chip"); return true; }
      p.printf("Blinking %d GPIOs one by one, %lu s each (about %lu s); watch the LED. `led red find` again stops.\n",
               finder_.count(), (unsigned long)(led::PinFinder::STEP_MS / 1000),
               (unsigned long)(finder_.count() * led::PinFinder::STEP_MS / 1000));
      p.println("Skipped: strapping, flash/PSRAM, USB and console pins, and the RGB LED's pin.");
      return true;
    }
    if (strcmp(w, "test") == 0 && argc == 3) {
      if (set2_.pin < 0) { p.println("no second LED pin set: led red pin <gpio>"); return true; }
      startTest2();
      p.printf("blinking GPIO %d for 3 s\n", set2_.pin);
      return true;
    }
    JsonDocument d(jsonAlloc());
    if (led::parseMode2(w) >= 0 && argc == 3) d["mode2"] = w;
    else if (strcmp(w, "pin") == 0 && (argc == 4 || argc == 5)) {
      d["pin2"] = argv[3];
      if (argc == 5) {
        if (strcmp(argv[4], "low") == 0) d["pin2_active_low"] = true;
        else if (strcmp(argv[4], "high") == 0) d["pin2_active_low"] = false;
        else { p.println("led red pin <gpio> [low|high]"); return true; }
      } else {
        d["pin2_active_low"] = false;
      }
    } else {
      p.println("led red info|on|off|status|identify|test|find, led red pin <gpio> [low]");
      return true;
    }
    String err;
    if (!settingsSet(d.as<JsonObjectConst>(), err)) { p.println(err); return true; }
    char* info[3] = {argv[0], argv[1], (char*)"info"};
    return cliRed(p, 3, info);
  }

  void startTest(int colour) {
    testOn_ = true;
    testColour_ = colour;
    testStart_ = (uint32_t)millis();
  }

  led::Rgb frame(uint32_t now) {
    if (!ident_.active(now) && testOn_) {
      uint8_t br = set_.brightness < 64 ? 64 : set_.brightness;
      int c = testColour_;
      if (c < 0) {
        static const int cycle[4] = {led::C_RED, led::C_GREEN, led::C_BLUE, led::C_WHITE};
        c = cycle[((now - testStart_) / (TEST_MS / 4)) % 4];
      }
      return led::colourRgb(c, br);
    }
    led::View v;
    v.mode = set_.mode;
    v.colour = set_.colour;
    v.brightness = set_.brightness;
    return led::render(v, ident_, in_, now);
  }

  void save() {
    Preferences p;
    String ns = nvsNamespace();
    if (!p.begin(ns.c_str(), false)) { LOGE(MOD_ID, "NVS open failed"); return; }
    p.putBytes("cfg", &set_, sizeof set_);
    p.putBytes("cfg2", &set2_, sizeof set2_);
    p.putBytes("cfg3", &set3_, sizeof set3_);
    p.end();
    LOGD(MOD_ID, "saved: pin %d, mode %s, brightness %u, colour %s", set_.pin, led::modeName(set_.mode),
         set_.brightness, led::colourName(set_.colour));
  }
};

}  // namespace

Module* ledModule() {
  return bigStatic<Led>();   // (1.3.0, RAM) in PSRAM, not in internal .bss
}

void ledEarlyOff() {
  Settings s = defaults();
  loadSettings(s);
  Settings2 s2 = defaults2();
  loadSettings2(s2, s.pin);
  static_cast<Led*>(ledModule())->earlyPin(s.pin, s2.pin, low2Of(s2));
}

}  // namespace gw
