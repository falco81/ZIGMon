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
#include "core_efr32.h"
#include "core_util.h"
#include "efr_bridge.h"
#include "efr_modes.h"
#include "irrf_common.h"
#define TI_ZIGMON_FW_WANT_DATA   // (1.10.0) the built-in ZIGMon radio image: in flash once, here
#include "ti_zigmon_fw.h"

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
  uint32_t used;   // (1.10.4) the program's bytes in the flash (0: not known) - the System page's flash bar
};
const Builtin BUILTIN_KNOWN[] = {
    {0x28eee284u, ti::MODE_COORDINATOR, "Z-Stack coordinator 20250321", 180780u},
    {0x9e85e556u, ti::MODE_ROUTER, "Z-Stack router 20250403", 0u},
    {0xb37217bbu, ti::MODE_THREAD_RCP, "OpenThread RCP (SMLIGHT 20250325)", 0u},
    {0x9273bec8u, ti::MODE_ZIGMON, "ZIGMon radio 1.1.5 (CC2652P)", 40488u},
    {0x398582f2u, ti::MODE_ROUTER, "Z-Stack router 20250403 (64 children)", 0u},
    // (1.10.0) ZIGMon's router builds with the console (cc26xx/router-cli.patch): they answer "version" as well
    {0xd2e2ae79u, ti::MODE_ROUTER, "Z-Stack router 20250403 (ZIGMon console)", 0u},
    {0x34efab94u, ti::MODE_ROUTER, "Z-Stack router 20250403 (64 children, console)", 0u},
    {0x3a619bb5u, ti::MODE_ROUTER, "Z-Stack router 20250403 (64 children)", 207220u},
    {0x3e0c4925u, ti::MODE_ROUTER, "Z-Stack router 20250403 (ZIGMon)", 207220u},
    {0xc6b0f51bu, ti::MODE_ROUTER, "Z-Stack router 20250403 (ZIGMon)", 207504u},
    {0x2a4177ceu, ti::MODE_ROUTER, "Z-Stack router 20250403 (64 children)", 207504u},
    {0xaf5f0f6eu, ti::MODE_ROUTER, "Z-Stack router 20250403 (ZIGMon)", 208016u},
    {0x0d7d9f08u, ti::MODE_ROUTER, "Z-Stack router 20250403 (64 children)", 208020u},
};

// every built-in image and the 4 an install keeps fit (12 did not: a 13th router build wrote past the table)
static_assert(sizeof BUILTIN_KNOWN / sizeof BUILTIN_KNOWN[0] + 4 <= tiradio::KNOWN_MAX, "tiradio::KNOWN_MAX is too small");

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
    if (s.state != tiradio::S_FLASHING && s.state != tiradio::S_LOOKING) flashTo_ = 0;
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
      events::emitEntity(entityId_, "state");
    }
  }

  // ---- entities ------------------------------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    if (!enabled()) return;
    JsonObject o = entityOut(out, entityId_, owned_ ? "efr32radio" : MOD, "sensor", owned_ ? "CC2652P radio" : "Zigbee radio");
    o["actions"].to<JsonArray>();
    o["category"] = "diagnostic";
    o["icon"] = "radio";
  }
  void state(JsonObject out) override {
    if (!enabled()) return;
    statusState(out[entityId_].to<JsonObject>());
  }
  bool stateOf(const char* eid, JsonObject out) override {
    if (!enabled() || strcmp(eid, entityId_)) return false;
    statusState(out);
    return true;
  }
  CommandResult command(const char* eid, const char*, JsonObjectConst) override {
    if (strcmp(eid, entityId_)) return CommandResult::fail(404, "unknown entity");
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
    if (!strcmp(src, "builtin")) {   // (1.10.0) ZIGMon radio built into this firmware (ti_zigmon_fw.h), as the EFR32's
      if (m != ti::MODE_ZIGMON) { err = "built in: only ZIGMon radio"; return 400; }
      uint8_t* d = (uint8_t*)bigAlloc(TI_ZIGMON_FW_SIZE);
      if (!d) { err = "no memory for the image"; return 503; }
      memset(d, 0xFF, TI_ZIGMON_FW_SIZE);
      for (size_t i = 0; i < TI_ZIGMON_FW_PAGES; i++)
        memcpy(d + (size_t)TI_ZIGMON_FW_INDEX[i] * TI_ZIGMON_FW_PAGE, TI_ZIGMON_FW_DATA + i * TI_ZIGMON_FW_PAGE, TI_ZIGMON_FW_PAGE);
      char label[48];
      snprintf(label, sizeof label, "ZIGMon radio %s (built in)", TI_ZIGMON_FW_VERSION);
      if (!tiradio::install(d, TI_ZIGMON_FW_SIZE, m, "builtin", label, err)) return 400;   // takes d over
      recordImage(m, "ZIGMon radio", TI_ZIGMON_FW_VERSION, TI_ZIGMON_FW_FILE, "", "", TI_ZIGMON_FW_SHA256);
      save();
      LOGW(MOD, "the radio to ZIGMon radio %s: the one built into this firmware (%s)", TI_ZIGMON_FW_VERSION, who);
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
    err = "source: builtin (ZIGMon radio), github (a pinned image), upload or none";
    return 400;
  }

  // ---- (1.9.0) owned by the efr32radio module: the SLZB-06U's radio on the EFR32's page --------------------------------------
  void own() {
    owned_ = true;
    entityId_ = "efr32radio.chip";
  }
  void switchOn(bool on) {   // the efr32radio module's switch
    if (on == enabled()) return;
    if (on) {
      setRunState(true, true);
      start();
    } else {
      stop();
      setRunState(false, true);
    }
  }
  const efr32bridge::Config& bridge() const { return bridge_; }
  bool setBridge(const efr32bridge::Config& c) {
    bridge_ = c;
    efr32bridge::configure(bridge_);
    save();
    return true;
  }
  bool wasOnAlone() {   // the tiradio module's own switch, as 1.8.0 saved it (m_tiradio "enabled")
    Preferences p;
    bool on = false;
    if (p.begin(NVS, true)) {
      on = p.getBool("enabled", false);
      p.end();
    }
    return on;
  }

  // The mode JSON of the EFR32 page (mod_efr32radio's modeJson), for the CC2652P
  void efrModeJson(JsonObject o) {
    tiradio::Status s = tiradio::status();
    o["available"] = tiradio::available();
    o["module_on"] = enabled();
    o["mode"] = ti::efrModeId(mode_);
    o["label"] = ti::modeLabel(mode_);
    o["state"] = tiradio::stateName(s.state);
    o["mode_state"] = ti::efrModeState(s.state, s.modeState);
    o["firmware"] = s.haveZnp ? "zstack" : s.haveRcp ? "openthread_rcp" : s.found == ti::FOUND_ZIGMON ? "zigmon" : s.image[0] ? "known" : "unknown";
    o["firmware_label"] = s.image[0] ? s.image : s.haveZnp ? s.znpText : s.haveRcp ? s.rcpText : ti::foundName(s.found);
    char det[96] = "";
    if (s.haveZnp) copyStr(det, sizeof det, s.znpText);
    else if (s.haveRcp) copyStr(det, sizeof det, s.rcpText);
    else if (s.image[0]) copyStr(det, sizeof det, s.image);
    o["detail"] = det;
    o["note"] = s.note;
    o["radio_resets"] = s.resets;
    o["zigmon_features"] = mode_ == ti::MODE_ZIGMON;
    // (1.10.0) the router whose console answers (ZIGMon's Z-Stack router build): the client reads it - the EFR32's cards
    bool rcli = tiradio::handedMode() == ti::MODE_ROUTER;
    o["router_cli"] = rcli;
    if (rcli) {
      efr32::Status es = efr32::status();
      if (es.detail[0]) o["detail"] = es.detail;
    }
    // (1.10.0) the UART as the EFR32's rows say it: the CC2652P's pins (its images' SysConfig: Koenkk's launchpad build,
    // CONFIG_DISPLAY_UART) to the ESP32's GPIOs
    {
      const tiradio::Wiring& w = tiradio::wiring();
      char lw[96];
      snprintf(lw, sizeof lw, "image TX DIO13 -> ESP GPIO %d, image RX DIO12 <- ESP GPIO %d", w.rx, w.tx);
      JsonObject u = o["uart"].to<JsonObject>();
      u["tx"] = w.tx;
      u["rx"] = w.rx;
      u["swapped"] = false;
      u["image_swapped"] = false;
      u["layout"] = lw;
      JsonObject zp = o["zigmon_pins"].to<JsonObject>();   // ZIGMon radio's CC2652P build: the same pins (cc26xx/zigmon-radio)
      zp["rx"] = "DIO12";
      zp["tx"] = "DIO13";
      zp["fixed"] = true;
      JsonObject ip = o["image_pins"].to<JsonObject>();
      ip["tx"] = "DIO13";
      ip["rx"] = "DIO12";
      ip["source"] = "the image's SysConfig (CC1352P2_CC2652P_launchpad)";
    }
    // (1.10.4) the program's bytes in the flash, when the image running is one this gateway knows (the System page)
    for (const Builtin& b : BUILTIN_KNOWN)
      if (b.fp == s.fingerprint && b.used) { o["image_bytes"] = b.used; break; }
    o["chip"] = "CC2652P";
    o["bootloader"] = "";
    o["bootloader_kind"] = "ti_rom";   // (1.9.0) the page says "TI ROM bootloader" for it
    if (s.haveChip) {
      char ie[24];
      snprintf(ie, sizeof ie, "%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X", s.ieee[0], s.ieee[1], s.ieee[2], s.ieee[3], s.ieee[4],
               s.ieee[5], s.ieee[6], s.ieee[7]);
      o["ieee"] = ie;
      char cn[64];
      snprintf(cn, sizeof cn, "%s · %u KB flash", s.chip.name, (unsigned)(s.chip.flashBytes / 1024));
      o["chip_detail"] = cn;
    }
    if (s.haveFingerprint) {
      char fp[12];
      snprintf(fp, sizeof fp, "%08lx", (unsigned long)s.fingerprint);
      o["fingerprint"] = fp;
    }
    o["looked_at"] = s.lookedAt;
    // the image the last install recorded (the page's "Image" row and the Installed badges)
    if (img_[0]) {
      char f[7][48] = {};
      splitImg(img_, f);
      int im = ti::modeFromId(f[0]);
      if (im == mode_) {
        JsonObject x = o["image"].to<JsonObject>();
        x["product"] = f[1];
        x["version"] = f[2];
        x["file"] = f[3];
        x["variant"] = f[4];
        if (f[5][0]) x["variant_label"] = f[5];
        if (f[6][0]) x["sha256"] = f[6];
        x["build_known"] = true;
      }
    }
    if (o["image"].isNull() && s.image[0] && s.found != ti::FOUND_NOTHING) {   // told by its fingerprint
      JsonObject x = o["image"].to<JsonObject>();
      x["product"] = s.image;
      x["build_known"] = false;
    }
    // (1.10.2) to its very end: the check and the start (when the radio is looked at again) included, so the bar no
    // longer vanishes while the new image starts
    if (s.state == tiradio::S_FLASHING || s.flashPhase[0]) {
      JsonObject sw = o["switch"].to<JsonObject>();
      sw["to"] = ti::efrModeId(flashTo_ > ti::MODE_OFF ? flashTo_ : mode_);
      sw["from"] = ti::efrModeId(mode_);
      sw["phase"] = s.flashPhase;
      const bool after = !strcmp(s.flashPhase, "checking") || !strcmp(s.flashPhase, "starting");
      sw["progress"] = after ? 100u : s.flashTotal ? (unsigned)(100ull * s.flashSent / s.flashTotal) : 0;
    } else {
      o["switch"] = nullptr;
    }
    JsonObject last = o["last"].to<JsonObject>();
    last["ok"] = s.flashOk;
    last["msg"] = s.flashResult;
    last["at"] = s.flashAt;
    last["restored"] = false;
    JsonObject gh = o["github"].to<JsonObject>();
    ghupdate::radioTiStatus(gh);
    // the pins under the EFR32 page's mode names
    JsonArray ghImgs = gh["images"].as<JsonArray>();
    for (JsonObject im : ghImgs) {
      int m = ti::modeFromId(im["mode"] | "");
      if (m > ti::MODE_OFF) im["mode"] = ti::efrModeId(m);
    }
    if (!gh["mode"].isNull()) {
      int m = ti::modeFromId(gh["mode"] | "");
      if (m > ti::MODE_OFF) gh["mode"] = ti::efrModeId(m);
    }
    JsonArray ms = o["modes"].to<JsonArray>();
    const int order[] = {ti::MODE_ZIGMON, ti::MODE_COORDINATOR, ti::MODE_ROUTER, ti::MODE_THREAD_RCP};   // as the EFR32's
    for (int m : order) {
      JsonObject e = ms.add<JsonObject>();
      e["id"] = ti::efrModeId(m);
      e["label"] = ti::modeLabel(m);
      e["product"] = ti::modeProduct(m);
      e["third_party"] = m != ti::MODE_ZIGMON;
      bool br = m == ti::MODE_COORDINATOR || m == ti::MODE_THREAD_RCP;
      e["bridge"] = br;
      if (br) e["port"] = m == ti::MODE_THREAD_RCP ? bridge_.portThread : bridge_.portZigbee;
      e["baud"] = m == ti::MODE_THREAD_RCP || m == ti::MODE_ZIGMON ? ti::BAUD_RCP : ti::BAUD_ZNP;
      bool pinned = false;
      for (JsonObject im : ghImgs)
        if (!strcmp(im["mode"] | "", ti::efrModeId(m))) pinned = true;
      e["image"] = m == ti::MODE_ZIGMON ? "builtin" : pinned ? "pinned" : "upload";   // (1.10.0) as the EFR32's
      e["warning"] = mode_ == ti::MODE_COORDINATOR && m != ti::MODE_COORDINATOR
                         ? "the coordinator's network is in the radio: Zigbee2MQTT loses its adapter until it is a coordinator "
                           "again (Zigbee2MQTT puts the network back from its coordinator backup)"
                         : "";
    }
    JsonObject b = o["bridge"].to<JsonObject>();
    efr32bridge::json(b);
    b["running"] = s.state == tiradio::S_RUNNING && (s.mode == ti::MODE_COORDINATOR || s.mode == ti::MODE_THREAD_RCP);
    JsonObject u = o["upload"].to<JsonObject>();
    u["size"] = (uint32_t)upSize_;
    u["got"] = (uint32_t)upGot_;
    if (up_) u["name"] = upName_;
    o["confirm_word"] = CONFIRM;
  }

  // The EFR32 page's calls for the CC2652P; -1: not one of them
  int efrCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) {
    if (!strcmp(nm, "mode")) { efrModeJson(out); return 200; }
    bool ours = !strcmp(nm, "mode_set") || !strcmp(nm, "mode_check") || !strcmp(nm, "check") || !strcmp(nm, "reset") ||
                !strcmp(nm, "bridge_reset") || !strncmp(nm, "upload_", 7);
    if (!ours) return -1;
    if (!post) { err = "POST"; return 405; }
    if (!strcmp(nm, "mode_set")) {
      JsonDocument d(jsonAlloc());
      for (JsonPairConst kv : in) d[kv.key().c_str()] = kv.value();
      int m = ti::modeFromEfrId(in["mode"] | "");
      if (m < 0) { err = "mode: zigmon, zigbee_ncp, zigbee_router or thread_rcp"; return 400; }
      d["mode"] = ti::modeId(m);
      JsonDocument r(jsonAlloc());
      int st = modeSet(d.as<JsonObjectConst>(), r.to<JsonObject>(), err, "web UI");
      if (st >= 300) return st;
      if (strcmp(in["source"] | "", "none")) flashTo_ = (uint8_t)m;
      efrModeJson(out);
      return st;
    }
    if (!strcmp(nm, "mode_check")) {   // the signed firmware.json's pinned images, looked at
      int st = ghupdate::startRadioTi(-1, "", "web UI", err);
      if (st) return st;
      efrModeJson(out);
      return 202;
    }
    if (!strcmp(nm, "check")) {
      if (!enabled()) { err = "switch the radio module on first"; return 409; }
      tiradio::redetect();
      efrModeJson(out);
      return 202;
    }
    if (!strcmp(nm, "reset") || !strcmp(nm, "bridge_reset")) {
      if (!tiradio::resetRadio(err)) return 409;
      efrModeJson(out);
      return 202;
    }
    return webCall(nm, post, in, out, err);   // upload_begin / upload_chunk / upload_cancel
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
    // (1.10.5) static: 24 entries are 1.3 KB, too much for the web server's stack; pushKnown runs under the module's own calls
    static tiradio::Known k[tiradio::KNOWN_MAX];
    size_t n = 0;
    for (const Builtin& b : BUILTIN_KNOWN) {
      if (n >= tiradio::KNOWN_MAX) break;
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
  // (1.9.0) owned by the efr32radio module (the SLZB-06U's one radio page): its entity is efr32radio.chip
  bool owned_ = false;
  const char* entityId_ = "tiradio.status";
  char img_[200] = "";
  KeptFp kept_[4] = {};
  uint8_t* up_ = nullptr;
  size_t upSize_ = 0, upGot_ = 0;
  char upName_[48] = "";
  uint32_t tickAt_ = 0, installedGen_ = 0;
  uint8_t flashTo_ = 0;   // the mode a switch installs (the page's progress names it)
  uint8_t lastState_ = 0xFF;
};

TiRadio& tiMod() {
  static TiRadio* p = bigNew<TiRadio>();
  return *p;
}

}  // namespace

Module* tiradioModule() { return &tiMod(); }
// (1.9.0) the efr32radio module drives it on the SLZB-06U (mod_tiradio.h)
void tiradioOwn() { tiMod().own(); }
void tiradioSwitch(bool on) { tiMod().switchOn(on); }
bool tiradioWasOn() { return tiMod().wasOnAlone(); }
void tiradioLoop() { tiMod().loop(); }
void tiradioOverview(JsonObject out) { tiMod().overview(out); }
void tiradioDescribe(JsonArray out) { tiMod().describe(out); }
void tiradioState(JsonObject out) { tiMod().state(out); }
bool tiradioStateOf(const char* eid, JsonObject out) { return tiMod().stateOf(eid, out); }
void tiradioEfrModeJson(JsonObject o) { tiMod().efrModeJson(o); }
int tiradioEfrCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) {
  return tiMod().efrCall(nm, post, in, out, err);
}
efr32bridge::Config tiradioBridge() { return tiMod().bridge(); }
void tiradioSetBridge(const efr32bridge::Config& c) { tiMod().setBridge(c); }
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
