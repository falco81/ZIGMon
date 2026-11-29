// ZIGMon ESP32 Gateway - the infrared module (firmware 1.1.0, PROTOCOL.md 11.3).
//
// Hardware: an IR LED through an NPN transistor on the send pin, a TSOP 38 kHz receiver on the
// receive pin (README.md, "8d"). Library: IRremoteESP8266 (IRsend, IRrecv, IRac).
//
// Entities (only while the module is on; it is off by default, PROTOCOL.md 11.1):
//   ir.<unit>    climate: an AC unit (a brand/protocol of IRac, and a model). IR is one-way, so
//                its state is what the gateway last sent; kept in NVS (debounced), so a reboot
//                keeps it. "resend" sends the whole state again (to re-sync the unit).
//   ir.<button>  button: a code learned from a remote (protocol, AC state or raw timings), sent
//                by "press". Buttons carry a "remote" (a group name).
// With "report received codes" on, every code the receiver decodes is an ir_received event
// (PROTOCOL.md 11.5), with the learned button's name when it matches one.
//
// Threading: settings, entities and commands run under the gateway lock (HTTPS task, CLI); the
// IR hardware is driven from the loop task only (loop()), which takes the lock only to read or
// update state. Sending blocks the loop task for the frame's length (up to ~0.5 s for an AC).
//
// NVS (namespace m_ir): "cfg" the settings, "units" the AC units, "cst" their climate states,
// "b0".."b39" the learned buttons (packed, irrf_codes.h). Off: nothing of it is in RAM.
#include "mod_ir.h"

#include <Preferences.h>

#include "core_board.h"
#include "core_datafs.h"
#include "core_events.h"
#include "core_jobs.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_pins.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"
#include "irrf_codes.h"
#include "irrf_common.h"
#include "irrf_logic.h"
#include "led_logic.h"

#if GW_WITH_IR
#include <IRremoteESP8266.h>
#include <IRac.h>
#include <IRrecv.h>
#include <IRsend.h>
#include <IRutils.h>
#endif

namespace gw {
namespace {

using namespace irrf;

const char* const MOD = "ir";
const size_t MAX_UNITS = 6;
const size_t MAX_BUTTONS = 40;
const size_t CODE_BUDGET = 6144;        // bytes of learned buttons in NVS (it is ~20 KB in all)
// (1.3.0) with the data partition on (core_datafs.h): the learned buttons are one file there, up to this much
// (long raw codes of a whole remote); NVS keeps the copy that fits its 6 KB
const size_t CODE_BUDGET_DATAFS = 64 * 1024;
const size_t N_CAPT = 8;                // captures shown while learning
const size_t QUEUE = 6;                 // frames waiting to be sent
const uint32_t LEARN_MS = 5UL * 60 * 1000;
const uint32_t ECHO_MS = 400;           // what the receiver hears right after a send is our own
const uint16_t RX_BUF = 1024;           // IRrecv's capture buffer (marks + spaces)
const uint8_t RX_TIMEOUT_MS = 50;       // a gap this long ends a frame (AC frames have 20-40 ms gaps)

struct CfgRec {
  uint8_t ver;          // 1
  uint8_t enabled;
  int8_t tx, rx;
  uint8_t khz;
  uint8_t report;
};

struct Capture {
  uint32_t n;           // 1, 2, ... (0 = empty)
  uint32_t at;          // Unix s
  IrCode code;          // K_NONE when it could not be kept (error says why)
  uint16_t timings;
  uint32_t hash;        // rawHash() of the timings
  char match[NAME_LEN]; // the learned button it matches, or ""
  char matchId[ID_LEN];
  char error[56];
};

enum WorkKind : uint8_t { W_UNIT = 1, W_BUTTON, W_CAPTURE };
struct Work {
  uint8_t kind;
  bool full;            // W_UNIT: a full re-sync (no previous state given to IRac)
  uint32_t ref;         // unit / button index, capture number
  char job[12];
};

class Ir;
Ir* g_self = nullptr;

class Ir : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Infrared"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "remote"; }
  bool enabled() const override { return set_.enabled; }
  bool ownsSwitch() const override { return true; }   // its settings carry "enabled" (core_module.h)
  const char* description() const override {
    // (Ethernet) a board without a free GPIO header says so (core_board.h)
    static char d[160];
    if (!d[0]) snprintf(d, sizeof d, "Air conditioners and remotes: sends and learns IR codes%s", board::gpioNote());
    return d;
  }

  void begin() override {
    g_self = this;
    set_ = irDefaults();
    loadCfg();
    if (set_.enabled) bringUp(false);
    LOGI(MOD, "%s; send GPIO %d, receive GPIO %d, carrier %u kHz%s", set_.enabled ? "on" : "off (the default)",
         set_.txPin, set_.rxPin, set_.khz,
#if GW_WITH_IR
         ""
#else
         " (built without IRremoteESP8266: GW_WITH_IR 0)"
#endif
    );
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    applyHw();
    pollReceive(now);
    runWork(now);
    Guard g;
    if (deb_.due(now)) {
      saveStates();
      deb_.saved(now);
    }
    if (learning_ && now - learnStart_ >= LEARN_MS) {
      learning_ = false;
      LOGI(MOD, "learning stopped (5 min)");
    }
  }

  // ---- entities ----------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    if (!set_.enabled) return;
    char eid[24];
    for (size_t i = 0; i < nUnits_; i++) {
      const AcUnit& u = units_[i];
      JsonObject e = entityOut(out, entId(u.id, eid), MOD, "climate", u.name);
      JsonArray a = e["actions"].to<JsonArray>();
      a.add("set");
      a.add("on");
      a.add("off");
      a.add("resend");
      JsonArray at = e["attrs"].to<JsonArray>();
      JsonObject m = at.add<JsonObject>();
      m["key"] = "mode"; m["label"] = "Mode"; m["type"] = "select";
      JsonArray mo = m["options"].to<JsonArray>();
      for (int k = 0; k < climate::N_MODES; k++) mo.add(climate::modeName(k));
      JsonObject t = at.add<JsonObject>();
      t["key"] = "target"; t["label"] = "Target"; t["type"] = "number"; t["unit"] = "°C";
      t["min"] = u.tMin; t["max"] = u.tMax; t["step"] = 1;
      JsonObject f = at.add<JsonObject>();
      f["key"] = "fan"; f["label"] = "Fan"; f["type"] = "select";
      JsonArray fo = f["options"].to<JsonArray>();
      for (int k = 0; k < climate::N_FANS; k++) fo.add(climate::fanName(k));
      JsonObject s = at.add<JsonObject>();
      s["key"] = "swing"; s["label"] = "Swing"; s["type"] = "select";
      JsonArray so = s["options"].to<JsonArray>();
      for (int k = 0; k < climate::N_SWINGS; k++) so.add(climate::swingName(k));
      e["confirm"].to<JsonArray>();
      e["protocol"] = u.proto;          // additive: the brand/protocol and model it sends
      e["model"] = u.model;
    }
    for (size_t i = 0; i < nBtn_; i++) {
      const IrButton& b = btn_[i];
      JsonObject e = entityOut(out, entId(b.id, eid), MOD, "button", b.name);
      e["actions"].to<JsonArray>().add("press");
      JsonArray at = e["attrs"].to<JsonArray>();
      attrOut(at, "remote", "Remote", "string", nullptr);
      attrOut(at, "code", "Code", "string", nullptr);
      e["confirm"].to<JsonArray>();
      if (b.remote[0]) e["group"] = b.remote;   // additive: buttons of one remote share it
    }
  }

  void state(JsonObject out) override {
    if (!set_.enabled) return;
    char eid[24];
    for (size_t i = 0; i < nUnits_; i++) unitState(i, out[entId(units_[i].id, eid)].to<JsonObject>());
    for (size_t i = 0; i < nBtn_; i++) buttonState(i, out[entId(btn_[i].id, eid)].to<JsonObject>());
  }

  bool stateOf(const char* eid, JsonObject out) override {
    int u = -1, b = -1;
    if (!entOf(eid, &u, &b)) return false;
    if (u >= 0) unitState((size_t)u, out);
    else buttonState((size_t)b, out);
    return true;
  }

  CommandResult command(const char* eid, const char* action, JsonObjectConst args) override {
    int u = -1, b = -1;
    if (!entOf(eid, &u, &b)) return CommandResult::fail(404, "unknown entity");
    if (set_.txPin < 0) return CommandResult::fail(409, "no send GPIO set (ir settings)");
    if (b >= 0) {
      if (strcmp(action, "press") != 0) return CommandResult::fail(400, "unknown action (press)");
      return queue(eid, action, W_BUTTON, (uint32_t)b, false);
    }
    climate::State s = cst_[u];
    const char* why = nullptr;
    bool resend = false;
    if (strcmp(action, "set") == 0) {
      if (args.isNull()) return CommandResult::fail(400, "args: {\"attr\",\"value\"} or {\"values\":{...}}");
      JsonObjectConst vals = args["values"].as<JsonObjectConst>();
      if (!vals.isNull()) {
        if (!vals.size()) return CommandResult::fail(400, "values: an object of attrs");
        // mode first, so {"mode":"off","target":22} keeps the target and ends off
        for (JsonPairConst kv : vals)
          if (!why && strcmp(kv.key().c_str(), "mode") != 0) why = setOne(&s, kv.key().c_str(), kv.value(), units_[u]);
        if (!why && !vals["mode"].isNull()) why = setOne(&s, "mode", vals["mode"], units_[u]);
      } else {
        why = setOne(&s, args["attr"].as<const char*>(), args["value"], units_[u]);
      }
    } else if (strcmp(action, "resend") == 0) {
      resend = true;
    } else {
      why = climate::action(&s, action);
    }
    if (why) return CommandResult::fail(400, why);
    bool send = resend || climate::needsSend(cst_[u], s);
    if (!send) {
      cst_[u] = s;
      deb_.changed();
      char job[12];
      jobs::create(eid, action, job);
      last_[u].set(action, true, s.power ? "nothing new to send" : "kept; sent with the next \"on\"");
      jobs::finish(job, true, last_[u].msg);
      return CommandResult::accepted(job);
    }
    climate::State keep = cst_[u];
    cst_[u] = s;
    CommandResult r = queue(eid, action, W_UNIT, (uint32_t)u, resend);
    if (r.status != 202) cst_[u] = keep;
    else deb_.changed();
    return r;
  }

  void overview(JsonObject out) override {
    char t[72];
    if (!set_.enabled) {
      out["text"] = "Off";
      out["level"] = "info";
      return;
    }
    if (set_.txPin < 0 && set_.rxPin < 0) snprintf(t, sizeof t, "No GPIO set");
    else snprintf(t, sizeof t, "%u AC unit%s, %u button%s%s", (unsigned)nUnits_, nUnits_ == 1 ? "" : "s", (unsigned)nBtn_,
                  nBtn_ == 1 ? "" : "s", learning_ ? ", learning" : "");
    out["text"] = t;
    out["level"] = set_.txPin < 0 ? "warn" : "ok";
  }

  // ---- settings ------------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    fieldOut(f, "enabled", "Enabled", "bool",
             "Off by default. Off: no pins are touched, no task runs, no entities.");
    JsonObject tx = fieldOut(f, "send_pin", "Send GPIO", "number",
                             "The IR LED's transistor (NPN, base through 1 kΩ). -1 = none. Good on an S3: 4.");
    tx["min"] = -1; tx["max"] = 48;
    JsonObject rx = fieldOut(f, "recv_pin", "Receive GPIO", "number",
                             "The TSOP receiver's OUT (38 kHz, 3.3 V). -1 = none. Good on an S3: 5.");
    rx["min"] = -1; rx["max"] = 48;
    JsonObject k = fieldOut(f, "carrier", "Carrier", "number",
                            "For learned raw codes (a receiver cannot measure it): 38 kHz for most remotes, 36 for RC5/RC6, 40 for Sony.");
    k["min"] = 30; k["max"] = 56; k["unit"] = "kHz";
    fieldOut(f, "report", "Report received codes", "bool",
             "Every code the receiver decodes becomes an ir_received event for ZIGMon's rules.");
    // (1.1.0, PROTOCOL.md 11.5) the collections as "objects" fields, for ZIGMon's remote configuration
    // (the web UI edits them one at a time through its own calls)
    JsonObject au = fieldOut(f, "ac_units", "AC units", "objects",
                             "Each AC unit is a thermostat (climate entity). The brand is the protocol its remote uses.");
    au["item_label"] = "AC unit"; au["max_items"] = (int)MAX_UNITS; au["can_add"] = true; au["web"] = false;
    JsonArray ai = au["item_fields"].to<JsonArray>();
    JsonObject x = ai.add<JsonObject>();
    x["key"] = "id"; x["label"] = "ID"; x["type"] = "text"; x["readonly"] = true;
    x = ai.add<JsonObject>();
    x["key"] = "name"; x["label"] = "Name"; x["type"] = "text"; x["max_len"] = (int)NAME_LEN - 1;
    x = ai.add<JsonObject>();
    x["key"] = "brand"; x["label"] = "Brand / protocol"; x["type"] = "select";
    JsonArray bo = x["options"].to<JsonArray>();
#if GW_WITH_IR
    for (int t = 1; t <= (int)kLastDecodeType; t++)
      if (IRac::isProtocolSupported((decode_type_t)t)) {
        String nm = typeToString((decode_type_t)t);
        JsonObject o = bo.add<JsonObject>();
        o["value"] = nm;
        nm.replace("_", " ");
        o["label"] = nm;
      }
#else
    (void)bo;
#endif
    x = ai.add<JsonObject>();
    x["key"] = "model"; x["label"] = "Model"; x["type"] = "number"; x["min"] = -1; x["max"] = 99; x["default"] = -1;
    x["help"] = "-1 = the protocol's default; else the number of the library's model list";
    x = ai.add<JsonObject>();
    x["key"] = "min"; x["label"] = "Min"; x["type"] = "number"; x["min"] = 10; x["max"] = 30; x["default"] = 16; x["unit"] = "°C";
    x = ai.add<JsonObject>();
    x["key"] = "max"; x["label"] = "Max"; x["type"] = "number"; x["min"] = 16; x["max"] = 35; x["default"] = 30; x["unit"] = "°C";
    JsonObject bt = fieldOut(f, "buttons", "Learned buttons", "objects",
                             "Buttons learned from remotes on the gateway (Infrared page, Learn): rename, regroup or remove them here.");
    bt["item_label"] = "button"; bt["max_items"] = (int)MAX_BUTTONS; bt["can_add"] = false; bt["web"] = false;
    JsonArray bi = bt["item_fields"].to<JsonArray>();
    x = bi.add<JsonObject>();
    x["key"] = "id"; x["label"] = "ID"; x["type"] = "text"; x["readonly"] = true;
    x = bi.add<JsonObject>();
    x["key"] = "name"; x["label"] = "Name"; x["type"] = "text"; x["max_len"] = (int)NAME_LEN - 1;
    x = bi.add<JsonObject>();
    x["key"] = "remote"; x["label"] = "Remote"; x["type"] = "text"; x["max_len"] = (int)GROUP_LEN - 1;
    x["help"] = "The group it shows in (e.g. Living room TV); empty = none";
    x = bi.add<JsonObject>();
    x["key"] = "code"; x["label"] = "Code"; x["type"] = "text"; x["readonly"] = true;
  }

  void settingsGet(JsonObject v) override {
    v["enabled"] = set_.enabled;
    v["send_pin"] = set_.txPin;
    v["recv_pin"] = set_.rxPin;
    v["carrier"] = set_.khz;
    v["report"] = set_.report;
    JsonArray au = v["ac_units"].to<JsonArray>();
    auto unitOut = [&](const AcUnit& u) {
      JsonObject o = au.add<JsonObject>();
      o["id"] = u.id;
      o["name"] = u.name;
      o["brand"] = u.proto;
      o["model"] = u.model;
      o["min"] = u.tMin;
      o["max"] = u.tMax;
    };
    if (set_.enabled) {
      for (size_t i = 0; i < nUnits_; i++) unitOut(units_[i]);
    } else {
      AcUnit tmp[MAX_UNITS];
      size_t n = loadUnits(tmp);
      for (size_t i = 0; i < n; i++) unitOut(tmp[i]);
    }
    JsonArray bl = v["buttons"].to<JsonArray>();
    withButtons([&](IrButton* b, size_t n) {
      char code[128];
      for (size_t i = 0; i < n; i++) {
        JsonObject o = bl.add<JsonObject>();
        o["id"] = b[i].id;
        o["name"] = b[i].name;
        o["remote"] = b[i].remote;
        buttonCode(b[i].code, code, sizeof code);
        o["code"] = code;
      }
    });
    v["learning"] = learning_;
    // (1.3.0) a board without a free GPIO header: why the web UI's switch waits for the pins
    const char* gp = board::gpioProblem(set_.txPin >= 0 || set_.rxPin >= 0);
    v["gpio_problem"] = gp ? gp : "";
#if GW_WITH_IR
    v["library"] = true;
#else
    v["library"] = false;
#endif
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    IrSettings s = set_;
    long x;
    bool bv;
    if (!in["enabled"].isNull()) {
      if (!jsonBool(in["enabled"], &bv)) { err = "enabled: true or false"; return false; }
      s.enabled = bv;
    }
    if (!in["send_pin"].isNull()) {
      if (!jsonLong(in["send_pin"], &x) || x < -1 || x > 48) { err = "send_pin: -1 to 48"; return false; }
      s.txPin = (int8_t)x;
    }
    if (!in["recv_pin"].isNull()) {
      if (!jsonLong(in["recv_pin"], &x) || x < -1 || x > 48) { err = "recv_pin: -1 to 48"; return false; }
      s.rxPin = (int8_t)x;
    }
    if (!in["carrier"].isNull()) {
      if (!jsonLong(in["carrier"], &x) || x < 30 || x > 56) { err = "carrier: 30 to 56 kHz"; return false; }
      s.khz = (uint8_t)x;
    }
    if (!in["report"].isNull()) {
      if (!jsonBool(in["report"], &bv)) { err = "report: true or false"; return false; }
      s.report = bv;
    }
    const char* why = checkIr(s);
    if (why) { err = why; return false; }
    // (Ethernet) no free GPIO header: only once a pin is set (to a pad a wire was soldered to)
    if (s.enabled && !set_.enabled && (why = board::gpioProblem(s.txPin >= 0 || s.rxPin >= 0))) {
      err = String("enabled: ") + why;
      return false;
    }
#if !GW_WITH_IR
    if (s.enabled) { err = "enabled: this firmware was built without IRremoteESP8266 (GW_WITH_IR 0)"; return false; }
#endif
    if (s.enabled) {
      char buf[72];
      if ((why = pins::problem(s.txPin, false, MOD, buf, sizeof buf))) { err = String("send_pin: ") + why; return false; }
      if ((why = pins::problem(s.rxPin, true, MOD, buf, sizeof buf))) { err = String("recv_pin: ") + why; return false; }
    }
    // The lists (ZIGMon's remote configuration; the web UI edits them one item at a time).
    if (!in["ac_units"].isNull() && !unitsFromObjects(in["ac_units"].as<JsonArrayConst>(), err)) return false;
    if (!in["buttons"].isNull() && !buttonsFromObjects(in["buttons"].as<JsonArrayConst>(), err)) return false;
    bool was = set_.enabled;
    set_ = s;
    saveCfg();
    if (s.enabled && !was) {
      bringUp(true);
      LOGI(MOD, "switched on");
    } else if (!s.enabled && was) {
      takeDown();
      LOGI(MOD, "switched off");
    } else if (s.enabled) {
      claimPins();
      hwDirty_ = true;
      emitAll("state");
    }
    return true;
  }

  // ---- items (the web UI's lists) ----------------------------------------------------------------------
  void itemsGet(JsonArray items) override {
    char eid[24], text[200];
    for (size_t i = 0; i < nUnits_; i++) {
      const AcUnit& u = units_[i];
      JsonObject o = items.add<JsonObject>();
      o["kind"] = "ac";
      o["id"] = u.id;
      o["name"] = u.name;
      o["protocol"] = u.proto;
      o["model"] = u.model;
      o["min"] = u.tMin;
      o["max"] = u.tMax;
      o["entity"] = entId(u.id, eid);
    }
    for (size_t i = 0; i < nBtn_; i++) {
      const IrButton& b = btn_[i];
      JsonObject o = items.add<JsonObject>();
      o["kind"] = "button";
      o["id"] = b.id;
      o["name"] = b.name;
      o["remote"] = b.remote;
      codeText(b.code, text, sizeof text);
      o["code"] = text;
      o["code_kind"] = b.code.kind == K_RAW ? "raw" : b.code.kind == K_STATE ? "state" : "protocol";
      o["entity"] = entId(b.id, eid);
    }
  }

  // ---- web calls -----------------------------------------------------------------------------------------
  // GET  x/protocols                         the AC protocols IRac can send (the brand list)
  // POST x/unit {id?,name,protocol,model,min,max}, x/unit_delete {id}
  // GET  x/learn; POST x/learn {on}          learning and the captures
  // POST x/save {capture,name,remote,id?}    a capture as a button
  // POST x/test {capture} | {button}         send it once
  // POST x/button {id,name,remote}, x/button_delete {id}
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (strcmp(nm, "protocols") == 0) {
      JsonArray a = out["protocols"].to<JsonArray>();
#if GW_WITH_IR
      for (int t = 1; t <= (int)kLastDecodeType; t++)
        if (IRac::isProtocolSupported((decode_type_t)t)) a.add(typeToString((decode_type_t)t));
#else
      (void)a;
#endif
      return 200;
    }
    if (strcmp(nm, "pins") == 0) {   // the pin registry, for the wiring hints
      pinsOut(out["pins"].to<JsonArray>());
      return 200;
    }
    if (!post && strcmp(nm, "learn") != 0) { err = "POST"; return 405; }
    if (!set_.enabled) { err = "the module is off: switch it on first"; return 409; }
    if (strcmp(nm, "learn") == 0) {
      if (post) {
        bool on = in["on"] | true;
        if (on && set_.rxPin < 0) { err = "no receive GPIO set"; return 409; }
        learning_ = on;
        learnStart_ = (uint32_t)millis();
        if (on && in["clear"].is<bool>() && in["clear"].as<bool>()) clearCaptures();
      }
      learnOut(out);
      return 200;
    }
    if (strcmp(nm, "unit") == 0) return unitSave(in, out, err);
    if (strcmp(nm, "unit_delete") == 0) return unitDelete(in["id"].as<const char*>(), err);
    if (strcmp(nm, "save") == 0) return captureSave(in, out, err);
    if (strcmp(nm, "button") == 0) return buttonEdit(in, err);
    if (strcmp(nm, "button_delete") == 0) return buttonDelete(in["id"].as<const char*>(), err);
    if (strcmp(nm, "test") == 0) {
      if (set_.txPin < 0) { err = "no send GPIO set"; return 409; }
      CommandResult r = CommandResult::fail(400, "capture or button");
      if (!in["capture"].isNull()) {
        uint32_t n = in["capture"] | 0u;
        const Capture* c = capture(n);
        if (!c || c->code.kind == K_NONE) { err = "no such capture (or it could not be kept)"; return 404; }
        r = queue("ir.learn", "test", W_CAPTURE, n, false);
      } else if (in["button"].is<const char*>()) {
        int b = buttonIndex(in["button"].as<const char*>());
        if (b < 0) { err = "unknown button"; return 404; }
        char eid[24];
        r = queue(entId(btn_[b].id, eid), "press", W_BUTTON, (uint32_t)b, false);
      }
      if (r.status != 202) { err = r.error; return r.status; }
      out["job"] = r.job;
      return 202;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI -------------------------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("ir info                         on/off, pins, AC units, buttons");
    p.println("ir on|off                       switch the module on or off (off is the default)");
    p.println("ir pins <send> <recv>           the GPIOs (-1 = none)");
    p.println("ir learn [stop]                 show the codes a remote sends for 5 min");
    p.println("ir send <button>                send a learned button");
    p.println("ir ac <unit> on|off|resend|<mode>|<°C>  control an AC unit");
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argc >= 2 ? argv[1] : "info";
    JsonDocument d(jsonAlloc());
    if (strcmp(sub, "info") == 0) {
      p.printf("ir: %s, send GPIO %d, receive GPIO %d, carrier %u kHz, report %s\n", set_.enabled ? "on" : "off",
               set_.txPin, set_.rxPin, set_.khz, set_.report ? "on" : "off");
      char line[200];
      for (size_t i = 0; i < nUnits_; i++) {
        unitLine(units_[i], line, sizeof line);
        p.printf("  AC %s: %s %d°C fan %s swing %s\n", line, climate::shownMode(cst_[i]), cst_[i].target,
                 climate::fanName(cst_[i].fan), climate::swingName(cst_[i].swing));
      }
      for (size_t i = 0; i < nBtn_; i++) { buttonLine(btn_[i], line, sizeof line); p.printf("  button %s\n", line); }
      return true;
    }
    if ((strcmp(sub, "on") == 0 || strcmp(sub, "off") == 0) && argc == 2) {
      d["enabled"] = strcmp(sub, "on") == 0;
    } else if (strcmp(sub, "pins") == 0 && argc == 4) {
      d["send_pin"] = argv[2];
      d["recv_pin"] = argv[3];
    } else if (strcmp(sub, "learn") == 0) {
      if (!set_.enabled || set_.rxPin < 0) { p.println("switch it on and set a receive GPIO first"); return true; }
      learning_ = !(argc == 3 && strcmp(argv[2], "stop") == 0);
      learnStart_ = (uint32_t)millis();
      cliLearn_ = learning_;
      p.println(learning_ ? "learning: point a remote at the receiver and press a button (5 min)" : "learning stopped");
      return true;
    } else if (strcmp(sub, "send") == 0 && argc == 3) {
      char eid[24];
      snprintf(eid, sizeof eid, "ir.%s", argv[2]);
      CommandResult r = command(eid, "press", JsonObjectConst());
      p.println(r.status == 202 ? "sending" : r.error.c_str());
      return true;
    } else if (strcmp(sub, "ac") == 0 && argc == 4) {
      char eid[24];
      snprintf(eid, sizeof eid, "ir.%s", argv[2]);
      const char* a = argv[3];
      CommandResult r = CommandResult::fail(400, "?");
      if (!strcmp(a, "on") || !strcmp(a, "off") || !strcmp(a, "resend")) {
        r = command(eid, a, JsonObjectConst());
      } else {
        JsonDocument ad(jsonAlloc());
        bool num = a[0] >= '0' && a[0] <= '9';
        ad["attr"] = num ? "target" : "mode";
        ad["value"] = a;
        r = command(eid, "set", ad.as<JsonObjectConst>());
      }
      p.println(r.status == 202 ? "ok" : r.error.c_str());
      return true;
    } else {
      return false;
    }
    String err;
    if (!settingsSet(d.as<JsonObjectConst>(), err)) p.println(err);
    else cliCommand(p, 1, argv);
    return true;
  }

 private:
  IrSettings set_;
  AcUnit units_[MAX_UNITS];
  climate::State cst_[MAX_UNITS];
  Last last_[MAX_UNITS];
  size_t nUnits_ = 0;
  IrButton* btn_ = nullptr;     // MAX_BUTTONS, allocated while on
  Last* blast_ = nullptr;
  size_t nBtn_ = 0;
  Capture* capt_ = nullptr;     // N_CAPT, allocated while on
  uint32_t captN_ = 0;
  Work q_[QUEUE];
  size_t qn_ = 0;
  bool busy_ = false;
  bool learning_ = false, cliLearn_ = false;
  uint32_t learnStart_ = 0, sentAt_ = 0;
  bool hwDirty_ = true;
  led::SaveDebounce deb_;
  Repeat rep_;
#if GW_WITH_IR
  IRsend* tx_ = nullptr;
  IRrecv* rx_ = nullptr;
  IRac* ac_ = nullptr;
  decode_results res_;
  int hwTx_ = -1, hwRx_ = -1;
  climate::State sent_[MAX_UNITS];
  bool sentOk_[MAX_UNITS] = {false};
#endif

  static const char* entId(const char* item, char out[24]) {
    snprintf(out, 24, "ir.%s", item);
    return out;
  }

  bool entOf(const char* eid, int* u, int* b) const {
    if (!set_.enabled || !eid || strncmp(eid, "ir.", 3) != 0) return false;
    const char* item = eid + 3;
    for (size_t i = 0; i < nUnits_; i++)
      if (strcmp(units_[i].id, item) == 0) { *u = (int)i; return true; }
    for (size_t i = 0; i < nBtn_; i++)
      if (strcmp(btn_[i].id, item) == 0) { *b = (int)i; return true; }
    return false;
  }

  int buttonIndex(const char* id) const {
    for (size_t i = 0; id && i < nBtn_; i++)
      if (strcmp(btn_[i].id, id) == 0) return (int)i;
    return -1;
  }
  int unitIndex(const char* id) const {
    for (size_t i = 0; id && i < nUnits_; i++)
      if (strcmp(units_[i].id, id) == 0) return (int)i;
    return -1;
  }

  // A JSON value for climate::setAttr.
  static const char* setOne(climate::State* s, const char* attr, JsonVariantConst v, const AcUnit& u) {
    if (v.isNull()) return "value: missing";
    if (v.is<bool>()) return climate::setAttr(s, attr, v.as<bool>() ? "on" : "off", false, 0, u.tMin, u.tMax);
    if (v.is<double>()) return climate::setAttr(s, attr, nullptr, true, v.as<double>(), u.tMin, u.tMax);
    return climate::setAttr(s, attr, v.as<const char*>(), false, 0, u.tMin, u.tMax);
  }

  void unitState(size_t i, JsonObject st) {
    const climate::State& s = cst_[i];
    st["available"] = set_.txPin >= 0;
    st["value"] = climate::shownMode(s);
    st["busy"] = unitQueued(i);
    JsonObject a = st["attrs"].to<JsonObject>();
    a["mode"] = climate::shownMode(s);
    a["target"] = s.target;
    a["fan"] = climate::fanName(s.fan);
    a["swing"] = climate::swingName(s.swing);
    a["power"] = s.power;
    a["last_mode"] = climate::modeName(s.mode);   // the mode "on" goes back to
    last_[i].put(st);
  }

  bool unitQueued(size_t i) const {
    for (size_t k = 0; k < qn_; k++)
      if (q_[k].kind == W_UNIT && q_[k].ref == i) return true;
    return false;
  }

  void buttonState(size_t i, JsonObject st) {
    const IrButton& b = btn_[i];
    st["available"] = set_.txPin >= 0;
    st["value"] = nullptr;
    st["busy"] = false;
    JsonObject a = st["attrs"].to<JsonObject>();
    a["remote"] = b.remote;
    char text[64];
    if (b.code.kind == K_PROTO) codeText(b.code, text, sizeof text);
    else snprintf(text, sizeof text, "%s", b.code.kind == K_RAW ? "raw" : b.code.proto);
    a["code"] = text;
    if (blast_) blast_[i].put(st);
    else st["last"] = nullptr;
  }

  CommandResult queue(const char* eid, const char* action, uint8_t kind, uint32_t ref, bool full) {
    if (qn_ >= QUEUE) return CommandResult::fail(409, "busy: frames are waiting to be sent");
    Work& w = q_[qn_++];
    w.kind = kind;
    w.ref = ref;
    w.full = full;
    jobs::create(eid, action, w.job);
    if (kind == W_UNIT) events::emitEntity(eid, "busy", w.job);
    return CommandResult::accepted(w.job);
  }

  void emitAll(const char* what) {
    char eid[24];
    for (size_t i = 0; i < nUnits_; i++) events::emitEntity(entId(units_[i].id, eid), what);
    for (size_t i = 0; i < nBtn_; i++) events::emitEntity(entId(btn_[i].id, eid), what);
  }

  // ---- on / off ----------------------------------------------------------------------------------------
  void bringUp(bool announce) {
    if (!btn_) btn_ = (IrButton*)bigAlloc(sizeof(IrButton) * MAX_BUTTONS);
    if (!blast_) blast_ = (Last*)bigAlloc(sizeof(Last) * MAX_BUTTONS);
    if (!capt_) capt_ = (Capture*)bigAlloc(sizeof(Capture) * N_CAPT);
    if (!btn_ || !blast_ || !capt_) {
      LOGE(MOD, "no memory for the buttons");
      freeAll();
      set_.enabled = false;
      return;
    }
    nUnits_ = loadUnits(units_);
    loadStates();
    size_t n = 0;
    loadButtons(btn_, &n);
    nBtn_ = n;
    claimPins();
    hwDirty_ = true;
    if (announce) emitAll("added");
  }

  void takeDown() {
    emitAll("removed");
    saveStates();
    pins::clear(MOD);
    nUnits_ = 0;
    nBtn_ = 0;
    qn_ = 0;
    learning_ = false;
    freeAll();
    hwDirty_ = true;   // loop() lets go of the pins
  }

  void freeAll() {
    bigFree(btn_);
    bigFree(blast_);
    bigFree(capt_);
    btn_ = nullptr;
    blast_ = nullptr;
    capt_ = nullptr;
    nBtn_ = 0;
  }

  void claimPins() {
    pins::Claim c[2] = {{set_.txPin, false, "IR send"}, {set_.rxPin, true, "IR receive"}};
    pins::set(MOD, c, 2);
  }

  // ---- the hardware (loop task) ---------------------------------------------------------------------------
  void applyHw() {
    int wantTx, wantRx;
    {
      Guard g;
      if (!hwDirty_) return;
      hwDirty_ = false;
      wantTx = set_.enabled ? set_.txPin : -1;
      wantRx = set_.enabled ? set_.rxPin : -1;
    }
#if GW_WITH_IR
    if (wantRx != hwRx_ && rx_) {
      rx_->disableIRIn();
      delete rx_;
      rx_ = nullptr;
      pinMode((uint8_t)hwRx_, INPUT);
      hwRx_ = -1;
    }
    if (wantTx != hwTx_ && tx_) {
      delete ac_;
      delete tx_;
      ac_ = nullptr;
      tx_ = nullptr;
      digitalWrite((uint8_t)hwTx_, LOW);
      pinMode((uint8_t)hwTx_, INPUT);   // a 10 kΩ pull-down on the transistor's base keeps the LED dark
      hwTx_ = -1;
    }
    if (wantTx >= 0 && !tx_) {
      tx_ = new IRsend((uint16_t)wantTx);
      tx_->begin();
      ac_ = new IRac((uint16_t)wantTx);
      hwTx_ = wantTx;
      for (size_t i = 0; i < MAX_UNITS; i++) sentOk_[i] = false;
    }
    if (wantRx >= 0 && !rx_) {
      rx_ = new IRrecv((uint16_t)wantRx, RX_BUF, RX_TIMEOUT_MS, true);
      rx_->setUnknownThreshold(12);   // shorter unknown "codes" are noise
      rx_->enableIRIn();
      hwRx_ = wantRx;
    }
    LOGI(MOD, "hardware: send GPIO %d, receive GPIO %d", hwTx_, hwRx_);
#else
    (void)wantTx;
    (void)wantRx;
#endif
  }

  void pollReceive(uint32_t now) {
#if GW_WITH_IR
    if (!rx_ || !rx_->decode(&res_)) return;
    Capture c;
    memset(&c, 0, sizeof c);
    bool repeat = res_.repeat;
    bool overflow = res_.overflow;
    decode_type_t type = res_.decode_type;
    uint16_t us[RAW_MAX];
    size_t n = 0;
    for (uint16_t i = 1; i < res_.rawlen && n < RAW_MAX; i++) {
      uint32_t v = (uint32_t)res_.rawbuf[i] * kRawTick;
      us[n++] = (uint16_t)(v > RAW_US_MAX ? RAW_US_MAX : v);
    }
    bool longer = res_.rawlen > RAW_MAX + 1;
    clearCode(&c.code);
    if (type != UNKNOWN && type != UNUSED) {
      String nm = typeToString(type);
      copyStr(c.code.proto, sizeof c.code.proto, nm.c_str());
      if (hasACState(type)) {
        size_t nb = res_.bits / 8;
        if (nb > STATE_MAX) nb = STATE_MAX;
        c.code.kind = K_STATE;
        c.code.len = (uint16_t)nb;
        c.code.bits = res_.bits;
        memcpy(c.code.data, res_.state, nb);
      } else {
        c.code.kind = K_PROTO;
        c.code.bits = res_.bits;
        c.code.value = res_.value;
      }
    }
    rx_->resume();
    c.timings = (uint16_t)n;
    c.hash = rawHash(us, n);
    if (c.code.kind == K_NONE) {
      const char* why = nullptr;
      if (overflow || longer) why = "too long to keep (more than 400 marks and spaces)";
      size_t len = why ? 0 : packRaw(us, n, c.code.data, sizeof c.code.data, &why);
      if (len) {
        c.code.kind = K_RAW;
        c.code.len = (uint16_t)len;
      } else {
        copyStr(c.error, sizeof c.error, why ? why : "could not be kept");
      }
    }
    Guard g;
    c.code.khz = set_.khz;
    if (repeat || now - sentAt_ < ECHO_MS) return;   // a held button's repeat frames, or our own echo
    onCapture(c, now);
#else
    (void)now;
#endif
  }

  // Under the lock.
  void onCapture(Capture& c, uint32_t now) {
    if (!set_.enabled || !capt_) return;
    c.n = ++captN_;
    c.at = nowUnix();
    for (size_t i = 0; i < nBtn_; i++)
      if (c.code.kind != K_NONE && sameCode(c.code, btn_[i].code)) {
        copyStr(c.match, sizeof c.match, btn_[i].name);
        copyStr(c.matchId, sizeof c.matchId, btn_[i].id);
        break;
      }
    uint32_t key = c.code.kind == K_PROTO ? (uint32_t)(c.code.value ^ (c.code.value >> 32)) ^ c.code.bits : c.hash;
    bool fresh = rep_.fresh(key, now);
    if (learning_) {
      memmove(capt_ + 1, capt_, sizeof(Capture) * (N_CAPT - 1));
      capt_[0] = c;
      if (cliLearn_) {
        char t[120];
        codeText(c.code, t, sizeof t);
        Serial.printf("IR #%lu: %s (%u timings)%s%s\n", (unsigned long)c.n, c.code.kind ? t : c.error, c.timings,
                      c.match[0] ? " = " : "", c.match);
      }
    }
    if (set_.report && fresh) {
      JsonDocument d(jsonAlloc());
      d["module"] = MOD;
      JsonObject co = d["code"].to<JsonObject>();
      co["protocol"] = c.code.kind == K_RAW || c.code.kind == K_NONE ? "UNKNOWN" : c.code.proto;
      co["bits"] = c.code.kind == K_PROTO || c.code.kind == K_STATE ? c.code.bits : 0;
      char v[24];
      if (c.code.kind == K_PROTO) snprintf(v, sizeof v, "0x%llX", (unsigned long long)c.code.value);
      else snprintf(v, sizeof v, "0x%08lX", (unsigned long)c.hash);
      co["value"] = v;
      if (c.match[0]) {
        co["name"] = c.match;
        char eid[24];
        d["button"] = entId(c.matchId, eid);
      }
      String json;
      serializeJson(d, json);
      events::emitGateway("ir_received", json.c_str());
    }
  }

  void runWork(uint32_t now) {
#if GW_WITH_IR
    Work w;
    AcUnit unit;
    climate::State st = climate::defaults(), prev = climate::defaults();
    bool havePrev = false;
    IrCode code;
    uint8_t repeat = 0;
    char eid[24] = "";
    {
      Guard g;
      if (!qn_ || !set_.enabled) return;
      w = q_[0];
      if (w.kind == W_UNIT && w.ref < nUnits_) {
        unit = units_[w.ref];
        st = cst_[w.ref];
        prev = sent_[w.ref];
        havePrev = sentOk_[w.ref] && !w.full;
        entId(unit.id, eid);
      } else if (w.kind == W_BUTTON && w.ref < nBtn_) {
        code = btn_[w.ref].code;
        repeat = btn_[w.ref].repeat;
        entId(btn_[w.ref].id, eid);
      } else if (w.kind == W_CAPTURE && capture(w.ref)) {
        code = capture(w.ref)->code;
      } else {
        w.kind = 0;
      }
      busy_ = true;
      jobs::started(w.job);
    }
    bool ok = false;
    char msg[48] = "gone";
    if (tx_ && w.kind == W_UNIT) {
      stdAc::state_t s = acState(unit, st);
      if (s.protocol == decode_type_t::UNKNOWN) {
        copyStr(msg, sizeof msg, "unknown protocol");
      } else {
        stdAc::state_t p = acState(unit, prev);
        ok = ac_->sendAc(s, havePrev ? &p : nullptr);
        if (ok) snprintf(msg, sizeof msg, "sent: %s %d°C, fan %s", climate::shownMode(st), st.target, climate::fanName(st.fan));
        else snprintf(msg, sizeof msg, "%s: IRac could not send it", unit.proto);
      }
    } else if (tx_ && (w.kind == W_BUTTON || w.kind == W_CAPTURE)) {
      ok = sendCode(code, repeat, msg, sizeof msg);
    } else if (!tx_) {
      copyStr(msg, sizeof msg, "no send GPIO");
    }
    Guard g;
    sentAt_ = (uint32_t)millis();
    if (qn_) {
      memmove(q_, q_ + 1, sizeof(Work) * (qn_ - 1));
      qn_--;
    }
    busy_ = false;
    if (w.kind == W_UNIT && w.ref < nUnits_) {
      if (ok) { sent_[w.ref] = st; sentOk_[w.ref] = true; }
      last_[w.ref].set(w.full ? "resend" : "set", ok, msg);
    } else if (w.kind == W_BUTTON && w.ref < nBtn_ && blast_) {
      blast_[w.ref].set("press", ok, msg);
    }
    jobs::finish(w.job, ok, msg);
    (void)now;
    (void)eid;
#else
    Guard g;
    while (qn_) {
      qn_--;
      jobs::finish(q_[qn_].job, false, "built without IRremoteESP8266");
    }
    (void)now;
#endif
  }

#if GW_WITH_IR
  static stdAc::state_t acState(const AcUnit& u, const climate::State& s) {
    stdAc::state_t a;
    a.protocol = strToDecodeType(u.proto);
    a.model = u.model;
    a.power = s.power;
    static const stdAc::opmode_t modes[climate::N_MODES] = {stdAc::opmode_t::kOff, stdAc::opmode_t::kCool,
                                                           stdAc::opmode_t::kHeat, stdAc::opmode_t::kDry,
                                                           stdAc::opmode_t::kFan, stdAc::opmode_t::kAuto};
    a.mode = s.mode < climate::N_MODES ? modes[s.mode] : stdAc::opmode_t::kAuto;
    a.degrees = s.target;
    a.celsius = true;
    static const stdAc::fanspeed_t fans[climate::N_FANS] = {stdAc::fanspeed_t::kAuto, stdAc::fanspeed_t::kLow,
                                                           stdAc::fanspeed_t::kMedium, stdAc::fanspeed_t::kHigh};
    a.fanspeed = s.fan < climate::N_FANS ? fans[s.fan] : stdAc::fanspeed_t::kAuto;
    a.swingv = s.swing ? stdAc::swingv_t::kAuto : stdAc::swingv_t::kOff;
    a.swingh = stdAc::swingh_t::kOff;
    a.quiet = a.turbo = a.econo = a.filter = a.clean = a.beep = false;
    a.light = true;
    a.sleep = -1;
    a.clock = -1;
    return a;
  }

  bool sendCode(const IrCode& c, uint8_t repeat, char* msg, size_t cap) {
    if (c.kind == K_RAW) {
      uint16_t* us = bigScratch<uint16_t, RAW_MAX>();   // (1.3.0, RAM) in PSRAM, not in .bss
      if (!us) { copyStr(msg, cap, "no memory for the raw code"); return false; }
      size_t n = unpackRaw(c.data, c.len, us, RAW_MAX);
      if (!n) { copyStr(msg, cap, "damaged raw code"); return false; }
      for (uint8_t r = 0; r <= repeat; r++) {
        if (r) delay(40);
        tx_->sendRaw(us, (uint16_t)n, c.khz);
      }
      snprintf(msg, cap, "sent raw (%u timings, %u kHz)", (unsigned)n, (unsigned)c.khz);
      return true;
    }
    decode_type_t t = strToDecodeType(c.proto);
    if (t == decode_type_t::UNKNOWN) { snprintf(msg, cap, "%s: unknown protocol", c.proto); return false; }
    bool ok = c.kind == K_STATE ? tx_->send(t, c.data, c.len) : tx_->send(t, c.value, c.bits, repeat);
    snprintf(msg, cap, ok ? "sent %s" : "%s: cannot be sent", c.proto);
    return ok;
  }
#endif

  // ---- learning ---------------------------------------------------------------------------------------------
  const Capture* capture(uint32_t n) const {
    for (size_t i = 0; capt_ && n && i < N_CAPT; i++)
      if (capt_[i].n == n) return &capt_[i];
    return nullptr;
  }
  void clearCaptures() {
    if (capt_) memset(capt_, 0, sizeof(Capture) * N_CAPT);
  }

  void learnOut(JsonObject out) {
    uint32_t now = (uint32_t)millis();
    out["learning"] = learning_;
    out["left_s"] = learning_ ? (LEARN_MS - (now - learnStart_)) / 1000 : 0;
    out["recv_pin"] = set_.rxPin;
    JsonArray a = out["captures"].to<JsonArray>();
    for (size_t i = 0; capt_ && i < N_CAPT; i++) {
      const Capture& c = capt_[i];
      if (!c.n) continue;
      JsonObject o = a.add<JsonObject>();
      o["n"] = c.n;
      o["at"] = c.at;
      o["kind"] = c.code.kind == K_PROTO ? "protocol" : c.code.kind == K_STATE ? "state" : c.code.kind == K_RAW ? "raw" : "none";
      o["protocol"] = c.code.kind == K_PROTO || c.code.kind == K_STATE ? c.code.proto : "UNKNOWN";
      o["bits"] = c.code.bits;
      char v[160];
      if (c.code.kind == K_PROTO) {
        snprintf(v, sizeof v, "0x%llX", (unsigned long long)c.code.value);
        o["value"] = v;
      } else if (c.code.kind == K_STATE) {
        size_t k = 0;
        for (size_t i2 = 0; i2 < c.code.len && k + 3 < sizeof v; i2++) k += snprintf(v + k, sizeof v - k, "%02X", c.code.data[i2]);
        o["value"] = v;
      } else {
        snprintf(v, sizeof v, "0x%08lX", (unsigned long)c.hash);
        o["value"] = v;
      }
      o["timings"] = c.timings;
      o["bytes"] = c.code.kind == K_RAW ? c.code.len : 0;
      if (c.code.kind != K_NONE) {
        codeText(c.code, v, sizeof v);
        o["code"] = v;
      }
      if (c.match[0]) o["match"] = c.match;
      if (c.error[0]) o["error"] = c.error;
    }
  }

  int captureSave(JsonObjectConst in, JsonObject out, String& err) {
    const Capture* c = capture(in["capture"] | 0u);
    if (!c || c->code.kind == K_NONE) { err = "no such capture (or it could not be kept)"; return 404; }
    IrButton b;
    memset(&b, 0, sizeof b);
    const char* nm = in["name"] | "";
    if (!*nm || strlen(nm) >= NAME_LEN || !isCleanText(nm, NAME_LEN - 1)) { err = "name: 1-32 characters"; return 400; }
    copyStr(b.name, sizeof b.name, nm);
    const char* rm = in["remote"] | "";
    if (strlen(rm) >= GROUP_LEN || !isCleanText(rm, GROUP_LEN - 1)) { err = "remote: at most 24 characters"; return 400; }
    copyStr(b.remote, sizeof b.remote, rm);
    const char* id = in["id"] | "";
    if (*id) {
      if (!idOk(id)) { err = "id: a-z, 0-9 and _, at most 16"; return 400; }
      copyStr(b.id, sizeof b.id, id);
    } else {
      makeId(nm, b.id);
      uniqueId(b.id);
    }
    if (unitIndex(b.id) >= 0 || buttonIndex(b.id) >= 0) { err = "id: taken"; return 400; }
    b.code = c->code;
    if (nBtn_ >= MAX_BUTTONS) { err = "at most 40 buttons"; return 409; }
    btn_[nBtn_] = b;
    if (blast_) memset(&blast_[nBtn_], 0, sizeof(Last));
    nBtn_++;
    if (!saveButtons(btn_, nBtn_, err)) { nBtn_--; return 409; }
    char eid[24];
    events::emitEntity(entId(b.id, eid), "added");
    out["id"] = b.id;
    out["entity"] = eid;
    return 200;
  }

  void uniqueId(char* id) const {
    char base[ID_LEN];
    copyStr(base, sizeof base, id);
    for (int k = 2; (unitIndex(id) >= 0 || buttonIndex(id) >= 0) && k < 100; k++) {
      char suf[5];
      snprintf(suf, sizeof suf, "_%d", k);
      size_t room = ID_LEN - 1 - strlen(suf);
      char tmp[ID_LEN];
      snprintf(tmp, sizeof tmp, "%.*s%s", (int)room, base, suf);
      copyStr(id, ID_LEN, tmp);
    }
  }

  int buttonEdit(JsonObjectConst in, String& err) {
    int i = buttonIndex(in["id"].as<const char*>());
    if (i < 0) { err = "unknown button"; return 404; }
    IrButton b = btn_[i];
    if (in["name"].is<const char*>()) {
      const char* nm = in["name"];
      if (!*nm || strlen(nm) >= NAME_LEN || !isCleanText(nm, NAME_LEN - 1)) { err = "name: 1-32 characters"; return 400; }
      copyStr(b.name, sizeof b.name, nm);
    }
    if (in["remote"].is<const char*>()) {
      const char* rm = in["remote"];
      if (strlen(rm) >= GROUP_LEN || !isCleanText(rm, GROUP_LEN - 1)) { err = "remote: at most 24 characters"; return 400; }
      copyStr(b.remote, sizeof b.remote, rm);
    }
    if (!in["repeat"].isNull()) {
      long r;
      if (!jsonLong(in["repeat"], &r) || r < 0 || r > 5) { err = "repeat: 0 to 5"; return 400; }
      b.repeat = (uint8_t)r;
    }
    IrButton keep = btn_[i];
    btn_[i] = b;
    if (!saveButtons(btn_, nBtn_, err)) { btn_[i] = keep; return 409; }
    char eid[24];
    events::emitEntity(entId(b.id, eid), "added");   // the name changed: describe again
    return 200;
  }

  int buttonDelete(const char* id, String& err) {
    int i = buttonIndex(id);
    if (i < 0) { err = "unknown button"; return 404; }
    char eid[24];
    entId(btn_[i].id, eid);
    events::emitEntity(eid, "removed");
    memmove(btn_ + i, btn_ + i + 1, sizeof(IrButton) * (nBtn_ - i - 1));
    if (blast_) memmove(blast_ + i, blast_ + i + 1, sizeof(Last) * (nBtn_ - i - 1));
    nBtn_--;
    qn_ = 0;   // queued indexes may point elsewhere now
    saveButtons(btn_, nBtn_, err);
    return 200;
  }

  // ---- AC units -----------------------------------------------------------------------------------------------
  bool protoSupported(const char* p) const {
#if GW_WITH_IR
    decode_type_t t = strToDecodeType(p);
    return t != decode_type_t::UNKNOWN && IRac::isProtocolSupported(t);
#else
    return protoNameOk(p);
#endif
  }

  int unitSave(JsonObjectConst in, JsonObject out, String& err) {
    AcUnit u;
    memset(&u, 0, sizeof u);
    const char* id = in["id"] | "";
    int idx = *id ? unitIndex(id) : -1;
    const char* nm = in["name"] | "";
    if (!*nm || strlen(nm) >= NAME_LEN || !isCleanText(nm, NAME_LEN - 1)) { err = "name: 1-32 characters"; return 400; }
    copyStr(u.name, sizeof u.name, nm);
    const char* p = in["protocol"] | "";
    if (!protoSupported(p)) { err = "protocol: not an AC protocol IRremoteESP8266 can send"; return 400; }
    copyStr(u.proto, sizeof u.proto, p);
    long m = -1, lo = climate::T_MIN, hi = climate::T_MAX;
    if (!in["model"].isNull() && (!jsonLong(in["model"], &m) || m < -1 || m > 99)) { err = "model: -1 to 99"; return 400; }
    if (!in["min"].isNull() && (!jsonLong(in["min"], &lo) || lo < 10 || lo > 30)) { err = "min: 10 to 30 °C"; return 400; }
    if (!in["max"].isNull() && (!jsonLong(in["max"], &hi) || hi < 16 || hi > 35 || hi <= lo)) { err = "max: 16 to 35 °C, above min"; return 400; }
    u.model = (int16_t)m;
    u.tMin = (int8_t)lo;
    u.tMax = (int8_t)hi;
    if (idx >= 0) {
      copyStr(u.id, sizeof u.id, units_[idx].id);
    } else {
      if (*id) {
        if (!idOk(id)) { err = "id: a-z, 0-9 and _, at most 16"; return 400; }
        copyStr(u.id, sizeof u.id, id);
      } else {
        makeId(nm, u.id);
        uniqueId(u.id);
      }
      if (unitIndex(u.id) >= 0 || buttonIndex(u.id) >= 0) { err = "id: taken"; return 400; }
      if (nUnits_ >= MAX_UNITS) { err = "at most 6 AC units"; return 409; }
      idx = (int)nUnits_++;
      cst_[idx] = climate::defaults();
      memset(&last_[idx], 0, sizeof(Last));
#if GW_WITH_IR
      sentOk_[idx] = false;
#endif
    }
    units_[idx] = u;
    if (cst_[idx].target < u.tMin) cst_[idx].target = u.tMin;
    if (cst_[idx].target > u.tMax) cst_[idx].target = u.tMax;
    saveUnits();
    saveStates();
    char eid[24];
    events::emitEntity(entId(u.id, eid), "added");
    out["id"] = u.id;
    out["entity"] = eid;
    return 200;
  }

  int unitDelete(const char* id, String& err) {
    int i = unitIndex(id);
    if (i < 0) { err = "unknown AC unit"; return 404; }
    char eid[24];
    events::emitEntity(entId(units_[i].id, eid), "removed");
    for (size_t k = (size_t)i; k + 1 < nUnits_; k++) {
      units_[k] = units_[k + 1];
      cst_[k] = cst_[k + 1];
      last_[k] = last_[k + 1];
#if GW_WITH_IR
      sent_[k] = sent_[k + 1];
      sentOk_[k] = sentOk_[k + 1];
#endif
    }
    nUnits_--;
    qn_ = 0;
    saveUnits();
    saveStates();
    return 200;
  }

  // A code as /config shows it (read-only): short, so a long AC state reads as its protocol and size.
  static void buttonCode(const IrCode& c, char* out, size_t cap) {
    if (c.kind == K_STATE && c.len > 24) snprintf(out, cap, "%s:state:%u bytes", c.proto, (unsigned)c.len);
    else codeText(c, out, cap);
  }

  static bool itemText(JsonVariantConst v, size_t cap, bool required, char* out, String& why) {
    if (v.isNull()) {
      if (required) { why = "required"; return false; }
      out[0] = 0;
      return true;
    }
    const char* t = v.as<const char*>();
    if (!v.is<const char*>() || strlen(t) >= cap || (*t && !isCleanText(t, cap - 1)) || (required && !*t)) {
      why = String(required ? "1-" : "0-") + (unsigned)(cap - 1) + " characters";
      return false;
    }
    copyStr(out, cap, t);
    return true;
  }

  // The "ac_units" objects of /config (PROTOCOL.md 11.5): the whole list in its new order; an item
  // with an id is that unit (its climate state kept), one without is new.
  bool unitsFromObjects(JsonArrayConst items, String& err) {
    if (items.isNull()) { err = "ac_units: a list of objects"; return false; }
    if (items.size() > MAX_UNITS) { err = "ac_units: at most 6"; return false; }
    AcUnit nu[MAX_UNITS];
    climate::State ns[MAX_UNITS];
    size_t n = 0;
    AcUnit cur[MAX_UNITS];
    size_t nc = set_.enabled ? nUnits_ : loadUnits(cur);
    if (set_.enabled) memcpy(cur, units_, sizeof(AcUnit) * nUnits_);
    climate::State cs[MAX_UNITS];
    for (size_t i = 0; i < MAX_UNITS; i++) cs[i] = set_.enabled ? cst_[i] : climate::defaults();
    if (!set_.enabled) loadStatesInto(cur, nc, cs);
    for (JsonVariantConst v : items) {
      String why, pre = String("ac_units: item ") + (unsigned)(n + 1) + ": ";
      AcUnit& u = nu[n];
      memset(&u, 0, sizeof u);
      if (!v.is<JsonObjectConst>()) { err = pre + "an object"; return false; }
      const char* id = v["id"] | "";
      int k = -1;
      if (*id) {
        for (size_t i = 0; i < nc; i++)
          if (strcmp(cur[i].id, id) == 0) k = (int)i;
        if (k < 0) { err = pre + "unknown id (a new unit has none)"; return false; }
      }
      if (!itemText(v["name"], NAME_LEN, true, u.name, why)) { err = pre + "name: " + why; return false; }
      const char* brand = v["brand"] | "";
      if (!*brand && k >= 0) brand = cur[k].proto;
      if (!protoSupported(brand)) { err = pre + "brand: not an AC protocol IRremoteESP8266 can send"; return false; }
      copyStr(u.proto, sizeof u.proto, brand);
      long m = k >= 0 ? cur[k].model : -1, lo = k >= 0 ? cur[k].tMin : climate::T_MIN, hi = k >= 0 ? cur[k].tMax : climate::T_MAX;
      if (!v["model"].isNull() && (!jsonLong(v["model"], &m) || m < -1 || m > 99)) { err = pre + "model: -1 to 99"; return false; }
      if (!v["min"].isNull() && (!jsonLong(v["min"], &lo) || lo < 10 || lo > 30)) { err = pre + "min: 10 to 30 °C"; return false; }
      if (!v["max"].isNull() && (!jsonLong(v["max"], &hi) || hi < 16 || hi > 35)) { err = pre + "max: 16 to 35 °C"; return false; }
      if (hi <= lo) { err = pre + "max: above min"; return false; }
      u.model = (int16_t)m;
      u.tMin = (int8_t)lo;
      u.tMax = (int8_t)hi;
      if (k >= 0) {
        copyStr(u.id, sizeof u.id, cur[k].id);
        ns[n] = cs[k];
      } else {
        makeId(u.name, u.id);
        char base[ID_LEN];
        copyStr(base, sizeof base, u.id);
        for (int d = 2; d < 100; d++) {
          bool taken = buttonIdTaken(u.id);
          for (size_t i = 0; i < nc && !taken; i++) taken = strcmp(cur[i].id, u.id) == 0;
          for (size_t i = 0; i < n && !taken; i++) taken = strcmp(nu[i].id, u.id) == 0;
          if (!taken) break;
          snprintf(u.id, sizeof u.id, "%.12s_%d", base, d);
        }
        ns[n] = climate::defaults();
      }
      for (size_t i = 0; i < n; i++)
        if (strcmp(nu[i].id, u.id) == 0) { err = pre + "the same unit twice"; return false; }
      if (ns[n].target < u.tMin) ns[n].target = u.tMin;
      if (ns[n].target > u.tMax) ns[n].target = u.tMax;
      n++;
    }
    if (set_.enabled) emitAll("removed");
    memcpy(units_, nu, sizeof(AcUnit) * n);
    memcpy(cst_, ns, sizeof(climate::State) * n);
    for (size_t i = 0; i < MAX_UNITS; i++) memset(&last_[i], 0, sizeof(Last));
#if GW_WITH_IR
    for (size_t i = 0; i < MAX_UNITS; i++) sentOk_[i] = false;
#endif
    nUnits_ = n;
    qn_ = 0;
    saveUnits();
    saveStates();
    if (!set_.enabled) nUnits_ = 0;   // (not kept in RAM while off)
    else emitAll("added");
    return true;
  }

  bool buttonIdTaken(const char* id) {
    bool taken = false;
    withButtons([&](IrButton* b, size_t n) {
      for (size_t i = 0; i < n; i++)
        if (strcmp(b[i].id, id) == 0) taken = true;
    });
    return taken;
  }

  // The "buttons" objects of /config (can_add false): rename, regroup, reorder, remove. Each item
  // names a learned button by its id; its code stays as learned.
  bool buttonsFromObjects(JsonArrayConst items, String& err) {
    if (items.isNull()) { err = "buttons: a list of objects"; return false; }
    if (items.size() > MAX_BUTTONS) { err = "buttons: at most 40"; return false; }
    IrButton* cur = (IrButton*)bigAlloc(sizeof(IrButton) * MAX_BUTTONS);
    IrButton* nb = (IrButton*)bigAlloc(sizeof(IrButton) * MAX_BUTTONS);
    if (!cur || !nb) { bigFree(cur); bigFree(nb); err = "no memory"; return false; }
    size_t nc = 0, n = 0;
    if (set_.enabled) { memcpy(cur, btn_, sizeof(IrButton) * nBtn_); nc = nBtn_; }
    else loadButtons(cur, &nc);
    bool ok = true;
    for (JsonVariantConst v : items) {
      String why, pre = String("buttons: item ") + (unsigned)(n + 1) + ": ";
      const char* id = v["id"] | "";
      size_t k = 0;
      while (k < nc && strcmp(cur[k].id, id) != 0) k++;
      if (!v.is<JsonObjectConst>() || k == nc) { err = pre + "not a learned button (new ones come from learning)"; ok = false; break; }
      for (size_t i = 0; ok && i < n; i++)
        if (strcmp(nb[i].id, id) == 0) { err = pre + "the same button twice"; ok = false; }
      if (!ok) break;
      nb[n] = cur[k];
      if (!v["name"].isNull() && !itemText(v["name"], NAME_LEN, true, nb[n].name, why)) { err = pre + "name: " + why; ok = false; break; }
      if (!v["remote"].isNull() && !itemText(v["remote"], GROUP_LEN, false, nb[n].remote, why)) { err = pre + "remote: " + why; ok = false; break; }
      n++;
    }
    if (ok) {
      if (set_.enabled)
        for (size_t i = 0; i < nBtn_; i++) {
          char eid[24];
          events::emitEntity(entId(btn_[i].id, eid), "removed");
        }
      ok = saveButtons(nb, n, err);
      if (ok && set_.enabled) {
        memcpy(btn_, nb, sizeof(IrButton) * n);
        if (blast_) memset(blast_, 0, sizeof(Last) * MAX_BUTTONS);
        nBtn_ = n;
        qn_ = 0;
        for (size_t i = 0; i < nBtn_; i++) {
          char eid[24];
          events::emitEntity(entId(btn_[i].id, eid), "added");
        }
      }
    }
    bigFree(cur);
    bigFree(nb);
    return ok;
  }

  bool unitIdTaken(const char* id) {
    if (set_.enabled) return unitIndex(id) >= 0;
    AcUnit tmp[MAX_UNITS];
    size_t n = loadUnits(tmp);
    for (size_t i = 0; i < n; i++)
      if (strcmp(tmp[i].id, id) == 0) return true;
    return false;
  }

  // ---- NVS ----------------------------------------------------------------------------------------------------
  void loadCfg() {
    Preferences p;
    if (!p.begin("m_ir", true)) return;
    CfgRec r;
    if (p.getBytesLength("cfg") == sizeof r && p.getBytes("cfg", &r, sizeof r) == sizeof r && r.ver == 1) {
      IrSettings s{r.enabled == 1, r.tx, r.rx, r.khz, r.report == 1};
      if (!checkIr(s)) set_ = s;
    }
    p.end();
    char buf[72];
    if (set_.enabled && (pins::problem(set_.txPin, false, MOD, buf, sizeof buf) || pins::problem(set_.rxPin, true, MOD, buf, sizeof buf))) {
      LOGW(MOD, "not started: %s", buf);
      set_.enabled = false;
    }
#if !GW_WITH_IR
    set_.enabled = false;
#endif
  }

  void saveCfg() {
    CfgRec r{1, (uint8_t)(set_.enabled ? 1 : 0), set_.txPin, set_.rxPin, set_.khz, (uint8_t)(set_.report ? 1 : 0)};
    Preferences p;
    if (!p.begin("m_ir", false)) { LOGE(MOD, "NVS open failed"); return; }
    p.putBytes("cfg", &r, sizeof r);
    p.end();
  }

  // [n] then per unit [len][record]
  static size_t loadUnits(AcUnit* out) {
    Preferences p;
    if (!p.begin("m_ir", true)) return 0;
    uint8_t buf[1 + MAX_UNITS * (1 + UNIT_BYTES_MAX)];
    size_t len = p.getBytesLength("units");
    size_t n = 0;
    if (len && len <= sizeof buf && p.getBytes("units", buf, len) == len) {
      size_t k = 1;
      for (size_t i = 0; i < buf[0] && i < MAX_UNITS && k < len; i++) {
        size_t l = buf[k++];
        if (k + l > len) break;
        if (decodeUnit(buf + k, l, &out[n])) n++;
        k += l;
      }
    }
    p.end();
    return n;
  }

  void saveUnits() {
    uint8_t buf[1 + MAX_UNITS * (1 + UNIT_BYTES_MAX)];
    size_t k = 1;
    buf[0] = (uint8_t)nUnits_;
    for (size_t i = 0; i < nUnits_; i++) {
      size_t l = encodeUnit(units_[i], buf + k + 1, sizeof buf - k - 1);
      buf[k] = (uint8_t)l;
      k += 1 + l;
    }
    Preferences p;
    if (!p.begin("m_ir", false)) return;
    p.putBytes("units", buf, k);
    p.end();
  }

  // "cst": per unit [id len][id][climate record]
  void loadStates() { loadStatesInto(units_, nUnits_, cst_); }
  static void loadStatesInto(const AcUnit* units, size_t nu, climate::State* out) {
    for (size_t i = 0; i < nu; i++) out[i] = climate::defaults();
    Preferences p;
    if (!p.begin("m_ir", true)) return;
    uint8_t buf[MAX_UNITS * (1 + ID_LEN + climate::RECORD_LEN)];
    size_t len = p.getBytesLength("cst");
    if (len && len <= sizeof buf && p.getBytes("cst", buf, len) == len) {
      for (size_t k = 0; k < len;) {
        size_t l = buf[k++];
        if (l >= ID_LEN || k + l + climate::RECORD_LEN > len) break;
        char id[ID_LEN];
        memcpy(id, buf + k, l);
        id[l] = 0;
        k += l;
        for (size_t i = 0; i < nu; i++)
          if (strcmp(units[i].id, id) == 0) {
            climate::State s;
            if (climate::decode(buf + k, climate::RECORD_LEN, &s)) {
              if (s.target < units[i].tMin) s.target = units[i].tMin;
              if (s.target > units[i].tMax) s.target = units[i].tMax;
              out[i] = s;
            }
          }
        k += climate::RECORD_LEN;
      }
    }
    p.end();
  }

  void saveStates() {
    uint8_t buf[MAX_UNITS * (1 + ID_LEN + climate::RECORD_LEN)];
    size_t k = 0;
    for (size_t i = 0; i < nUnits_; i++) {
      size_t l = strlen(units_[i].id);
      buf[k++] = (uint8_t)l;
      memcpy(buf + k, units_[i].id, l);
      k += l;
      climate::encode(cst_[i], buf + k);
      k += climate::RECORD_LEN;
    }
    Preferences p;
    if (!p.begin("m_ir", false)) return;
    if (k) p.putBytes("cst", buf, k);
    else p.remove("cst");
    p.end();
  }

  // (1.3.0) the buttons as one blob on the data partition: [len u16 LE][the encoded button] each
  static bool loadButtonsDatafs(IrButton* out, size_t* n) {
    if (!datafs::mounted()) return false;
    uint8_t* blob = (uint8_t*)bigAlloc(CODE_BUDGET_DATAFS);
    if (!blob) return false;
    size_t len = datafs::blobGet("ir", "buttons", blob, CODE_BUDGET_DATAFS);
    bool ok = len > 0;
    for (size_t at = 0; ok && at + 2 <= len && *n < MAX_BUTTONS;) {
      size_t k = (size_t)blob[at] | ((size_t)blob[at + 1] << 8);
      at += 2;
      if (!k || at + k > len) break;
      if (decodeButton(blob + at, k, &out[*n])) (*n)++;
      at += k;
    }
    bigFree(blob);
    return ok;
  }
  static bool saveButtonsDatafs(const IrButton* b, size_t n, size_t* total) {
    uint8_t* blob = (uint8_t*)bigAlloc(CODE_BUDGET_DATAFS);
    if (!blob) return false;
    static uint8_t* buf = (uint8_t*)bigAlloc(BUTTON_BYTES_MAX);   // (1.3.0, RAM) in PSRAM, not in .bss
    if (!buf) return false;
    size_t at = 0;
    bool ok = true;
    for (size_t i = 0; i < n && ok; i++) {
      size_t k = encodeButton(b[i], buf, BUTTON_BYTES_MAX);
      if (!k || at + 2 + k > CODE_BUDGET_DATAFS) { ok = false; break; }
      blob[at] = (uint8_t)k;
      blob[at + 1] = (uint8_t)(k >> 8);
      memcpy(blob + at + 2, buf, k);
      at += 2 + k;
    }
    *total = at;
    ok = ok && datafs::blobPut("ir", "buttons", blob, at);
    bigFree(blob);
    return ok;
  }

  static void loadButtons(IrButton* out, size_t* n) {
    *n = 0;
    if (loadButtonsDatafs(out, n)) return;   // (1.3.0) the data partition's copy first
    *n = 0;
    Preferences p;
    if (!p.begin("m_ir", true)) return;
    static uint8_t* buf = (uint8_t*)bigAlloc(BUTTON_BYTES_MAX);   // (1.3.0, RAM) in PSRAM, not in .bss
    if (!buf) return;
    for (size_t i = 0; i < MAX_BUTTONS; i++) {
      char key[6];
      snprintf(key, sizeof key, "b%u", (unsigned)i);
      size_t len = p.getBytesLength(key);
      if (!len || len > BUTTON_BYTES_MAX) continue;
      if (p.getBytes(key, buf, len) == len && decodeButton(buf, len, &out[*n])) (*n)++;
    }
    p.end();
  }

  // Writes b0..b(n-1) and removes the rest; refuses more than CODE_BUDGET bytes in all.
  static bool saveButtons(const IrButton* b, size_t n, String& err) {
    static uint8_t* buf = (uint8_t*)bigAlloc(BUTTON_BYTES_MAX);   // (1.3.0, RAM) in PSRAM, not in .bss
    if (!buf) { err = "no memory to save the codes"; return false; }
    size_t total = 0;
    for (size_t i = 0; i < n; i++) total += encodeButton(b[i], buf, BUTTON_BYTES_MAX);
    if (datafs::mounted()) {
      // (1.3.0) the data partition holds them all; NVS a copy only while they fit its 6 KB
      size_t used = 0;
      if (!saveButtonsDatafs(b, n, &used)) {
        err = String("the learned codes do not fit the 64 KB kept for them on the data partition: delete some first");
        return false;
      }
      if (total > CODE_BUDGET) return true;
    }
    if (total > CODE_BUDGET) {
      err = String("the learned codes would take ") + (unsigned)total + " bytes, more than the 6 KB kept for them: delete some first";
      return false;
    }
    Preferences p;
    if (!p.begin("m_ir", false)) { err = "NVS open failed"; return false; }
    bool ok = true;
    for (size_t i = 0; i < MAX_BUTTONS; i++) {
      char key[6];
      snprintf(key, sizeof key, "b%u", (unsigned)i);
      if (i < n) {
        size_t len = encodeButton(b[i], buf, BUTTON_BYTES_MAX);
        if (!len || p.putBytes(key, buf, len) != len) ok = false;
      } else if (p.isKey(key)) {
        p.remove(key);
      }
    }
    p.end();
    if (!ok) err = "NVS full: the code was not saved";
    return ok;
  }

  // fn(buttons, n): the loaded ones while on, else read from NVS for the call.
  template <typename F>
  void withButtons(F fn) {
    if (set_.enabled && btn_) { fn(btn_, nBtn_); return; }
    IrButton* tmp = (IrButton*)bigAlloc(sizeof(IrButton) * MAX_BUTTONS);
    if (!tmp) return;
    size_t n = 0;
    loadButtons(tmp, &n);
    fn(tmp, n);
    bigFree(tmp);
  }

  static void pinsOut(JsonArray a) {
    for (size_t i = 0; i < pins::count(); i++) {
      int pin;
      const char *ow, *role;
      if (!pins::at(i, &pin, &ow, &role)) break;
      JsonObject o = a.add<JsonObject>();
      o["pin"] = pin;
      o["module"] = ow;
      o["role"] = role;
    }
  }
};

}  // namespace

Module* irModule() {
  return bigStatic<Ir>();   // (1.3.0, RAM) in PSRAM, not in internal .bss
}

}  // namespace gw
