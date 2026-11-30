// ZIGMon ESP32 Gateway - fallback rules from ZIGMon (PROTOCOL.md 20); see core_fallback.h.
#include "core_fallback.h"

#include <Preferences.h>
#include <math.h>
#include <WiFiClient.h>

#include "core_config.h"
#include "core_json.h"
#include "core_localevents.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_registry.h"
#include "core_signal.h"
#include "core_sys.h"
#include "core_util.h"
#include "core_worker.h"
#include "fallback_logic.h"

namespace gw {
namespace fallback {

namespace {

const char* const TAG = "fallback";
const char* const NVS = "zgw_fb";   // not "m_*" nor "zgw": never in a configuration backup (backup_logic.cpp)
const char* const KEY = "set";

// A copy of a press heard (the local events' subscriber runs on the publisher's task with the lock held).
struct Heard {
  uint32_t seq;
  char entity[ENT_LEN];
  char word[WORD_LEN];
};
const size_t INBOX = 8;

struct State {
  Rule* rules = nullptr;       // PSRAM, only while there is a set
  size_t n = 0;
  char hash[HASH_LEN] = {0};
  uint16_t graceS = GRACE_DEFAULT_S;
  uint32_t receivedAt = 0;     // Unix s (0: since the boot, or the clock unset)
  bool stored = false;         // in NVS (false: RAM only - NVS was full)
  Engine* engine = nullptr;    // PSRAM, with the rules
  FiredLog* log = nullptr;     // PSRAM, made on the first firing
  uint32_t outages = 0, handovers = 0;
  uint32_t lastCheckMs = 0, lastTickMs = 0;
  volatile bool active = false;   // read by the subscriber: nothing is copied while ZIGMon is online
  Heard inbox[INBOX] = {};
  uint32_t inSeq = 0, inCursor = 0;
  char lastMsg[64] = {0};
};

State& st() {
  static State* p = bigNew<State>();
  return *p;
}

void heard(const localevents::Event& e, void*) {
  State& s = st();
  if (!s.active || e.kind != localevents::K_PRESS || !e.entity || !e.word) return;
  s.inSeq++;
  Heard& h = s.inbox[(s.inSeq - 1) % INBOX];
  h.seq = s.inSeq;
  copyStr(h.entity, sizeof h.entity, e.entity);
  copyStr(h.word, sizeof h.word, e.word);
}

void freeSet(State& s) {
  bigFree(s.rules);
  if (s.engine) {
    s.engine->~Engine();
    bigFree(s.engine);
  }
  s.rules = nullptr;
  s.engine = nullptr;
  s.n = 0;
}

// ---- reading another entity --------------------------------------------------------------------------------------
bool readingOf(const char* eid, const char* attr, float* out) {
  JsonDocument d(jsonAlloc());
  if (!registry::stateOf(eid, d.to<JsonObject>())) return false;
  if (d["available"].is<bool>() && !d["available"].as<bool>()) return false;
  JsonVariantConst v = d["value"];
  if (attr && *attr) v = d["attrs"][attr];
  if (v.is<bool>()) { *out = v.as<bool>() ? 1.0f : 0.0f; return true; }
  if (v.is<const char*>()) return numericText(v.as<const char*>(), out);
  if (v.is<double>() || v.is<long>()) {
    float f = v.as<float>();
    if (!isfinite(f)) return false;
    *out = f;
    return true;
  }
  return false;
}

// ---- acting ---------------------------------------------------------------------------------------------------------
struct ShellyJob {
  uint32_t seq;
  char host[HOST_LEN];
  char req[200];
};

void shellyDone(uint32_t seq, bool ok, const char* msg) {
  Guard g;
  State& s = st();
  Fired* f = s.log ? s.log->find(seq) : nullptr;
  if (f) {
    f->ok = ok;
    copyStr(f->msg, sizeof f->msg, msg);
  }
}

// On the network worker: one plain-HTTP GET to the plug on the LAN, short timeouts, the status line read.
void shellyRun(void* arg) {
  ShellyJob* j = (ShellyJob*)arg;
  char name[HOST_LEN], msg[48];
  uint16_t port = 80;
  bool ok = false;
  if (!splitHost(j->host, name, sizeof name, &port)) {
    snprintf(msg, sizeof msg, "bad address");
  } else {
    WiFiClient c;
    if (!c.connect(name, port, 3000)) {
      snprintf(msg, sizeof msg, "no answer from %.30s", name);
    } else {
      c.write((const uint8_t*)j->req, strlen(j->req));
      char buf[64];
      size_t got = 0;
      uint32_t t0 = millis();
      while (millis() - t0 < 3000 && got + 1 < sizeof buf) {
        int a = c.available();
        if (a > 0) {
          int r = c.read((uint8_t*)buf + got, sizeof buf - 1 - got);
          if (r > 0) got += (size_t)r;
        } else if (!c.connected()) {
          break;
        } else {
          delay(10);
        }
      }
      buf[got] = 0;
      int status = 0;
      ok = shellyAnswerOk(buf, got, &status);
      if (ok) snprintf(msg, sizeof msg, "done");
      else if (status == 401) snprintf(msg, sizeof msg, "the plug wants a password");
      else if (status) snprintf(msg, sizeof msg, "the plug said HTTP %d", status);
      else snprintf(msg, sizeof msg, "no HTTP answer");
    }
    c.stop();
  }
  if (ok) LOGI(TAG, "plug %s: %s", j->host, msg);
  else LOGW(TAG, "plug %s: %s", j->host, msg);
  shellyDone(j->seq, ok, msg);
  delete j;
}

// With the lock held.
void act(State& s, size_t i, uint32_t nowMs, const char* why) {
  const Rule& r = s.rules[i];
  s.engine->acted(i, nowMs);
  if (!s.log) s.log = bigNew<FiredLog>();
  Fired* f = s.log ? s.log->add(r, clockSet() ? nowUnix() : 0) : nullptr;
  char m[48];
  bool ok = false;
  if (r.tkind == TK_SHELLY) {
    ShellyJob* j = new (std::nothrow) ShellyJob();
    if (j && shellyRequest(r, r.verb, j->req, sizeof j->req)) {
      j->seq = f ? f->seq : 0;
      copyStr(j->host, sizeof j->host, r.host);
      if (worker::submit(shellyRun, j)) {
        ok = true;
        snprintf(m, sizeof m, "sent");
      } else {
        delete j;
        snprintf(m, sizeof m, "the network worker is busy");
      }
    } else {
      delete j;
      snprintf(m, sizeof m, "no memory");
    }
  } else {
    Module* mod = registry::ownerOf(r.target);
    if (!mod) {
      snprintf(m, sizeof m, "%.30s: not here", r.target);
    } else {
      const char* verb = verbName(r.verb);
      CommandResult cr = mod->command(r.target, verb, JsonObjectConst());
      if (r.verb == DO_TOGGLE && cr.status == 400) {   // an entity without "toggle": the other way round
        float v = 0;
        verb = readingOf(r.target, "", &v) && v >= 0.5f ? "off" : "on";
        cr = mod->command(r.target, verb, JsonObjectConst());
      }
      ok = cr.status == 202 || cr.status == 200;
      if (ok) snprintf(m, sizeof m, "%s %.36s", verb, r.target);
      else snprintf(m, sizeof m, "%.40s", cr.error.c_str());
    }
  }
  if (f) {
    f->ok = ok;
    copyStr(f->msg, sizeof f->msg, m);
  }
  LOGI(TAG, "%s (%s): %s %s - %s", r.id, why, verbName(r.verb), r.tkind == TK_SHELLY ? r.host : r.target, m);
}

void tick(State& s, uint32_t now) {
  // presses at once
  while (s.inCursor < s.inSeq) {
    uint32_t want = s.inCursor + 1;
    if (s.inSeq - s.inCursor > INBOX) want = s.inSeq - (uint32_t)INBOX + 1;
    s.inCursor = want;
    const Heard& h = s.inbox[(want - 1) % INBOX];
    if (h.seq != want) continue;
    for (size_t i = 0; i < s.n; i++)
      if (s.engine->press(s.rules[i], i, h.entity, h.word, now)) act(s, i, now, h.word);
  }
  // readings once a second, waiting actions on the same beat
  if (now - s.lastTickMs < 1000) return;
  s.lastTickMs = now;
  for (size_t i = 0; i < s.n; i++) {
    const Rule& r = s.rules[i];
    if (r.trig == TR_COND) {
      float v = 0;
      bool have = readingOf(r.source, r.attr, &v);
      if (s.engine->reading(r, i, have, v, now)) act(s, i, now, "reading");
    }
    if (s.engine->due(r, i, now)) act(s, i, now, "after its wait");
  }
}

// ---- NVS ------------------------------------------------------------------------------------------------------------
bool save(const Rule* list, size_t n, const char* hash, uint16_t graceS) {
  Preferences p;
  if (!p.begin(NVS, false)) return false;
  bool ok;
  if (!n) {
    ok = !p.isKey(KEY) || p.remove(KEY);
  } else {
    uint8_t* buf = (uint8_t*)bigAlloc(encodedMax());
    size_t len = buf ? encodeSet(list, n, hash, graceS, buf, encodedMax()) : 0;
    ok = len && p.putBytes(KEY, buf, len) == len;
    bigFree(buf);
  }
  p.end();
  return ok;
}

void load(State& s) {
  Preferences p;
  if (!p.begin(NVS, true)) return;
  size_t len = p.getBytesLength(KEY);
  if (len && len <= encodedMax()) {
    uint8_t* buf = (uint8_t*)bigAlloc(len);
    Rule* list = (Rule*)bigAlloc(sizeof(Rule) * MAX_RULES);
    size_t n = 0;
    char hash[HASH_LEN];
    uint16_t grace = GRACE_DEFAULT_S;
    if (buf && list && p.getBytes(KEY, buf, len) == len && decodeSet(buf, len, list, MAX_RULES, &n, hash, &grace) && n) {
      s.rules = list;
      list = nullptr;
      s.n = n;
      copyStr(s.hash, sizeof s.hash, hash);
      s.graceS = grace;
      s.stored = true;
      s.engine = bigNew<Engine>();
    }
    bigFree(list);
    bigFree(buf);
  }
  p.end();
  if (s.n && !s.engine) freeSet(s);
}

void ruleOut(const Rule& r, JsonObject o) {
  o["id"] = r.id;
  o["name"] = r.name;
  o["on"] = r.trig == TR_COND ? "cond" : "press";
  o["src"] = r.source;
  if (r.trig == TR_PRESS) {
    o["press"] = r.word;
  } else {
    o["attr"] = r.attr;
    o["op"] = opName(r.op);
    o["value"] = r.value;
  }
  o["do"] = verbName(r.verb);
  if (r.tkind == TK_SHELLY) {
    JsonObject t = o["target"].to<JsonObject>();
    t["shelly"] = r.host;
    t["ch"] = r.ch;
    t["gen"] = r.gen;
  } else {
    o["target"]["entity"] = r.target;
  }
  if (r.waitS) o["wait_s"] = r.waitS;
  if (r.cooldownS) o["cooldown_s"] = r.cooldownS;
}

bool ruleIn(JsonObjectConst v, Rule* r, String& err) {
  defaults(r);
  const char* s;
  copyStr(r->id, sizeof r->id, v["id"] | "");
  copyStr(r->name, sizeof r->name, v["name"] | "");
  s = v["on"] | "";
  if (!strcmp(s, "press")) r->trig = TR_PRESS;
  else if (!strcmp(s, "cond")) r->trig = TR_COND;
  else { err = "on: press or cond"; return false; }
  if (strlen(v["src"] | "") >= ENT_LEN) { err = "src: too long"; return false; }
  copyStr(r->source, sizeof r->source, v["src"] | "");
  if (r->trig == TR_PRESS) {
    if (strlen(v["press"] | "") >= WORD_LEN) { err = "press: too long"; return false; }
    copyStr(r->word, sizeof r->word, v["press"] | "");
  } else {
    if (strlen(v["attr"] | "") >= ATTR_LEN) { err = "attr: too long"; return false; }
    copyStr(r->attr, sizeof r->attr, v["attr"] | "");
    int op = parseOp(v["op"] | "");
    if (op < 0) { err = "op: >=, <=, >, <, == or !="; return false; }
    r->op = (uint8_t)op;
    if (!(v["value"].is<double>() || v["value"].is<long>()) || v["value"].is<bool>()) { err = "value: a number"; return false; }
    r->value = v["value"].as<float>();
  }
  int verb = parseVerb(v["do"] | "");
  if (verb < 0) { err = "do: on, off or toggle"; return false; }
  r->verb = (uint8_t)verb;
  JsonObjectConst t = v["target"].as<JsonObjectConst>();
  if (t.isNull()) { err = "target: an object"; return false; }
  if (t["shelly"].is<const char*>()) {
    r->tkind = TK_SHELLY;
    if (strlen(t["shelly"] | "") >= HOST_LEN) { err = "target: the address is too long"; return false; }
    copyStr(r->host, sizeof r->host, t["shelly"] | "");
    long ch = t["ch"] | 0L, gen = t["gen"] | 2L;
    if (ch < 0 || ch > 7 || (gen != 1 && gen != 2)) { err = "target: ch 0-7, gen 1 or 2"; return false; }
    r->ch = (uint8_t)ch;
    r->gen = (uint8_t)gen;
  } else {
    r->tkind = TK_ENTITY;
    if (strlen(t["entity"] | "") >= ENT_LEN) { err = "target: too long"; return false; }
    copyStr(r->target, sizeof r->target, t["entity"] | "");
  }
  long w = v["wait_s"] | 0L, c = v["cooldown_s"] | 0L;
  if (w < 0 || c < 0) { err = "wait_s, cooldown_s: 0 or more"; return false; }
  r->waitS = (uint32_t)w;
  r->cooldownS = (uint32_t)c;
  const char* why = check(*r);
  if (why) { err = why; return false; }
  return true;
}

}  // namespace

void begin() {
  State& s = st();
  load(s);
  localevents::subscribe(heard, nullptr);
  if (s.n) LOGI(TAG, "%u rule(s) from ZIGMon: run while ZIGMon is offline for %u s", (unsigned)s.n, (unsigned)s.graceS);
}

void loop() {
  State& s = st();
  if (!s.n) return;                                    // no set: nothing at all
  uint32_t now = (uint32_t)millis();
  if (!s.active && now - s.lastCheckMs < 500) return;   // online: one look twice a second
  s.lastCheckMs = now;
  Guard g;
  if (!s.n || !s.engine) return;
  bool off = offline(config::paired(), signal::zigmonAgoS(), (uint32_t)(millis() / 1000), s.graceS);
  if (off != s.active) {
    if (s.engine->setActive(off)) {
      s.handovers++;
      LOGI(TAG, "ZIGMon is back: the fallback rules stopped (ZIGMon is in charge again)");
      copyStr(s.lastMsg, sizeof s.lastMsg, "stopped: ZIGMon is back");
    } else {
      s.outages++;
      LOGW(TAG, "ZIGMon offline for %u s: %u fallback rule(s) running", (unsigned)s.graceS, (unsigned)s.n);
      copyStr(s.lastMsg, sizeof s.lastMsg, "running: ZIGMon is offline");
    }
    s.inCursor = s.inSeq;      // only what happens from now on
    s.active = off;
  }
  if (s.active) tick(s, now);
}

void push(const uint8_t* body, size_t len, https::Response& r) {
  if (!body || !len) { https::error(r, 400, "empty body"); return; }
  JsonDocument doc(jsonAlloc());
  DeserializationError de = deserializeJson(doc, (const char*)body, len, DeserializationOption::NestingLimit(5));
  if (de || !doc.is<JsonObject>()) { https::error(r, 400, "bad JSON"); return; }
  JsonArrayConst list = doc["rules"].as<JsonArrayConst>();
  if (list.isNull()) { https::error(r, 400, "rules: a list is expected"); return; }
  if (list.size() > MAX_RULES) { https::error(r, 400, "rules: at most 32"); return; }
  const char* hash = doc["hash"] | "";
  if (strlen(hash) >= HASH_LEN || (*hash && !isHex(hash, strlen(hash), true))) { https::error(r, 400, "hash: up to 16 hex digits"); return; }
  long grace = doc["grace_s"] | (long)GRACE_DEFAULT_S;
  if (grace < GRACE_MIN_S || grace > GRACE_MAX_S) { https::error(r, 400, "grace_s: 30 to 600"); return; }
  size_t n = list.size();
  Rule* rules = n ? (Rule*)bigAlloc(sizeof(Rule) * n) : nullptr;
  Engine* engine = n ? bigNew<Engine>() : nullptr;
  if (n && (!rules || !engine)) {
    bigFree(rules);
    if (engine) bigFree(engine);
    https::error(r, 503, "no memory for the rules");
    return;
  }
  size_t k = 0;
  for (JsonVariantConst v : list) {
    String err;
    if (!v.is<JsonObjectConst>() || !ruleIn(v.as<JsonObjectConst>(), &rules[k], err)) {
      bigFree(rules);
      bigFree(engine);
      https::error(r, 400, (String("rules: item ") + (unsigned)(k + 1) + ": " + (err.length() ? err : String("an object"))).c_str());
      return;
    }
    for (size_t q = 0; q < k; q++)
      if (!strcmp(rules[q].id, rules[k].id)) {
        bigFree(rules);
        bigFree(engine);
        https::error(r, 400, "rules: the same id twice");
        return;
      }
    k++;
  }
  bool stored = save(rules, n, hash, (uint16_t)grace);   // outside the lock: NVS takes a moment
  {
    Guard g;
    State& s = st();
    freeSet(s);
    s.rules = rules;
    s.engine = engine;
    s.n = n;
    copyStr(s.hash, sizeof s.hash, n ? hash : "");
    s.graceS = (uint16_t)grace;
    s.receivedAt = clockSet() ? nowUnix() : 0;
    s.stored = stored || !n;
    s.active = false;          // a new set starts quiet; loop() decides within half a second
    s.inCursor = s.inSeq;
    copyStr(s.lastMsg, sizeof s.lastMsg, n ? "received from ZIGMon" : "");
  }
  if (!stored) LOGW(TAG, "%u rule(s) from ZIGMon kept in RAM only: NVS is full", (unsigned)n);
  else LOGI(TAG, "%u rule(s) from ZIGMon (%s)", (unsigned)n, n ? hash : "taken back");
  JsonDocument d(jsonAlloc());
  d["ok"] = true;
  d["rules"] = (uint32_t)n;
  d["hash"] = n ? hash : "";
  d["stored"] = stored;
  d["max"] = (uint32_t)MAX_RULES;
  serializeJson(d, r.body);
}

void get(uint32_t after, https::Response& r) {
  State& s = st();
  JsonDocument d(jsonAlloc());
  d["v"] = 1;
  d["hash"] = s.hash;
  d["rules"] = (uint32_t)s.n;
  d["grace_s"] = s.graceS;
  d["active"] = (bool)s.active;
  d["stored"] = s.stored;
  d["outages"] = s.outages;
  d["seq"] = s.log ? s.log->last() : 0;
  JsonArray a = d["fired"].to<JsonArray>();
  if (s.log) {
    Fired f;
    uint32_t c = after;
    while (s.log->next(&c, &f)) {
      JsonObject o = a.add<JsonObject>();
      o["seq"] = f.seq;
      o["at"] = f.at;
      o["rule"] = f.id;
      o["name"] = f.name;
      o["do"] = verbName(f.verb);
      o["target"] = f.target;
      o["kind"] = f.tkind == TK_SHELLY ? "shelly" : "entity";
      o["ok"] = f.ok;
      o["msg"] = f.msg;
    }
  }
  serializeJson(d, r.body);
}

void hello(JsonObject d) {
  State& s = st();
  d["fallback"] = 1;
  d["fallback_hash"] = s.hash;
  d["fallback_seq"] = s.log ? s.log->last() : 0;
}

void json(JsonObject o) {
  State& s = st();
  o["rules_n"] = (uint32_t)s.n;
  o["max"] = (uint32_t)MAX_RULES;
  o["hash"] = s.hash;
  o["active"] = (bool)s.active;
  o["grace_s"] = s.graceS;
  o["received_at"] = s.receivedAt;
  o["stored"] = s.stored;
  o["outages"] = s.outages;
  o["paired"] = config::paired();
  o["pending"] = (uint32_t)(s.engine ? s.engine->pending() : 0);
  JsonArray a = o["rules"].to<JsonArray>();
  for (size_t i = 0; i < s.n; i++) {
    JsonObject x = a.add<JsonObject>();
    ruleOut(s.rules[i], x);
  }
  JsonArray f = o["fired"].to<JsonArray>();
  if (s.log) {
    Fired e;
    uint32_t c = s.log->last() > 5 ? s.log->last() - 5 : 0;
    while (s.log->next(&c, &e)) {
      JsonObject x = f.add<JsonObject>();
      x["at"] = e.at;
      x["rule"] = e.id;
      x["name"] = e.name;
      x["do"] = verbName(e.verb);
      x["target"] = e.target;
      x["ok"] = e.ok;
      x["msg"] = e.msg;
    }
  }
}

void forget() {
  save(nullptr, 0, "", GRACE_DEFAULT_S);
  Guard g;
  State& s = st();
  freeSet(s);
  s.hash[0] = 0;
  s.active = false;
  s.stored = false;
  s.receivedAt = 0;
}

}  // namespace fallback
}  // namespace gw
