// ZIGMon ESP32 Gateway - the `button` module (1.3.0, PROTOCOL.md 11.10): the board's button as an input.
//
// The SLZB-06Mg26U's button and the ESP32-S3-DevKitC's BOOT button are both on GPIO 0 (a strapping pin:
// held down while the board powers up, it starts the ROM's download mode - so it is only read once the
// firmware runs, never driven). Off by default; switched on, it is:
//   - an entity "button.boot": type `button` with "input": true and no actions. Its presses (press,
//     double_press, triple_press, long_press) are "press" events with the word beside the state - what
//     ZIGMon's rules and the Stream Deck take as "a press on the gateway's button" - and local events
//     (core_localevents.h) for rules on the gateway itself;
//   - local actions, each chosen in the settings: a press, a double press, a long press may identify the
//     gateway, toggle the status LED, or nothing; a hold of 10 s reboots it (on by default once the module
//     is on), a hold of 20 s resets it to the factory settings (off by default) - the LED counts down from
//     10 s on, and the action is taken when the button is let go.
// The pin is polled every 10 ms on the loop task (no interrupt: nothing else uses it).
#include "mod_button.h"

#include <Preferences.h>

#include "button_logic.h"
#include "core_mem.h"
#include "core_board.h"
#include "core_events.h"
#include "core_json.h"
#include "core_localevents.h"
#include "core_log.h"
#include "core_pins.h"
#include "core_signal.h"
#include "core_sys.h"
#include "core_util.h"

namespace gw {
namespace {

const char* const MOD = "button";
const char* const EID = "button.boot";
const uint32_t POLL_MS = 10;

enum Act : uint8_t { A_NONE = 0, A_IDENTIFY, A_LED, N_ACTS };
const char* const kActs[N_ACTS] = {"none", "identify", "led_toggle"};
int parseAct(const char* s) {
  for (int i = 0; s && i < N_ACTS; i++)
    if (strcmp(s, kActs[i]) == 0) return i;
  return -1;
}

struct Settings {        // NVS "cfg" (version 1)
  uint8_t ver;
  int8_t pin;
  uint8_t activeLow;
  uint8_t onPress, onDouble, onLong;   // Act
  uint8_t rebootHold, factoryHold;
};

Settings defaults() {
  const board::Profile& p = board::current();
  return Settings{1, (int8_t)(p.button >= 0 ? p.button : 0), 1, A_NONE, A_NONE, A_IDENTIFY, 1, 0};
}

class Button : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Board button"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "switch"; }
  const char* description() const override {
    return board::current().id == GW_BOARD_SLZB06MG26U
               ? "The SLZB's button (GPIO 0): presses for ZIGMon's rules, identify, the LED; reboot on a 10 s hold."
               : "The board's BOOT button (GPIO 0): presses for ZIGMon's rules, identify, the LED; reboot on a 10 s hold.";
  }

  void begin() override {
    set_ = defaults();
    Preferences p;
    if (p.begin("m_button", true)) {
      if (p.getBytesLength("cfg") == sizeof(Settings)) {
        Settings s;
        p.getBytes("cfg", &s, sizeof s);
        if (s.ver == 1 && s.pin >= -1 && s.pin <= 48 && s.onPress < N_ACTS && s.onDouble < N_ACTS && s.onLong < N_ACTS) set_ = s;
      }
      p.end();
    }
  }

  bool start() override {
    char buf[96];
    if (set_.pin >= 0 && !boardPin(set_.pin)) {
      const char* why = pins::problem(set_.pin, true, MOD, buf, sizeof buf);
      if (why) { LOGW(MOD, "GPIO %d: %s", set_.pin, why); return true; }
      pins::Claim c{set_.pin, true, "button"};
      pins::set(MOD, &c, 1);
    }
    if (set_.pin >= 0) pinMode((uint8_t)set_.pin, set_.activeLow ? INPUT_PULLUP : INPUT_PULLDOWN);
    running_ = set_.pin >= 0;
    det_ = button::Detector();
    LOGI(MOD, "GPIO %d (%s)%s%s", set_.pin, set_.activeLow ? "active low" : "active high",
         set_.rebootHold ? "; reboot on a 10 s hold" : "", set_.factoryHold ? "; factory reset on a 20 s hold" : "");
    return true;
  }
  bool stop() override {
    pins::clear(MOD);
    if (running_ && set_.pin >= 0 && !boardPin(set_.pin)) pinMode((uint8_t)set_.pin, INPUT);
    running_ = false;
    signal::setHold(0, 0);
    return true;
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    if (now - last_ < POLL_MS) return;
    last_ = now;
    int pin;
    bool low;
    {
      Guard g;
      if (!enabled() || !running_) return;
      pin = set_.pin;
      low = set_.activeLow;
    }
    bool pressed = (digitalRead((uint8_t)pin) == LOW) == low;
    Guard g;
    uint8_t p = det_.feed(now, pressed);
    uint8_t st = det_.stage(now);
    uint8_t hold = 0;
    if (st == button::S_REBOOT && (set_.rebootHold || set_.factoryHold)) hold = 2;
    if (st == button::S_FACTORY && set_.factoryHold) hold = 3;
    else if (st == button::S_FACTORY && set_.rebootHold) hold = 2;
    signal::setHold(hold, det_.countdown(now));
    if (p) pressed_(p);
  }

  // ---- entities ------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    JsonObject e = out.add<JsonObject>();
    e["id"] = EID;
    e["module"] = MOD;
    e["type"] = "button";
    e["input"] = true;     // (PROTOCOL.md 11.10) pressed on the gateway, not by ZIGMon: no actions
    e["name"] = board::current().id == GW_BOARD_SLZB06MG26U ? "Gateway button" : "BOOT button";
    e["actions"].to<JsonArray>();
    JsonArray pr = e["presses"].to<JsonArray>();
    for (uint8_t i = button::P_SINGLE; i <= button::P_LONG; i++) pr.add(button::pressName(i));
    JsonArray at = e["attrs"].to<JsonArray>();
    attr(at, "press", "Last press", "string", nullptr);
    attr(at, "presses", "Presses", "number", nullptr);
    attr(at, "at", "Pressed at", "number", "s");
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
    return CommandResult::fail(400, "the board button is pressed on the gateway itself");
  }
  void overview(JsonObject out) override {
    char t[64];
    if (set_.pin < 0) snprintf(t, sizeof t, "No pin set");
    else if (lastPress_) snprintf(t, sizeof t, "GPIO %d, %lu presses, last: %s", set_.pin, (unsigned long)count_, button::pressName(lastPress_));
    else snprintf(t, sizeof t, "GPIO %d, not pressed yet", set_.pin);
    out["text"] = t;
    out["level"] = set_.pin < 0 ? "warn" : "ok";
  }

  // ---- settings ------------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    const board::Profile& bp = board::current();
    JsonObject p = f.add<JsonObject>();
    p["key"] = "pin"; p["label"] = "GPIO"; p["type"] = "number"; p["min"] = -1; p["max"] = 48;
    p["help"] = bp.id == GW_BOARD_SLZB06MG26U
                    ? "The SLZB-06Mg26U's button is GPIO 0. -1 = none."
                    : "GPIO 0 is the BOOT button of the ESP32-S3-DevKitC (keep it released while the board powers up: held, "
                      "it starts the download mode). -1 = none.";
    JsonObject l = f.add<JsonObject>();
    l["key"] = "active_low"; l["label"] = "Pressed = LOW"; l["type"] = "bool";
    l["help"] = "A button to ground with the pull-up (the BOOT button): on.";
    actField(f, "on_press", "A press", "What a single press does on the gateway (it is a ZIGMon event either way).");
    actField(f, "on_double", "A double press", nullptr);
    actField(f, "on_long", "A long press (0.8 s)", nullptr);
    JsonObject r = f.add<JsonObject>();
    r["key"] = "reboot_hold"; r["label"] = "Restart on a 10 s hold"; r["type"] = "bool";
    r["help"] = "Held 10 s (the LED blinks and counts down) and let go: the gateway restarts.";
    JsonObject x = f.add<JsonObject>();
    x["key"] = "factory_hold"; x["label"] = "Factory reset on a 20 s hold"; x["type"] = "bool";
    x["help"] = "Held 20 s (past the countdown, the LED flashes fast) and let go: every setting, the pairing and the "
                "password are erased. Off by default.";
    s["board_button"] = bp.button >= 0;   // (1.3.0) the web UI: the board has one at this pin
    s["board_pin"] = bp.button;
  }
  void settingsGet(JsonObject v) override {
    v["pin"] = set_.pin;
    v["active_low"] = set_.activeLow != 0;
    v["on_press"] = kActs[set_.onPress];
    v["on_double"] = kActs[set_.onDouble];
    v["on_long"] = kActs[set_.onLong];
    v["reboot_hold"] = set_.rebootHold != 0;
    v["factory_hold"] = set_.factoryHold != 0;
  }
  bool settingsSet(JsonObjectConst in, String& err) override {
    Settings s = set_;
    if (!in["pin"].isNull()) {
      if (!in["pin"].is<int>()) { err = "pin: a GPIO number"; return false; }
      int x = in["pin"].as<int>();
      char buf[96];
      const char* why = x < -1 || x > 48 ? "-1 (none) or a GPIO 0-48" : nullptr;
      if (!why && x >= 0 && !boardPin(x)) why = pins::problem(x, true, MOD, buf, sizeof buf);
      if (why) { err = String("pin: ") + why; return false; }
      s.pin = (int8_t)x;
    }
    struct { const char* key; uint8_t* dst; } bools[] = {{"active_low", &s.activeLow}, {"reboot_hold", &s.rebootHold},
                                                         {"factory_hold", &s.factoryHold}};
    for (auto& b : bools) {
      JsonVariantConst v = in[b.key];
      if (v.isNull()) continue;
      if (!v.is<bool>()) { err = String(b.key) + ": true or false"; return false; }
      *b.dst = v.as<bool>() ? 1 : 0;
    }
    struct { const char* key; uint8_t* dst; } acts[] = {{"on_press", &s.onPress}, {"on_double", &s.onDouble}, {"on_long", &s.onLong}};
    for (auto& a : acts) {
      JsonVariantConst v = in[a.key];
      if (v.isNull()) continue;
      int k = parseAct(v.as<const char*>());
      if (k < 0) { err = String(a.key) + ": none, identify or led_toggle"; return false; }
      *a.dst = (uint8_t)k;
    }
    const bool pinChanged = s.pin != set_.pin || s.activeLow != set_.activeLow;
    set_ = s;
    Preferences p;
    if (p.begin("m_button", false)) {
      p.putBytes("cfg", &set_, sizeof set_);
      p.end();
    }
    if (pinChanged && enabled()) {
      stop();
      start();
    }
    return true;
  }

  void cliHelp(Print& p) override {
    p.println("button                          the board button: pin, actions, presses");
  }
  bool cliCommand(Print& p, int argc, char** argv) override {
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "info") != 0)) return false;
    p.printf("GPIO %d (%s), press: %s, double: %s, long: %s, 10 s hold: %s, 20 s hold: %s\n", set_.pin,
             set_.activeLow ? "active low" : "active high", kActs[set_.onPress], kActs[set_.onDouble], kActs[set_.onLong],
             set_.rebootHold ? "restart" : "nothing", set_.factoryHold ? "factory reset" : "nothing");
    p.printf("%lu presses since boot%s%s\n", (unsigned long)count_, lastPress_ ? ", last: " : "",
             lastPress_ ? button::pressName(lastPress_) : "");
    return true;
  }

 private:
  Settings set_;
  button::Detector det_;
  bool running_ = false;
  uint32_t last_ = 0;
  uint8_t lastPress_ = 0;
  uint32_t count_ = 0, at_ = 0;

  static bool boardPin(int pin) { return pin == board::current().button; }

  static void attr(JsonArray at, const char* key, const char* label, const char* type, const char* unit) {
    JsonObject o = at.add<JsonObject>();
    o["key"] = key;
    o["label"] = label;
    o["type"] = type;
    if (unit) o["unit"] = unit;
  }
  static void actField(JsonArray f, const char* key, const char* label, const char* help) {
    JsonObject o = f.add<JsonObject>();
    o["key"] = key; o["label"] = label; o["type"] = "select";
    if (help) o["help"] = help;
    JsonArray op = o["options"].to<JsonArray>();
    const char* labels[N_ACTS] = {"Nothing", "Identify (blink)", "Toggle the status LED"};
    for (int i = 0; i < N_ACTS; i++) {
      JsonObject x = op.add<JsonObject>();
      x["value"] = kActs[i];
      x["label"] = labels[i];
    }
  }

  void fill(JsonObject st) {
    st["available"] = running_;
    st["busy"] = false;
    if (lastPress_ && lastPress_ <= button::P_LONG) st["value"] = button::pressName(lastPress_);
    else st["value"] = nullptr;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (lastPress_) a["press"] = button::pressName(lastPress_);
    else a["press"] = nullptr;
    a["presses"] = count_;
    if (at_) a["at"] = at_;
    else a["at"] = nullptr;
    st["last"] = nullptr;
  }

  void local(uint8_t act, const char* what) {
    String err;
    if (act == A_IDENTIFY && !signal::identify(10, "the board button", err)) LOGW(MOD, "%s: identify: %s", what, err.c_str());
    if (act == A_LED && !signal::ledToggle()) LOGW(MOD, "%s: no status LED to toggle", what);
  }

  // With the gateway lock (from loop()).
  void pressed_(uint8_t p) {
    if (p == button::P_HOLD_FACTORY && set_.factoryHold) {
      LOGW(MOD, "held 20 s: factory reset");
      signal::setHold(3, 0);
      defer(Deferred::FactoryReset, 500);
      return;
    }
    if ((p == button::P_HOLD_FACTORY || p == button::P_HOLD_REBOOT) && set_.rebootHold) {
      LOGW(MOD, "held 10 s: restarting");
      defer(Deferred::Reboot, 500);
      return;
    }
    if (p == button::P_HOLD_FACTORY || p == button::P_HOLD_REBOOT) p = button::P_LONG;   // no hold action set: a long press
    lastPress_ = p;
    count_++;
    at_ = nowUnix();
    const char* w = button::pressName(p);
    LOGI(MOD, "%s", w);
    char extra[40];
    snprintf(extra, sizeof extra, "{\"press\":\"%s\"}", w);
    events::emitEntityWith(EID, "press", extra);
    localevents::publish(localevents::Event{EID, localevents::K_PRESS, w, (int32_t)count_, at_});
    local(p == button::P_SINGLE ? set_.onPress : p == button::P_DOUBLE ? set_.onDouble : p == button::P_LONG ? set_.onLong : (uint8_t)A_NONE, w);
  }
};

}  // namespace

Module* buttonModule() {
  return bigStatic<Button>();   // (1.3.0, RAM) in PSRAM, not in internal .bss
}

}  // namespace gw
