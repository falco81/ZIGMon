// ZIGMon ESP32 Gateway - (1.8.0) the `tiradio` module (see mod_tiradio.h). Settings (NVS m_tiradio): the mode ("mode"),
// the bridge's "bport", "ballow", "beth"; the image the last install put on ("img": "mode|product|version|file|variant|
// label|sha256") and the fingerprints of the images this gateway installed and saw run ("kfp": up to 4 of
// {fingerprint, mode, label}), so a router - which says nothing over the UART - is told by name.
#include "mod_tiradio.h"

#if GW_WITH_TI

#include <Preferences.h>

#include "core_crypto.h"
#include "core_efr32bridge.h"
#include "core_events.h"
#include "core_ghupdate.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_ti.h"
#include "core_util.h"
#include "efr_bridge.h"
#include "efr_modes.h"
#include "irrf_common.h"

namespace gw {

namespace {

using irrf::entityOut;
using irrf::fieldOut;
using irrf::optionOut;

const char* const MOD = "tiradio";
const char* const NVS = "m_tiradio";
const char* const CONFIRM = "REPLACE";            // the typed confirm of every switch that writes the radio
const size_t UPLOAD_MAX = 600 * 1024;             // a whole-flash .bin (352 KB) or its Intel hex (~550 KB)
const size_t CHUNK_MAX = 4096;

// The images whose fingerprints are known without having installed them: Koenkk's builds pinned in firmware.json
// (the first 64 KB's CRC-32 of each whole-flash binary; tools/esp32_fw_dist.py checks them against the pins)
struct Builtin {
  uint32_t fp;
  uint8_t mode;
  const char* label;
};
const Builtin BUILTIN_KNOWN[] = {
    {0x28eee284u, ti::MODE_COORDINATOR, "Z-Stack coordinator 20250321"},
    {0x9e85e556u, ti::MODE_ROUTER, "Z-Stack router 20250403"},
    {0xb37217bbu, ti::MODE_THREAD_RCP, "OpenThread RCP (SMLIGHT 20250325)"},
    {0xbc8d6189u, ti::MODE_ZIGMON, "ZIGMon radio 1.1.4 (CC2652P)"},
    {0x398582f2u, ti::MODE_ROUTER, "Z-Stack router 20250403 (64 children)"},
};

int b64v(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

long b64decode(const char* s, uint8_t* out, size_t cap) {
  uint32_t acc = 0;
  int bits = 0;
  size_t o = 0;
  for (; *s; s++) {
    if (*s == '=' || *s == '\n' || *s == '\r') continue;
    int v = b64v(*s);
    if (v < 0) return -1;
    acc = (acc << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (o >= cap) return -1;
      out[o++] = (uint8_t)(acc >> bits);
    }
  }
  return (long)o;
}

struct KeptFp {
  uint32_t fp;
  uint8_t mode;
  char label[47];
};

class TiRadio : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Zigbee radio (CC2652P)"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "radio"; }
  const char* description() const override {
    return "The SLZB-06U's TI CC2652P: a Z-Stack coordinator bridged to TCP 6638 (Zigbee2MQTT adapter zstack), a Z-Stack "
           "router, an OpenThread RCP bridged to TCP 6639, or ZIGMon radio (BLE, the spectrum, Zigbee monitor...); installs its "
           "images over the chip's ROM bootloader";
  }

  void begin() override {
    mode_ = ti::MODE_COORDINATOR;
    bridge_ = efr32bridge::defaults();
    Preferences p;
    if (p.begin(NVS, true)) {
      uint8_t m = p.getUChar("mode", ti::MODE_COORDINATOR);
      mode_ = (m > ti::MODE_OFF && m < ti::MODE_COUNT) ? m : (uint8_t)ti::MODE_COORDINATOR;
      bridge_.portZigbee = p.getUShort("bport", efr::PORT_ZIGBEE);
      bridge_.portThread = p.getUShort("tport", efr::PORT_THREAD);
      String al = p.getString("ballow", "");
      copyStr(bridge_.allow, sizeof bridge_.allow, al.c_str());
      bridge_.ethOnly = p.getBool("beth", false);
      String im = p.getString("img", "");
      copyStr(img_, sizeof img_, im.c_str());
      if (p.getBytesLength("kfp") == sizeof kept_) p.getBytes("kfp", kept_, sizeof kept_);
      p.end();
    }
    efr32bridge::configure(bridge_);
    pushKnown();
    tiradio::setMode(mode_);
    LOGI(MOD, "%s (the radio stays in reset while it is off)", enabled() ? "on" : "off (the default)");
  }

  bool start() override {
    tiradio::start(mode_);
    lastState_ = 0xFF;
    return true;
  }

  bool stop() override {
    tiradio::stop();
    freeUpload();
    return true;
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    if ((uint32_t)(now - tickAt_) < 1000) return;
    tickAt_ = now;
    if (!enabled()) return;
    tiradio::Status s = tiradio::status();
    // an install the radio now runs: its fingerprint kept (the router is told by it), the mode it put in place
    if (s.installedGen != installedGen_) {
      installedGen_ = s.installedGen;
      if (s.installedFp) rememberFp(s.installedFp, s.installedMode, s.installedLabel);
      if (s.installedMode != mode_ && s.installedMode > ti::MODE_OFF && s.installedMode < ti::MODE_COUNT) {
        mode_ = s.installedMode;
        save();
      }
    }
    if (s.state != lastState_) {
      lastState_ = s.state;
      events::emitEntity("tiradio.status", "state");
    }
  }

  // ---- entities ------------------------------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    if (!enabled()) return;
    JsonObject o = entityOut(out, "tiradio.status", MOD, "sensor", "Zigbee radio");
    o["actions"].to<JsonArray>();
    o["category"] = "diagnostic";
    o["icon"] = "radio";
  }
  void state(JsonObject out) override {
    if (!enabled()) return;
    statusState(out["tiradio.status"].to<JsonObject>());
  }
  bool stateOf(const char* eid, JsonObject out) override {
    if (!enabled() || strcmp(eid, "tiradio.status")) return false;
    statusState(out);
    return true;
  }
  CommandResult command(const char* eid, const char*, JsonObjectConst) override {
    if (strcmp(eid, "tiradio.status")) return CommandResult::fail(404, "unknown entity");
    return CommandResult::fail(400, "a sensor has no actions");
  }

  void overview(JsonObject out) override {
    tiradio::Status s = tiradio::status();
    char t[200];
    const char* level = "ok";
    if (s.state == tiradio::S_RUNNING && s.mode == ti::MODE_COORDINATOR) {
      efr::BridgeStats b = efr32bridge::stats();
      snprintf(t, sizeof t, "Coordinator (%s) on TCP %u%s", s.znpText[0] ? s.znpText : "Z-Stack", (unsigned)bridge_.portZigbee,
               b.clientIp ? " · a client is connected" : " · no client");
    } else if (s.state == tiradio::S_RUNNING && s.mode == ti::MODE_THREAD_RCP) {
      efr::BridgeStats b = efr32bridge::stats();
      snprintf(t, sizeof t, "Thread RCP (%s) on TCP %u%s", s.rcpText[0] ? s.rcpText : "OpenThread", (unsigned)bridge_.portThread,
               b.clientIp ? " · a border router is connected" : " · no client");
    } else if (s.state == tiradio::S_RUNNING && s.mode == ti::MODE_ZIGMON) {
      snprintf(t, sizeof t, "ZIGMon radio runs: its features on the ZIGMon radio page");
    } else if (s.state == tiradio::S_RUNNING) {
      snprintf(t, sizeof t, "Router%s%s", s.image[0] ? ": " : "", s.image);
    } else {
      snprintf(t, sizeof t, "%s", s.note);
      level = s.state == tiradio::S_LOOKING || s.state == tiradio::S_FLASHING ? "ok" : "warn";
    }
    out["text"] = t;
    out["level"] = level;
  }

  // ---- settings ------------------------------------------------------------------------------------------------------------
  void settingsSchema(JsonObject schema) override {
    JsonArray f = schema["settings"].to<JsonArray>();
    JsonObject pt = fieldOut(f, "port", "Coordinator TCP port", "number", "Zigbee2MQTT: serial port tcp://<this gateway>:<port>, "
                             "adapter zstack. 6638 is the usual one.");
    pt["min"] = 1024;
    pt["max"] = 65535;
    JsonObject tp = fieldOut(f, "thread_port", "Thread RCP TCP port", "number", "An OpenThread border router on another host: "
                             "spinel+hdlc over tcp://<this gateway>:<port> (460800 baud on the radio's side).");
    tp["min"] = 1024;
    tp["max"] = 65535;
    JsonObject al = fieldOut(f, "allow", "Who may connect", "text", "Addresses or networks that may use the coordinator "
                             "(192.168.1.10, 192.168.1.0/24), comma-separated. Empty: nobody - set it to your Zigbee2MQTT's address.");
    al["max_len"] = 127;
    irrf::fieldOut(f, "eth_only", "Over Ethernet only", "bool", "Only connections that come in over Ethernet.");
  }
  void settingsGet(JsonObject v) override {
    v["port"] = bridge_.portZigbee;
    v["thread_port"] = bridge_.portThread;
    v["allow"] = bridge_.allow;
    v["eth_only"] = bridge_.ethOnly;
  }
  bool settingsSet(JsonObjectConst in, String& err) override {
    efr32bridge::Config c = bridge_;
    if (!in["port"].isNull()) {
      if (!in["port"].is<long>() || in["port"].as<long>() < 1024 || in["port"].as<long>() > 65535) { err = "port: 1024-65535"; return false; }
      c.portZigbee = (uint16_t)in["port"].as<long>();
    }
    if (!in["thread_port"].isNull()) {
      if (!in["thread_port"].is<long>() || in["thread_port"].as<long>() < 1024 || in["thread_port"].as<long>() > 65535) {
        err = "thread_port: 1024-65535";
        return false;
      }
      c.portThread = (uint16_t)in["thread_port"].as<long>();
    }
    if (c.portThread == c.portZigbee) { err = "the coordinator's and the Thread RCP's ports must differ"; return false; }
    if (!in["allow"].isNull()) {
      const char* a = in["allow"] | "";
      efr::AllowList al;
      if (strlen(a) > 127) { err = "allow: at most 127 characters"; return false; }
      if (*a && !efr::parseAllow(a, &al)) { err = "allow: addresses or networks (192.168.1.10, 192.168.1.0/24), comma-separated"; return false; }
      copyStr(c.allow, sizeof c.allow, a);
    }
    if (!in["eth_only"].isNull()) {
      if (!in["eth_only"].is<bool>()) { err = "eth_only: true or false"; return false; }
      c.ethOnly = in["eth_only"].as<bool>();
    }
    bridge_ = c;
    efr32bridge::configure(bridge_);
    save();
    return true;
  }

  // ---- the page ------------------------------------------------------------------------------------------------------------
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "status") || !strcmp(nm, "mode")) { modeJson(out); return 200; }
    if (!post) { err = "POST"; return 405; }
    if (!strcmp(nm, "mode_set")) return modeSet(in, out, err, "web UI");
    if (!strcmp(nm, "check")) {
      if (!enabled()) { err = "switch the radio module on first"; return 409; }
      tiradio::redetect();
      modeJson(out);
      return 202;
    }
    if (!strcmp(nm, "github_check")) {
      int st = ghupdate::startRadioTi(-1, "", "web UI", err);
      if (st) return st;
      modeJson(out);
      return 202;
    }
    if (!strcmp(nm, "reset")) {
      if (!tiradio::resetRadio(err)) return 409;
      modeJson(out);
      return 202;
    }
    if (!strcmp(nm, "upload_cancel")) { freeUpload(); return 200; }
    if (!strcmp(nm, "upload_begin")) {
      long size = in["size"] | 0L;
      if (size < 64 || (size_t)size > UPLOAD_MAX) { err = "size: a .bin or .hex of at most 600 KB"; return 400; }
      freeUpload();
      up_ = (uint8_t*)bigAlloc((size_t)size);
      if (!up_) { err = "no memory for the image"; return 503; }
      upSize_ = (size_t)size;
      upGot_ = 0;
      copyStr(upName_, sizeof upName_, in["name"] | "");
      out["chunk"] = CHUNK_MAX;
      return 200;
    }
    if (!strcmp(nm, "upload_chunk")) {
      if (!up_) { err = "upload_begin first"; return 409; }
      long off = in["offset"] | -1L;
      const char* data = in["data"].as<const char*>();
      if (off != (long)upGot_ || !data) { err = "offset: the next byte expected"; out["expect"] = (uint32_t)upGot_; return 400; }
      long n = b64decode(data, up_ + upGot_, upSize_ - upGot_ < CHUNK_MAX ? upSize_ - upGot_ : CHUNK_MAX);
      if (n <= 0) { err = "data: base64 of at most 4096 bytes, within the size"; return 400; }
      upGot_ += (size_t)n;
      out["got"] = (uint32_t)upGot_;
      return 200;
    }
    err = "unknown call";
    return 404;
  }

  void modeJson(JsonObject o) {
    tiradio::Status s = tiradio::status();
    o["enabled"] = enabled();
    o["available"] = tiradio::available();
    o["state"] = tiradio::stateName(s.state);
    o["mode"] = ti::modeId(mode_);
    o["mode_state"] = ti::modeStateName(s.modeState);
    o["found"] = ti::foundName(s.found);
    o["note"] = s.note;
    o["looked_at"] = s.lookedAt;
    o["confirm"] = CONFIRM;
    JsonArray ms = o["modes"].to<JsonArray>();
    for (int m = ti::MODE_COORDINATOR; m < ti::MODE_COUNT; m++) {
      JsonObject e = ms.add<JsonObject>();
      e["id"] = ti::modeId(m);
      e["label"] = ti::modeLabel(m);
      e["bridge"] = m == ti::MODE_COORDINATOR || m == ti::MODE_THREAD_RCP;
      e["hand_over"] = m == ti::MODE_ZIGMON;   // (1.9.0) its features: the ZIGMon radio module and its submodules
      e["port"] = m == ti::MODE_COORDINATOR ? bridge_.portZigbee : m == ti::MODE_THREAD_RCP ? bridge_.portThread : 0;
      e["baud"] = m == ti::MODE_THREAD_RCP ? ti::BAUD_RCP : ti::BAUD_ZNP;
    }
    if (s.haveChip) {
      JsonObject c = o["chip"].to<JsonObject>();
      c["name"] = s.chip.name;
      c["wafer"] = s.chip.waferId;
      c["flash_kb"] = s.chip.flashBytes / 1024;
      char ie[24];
      snprintf(ie, sizeof ie, "%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X", s.ieee[0], s.ieee[1], s.ieee[2], s.ieee[3], s.ieee[4],
               s.ieee[5], s.ieee[6], s.ieee[7]);
      c["ieee"] = ie;
    }
    if (s.haveFingerprint) {
      char fp[12];
      snprintf(fp, sizeof fp, "%08lx", (unsigned long)s.fingerprint);
      o["fingerprint"] = fp;
    }
    o["image"] = s.image;
    if (s.haveZnp) o["znp"] = s.znpText;
    if (s.haveRcp) o["rcp"] = s.rcpText;
    // the image the last install recorded
    if (img_[0]) {
      char f[7][48] = {};
      splitImg(img_, f);
      JsonObject im = o["installed"].to<JsonObject>();
      im["mode"] = f[0];
      im["product"] = f[1];
      im["version"] = f[2];
      im["file"] = f[3];
      im["variant"] = f[4];
      if (f[5][0]) im["variant_label"] = f[5];
      if (f[6][0]) im["sha256"] = f[6];
    }
    JsonObject fl = o["install"].to<JsonObject>();
    fl["phase"] = s.flashPhase;
    fl["sent"] = s.flashSent;
    fl["total"] = s.flashTotal;
    fl["source"] = s.flashSource;
    fl["label"] = s.flashLabel;
    fl["at"] = s.flashAt;
    fl["ok"] = s.flashOk;
    fl["result"] = s.flashResult;
    if (up_) {
      JsonObject u = o["upload"].to<JsonObject>();
      u["name"] = upName_;
      u["size"] = (uint32_t)upSize_;
      u["got"] = (uint32_t)upGot_;
    }
    efr32bridge::json(o["bridge"].to<JsonObject>());
    ghupdate::radioTiStatus(o["github"].to<JsonObject>());
    o["stats"]["looks"] = s.looks;
    o["stats"]["resets"] = s.resets;
  }

  int modeSet(JsonObjectConst in, JsonObject out, String& err, const char* who) {
    if (!enabled()) { err = "switch the radio module on first"; return 409; }
    int m = ti::modeFromId(in["mode"] | "");
    if (m <= ti::MODE_OFF || m >= ti::MODE_COUNT) { err = "mode: coordinator, router, thread_rcp or zigmon"; return 400; }
    const char* variant = in["variant"] | "";
    const char* src = in["source"] | "";
    const char* conf = in["confirm"] | "";
    bool writes = strcmp(src, "none") != 0;
    if (writes && strcmp(conf, CONFIRM)) {
      err = String("confirm: type ") + CONFIRM + " (this replaces the radio's firmware; a coordinator's network is in it - "
            "Zigbee2MQTT puts it back from its coordinator backup)";
      out["warning"] = "the radio's firmware and what it keeps (a coordinator's network) are replaced";
      return 400;
    }
    if (tiradio::state() == tiradio::S_FLASHING) { err = "an install is already running"; return 409; }
    if (!strcmp(src, "none")) {
      mode_ = (uint8_t)m;
      save();
      tiradio::setMode(m);
      LOGW(MOD, "radio mode set to %s, nothing installed (%s)", ti::modeId(m), who);
      modeJson(out);
      return 202;
    }
    if (!strcmp(src, "github")) {
      int st = ghupdate::startRadioTi(m, variant, who, err);
      if (st) return st;
      LOGW(MOD, "the radio to %s%s%s: its pinned image from GitHub (%s)", ti::modeId(m), *variant ? " " : "", variant, who);
      modeJson(out);
      return 202;
    }
    if (!strcmp(src, "upload")) {
      if (!up_ || upGot_ != upSize_) { err = "no complete upload: upload the image (.bin or .hex) first"; return 409; }
      crypto::Sha256 hs;
      hs.begin();
      hs.update(up_, upSize_);
      uint8_t dig[32];
      hs.finish(dig);
      char sha[65];
      for (int i = 0; i < 32; i++) snprintf(sha + 2 * i, 3, "%02x", dig[i]);
      char label[48];
      snprintf(label, sizeof label, "%s", upName_[0] ? upName_ : "an uploaded image");
      uint8_t* d = up_;
      size_t n = upSize_;
      up_ = nullptr;
      upSize_ = upGot_ = 0;
      if (!tiradio::install(d, n, m, "upload", label, err)) return 400;   // takes d over (checked there: refusals said)
      recordImage(m, "uploaded image", "", upName_, variant, "", sha);
      save();
      LOGW(MOD, "the radio to %s: the uploaded image %s (%s)", ti::modeId(m), label, who);
      modeJson(out);
      return 202;
    }
    err = "source: github (a pinned image), upload or none";
    return 400;
  }

  void recordImage(int m, const char* product, const char* version, const char* file, const char* variant, const char* label,
                   const char* sha) {
    snprintf(img_, sizeof img_, "%s|%s|%s|%s|%s|%s|%s", ti::modeId(m), product ? product : "", version ? version : "",
             file ? file : "", variant ? variant : "", label ? label : "", sha ? sha : "");
    for (char* p = img_; *p; p++)
      if (*p < 32 || *p > 126) *p = ' ';
  }

  void save() {
    Preferences p;
    if (!p.begin(NVS, false)) return;
    p.putUChar("mode", mode_);
    p.putUShort("bport", bridge_.portZigbee);
    p.putUShort("tport", bridge_.portThread);
    p.putString("ballow", bridge_.allow);
    p.putBool("beth", bridge_.ethOnly);
    p.putString("img", img_);
    p.putBytes("kfp", kept_, sizeof kept_);
    p.end();
  }

  void freeUpload() {
    if (up_) bigFree(up_);
    up_ = nullptr;
    upSize_ = upGot_ = 0;
  }

 private:
  static void splitImg(const char* s, char f[7][48]) {
    int k = 0;
    size_t j = 0;
    for (; *s && k < 7; s++) {
      if (*s == '|') { f[k][j] = 0; k++; j = 0; continue; }
      if (j + 1 < 48) f[k][j++] = *s;
    }
    if (k < 7) f[k][j] = 0;
  }

  void rememberFp(uint32_t fp, uint8_t m, const char* label) {
    for (auto& k : kept_)
      if (k.fp == fp) return;
    memmove(kept_ + 1, kept_, sizeof kept_ - sizeof kept_[0]);
    kept_[0].fp = fp;
    kept_[0].mode = m;
    copyStr(kept_[0].label, sizeof kept_[0].label, label);
    save();
    pushKnown();
  }

  void pushKnown() {
    tiradio::Known k[tiradio::KNOWN_MAX];
    size_t n = 0;
    for (const Builtin& b : BUILTIN_KNOWN) {
      k[n].fingerprint = b.fp;
      k[n].mode = b.mode;
      copyStr(k[n].label, sizeof k[n].label, b.label);
      n++;
    }
    for (const KeptFp& x : kept_) {
      if (!x.fp || n >= tiradio::KNOWN_MAX) continue;
      k[n].fingerprint = x.fp;
      k[n].mode = x.mode;
      copyStr(k[n].label, sizeof k[n].label, x.label);
      n++;
    }
    tiradio::setKnown(k, n);
  }

  void statusState(JsonObject st) {
    tiradio::Status s = tiradio::status();
    st["available"] = true;
    st["value"] = tiradio::stateName(s.state);
    st["busy"] = s.state == tiradio::S_FLASHING || s.state == tiradio::S_LOOKING;
    JsonObject a = st["attrs"].to<JsonObject>();
    a["mode"] = ti::modeId(mode_);
    if (s.image[0]) a["image"] = s.image;
    if (s.haveZnp) a["firmware"] = s.znpText;
    else if (s.haveRcp) a["firmware"] = s.rcpText;
    if (s.mode == ti::MODE_COORDINATOR || s.mode == ti::MODE_THREAD_RCP) a["client"] = efr32bridge::clientConnected();
  }

  uint8_t mode_ = ti::MODE_COORDINATOR;
  efr32bridge::Config bridge_ = {};
  char img_[200] = "";
  KeptFp kept_[4] = {};
  uint8_t* up_ = nullptr;
  size_t upSize_ = 0, upGot_ = 0;
  char upName_[48] = "";
  uint32_t tickAt_ = 0, installedGen_ = 0;
  uint8_t lastState_ = 0xFF;
};

TiRadio& tiMod() {
  static TiRadio* p = bigNew<TiRadio>();
  return *p;
}

}  // namespace

Module* tiradioModule() { return &tiMod(); }
void tiradioModeJson(JsonObject o) { tiMod().modeJson(o); }
int tiradioModeSet(JsonObjectConst in, JsonObject out, String& err, const char* who) { return tiMod().modeSet(in, out, err, who); }
void tiradioRecordSent(int mode, const char* product, const char* version, const char* file, const char* variant, const char* label,
                       const char* sha256) {
  tiMod().recordImage(mode, product, version, file, variant, label, sha256);
  tiMod().save();
}
int tiradioReset(String& err) { return tiradio::resetRadio(err) ? 202 : 409; }

}  // namespace gw

#endif  // GW_WITH_TI
