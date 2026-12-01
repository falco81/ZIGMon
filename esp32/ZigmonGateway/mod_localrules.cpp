// ZIGMon ESP32 Gateway - local rules (firmware 1.3, PROTOCOL.md 16).
//
// "When -> then" rules that run on the gateway itself (localrules_logic.h has the engine): a GPIO or BLE
// button's press, a binary sensor's change, a sensor's value past a threshold (with hysteresis), a time
// of day, or ZIGMon unreachable for N minutes -> a GPIO output, a lamp, an IR or 433 MHz code, the
// Status LED - and a Yeelock only when "Allow locks" is on (off by default). A rule may run always or
// only while ZIGMon is offline, and has a cooldown.
//
// Each rule is also a `switch` entity localrules.<id> (on = the rule is enabled; attrs count, fired_at)
// so ZIGMon shows when it fired and can switch it. Actions go through the target module's command(),
// exactly as ZIGMon's would; the outcome is a `localrule_fired` event.
//
// loop() (under the gateway lock): local events at once, states and values every second, the clock once
// a minute. NVS (namespace m_localrules): "cfg" (on, allow locks, offline after), "r0".."r23" the rules,
// "st" each rule's count and last firing (saved at most once a minute).
#include "mod_localrules.h"

#include <Preferences.h>
#include <time.h>

#include "core_board.h"
#include "core_config.h"
#include "core_events.h"
#include "core_fallback.h"
#include "core_jobs.h"
#include "core_json.h"
#include "core_localevents.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_netcfg.h"
#include "core_registry.h"
#include "core_signal.h"
#include "core_sys.h"
#include "core_util.h"
#include "gen_util.h"
#include "gpio_logic.h"
#include "localrules_logic.h"

namespace gw {
namespace {

using namespace gen;

const char* const MOD = "localrules";
const char* const NVS = "m_localrules";
const size_t MAX_RULES = 24;

struct CfgRec {
  uint8_t ver;   // 1
  uint8_t enabled;
  uint8_t allowLocks;
  uint16_t offlineS;
};

struct StatRec {
  char id[rules::ID_LEN];
  uint32_t count, firedAt;
};

struct Outcome {
  bool ok;
  char msg[48];
};

class LocalRules : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Local rules"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "bolt"; }
  bool enabled() const override { return enabled_; }
  bool ownsSwitch() const override { return true; }
  const char* description() const override {
    return "When -> then on the gateway itself: buttons, contacts, thresholds, times; they work while ZIGMon is down";
  }

  void begin() override {
    max_ = board::scaled(MAX_RULES, 16);
    loadCfg();
    // (1.3.0) every local event, copied into the inbox (the loop acts on it); heard while off too, for the
    // editor's "press the button" (x/events)
    localevents::subscribe(heard, this);
    if (enabled_) bringUp(false);
    LOGI(MOD, "%s; %u rule(s)%s", enabled_ ? "on" : "off (the default)", (unsigned)n_, allowLocks_ ? ", locks allowed" : "");
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    Guard g;
    if (!enabled_ || !rules_) return;
    // presses: at once
    rules::Heard e;
    while (inbox_.next(&cursor_, &e)) {
      for (size_t i = 0; i < n_; i++)
        if (rules::onPress(rules_[i], e.entity, e.kind)) fire(i, now, e.kind);
    }
    if (now - lastTick_ < 1000) return;
    lastTick_ = now;
    bool off = zigmonOffline();
    uint32_t offS = offlineFor();
    // the clock: the local minute
    bool clockOk = clockSet();
    int wday = -1, minute = -1;
    uint32_t day = 0;
    if (clockOk) {
      time_t t = (time_t)nowUnix();
      struct tm lt;
      localtime_r(&t, &lt);
      wday = lt.tm_wday;
      minute = lt.tm_hour * 60 + lt.tm_min;
      day = (uint32_t)(netcfg::civilToEpoch(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, 0, 0, 0) / 86400);
    }
    for (size_t i = 0; i < n_; i++) {
      const rules::Rule& r = rules_[i];
      rules::Run& run = run_[i];
      bool go = false;
      switch (r.trigger) {
        case rules::T_STATE: {
          int b = boolOf(r.source);
          if (b >= 0) go = rules::onBool(r, run, b == 1);
          break;
        }
        case rules::T_ABOVE:
        case rules::T_BELOW: {
          float v;
          if (valueOf(r.source, r.attr, &v)) go = rules::onValue(r, run, v);
          break;
        }
        case rules::T_TIME: go = rules::onTime(r, run, clockOk, wday, minute, day); break;
        case rules::T_OFFLINE: go = rules::onOffline(r, run, off ? offS : 0); break;
        default: break;
      }
      if (go) fire(i, now, nullptr);
      (void)off;
    }
    if (statsDirty_ && now - statsAt_ > 60000) saveStats();
  }

  // ---- entities: a switch per rule -----------------------------------------------------------------------
  void describe(JsonArray out) override {
    if (!enabled_) return;
    char eid[32];
    for (size_t i = 0; i < n_; i++) {
      JsonObject o = entityOut(out, entId(rules_[i].id, eid), MOD, "switch", rules_[i].name);
      JsonArray a = o["actions"].to<JsonArray>();
      a.add("on"); a.add("off"); a.add("toggle"); a.add("run");
      JsonArray at = o["attrs"].to<JsonArray>();
      attrOut(at, "count", "Fired", "number", nullptr);
      attrOut(at, "fired_at", "Last fired", "number", nullptr);
      attrOut(at, "last_ok", "Last action worked", "bool", nullptr);
      o["confirm"].to<JsonArray>();
    }
  }

  void state(JsonObject out) override {
    if (!enabled_) return;
    char eid[32];
    for (size_t i = 0; i < n_; i++) entState(i, out[entId(rules_[i].id, eid)].to<JsonObject>());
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
    rules::Rule& r = rules_[i];
    char msg[48];
    bool ok = true;
    if (!strcmp(action, "run")) {
      Outcome o = act((size_t)i);
      rules::fired(run_[i], (uint32_t)millis(), nowUnix());
      statsDirty_ = true;
      ok = o.ok;
      copyStr(msg, sizeof msg, o.msg);
    } else {
      bool want;
      if (!strcmp(action, "on")) want = true;
      else if (!strcmp(action, "off")) want = false;
      else if (!strcmp(action, "toggle")) want = !r.enabled;
      else return CommandResult::fail(400, "unknown action (on, off, toggle, run)");
      if (r.enabled != want) {
        r.enabled = want;
        String err;
        saveRules(rules_, n_, err);
      }
      snprintf(msg, sizeof msg, "rule %s", want ? "enabled" : "disabled");
    }
    char job[12];
    jobs::create(eid, action, job);
    last_[i].set(action, ok, msg);
    jobs::finish(job, ok, msg);
    return CommandResult::accepted(job);
  }

  void overview(JsonObject out) override {
    if (!enabled_) { out["text"] = "Off"; out["level"] = "info"; return; }
    size_t on = 0;
    for (size_t i = 0; i < n_; i++) on += rules_[i].enabled;
    char t[80];
    snprintf(t, sizeof t, "%u rule%s, %u enabled%s", (unsigned)n_, n_ == 1 ? "" : "s", (unsigned)on,
             zigmonOffline() ? "; ZIGMon offline" : "");
    out["text"] = t;
    out["level"] = "ok";
  }

  // ---- settings ------------------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    fieldOut(f, "enabled", "Enabled", "bool", "Off by default. Off: no rule runs.");
    fieldOut(f, "allow_locks", "Allow locks", "bool",
             "Off by default. On: a rule may lock, unlock or open a Yeelock - with nobody asked. A wrong rule, or "
             "someone pressing the button, opens it.");
    JsonObject x = fieldOut(f, "offline_s", "ZIGMon offline after", "number",
                            "No signed request from ZIGMon for this long counts as offline (\"only when ZIGMon is offline\")");
    numRange(x, 30, 3600, "s");
    JsonObject o = fieldOut(f, "rules", "Rules", "objects", "When -> then, on the gateway. Count and Last fired are kept.");
    o["item_label"] = "rule";
    o["max_items"] = (int)max_;
    o["can_add"] = true;
    o["web"] = false;
    JsonArray it = o["item_fields"].to<JsonArray>();
    x = itemField(it, "id", "ID", "text");
    x["readonly"] = true;
    x = itemField(it, "name", "Name", "text");
    x["max_len"] = (int)rules::NAME_LEN - 1;
    x = itemField(it, "enabled", "Enabled", "bool");
    x["default"] = true;
    x = itemField(it, "trigger", "When", "select");
    x["default"] = "press";
    JsonArray to = x["options"].to<JsonArray>();
    optionOut(to, "press", "A button is pressed");
    optionOut(to, "state", "A sensor or switch changes");
    optionOut(to, "above", "A value rises above");
    optionOut(to, "below", "A value falls below");
    optionOut(to, "time", "At a time of day");
    optionOut(to, "offline", "ZIGMon is unreachable");
    x = itemField(it, "source", "Source", "text", "The entity: gpio.doorbell, i2c.living_room", "press,state,above,below");
    x["max_len"] = (int)rules::ENT_LEN - 1;
    x = itemField(it, "match", "Press / becomes", "select", nullptr, "press,state");
    x["default"] = "any";
    JsonArray mo = x["options"].to<JsonArray>();
    optionOut(mo, "any", "Any");
    optionOut(mo, "single", "Single press");
    optionOut(mo, "double", "Double press");
    optionOut(mo, "long", "Long press");
    optionOut(mo, "on", "On / true");
    optionOut(mo, "off", "Off / false");
    x = itemField(it, "attr", "Value", "text", "A STATE attr (temperature, co2); empty = the entity's value", "above,below");
    x["max_len"] = (int)rules::ATTR_LEN - 1;
    x = itemField(it, "threshold", "Threshold", "number", nullptr, "above,below");
    x["step"] = 0.1;
    x = itemField(it, "hysteresis", "Hysteresis", "number", "It fires again only after coming back this far", "above,below");
    numRange(x, 0, 10000, nullptr, 0.1);
    x = itemField(it, "at", "At", "text", "HH:MM, local time (needs the clock: NTP)", "time");
    x["max_len"] = 5;
    x = itemField(it, "days", "Days", "text", "daily, weekdays, weekend or mon,tue,...", "time");
    x["max_len"] = 27;
    x = itemField(it, "offline_min", "For", "number", "ZIGMon unreachable this long", "offline");
    numRange(x, 1, 1440, "min");
    x = itemField(it, "action", "Then", "select");
    x["default"] = "toggle";
    JsonArray ao = x["options"].to<JsonArray>();
    optionOut(ao, "on", "Switch on");
    optionOut(ao, "off", "Switch off");
    optionOut(ao, "toggle", "Toggle");
    optionOut(ao, "press", "Press (IR / 433 MHz code)");
    optionOut(ao, "night", "Lamp: night light");
    optionOut(ao, "full", "Lamp: full");
    optionOut(ao, "lock", "Lock (Allow locks)");
    optionOut(ao, "unlock", "Unlock (Allow locks)");
    optionOut(ao, "open", "Open (Allow locks)");
    optionOut(ao, "led", "Status LED");
    x = itemField(it, "target", "Target", "text", "The entity acted on: gpio.relay, lightremote.living_1, ir.tv_power");
    x["max_len"] = (int)rules::ENT_LEN - 1;
    x = itemField(it, "arg", "LED", "text", "identify, off, status, or a colour (red, green, blue, ...)");
    x["max_len"] = (int)rules::ARG_LEN - 1;
    x = itemField(it, "when", "Runs", "select");
    x["default"] = "always";
    JsonArray wo = x["options"].to<JsonArray>();
    optionOut(wo, "always", "Always");
    optionOut(wo, "offline", "Only while ZIGMon is offline");
    x = itemField(it, "cooldown_s", "Cooldown", "number", "At most once in this time");
    numRange(x, 0, 65535, "s");
    x = itemField(it, "count", "Fired", "number");
    x["readonly"] = true;
    x = itemField(it, "fired_at", "Last fired", "number");
    x["readonly"] = true;
  }

  void settingsGet(JsonObject v) override {
    v["enabled"] = enabled_;
    v["allow_locks"] = allowLocks_;
    v["offline_s"] = offlineS_;
    JsonArray a = v["rules"].to<JsonArray>();
    if (enabled_ && rules_) {
      for (size_t i = 0; i < n_; i++) ruleOut(rules_[i], &run_[i], a.add<JsonObject>());
    } else {
      rules::Rule* tmp = (rules::Rule*)bigAlloc(sizeof(rules::Rule) * max_);
      if (tmp) {
        size_t n = loadRules(tmp);
        for (size_t i = 0; i < n; i++) ruleOut(tmp[i], nullptr, a.add<JsonObject>());
        bigFree(tmp);
      }
    }
    v["zigmon_offline"] = zigmonOffline();
    v["max_items"] = (int)max_;
    fallback::json(v["from_zigmon"].to<JsonObject>());   // (PROTOCOL.md 20) read-only: the rules ZIGMon sent
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    bool want = enabled_, locks = allowLocks_, bv;
    uint16_t offS = offlineS_;
    long x;
    if (!in["enabled"].isNull()) { if (!jsonBool(in["enabled"], &bv)) { err = "enabled: true or false"; return false; } want = bv; }
    if (!in["allow_locks"].isNull()) { if (!jsonBool(in["allow_locks"], &bv)) { err = "allow_locks: true or false"; return false; } locks = bv; }
    if (!in["offline_s"].isNull()) { if (!jsonLong(in["offline_s"], &x) || x < 30 || x > 3600) { err = "offline_s: 30 to 3600"; return false; } offS = (uint16_t)x; }
    rules::Rule* list = nullptr;
    size_t n = 0;
    bool haveList = !in["rules"].isNull();
    if (haveList) {
      list = (rules::Rule*)bigAlloc(sizeof(rules::Rule) * max_);
      if (!list) { err = "no memory"; return false; }
      if (!rulesFrom(in["rules"].as<JsonArrayConst>(), list, &n, err) || !saveRules(list, n, err)) { bigFree(list); return false; }
    }
    if (locks && !allowLocks_) LOGW(MOD, "locks allowed in local rules");
    allowLocks_ = locks;
    offlineS_ = offS;
    bool was = enabled_;
    if (was && rules_) saveStats();
    if (was) takeDown();
    enabled_ = want;
    saveCfg();
    if (want) bringUp(true);
    bigFree(list);
    if (was != want) LOGI(MOD, "switched %s", want ? "on" : "off");
    return true;
  }

  // ---- web calls ------------------------------------------------------------------------------------------------
  // GET x/entities: every entity of the other modules (id, name, type, actions, numeric attrs), for the editor
  // GET x/events: the local events since boot (the last 16), to pick a button by pressing it
  // POST x/run {id}: run a rule's action now
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "entities")) {
      JsonDocument d(jsonAlloc());
      registry::describe(d.to<JsonObject>());
      JsonArray a = out["entities"].to<JsonArray>();
      JsonArray mods = d["modules"].as<JsonArray>();
      for (JsonObject m : mods) {
        if (!strcmp(m["id"] | "", MOD)) continue;
        JsonArray es = m["entities"].as<JsonArray>();
        for (JsonObject e : es) {
          JsonObject o = a.add<JsonObject>();
          o["id"] = e["id"];
          o["name"] = e["name"];
          o["type"] = e["type"];
          o["module"] = m["id"];
          o["actions"] = e["actions"];
          JsonArray at = o["attrs"].to<JsonArray>();
          JsonArray xa = e["attrs"].as<JsonArray>();
          for (JsonObject x : xa)
            if (!strcmp(x["type"] | "", "number")) at.add(x["key"]);
          if (!e["device_class"].isNull()) o["device_class"] = e["device_class"];
        }
      }
      out["allow_locks"] = allowLocks_;
      out["zigmon_offline"] = zigmonOffline();
      return 200;
    }
    if (!strcmp(nm, "events")) {
      JsonArray a = out["events"].to<JsonArray>();
      uint32_t c = inbox_.last() > rules::Inbox::RING ? inbox_.last() - (uint32_t)rules::Inbox::RING : 0;
      rules::Heard e;
      uint32_t now = (uint32_t)millis();
      while (inbox_.next(&c, &e)) {
        JsonObject o = a.add<JsonObject>();
        o["seq"] = e.seq;
        o["entity"] = e.entity;
        o["kind"] = e.kind;
        o["ago_s"] = (now - e.atMs) / 1000;
      }
      out["last"] = inbox_.last();
      return 200;
    }
    if (!strcmp(nm, "run")) {
      if (!post) { err = "POST"; return 405; }
      char eid[32];
      entId(in["id"] | "", eid);
      CommandResult r = command(eid, "run", JsonObjectConst());
      if (r.status != 202) { err = r.error; return r.status; }
      int i = entOf(eid);
      out["ok"] = i >= 0 && last_[i].ok;
      out["msg"] = i >= 0 ? last_[i].msg : "";
      return 200;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI ---------------------------------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("localrules info                 on/off, each rule, how often it fired");
    p.println("localrules on|off               switch the module on or off (off is the default)");
    p.println("localrules run <id>             run a rule's action now");
    p.println("localrules enable|disable <id>  switch one rule");
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argc >= 2 ? argv[1] : "info";
    if (!strcmp(sub, "info")) {
      p.printf("localrules: %s, locks %s, ZIGMon %s\n", enabled_ ? "on" : "off", allowLocks_ ? "ALLOWED" : "not allowed",
               zigmonOffline() ? "offline" : "online");
      for (size_t i = 0; enabled_ && i < n_; i++) {
        const rules::Rule& r = rules_[i];
        p.printf("  %-14s %-3s %s %s -> %s %s  fired %lu x%s\n", r.id, r.enabled ? "on" : "off", rules::triggerName(r.trigger),
                 r.trigger <= rules::T_BELOW ? r.source : "", rules::verbName(r.verb), r.verb == rules::V_LED ? r.arg : r.target,
                 (unsigned long)run_[i].count, r.when == rules::W_OFFLINE ? " (offline only)" : "");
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
    if ((!strcmp(sub, "run") || !strcmp(sub, "enable") || !strcmp(sub, "disable")) && argc == 3) {
      char eid[32];
      entId(argv[2], eid);
      CommandResult r = command(eid, !strcmp(sub, "run") ? "run" : !strcmp(sub, "enable") ? "on" : "off", JsonObjectConst());
      int i = entOf(eid);
      p.println(r.status == 202 && i >= 0 ? last_[i].msg : r.error.c_str());
      return true;
    }
    return false;
  }

 private:
  bool enabled_ = false, allowLocks_ = false;
  uint16_t offlineS_ = 180;
  size_t max_ = MAX_RULES;
  rules::Rule* rules_ = nullptr;
  rules::Run* run_ = nullptr;
  irrf::Last* last_ = nullptr;
  size_t n_ = 0;
  uint32_t cursor_ = 0, lastTick_ = 0;
  rules::Inbox inbox_;   // (1.3.0) what the local events said, for the loop (heard())

  // A subscriber of core_localevents: on the publisher's task with the gateway lock held - only a copy.
  static void heard(const localevents::Event& e, void* ctx) {
    char w[rules::HEARD_WORD];
    if (!ctx || !rules::wordOf(e.kind, e.word, w, sizeof w)) return;
    ((LocalRules*)ctx)->inbox_.push(e.entity, w, (uint32_t)millis());
  }
  bool statsDirty_ = false;
  uint32_t statsAt_ = 0;

  static const char* entId(const char* item, char out[32]) {
    snprintf(out, 32, "localrules.%.20s", item);
    return out;
  }
  int entOf(const char* eid) const {
    if (!enabled_ || !eid || strncmp(eid, "localrules.", 11) != 0) return -1;
    for (size_t i = 0; i < n_; i++)
      if (!strcmp(rules_[i].id, eid + 11)) return (int)i;
    return -1;
  }

  uint32_t offlineFor() const {
    uint32_t up = (uint32_t)(millis() / 1000);
    if (!config::paired()) return up;
    uint32_t ago = signal::zigmonAgoS();
    return ago == 0xFFFFFFFFu ? up : ago;
  }
  bool zigmonOffline() const { return offlineFor() >= offlineS_; }

  void entState(size_t i, JsonObject st) {
    st["available"] = true;
    st["busy"] = false;
    st["value"] = rules_[i].enabled ? "on" : "off";
    JsonObject a = st["attrs"].to<JsonObject>();
    a["count"] = run_[i].count;
    a["fired_at"] = run_[i].firedAt;
    a["last_ok"] = last_[i].have ? last_[i].ok : true;
    a["trigger"] = rules::triggerName(rules_[i].trigger);
    last_[i].put(st);
  }

  // ---- reading other entities ------------------------------------------------------------------------------------
  // -1 unknown, 0 false/off, 1 true/on
  static int boolOf(const char* eid) {
    JsonDocument d(jsonAlloc());
    if (!registry::stateOf(eid, d.to<JsonObject>())) return -1;
    if (d["available"].is<bool>() && !d["available"].as<bool>()) return -1;
    JsonVariantConst v = d["value"];
    if (v.is<bool>()) return v.as<bool>() ? 1 : 0;
    if (v.is<const char*>()) {
      const char* s = v.as<const char*>();
      if (!strcmp(s, "on") || !strcmp(s, "open") || !strcmp(s, "unlocked") || !strcmp(s, "true")) return 1;
      if (!strcmp(s, "off") || !strcmp(s, "closed") || !strcmp(s, "locked") || !strcmp(s, "false")) return 0;
      return -1;
    }
    if (v.is<long>()) return v.as<long>() ? 1 : 0;
    return -1;
  }

  static bool valueOf(const char* eid, const char* attr, float* out) {
    JsonDocument d(jsonAlloc());
    if (!registry::stateOf(eid, d.to<JsonObject>())) return false;
    if (d["available"].is<bool>() && !d["available"].as<bool>()) return false;
    JsonVariantConst v = d["value"];
    if (attr && *attr) v = d["attrs"][attr];
    if (!(v.is<double>() || v.is<long>()) || v.is<bool>()) return false;
    *out = v.as<float>();
    return true;
  }

  // ---- firing --------------------------------------------------------------------------------------------------
  void fire(size_t i, uint32_t now, const char* why) {
    const rules::Rule& r = rules_[i];
    rules::Run& run = run_[i];
    if (!rules::gate(r, run, zigmonOffline(), now)) return;
    rules::fired(run, now, nowUnix());
    statsDirty_ = true;
    Outcome o = act(i);
    last_[i].set("fired", o.ok, o.msg);
    LOGI(MOD, "%s fired%s%s: %s", r.id, why ? " on " : "", why ? why : "", o.msg);
    JsonDocument d(jsonAlloc());
    d["module"] = MOD;
    d["rule"] = r.id;
    d["name"] = r.name;
    d["ok"] = o.ok;
    d["msg"] = o.msg;
    d["count"] = run.count;
    String json;
    serializeJson(d, json);
    events::emitGateway("localrule_fired", json.c_str());
    char eid[32];
    events::emitEntity(entId(r.id, eid), "state");
  }

  static Outcome done(bool ok, const char* msg) {
    Outcome o;
    o.ok = ok;
    copyStr(o.msg, sizeof o.msg, msg);
    return o;
  }

  static bool hasAction(Module* m, const char* eid, const char* action) {
    JsonDocument d(jsonAlloc());
    JsonArray a = d.to<JsonArray>();
    m->describe(a);
    for (JsonObject e : a) {
      if (strcmp(e["id"] | "", eid) != 0) continue;
      JsonArray acts = e["actions"].as<JsonArray>();
      for (JsonVariant x : acts)
        if (!strcmp(x | "", action)) return true;
    }
    return false;
  }

  Outcome act(size_t i) {
    const rules::Rule& r = rules_[i];
    char m[128];
    if (r.verb == rules::V_LED) {
      String err;
      if (!strcmp(r.arg, "identify")) {
        if (!signal::identify(10, "a local rule", err)) return done(false, err.c_str());
        return done(true, "LED: identify");
      }
      Module* led = registry::find("led");
      if (!led || !led->enabled()) return done(false, "the Status LED is off");
      JsonDocument d(jsonAlloc());
      const char* ent = "led.color";
      if (!strcmp(r.arg, "off") || !strcmp(r.arg, "status")) ent = "led.mode";
      d["value"] = r.arg;
      CommandResult cr = led->command(ent, "set", d.as<JsonObjectConst>());
      snprintf(m, sizeof m, "LED: %s", r.arg);
      return done(cr.status == 202, cr.status == 202 ? m : cr.error.c_str());
    }
    if (rules::isLockVerb(r.verb) && !allowLocks_) return done(false, "locks are not allowed in local rules");
    Module* mod = registry::ownerOf(r.target);
    if (!mod) {
      snprintf(m, sizeof m, "%s: no such entity (is its module on?)", r.target);
      return done(false, m);
    }
    if (!allowLocks_ && !strncmp(r.target, "yeelock.", 8)) return done(false, "locks are not allowed in local rules");
    const char* verb = rules::verbName(r.verb);
    if (r.verb == rules::V_TOGGLE && !hasAction(mod, r.target, "toggle")) {
      int b = boolOf(r.target);
      verb = b == 1 ? "off" : "on";
    }
    CommandResult cr = mod->command(r.target, verb, JsonObjectConst());
    if (cr.status != 202 && cr.status != 200) {
      snprintf(m, sizeof m, "%s %s: %s", verb, r.target, cr.error.c_str());
      return done(false, m);
    }
    snprintf(m, sizeof m, "%s %s", verb, r.target);
    return done(true, m);
  }

  // ---- on / off ------------------------------------------------------------------------------------------------
  void bringUp(bool announce) {
    rules_ = (rules::Rule*)bigAlloc(sizeof(rules::Rule) * max_);
    run_ = (rules::Run*)bigAlloc(sizeof(rules::Run) * max_);
    last_ = (irrf::Last*)bigAlloc(sizeof(irrf::Last) * max_);
    if (!rules_ || !run_ || !last_) {
      LOGE(MOD, "no memory");
      freeAll();
      enabled_ = false;
      return;
    }
    n_ = loadRules(rules_);
    for (size_t i = 0; i < n_; i++) rules::resetRun(&run_[i]);
    loadStats();
    cursor_ = inbox_.last();   // only what happens from now on
    if (announce) emitAll("added");
  }

  void takeDown() {
    emitAll("removed");
    freeAll();
  }

  void freeAll() {
    bigFree(rules_);
    bigFree(run_);
    bigFree(last_);
    rules_ = nullptr;
    run_ = nullptr;
    last_ = nullptr;
    n_ = 0;
  }

  void emitAll(const char* what) {
    char eid[32];
    for (size_t i = 0; rules_ && i < n_; i++) events::emitEntity(entId(rules_[i].id, eid), what);
  }

  // ---- the rules as JSON ------------------------------------------------------------------------------------------
  static void ruleOut(const rules::Rule& r, const rules::Run* run, JsonObject o) {
    o["id"] = r.id;
    o["name"] = r.name;
    o["enabled"] = r.enabled;
    o["trigger"] = rules::triggerName(r.trigger);
    o["source"] = r.source;
    o["match"] = rules::matchName(r.match);
    o["attr"] = r.attr;
    o["threshold"] = rounded(r.threshold, 3);
    o["hysteresis"] = rounded(r.hysteresis, 3);
    char t[6], d[32];
    rules::clockText(r.minute, t);
    rules::daysText(r.days, d, sizeof d);
    o["at"] = t;
    o["days"] = d;
    o["offline_min"] = r.offlineMin;
    o["action"] = rules::verbName(r.verb);
    o["target"] = r.target;
    o["arg"] = r.arg;
    o["when"] = rules::whenName(r.when);
    o["cooldown_s"] = r.cooldownS;
    o["count"] = run ? run->count : 0;
    o["fired_at"] = run ? run->firedAt : 0;
  }

  bool rulesFrom(JsonArrayConst a, rules::Rule* out, size_t* n, String& err) {
    if (a.isNull()) { err = "rules: a list of objects"; return false; }
    if (a.size() > max_) { err = String("rules: at most ") + (unsigned)max_; return false; }
    *n = 0;
    for (JsonVariantConst v : a) {
      String pre = String("rules: item ") + (unsigned)(*n + 1) + ": ";
      if (!v.is<JsonObjectConst>()) { err = pre + "an object"; return false; }
      rules::Rule r;
      rules::defaults(&r);
      const char* nm = v["name"] | "";
      copyStr(r.name, sizeof r.name, nm);
      const char* id = v["id"] | "";
      if (*id) copyStr(r.id, sizeof r.id, id);
      else {
        gpio::makeId(*nm ? nm : "rule", r.id);
        for (int q = 2; q < 100; q++) {
          bool taken = false;
          for (size_t i = 0; i < *n; i++) taken = taken || !strcmp(out[i].id, r.id);
          if (!taken) break;
          char base[gpio::ID_LEN];
          gpio::makeId(*nm ? nm : "rule", base);
          snprintf(r.id, sizeof r.id, "%.12s_%d", base, q);
        }
      }
      bool b;
      long x;
      float f;
      const char* s;
      int k;
      if (!v["enabled"].isNull()) { if (!jsonBool(v["enabled"], &b)) { err = pre + "enabled: true or false"; return false; } r.enabled = b; }
      if ((s = v["trigger"].as<const char*>())) { if ((k = rules::parseTrigger(s)) < 0) { err = pre + "trigger: press, state, above, below, time or offline"; return false; } r.trigger = (uint8_t)k; }
      if ((s = v["source"].as<const char*>())) copyStr(r.source, sizeof r.source, s);
      if ((s = v["match"].as<const char*>())) { if ((k = rules::parseMatch(s)) < 0) { err = pre + "match: any, single, double, long, on or off"; return false; } r.match = (uint8_t)k; }
      if ((s = v["attr"].as<const char*>())) copyStr(r.attr, sizeof r.attr, s);
      if (!v["threshold"].isNull()) { if (!jsonFloat(v["threshold"], &f)) { err = pre + "threshold: a number"; return false; } r.threshold = f; }
      if (!v["hysteresis"].isNull()) { if (!jsonFloat(v["hysteresis"], &f) || f < 0) { err = pre + "hysteresis: 0 or more"; return false; } r.hysteresis = f; }
      if ((s = v["at"].as<const char*>()) && *s) { if (!rules::parseClock(s, &r.minute)) { err = pre + "at: HH:MM"; return false; } }
      if ((s = v["days"].as<const char*>()) && *s) { if (!rules::parseDays(s, &r.days)) { err = pre + "days: daily, weekdays, weekend or mon,tue,..."; return false; } }
      if (!v["offline_min"].isNull()) { if (!jsonLong(v["offline_min"], &x) || x < 1 || x > 1440) { err = pre + "offline_min: 1 to 1440"; return false; } r.offlineMin = (uint16_t)x; }
      if ((s = v["action"].as<const char*>())) { if ((k = rules::parseVerb(s)) < 0) { err = pre + "action: on, off, toggle, press, night, full, lock, unlock, open or led"; return false; } r.verb = (uint8_t)k; }
      if ((s = v["target"].as<const char*>())) copyStr(r.target, sizeof r.target, s);
      if ((s = v["arg"].as<const char*>())) copyStr(r.arg, sizeof r.arg, s);
      if ((s = v["when"].as<const char*>())) { if ((k = rules::parseWhen(s)) < 0) { err = pre + "when: always or offline"; return false; } r.when = (uint8_t)k; }
      if (!v["cooldown_s"].isNull()) { if (!jsonLong(v["cooldown_s"], &x) || x < 0 || x > 65535) { err = pre + "cooldown_s: 0 to 65535"; return false; } r.cooldownS = (uint16_t)x; }
      // a rule that is not about one doesn't keep stale fields
      if (r.trigger == rules::T_TIME || r.trigger == rules::T_OFFLINE) r.source[0] = 0;
      if (r.verb == rules::V_LED) r.target[0] = 0;
      else r.arg[0] = 0;
      if (rules::isLockVerb(r.verb) && !allowLocks_ && !(v["_allow"] | false)) {
        // saved even so (switched on later), but said: it will not run until locks are allowed
        LOGW(MOD, "rule %s locks/unlocks, but locks are not allowed: it will not act", r.id);
      }
      const char* why = rules::check(r);
      if (why) { err = pre + why; return false; }
      for (size_t i = 0; i < *n; i++)
        if (!strcmp(out[i].id, r.id)) { err = pre + "id: the same id twice"; return false; }
      out[(*n)++] = r;
    }
    return true;
  }

  // ---- NVS --------------------------------------------------------------------------------------------------------
  void loadCfg() {
    Preferences p;
    if (!p.begin(NVS, true)) return;
    CfgRec r;
    if (p.getBytesLength("cfg") == sizeof r && p.getBytes("cfg", &r, sizeof r) == sizeof r && r.ver == 1) {
      enabled_ = r.enabled == 1;
      allowLocks_ = r.allowLocks == 1;
      offlineS_ = r.offlineS >= 30 && r.offlineS <= 3600 ? r.offlineS : 180;
    }
    p.end();
  }

  void saveCfg() {
    CfgRec r{1, (uint8_t)(enabled_ ? 1 : 0), (uint8_t)(allowLocks_ ? 1 : 0), offlineS_};
    Preferences p;
    if (!p.begin(NVS, false)) return;
    p.putBytes("cfg", &r, sizeof r);
    p.end();
  }

  size_t loadRules(rules::Rule* out) const {
    Preferences p;
    if (!p.begin(NVS, true)) return 0;
    size_t n = 0;
    uint8_t buf[rules::REC_BYTES];
    for (size_t i = 0; i < max_; i++) {
      char key[12];
      snprintf(key, sizeof key, "r%u", (unsigned)i);
      if (p.getBytesLength(key) != sizeof buf || p.getBytes(key, buf, sizeof buf) != sizeof buf) continue;
      if (rules::decode(buf, sizeof buf, &out[n])) n++;
    }
    p.end();
    return n;
  }

  bool saveRules(const rules::Rule* list, size_t n, String& err) {
    Preferences p;
    if (!p.begin(NVS, false)) { err = "NVS open failed"; return false; }
    bool ok = true;
    uint8_t buf[rules::REC_BYTES];
    for (size_t i = 0; i < MAX_RULES; i++) {
      char key[12];
      snprintf(key, sizeof key, "r%u", (unsigned)i);
      if (i < n) {
        if (!rules::encode(list[i], buf, sizeof buf) || p.putBytes(key, buf, sizeof buf) != sizeof buf) ok = false;
      } else if (p.isKey(key)) {
        p.remove(key);
      }
    }
    p.end();
    if (!ok) err = "NVS full: not saved";
    return ok;
  }

  void loadStats() {
    Preferences p;
    if (!p.begin(NVS, true)) return;
    size_t len = p.getBytesLength("st");
    StatRec* recs = (StatRec*)bigAlloc(sizeof(StatRec) * MAX_RULES);
    if (recs && len && len <= sizeof(StatRec) * MAX_RULES && len % sizeof(StatRec) == 0 && p.getBytes("st", recs, len) == len) {
      for (size_t k = 0; k < len / sizeof(StatRec); k++) {
        recs[k].id[rules::ID_LEN - 1] = 0;
        for (size_t i = 0; i < n_; i++)
          if (!strcmp(rules_[i].id, recs[k].id)) {
            run_[i].count = recs[k].count;
            run_[i].firedAt = recs[k].firedAt;
          }
      }
    }
    bigFree(recs);
    p.end();
  }

  void saveStats() {
    statsDirty_ = false;
    statsAt_ = (uint32_t)millis();
    if (!n_) return;
    StatRec* recs = (StatRec*)bigAlloc(sizeof(StatRec) * n_);
    if (!recs) return;
    for (size_t i = 0; i < n_; i++) {
      copyStr(recs[i].id, sizeof recs[i].id, rules_[i].id);
      recs[i].count = run_[i].count;
      recs[i].firedAt = run_[i].firedAt;
    }
    Preferences p;
    if (p.begin(NVS, false)) {
      p.putBytes("st", recs, sizeof(StatRec) * n_);
      p.end();
    }
    bigFree(recs);
  }
};

LocalRules& rulesMod() {   // (1.3.0, RAM) in PSRAM, made on first use (was a static in internal RAM)
  static LocalRules* p = bigNew<LocalRules>();
  return *p;
}

}  // namespace

Module* localrulesModule() { return &rulesMod(); }

}  // namespace gw
