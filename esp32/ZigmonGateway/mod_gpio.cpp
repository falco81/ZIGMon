// ZIGMon ESP32 Gateway - the GPIO module (firmware 1.3, PROTOCOL.md 14).
//
// Items on the board's own pins, each an entity (only while the module is on; off by default):
//   output   switch         a relay or a MOSFET: on/off/toggle; active low; on at power-up (off, on or
//                           as it was); an optional pulse ("inching"): on for pulse_ms, then off
//   input    binary_sensor  a door contact, a PIR, a float switch: pull-up/down, debounce, invert
//   button   binary_sensor  a push button: pressed or not, and its presses as single / double / long
//                           (a gpio_received event for ZIGMon, a local event for the gateway's rules)
//   pwm      light | number a dimmer (a light with its brightness) or a fan's level (a number in %)
//   adc      sensor         a voltage on an ADC1 pin, scaled: value = mV * scale + offset
//   counter  sensor         impulses of a water, gas or electricity meter: the total (kept in NVS) and
//                           the rate
// Every pin goes through the pin registry (core_pins.h): strapping, flash, PSRAM, USB and console pins
// are refused, and so is a pin another module holds.
//
// Threading: the state under the gateway lock; the pins are read in loop() (every ~5 ms: buttons and
// contacts), a counter's pulses by an interrupt. NVS (namespace m_gpio): "on" the switch, "i0".."i15"
// the items, "out" the outputs' and dimmers' last state, "cnt" the counters' totals.
#include "mod_gpio.h"

#include <Preferences.h>
#include <new>

#include "core_board.h"
#include "core_events.h"
#include "core_jobs.h"
#include "core_json.h"
#include "core_localevents.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_util.h"
#include "gen_util.h"
#include "gpio_logic.h"
#include "led_logic.h"

namespace gw {
namespace {

using namespace gen;

const char* const MOD = "gpio";
const char* const NVS = "m_gpio";
const size_t MAX_COUNTERS = 8;
const uint32_t SAVE_EVERY_MS = 10UL * 60 * 1000;   // a counter's total: at most every 10 min ...
const uint32_t SAVE_EVERY_PULSES = 500;            // ... or every 500 pulses
const uint8_t PWM_BITS = 10;
const uint32_t PWM_MAX = (1u << PWM_BITS) - 1;

struct CounterIsr {
  volatile uint32_t count;
  volatile uint32_t lastUs;
  volatile uint32_t lastMs;
  uint32_t gapUs;
};
CounterIsr g_cnt[MAX_COUNTERS];

void IRAM_ATTR onPulse(void* arg) {
  CounterIsr* c = (CounterIsr*)arg;
  uint32_t now = (uint32_t)micros();
  if (now - c->lastUs < c->gapUs) return;   // a contact's bounce
  c->lastUs = now;
  c->lastMs = (uint32_t)millis();
  c->count = c->count + 1;
}

struct Run {
  bool on;              // output, pwm
  uint8_t level;        // pwm: 0-100
  uint8_t lastLevel;    // pwm: the level "on" returns to
  bool pulsing;
  uint32_t offAt;
  gpio::Debounce db;
  gpio::PressDetector pd;
  bool value;           // input, button
  uint32_t changedAt;   // Unix s
  uint32_t presses;
  uint8_t lastPress;
  uint32_t pressAt;     // Unix s
  float adc;
  uint32_t adcMv;
  bool adcOk;
  uint32_t nextMs;
  int8_t slot;          // counter: its interrupt slot
  uint32_t base;        // counter: pulses before this boot (NVS)
  uint32_t savedPulses;
  uint32_t savedAt;
  uint32_t reported;    // counter: the pulses last announced
  bool reportedOnce;
  gpio::PulseRate rate;
  irrf::Last last;
};

struct OutRec {         // "out": an output's or a dimmer's last state, by id
  char id[gpio::ID_LEN];
  uint8_t on, level;
};
struct CntRec {         // "cnt": a counter's pulses, by id
  char id[gpio::ID_LEN];
  uint32_t pulses;
};

class Gpio : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "GPIO"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "switch"; }
  bool enabled() const override { return enabled_; }
  bool ownsSwitch() const override { return true; }
  const char* description() const override {
    static char d[160];
    if (!d[0]) snprintf(d, sizeof d, "Relays, contacts, buttons, a dimmer or fan, an analog input and meter pulses on the board's pins%s",
                        board::gpioNote());
    return d;
  }

  void begin() override {
    max_ = board::scaled(16, 10);
    Preferences p;
    if (p.begin(NVS, true)) {
      enabled_ = p.getBool("on", false);
      p.end();
    }
    if (enabled_ && !bringUp(false)) enabled_ = false;
    LOGI(MOD, "%s; %u item(s)", enabled_ ? "on" : "off (the default)", (unsigned)n_);
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    Guard g;
    if (!enabled_ || !items_) return;
    for (size_t i = 0; i < n_; i++) tick(i, now);
    if (outDirty_ && now - outChangedAt_ > 2000) saveOut();
  }

  // ---- entities ----------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    if (!enabled_) return;
    char eid[32];
    for (size_t i = 0; i < n_; i++) {
      const gpio::Item& it = items_[i];
      JsonObject o = entityOut(out, entId(it.id, eid), MOD, typeOf(it), it.name);
      JsonArray a = o["actions"].to<JsonArray>();
      JsonArray at = o["attrs"].to<JsonArray>();
      switch (it.kind) {
        case gpio::K_OUTPUT:
          a.add("on"); a.add("off"); a.add("toggle");
          if (it.pulseMs) attrOut(at, "pulse_ms", "Pulse", "number", "ms");
          break;
        case gpio::K_INPUT:
          if (it.devClass[0]) o["device_class"] = it.devClass;
          attrOut(at, "last_change", "Last change", "number", nullptr);
          break;
        case gpio::K_BUTTON:
          o["device_class"] = "button";
          attrOut(at, "press", "Last press", "string", nullptr);
          attrOut(at, "presses", "Presses", "number", nullptr);
          attrOut(at, "last_press", "Last pressed", "number", nullptr);
          break;
        case gpio::K_PWM:
          if (it.pwmAs == gpio::PW_LIGHT) {
            a.add("on"); a.add("off"); a.add("toggle"); a.add("set"); a.add("step");
            JsonObject b = at.add<JsonObject>();
            b["key"] = "brightness"; b["label"] = "Brightness"; b["type"] = "number"; b["unit"] = "%";
            b["min"] = 0; b["max"] = 100; b["step"] = 1;
            JsonArray f = o["features"].to<JsonArray>();
            f.add("onoff"); f.add("brightness"); f.add("brightness_step");
            o["assumed"] = false;
          } else {
            a.add("set");
            o["unit"] = "%"; o["min"] = 0; o["max"] = 100; o["step"] = 1;
          }
          break;
        case gpio::K_ADC:
          if (it.unit[0]) o["unit"] = it.unit;
          attrOut(at, "mv", "Voltage at the pin", "number", "mV");
          break;
        case gpio::K_COUNTER: {
          if (it.unit[0]) o["unit"] = it.unit;
          o["value_attr"] = "total";   // (1.3) the value is attrs.total (PROTOCOL.md 14.4)
          attrOut(at, "total", "Total", "number", it.unit[0] ? it.unit : nullptr);
          attrOut(at, "rate", "Rate", "number", it.rateUnit[0] ? it.rateUnit : nullptr);
          attrOut(at, "pulses", "Pulses", "number", nullptr);
          break;
        }
      }
      o["pin"] = it.pin;
      o["kind"] = gpio::kindName(it.kind);
      o["confirm"].to<JsonArray>();
    }
  }

  void state(JsonObject out) override {
    if (!enabled_) return;
    char eid[32];
    for (size_t i = 0; i < n_; i++) entState(i, out[entId(items_[i].id, eid)].to<JsonObject>());
  }

  bool stateOf(const char* eid, JsonObject out) override {
    int i = entOf(eid);
    if (i < 0) return false;
    entState((size_t)i, out);
    return true;
  }

  CommandResult command(const char* eid, const char* action, JsonObjectConst args) override {
    int i = entOf(eid);
    if (i < 0) return CommandResult::fail(404, "unknown entity");
    const gpio::Item& it = items_[i];
    Run& r = run_[i];
    char msg[48] = "";
    if (it.kind == gpio::K_OUTPUT) {
      bool want;
      if (!strcmp(action, "on")) want = true;
      else if (!strcmp(action, "off")) want = false;
      else if (!strcmp(action, "toggle")) want = !r.on;
      else return CommandResult::fail(400, "unknown action (on, off, toggle)");
      setOutput((size_t)i, want, true);
      snprintf(msg, sizeof msg, "%s%s", want ? "on" : "off", want && it.pulseMs ? " (pulse)" : "");
    } else if (it.kind == gpio::K_PWM) {
      int lvl = r.level;
      JsonVariantConst v = args.isNull() ? JsonVariantConst() : args["value"];
      const char* attr = args.isNull() ? "" : (args["attr"] | "");
      float f;
      if (!strcmp(action, "on")) lvl = r.lastLevel ? r.lastLevel : 100;
      else if (!strcmp(action, "off")) lvl = 0;
      else if (!strcmp(action, "toggle")) lvl = r.level ? 0 : (r.lastLevel ? r.lastLevel : 100);
      else if (!strcmp(action, "set")) {
        if (*attr && strcmp(attr, "brightness") != 0 && strcmp(attr, "value") != 0) return CommandResult::fail(400, "attr: brightness");
        if (!args.isNull() && args["values"].is<JsonObjectConst>()) v = args["values"]["brightness"];
        if (!jsonFloat(v, &f) || f < 0 || f > 100) return CommandResult::fail(400, "value: 0 to 100 (%)");
        lvl = (int)(f + 0.5f);
      } else if (!strcmp(action, "step") && it.pwmAs == gpio::PW_LIGHT) {
        if (!jsonFloat(args.isNull() ? JsonVariantConst() : args["delta"], &f)) return CommandResult::fail(400, "delta: a number (%)");
        lvl = (int)(r.level + f + (f < 0 ? -0.5f : 0.5f));
        lvl = lvl < 0 ? 0 : lvl > 100 ? 100 : lvl;
      } else {
        return CommandResult::fail(400, it.pwmAs == gpio::PW_LIGHT ? "unknown action (on, off, toggle, set, step)" : "unknown action (set)");
      }
      setLevel((size_t)i, (uint8_t)lvl);
      snprintf(msg, sizeof msg, "%d %%", lvl);
    } else {
      return CommandResult::fail(400, "an input has no actions");
    }
    char job[12];
    jobs::create(eid, action, job);
    r.last.set(action, true, msg);
    jobs::finish(job, true, msg);
    return CommandResult::accepted(job);
  }

  void overview(JsonObject out) override {
    if (!enabled_) { out["text"] = "Off"; out["level"] = "info"; return; }
    size_t k[gpio::N_KINDS] = {0};
    for (size_t i = 0; i < n_; i++) k[items_[i].kind]++;
    char t[96];
    if (!n_) snprintf(t, sizeof t, "On, nothing set up yet");
    else snprintf(t, sizeof t, "%u output%s, %u input%s, %u other", (unsigned)k[gpio::K_OUTPUT], k[gpio::K_OUTPUT] == 1 ? "" : "s",
                  (unsigned)(k[gpio::K_INPUT] + k[gpio::K_BUTTON]), k[gpio::K_INPUT] + k[gpio::K_BUTTON] == 1 ? "" : "s",
                  (unsigned)(k[gpio::K_PWM] + k[gpio::K_ADC] + k[gpio::K_COUNTER]));
    out["text"] = t;
    out["level"] = problem_[0] ? "warn" : "ok";
  }

  // ---- settings -------------------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    fieldOut(f, "enabled", "Enabled", "bool", "Off by default. Off: no pin is touched and there are no entities.");
    char help[200];
    snprintf(help, sizeof help,
             "Each pin a relay, a contact, a button, a dimmer or fan, an analog input or a meter's pulses. "
             "Strapping, flash and PSRAM pins are refused. ADC: %s.",
             gpio::adcPins(led::buildTarget()));
    JsonObject o = fieldOut(f, "items", "Pins", "objects", nullptr);
    o["help"] = help;
    o["item_label"] = "pin";
    o["max_items"] = (int)max_;
    o["can_add"] = true;
    o["web"] = false;   // the GPIO page draws its own editor
    JsonArray it = o["item_fields"].to<JsonArray>();
    JsonObject x = itemField(it, "id", "ID", "text");
    x["readonly"] = true;
    x = itemField(it, "name", "Name", "text");
    x["max_len"] = (int)gpio::NAME_LEN - 1;
    x = itemField(it, "kind", "Kind", "select");
    x["default"] = "output";
    JsonArray ko = x["options"].to<JsonArray>();
    optionOut(ko, "output", "Output (relay)");
    optionOut(ko, "input", "Input (contact)");
    optionOut(ko, "button", "Button");
    optionOut(ko, "pwm", "PWM (dimmer, fan)");
    optionOut(ko, "adc", "Analog input");
    optionOut(ko, "counter", "Pulse counter");
    // "gpio", not "pin": ZIGMon keeps item fields named like a secret (a PIN code) out of its pages
    x = itemField(it, "gpio", "GPIO", "number");
    numRange(x, 0, 48);
    x = itemField(it, "active_low", "Active low", "bool", "The load is on when the pin is LOW (most relay boards)", "output,pwm");
    x = itemField(it, "power_on", "At power-up", "select", nullptr, "output");
    x["default"] = "off";
    JsonArray po = x["options"].to<JsonArray>();
    optionOut(po, "off", "Off");
    optionOut(po, "on", "On");
    optionOut(po, "last", "As it was");
    x = itemField(it, "pulse_ms", "Pulse", "number", "On for this long, then off by itself (a gate, a bell). 0 = no pulse", "output");
    numRange(x, 0, 3600000, "ms");
    x = itemField(it, "pull", "Pull", "select", nullptr, "input,button,counter");
    x["default"] = "up";
    JsonArray pu = x["options"].to<JsonArray>();
    optionOut(pu, "up", "Pull-up (to GND)");
    optionOut(pu, "down", "Pull-down (to 3.3 V)");
    optionOut(pu, "none", "None (external)");
    x = itemField(it, "invert", "Invert", "bool", "True when the pin is LOW (a contact to GND with the pull-up)", "input,button");
    x = itemField(it, "debounce_ms", "Debounce", "number",
                  "Input, button: the level must hold this long. Counter: the shortest time between two pulses",
                  "input,button,counter");
    numRange(x, 0, 1000, "ms");
    x = itemField(it, "device_class", "Shows as", "select", nullptr, "input");
    x["default"] = "";
    JsonArray dc = x["options"].to<JsonArray>();
    optionOut(dc, "", "State");
    optionOut(dc, "door", "Door");
    optionOut(dc, "window", "Window");
    optionOut(dc, "motion", "Motion");
    optionOut(dc, "moisture", "Water leak");
    optionOut(dc, "smoke", "Smoke");
    x = itemField(it, "long_ms", "Long press", "number", "Held this long: a long press", "button");
    numRange(x, 300, 10000, "ms");
    x = itemField(it, "double_ms", "Double press", "number", "A second press within this: a double press (0 = none, singles at once)", "button");
    numRange(x, 0, 1500, "ms");
    x = itemField(it, "pwm_as", "Drives", "select", nullptr, "pwm");
    x["default"] = "light";
    JsonArray pa = x["options"].to<JsonArray>();
    optionOut(pa, "light", "A dimmable light");
    optionOut(pa, "fan", "A fan (level in %)");
    x = itemField(it, "freq_hz", "PWM frequency", "number", "1000 for LEDs, 25000 for a 4-pin PC fan", "pwm");
    numRange(x, 100, 40000, "Hz");
    x = itemField(it, "min_pct", "Lowest level", "number", "When on, never below this (a fan that stalls)", "pwm");
    numRange(x, 0, 100, "%");
    x = itemField(it, "scale", "Scale", "number", "Analog: the value = mV x scale + offset (1:2 divider in V: 0.002)", "adc");
    x["step"] = 0.0001;
    x = itemField(it, "offset", "Offset", "number", "Analog: added. Counter: the meter's reading when counting began", "adc,counter");
    x["step"] = 0.001;
    x = itemField(it, "unit", "Unit", "text", "Analog: of the value. Counter: of the total (kWh, m³)", "adc,counter");
    x["max_len"] = (int)gpio::UNIT_LEN - 1;
    x = itemField(it, "decimals", "Decimals", "number", nullptr, "adc,counter");
    numRange(x, 0, 4);
    x = itemField(it, "interval_s", "Every", "number", "Analog: read this often. Counter: the rate's window", "adc,counter");
    numRange(x, 1, 3600, "s");
    x = itemField(it, "per_unit", "Impulses per unit", "number", "1000 imp/kWh = 1000; 1 pulse per litre for m³ = 1000", "counter");
    x["step"] = 0.001;
    x = itemField(it, "rate_unit", "Rate unit", "text", "W, l/min, m³/h", "counter");
    x["max_len"] = (int)gpio::UNIT_LEN - 1;
    x = itemField(it, "rate_scale", "Rate scale", "number", "Units per hour x this: kWh/h to W = 1000, m³/h to l/min = 16.667", "counter");
    x["step"] = 0.001;
    x = itemField(it, "edge", "Count on", "select", nullptr, "counter");
    x["default"] = "falling";
    JsonArray ed = x["options"].to<JsonArray>();
    optionOut(ed, "falling", "Falling edge (to GND)");
    optionOut(ed, "rising", "Rising edge");
  }

  void settingsGet(JsonObject v) override {
    v["enabled"] = enabled_;
    JsonArray a = v["items"].to<JsonArray>();
    withItems([&](const gpio::Item* it, size_t n) {
      for (size_t i = 0; i < n; i++) itemOut(it[i], a.add<JsonObject>());
    });
    v["problem"] = problem_;
    v["max_items"] = (int)max_;
    v["adc_pins"] = gpio::adcPins(led::buildTarget());
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    bool want = enabled_;
    bool bv;
    if (!in["enabled"].isNull()) {
      if (!jsonBool(in["enabled"], &bv)) { err = "enabled: true or false"; return false; }
      want = bv;
    }
    gpio::Item* list = (gpio::Item*)bigAlloc(sizeof(gpio::Item) * max_);
    if (!list) { err = "no memory"; return false; }
    size_t n = 0;
    bool haveList = !in["items"].isNull();
    bool ok = true;
    if (haveList) ok = itemsFrom(in["items"].as<JsonArrayConst>(), list, &n, err);
    else n = loadItems(list);
    if (ok && want) ok = pinsOk(list, n, !enabled_, err);
    if (!ok) { bigFree(list); return false; }
    if (haveList && !saveItems(list, n, err)) { bigFree(list); return false; }
    bool was = enabled_;
    if (was) takeDown(want ? "removed" : "removed");
    enabled_ = want;
    saveSwitch();
    if (want && !bringUp(true)) {
      enabled_ = false;
      saveSwitch();
      err = problem_[0] ? problem_ : "could not start";
      bigFree(list);
      return false;
    }
    if (want != was) LOGI(MOD, "switched %s", want ? "on" : "off");
    bigFree(list);
    return true;
  }

  // ---- web calls -------------------------------------------------------------------------------------------
  // GET x/pins                         the pin registry
  // POST x/counter {id,total}          set a counter's total to the meter's reading
  // POST x/test {id}                   an output on for 1 s
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "pins")) {
      pinsOut(out);
      out["adc_pins"] = gpio::adcPins(led::buildTarget());
      return 200;
    }
    if (!post) { err = "POST"; return 405; }
    if (!enabled_) { err = "the module is off: switch it on first"; return 409; }
    int i = indexOf(in["id"] | "");
    if (i < 0) { err = "unknown item"; return 404; }
    if (!strcmp(nm, "counter")) {
      float t;
      if (items_[i].kind != gpio::K_COUNTER) { err = "not a counter"; return 400; }
      if (!jsonFloat(in["total"], &t) || t < 0) { err = "total: the meter's reading, 0 or more"; return 400; }
      // the offset that makes the total what the meter shows
      gpio::Item& it = items_[i];
      it.offset = t - (float)((double)pulses((size_t)i) / (double)it.perUnit);
      String e2;
      saveItems(items_, n_, e2);
      emit((size_t)i);
      return 200;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI ---------------------------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("gpio info                       on/off, each pin, its state");
    p.println("gpio on|off                     switch the module on or off (off is the default)");
    p.println("gpio set <id> on|off|toggle     an output; a dimmer: gpio set <id> <0-100>");
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argc >= 2 ? argv[1] : "info";
    if (!strcmp(sub, "info")) {
      p.printf("gpio: %s, %u item(s)%s%s\n", enabled_ ? "on" : "off", (unsigned)(enabled_ ? n_ : 0), problem_[0] ? ", " : "", problem_);
      for (size_t i = 0; enabled_ && i < n_; i++) {
        const gpio::Item& it = items_[i];
        char st[48];
        stateText(i, st, sizeof st);
        p.printf("  %-16s GPIO %-2d %-8s %s  (%s)\n", it.id, it.pin, gpio::kindName(it.kind), st, it.name);
      }
      return true;
    }
    if ((!strcmp(sub, "on") || !strcmp(sub, "off")) && argc == 2) {
      JsonDocument d(jsonAlloc());
      d["enabled"] = !strcmp(sub, "on");
      String err;
      if (!settingsSet(d.as<JsonObjectConst>(), err)) p.println(err);
      else cliCommand(p, 1, argv);
      return true;
    }
    if (!strcmp(sub, "set") && argc == 4) {
      char eid[32];
      entId(argv[2], eid);
      JsonDocument d(jsonAlloc());
      const char* act = argv[3];
      if (isdigit((unsigned char)act[0])) {
        d["value"] = atoi(act);
        act = "set";
      }
      CommandResult r = command(eid, act, d.as<JsonObjectConst>());
      p.println(r.status == 202 ? "ok" : r.error.c_str());
      return true;
    }
    return false;
  }

 private:
  bool enabled_ = false;
  size_t max_ = 16;
  gpio::Item* items_ = nullptr;
  Run* run_ = nullptr;
  size_t n_ = 0;
  char problem_[64] = "";
  bool outDirty_ = false;
  uint32_t outChangedAt_ = 0;

  static const char* entId(const char* item, char out[32]) {
    snprintf(out, 32, "gpio.%s", item);
    return out;
  }
  int entOf(const char* eid) const {
    if (!enabled_ || !eid || strncmp(eid, "gpio.", 5) != 0) return -1;
    return indexOf(eid + 5);
  }
  int indexOf(const char* id) const {
    for (size_t i = 0; id && items_ && i < n_; i++)
      if (!strcmp(items_[i].id, id)) return (int)i;
    return -1;
  }
  static const char* typeOf(const gpio::Item& it) {
    switch (it.kind) {
      case gpio::K_OUTPUT: return "switch";
      case gpio::K_INPUT:
      case gpio::K_BUTTON: return "binary_sensor";
      case gpio::K_PWM: return it.pwmAs == gpio::PW_LIGHT ? "light" : "number";
      default: return "sensor";
    }
  }

  void emit(size_t i) {
    char eid[32];
    events::emitEntity(entId(items_[i].id, eid), "state");
  }

  uint32_t pulses(size_t i) const {
    const Run& r = run_[i];
    return r.base + (r.slot >= 0 ? g_cnt[r.slot].count : 0);
  }

  void stateText(size_t i, char* out, size_t cap) {
    const gpio::Item& it = items_[i];
    const Run& r = run_[i];
    switch (it.kind) {
      case gpio::K_OUTPUT: snprintf(out, cap, "%s", r.on ? "on" : "off"); break;
      case gpio::K_INPUT: snprintf(out, cap, "%s", r.value ? "true" : "false"); break;
      case gpio::K_BUTTON: snprintf(out, cap, "%s, %lu presses", r.value ? "pressed" : "released", (unsigned long)r.presses); break;
      case gpio::K_PWM: snprintf(out, cap, "%u %%", r.level); break;
      case gpio::K_ADC: snprintf(out, cap, "%.*f %s (%lu mV)", it.decimals, r.adc, it.unit, (unsigned long)r.adcMv); break;
      case gpio::K_COUNTER:
        snprintf(out, cap, "%.*f %s, %lu pulses", it.decimals, gpio::total(pulses(i), it.perUnit, it.offset), it.unit,
                 (unsigned long)pulses(i));
        break;
    }
  }

  void entState(size_t i, JsonObject st) {
    const gpio::Item& it = items_[i];
    Run& r = run_[i];
    st["available"] = true;
    st["busy"] = false;
    JsonObject a = st["attrs"].to<JsonObject>();
    a["pin"] = it.pin;
    switch (it.kind) {
      case gpio::K_OUTPUT:
        st["value"] = r.on ? "on" : "off";
        if (it.pulseMs) a["pulse_ms"] = it.pulseMs;
        break;
      case gpio::K_INPUT:
        st["value"] = r.value;
        a["last_change"] = r.changedAt;
        break;
      case gpio::K_BUTTON:
        st["value"] = r.value;
        a["press"] = gpio::pressName(r.lastPress);
        a["presses"] = r.presses;
        a["last_press"] = r.pressAt;
        break;
      case gpio::K_PWM:
        if (it.pwmAs == gpio::PW_LIGHT) {
          st["value"] = r.level ? "on" : "off";
          a["brightness"] = r.level ? r.level : r.lastLevel;
          a["assumed"] = false;
          a["source"] = "sent";
        } else {
          st["value"] = r.level;
        }
        break;
      case gpio::K_ADC:
        st["available"] = r.adcOk;
        if (r.adcOk) st["value"] = rounded(r.adc, it.decimals);
        else st["value"] = nullptr;
        a["mv"] = r.adcMv;
        break;
      case gpio::K_COUNTER: {
        uint32_t p = pulses(i);
        double tot = rounded(gpio::total(p, it.perUnit, it.offset), it.decimals);
        st["value"] = tot;
        a["total"] = tot;
        a["rate"] = rounded(r.rate.perHour(it.perUnit, (uint32_t)millis()) * it.rateScale, it.decimals);
        a["pulses"] = p;
        break;
      }
    }
    r.last.put(st);
  }

  // ---- the pins (under the lock, from loop() and the commands) ---------------------------------------------
  void writeOut(const gpio::Item& it, bool on) { digitalWrite((uint8_t)it.pin, (on != it.activeLow) ? HIGH : LOW); }

  void setOutput(size_t i, bool on, bool announce) {
    const gpio::Item& it = items_[i];
    Run& r = run_[i];
    writeOut(it, on);
    bool changed = r.on != on;
    r.on = on;
    r.pulsing = on && it.pulseMs;
    if (r.pulsing) r.offAt = (uint32_t)millis() + it.pulseMs;
    if (changed) {
      outDirty_ = true;
      outChangedAt_ = (uint32_t)millis();
      if (announce) emit(i);
    }
  }

  void setLevel(size_t i, uint8_t lvl) {
    const gpio::Item& it = items_[i];
    Run& r = run_[i];
    ledcWrite((uint8_t)it.pin, gpio::pwmDuty(lvl, it.minPct, it.activeLow, PWM_MAX));
    if (lvl) r.lastLevel = lvl;
    bool changed = r.level != lvl;
    r.level = lvl;
    r.on = lvl > 0;
    if (changed) {
      outDirty_ = true;
      outChangedAt_ = (uint32_t)millis();
      emit(i);
    }
  }

  void tick(size_t i, uint32_t now) {
    const gpio::Item& it = items_[i];
    Run& r = run_[i];
    switch (it.kind) {
      case gpio::K_OUTPUT:
        if (r.pulsing && (int32_t)(now - r.offAt) >= 0) {
          r.pulsing = false;
          setOutput(i, false, true);
          r.last.set("off", true, "pulse ended");
        }
        break;
      case gpio::K_INPUT:
      case gpio::K_BUTTON: {
        bool raw = digitalRead((uint8_t)it.pin) == HIGH;
        if (it.invert) raw = !raw;
        bool changed = r.db.sample(raw, now, it.debounceMs);
        if (changed) {
          r.value = r.db.level();
          r.changedAt = nowUnix();
          char eid[32];
          entId(it.id, eid);
          localevents::publish(localevents::Event{eid, localevents::K_BINARY, r.value ? "on" : "off", 0, nowUnix()});
          emit(i);
        }
        if (it.kind == gpio::K_BUTTON) {
          uint8_t p = r.pd.update(r.db.level(), now, it.longMs, it.doubleMs);
          if (p) pressed(i, p, now);
        }
        break;
      }
      case gpio::K_ADC:
        if ((int32_t)(now - r.nextMs) >= 0) {
          r.nextMs = now + (uint32_t)it.intervalS * 1000u;
          // four readings averaged (the ESP32's ADC is noisy); analogReadMilliVolts uses the chip's calibration
          uint32_t sum = 0;
          for (int k = 0; k < 4; k++) sum += analogReadMilliVolts((uint8_t)it.pin);
          uint32_t mv = (sum + 2) / 4;
          float v = gpio::adcValue(mv, it.scale, it.offset);
          bool was = r.adcOk;
          float before = r.adc;
          r.adcMv = mv;
          r.adc = v;
          r.adcOk = true;
          if (!was || gen::rounded(before, it.decimals) != gen::rounded(v, it.decimals)) emit(i);
        }
        break;
      case gpio::K_COUNTER: {
        if (r.slot < 0) break;
        uint32_t c = g_cnt[r.slot].count;
        uint32_t lastMs = g_cnt[r.slot].lastMs;
        uint32_t p = r.base + c;
        r.rate.sample(p, lastMs, now, (uint32_t)it.intervalS * 1000u);
        if ((int32_t)(now - r.nextMs) >= 0) {   // the total and the rate reported every 10 s at most
          r.nextMs = now + 10000;
          if (r.reported != p || !r.reportedOnce) {
            r.reported = p;
            r.reportedOnce = true;
            emit(i);
          }
        }
        if (p - r.savedPulses >= SAVE_EVERY_PULSES || (p != r.savedPulses && now - r.savedAt >= SAVE_EVERY_MS)) saveCounters();
        break;
      }
      default:
        break;
    }
  }

  void pressed(size_t i, uint8_t p, uint32_t now) {
    const gpio::Item& it = items_[i];
    Run& r = run_[i];
    r.lastPress = p;
    r.presses++;
    r.pressAt = nowUnix();
    char eid[32];
    entId(it.id, eid);
    // for the gateway's own rules, in the words of the board button (core_localevents.h)
    localevents::publish(localevents::Event{eid, localevents::K_PRESS,
                                            p == gpio::PR_DOUBLE ? "double_press" : p == gpio::PR_LONG ? "long_press" : "press",
                                            p == gpio::PR_DOUBLE ? 2 : 1, nowUnix()});
    // for ZIGMon: a press of the module's receiver, the word "<name> <type>" (PROTOCOL.md 11.5.4, 14.3)
    JsonDocument d(jsonAlloc());
    d["module"] = MOD;
    JsonObject co = d["code"].to<JsonObject>();
    co["protocol"] = "button";
    co["value"] = gpio::pressName(p);
    char word[48];
    snprintf(word, sizeof word, "%s %s", it.name, gpio::pressName(p));
    co["name"] = word;
    d["sensor"] = eid;
    d["press"] = gpio::pressName(p);
    String json;
    serializeJson(d, json);
    events::emitGateway("gpio_received", json.c_str());
    emit(i);
  }

  // ---- on / off ----------------------------------------------------------------------------------------------
  bool bringUp(bool announce) {
    problem_[0] = 0;
    items_ = (gpio::Item*)bigAlloc(sizeof(gpio::Item) * max_);
    run_ = (Run*)bigAlloc(sizeof(Run) * max_);
    if (!items_ || !run_) {
      LOGE(MOD, "no memory");
      freeAll();
      copyStr(problem_, sizeof problem_, "no memory");
      return false;
    }
    for (size_t i = 0; i < max_; i++) new (&run_[i]) Run();
    n_ = loadItems(items_);
    String err;
    if (!pinsOk(items_, n_, false, err)) {
      LOGW(MOD, "not started: %s", err.c_str());
      copyStr(problem_, sizeof problem_, err.c_str());
      freeAll();
      return false;
    }
    claimPins();
    loadOut();
    loadCounters();
    uint8_t slot = 0;
    uint32_t now = (uint32_t)millis();
    for (size_t i = 0; i < n_; i++) {
      const gpio::Item& it = items_[i];
      Run& r = run_[i];
      r.slot = -1;
      uint8_t pin = (uint8_t)it.pin;
      switch (it.kind) {
        case gpio::K_OUTPUT: {
          bool on = it.powerOn == gpio::PO_ON || (it.powerOn == gpio::PO_LAST && r.on);
          if (it.pulseMs) on = false;   // a pulse output never starts on
          writeOut(it, on);             // the level first, then the direction: no glitch
          pinMode(pin, OUTPUT);
          r.on = on;
          break;
        }
        case gpio::K_INPUT:
        case gpio::K_BUTTON: {
          pinMode(pin, it.pull == gpio::P_UP ? INPUT_PULLUP : it.pull == gpio::P_DOWN ? INPUT_PULLDOWN : INPUT);
          delayMicroseconds(50);
          bool raw = digitalRead(pin) == HIGH;
          if (it.invert) raw = !raw;
          r.db.reset(raw, now);
          r.value = raw;
          r.pd.reset();
          break;
        }
        case gpio::K_PWM:
          ledcAttach(pin, it.freqHz, PWM_BITS);
          ledcWrite(pin, gpio::pwmDuty(r.level, it.minPct, it.activeLow, PWM_MAX));
          r.on = r.level > 0;
          break;
        case gpio::K_ADC:
          pinMode(pin, INPUT);
          r.nextMs = now;
          break;
        case gpio::K_COUNTER:
          if (slot >= MAX_COUNTERS) { copyStr(problem_, sizeof problem_, "at most 8 counters"); break; }
          pinMode(pin, it.pull == gpio::P_UP ? INPUT_PULLUP : it.pull == gpio::P_DOWN ? INPUT_PULLDOWN : INPUT);
          r.slot = (int8_t)slot;
          g_cnt[slot].count = 0;
          g_cnt[slot].lastUs = 0;
          g_cnt[slot].lastMs = 0;
          g_cnt[slot].gapUs = (uint32_t)it.debounceMs * 1000u;
          attachInterruptArg(pin, onPulse, &g_cnt[slot], it.edge == gpio::E_RISING ? RISING : FALLING);
          r.savedPulses = r.base;
          r.savedAt = now;
          r.rate.reset(now);
          slot++;
          break;
      }
    }
    if (announce) emitAll("added");
    return true;
  }

  void takeDown(const char* what) {
    emitAll(what);
    if (items_) {
      saveCounters();
      saveOut();
      for (size_t i = 0; i < n_; i++) {
        const gpio::Item& it = items_[i];
        uint8_t pin = (uint8_t)it.pin;
        if (it.kind == gpio::K_COUNTER && run_[i].slot >= 0) detachInterrupt(pin);
        if (it.kind == gpio::K_PWM) ledcDetach(pin);
        if (it.kind == gpio::K_OUTPUT) writeOut(it, false);
        pinMode(pin, INPUT);   // let go
      }
    }
    pins::clear(MOD);
    freeAll();
  }

  void freeAll() {
    bigFree(items_);
    bigFree(run_);
    items_ = nullptr;
    run_ = nullptr;
    n_ = 0;
  }

  void emitAll(const char* what) {
    char eid[32];
    for (size_t i = 0; items_ && i < n_; i++) events::emitEntity(entId(items_[i].id, eid), what);
  }

  void claimPins() {
    pins::Claim c[16];
    size_t k = 0;
    for (size_t i = 0; i < n_ && k < 16; i++) {
      bool in = items_[i].kind == gpio::K_INPUT || items_[i].kind == gpio::K_BUTTON || items_[i].kind == gpio::K_ADC ||
                items_[i].kind == gpio::K_COUNTER;
      c[k++] = pins::Claim{items_[i].pin, in, items_[i].id, false};
    }
    pins::set(MOD, c, k);
  }

  // The pins of a list: each allowed by the registry, none twice, ADC on ADC1; switching on a board
  // without a GPIO header needs at least one set (to pads soldered).
  bool pinsOk(const gpio::Item* list, size_t n, bool switchingOn, String& err) {
    char buf[96];
    for (size_t i = 0; i < n; i++) {
      const gpio::Item& it = list[i];
      bool in = it.kind == gpio::K_INPUT || it.kind == gpio::K_BUTTON || it.kind == gpio::K_ADC || it.kind == gpio::K_COUNTER;
      const char* why = pins::problem(it.pin, in, MOD, buf, sizeof buf);
      String pre = String("items: item ") + (unsigned)(i + 1) + " (" + it.name + "): ";
      if (why) { err = pre + why; return false; }
      if (it.kind == gpio::K_ADC && !gpio::adcPin(it.pin, led::buildTarget())) {
        err = pre + "GPIO " + it.pin + " has no ADC1 channel (" + gpio::adcPins(led::buildTarget()) + ")";
        return false;
      }
      for (size_t k = 0; k < i; k++)
        if (list[k].pin == it.pin) { err = pre + "GPIO " + it.pin + " is " + list[k].name + "'s too"; return false; }
    }
    size_t counters = 0;
    for (size_t i = 0; i < n; i++) counters += list[i].kind == gpio::K_COUNTER;
    if (counters > MAX_COUNTERS) { err = "items: at most 8 pulse counters"; return false; }
    if (switchingOn) {
      const char* why = board::gpioProblem(n > 0);
      if (why) { err = String("enabled: ") + why; return false; }
    }
    return true;
  }

  // ---- the items as JSON ---------------------------------------------------------------------------------------
  static void itemOut(const gpio::Item& it, JsonObject o) {
    o["id"] = it.id;
    o["name"] = it.name;
    o["kind"] = gpio::kindName(it.kind);
    o["gpio"] = it.pin;
    o["active_low"] = it.activeLow;
    o["power_on"] = gpio::powerOnName(it.powerOn);
    o["pulse_ms"] = it.pulseMs;
    o["pull"] = gpio::pullName(it.pull);
    o["invert"] = it.invert;
    o["debounce_ms"] = it.debounceMs;
    o["device_class"] = it.devClass;
    o["long_ms"] = it.longMs;
    o["double_ms"] = it.doubleMs;
    o["pwm_as"] = gpio::pwmAsName(it.pwmAs);
    o["freq_hz"] = it.freqHz;
    o["min_pct"] = it.minPct;
    o["scale"] = it.scale;
    o["offset"] = it.offset;
    o["unit"] = it.unit;
    o["decimals"] = it.decimals;
    o["interval_s"] = it.intervalS;
    o["per_unit"] = it.perUnit;
    o["rate_unit"] = it.rateUnit;
    o["rate_scale"] = it.rateScale;
    o["edge"] = gpio::edgeName(it.edge);
  }

  // The "items" objects (PROTOCOL.md 11.5.3): an item with a known id keeps it (and its state), a new one
  // gets an id from its name. Every key optional on top of the kind's defaults.
  bool itemsFrom(JsonArrayConst a, gpio::Item* out, size_t* n, String& err) {
    if (a.isNull()) { err = "items: a list of objects"; return false; }
    if (a.size() > max_) { err = String("items: at most ") + (unsigned)max_; return false; }
    *n = 0;
    for (JsonVariantConst v : a) {
      String pre = String("items: item ") + (unsigned)(*n + 1) + ": ";
      if (!v.is<JsonObjectConst>()) { err = pre + "an object"; return false; }
      int k = gpio::parseKind(v["kind"] | "output");
      if (k < 0) { err = pre + "kind: output, input, button, pwm, adc or counter"; return false; }
      gpio::Item it;
      gpio::defaults(&it, (uint8_t)k);
      const char* nm = v["name"] | "";
      if (!*nm || strlen(nm) >= gpio::NAME_LEN || !isCleanText(nm, gpio::NAME_LEN - 1)) { err = pre + "name: 1-32 characters"; return false; }
      copyStr(it.name, sizeof it.name, nm);
      const char* id = v["id"] | "";
      if (*id) {
        if (!gpio::idOk(id)) { err = pre + "id: a-z, 0-9 and _, at most 16"; return false; }
        copyStr(it.id, sizeof it.id, id);
      } else {
        gpio::makeId(nm, it.id);
        uniqueId(it.id, out, *n);
      }
      for (size_t q = 0; q < *n; q++)
        if (!strcmp(out[q].id, it.id)) { err = pre + "id: the same id twice"; return false; }
      long x;
      float f;
      bool b;
      const char* s;
      JsonVariantConst pv = v["gpio"].isNull() ? v["pin"] : v["gpio"];
      if (!pv.isNull()) { if (!jsonLong(pv, &x) || x < 0 || x > 48) { err = pre + "gpio: a GPIO 0-48"; return false; } it.pin = (int8_t)x; }
      if (it.pin < 0) { err = pre + "gpio: a GPIO 0-48"; return false; }
      if (!v["active_low"].isNull()) { if (!jsonBool(v["active_low"], &b)) { err = pre + "active_low: true or false"; return false; } it.activeLow = b; }
      if ((s = v["power_on"].as<const char*>())) { int p = gpio::parsePowerOn(s); if (p < 0) { err = pre + "power_on: off, on or last"; return false; } it.powerOn = (uint8_t)p; }
      if (!v["pulse_ms"].isNull()) { if (!jsonLong(v["pulse_ms"], &x) || x < 0 || x > 3600000L) { err = pre + "pulse_ms: 0 to 3600000"; return false; } it.pulseMs = (uint32_t)x; }
      if ((s = v["pull"].as<const char*>())) { int p = gpio::parsePull(s); if (p < 0) { err = pre + "pull: none, up or down"; return false; } it.pull = (uint8_t)p; }
      if (!v["invert"].isNull()) { if (!jsonBool(v["invert"], &b)) { err = pre + "invert: true or false"; return false; } it.invert = b; }
      if (!v["debounce_ms"].isNull()) { if (!jsonLong(v["debounce_ms"], &x) || x < 0 || x > 1000) { err = pre + "debounce_ms: 0 to 1000"; return false; } it.debounceMs = (uint16_t)x; }
      if ((s = v["device_class"].as<const char*>())) copyStr(it.devClass, sizeof it.devClass, s);
      if (!v["long_ms"].isNull()) { if (!jsonLong(v["long_ms"], &x) || x < 300 || x > 10000) { err = pre + "long_ms: 300 to 10000"; return false; } it.longMs = (uint16_t)x; }
      if (!v["double_ms"].isNull()) { if (!jsonLong(v["double_ms"], &x) || x < 0 || x > 1500) { err = pre + "double_ms: 0 to 1500"; return false; } it.doubleMs = (uint16_t)x; }
      if ((s = v["pwm_as"].as<const char*>())) { int p = gpio::parsePwmAs(s); if (p < 0) { err = pre + "pwm_as: light or fan"; return false; } it.pwmAs = (uint8_t)p; }
      if (!v["freq_hz"].isNull()) { if (!jsonLong(v["freq_hz"], &x) || x < 100 || x > 40000) { err = pre + "freq_hz: 100 to 40000"; return false; } it.freqHz = (uint32_t)x; }
      if (!v["min_pct"].isNull()) { if (!jsonLong(v["min_pct"], &x) || x < 0 || x > 100) { err = pre + "min_pct: 0 to 100"; return false; } it.minPct = (uint8_t)x; }
      if (!v["scale"].isNull()) { if (!jsonFloat(v["scale"], &f)) { err = pre + "scale: a number"; return false; } it.scale = f; }
      if (!v["offset"].isNull()) { if (!jsonFloat(v["offset"], &f)) { err = pre + "offset: a number"; return false; } it.offset = f; }
      if ((s = v["unit"].as<const char*>())) copyStr(it.unit, sizeof it.unit, s);
      if (!v["decimals"].isNull()) { if (!jsonLong(v["decimals"], &x) || x < 0 || x > 4) { err = pre + "decimals: 0 to 4"; return false; } it.decimals = (uint8_t)x; }
      if (!v["interval_s"].isNull()) { if (!jsonLong(v["interval_s"], &x) || x < 1 || x > 3600) { err = pre + "interval_s: 1 to 3600"; return false; } it.intervalS = (uint16_t)x; }
      if (!v["per_unit"].isNull()) { if (!jsonFloat(v["per_unit"], &f)) { err = pre + "per_unit: a number"; return false; } it.perUnit = f; }
      if ((s = v["rate_unit"].as<const char*>())) copyStr(it.rateUnit, sizeof it.rateUnit, s);
      if (!v["rate_scale"].isNull()) { if (!jsonFloat(v["rate_scale"], &f)) { err = pre + "rate_scale: a number"; return false; } it.rateScale = f; }
      if ((s = v["edge"].as<const char*>())) { int p = gpio::parseEdge(s); if (p < 0) { err = pre + "edge: falling or rising"; return false; } it.edge = (uint8_t)p; }
      const char* why = gpio::check(it);
      if (why) { err = pre + why; return false; }
      out[(*n)++] = it;
    }
    return true;
  }

  static void uniqueId(char* id, const gpio::Item* list, size_t n) {
    char base[gpio::ID_LEN];
    copyStr(base, sizeof base, id);
    for (int k = 2; k < 100; k++) {
      bool taken = false;
      for (size_t i = 0; i < n; i++) taken = taken || !strcmp(list[i].id, id);
      if (!taken) return;
      char t[gpio::ID_LEN];
      snprintf(t, sizeof t, "%.12s_%d", base, k);
      copyStr(id, gpio::ID_LEN, t);
    }
  }

  // ---- NVS -----------------------------------------------------------------------------------------------------
  void saveSwitch() {
    Preferences p;
    if (!p.begin(NVS, false)) return;
    p.putBool("on", enabled_);
    p.end();
  }

  size_t loadItems(gpio::Item* out) const {
    size_t n = 0;
    Preferences p;
    if (!p.begin(NVS, true)) return 0;
    uint8_t buf[gpio::REC_BYTES + 64];
    for (size_t i = 0; i < max_; i++) {
      char key[12];
      snprintf(key, sizeof key, "i%u", (unsigned)i);
      size_t len = p.getBytesLength(key);
      if (!len || len > sizeof buf) continue;
      if (p.getBytes(key, buf, len) == len && gpio::decode(buf, len, &out[n])) n++;
    }
    p.end();
    return n;
  }

  bool saveItems(const gpio::Item* list, size_t n, String& err) {
    Preferences p;
    if (!p.begin(NVS, false)) { err = "NVS open failed"; return false; }
    bool ok = true;
    uint8_t buf[gpio::REC_BYTES + 64];
    for (size_t i = 0; i < 16; i++) {
      char key[12];
      snprintf(key, sizeof key, "i%u", (unsigned)i);
      if (i < n) {
        size_t len = gpio::encode(list[i], buf, sizeof buf);
        if (!len || p.putBytes(key, buf, len) != len) ok = false;
      } else if (p.isKey(key)) {
        p.remove(key);
      }
    }
    p.end();
    if (!ok) err = "NVS full: not saved";
    return ok;
  }

  template <typename F>
  void withItems(F fn) {
    if (enabled_ && items_) { fn(items_, n_); return; }
    gpio::Item* tmp = (gpio::Item*)bigAlloc(sizeof(gpio::Item) * max_);
    if (!tmp) return;
    size_t n = loadItems(tmp);
    fn(tmp, n);
    bigFree(tmp);
  }

  void loadOut() {
    Preferences p;
    if (!p.begin(NVS, true)) return;
    OutRec recs[16];
    size_t len = p.getBytesLength("out");
    if (len && len <= sizeof recs && len % sizeof(OutRec) == 0 && p.getBytes("out", recs, len) == len) {
      for (size_t k = 0; k < len / sizeof(OutRec); k++) {
        recs[k].id[gpio::ID_LEN - 1] = 0;
        int i = indexOf(recs[k].id);
        if (i < 0) continue;
        run_[i].on = recs[k].on != 0;
        if (items_[i].kind == gpio::K_PWM) {
          run_[i].lastLevel = recs[k].level ? recs[k].level : 100;
          run_[i].level = recs[k].on ? recs[k].level : 0;
        }
      }
    }
    p.end();
  }

  void saveOut() {
    outDirty_ = false;
    OutRec recs[16];
    size_t k = 0;
    for (size_t i = 0; i < n_ && k < 16; i++) {
      if (items_[i].kind != gpio::K_OUTPUT && items_[i].kind != gpio::K_PWM) continue;
      memset(&recs[k], 0, sizeof recs[k]);
      copyStr(recs[k].id, sizeof recs[k].id, items_[i].id);
      recs[k].on = run_[i].on ? 1 : 0;
      recs[k].level = items_[i].kind == gpio::K_PWM ? (run_[i].level ? run_[i].level : run_[i].lastLevel) : 0;
      k++;
    }
    Preferences p;
    if (!p.begin(NVS, false)) return;
    if (k) p.putBytes("out", recs, sizeof(OutRec) * k);
    else if (p.isKey("out")) p.remove("out");
    p.end();
  }

  void loadCounters() {
    Preferences p;
    if (!p.begin(NVS, true)) return;
    CntRec recs[MAX_COUNTERS];
    size_t len = p.getBytesLength("cnt");
    if (len && len <= sizeof recs && len % sizeof(CntRec) == 0 && p.getBytes("cnt", recs, len) == len) {
      for (size_t k = 0; k < len / sizeof(CntRec); k++) {
        recs[k].id[gpio::ID_LEN - 1] = 0;
        int i = indexOf(recs[k].id);
        if (i >= 0 && items_[i].kind == gpio::K_COUNTER) run_[i].base = recs[k].pulses;
      }
    }
    p.end();
  }

  void saveCounters() {
    CntRec recs[MAX_COUNTERS];
    size_t k = 0;
    uint32_t now = (uint32_t)millis();
    for (size_t i = 0; i < n_ && k < MAX_COUNTERS; i++) {
      if (items_[i].kind != gpio::K_COUNTER) continue;
      memset(&recs[k], 0, sizeof recs[k]);
      copyStr(recs[k].id, sizeof recs[k].id, items_[i].id);
      recs[k].pulses = pulses(i);
      run_[i].savedPulses = recs[k].pulses;
      run_[i].savedAt = now;
      k++;
    }
    if (!k) return;
    Preferences p;
    if (!p.begin(NVS, false)) return;
    p.putBytes("cnt", recs, sizeof(CntRec) * k);
    p.end();
  }
};

Gpio g_gpio;

}  // namespace

Module* gpioModule() { return &g_gpio; }

}  // namespace gw
