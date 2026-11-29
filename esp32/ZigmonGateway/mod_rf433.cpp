// ZIGMon ESP32 Gateway - the 433 MHz module (firmware 1.1.0, PROTOCOL.md 11.3).
//
// Radio: a CC1101 module on SPI (any band it tunes; 433.92 MHz by default), or a plain OOK pair
// (an FS1000A-style transmitter and an RXB6/SRX882-style superheterodyne receiver). Codes are
// rc-switch's (PT2262/EV1527 and the other fixed-code remotes it decodes, protocols 1-12).
//
// Entities (only while the module is on; it is off by default, PROTOCOL.md 11.1):
//   rf433.<id>  button         a learned code, sent by "press" (a doorbell, a gate);
//               switch         an on/off pair (a remote socket); the state is assumed: the last
//                              code sent, or received from its own remote;
//               binary_sensor  a code a sensor sends (PIR, door contact, doorbell button): true
//                              for its hold time (5 s by default) after the code.
// Every new code received is also an rf_received event (PROTOCOL.md 11.5), with the learned
// entry's name when it matches one ("report received codes", on by default).
//
// Threading: as the ir module: state under the gateway lock, the radio from the loop task only.
// NVS (namespace m_rf433): "cfg" the settings, "e0".."e31" the learned entries, "sw" the
// switches' assumed states.
#include "mod_rf433.h"

#include <Preferences.h>

#include "core_board.h"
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

#if GW_WITH_RF433
#include <ELECHOUSE_CC1101_SRC_DRV.h>
#include <RCSwitch.h>
#endif

namespace gw {
namespace {

using namespace irrf;

const char* const MOD = "rf433";
const size_t MAX_ENTRIES = 32;
const size_t N_CAPT = 12;
const size_t QUEUE = 6;
const uint32_t LEARN_MS = 5UL * 60 * 1000;
const uint32_t ECHO_MS = 300;

struct CfgRec {
  uint8_t ver;          // 1
  uint8_t enabled, radio;
  int8_t sck, miso, mosi, csn, gdo0, gdo2, tx, rx;
  uint8_t repeat, report;
  uint32_t freqKhz;
};

struct Capture {
  uint32_t n;           // 1, 2, ... (0 = empty)
  uint32_t at;          // Unix s, the last time it came
  RfCode code;
  uint16_t count;       // how many presses
  char match[NAME_LEN];
};

struct Work {
  uint8_t entry;        // index, or 0xFF for a capture
  bool off;             // a switch's off code
  uint32_t capture;
  char job[12];
};

#if GW_WITH_RF433
RCSwitch g_rc;
#endif

class Rf : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "433 MHz"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "radio"; }
  bool enabled() const override { return set_.enabled; }
  bool ownsSwitch() const override { return true; }   // its settings carry "enabled" (core_module.h)
  const char* description() const override {
    // (Ethernet) a board without a free GPIO header says so (core_board.h)
    static char d[160];
    if (!d[0]) snprintf(d, sizeof d, "Remote sockets, doorbells and sensors on 433 MHz: sends and learns codes%s", board::gpioNote());
    return d;
  }

  void begin() override {
    set_ = rfDefaults();
    loadCfg();
    if (set_.enabled) bringUp(false);
    LOGI(MOD, "%s; %s, %lu kHz", set_.enabled ? "on" : "off (the default)", set_.radio == R_CC1101 ? "CC1101" : "OOK pair",
         (unsigned long)set_.freqKhz);
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    applyHw();
    pollReceive(now);
    runWork();
    Guard g;
    if (!set_.enabled || !ent_) return;
    char eid[28];
    for (size_t i = 0; i < nEnt_; i++)
      if (ent_[i].kind == RK_SENSOR && hold_[i].expired(now)) events::emitEntity(entId(ent_[i].id, eid), "state");
    if (deb_.due(now)) {
      saveSwitches();
      deb_.saved(now);
    }
    if (learning_ && now - learnStart_ >= LEARN_MS) learning_ = false;
  }

  // ---- entities --------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    if (!set_.enabled) return;
    char eid[28];
    for (size_t i = 0; i < nEnt_; i++) {
      const RfEntry& e = ent_[i];
      const char* type = e.kind == RK_SWITCH ? "switch" : e.kind == RK_SENSOR ? "binary_sensor" : "button";
      JsonObject o = entityOut(out, entId(e.id, eid), MOD, type, e.name);
      JsonArray a = o["actions"].to<JsonArray>();
      if (e.kind == RK_SWITCH) { a.add("on"); a.add("off"); }
      else if (e.kind == RK_BUTTON) a.add("press");
      JsonArray at = o["attrs"].to<JsonArray>();
      attrOut(at, "code", "Code", "string", nullptr);
      if (e.kind == RK_SENSOR) {
        attrOut(at, "last_seen", "Last seen", "number", nullptr);
        attrOut(at, "hold", "Hold", "number", "s");
      }
      if (e.kind == RK_SWITCH) attrOut(at, "assumed", "Assumed", "bool", nullptr);
      o["confirm"].to<JsonArray>();
    }
  }

  void state(JsonObject out) override {
    if (!set_.enabled) return;
    char eid[28];
    for (size_t i = 0; i < nEnt_; i++) entState(i, out[entId(ent_[i].id, eid)].to<JsonObject>());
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
    const RfEntry& e = ent_[i];
    if (e.kind == RK_SENSOR) return CommandResult::fail(400, "a sensor has no actions");
    bool off = false;
    if (e.kind == RK_BUTTON) {
      if (strcmp(action, "press") != 0) return CommandResult::fail(400, "unknown action (press)");
    } else if (strcmp(action, "on") == 0 || strcmp(action, "off") == 0) {
      off = action[1] == 'f';
    } else {
      return CommandResult::fail(400, "unknown action (on, off)");
    }
    if (!canSend()) return CommandResult::fail(409, "no transmitter set (rf433 settings)");
    return queue(eid, action, (uint8_t)i, off, 0);
  }

  void overview(JsonObject out) override {
    if (!set_.enabled) {
      out["text"] = "Off";
      out["level"] = "info";
      return;
    }
    char t[80];
    if (problem_[0]) snprintf(t, sizeof t, "%s", problem_);
    else snprintf(t, sizeof t, "%s, %.2f MHz: %u code%s%s", set_.radio == R_CC1101 ? "CC1101" : "OOK pair",
                  set_.freqKhz / 1000.0, (unsigned)nEnt_, nEnt_ == 1 ? "" : "s", learning_ ? ", learning" : "");
    out["text"] = t;
    out["level"] = problem_[0] ? "crit" : "ok";
  }

  // ---- settings ----------------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    fieldOut(f, "enabled", "Enabled", "bool", "Off by default. Off: no pins are touched, no radio, no entities.");
    JsonObject r = fieldOut(f, "radio", "Radio", "select",
                            "A CC1101 module on SPI (receives and sends, any frequency it tunes), or a plain OOK "
                            "transmitter/receiver pair for 433.92 MHz.");
    JsonArray ro = r["options"].to<JsonArray>();
    optionOut(ro, "cc1101", "CC1101 (SPI)");
    optionOut(ro, "ook", "Plain OOK pair");
    pinField(f, "sck", "CC1101 SCK", "S3: 12");
    pinField(f, "miso", "CC1101 MISO (SO)", "S3: 13");
    pinField(f, "mosi", "CC1101 MOSI (SI)", "S3: 11");
    pinField(f, "csn", "CC1101 CSN", "S3: 10");
    pinField(f, "gdo0", "CC1101 GDO0", "The data line: sends, and receives too unless GDO2 is set. S3: 6");
    pinField(f, "gdo2", "CC1101 GDO2", "Optional: a separate receive line. S3: 7, -1 = none");
    pinField(f, "tx_pin", "Transmitter DATA", "The OOK transmitter's DATA (FS1000A and the like). -1 = none");
    pinField(f, "rx_pin", "Receiver DATA", "The OOK receiver's DATA (RXB6, SRX882; a 5 V receiver needs a divider). -1 = none");
    JsonObject fq = fieldOut(f, "freq_khz", "Frequency", "number",
                             "In kHz: 433920 = 433.92 MHz. The CC1101 tunes 300-348, 387-464 and 779-928 MHz; a plain "
                             "OOK pair is fixed by its hardware (this is just a note then).");
    fq["min"] = 300000; fq["max"] = 928000; fq["unit"] = "kHz";
    JsonObject rp = fieldOut(f, "repeat", "Repeats per send", "number",
                             "rc-switch sends each code this many times (most sockets want 5-10).");
    rp["min"] = 1; rp["max"] = 30;
    fieldOut(f, "report", "Report received codes", "bool", "Every new code received becomes an rf_received event.");
    // (1.1.0, PROTOCOL.md 11.5) the learned codes as an "objects" field: new ones come from learning
    JsonObject cl = fieldOut(f, "codes", "Learned codes", "objects",
                             "Codes learned on the gateway (433 MHz page, Learn): a button, a switch (an on/off pair) "
                             "or a sensor (true for its hold time after the code). Rename, set the hold or remove them here.");
    cl["item_label"] = "code"; cl["max_items"] = (int)MAX_ENTRIES; cl["can_add"] = false; cl["web"] = false;
    JsonArray it = cl["item_fields"].to<JsonArray>();
    JsonObject x = it.add<JsonObject>();
    x["key"] = "id"; x["label"] = "ID"; x["type"] = "text"; x["readonly"] = true;
    x = it.add<JsonObject>();
    x["key"] = "name"; x["label"] = "Name"; x["type"] = "text"; x["max_len"] = (int)NAME_LEN - 1;
    x = it.add<JsonObject>();
    x["key"] = "kind"; x["label"] = "Kind"; x["type"] = "select"; x["readonly"] = true;
    JsonArray ko = x["options"].to<JsonArray>();
    optionOut(ko, "button", "Button");
    optionOut(ko, "switch", "Switch (on/off pair)");
    optionOut(ko, "sensor", "Sensor");
    x = it.add<JsonObject>();
    x["key"] = "code"; x["label"] = "Code"; x["type"] = "text"; x["readonly"] = true;
    x = it.add<JsonObject>();
    x["key"] = "hold_s"; x["label"] = "Hold"; x["type"] = "number"; x["min"] = 0; x["max"] = (int)HOLD_MAX_S; x["unit"] = "s";
    x["help"] = "A sensor: true this long after its code (0 for a button or a switch)";
  }

  void settingsGet(JsonObject v) override {
    v["enabled"] = set_.enabled;
    v["radio"] = radioName(set_.radio);
    v["sck"] = set_.sck;
    v["miso"] = set_.miso;
    v["mosi"] = set_.mosi;
    v["csn"] = set_.csn;
    v["gdo0"] = set_.gdo0;
    v["gdo2"] = set_.gdo2;
    v["tx_pin"] = set_.txPin;
    v["rx_pin"] = set_.rxPin;
    v["freq_khz"] = set_.freqKhz;
    v["repeat"] = set_.repeat;
    v["report"] = set_.report;
    JsonArray cl = v["codes"].to<JsonArray>();
    withEntries([&](RfEntry* e, size_t n) {
      char a[24], b[24], code[52];
      for (size_t i = 0; i < n; i++) {
        JsonObject o = cl.add<JsonObject>();
        o["id"] = e[i].id;
        o["name"] = e[i].name;
        o["kind"] = rfKindName(e[i].kind);
        rfText(e[i].on, a, sizeof a);
        if (e[i].kind == RK_SWITCH) {
          rfText(e[i].off, b, sizeof b);
          snprintf(code, sizeof code, "%s / %s", a, b);
          o["code"] = code;
        } else {
          o["code"] = a;
        }
        o["hold_s"] = e[i].kind == RK_SENSOR ? e[i].holdS : 0;
      }
    });
    v["learning"] = learning_;
    v["radio_ok"] = set_.enabled && radioUp_;
    v["radio_problem"] = problem_;
    {   // (1.3.0) a board without a free GPIO header: why the web UI's switch waits for the pins
      int8_t ps[8];
      const char* rs[8];
      bool ins[8];
      size_t np = rfPins(set_, ps, rs, ins);
      bool any = false;
      for (size_t i = 0; i < np; i++) any = any || ps[i] >= 0;
      const char* gp = board::gpioProblem(any);
      v["gpio_problem"] = gp ? gp : "";
    }
#if GW_WITH_RF433
    v["library"] = true;
#else
    v["library"] = false;
#endif
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    RfSettings s = set_;
    long x;
    bool bv;
    if (!in["enabled"].isNull()) {
      if (!jsonBool(in["enabled"], &bv)) { err = "enabled: true or false"; return false; }
      s.enabled = bv;
    }
    if (!in["radio"].isNull()) {
      int r = parseRadio(in["radio"].as<const char*>());
      if (r < 0) { err = "radio: cc1101 or ook"; return false; }
      s.radio = (uint8_t)r;
    }
    struct { const char* key; int8_t* dst; } pinKeys[] = {{"sck", &s.sck}, {"miso", &s.miso}, {"mosi", &s.mosi},
                                                          {"csn", &s.csn}, {"gdo0", &s.gdo0}, {"gdo2", &s.gdo2},
                                                          {"tx_pin", &s.txPin}, {"rx_pin", &s.rxPin}};
    for (auto& k : pinKeys) {
      if (in[k.key].isNull()) continue;
      if (!jsonLong(in[k.key], &x) || x < -1 || x > 48) { err = String(k.key) + ": -1 to 48"; return false; }
      *k.dst = (int8_t)x;
    }
    if (!in["freq_khz"].isNull()) {
      if (!jsonLong(in["freq_khz"], &x) || x < 300000 || x > 928000) { err = "freq_khz: 300000 to 928000 (kHz)"; return false; }
      s.freqKhz = (uint32_t)x;
    }
    if (!in["repeat"].isNull()) {
      if (!jsonLong(in["repeat"], &x) || x < 1 || x > 30) { err = "repeat: 1 to 30"; return false; }
      s.repeat = (uint8_t)x;
    }
    if (!in["report"].isNull()) {
      if (!jsonBool(in["report"], &bv)) { err = "report: true or false"; return false; }
      s.report = bv;
    }
    char buf[80];
    const char* why = checkRf(s, buf, sizeof buf);
    if (why) { err = why; return false; }
    // (Ethernet) no free GPIO header: only once a pin is set (to a pad a wire was soldered to)
    if (s.enabled && !set_.enabled) {
      int8_t ps[8];
      const char* rs[8];
      bool ins[8];
      size_t np = rfPins(s, ps, rs, ins);
      bool any = false;
      for (size_t i = 0; i < np; i++) any = any || ps[i] >= 0;
      if ((why = board::gpioProblem(any))) {
        err = String("enabled: ") + why;
        return false;
      }
    }
#if !GW_WITH_RF433
    if (s.enabled) { err = "enabled: this firmware was built without rc-switch (GW_WITH_RF433 0)"; return false; }
#endif
    if (s.enabled && !pinsFree(s, err)) return false;
    if (!in["codes"].isNull() && !entriesFromObjects(in["codes"].as<JsonArrayConst>(), err)) return false;
    bool was = set_.enabled;
    bool radioChanged = memcmp(&s, &set_, sizeof s) != 0;
    set_ = s;
    saveCfg();
    if (s.enabled && !was) {
      bringUp(true);
      LOGI(MOD, "switched on");
    } else if (!s.enabled && was) {
      takeDown();
      LOGI(MOD, "switched off");
    } else if (s.enabled && radioChanged) {
      claimPins();
      hwDirty_ = true;
      emitAll("state");
    }
    return true;
  }

  void itemsGet(JsonArray items) override {
    char eid[28], a[24], b[24];
    for (size_t i = 0; i < nEnt_; i++) {
      const RfEntry& e = ent_[i];
      JsonObject o = items.add<JsonObject>();
      o["kind"] = rfKindName(e.kind);
      o["id"] = e.id;
      o["name"] = e.name;
      rfText(e.on, a, sizeof a);
      o["code"] = a;
      if (e.kind == RK_SWITCH) {
        rfText(e.off, b, sizeof b);
        o["off_code"] = b;
      }
      if (e.kind == RK_SENSOR) o["hold"] = e.holdS;
      o["entity"] = entId(e.id, eid);
    }
  }

  // ---- web calls ----------------------------------------------------------------------------------------
  // GET x/learn; POST x/learn {on,clear}         learning and the captures
  // POST x/save {capture,kind,name,id?,off,hold} a capture as a button, switch (off: the off capture) or sensor
  // POST x/test {capture} | {entity,off}          send it once
  // POST x/entry {id,name,hold}, x/entry_delete {id}
  // GET  x/pins                                   the pin registry
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (strcmp(nm, "pins") == 0) {
      JsonArray a = out["pins"].to<JsonArray>();
      for (size_t i = 0; i < pins::count(); i++) {
        int pin;
        const char *ow, *role;
        if (!pins::at(i, &pin, &ow, &role)) break;
        JsonObject o = a.add<JsonObject>();
        o["pin"] = pin;
        o["module"] = ow;
        o["role"] = role;
      }
      return 200;
    }
    if (!post && strcmp(nm, "learn") != 0) { err = "POST"; return 405; }
    if (!set_.enabled) { err = "the module is off: switch it on first"; return 409; }
    if (strcmp(nm, "learn") == 0) {
      if (post) {
        bool on = in["on"] | true;
        if (on && !canReceive()) { err = "no receiver set"; return 409; }
        learning_ = on;
        learnStart_ = (uint32_t)millis();
        if (in["clear"].is<bool>() && in["clear"].as<bool>()) memset(capt_, 0, sizeof(Capture) * N_CAPT);
      }
      learnOut(out);
      return 200;
    }
    if (strcmp(nm, "save") == 0) return captureSave(in, out, err);
    if (strcmp(nm, "entry") == 0) return entryEdit(in, err);
    if (strcmp(nm, "entry_delete") == 0) return entryDelete(in["id"].as<const char*>(), err);
    if (strcmp(nm, "test") == 0) {
      if (!canSend()) { err = "no transmitter set"; return 409; }
      CommandResult r = CommandResult::fail(400, "capture or entity");
      if (!in["capture"].isNull()) {
        uint32_t n = in["capture"] | 0u;
        if (!capture(n)) { err = "no such capture"; return 404; }
        r = queue("rf433.learn", "test", 0xFF, false, n);
      } else if (in["entity"].is<const char*>()) {
        int i = entOf(in["entity"].as<const char*>());
        if (i < 0) { err = "unknown entity"; return 404; }
        bool off = in["off"] | false;
        r = queue(in["entity"].as<const char*>(), off ? "off" : ent_[i].kind == RK_SWITCH ? "on" : "press", (uint8_t)i, off, 0);
      }
      if (r.status != 202) { err = r.error; return r.status; }
      out["job"] = r.job;
      return 202;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI --------------------------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("rf433 info                      on/off, radio, pins, learned codes");
    p.println("rf433 on|off                    switch the module on or off (off is the default)");
    p.println("rf433 learn [stop]              show the codes received for 5 min");
    p.println("rf433 send <p:bits:value[:us]>  send a code once (e.g. 1:24:5393:350)");
    p.println("rf433 add <line>                add a code: id | name | button|switch|sensor | code ...");
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argc >= 2 ? argv[1] : "info";
    if (strcmp(sub, "info") == 0) {
      p.printf("rf433: %s, %s, %lu kHz, repeat %u%s%s\n", set_.enabled ? "on" : "off", set_.radio == R_CC1101 ? "CC1101" : "OOK pair",
               (unsigned long)set_.freqKhz, set_.repeat, problem_[0] ? ", " : "", problem_);
      if (set_.radio == R_CC1101)
        p.printf("  SCK %d MISO %d MOSI %d CSN %d GDO0 %d GDO2 %d\n", set_.sck, set_.miso, set_.mosi, set_.csn, set_.gdo0, set_.gdo2);
      else
        p.printf("  transmitter %d, receiver %d\n", set_.txPin, set_.rxPin);
      char line[160];
      for (size_t i = 0; i < nEnt_; i++) { rfLine(ent_[i], line, sizeof line); p.printf("  %s\n", line); }
      return true;
    }
    if ((strcmp(sub, "on") == 0 || strcmp(sub, "off") == 0) && argc == 2) {
      JsonDocument d(jsonAlloc());
      d["enabled"] = strcmp(sub, "on") == 0;
      String err;
      if (!settingsSet(d.as<JsonObjectConst>(), err)) p.println(err);
      else cliCommand(p, 1, argv);
      return true;
    }
    if (strcmp(sub, "learn") == 0) {
      if (!set_.enabled || !canReceive()) { p.println("switch it on and set a receiver first"); return true; }
      learning_ = !(argc == 3 && strcmp(argv[2], "stop") == 0);
      cliLearn_ = learning_;
      learnStart_ = (uint32_t)millis();
      p.println(learning_ ? "learning: press the remote's buttons (5 min)" : "learning stopped");
      return true;
    }
    if (strcmp(sub, "send") == 0 && argc == 3) {
      RfCode c;
      const char* why = nullptr;
      if (!rfParse(argv[2], &c, &why)) { p.println(why); return true; }
      if (!set_.enabled || !canSend()) { p.println("switch it on and set a transmitter first"); return true; }
      if (qn_ >= QUEUE) { p.println("busy"); return true; }
      Capture& cap = capt_[N_CAPT - 1];   // sent from a scratch capture slot
      memset(&cap, 0, sizeof cap);
      cap.n = 0xFFFFFFFFu;
      cap.code = c;
      CommandResult r = queue("rf433.learn", "test", 0xFF, false, cap.n);
      p.println(r.status == 202 ? "sending" : r.error.c_str());
      return true;
    }
    if (strcmp(sub, "add") == 0 && argc >= 3) {
      if (!set_.enabled) { p.println("switch it on first: rf433 on"); return true; }
      String line;
      for (int i = 2; i < argc; i++) { if (i > 2) line += " "; line += argv[i]; }
      RfEntry e;
      const char* why = nullptr;
      String err;
      if (!parseRfLine(line.c_str(), &e, &why)) { p.println(why); return true; }
      if (!addEntry(e, err)) p.println(err);
      else p.printf("added rf433.%s\n", e.id);
      return true;
    }
    return false;
  }

 private:
  RfSettings set_;
  RfEntry* ent_ = nullptr;      // MAX_ENTRIES, while on
  Hold* hold_ = nullptr;
  Last* last_ = nullptr;
  uint32_t* seen_ = nullptr;    // Unix s of the last code from each entry
  bool sw_[MAX_ENTRIES] = {false};
  size_t nEnt_ = 0;
  Capture* capt_ = nullptr;
  uint32_t captN_ = 0;
  Work q_[QUEUE];
  size_t qn_ = 0;
  bool learning_ = false, cliLearn_ = false;
  uint32_t learnStart_ = 0, sentAt_ = 0;
  bool hwDirty_ = true;
  bool radioUp_ = false;
  char problem_[56] = "";
  led::SaveDebounce deb_;
  Repeat rep_;
#if GW_WITH_RF433
  RfSettings hw_ = rfDefaults();  // what the radio was started with (loop task)
  bool hwOn_ = false;
#endif

  static const char* entId(const char* item, char out[28]) {
    snprintf(out, 28, "rf433.%s", item);
    return out;
  }

  int entOf(const char* eid) const {
    if (!set_.enabled || !eid || strncmp(eid, "rf433.", 6) != 0) return -1;
    for (size_t i = 0; i < nEnt_; i++)
      if (strcmp(ent_[i].id, eid + 6) == 0) return (int)i;
    return -1;
  }
  int indexOf(const char* id) const {
    for (size_t i = 0; id && i < nEnt_; i++)
      if (strcmp(ent_[i].id, id) == 0) return (int)i;
    return -1;
  }

  bool canSend() const { return set_.radio == R_CC1101 ? set_.gdo0 >= 0 : set_.txPin >= 0; }
  bool canReceive() const { return set_.radio == R_CC1101 ? set_.gdo0 >= 0 : set_.rxPin >= 0; }

  static void pinField(JsonArray f, const char* key, const char* label, const char* help) {
    JsonObject o = fieldOut(f, key, label, "number", help);
    o["min"] = -1;
    o["max"] = 48;
  }

  static bool busLine(const RfSettings& s, const char* role) {
    return s.radio == R_CC1101 && (!strcmp(role, "SCK") || !strcmp(role, "MISO") || !strcmp(role, "MOSI"));
  }

  bool pinsFree(const RfSettings& s, String& err) {
    int8_t p[8];
    const char* r[8];
    bool in[8];
    size_t n = rfPins(s, p, r, in);
    char buf[80];
    for (size_t i = 0; i < n; i++) {
      // (1.2.0) the CC1101's SCK/MISO/MOSI may be shared with another SPI radio (lightremote)
      const char* why = pins::problem(p[i], in[i], MOD, buf, sizeof buf, busLine(s, r[i]) ? r[i] : nullptr);
      if (why) {
        err = String(r[i]) + ": " + why;
        return false;
      }
    }
    return true;
  }

  void claimPins() {
    int8_t p[8];
    const char* r[8];
    bool in[8];
    size_t n = rfPins(set_, p, r, in);
    pins::Claim c[8];
    for (size_t i = 0; i < n; i++) c[i] = pins::Claim{p[i], in[i], r[i], busLine(set_, r[i])};
    pins::set(MOD, c, n);
  }

  void entState(size_t i, JsonObject st) {
    const RfEntry& e = ent_[i];
    uint32_t now = (uint32_t)millis();
    st["available"] = e.kind == RK_SENSOR ? canReceive() && radioUp_ : canSend() && radioUp_;
    if (e.kind == RK_SWITCH) st["value"] = sw_[i] ? "on" : "off";
    else if (e.kind == RK_SENSOR) st["value"] = hold_[i].on(now);
    else st["value"] = nullptr;
    st["busy"] = false;
    JsonObject a = st["attrs"].to<JsonObject>();
    char t[24];
    rfText(e.on, t, sizeof t);
    a["code"] = t;
    if (e.kind == RK_SENSOR) {
      a["last_seen"] = seen_[i];
      a["hold"] = e.holdS;
    }
    if (e.kind == RK_SWITCH) a["assumed"] = true;
    last_[i].put(st);
  }

  CommandResult queue(const char* eid, const char* action, uint8_t entry, bool off, uint32_t capture) {
    if (qn_ >= QUEUE) return CommandResult::fail(409, "busy: codes are waiting to be sent");
    Work& w = q_[qn_++];
    w.entry = entry;
    w.off = off;
    w.capture = capture;
    jobs::create(eid, action, w.job);
    return CommandResult::accepted(w.job);
  }

  void emitAll(const char* what) {
    char eid[28];
    for (size_t i = 0; i < nEnt_; i++) events::emitEntity(entId(ent_[i].id, eid), what);
  }

  // ---- on / off ------------------------------------------------------------------------------------------
  void bringUp(bool announce) {
    ent_ = (RfEntry*)bigAlloc(sizeof(RfEntry) * MAX_ENTRIES);
    hold_ = (Hold*)bigAlloc(sizeof(Hold) * MAX_ENTRIES);
    last_ = (Last*)bigAlloc(sizeof(Last) * MAX_ENTRIES);
    seen_ = (uint32_t*)bigAlloc(sizeof(uint32_t) * MAX_ENTRIES);
    capt_ = (Capture*)bigAlloc(sizeof(Capture) * N_CAPT);
    if (!ent_ || !hold_ || !last_ || !seen_ || !capt_) {
      LOGE(MOD, "no memory");
      freeAll();
      set_.enabled = false;
      return;
    }
    for (size_t i = 0; i < MAX_ENTRIES; i++) hold_[i] = Hold();
    nEnt_ = loadEntries(ent_);
    loadSwitches();
    claimPins();
    hwDirty_ = true;
    if (announce) emitAll("added");
  }

  void takeDown() {
    emitAll("removed");
    saveSwitches();
    pins::clear(MOD);
    nEnt_ = 0;
    qn_ = 0;
    learning_ = false;
    freeAll();
    hwDirty_ = true;
  }

  void freeAll() {
    bigFree(ent_);
    bigFree(hold_);
    bigFree(last_);
    bigFree(seen_);
    bigFree(capt_);
    ent_ = nullptr;
    hold_ = nullptr;
    last_ = nullptr;
    seen_ = nullptr;
    capt_ = nullptr;
    nEnt_ = 0;
  }

  // ---- the radio (loop task) -----------------------------------------------------------------------------
  void applyHw() {
    RfSettings want;
    {
      Guard g;
      if (!hwDirty_) return;
      hwDirty_ = false;
      want = set_;
    }
#if GW_WITH_RF433
    if (hwOn_) {
      g_rc.disableReceive();
      g_rc.disableTransmit();
      if (hw_.radio == R_CC1101) ELECHOUSE_cc1101.goSleep();
      int8_t p[8];
      const char* r[8];
      bool in[8];
      size_t n = rfPins(hw_, p, r, in);
      for (size_t i = 0; i < n; i++)
        if (p[i] >= 0) pinMode((uint8_t)p[i], INPUT);
      hwOn_ = false;
    }
    char problem[56] = "";
    bool up = false;
    if (want.enabled) {
      hw_ = want;
      if (want.radio == R_CC1101) {
        ELECHOUSE_cc1101.setSpiPin((byte)want.sck, (byte)want.miso, (byte)want.mosi, (byte)want.csn);
        if (want.gdo2 >= 0) ELECHOUSE_cc1101.setGDO((byte)want.gdo0, (byte)want.gdo2);
        else ELECHOUSE_cc1101.setGDO0((byte)want.gdo0);
        if (!ELECHOUSE_cc1101.getCC1101()) {
          copyStr(problem, sizeof problem, "CC1101 not found: check the SPI wiring and 3.3 V");
        } else {
          ELECHOUSE_cc1101.Init();
          ELECHOUSE_cc1101.setCCMode(0);       // asynchronous serial: rc-switch drives GDO0
          ELECHOUSE_cc1101.setModulation(2);   // ASK/OOK
          ELECHOUSE_cc1101.setMHZ(want.freqKhz / 1000.0f);
          ELECHOUSE_cc1101.setPA(10);
          int rx = want.gdo2 >= 0 ? want.gdo2 : want.gdo0;
          g_rc.enableReceive(digitalPinToInterrupt(rx));
          ELECHOUSE_cc1101.SetRx();
          up = true;
        }
      } else {
        if (want.txPin >= 0) g_rc.enableTransmit(want.txPin);
        if (want.rxPin >= 0) g_rc.enableReceive(digitalPinToInterrupt(want.rxPin));
        up = true;
      }
      hwOn_ = true;
      LOGI(MOD, "radio %s: %s", radioName(want.radio), up ? "up" : problem);
    }
    Guard g;
    radioUp_ = up;
    copyStr(problem_, sizeof problem_, problem);
    if (set_.enabled) emitAll("state");
#else
    (void)want;
#endif
  }

  void pollReceive(uint32_t now) {
#if GW_WITH_RF433
    if (!hwOn_ || !g_rc.available()) return;
    RfCode c;
    c.value = (uint32_t)g_rc.getReceivedValue();
    c.bits = (uint8_t)g_rc.getReceivedBitlength();
    c.pulse = (uint16_t)g_rc.getReceivedDelay();
    c.proto = (uint8_t)g_rc.getReceivedProtocol();
    g_rc.resetAvailable();
    if (c.bits == 0 || !rfValid(c, nullptr)) return;   // 0 bits: an encoding rc-switch does not know
    Guard g;
    if (now - sentAt_ < ECHO_MS) return;
    onCode(c, now);
#else
    (void)now;
#endif
  }

  // Under the lock.
  void onCode(const RfCode& c, uint32_t now) {
    if (!set_.enabled || !ent_) return;
    bool fresh = rep_.fresh(rfKey(c), now, Repeat::GAP_MS);
    size_t i = 0;
    Hit hit = match(ent_, nEnt_, c, &i);
    char eid[28];
    if (hit != H_NONE) {
      entId(ent_[i].id, eid);
      seen_[i] = nowUnix();
      if (hit == H_SENSOR) {
        bool was = hold_[i].on(now);
        hold_[i].trigger(now, (uint32_t)ent_[i].holdS * 1000u);
        if (!was) events::emitEntity(eid, "state");
      } else if ((hit == H_ON || hit == H_OFF) && sw_[i] != (hit == H_ON)) {
        sw_[i] = hit == H_ON;            // its own remote was pressed: assume it
        deb_.changed();
        events::emitEntity(eid, "state");
      }
    }
    if (!fresh) {
      if (learning_ && capt_[0].n && rfSame(capt_[0].code, c)) capt_[0].at = nowUnix();
      return;
    }
    if (learning_) {
      if (capt_[0].n && rfSame(capt_[0].code, c)) {
        capt_[0].count++;
        capt_[0].at = nowUnix();
      } else {
        memmove(capt_ + 1, capt_, sizeof(Capture) * (N_CAPT - 1));
        Capture& k = capt_[0];
        memset(&k, 0, sizeof k);
        k.n = ++captN_;
        k.at = nowUnix();
        k.code = c;
        k.count = 1;
        if (hit != H_NONE) copyStr(k.match, sizeof k.match, ent_[i].name);
      }
      if (cliLearn_) {
        char t[24];
        rfText(c, t, sizeof t);
        Serial.printf("433 #%lu: %s%s%s\n", (unsigned long)capt_[0].n, t, hit != H_NONE ? " = " : "", hit != H_NONE ? ent_[i].name : "");
      }
    }
    if (set_.report) {
      JsonDocument d(jsonAlloc());
      d["module"] = MOD;
      JsonObject co = d["code"].to<JsonObject>();
      char t[24];
      snprintf(t, sizeof t, "%u", (unsigned)c.proto);
      co["protocol"] = t;
      co["bits"] = c.bits;
      snprintf(t, sizeof t, "%lu", (unsigned long)c.value);
      co["value"] = t;
      co["pulse"] = c.pulse;
      if (hit != H_NONE) {
        co["name"] = ent_[i].name;
        if (hit == H_SENSOR) d["sensor"] = eid;
        else if (hit == H_BUTTON) d["button"] = eid;
        else {
          d["switch"] = eid;                       // additive: its own remote switched it
          d["switched"] = hit == H_ON ? "on" : "off";
        }
      }
      String json;
      serializeJson(d, json);
      events::emitGateway("rf_received", json.c_str());
    }
  }

  void runWork() {
#if GW_WITH_RF433
    Work w;
    RfCode code;
    RfSettings hs;
    {
      Guard g;
      if (!qn_ || !set_.enabled || !ent_) return;
      w = q_[0];
      if (w.entry != 0xFF && w.entry < nEnt_) {
        code = w.off ? ent_[w.entry].off : ent_[w.entry].on;
      } else if (w.entry == 0xFF && capture(w.capture)) {
        code = capture(w.capture)->code;
      } else {
        w.entry = 0xFE;   // gone
      }
      hs = set_;
      jobs::started(w.job);
    }
    bool ok = false;
    char msg[48] = "gone";
    if (w.entry != 0xFE && hwOn_ && radioUp_) {
      bool shared = hs.radio == R_CC1101 && hs.gdo2 < 0;
      if (hs.radio == R_CC1101) {
        if (shared) g_rc.disableReceive();
        g_rc.enableTransmit(hs.gdo0);
        ELECHOUSE_cc1101.SetTx();
      }
      g_rc.setProtocol(code.proto, code.pulse);
      g_rc.setRepeatTransmit(hs.repeat);
      g_rc.send(code.value, code.bits);
      if (hs.radio == R_CC1101) {
        g_rc.disableTransmit();
        ELECHOUSE_cc1101.SetRx();
        if (shared) g_rc.enableReceive(digitalPinToInterrupt(hs.gdo0));
      }
      ok = true;
      char t[24];
      rfText(code, t, sizeof t);
      snprintf(msg, sizeof msg, "sent %s x%u", t, hs.repeat);
    } else if (w.entry != 0xFE) {
      copyStr(msg, sizeof msg, problem_[0] ? problem_ : "the radio is not up");
    }
    Guard g;
    sentAt_ = (uint32_t)millis();
    if (qn_) {
      memmove(q_, q_ + 1, sizeof(Work) * (qn_ - 1));
      qn_--;
    }
    if (w.entry < nEnt_ && ent_) {
      if (ok && ent_[w.entry].kind == RK_SWITCH && sw_[w.entry] != !w.off) {
        sw_[w.entry] = !w.off;
        deb_.changed();
      }
      last_[w.entry].set(ent_[w.entry].kind == RK_SWITCH ? (w.off ? "off" : "on") : "press", ok, msg);
    }
    jobs::finish(w.job, ok, msg);
#else
    Guard g;
    while (qn_) {
      qn_--;
      jobs::finish(q_[qn_].job, false, "built without rc-switch");
    }
#endif
  }

  // ---- learning ------------------------------------------------------------------------------------------
  const Capture* capture(uint32_t n) const {
    for (size_t i = 0; capt_ && n && i < N_CAPT; i++)
      if (capt_[i].n == n) return &capt_[i];
    return nullptr;
  }

  void learnOut(JsonObject out) {
    uint32_t now = (uint32_t)millis();
    out["learning"] = learning_;
    out["left_s"] = learning_ ? (LEARN_MS - (now - learnStart_)) / 1000 : 0;
    out["radio_ok"] = radioUp_;
    out["radio_problem"] = problem_;
    JsonArray a = out["captures"].to<JsonArray>();
    for (size_t i = 0; capt_ && i < N_CAPT; i++) {
      const Capture& c = capt_[i];
      if (!c.n || c.n == 0xFFFFFFFFu) continue;
      JsonObject o = a.add<JsonObject>();
      o["n"] = c.n;
      o["at"] = c.at;
      o["protocol"] = c.code.proto;
      o["bits"] = c.code.bits;
      o["value"] = c.code.value;
      o["pulse"] = c.code.pulse;
      o["count"] = c.count;
      char t[24];
      rfText(c.code, t, sizeof t);
      o["code"] = t;
      if (c.match[0]) o["match"] = c.match;
      // the one before it, when the two look like a socket's on/off pair
      if (i + 1 < N_CAPT && capt_[i + 1].n && looksLikePair(capt_[i + 1].code, c.code)) o["pair_with"] = capt_[i + 1].n;
    }
  }

  int captureSave(JsonObjectConst in, JsonObject out, String& err) {
    const Capture* c = capture(in["capture"] | 0u);
    if (!c) { err = "no such capture"; return 404; }
    RfEntry e;
    memset(&e, 0, sizeof e);
    int k = rfParseKind(in["kind"] | "button");
    if (k < 0) { err = "kind: button, switch or sensor"; return 400; }
    e.kind = (uint8_t)k;
    const char* nm = in["name"] | "";
    if (!*nm || strlen(nm) >= NAME_LEN || !isCleanText(nm, NAME_LEN - 1)) { err = "name: 1-32 characters"; return 400; }
    copyStr(e.name, sizeof e.name, nm);
    const char* id = in["id"] | "";
    if (*id) {
      if (!idOk(id)) { err = "id: a-z, 0-9 and _, at most 16"; return 400; }
      copyStr(e.id, sizeof e.id, id);
    } else {
      makeId(nm, e.id);
      uniqueId(e.id);
    }
    e.on = c->code;
    if (k == RK_SWITCH) {
      const Capture* o = capture(in["off"] | 0u);
      if (!o) { err = "off: choose the capture of the OFF button"; return 400; }
      if (rfSame(o->code, e.on)) { err = "off: the same code as on"; return 400; }
      e.off = o->code;
    } else if (k == RK_SENSOR) {
      long h = HOLD_DEFAULT_S;
      if (!in["hold"].isNull() && (!jsonLong(in["hold"], &h) || h < 1 || h > HOLD_MAX_S)) { err = "hold: 1 to 3600 s"; return 400; }
      e.holdS = (uint16_t)h;
    }
    if (!addEntry(e, err)) return 409;
    char eid[28];
    out["id"] = e.id;
    out["entity"] = entId(e.id, eid);
    return 200;
  }

  void uniqueId(char* id) const {
    char base[ID_LEN];
    copyStr(base, sizeof base, id);
    for (int k = 2; indexOf(id) >= 0 && k < 100; k++) {
      char tmp[ID_LEN];
      snprintf(tmp, sizeof tmp, "%.12s_%d", base, k);
      copyStr(id, ID_LEN, tmp);
    }
  }

  bool addEntry(const RfEntry& e, String& err) {
    if (indexOf(e.id) >= 0) { err = "id: taken"; return false; }
    if (nEnt_ >= MAX_ENTRIES) { err = "at most 32 codes"; return false; }
    for (size_t i = 0; i < nEnt_; i++)
      if (rfSame(ent_[i].on, e.on) || (ent_[i].kind == RK_SWITCH && rfSame(ent_[i].off, e.on))) {
        err = String("this code is already learned as ") + ent_[i].name;
        return false;
      }
    ent_[nEnt_] = e;
    memset(&last_[nEnt_], 0, sizeof(Last));
    hold_[nEnt_] = Hold();
    seen_[nEnt_] = 0;
    sw_[nEnt_] = false;
    nEnt_++;
    if (!saveEntries(ent_, nEnt_, err)) { nEnt_--; return false; }
    char eid[28];
    events::emitEntity(entId(e.id, eid), "added");
    return true;
  }

  int entryEdit(JsonObjectConst in, String& err) {
    int i = indexOf(in["id"].as<const char*>());
    if (i < 0) { err = "unknown code"; return 404; }
    RfEntry e = ent_[i];
    if (in["name"].is<const char*>()) {
      const char* nm = in["name"];
      if (!*nm || strlen(nm) >= NAME_LEN || !isCleanText(nm, NAME_LEN - 1)) { err = "name: 1-32 characters"; return 400; }
      copyStr(e.name, sizeof e.name, nm);
    }
    if (!in["hold"].isNull() && e.kind == RK_SENSOR) {
      long h;
      if (!jsonLong(in["hold"], &h) || h < 1 || h > HOLD_MAX_S) { err = "hold: 1 to 3600 s"; return 400; }
      e.holdS = (uint16_t)h;
    }
    RfEntry keep = ent_[i];
    ent_[i] = e;
    if (!saveEntries(ent_, nEnt_, err)) { ent_[i] = keep; return 409; }
    char eid[28];
    events::emitEntity(entId(e.id, eid), "added");
    return 200;
  }

  int entryDelete(const char* id, String& err) {
    int i = indexOf(id);
    if (i < 0) { err = "unknown code"; return 404; }
    char eid[28];
    events::emitEntity(entId(ent_[i].id, eid), "removed");
    for (size_t k = (size_t)i; k + 1 < nEnt_; k++) {
      ent_[k] = ent_[k + 1];
      hold_[k] = hold_[k + 1];
      last_[k] = last_[k + 1];
      seen_[k] = seen_[k + 1];
      sw_[k] = sw_[k + 1];
    }
    nEnt_--;
    qn_ = 0;
    saveEntries(ent_, nEnt_, err);
    deb_.changed();
    return 200;
  }

  // The "codes" objects of /config (can_add false): rename, change a sensor's hold, reorder, remove.
  // Each item names a learned code by its id; the codes stay as learned.
  bool entriesFromObjects(JsonArrayConst items, String& err) {
    if (items.isNull()) { err = "codes: a list of objects"; return false; }
    if (items.size() > MAX_ENTRIES) { err = "codes: at most 32"; return false; }
    RfEntry* cur = (RfEntry*)bigAlloc(sizeof(RfEntry) * MAX_ENTRIES);
    RfEntry* ne = (RfEntry*)bigAlloc(sizeof(RfEntry) * MAX_ENTRIES);
    if (!cur || !ne) { bigFree(cur); bigFree(ne); err = "no memory"; return false; }
    size_t nc = 0, n = 0;
    if (set_.enabled && ent_) { memcpy(cur, ent_, sizeof(RfEntry) * nEnt_); nc = nEnt_; }
    else nc = loadEntries(cur);
    bool ok = true;
    for (JsonVariantConst v : items) {
      String pre = String("codes: item ") + (unsigned)(n + 1) + ": ";
      const char* id = v["id"] | "";
      size_t k = 0;
      while (k < nc && strcmp(cur[k].id, id) != 0) k++;
      if (!v.is<JsonObjectConst>() || k == nc) { err = pre + "not a learned code (new ones come from learning)"; ok = false; break; }
      for (size_t i = 0; ok && i < n; i++)
        if (strcmp(ne[i].id, id) == 0) { err = pre + "the same code twice"; ok = false; }
      if (!ok) break;
      ne[n] = cur[k];
      if (!v["name"].isNull()) {
        const char* nm = v["name"].as<const char*>();
        if (!v["name"].is<const char*>() || !*nm || strlen(nm) >= NAME_LEN || !isCleanText(nm, NAME_LEN - 1)) {
          err = pre + "name: 1-32 characters";
          ok = false;
          break;
        }
        copyStr(ne[n].name, sizeof ne[n].name, nm);
      }
      if (ne[n].kind == RK_SENSOR && !v["hold_s"].isNull()) {
        long h;
        if (!jsonLong(v["hold_s"], &h) || h < 1 || h > HOLD_MAX_S) { err = pre + "hold_s: 1 to 3600 s"; ok = false; break; }
        ne[n].holdS = (uint16_t)h;
      }
      n++;
    }
    if (ok) ok = saveEntries(ne, n, err);
    if (ok && set_.enabled && ent_) {
      emitAll("removed");
      // keep the assumed switch states by id
      bool sw[MAX_ENTRIES] = {false};
      for (size_t i = 0; i < n; i++) {
        int k = indexOf(ne[i].id);
        sw[i] = k >= 0 ? sw_[k] : false;
      }
      memcpy(ent_, ne, sizeof(RfEntry) * n);
      memcpy(sw_, sw, sizeof sw_);
      for (size_t i = 0; i < MAX_ENTRIES; i++) {
        hold_[i] = Hold();
        memset(&last_[i], 0, sizeof(Last));
        seen_[i] = 0;
      }
      nEnt_ = n;
      qn_ = 0;
      emitAll("added");
      deb_.changed();
    }
    bigFree(cur);
    bigFree(ne);
    return ok;
  }

  // ---- NVS -------------------------------------------------------------------------------------------------
  void loadCfg() {
    Preferences p;
    if (!p.begin("m_rf433", true)) return;
    CfgRec r;
    if (p.getBytesLength("cfg") == sizeof r && p.getBytes("cfg", &r, sizeof r) == sizeof r && r.ver == 1) {
      RfSettings s{r.enabled == 1, r.radio, r.sck, r.miso, r.mosi, r.csn, r.gdo0, r.gdo2, r.tx, r.rx, r.freqKhz, r.repeat, r.report == 1};
      char buf[80];
      if (!checkRf(s, buf, sizeof buf)) set_ = s;
    }
    p.end();
    String err;
    if (set_.enabled && !pinsFree(set_, err)) {
      LOGW(MOD, "not started: %s", err.c_str());
      set_.enabled = false;
    }
#if !GW_WITH_RF433
    set_.enabled = false;
#endif
  }

  void saveCfg() {
    CfgRec r{1, (uint8_t)(set_.enabled ? 1 : 0), set_.radio, set_.sck, set_.miso, set_.mosi, set_.csn, set_.gdo0, set_.gdo2,
             set_.txPin, set_.rxPin, set_.repeat, (uint8_t)(set_.report ? 1 : 0), set_.freqKhz};
    Preferences p;
    if (!p.begin("m_rf433", false)) { LOGE(MOD, "NVS open failed"); return; }
    p.putBytes("cfg", &r, sizeof r);
    p.end();
  }

  static size_t loadEntries(RfEntry* out) {
    size_t n = 0;
    Preferences p;
    if (!p.begin("m_rf433", true)) return 0;
    uint8_t buf[RF_BYTES_MAX];
    for (size_t i = 0; i < MAX_ENTRIES; i++) {
      char key[6];
      snprintf(key, sizeof key, "e%u", (unsigned)i);
      size_t len = p.getBytesLength(key);
      if (!len || len > sizeof buf) continue;
      if (p.getBytes(key, buf, len) == len && decodeRf(buf, len, &out[n])) n++;
    }
    p.end();
    return n;
  }

  static bool saveEntries(const RfEntry* e, size_t n, String& err) {
    Preferences p;
    if (!p.begin("m_rf433", false)) { err = "NVS open failed"; return false; }
    bool ok = true;
    uint8_t buf[RF_BYTES_MAX];
    for (size_t i = 0; i < MAX_ENTRIES; i++) {
      char key[6];
      snprintf(key, sizeof key, "e%u", (unsigned)i);
      if (i < n) {
        size_t len = encodeRf(e[i], buf, sizeof buf);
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
  void withEntries(F fn) {
    if (set_.enabled && ent_) { fn(ent_, nEnt_); return; }
    RfEntry* tmp = (RfEntry*)bigAlloc(sizeof(RfEntry) * MAX_ENTRIES);
    if (!tmp) return;
    size_t n = loadEntries(tmp);
    fn(tmp, n);
    bigFree(tmp);
  }

  void loadSwitches() {
    Preferences p;
    if (!p.begin("m_rf433", true)) return;
    uint32_t bits = p.getUInt("sw", 0);
    p.end();
    for (size_t i = 0; i < MAX_ENTRIES; i++) sw_[i] = (bits >> i) & 1;
  }

  void saveSwitches() {
    uint32_t bits = 0;
    for (size_t i = 0; i < nEnt_ && i < 32; i++)
      if (sw_[i] && ent_[i].kind == RK_SWITCH) bits |= 1u << i;
    Preferences p;
    if (!p.begin("m_rf433", false)) return;
    if (p.getUInt("sw", 0) != bits) p.putUInt("sw", bits);
    p.end();
  }
};

}  // namespace

Module* rf433Module() {
  return bigStatic<Rf>();   // (1.3.0, RAM) in PSRAM, not in internal .bss
}

}  // namespace gw
