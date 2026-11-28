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
// The LED is written only from the loop task (setup(), loop(), the CLI); the HTTPS task only
// changes the settings, under the gateway lock.
#include "mod_led.h"

#include <Preferences.h>

#include "core_ble.h"
#include "core_config.h"
#include "core_events.h"
#include "core_jobs.h"
#include "core_json.h"
#include "core_log.h"
#include "core_net.h"
#include "core_pairing.h"
#include "core_signal.h"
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

enum Ent : uint8_t { E_STATUS = 0, E_MODE, E_COLOR, E_BRIGHT, N_ENT };
const char* const kEntIds[N_ENT] = {"led.status", "led.mode", "led.color", "led.brightness"};

// NVS record (version 1).
struct Settings {
  uint8_t ver;
  int8_t pin;          // -1 = no LED
  uint8_t brightness;  // 1-255
  uint8_t mode;        // led::Mode
  uint8_t colour;      // led::Colour, the manual colour (never C_OFF)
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
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "bolt"; }

  void begin() override {
    g_self = this;
    set_ = defaults();
    loadSettings(set_);
    memset(last_, 0, sizeof last_);
    out_.write(set_.pin, 0, 0, 0);
    signal::setIdentify(&Led::identifyThunk, &Led::availableThunk);
    LOGI(MOD_ID, "pin %d, mode %s, brightness %u", set_.pin, led::modeName(set_.mode), set_.brightness);
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    if (now - lastFrame_ < FRAME_MS) return;
    lastFrame_ = now;
    led::Rgb c;
    int pin;
    {
      Guard g;
      if (!haveIn_ || now - lastIn_ >= INPUTS_MS) gather(now);
      if (ident_.ended(now)) events::emitEntity(kEntIds[E_STATUS], "state");
      if (testOn_ && now - testStart_ >= TEST_MS) testOn_ = false;
      if (deb_.due(now)) {
        save();
        deb_.saved(now);
      }
      c = frame(now);
      pin = set_.pin;
    }
    out_.write(pin, c.r, c.g, c.b);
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
  }

  void state(JsonObject out) override {
    for (int i = 0; i < N_ENT; i++) fillState((Ent)i, out[kEntIds[i]].to<JsonObject>());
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
    char msg[48] = "";
    if (e == E_STATUS) {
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
      if (i != e) events::emitEntity(kEntIds[i], "state");
    jobs::finish(job, true, msg);  // the result event of this entity, with its job id
    return CommandResult::accepted(job);
  }

  void overview(JsonObject out) override {
    char t[64];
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
    t["help"] = "Shown for 3 s when you save, to check the pin. If nothing lights, try GPIO 38 (or 48).";
    JsonArray to = t["options"].to<JsonArray>();
    option(to, "", "(none)");
    for (int i = 1; i < led::N_COLOURS; i++) option(to, led::colourName(i), nullptr);
  }

  void settingsGet(JsonObject v) override {
    v["pin"] = set_.pin;
    v["mode"] = led::modeName(set_.mode);
    v["brightness"] = set_.brightness;
    v["color"] = led::colourName(set_.colour);
    v["test"] = "";
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    Settings s = set_;
    long x;
    if (!in["pin"].isNull()) {
      if (!numberOf(in["pin"], &x)) { err = "pin: a number"; return false; }
      const char* why = led::pinProblem((int)x, led::buildTarget(), GW_LED_BOARD_PIN);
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
    int test = 0;
    const char* tv = in["test"].isNull() ? "" : in["test"].as<const char*>();
    if (tv && *tv) {
      test = led::parseColour(tv);
      if (test <= 0) { err = "test: a colour"; return false; }
    }
    set_ = s;
    save();
    deb_.saved((uint32_t)millis());
    if (test > 0) startTest(test);
    for (int i = 0; i < N_ENT; i++) events::emitEntity(kEntIds[i], "state");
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
    if (set_.pin < 0) {
      err = "no LED pin set (led pin 48, or 38)";
      return false;
    }
    ident_.start((uint32_t)millis(), seconds);
    events::emitEntity(kEntIds[E_STATUS], "state");
    return true;
  }
  static bool identifyThunk(uint32_t s, String& err) { return g_self && g_self->identifyNow(s, err); }
  static bool availableThunk() { return g_self && g_self->set_.pin >= 0; }

  void earlyPin(int pin) { out_.write(pin, 0, 0, 0); }

 private:
  Settings set_;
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
      if (strcmp(eid, kEntIds[i]) == 0) return i;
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
    st["available"] = set_.pin >= 0;
    st["busy"] = false;
    switch (e) {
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
      default: st["value"] = set_.brightness; break;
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
    p.end();
    LOGD(MOD_ID, "saved: pin %d, mode %s, brightness %u, colour %s", set_.pin, led::modeName(set_.mode),
         set_.brightness, led::colourName(set_.colour));
  }
};

}  // namespace

Module* ledModule() {
  static Led m;
  return &m;
}

void ledEarlyOff() {
  Settings s = defaults();
  loadSettings(s);
  static_cast<Led*>(ledModule())->earlyPin(s.pin);
}

}  // namespace gw
