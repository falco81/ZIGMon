// ZIGMon ESP32 Gateway - remote configuration (1.0.3, PROTOCOL.md 10.3, 10.4.12-16): GET/POST
// /zigmon/v1/config, POST /zigmon/v1/system, POST /zigmon/v1/password, GET /zigmon/v1/log.
//
// Every value goes through the field's type check (core_cfgschema.h), then through the same
// validate-and-apply function the web UI and the CLI use: core_settings.h for Wi-Fi, network
// and time (network changes always by the safe apply), a module's settingsSet(). Secrets are
// write-only: GET never returns them, only whether one is set and its last two characters.
// Called with the gateway lock held (from api_zigmon.cpp).
#include "api.h"

#include "core_silent.h"
#include "core_auth.h"
#include "core_board_hw.h"
#include "core_eth.h"
#include "core_authlogic.h"
#include "core_cfgschema.h"
#include "core_config.h"
#include "core_crypto.h"
#include "core_ghupdate.h"
#include "core_health.h"
#include "core_json.h"
#include "core_log.h"
#include "core_net.h"
#include "core_nettest.h"
#include "core_registry.h"
#include "core_settings.h"
#include "core_sys.h"
#include "core_util.h"
#include "core_wifimulti.h"
#include "core_wifimode.h"
#include "gw_config.h"
#if GW_IS_LINUX
#  include "linux_platform.h"
#endif

namespace gw {
namespace api {

namespace {

static const size_t MAX_OPTS = 32;
struct Opts {
  const char* value[MAX_OPTS];
  const char* label[MAX_OPTS];
  size_t n = 0;
  void add(const char* v, const char* l) {
    if (n < MAX_OPTS && v) {
      value[n] = v;
      label[n] = l ? l : v;
      n++;
    }
  }
};

cfg::Value valueOf(JsonVariantConst v) {
  cfg::Value x;
  memset(&x, 0, sizeof x);
  if (v.isNull()) x.kind = cfg::Value::Null;
  else if (v.is<bool>()) { x.kind = cfg::Value::Bool; x.b = v.as<bool>(); }
  else if (v.is<long long>()) { x.kind = cfg::Value::Int; x.i = v.as<long long>(); }
  else if (v.is<double>()) { x.kind = cfg::Value::Float; x.f = v.as<double>(); }
  else if (v.is<const char*>()) { x.kind = cfg::Value::Str; x.s = v.as<const char*>(); x.n = strlen(x.s); }
  else if (v.is<JsonArrayConst>()) {
    x.kind = cfg::Value::Array;
    JsonArrayConst a = v.as<JsonArrayConst>();
    x.n = a.size();
    x.allStrings = true;
    for (JsonVariantConst e : a) {
      const char* s = e.as<const char*>();
      if (!e.is<const char*>() || !s) { x.allStrings = false; continue; }
      size_t l = strlen(s);
      if (l > x.longest) x.longest = l;
    }
  } else x.kind = cfg::Value::Other;
  return x;
}

// ---- the sections' fields and values ----------------------------------------------------------

// Writes one field of GET /config (PROTOCOL.md 10.4.12).
void putField(JsonArray arr, const cfg::Field& f, JsonVariantConst value, const Opts* opts, bool secretSet,
              const char* hint) {
  JsonObject o = arr.add<JsonObject>();
  o["key"] = f.key;
  o["label"] = f.label;
  o["type"] = cfg::typeName(f.type);
  if (f.type == cfg::Type::Select) {
    JsonArray oa = o["options"].to<JsonArray>();
    if (opts) {
      for (size_t i = 0; i < opts->n; i++) {
        JsonObject x = oa.add<JsonObject>();
        x["value"] = opts->value[i];
        x["label"] = opts->label[i];
      }
    } else if (f.options) {
      for (const cfg::Option* p = f.options; p->value; p++) {
        JsonObject x = oa.add<JsonObject>();
        x["value"] = p->value;
        x["label"] = p->label;
      }
    }
  }
  if (f.type == cfg::Type::Number && f.hasRange) {
    o["min"] = f.min;
    o["max"] = f.max;
  }
  if (f.unit && *f.unit) o["unit"] = f.unit;
  if (f.maxLen && (f.type == cfg::Type::Text || f.type == cfg::Type::Secret || f.type == cfg::Type::List))
    o["max_len"] = f.maxLen;
  if (f.type == cfg::Type::List && f.maxItems) o["max_items"] = f.maxItems;
  if (f.help && *f.help) o["help"] = f.help;
  if (f.type == cfg::Type::Secret) {
    o["secret_set"] = secretSet;
    o["secret_hint"] = hint ? hint : "";
  } else {
    o["value"] = value;
  }
}

// A core section's current values into vals (the shapes netGet()/timeGet() use), and the TX
// power choices, which depend on the radio.
void coreValues(const char* id, JsonDocument& tmp, JsonObjectConst* vals, Opts* tx) {
  NetConfig& n = config::net();
  if (strcmp(id, "wifi") == 0) {
    tmp["ssid"] = n.ssid;
    tmp["mode"] = wifimode::name(net::wifiMode());   // (1.3.0)
    *vals = tmp.as<JsonObjectConst>();
  } else if (strcmp(id, "net") == 0) {
    settings::netGet(tmp.to<JsonObject>());
    *vals = tmp["settings"].as<JsonObjectConst>();
    tx->add("auto", "Automatic");
    for (JsonVariantConst s : tmp["tx_steps"].as<JsonArrayConst>()) tx->add(s.as<const char*>(), nullptr);
  } else if (strcmp(id, "time") == 0) {
    settings::timeGet(tmp.to<JsonObject>());
    *vals = tmp["settings"].as<JsonObjectConst>();
  } else if (strcmp(id, "updates") == 0) {
    ghupdate::settingsGet(tmp.to<JsonObject>());   // (1.1.0)
    *vals = tmp.as<JsonObjectConst>();
  } else if (strcmp(id, "eth") == 0) {
    eth::settingsGet(tmp.to<JsonObject>());        // (Ethernet)
    *vals = tmp.as<JsonObjectConst>();
  } else if (strcmp(id, "board") == 0) {
    board::settingsGet(tmp.to<JsonObject>());      // (Ethernet)
    *vals = tmp.as<JsonObjectConst>();
  } else {
    tmp["name"] = n.name;
    tmp["hostname"] = n.hostname;
    tmp["log_level"] = log::levelName(log::level());
    {   // (1.6.4) silent mode: the mode, its window, what stays lit
      JsonDocument sd(jsonAlloc());
      silent::toJson(sd.to<JsonObject>());
      tmp["silent_mode"] = sd["mode"];
      tmp["silent_from"] = sd["from"];
      tmp["silent_to"] = sd["to"];
      for (const char* k : {"keep_status", "keep_link", "keep_rj45", "keep_brief"}) tmp[String("silent_") + k] = sd[k];
    }
    *vals = tmp.as<JsonObjectConst>();
  }
}

void coreSectionOut(JsonArray secs, const cfg::Section& s) {
  JsonDocument tmp(jsonAlloc());
  JsonObjectConst vals;
  Opts tx;
  coreValues(s.id, tmp, &vals, &tx);
  JsonObject o = secs.add<JsonObject>();
  o["id"] = s.id;
  o["title"] = s.title;
  JsonArray fa = o["fields"].to<JsonArray>();
  for (size_t i = 0; i < s.count; i++) {
    const cfg::Field& f = s.fields[i];
    bool isTx = strcmp(f.key, "tx_power") == 0;
    if (f.type == cfg::Type::Secret) {
      const char* pass = config::net().pass;   // the only core secret: the Wi-Fi password
      char hint[5];
      cfg::secretHint(pass, hint);
      putField(fa, f, JsonVariantConst(), nullptr, pass[0] != 0, hint);
    } else {
      putField(fa, f, vals[f.key], isTx ? &tx : nullptr, false, nullptr);
    }
  }
}

// (1.1.0) A module field of type "objects" (PROTOCOL.md 11.5): passed through as the module wrote it;
// its items are checked by the module's settingsSet().
bool isObjects(JsonVariantConst fs) {
  const char* t = fs["type"].as<const char*>();
  return t && strcmp(t, "objects") == 0 && fs["key"].is<const char*>() &&
         !(fs["config"].is<bool>() && !fs["config"].as<bool>());
}

// A module schema FIELD as a cfg::Field (its strings stay in the schema document). False for a
// field remote configuration leaves out ("config": false, or a type it does not know).
bool moduleField(JsonObjectConst fs, cfg::Field* f, Opts* opts) {
  memset(f, 0, sizeof *f);
  opts->n = 0;
  if (fs["config"].is<bool>() && !fs["config"].as<bool>()) return false;
  if (!cfg::fromModuleType(fs["type"].as<const char*>(), &f->type)) return false;
  f->key = fs["key"].as<const char*>();
  if (!f->key) return false;
  f->label = fs["label"] | f->key;
  f->help = fs["help"].as<const char*>();
  f->unit = fs["unit"].as<const char*>();
  if (f->type == cfg::Type::Number) {
    f->hasRange = fs["min"].is<int>() && fs["max"].is<int>();
    f->min = fs["min"] | 0;
    f->max = fs["max"] | 0;
  } else if (fs["max"].is<int>()) {
    f->maxLen = (uint16_t)(fs["max"] | 0);
  }
  // (1.1.0) a list's item count (the ir module's AC units and buttons, rf433's codes)
  if (f->type == cfg::Type::List && fs["max_items"].is<int>()) f->maxItems = (uint8_t)(fs["max_items"] | 0);
  for (JsonVariantConst o : fs["options"].as<JsonArrayConst>()) {
    if (o.is<const char*>()) opts->add(o.as<const char*>(), nullptr);
    else opts->add(o["value"].as<const char*>(), o["label"].as<const char*>());
  }
  return true;
}

// (1.3) Sections of the core described like a module's (a schema and values): the fallback Wi-Fi
// networks and restarts and recovery (PROTOCOL.md 16.6, 16.7; not the module `health`).
struct XSection {
  const char* id;
  const char* title;
  void (*schema)(JsonObject);
  void (*get)(JsonObject);
  int (*set)(JsonObjectConst, const char*, String&);
};
const XSection kXSections[] = {
    {"wifinets", "More Wi-Fi networks", wifimulti::schema, wifimulti::get, wifimulti::set},
    {"recovery", "Restarts and recovery", health::schema, health::get, health::set},
};
const XSection* xsection(const char* id) {
  for (const XSection& x : kXSections)
    if (id && strcmp(id, x.id) == 0) return &x;
  return nullptr;
}

void schemaSectionOut(JsonArray secs, const char* id, const char* title, JsonDocument& sd, JsonDocument& vd);

void moduleSectionOut(JsonArray secs, Module* m) {
  JsonDocument sd(jsonAlloc()), vd(jsonAlloc());
  registry::schemaOf(m, sd.to<JsonObject>());     // (1.1.0) "enabled" first (PROTOCOL.md 11.1)
  registry::settingsOf(m, vd.to<JsonObject>());
  schemaSectionOut(secs, m->id(), m->name(), sd, vd);
}

void xSectionOut(JsonArray secs, const XSection& x) {
  JsonDocument sd(jsonAlloc()), vd(jsonAlloc());
  x.schema(sd.to<JsonObject>());
  x.get(vd.to<JsonObject>());
  schemaSectionOut(secs, x.id, x.title, sd, vd);
}

void schemaSectionOut(JsonArray secs, const char* id, const char* title, JsonDocument& sd, JsonDocument& vd) {
  JsonArrayConst fields = sd["settings"].as<JsonArrayConst>();
  if (fields.isNull() || !fields.size()) return;
  JsonObject o = secs.add<JsonObject>();
  o["id"] = id;
  o["title"] = title;
  JsonArray fa = o["fields"].to<JsonArray>();
  for (JsonVariantConst fv : fields) {
    cfg::Field f;
    Opts opts;
    if (isObjects(fv)) {
      // (1.1.0, PROTOCOL.md 11.5) a collection: the schema's own description, and its value
      JsonObject o2 = fa.add<JsonObject>();
      for (JsonPairConst kv : fv.as<JsonObjectConst>())
        if (strcmp(kv.key().c_str(), "web") != 0 && strcmp(kv.key().c_str(), "config") != 0) o2[kv.key().c_str()] = kv.value();
      o2["value"] = vd[fv["key"].as<const char*>()];
      continue;
    }
    if (!moduleField(fv.as<JsonObjectConst>(), &f, &opts)) continue;
    if (f.type == cfg::Type::Secret) {
      bool set;
      char hint[5];
      cfg::hintFromMask(vd[f.key].as<const char*>(), &set, hint);
      putField(fa, f, JsonVariantConst(), nullptr, set, hint);
    } else {
      putField(fa, f, vd[f.key], f.type == cfg::Type::Select ? &opts : nullptr, false, nullptr);
    }
  }
}

void sectionError(https::Response& r, int status, const char* key, const char* why) {
  JsonDocument d(jsonAlloc());
  d["ok"] = false;
  d["error"] = String(key) + ": " + why;
  d["errors"][key] = why;
  r.status = status;
  serializeJson(d, r.body);
}

// Applies a system section change (name, hostname, log level). 0 or the status, with err.
int systemSet(JsonObjectConst vals, String& err) {
  const char* name = vals["name"].as<const char*>();
  if (name && !isCleanText(name, 40)) { err = "name: up to 40 printable characters"; return 400; }
  log::Level lvl = log::level();
  const char* lv = vals["log_level"].as<const char*>();
  if (lv && !log::parseLevel(lv, &lvl)) { err = "level: error, warn, info or debug"; return 400; }
  // (1.6.4) silent mode: "silent_<key>" here, its own keys in silent::setJson (1.6.3's "silent" too)
  JsonDocument sd(jsonAlloc());
  if (!vals["silent"].isNull()) sd["silent"] = vals["silent"];
  for (const char* k : {"mode", "from", "to", "keep_status", "keep_link", "keep_rj45", "keep_brief"}) {
    JsonVariantConst x = vals[String("silent_") + k];
    if (!x.isNull()) sd[k] = x;
  }
  const char* host = vals["hostname"].as<const char*>();
  if (host && strcmp(host, config::net().hostname) != 0) {
    JsonDocument h(jsonAlloc());
    h["hostname"] = host;
    int st = settings::netSet(h.as<JsonObjectConst>(), "ZIGMon", err);
    if (st) return st;
  }
  if (name && *name && strcmp(name, config::net().name) != 0) {
    // (as System > Names) not while a network change is tried: saveNet() would save the settings being tried
    if (net::pending()) { err = String("a network change is being tried: wait ") + net::pendingLeft() + " s"; return 409; }
    copyStr(config::net().name, sizeof config::net().name, name);
    config::saveNet();
  }
  if (lv) {
    log::setLevel(lvl);
    config::setLogLevel(lvl);
  }
  if (sd.size()) {   // (1.6.3) at once
    String e2;
    if (silent::setJson(sd.as<JsonObjectConst>(), "ZIGMon", e2)) { err = String("silent_") + e2; return 400; }
  }
  return 0;
}

}  // namespace

void configGet(https::Response& r) {
  JsonDocument d(jsonAlloc());
  JsonArray secs = d["sections"].to<JsonArray>();
  size_t n;
  const cfg::Section* cs = cfg::coreSections(&n);
  for (size_t i = 0; i < n; i++) coreSectionOut(secs, cs[i]);
  for (const XSection& x : kXSections) xSectionOut(secs, x);   // (1.3)
  for (size_t i = 0; i < registry::count(); i++) moduleSectionOut(secs, registry::at(i));
  serializeJson(d, r.body);
}

void configSet(JsonObjectConst in, https::Response& r) {
  bool okId;
  const char* sid = jstr(in, "section", 15, &okId);
  JsonObjectConst vals = in["values"].as<JsonObjectConst>();
  const cfg::Section* cs = cfg::coreSection(sid);
  const XSection* xs = cs ? nullptr : xsection(sid);   // (1.3)
  Module* m = cs || xs ? nullptr : registry::find(sid);
  if (!cs && !m && !xs) { sectionError(r, 400, "section", "unknown section"); return; }
  if (vals.isNull() || !vals.size()) { sectionError(r, 400, "values", "an object of settings"); return; }

  // 1. Every field's type and range, each error by its key.
  JsonDocument sd(jsonAlloc());
  JsonArrayConst mfields;
  Opts tx;
  if (m || xs) {
    if (m) registry::schemaOf(m, sd.to<JsonObject>());
    else xs->schema(sd.to<JsonObject>());
    mfields = sd["settings"].as<JsonArrayConst>();
  } else if (strcmp(cs->id, "net") == 0) {
    JsonDocument tmp(jsonAlloc());
    JsonObjectConst cur;
    coreValues("net", tmp, &cur, &tx);
    // tx's labels/values point into tmp, which goes away: keep copies of the few steps
    static char steps[MAX_OPTS][8];
    for (size_t i = 0; i < tx.n; i++) {
      copyStr(steps[i], sizeof steps[i], tx.value[i]);
      tx.value[i] = tx.label[i] = steps[i];
    }
  }
  JsonDocument errs(jsonAlloc());
  JsonObject eo = errs.to<JsonObject>();
  const char* keys[24];
  size_t nk = 0;
  for (JsonPairConst kv : vals) {
    const char* key = kv.key().c_str();
    if (nk < 24) keys[nk++] = key;
    cfg::Field f;
    Opts opts;
    bool found = false, objects = false;
    if (cs) {
      const cfg::Field* cf = cfg::findField(*cs, key);
      if (cf) { f = *cf; found = true; }
    } else {
      for (JsonVariantConst fv : mfields) {
        JsonObjectConst fo = fv.as<JsonObjectConst>();
        const char* k = fo["key"].as<const char*>();
        if (k && strcmp(k, key) == 0 && isObjects(fv)) {
          objects = true;
          int mx = fo["max_items"] | 0;
          if (!kv.value().is<JsonArrayConst>()) eo[key] = "a list of objects";
          else if (mx && (int)kv.value().as<JsonArrayConst>().size() > mx) eo[key] = String("at most ") + mx;
          else
            for (JsonVariantConst it : kv.value().as<JsonArrayConst>())
              if (!it.is<JsonObjectConst>()) { eo[key] = "a list of objects"; break; }
          break;
        }
        if (k && strcmp(k, key) == 0 && moduleField(fo, &f, &opts)) { found = true; break; }
      }
    }
    if (!found && objects) continue;
    if (!found) { eo[key] = "unknown setting"; continue; }
    char why[72];
    const Opts* o = strcmp(key, "tx_power") == 0 && cs ? &tx : ((m || xs) && f.type == cfg::Type::Select ? &opts : nullptr);
    if (!cfg::check(f, valueOf(kv.value()), o ? o->value : nullptr, o ? o->n : 0, why, sizeof why)) eo[key] = why;
  }
  if (eo.size()) {
    JsonDocument d(jsonAlloc());
    d["ok"] = false;
    d["error"] = "invalid settings";
    d["errors"] = eo;
    r.status = 400;
    serializeJson(d, r.body);
    return;
  }

  // 2. The section's own validate-and-apply.
  String err;
  int st = 0;
  bool reboot = false;
  if (m) {
    st = registry::applySettings(m, vals, "ZIGMon", &reboot, err);   // (1.1.0) the switch, then the rest
  } else if (xs) {
    st = xs->set(vals, "ZIGMon", err);                               // (1.3)
  } else if (strcmp(cs->id, "wifi") == 0) {
    // (1.3.0) the mode on its own (its safety rules), else the network to join
    if (!vals["mode"].isNull()) st = settings::wifiModeSet(vals["mode"].as<const char*>(), "ZIGMon", err);
    if (!st && (!vals["ssid"].isNull() || !vals["password"].isNull())) {
      JsonDocument w(jsonAlloc());
      w["ssid"] = vals["ssid"].isNull() ? (const char*)config::net().ssid : vals["ssid"].as<const char*>();
      w["password"] = vals["password"] | "";
      st = settings::wifiSet(w.as<JsonObjectConst>(), "ZIGMon", err);
    }
    if (st == 409) st = 400;   // a refused mode is about the field: errors.mode
  } else if (strcmp(cs->id, "net") == 0) {
    st = settings::netSet(vals, "ZIGMon", err);
  } else if (strcmp(cs->id, "time") == 0) {
    st = settings::timeSet(vals, "ZIGMon", err);
  } else if (strcmp(cs->id, "updates") == 0) {
    st = ghupdate::settingsSet(vals, "ZIGMon", err);   // (1.1.0)
  } else if (strcmp(cs->id, "eth") == 0) {
    st = eth::settingsSet(vals, "ZIGMon", err);        // (Ethernet) by the safe apply
  } else if (strcmp(cs->id, "board") == 0) {
    st = board::settingsSet(vals, "ZIGMon", err);      // (Ethernet) pins from the next start
  } else {
    st = systemSet(vals, err);
  }
  if (st == 400) {
    const char* key = cfg::errorKey(sid, err.c_str(), keys, nk);
    const char* why = err.c_str();
    // (1.1.0) "ac_units: item 2: ..." -> errors.ac_units = "item 2: ..." (PROTOCOL.md 11.5)
    size_t kl = key ? strlen(key) : 0;
    if (key && strncmp(why, key, kl) == 0 && why[kl] == ':' && why[kl + 1] == ' ' && strncmp(why + kl + 2, "item ", 5) == 0)
      why += kl + 2;
    sectionError(r, 400, key ? key : (nk ? keys[0] : "values"), why);
    return;
  }
  if (st) { https::error(r, st, err.c_str()); return; }
  LOGI("cfg", "%s settings changed by ZIGMon", sid);

  // 3. What is set now, for each key sent (a secret: true).
  JsonDocument d(jsonAlloc());
  d["ok"] = true;
  JsonObject ap = d["applied"].to<JsonObject>();
  JsonDocument now(jsonAlloc());
  JsonObjectConst cur;
  if (m || xs) {
    if (m) registry::settingsOf(m, now.to<JsonObject>());
    else xs->get(now.to<JsonObject>());
    cur = now.as<JsonObjectConst>();
  } else {
    Opts unused;
    coreValues(cs->id, now, &cur, &unused);
  }
  for (size_t i = 0; i < nk; i++) {
    bool secret = false;
    if (cs) {
      const cfg::Field* cf = cfg::findField(*cs, keys[i]);
      secret = cf && cf->type == cfg::Type::Secret;
    } else {
      for (JsonVariantConst fv : mfields) {
        const char* k = fv["key"].as<const char*>();
        const char* t = fv["type"].as<const char*>();
        if (k && t && strcmp(k, keys[i]) == 0) secret = strcmp(t, "secret") == 0 || strcmp(t, "password") == 0;
      }
    }
    if (secret) ap[keys[i]] = true;
    else ap[keys[i]] = cur[keys[i]];
  }
  if (net::pending()) d["pending"]["revert_in"] = net::pendingLeft();
  else d["pending"] = nullptr;
  if (reboot) d["reboot"] = true;   // (1.1.0) the module switch is applied by a restart (PROTOCOL.md 11.5.2)
  serializeJson(d, r.body);
}

void systemAction(JsonObjectConst in, https::Response& r) {
  const char* act = jstr(in, "action", 16);
  if (strcmp(act, "reboot") == 0) {
    LOGW("sys", "reboot asked by ZIGMon");
#if GW_IS_LINUX
    gwLinuxNextRestart(LinuxRestart::Reboot);   // (Pi) the whole Raspberry Pi
#endif
    defer(Deferred::Reboot, 1000);
  } else if (strcmp(act, "ntp_sync") == 0) {
    if (!net::connected()) { https::error(r, 409, "not on the network (no Wi-Fi or Ethernet address)"); return; }
    net::applyTime();   // restarts SNTP, which asks the servers at once
    LOGI("time", "NTP sync asked by ZIGMon");
  } else if (strcmp(act, "factory_reset") == 0) {
    if (strcmp(jstr(in, "confirm", 16), gatewayId()) != 0) {
      https::error(r, 400, (String("confirm: the gateway id (") + gatewayId() + ")").c_str());
      return;
    }
    LOGW("sys", "factory reset asked by ZIGMon");
    defer(Deferred::FactoryReset, 1000);
  } else {
    https::error(r, 400, "action: reboot, ntp_sync or factory_reset");
    return;
  }
  JsonDocument d(jsonAlloc());
  d["ok"] = true;
  d["action"] = act;
  serializeJson(d, r.body);
}

void passwordSet(JsonObjectConst in, https::Response& r) {
  bool gen = in["generate"].is<bool>() && in["generate"].as<bool>();
  char pw[GW_PASSWORD_MAX + 1];
  if (gen) {
    generatePassword(pw, crypto::randomBelow);
  } else {
    bool ok;
    const char* p = jstr(in, "password", GW_PASSWORD_MAX, &ok);
    if (!ok || !in["password"].is<const char*>()) {
      https::error(r, 400, "password: 8 to 64 characters, or \"generate\": true");
      return;
    }
    copyStr(pw, sizeof pw, p);
  }
  String err;
  if (!auth::setPassword(pw, err)) {   // PBKDF2; every web session ended, the lockout cleared
    secureZero(pw, sizeof pw);
    https::error(r, 400, err.c_str());
    return;
  }
  LOGW("auth", "admin password %s by ZIGMon; all web sessions logged out", gen ? "generated" : "set");
  if (gen) {
    // Hand-built, so the password is in no JSON document afterwards.
    r.body = String("{\"ok\":true,\"password\":\"") + pw + "\"}";
  } else {
    r.body = "{\"ok\":true}";
  }
  secureZero(pw, sizeof pw);
}

// (1.0.3) POST /zigmon/v1/nettest {"kind","target","port"}: a network test on the gateway's
// network worker, exactly as the web UI's Network page runs it; GET reads the (last) result.
void nettestRun(bool post, JsonObjectConst in, https::Response& r) {
  if (post) {
    const char* kind = jstr(in, "kind", 8);
    const char* target = jstr(in, "target", 200);
    char port[8] = "";
    JsonVariantConst pv = in["port"];
    if (pv.is<int>()) snprintf(port, sizeof port, "%d", pv.as<int>());
    else if (pv.is<const char*>()) copyStr(port, sizeof port, pv.as<const char*>());
    bool https = strcmp(kind, "https") == 0;
    String err;
    if (!nettest::start(kind, https ? "" : target, port, https ? target : "", "ZIGMon", err)) {
      https::error(r, 409, err.c_str());
      return;
    }
    r.status = 202;
  }
  JsonDocument d(jsonAlloc());
  nettest::get(d.to<JsonObject>());   // its "ok" is the test's outcome
  serializeJson(d, r.body);
}

namespace {
struct LogLines {
  JsonArray arr;
};
void addLogLine(const char* line, void* ctx) { ((LogLines*)ctx)->arr.add(line); }
}  // namespace

void logGet(httpd_req_t* req, https::Response& r) {
  uint32_t n = 200;
  char q[48], v[12];
  if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK && httpd_query_key_value(q, "lines", v, sizeof v) == ESP_OK) {
    if (!parseU32(v, &n) || n < 1) n = 200;
  }
  if (n > GW_LOG_API_MAX) n = GW_LOG_API_MAX;
  JsonDocument d(jsonAlloc());
  d["ok"] = true;
  LogLines ll{d["lines"].to<JsonArray>()};
  log::tail(addLogLine, &ll, n);
  serializeJson(d, r.body);
}

}  // namespace api
}  // namespace gw
