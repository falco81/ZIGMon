// ZIGMon ESP32 Gateway - the module registry.
#include "core_registry.h"

#include "core_board.h"
#include "core_config.h"

#include "radio_clash.h"

#include <Preferences.h>

#include "core_console.h"
#include "core_events.h"
#include "core_health.h"
#include "core_json.h"
#include "core_log.h"
#include "core_sys.h"
#include "core_util.h"

namespace gw {

void Module::factoryReset() {
  Preferences p;
  String ns = nvsNamespace();
  if (p.begin(ns.c_str(), false)) {
    p.clear();
    p.end();
  }
}

namespace registry {

static Module* g_mods[MAX_MODULES];
static size_t g_n = 0;

// The core's own secret arguments, then each module's.
static const cli::SecretRule kCoreRules[] = {
    {"wifi", "set", 3},   // wifi set <ssid> <password>
};
static cli::SecretRule g_rules[16];
static size_t g_nRules = 0;

static bool validId(const char* id) {
  if (!id || !*id || strlen(id) > 13) return false;
  for (const char* p = id; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) return false;
  return true;
}

bool add(Module* m) {
  if (!m || g_n >= MAX_MODULES || !validId(m->id()) || find(m->id())) {
    LOGE("modules", "cannot register module '%s'", m ? m->id() : "?");
    return false;
  }
  g_mods[g_n++] = m;
  return true;
}

static bool g_rebootPending = false;

bool wantEnabled(Module* m) {
  if (m->ownsSwitch()) return m->enabled();
  Preferences p;
  String ns = m->nvsNamespace();
  bool on = config::freshInstall() ? false : m->enabledByDefault();   // (1.15.5) a clean flash: every module off
  if (p.begin(ns.c_str(), true)) {
    if (p.isKey("enabled")) on = p.getBool("enabled", on);
    p.end();
  }
  return on;
}

static void saveEnabled(Module* m, bool on) {
  Preferences p;
  String ns = m->nvsNamespace();
  if (!p.begin(ns.c_str(), false)) { LOGE("modules", "%s: NVS open failed", m->id()); return; }
  p.putBool("enabled", on);
  p.end();
}

// "added" / "removed" for each entity the module describes now.
static void emitAll(Module* m, const char* what) {
  JsonDocument d(jsonAlloc());
  JsonArray a = d.to<JsonArray>();
  m->describe(a);
  for (JsonObject e : a) {
    const char* id = e["id"] | "";
    if (*id) events::emitEntity(id, what);
  }
}

void beginAll() {
  g_nRules = 0;
  for (const auto& r : kCoreRules) g_rules[g_nRules++] = r;
  for (size_t i = 0; i < g_n; i++) {
    Guard g;
    Module* m = g_mods[i];
    if (health::safeMode()) {       // (1.3) safe mode: no module runs, its settings are left alone
      LOGW("modules", "%s: not started (safe mode)", m->id());
      continue;
    }
    bool on = wantEnabled(m);
    m->begin();   // settings only: an off module is configurable too
    if (m->ownsSwitch()) {          // it started itself in begin() when it is on
      m->setRunState(false, true);
      LOGI("modules", "%s %s is %s", m->id(), m->version(), m->enabled() ? "on" : "off");
    } else if (on) {
      bool ok = m->start();
      m->setRunState(ok, true);
      if (ok) LOGI("modules", "%s %s started", m->id(), m->version());
      else LOGE("modules", "%s %s did not start", m->id(), m->version());
    } else {
      LOGI("modules", "%s %s is off", m->id(), m->version());
    }
    size_t n = 0;
    const cli::SecretRule* r = m->cliSecrets(&n);
    for (size_t k = 0; r && k < n && g_nRules < sizeof g_rules / sizeof g_rules[0]; k++)
      g_rules[g_nRules++] = r[k];
  }
}

static bool isOnById(const char* id) {
  Module* m = find(id);
  return m && m->enabled();
}

Module* clashWith(Module* m) {   // (1.5.4, radio_clash.h)
  const char* other = m ? radioclash::with(m->id(), isOnById) : nullptr;
  return other ? find(other) : nullptr;
}

bool yields(Module* m) { return m && radioclash::yields(m->id(), isOnById); }

// (1.15.0, the third bug hunt) a module whose start() or stop() is running. On the Raspberry Pi a
// start can let the gateway lock go while the root helper works (gw::Unguard), so a second switch
// could reach start() again, or an "off" could see the module still off and the start then run it.
static Module* g_changing[8];
static bool changing(Module* m) {
  for (Module* c : g_changing) if (c == m) return true;
  return false;
}
struct ChangingMark {
  int slot = -1;
  explicit ChangingMark(Module* m) {
    for (int i = 0; i < (int)(sizeof g_changing / sizeof g_changing[0]); i++)
      if (!g_changing[i]) { g_changing[i] = m; slot = i; break; }
  }
  ~ChangingMark() { if (slot >= 0) g_changing[slot] = nullptr; }
};

int setEnabled(Module* m, bool on, const char* by, bool* reboot, String& err) {
  *reboot = false;
  if (!m) { err = "unknown module"; return 404; }
  if (changing(m)) {
    err = String(m->name()) + " is being switched right now: try again in a moment";
    return 409;
  }
  if (health::safeMode()) {
    // (1.15.9) safe mode: a module may be switched OFF (kept so - it then stays off when the gateway restarts normally,
    // the way out of a module that crashes it at its start); switching one ON waits for the normal start
    if (on) { err = "safe mode: the modules are not running; switch on after a normal restart"; return 409; }
    if (m->ownsSwitch()) {
      err = String(m->name()) + " keeps its switch with its settings: restart normally first";
      return 409;
    }
    if (!wantEnabled(m)) return 0;
    saveEnabled(m, false);
    LOGW("modules", "%s switched off by %s in safe mode: it stays off after a normal restart", m->id(), by ? by : "?");
    return 0;
  }
  char why[220];
  if (on && !m->enabled() && m->parent()) {   // (1.5.0) a submodule runs on its parent
    Module* p = find(m->parent());
    if (!p || !p->enabled()) {
      err = String("switch on ") + (p ? p->name() : m->parent()) + " first: " + m->name() + " runs on it";
      return 409;
    }
  }
  if (on && !m->enabled()) {   // (1.5.4) two radio submodules that cannot share the receiver
    Module* o = clashWith(m);
    if (o) {
      err = String(m->name()) + " and " + o->name() +
            " cannot run together: both need the " + String(GW_RADIO_CHIP) + "'s receiver nearly all the time. Switch " + o->name() + " off first.";
      return 409;
    }
  }
  if (on && !m->enabled() && !m->fitsToStart(why, sizeof why)) {   // (1.3.0, RAM)
    err = why;
    return 409;
  }
  if (m->ownsSwitch()) {
    if (on == m->enabled()) return 0;
    JsonDocument d(jsonAlloc());
    d["enabled"] = on;
    if (!m->settingsSet(d.as<JsonObjectConst>(), err)) return 400;
    LOGI("modules", "%s switched %s by %s", m->id(), on ? "on" : "off", by ? by : "?");
    return 0;
  }
  bool want = wantEnabled(m);
  if (on == m->enabled() && on == want) return 0;
  saveEnabled(m, on);
  LOGI("modules", "%s switched %s by %s", m->id(), on ? "on" : "off", by ? by : "?");
  if (on == m->enabled()) {          // back to what runs: a pending reboot is not needed for it
    return 0;
  }
  ChangingMark mark(m);
  if (on) {
    if (m->start()) {
      m->setRunState(true, true);
      emitAll(m, "added");
      return 0;
    }
  } else {
    // the entities go first, while the module can still name them
    JsonDocument d(jsonAlloc());
    JsonArray ents = d.to<JsonArray>();
    m->describe(ents);
    if (m->stop()) {
      m->setRunState(false, m->started());
      for (JsonObject e : ents) {
        const char* id = e["id"] | "";
        if (*id) events::emitEntity(id, "removed");
      }
      return 0;
    }
  }
  LOGW("modules", "%s: rebooting to switch it %s", m->id(), on ? "on" : "off");
  g_rebootPending = true;
  defer(Deferred::Reboot, 1000);   // after the answer (PROTOCOL.md 11.5.2)
  *reboot = true;
  return 0;
}

bool rebootPending() { return g_rebootPending; }

void schemaOf(Module* m, JsonObject schema) {
  if (m->ownsSwitch()) { m->settingsSchema(schema); return; }   // its "enabled" is its own first field
  JsonDocument d(jsonAlloc());
  m->settingsSchema(d.to<JsonObject>());
  JsonArray f = schema["settings"].to<JsonArray>();
  JsonObject e = f.add<JsonObject>();
  e["key"] = "enabled";
  e["label"] = "Module on";
  e["type"] = "bool";
  e["help"] = "Off: the module does not run, takes no memory or radio time and has no entities.";
  for (JsonVariantConst v : d["settings"].as<JsonArrayConst>()) f.add(v);
  for (JsonPairConst kv : d.as<JsonObjectConst>())
    if (strcmp(kv.key().c_str(), "settings") != 0) schema[kv.key().c_str()] = kv.value();
}

void settingsOf(Module* m, JsonObject values) {
  if (!m->ownsSwitch()) values["enabled"] = wantEnabled(m);
  m->settingsGet(values);
}

int applySettings(Module* m, JsonObjectConst values, const char* by, bool* reboot, String& err) {
  *reboot = false;
  if (health::safeMode()) { err = "safe mode: the modules are not running; restart normally first"; return 409; }
  // (1.15.0, the fourth bug hunt) while the module is being switched (its start or stop may have let the lock go), no
  // setting is taken either: nothing saved that the answer then calls refused, nothing changed under a running start()
  if (changing(m)) {
    err = String(m->name()) + " is being switched right now: try again in a moment";
    return 409;
  }
  if (m->ownsSwitch()) return m->settingsSet(values, err) ? 0 : 400;
  JsonVariantConst en = values["enabled"];
  if (!en.isNull() && !en.is<bool>()) { err = "enabled: true or false"; return 400; }
  size_t rest = values.size() - (en.isNull() ? 0 : 1);
  if (rest) {
    JsonDocument d(jsonAlloc());
    JsonObject o = d.to<JsonObject>();
    for (JsonPairConst kv : values)
      if (strcmp(kv.key().c_str(), "enabled") != 0) o[kv.key().c_str()] = kv.value();
    if (!m->settingsSet(o, err)) return 400;
  }
  if (!en.isNull()) return setEnabled(m, en.as<bool>(), by, reboot, err);
  return 0;
}

void loopAll() {
  if (health::safeMode()) return;
  for (size_t i = 0; i < g_n; i++)
    if (g_mods[i]->started()) {
      console::loopStage(g_mods[i]->id());   // (web console) what the loop task is in: one pointer store
      g_mods[i]->loop();
    }
}

void factoryResetAll() {
  for (size_t i = 0; i < g_n; i++) g_mods[i]->factoryReset();
}

size_t count() { return g_n; }
Module* at(size_t i) { return i < g_n ? g_mods[i] : nullptr; }

Module* find(const char* id) {
  if (!id) return nullptr;
  for (size_t i = 0; i < g_n; i++)
    if (strcmp(g_mods[i]->id(), id) == 0) return g_mods[i];
  return nullptr;
}

Module* ownerOf(const char* entityId) {
  if (!entityId) return nullptr;
  const char* dot = strchr(entityId, '.');
  if (!dot || dot == entityId) return nullptr;
  size_t n = (size_t)(dot - entityId);
  for (size_t i = 0; i < g_n; i++) {
    const char* id = g_mods[i]->id();
    if (strlen(id) == n && strncmp(id, entityId, n) == 0) return g_mods[i]->enabled() ? g_mods[i] : nullptr;
  }
  return nullptr;
}

void describe(JsonObject out) {
  out["v"] = 1;
  JsonArray mods = out["modules"].to<JsonArray>();
  for (size_t i = 0; i < g_n; i++) {
    Module* m = g_mods[i];
    JsonObject o = mods.add<JsonObject>();
    o["id"] = m->id();
    o["name"] = m->name();
    o["version"] = m->version();
    o["enabled"] = m->enabled();                      // (1.1.0) PROTOCOL.md 11.5
    if (m->parent()) o["parent"] = m->parent();      // (1.5.0) a submodule
    if (m->description()) o["description"] = m->description();
    JsonArray ents = o["entities"].to<JsonArray>();
    if (m->enabled()) m->describe(ents);
    // (PROTOCOL.md 5.4) its items switched off on the gateway: only their ids (additive; none: no key)
    if (m->enabled()) {
      JsonArray off = o["off"].to<JsonArray>();
      m->describeOff(off);
      if (!off.size()) o.remove("off");
    }
  }
}

void stateAll(JsonObject entities) {
  for (size_t i = 0; i < g_n; i++)
    if (g_mods[i]->enabled()) g_mods[i]->state(entities);
}

bool stateOf(const char* entityId, JsonObject out) {
  Module* m = ownerOf(entityId);
  return m && m->stateOf(entityId, out);
}

const cli::SecretRule* secretRules(size_t* n) {
  *n = g_nRules;
  return g_rules;
}

}  // namespace registry
}  // namespace gw
