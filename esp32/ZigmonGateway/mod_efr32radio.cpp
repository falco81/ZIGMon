// ZIGMon ESP32 Gateway - the `efr32radio` module (see mod_efr32radio.h, PROTOCOL.md 14).
//
// Entities (while on): efr32radio.status (sensor: the state; its firmware, version, temperature, TX
// power and counters as attrs), efr32radio.temperature (the EFR32's own sensor, C) and - while the
// spectrum runs - efr32radio.noise_11 .. noise_26 (the noise of each Zigbee channel, dBm; "category":
// "diagnostic"). Settings (NVS m_efr32radio, "cfg" and "flt"): what the EFR32 does, from the web UI,
// the CLI `efr32radio` and ZIGMon's Configure. Web calls (/api/m/efr32radio/x/...): status, spectrum,
// check, bootloader, install, upload_begin / upload_chunk / upload_cancel; (radio modes, PROTOCOL.md 14.8) mode, mode_set,
// mode_check, bridge_reset - the EFR32 as ZIGMon radio, a Zigbee coordinator (bridged to TCP 6638), a Zigbee router or a
// Thread RCP (bridged to TCP 6639); the mode in NVS "mode", the bridge's settings "bport", "tport", "ballow", "beth".
#include "mod_efr32radio.h"

#if GW_WITH_EFR32

#include <Preferences.h>

#include "ble_adv.h"
#include "core_blescan.h"
#include "core_crypto.h"
#include "core_efr32.h"
#include "core_efr32bridge.h"
#include "core_ghlogic.h"
#include "core_ghupdate.h"
#include "core_events.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_util.h"
#include "efr32_fw.h"
#include "irrf_common.h"
#if GW_RADIO_FW
#  include "core_radiofw.h"
#endif
#if GW_RADIO_TI
#  include "core_ti.h"
#  include "mod_tiradio.h"
#endif
#include "efr_router.h"
#include "core_zbnames.h"

namespace gw {
namespace {

using irrf::attrOut;
using irrf::entityOut;
using irrf::fieldOut;
using irrf::optionOut;

const char* const MOD = "efr32radio";
const char* const NVS = "m_efr32radio";
const size_t UPLOAD_MAX = 1024 * 1024;     // a Zigbee NCP .gbl is 300-500 KB
const size_t CHUNK_MAX = 4096;             // raw bytes per upload_chunk (base64 in a JSON body of at most 8 KB)
const char* const CONFIRM = "REPLACE";

enum Beacon : uint8_t { BC_OFF = 0, BC_IBEACON, BC_BTHOME };
const char* beaconName(int b) { return b == BC_IBEACON ? "ibeacon" : b == BC_BTHOME ? "bthome" : "off"; }

struct Cfg {
  uint8_t ver;              // 1
  uint8_t bleRx, espScan, bleTx, gfsk, spectrum, sweepStep, beacon;
  int8_t rssiMin, txDbm;
  uint16_t dedupMs, sweepMs, beaconMs, major, minor;
  uint8_t uuid[16];
};

Cfg defaults() {
  Cfg c;
  memset(&c, 0, sizeof c);
  c.ver = 1;
  c.bleRx = 1;
  c.espScan = 0;            // the point of a second receiver: the ESP32's radio for Wi-Fi and the locks
  c.bleTx = 1;
  c.gfsk = 1;
  c.spectrum = 0;
  c.sweepStep = 1;
  c.rssiMin = -100;
  c.txDbm = 10;
  c.dedupMs = 0;
  c.sweepMs = 1000;
  c.beacon = BC_OFF;
  c.beaconMs = 1000;
  return c;
}

int b64v(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+' || c == '-') return 62;
  if (c == '/' || c == '_') return 63;
  return -1;
}

// base64 (standard or URL alphabet, padding optional) into out; -1 when malformed or too long
long b64decode(const char* s, uint8_t* out, size_t cap) {
  size_t o = 0;
  uint32_t acc = 0;
  int bits = 0;
  for (; *s; s++) {
    if (*s == '=') break;
    if (*s == '\n' || *s == '\r' || *s == ' ') continue;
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

class Efr32Radio : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return GW_RADIO_TI ? "CC2652P radio" : "EFR32 radio"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "radio"; }
  const char* description() const override {
    if (GW_RADIO_TI)
      return "The board's CC2652P: ZIGMon radio (BLE receive and send, 2.4 GHz remotes, the spectrum, Zigbee monitor and the "
             "other radio submodules), a Z-Stack Zigbee coordinator (bridged to TCP 6638), a Z-Stack router or a Thread RCP";
    return "The board's EFR32 as a second 2.4 GHz radio (instead of Zigbee): BLE receive and send, Mi-Light/XN297 for Light "
           "remotes, a spectrum view";
  }

#if GW_RADIO_TI
  // (1.9.0) the SLZB-06U: 1.8.0 had the CC2652P on a module of its own (tiradio); its switch carries over
  bool enabledByDefault() const override { return tiradioWasOn(); }
#endif

  void begin() override {
#if GW_RADIO_TI
    tiradioOwn();               // the CC2652P's own part (mod_tiradio): its NVS, its images, its entity efr32radio.chip
    tiradioModule()->begin();
#endif
    cfg_ = defaults();
    filters_[0] = 0;
    Preferences p;
    if (p.begin(NVS, true)) {
      Cfg c;
      if (p.getBytesLength("cfg") == sizeof c && p.getBytes("cfg", &c, sizeof c) == sizeof c && c.ver == 1) cfg_ = c;
      String f = p.getString("flt", "");
      copyStr(filters_, sizeof filters_, f.c_str());
      rfPath_ = p.getUChar("rfp", 0) ? 1 : 0;
      // (radio modes)
      uint8_t m = p.getUChar("mode", efr::MODE_ZIGMON);
      mode_ = m < efr::MODE_COUNT ? m : (uint8_t)efr::MODE_ZIGMON;
      bridge_.portZigbee = p.getUShort("bport", efr::PORT_ZIGBEE);
      bridge_.portThread = p.getUShort("tport", efr::PORT_THREAD);
      String al = p.getString("ballow", "");
      copyStr(bridge_.allow, sizeof bridge_.allow, al.c_str());
      bridge_.ethOnly = p.getBool("beth", false);
      // (radio modes) "mode|product|version|file|variant|label" of the image the last switch installed (before variants: the
      // first four only, read as the standard build)
      String im = p.getString("img", "");
      copyStr(img_, sizeof img_, im.c_str());
      // (1.3.2) the UART pins ZIGMon radio last reported (rx, tx, rts, cts) and when
      if (p.getBytesLength("zpins") == sizeof zpins_) p.getBytes("zpins", zpins_, sizeof zpins_);
      zpinsAt_ = p.getUInt("zpat", 0);
      p.end();
    }
#if GW_RADIO_TI
    mode_ = efr::MODE_ZIGMON;   // the client only speaks ZIGMon radio; the CC2652P's mode is tiradio's
    bridge_ = tiradioBridge();  // one bridge: the CC2652P's settings (m_tiradio), shown and set here
#endif
    efr32::setMode(mode_);
    efr32bridge::configure(bridge_);
    LOGI(MOD, "%s (the %s stays in reset while it is off)", enabled() ? "on" : "off (the default)", GW_RADIO_TI ? "CC2652P" : "EFR32");
  }

  bool start() override {
#if GW_RADIO_TI
    tiradioSwitch(true);   // the CC2652P looked at, its mode's image run (ZIGMon radio: handed to the client below)
#endif
    efr32::setMode(mode_);
    efr32::start(want());
    blescan::setEspScan(cfg_.espScan || !cfg_.bleRx || mode_ != efr::MODE_ZIGMON);   // (radio modes) no second receiver then
    beaconAt_ = 0;
    lastState_ = 0xFF;
    return true;
  }

  bool stop() override {
    efr32::stop();
#if GW_RADIO_TI
    tiradioSwitch(false);
#endif
    blescan::setEspScan(true);
    freeUpload();
    return true;
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    if ((uint32_t)(now - tickAt_) < 1000) return;
    tickAt_ = now;
#if GW_RADIO_FW
    radiofw::loop();   // (1.3.0) an abandoned upload from ZIGMon, an old install request
#endif
#if GW_RADIO_TI
    tiradioLoop();     // the CC2652P's part: an install's result, its state's events (without the gateway lock, as a module's)
#endif
    Guard g;
    if (!enabled()) return;
#if GW_RADIO_TI
    // (1.9.0) the CC2652P: the client runs while the tiradio module has handed ZIGMon radio over; started again once it has
    if (!efr32::running() && tiradio::handed()) efr32::start(want());   // (1.10.0) ZIGMon radio, or the router's console
#endif
    efr32::Status s = efr32::status();
    // (radio modes) a switch ended in another mode (or the one before came back): kept for the next start
    int m = efr32::mode();
    if (m != mode_ && s.state != efr32::S_FLASHING) {
      LOGI(MOD, "radio mode: %s (was %s)", efr::modeInfo(m).id, efr::modeInfo(mode_).id);
      mode_ = (uint8_t)m;
      save();
      blescan::setEspScan(cfg_.espScan || !cfg_.bleRx || mode_ != efr::MODE_ZIGMON);
      events::emitEntity("efr32radio.status", "state");
    }
    // (1.3.2) ZIGMon radio's UART pins (found by discovery): kept, to compare a mode's image with them while it runs
    if (s.state == efr32::S_READY && mode_ == efr::MODE_ZIGMON && s.pins[1] != 0xFF && memcmp(s.pins, zpins_, sizeof zpins_)) {
      memcpy(zpins_, s.pins, sizeof zpins_);
      zpinsAt_ = clockSet() ? nowUnix() : 0;
      save();
    }
    if (s.state != lastState_) {
      bool wasReady = lastState_ == efr32::S_READY;
      lastState_ = s.state;
      events::emitEntity("efr32radio.status", "state");
      if (s.state == efr32::S_READY || wasReady) {
        beaconAt_ = 0;   // (again) when it is up
        if (cfg_.spectrum) {   // the noise entities come and go with it
          for (uint8_t ch = 11; ch <= 26; ch++) emitNoise(ch, wasReady ? "removed" : "added");
        }
      }
    }
    if (s.state != efr32::S_READY) return;
    // the beacon: (re)sent every minute (BTHome: with the EFR32's temperature)
    if (cfg_.beacon != BC_OFF && (!beaconAt_ || now - beaconAt_ >= 60000)) {
      beaconAt_ = now ? now : 1;
      sendBeacon(s);
    }
    // the temperature and the noise: events when they move
    if (s.haveInfo && s.info.tempC10 != 0x7FFF && abs(s.info.tempC10 - lastTemp_) >= 5) {
      lastTemp_ = s.info.tempC10;
      events::emitEntity("efr32radio.temperature", "state");
    }
    if (cfg_.spectrum && now - noiseAt_ >= 30000) {
      noiseAt_ = now;
      int8_t z[16];
      efr32::zigbeeNoise(z);
      for (uint8_t i = 0; i < 16; i++)
        if (abs(z[i] - lastNoise_[i]) >= 2) {
          lastNoise_[i] = z[i];
          emitNoise((uint8_t)(11 + i), "state");
        }
    }
  }

  // ---- entities --------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    if (!enabled()) return;
#if GW_RADIO_TI
    tiradioDescribe(out);   // efr32radio.chip: the CC2652P's mode and what runs
#endif
    JsonObject o = entityOut(out, "efr32radio.status", MOD, "sensor", GW_RADIO_TI ? "ZIGMon radio (CC2652P)" : "EFR32 radio");
    o["actions"].to<JsonArray>();
    o["category"] = "diagnostic";
    JsonArray at = o["attrs"].to<JsonArray>();
    attrOut(at, "firmware", "Firmware", "string", nullptr);
    attrOut(at, "version", "Version", "string", nullptr);
    attrOut(at, "temperature", "Temperature", "number", "°C");
    attrOut(at, "tx_power", "TX power", "number", "dBm");
    attrOut(at, "adverts", "BLE adverts", "number", nullptr);
    attrOut(at, "best_zigbee", "Quietest Zigbee channel", "number", nullptr);
    attrOut(at, "best_wifi", "Quietest Wi-Fi channel", "number", nullptr);
    o["confirm"].to<JsonArray>();
    JsonObject t = entityOut(out, "efr32radio.temperature", MOD, "sensor", GW_RADIO_TI ? "CC2652P temperature" : "EFR32 temperature");
    t["actions"].to<JsonArray>();
    t["unit"] = "°C";
    t["category"] = "diagnostic";
    t["attrs"].to<JsonArray>();
    t["confirm"].to<JsonArray>();
    if (!cfg_.spectrum) return;
    for (uint8_t ch = 11; ch <= 26; ch++) {
      char eid[32], nm[40];
      snprintf(eid, sizeof eid, "efr32radio.noise_%u", ch);
      snprintf(nm, sizeof nm, "Zigbee channel %u noise", ch);
      JsonObject n = entityOut(out, eid, MOD, "sensor", nm);
      n["actions"].to<JsonArray>();
      n["unit"] = "dBm";
      n["category"] = "diagnostic";
      n["attrs"].to<JsonArray>();
      n["confirm"].to<JsonArray>();
    }
  }

  void state(JsonObject out) override {
    if (!enabled()) return;
#if GW_RADIO_TI
    tiradioState(out);
#endif
    statusState(out["efr32radio.status"].to<JsonObject>());
    tempState(out["efr32radio.temperature"].to<JsonObject>());
    if (!cfg_.spectrum) return;
    int8_t z[16];
    efr32::zigbeeNoise(z);
    for (uint8_t ch = 11; ch <= 26; ch++) {
      char eid[32];
      snprintf(eid, sizeof eid, "efr32radio.noise_%u", ch);
      noiseState(z[ch - 11], out[eid].to<JsonObject>());
    }
  }

  bool stateOf(const char* eid, JsonObject out) override {
    if (!enabled()) return false;
#if GW_RADIO_TI
    if (tiradioStateOf(eid, out)) return true;
#endif
    if (!strcmp(eid, "efr32radio.status")) { statusState(out); return true; }
    if (!strcmp(eid, "efr32radio.temperature")) { tempState(out); return true; }
    unsigned ch;
    if (cfg_.spectrum && sscanf(eid, "efr32radio.noise_%u", &ch) == 1 && ch >= 11 && ch <= 26) {
      int8_t z[16];
      efr32::zigbeeNoise(z);
      noiseState(z[ch - 11], out);
      return true;
    }
    return false;
  }

  CommandResult command(const char* eid, const char*, JsonObjectConst) override {
    JsonDocument d(jsonAlloc());   // (1.3.0, RAM) PSRAM
    if (!stateOf(eid, d.to<JsonObject>())) return CommandResult::fail(404, "unknown entity");
    return CommandResult::fail(400, "a sensor has no actions");
  }

  void overview(JsonObject out) override {
#if GW_RADIO_TI
    if (!tiradio::handed()) { tiradioOverview(out); return; }   // a coordinator, a router, an RCP, an install
#endif
    efr32::Status s = efr32::status();
    char t[96];
    const char* level = "ok";
    if (s.state == efr32::S_READY && s.haveInfo) {
      snprintf(t, sizeof t, "ZIGMon radio %u.%u.%u%s%s", s.info.ver[0], s.info.ver[1], s.info.ver[2],
               cfg_.bleRx ? " · BLE receiver" : "", cfg_.spectrum ? " · spectrum" : "");
    } else if (s.state == efr32::S_BRIDGE) {   // (radio modes)
      efr::BridgeStats b = efr32bridge::stats();
      char ip[16];
      if (b.clientIp) efr::ip4Text(b.clientIp, ip, sizeof ip);
      snprintf(t, sizeof t, "%s · TCP %u · %s%s", efr::modeInfo(s.mode).label,
               (unsigned)(s.mode == efr::MODE_THREAD_RCP ? bridge_.portThread : bridge_.portZigbee),
               b.clientIp ? "client " : (bridge_.allow[0] ? "no client" : "nobody allowed yet"), b.clientIp ? ip : "");
      if (!bridge_.allow[0]) level = "warn";
    } else if (s.state == efr32::S_ROUTER) {
      snprintf(t, sizeof t, "%s%s", efr::modeInfo(s.mode).label, s.modeState == efr::MS_ASSUMED ? " (assumed running)" : " runs");
    } else if (s.state == efr32::S_FOREIGN || s.state == efr32::S_BOOTLOADER) {
      if (mode_ == efr::MODE_ZIGMON) snprintf(t, sizeof t, "%s: install ZIGMon radio", efr::firmwareLabel(s.firmware));
      else snprintf(t, sizeof t, "%s: switch to %s", efr::firmwareLabel(s.firmware), efr::modeInfo(mode_).label);
      level = "warn";
    } else if (s.state == efr32::S_FLASHING) {
      snprintf(t, sizeof t, "Installing: %u %%", s.flashTotal ? (unsigned)(100ull * s.flashSent / s.flashTotal) : 0);
    } else {
      copyStr(t, sizeof t, s.state == efr32::S_NO_ANSWER ? (GW_RADIO_TI ? "ZIGMon radio on the CC2652P does not answer" : "The EFR32 does not answer") : "Starting...");
      if (s.state == efr32::S_NO_ANSWER) level = "warn";
    }
    out["text"] = t;
    out["level"] = level;
  }

  // ---- settings -----------------------------------------------------------------------------------------
  void settingsSchema(JsonObject schema) override {
    JsonArray f = schema["settings"].to<JsonArray>();
    boolField(f, "ble_rx", "BLE receiver", "The EFR32 hears BLE advertisements for BLE sensors, BLE presence, Find nearby and the "
              "Light remotes (more sensitive than the ESP32's radio).");
    boolField(f, "esp_scan", "Keep the ESP32's own BLE scan", "Off: the ESP32's radio is left to Wi-Fi and the Yeelock locks "
              "(Find nearby still uses it for the names). Always on while the BLE receiver is off.");
    numField(f, "rssi_min", "Weakest advert passed", "dBm; weaker ones are dropped on the EFR32.", -110, -20, "dBm");
    numField(f, "dedup_ms", "Drop repeats within", "The same address and data again within this time is dropped on the "
             "EFR32 (0: off; BLE presence counts every packet).", 0, 5000, "ms");
    JsonObject fl = fieldOut(f, "filters", "Only these addresses", "text", "Address prefixes, comma-separated (A4:C1:38, "
                             "E2:15): only adverts of these pass. Empty: all.");
    fl["max_len"] = 95;
    boolField(f, "ble_tx", "BLE transmitter", "The Light remotes' BLE lamp commands go out on the EFR32 (the ESP32's radio stays free).");
    boolField(f, "gfsk", "2.4 GHz remotes", "The EFR32's raw GFSK radio as the Light remotes' 2.4 GHz radio (Mi-Light, XN297-style, "
              "the sniffer): no nRF24L01+ needed. Pick it in the Light remotes settings.");
    boolField(f, "spectrum", "Spectrum", "Sweep 2400-2483 MHz: the spectrum page, and each Zigbee channel's noise as a sensor.");
    numField(f, "sweep_ms", "A sweep every", "", 250, 10000, "ms");
    JsonObject st = fieldOut(f, "sweep_step", "Sweep step", "select", "1 MHz: finer, 2 MHz: twice as fast.");
    JsonArray sto = st["options"].to<JsonArray>();
    optionOut(sto, "1", "1 MHz");
    optionOut(sto, "2", "2 MHz");
    numField(f, "tx_power", "TX power", "The EFR32's transmit power (it may give less at the band's top).", -30, 20, "dBm");
    if (!GW_RADIO_TI) {   // (1.9.0) an EFR32 RAIL setting: not on the CC2652P
      JsonObject rp = fieldOut(f, "rf_path", "RF path", "select", "The EFR32's 2.4 GHz RF port the radio uses (RAIL's default "
                               "path). 0 is what an SDK project sets by default; the radio self-test shows whether it hears.");
      JsonArray rpo = rp["options"].to<JsonArray>();
      optionOut(rpo, "0", "Path 0 (default)");
      optionOut(rpo, "1", "Path 1");
    }
    JsonObject b = fieldOut(f, "beacon", "Beacon", "select", "A BLE beacon sent by the EFR32: iBeacon, or BTHome with its "
                            "temperature (Home Assistant and others pick that up).");
    JsonArray bo = b["options"].to<JsonArray>();
    optionOut(bo, "off", "Off");
    optionOut(bo, "ibeacon", "iBeacon");
    optionOut(bo, "bthome", "BTHome (temperature)");
    numField(f, "beacon_ms", "Beacon interval", "", 100, 10240, "ms");
    JsonObject u = fieldOut(f, "ibeacon_uuid", "iBeacon UUID", "text", "32 hex digits (dashes allowed).");
    u["max_len"] = 36;
    numField(f, "ibeacon_major", "iBeacon major", "", 0, 65535, "");
    numField(f, "ibeacon_minor", "iBeacon minor", "", 0, 65535, "");
    // (radio modes, PROTOCOL.md 14.8) the TCP serial bridge of the coordinator / RCP modes (the mode itself is switched with
    // its own call: it installs an image)
    JsonObject ba = fieldOut(f, "bridge_allow", "Bridge: allowed clients", "text", "Who may connect to the bridge: IPv4 addresses or "
                             "networks (192.168.1.20, 10.0.0.0/24), comma-separated - your Zigbee2MQTT / ZHA / border router host. "
                             "Empty: nobody (the default).");
    ba["max_len"] = 127;
    boolField(f, "bridge_eth_only", "Bridge: only over Ethernet", "Refuse bridge connections that come in over Wi-Fi.");
    numField(f, "bridge_port", "Bridge port (Zigbee coordinator)", "TCP; 6638 is what SLZB OS and Zigbee2MQTT use.", 1024, 65535, "");
    numField(f, "thread_port", "Bridge port (Thread RCP)", "TCP; 6639 by default.", 1024, 65535, "");
#if GW_RADIO_TI
    // (1.9.0) the SLZB-06U: the same settings in the CC2652P's words; no RF path (an EFR32 RAIL setting)
    for (JsonObject x : f) {
      for (const char* k : {"label", "help"}) {
        if (!x[k].is<const char*>()) continue;
        String v = x[k].as<const char*>();
        v.replace("SLZB OS", "SLZB-OS");
        v.replace("EFR32", "CC2652P");
        x[k] = v;
      }
    }
#endif
  }

  void settingsGet(JsonObject v) override {
    v["ble_rx"] = cfg_.bleRx != 0;
    v["esp_scan"] = cfg_.espScan != 0;
    v["rssi_min"] = cfg_.rssiMin;
    v["dedup_ms"] = cfg_.dedupMs;
    v["filters"] = filters_;
    v["ble_tx"] = cfg_.bleTx != 0;
    v["gfsk"] = cfg_.gfsk != 0;
    v["spectrum"] = cfg_.spectrum != 0;
    v["sweep_ms"] = cfg_.sweepMs;
    v["sweep_step"] = cfg_.sweepStep == 2 ? "2" : "1";
    v["tx_power"] = cfg_.txDbm;
    v["rf_path"] = rfPath_ ? "1" : "0";
    v["beacon"] = beaconName(cfg_.beacon);
    v["beacon_ms"] = cfg_.beaconMs;
    char u[37];
    uuidText(cfg_.uuid, u);
    v["ibeacon_uuid"] = u;
    v["ibeacon_major"] = cfg_.major;
    v["ibeacon_minor"] = cfg_.minor;
    v["bridge_allow"] = bridge_.allow;
    v["bridge_eth_only"] = bridge_.ethOnly;
    v["bridge_port"] = bridge_.portZigbee;
    v["thread_port"] = bridge_.portThread;
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    Cfg c = cfg_;
    char flt[96];
    copyStr(flt, sizeof flt, filters_);
    struct { const char* key; uint8_t* dst; } bools[] = {{"ble_rx", &c.bleRx}, {"esp_scan", &c.espScan}, {"ble_tx", &c.bleTx},
                                                         {"gfsk", &c.gfsk}, {"spectrum", &c.spectrum}};
    for (auto& b : bools) {
      JsonVariantConst x = in[b.key];
      if (x.isNull()) continue;
      if (!x.is<bool>()) { err = String(b.key) + ": true or false"; return false; }
      *b.dst = x.as<bool>() ? 1 : 0;
    }
    long n;
    if (!num(in, "rssi_min", -110, -20, &n, err)) return false;
    if (!in["rssi_min"].isNull()) c.rssiMin = (int8_t)n;
    if (!num(in, "dedup_ms", 0, 5000, &n, err)) return false;
    if (!in["dedup_ms"].isNull()) c.dedupMs = (uint16_t)n;
    if (!num(in, "sweep_ms", 250, 10000, &n, err)) return false;
    if (!in["sweep_ms"].isNull()) c.sweepMs = (uint16_t)n;
    if (!num(in, "tx_power", -30, 20, &n, err)) return false;
    if (!in["tx_power"].isNull()) c.txDbm = (int8_t)n;
    if (!num(in, "beacon_ms", 100, 10240, &n, err)) return false;
    if (!in["beacon_ms"].isNull()) c.beaconMs = (uint16_t)n;
    if (!num(in, "ibeacon_major", 0, 65535, &n, err)) return false;
    if (!in["ibeacon_major"].isNull()) c.major = (uint16_t)n;
    if (!num(in, "ibeacon_minor", 0, 65535, &n, err)) return false;
    if (!in["ibeacon_minor"].isNull()) c.minor = (uint16_t)n;
    uint8_t rfp = rfPath_;
    JsonVariantConst rv = in["rf_path"];
    if (!rv.isNull()) {
      const char* t = rv.as<const char*>();
      int k = rv.is<int>() ? rv.as<int>() : t && (!strcmp(t, "0") || !strcmp(t, "1")) ? atoi(t) : -1;
      if (k != 0 && k != 1) { err = "rf_path: 0 or 1"; return false; }
      rfp = (uint8_t)k;
    }
    JsonVariantConst ss = in["sweep_step"];
    if (!ss.isNull()) {
      const char* t = ss.as<const char*>();
      int k = ss.is<int>() ? ss.as<int>() : t ? atoi(t) : 0;
      if (k != 1 && k != 2) { err = "sweep_step: 1 or 2"; return false; }
      c.sweepStep = (uint8_t)k;
    }
    JsonVariantConst bc = in["beacon"];
    if (!bc.isNull()) {
      const char* t = bc.as<const char*>();
      if (!t) { err = "beacon: off, ibeacon or bthome"; return false; }
      if (!strcmp(t, "off")) c.beacon = BC_OFF;
      else if (!strcmp(t, "ibeacon")) c.beacon = BC_IBEACON;
      else if (!strcmp(t, "bthome")) c.beacon = BC_BTHOME;
      else { err = "beacon: off, ibeacon or bthome"; return false; }
    }
    JsonVariantConst uu = in["ibeacon_uuid"];
    if (!uu.isNull()) {
      const char* t = uu.as<const char*>();
      if (!t || (*t && !parseUuid(t, c.uuid))) { err = "ibeacon_uuid: 32 hex digits"; return false; }
      if (!*t) memset(c.uuid, 0, sizeof c.uuid);
    }
    JsonVariantConst ft = in["filters"];
    if (!ft.isNull()) {
      const char* t = ft.as<const char*>();
      if (!t || strlen(t) > 95) { err = "filters: address prefixes, comma-separated"; return false; }
      efr32::Want w;
      if (!parseFilters(t, &w, err)) return false;
      copyStr(flt, sizeof flt, t);
    }
    if (c.beacon == BC_IBEACON && isZero(c.uuid, 16)) { err = "ibeacon_uuid: needed for an iBeacon"; return false; }
    // (radio modes) the bridge
    efr32bridge::Config brc = bridge_;
    JsonVariantConst bal = in["bridge_allow"];
    if (!bal.isNull()) {
      const char* t = bal.as<const char*>();
      efr::AllowList al;
      const char* why = t && strlen(t) <= 127 ? efr::parseAllow(t, &al) : "at most 127 characters";
      if (!t || why) { err = String("bridge_allow: ") + (why ? why : "a text"); return false; }
      efr::allowText(al, brc.allow, sizeof brc.allow);   // normalised
    }
    JsonVariantConst beo = in["bridge_eth_only"];
    if (!beo.isNull()) {
      if (!beo.is<bool>()) { err = "bridge_eth_only: true or false"; return false; }
      brc.ethOnly = beo.as<bool>();
    }
    if (!num(in, "bridge_port", 1024, 65535, &n, err)) return false;
    if (!in["bridge_port"].isNull()) brc.portZigbee = (uint16_t)n;
    if (!num(in, "thread_port", 1024, 65535, &n, err)) return false;
    if (!in["thread_port"].isNull()) brc.portThread = (uint16_t)n;
    if (brc.portZigbee == brc.portThread) { err = "thread_port: another port than the Zigbee coordinator's"; return false; }
    bool bridgeChanged = memcmp(&brc, &bridge_, sizeof brc) != 0;
    bool beaconChanged = c.beacon != cfg_.beacon || c.beaconMs != cfg_.beaconMs || memcmp(c.uuid, cfg_.uuid, 16) ||
                         c.major != cfg_.major || c.minor != cfg_.minor;
    bool spectrumChanged = c.spectrum != cfg_.spectrum;
    if (spectrumChanged && enabled())   // the noise entities come or go
      for (uint8_t ch = 11; ch <= 26; ch++) emitNoise(ch, c.spectrum ? "added" : "removed");
    cfg_ = c;
    rfPath_ = rfp;
    copyStr(filters_, sizeof filters_, flt);
    if (bridgeChanged) {
      bridge_ = brc;
#if GW_RADIO_TI
      tiradioSetBridge(bridge_);   // kept with the CC2652P's settings (m_tiradio)
#else
      efr32bridge::configure(bridge_);
#endif
    }
    save();
    if (enabled()) {
      efr32::setWant(want());
      blescan::setEspScan(cfg_.espScan || !cfg_.bleRx);
      if (beaconChanged) {
        if (cfg_.beacon == BC_OFF) efr32::bleAdvStop(1);
        beaconAt_ = 0;
      }
    }
    return true;
  }

  // ---- the page's calls ---------------------------------------------------------------------------------
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "status")) { statusJson(out); return 200; }
    // (1.10.0) what ZIGMon's network map has around the coordinator (Zigbee2MQTT owns the chip through the bridge, so the
    // gateway cannot ask it): its children and its router neighbours, named; the page's "Around it" in the coordinator mode
    if (!strcmp(nm, "around")) {
      uint64_t center = 0;
#if GW_RADIO_TI
      tiradio::Status ts = tiradio::status();
      for (int i = 0; i < 8; i++) center = center << 8 | ts.ieee[i];
#endif
      zbnames::aroundJson(center, out);
      return 200;
    }
    // (1.3.0) the radio firmware card: the offers from ZIGMon, install requests, GitHub (core_radiofw.h)
#if GW_WITH_GECKO
    if (!strncmp(nm, "fw", 2) && (!nm[2] || nm[2] == '_')) return radiofw::webCall(nm, post, in, out, err);
#else
    // (1.9.0) the SLZB-06U: the CC2652P on this same page - its modes, images and uploads through its own part (mod_tiradio);
    // (1.10.0) Images from ZIGMon as on the EFR32 (core_radiofw: ZIGMon's offers, requests, sends) and its GitHub state
    if (!strncmp(nm, "fw", 2) && (!nm[2] || nm[2] == '_')) {
      int st = radiofw::webCall(nm, post, in, out, err);
      if (st < 300) tiFwGithub(out);
      return st;
    }
    if (!strcmp(nm, "bootloader")) { err = "the CC2652P's bootloader is in its ROM: there is no version to read"; return 409; }
    if (!strcmp(nm, "install")) {   // (1.10.0) ZIGMon radio built into this firmware, as the EFR32's "install"
      if (!post) { err = "POST"; return 405; }
      JsonDocument q(jsonAlloc());
      q["mode"] = "zigmon";
      q["source"] = in["source"] | "builtin";
      q["confirm"] = in["confirm"] | "";
      return tiradioEfrCall("mode_set", true, q.as<JsonObjectConst>(), out, err);
    }
    // (1.10.0) the router's console: ZIGMon's Z-Stack router build answers on it (the client's, as on the EFR32); Koenkk's
    // plain router says nothing - its calls answer "not running" then (below)
    {
      int r = tiradioEfrCall(nm, post, in, out, err);
      if (r >= 0) return r;
    }
#endif
    if (!strcmp(nm, "spectrum")) {
      efr32::spectrumJson(out, true);
      out["on"] = cfg_.spectrum != 0;
      return 200;
    }
    if (!strcmp(nm, "mode")) { modeJson(out); return 200; }   // (radio modes)
    if (!strcmp(nm, "router")) { efr32::routerJson(out); return 200; }   // (radio modes) the Zigbee router's console
    if (!post) { err = "POST"; return 405; }
    if (!strncmp(nm, "router_", 7)) {
      const char* a = nm + 7;
      int job = !strcmp(a, "refresh") ? efr32::RT_REFRESH : !strcmp(a, "join") ? efr32::RT_JOIN : !strcmp(a, "leave") ? efr32::RT_LEAVE
              : !strcmp(a, "identify") ? efr32::RT_IDENTIFY : !strcmp(a, "console") ? efr32::RT_CONSOLE
              : !strcmp(a, "listen") ? efr32::RT_LISTEN : -1;
      if (job < 0) { err = "not found"; return 404; }
      if (job == efr32::RT_LEAVE && strcmp(in["confirm"] | "", efr::RT_CONFIRM_LEAVE)) {
        err = String("confirm: type ") + efr::RT_CONFIRM_LEAVE + " (the router leaves its Zigbee network; devices routed through it "
              "look for another way, and it must be paired again to come back)";
        return 400;
      }
      if (!efr32::routerRequest(job, job == efr32::RT_LISTEN ? ((in["reset"] | false) ? "reset" : "") : (in["line"] | ""), err)) return 409;
      if (job == efr32::RT_LEAVE) LOGW(MOD, "the Zigbee router is asked to leave its network (web UI)");
      else if (job == efr32::RT_JOIN) LOGI(MOD, "the Zigbee router looks for a network to join (web UI)");
      efr32::routerJson(out);
      return 202;
    }
    if (!strcmp(nm, "mode_set")) return modeSet(in, out, err, "web UI");
    if (!strcmp(nm, "mode_check")) {   // the signed firmware.json's pinned images, looked at
      int st = ghupdate::startRadioMode(-1, "", "web", err);
      if (st) return st;
      modeJson(out);
      return 202;
    }
    if (!strcmp(nm, "bridge_reset")) {
      if (!efr32::resetRadio(err)) return 409;
      LOGI(MOD, "the radio is reset (web UI)");
      modeJson(out);
      return 202;
    }
    if (!strcmp(nm, "check")) { efr32::redetect(); statusJson(out); return 202; }
    if (!strcmp(nm, "bootloader")) { efr32::readBootloader(); statusJson(out); return 202; }
    if (!strcmp(nm, "upload_cancel")) { freeUpload(); return 200; }
    if (!strcmp(nm, "link_test")) {   // (1.3.0) N pings, their round trips
      long n = in["n"] | 50L;
      if (n < 1 || n > 500) { err = "n: 1 to 500"; return 400; }
      if (!efr32::linkTest((uint16_t)n, err)) return 409;
      statusJson(out);
      return 202;
    }
    if (!strcmp(nm, "self_test")) {   // (1.3.0) RX on 2440 MHz for 1 s, one advertisement
      if (!efr32::radioSelfTest(err)) return 409;
      statusJson(out);
      return 202;
    }
    if (!strcmp(nm, "upload_begin")) {
      long size = in["size"] | 0L;
      if (size < 64 || (size_t)size > UPLOAD_MAX) { err = "size: a .gbl of at most 1 MB"; return 400; }
      freeUpload();
      up_ = (uint8_t*)bigAlloc((size_t)size);
      if (!up_) { err = "no memory for the image"; return 503; }
      upSize_ = (size_t)size;
      upGot_ = 0;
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
      if (upGot_ == upSize_) uploadInfo(out["image"].to<JsonObject>());
      return 200;
    }
    if (!strcmp(nm, "install")) {
      const char* src = in["source"] | "";
      efr32::Status s = efr32::status();
      // replacing what is not ZIGMon radio (Zigbee, most likely): typed
      bool ours = s.firmware == efr::FW_ZIGMON;
      bool uploadIsOurs = false;
      if (!strcmp(src, "upload")) {
        if (!up_ || upGot_ != upSize_) { err = "no complete upload"; return 409; }
        efr::GblInfo gi;
        const char* why = efr::gblCheck(up_, upSize_, &gi);
        if (why) { err = why; return 400; }
        uploadIsOurs = gi.kind == efr::GBL_ZIGMON;
      } else if (strcmp(src, "builtin")) {
        err = "source: builtin or upload";
        return 400;
      }
      bool needConfirm = !ours || (!strcmp(src, "upload") && !uploadIsOurs);
      // (1.3.0) an older ZIGMon radio than the one running: confirmed (downgrade: true), as for the gateway's own
      {
        char run[12];
        efr32::runningVersion(run, sizeof run);
        efr::Image im;
        size_t bn = 0;
        const uint8_t* bd = !strcmp(src, "upload") ? up_ : efr32::builtinImage(&bn, nullptr);
        efr::describe(bd, !strcmp(src, "upload") ? upSize_ : bn, src, &im);
        if (im.kind == efr::GBL_ZIGMON && run[0] && efr::versionCmp(im.version, run) < 0 && !(in["downgrade"] | false)) {
          err = String("downgrade: ZIGMon radio ") + im.version + " is older than the running " + run + " (confirm the downgrade)";
          out["downgrade_required"] = true;
          return 400;
        }
      }
      const char* conf = in["confirm"] | "";
      if (needConfirm && strcmp(conf, CONFIRM)) {
        err = String("confirm: type ") + CONFIRM + " (this replaces the EFR32's firmware)";
        return 400;
      }
      bool ok;
      if (!strcmp(src, "upload")) {
        uint8_t* d = up_;
        size_t n = upSize_;
        up_ = nullptr;
        upSize_ = upGot_ = 0;
        ok = efr32::install(d, n, err);   // takes it over
      } else {
        ok = efr32::install(nullptr, 0, err);
      }
      if (!ok) return 409;
      LOGW(MOD, "installing a %s firmware on the EFR32 (web UI)", !strcmp(src, "upload") ? "uploaded" : "built-in ZIGMon radio");
      statusJson(out);
      return 202;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI ----------------------------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("  efr32radio [status]                 the EFR32: what it runs, its pins, counters");
    p.println("  efr32radio check | bootloader        look again | read the Gecko bootloader's version");
    p.println("  efr32radio install zigmon            install the built-in ZIGMon radio firmware");
    p.println("  efr32radio spectrum                  the Zigbee channels' noise");
    p.println("  efr32radio mode [<mode> REPLACE]     the radio mode: zigmon, zigbee_ncp, zigbee_router, thread_rcp");
    p.println("  efr32radio reset                     pulse the EFR32's RESET line (a bridge's client stays)");
    p.println("  efr32radio set <key> <value>         a setting (ble_rx, esp_scan, spectrum, tx_power, ...)");
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argc >= 2 ? argv[1] : "status";
    if (!strcmp(sub, "status") || argc == 1) {
      if (!enabled()) { p.println("efr32radio is off: `efr32radio on` (the EFR32 is held in reset meanwhile)"); return true; }
      char* a[1] = {(char*)"efr32"};
      efr32::cliRun(p, 1, a);
      return true;
    }
    if (!strcmp(sub, "check") || !strcmp(sub, "bootloader") || !strcmp(sub, "install")) {
      if (!enabled()) { p.println("switch it on first: `efr32radio on`"); return true; }
      if (!strcmp(sub, "install")) {
        efr32::Status s = efr32::status();
        if (s.firmware != efr::FW_ZIGMON && (argc < 4 || strcmp(argv[3], CONFIRM))) {
          p.printf("this replaces the EFR32's firmware (%s): `efr32radio install zigmon %s`\n", efr::firmwareLabel(s.firmware), CONFIRM);
          return true;
        }
      }
      char* a[3] = {(char*)"efr32", argv[1], argc >= 3 ? argv[2] : (char*)""};
      efr32::cliRun(p, argc >= 3 ? 3 : 2, a);
      return true;
    }
    if (!strcmp(sub, "reset")) {
      String err;
      if (!enabled()) p.println("switch it on first: `efr32radio on`");
      else if (efr32::resetRadio(err)) p.println("resetting the radio");
      else p.println(err);
      return true;
    }
    if (!strcmp(sub, "mode")) {   // (radio modes)
      if (argc < 3) {
        efr32::Status s = efr32::status();
        p.printf("radio mode %s: %s%s%s\n", efr::modeInfo(mode_).label, efr::modeStateName(s.modeState), s.detail[0] ? " - " : "", s.detail);
        for (int m = 0; m < efr::MODE_COUNT; m++) p.printf("  %-14s %s\n", efr::modeInfo(m).id, efr::modeInfo(m).label);
        p.println("switch: `efr32radio mode <mode> REPLACE` (zigmon: the built-in image; the others: their image pinned in the "
                  "signed firmware.json, fetched from GitHub; or upload a .gbl on the web page)");
        return true;
      }
      JsonDocument d(jsonAlloc());   // (1.3.0, RAM) PSRAM
      d["mode"] = argv[2];
      d["source"] = efr::modeFromId(argv[2]) == efr::MODE_ZIGMON ? "builtin" : "github";
      if (argc >= 4) d["confirm"] = argv[3];
      JsonDocument o(jsonAlloc());   // (1.3.0, RAM) PSRAM
      String err;
      int st = modeSet(d.as<JsonObjectConst>(), o.to<JsonObject>(), err, "CLI");
      p.println(st < 300 ? "switching: `efr32radio` shows the progress" : err.c_str());
      return true;
    }
    if (!strcmp(sub, "spectrum")) {
      int8_t z[16];
      efr32::zigbeeNoise(z);
      for (int i = 0; i < 16; i++) p.printf("  ch %2d  %4d dBm\n", 11 + i, z[i]);
      return true;
    }
    if (!strcmp(sub, "set") && argc == 4) {
      JsonDocument d(jsonAlloc());   // (1.3.0, RAM) PSRAM
      const char* k = argv[2];
      const char* v = argv[3];
      if (!strcmp(v, "true") || !strcmp(v, "on")) d[k] = true;
      else if (!strcmp(v, "false") || !strcmp(v, "off")) d[k] = false;
      else if ((isdigit((unsigned char)v[0]) || v[0] == '-') && strcmp(k, "sweep_step") && strcmp(k, "rf_path") && strcmp(k, "filters") &&
               strcmp(k, "ibeacon_uuid")) d[k] = atol(v);
      else d[k] = v;
      String err;
      if (!settingsSet(d.as<JsonObjectConst>(), err)) p.println(err);
      else p.println("saved");
      return true;
    }
    return false;
  }

 public:
  bool bleTxOn() const { return cfg_.bleTx != 0; }
  bool gfskOn() const { return cfg_.gfsk != 0; }

 private:
  Cfg cfg_;
  char filters_[96];
  uint8_t mode_ = efr::MODE_ZIGMON;                     // (radio modes) the mode, as saved
  efr32bridge::Config bridge_ = efr32bridge::defaults();
  uint8_t rfPath_ = 0;      // (1.3.0) the EFR32's 2.4 GHz RF path (RAIL_ConfigAntenna): 0, as an SDK project's default
  uint8_t* up_ = nullptr;
  char img_[efr::IMAGE_RECORD_MAX] = {0};   // (radio modes) recordImage
  uint8_t zpins_[4] = {0xFF, 0xFF, 0xFF, 0xFF};   // (1.3.2) the UART pins ZIGMon radio last reported: rx, tx, rts, cts (0xFF none)
  uint32_t zpinsAt_ = 0;
  size_t upSize_ = 0, upGot_ = 0;
  uint32_t tickAt_ = 0, beaconAt_ = 0, noiseAt_ = 0;
  uint8_t lastState_ = 0xFF;
  int16_t lastTemp_ = 0x7FFF;
  int8_t lastNoise_[16] = {0};

  static void boolField(JsonArray f, const char* key, const char* label, const char* help) { fieldOut(f, key, label, "bool", help); }
  static void numField(JsonArray f, const char* key, const char* label, const char* help, int mn, int mx, const char* unit) {
    JsonObject o = fieldOut(f, key, label, "number", help && *help ? help : nullptr);
    o["min"] = mn;
    o["max"] = mx;
    if (unit && *unit) o["unit"] = unit;
  }
  static bool num(JsonObjectConst in, const char* key, long mn, long mx, long* out, String& err) {
    JsonVariantConst v = in[key];
    if (v.isNull()) return true;
    if (!v.is<long>()) { err = String(key) + ": a number"; return false; }
    long x = v.as<long>();
    if (x < mn || x > mx) { err = String(key) + ": " + mn + " to " + mx; return false; }
    *out = x;
    return true;
  }
  static bool isZero(const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; i++)
      if (p[i]) return false;
    return true;
  }
  static void uuidText(const uint8_t u[16], char out[37]) {
    if (isZero(u, 16)) { out[0] = 0; return; }
    char* o = out;
    for (int i = 0; i < 16; i++) {
      if (i == 4 || i == 6 || i == 8 || i == 10) *o++ = '-';
      o += sprintf(o, "%02x", u[i]);
    }
  }
  static bool parseUuid(const char* t, uint8_t out[16]) {
    char hex[33];
    size_t k = 0;
    for (; *t; t++) {
      if (*t == '-') continue;
      if (!isxdigit((unsigned char)*t) || k >= 32) return false;
      hex[k++] = *t;
    }
    if (k != 32) return false;
    hex[32] = 0;
    for (int i = 0; i < 16; i++) {
      char b[3] = {hex[2 * i], hex[2 * i + 1], 0};
      out[i] = (uint8_t)strtoul(b, nullptr, 16);
    }
    return true;
  }
  // "A4:C1:38, E2:15" -> prefixes
  static bool parseFilters(const char* t, efr32::Want* w, String& err) {
    w->nf = 0;
    const char* p = t;
    while (*p) {
      while (*p == ' ' || *p == ',') p++;
      if (!*p) break;
      uint8_t len = 0;
      uint8_t* pre = w->fpre[w->nf];
      while (*p && *p != ',') {
        if (*p == ':' || *p == '-' || *p == ' ') { p++; continue; }
        if (!isxdigit((unsigned char)p[0]) || !isxdigit((unsigned char)p[1]) || len >= 6) {
          err = "filters: address prefixes of whole bytes (A4:C1:38), comma-separated";
          return false;
        }
        char b[3] = {p[0], p[1], 0};
        pre[len++] = (uint8_t)strtoul(b, nullptr, 16);
        p += 2;
      }
      if (len) {
        if (w->nf >= efr::MAX_FILTERS) { err = "filters: at most 8"; return false; }
        w->flen[w->nf++] = len;
      }
    }
    return true;
  }

  efr32::Want want() {
    efr32::Want w = efr32::defaults();
    w.bleRx = cfg_.bleRx != 0;
    w.rssiMin = cfg_.rssiMin;
    w.dedupMs = cfg_.dedupMs;
    String e;
    parseFilters(filters_, &w, e);
    w.spectrum = cfg_.spectrum != 0;
    w.sweepStep = cfg_.sweepStep;
    w.sweepPeriodMs = cfg_.sweepMs;
    w.txDdbm = (int16_t)(cfg_.txDbm * 10);
    w.antenna = rfPath_;
    // (1.5.0) what the submodules that are on ask
    RadioNeeds n;
    memset(&n, 0, sizeof n);
    for (uint8_t i = 0; i < nUsers_; i++) {
      RadioNeeds u;
      memset(&u, 0, sizeof u);
      users_[i](u);
      n.zbMask |= u.zbMask;
      if (u.zbDwellMs > n.zbDwellMs) n.zbDwellMs = u.zbDwellMs;
      n.zbBadFcs |= u.zbBadFcs;
      n.bleExt |= u.bleExt;
      if (u.busyDbm && (!n.busyDbm || u.busyDbm < n.busyDbm)) n.busyDbm = u.busyDbm;
      n.spectrum |= u.spectrum;
    }
    w.zbMask = n.zbMask;
    if (n.zbDwellMs) w.zbDwellMs = n.zbDwellMs;
    w.zbBadFcs = n.zbBadFcs;
    w.bleExt = n.bleExt;
    if (n.bleExt) w.bleRx = true;   // Bluetooth long range is the BLE receiver's: it runs while that submodule is on
    w.busyDbm = n.busyDbm;
    if (n.spectrum) w.spectrum = true;
    return w;
  }

 public:
  // (1.5.0) the submodules' asks
  void addUser(RadioNeedsFn fn) {
    for (uint8_t i = 0; i < nUsers_; i++) if (users_[i] == fn) return;
    if (nUsers_ < sizeof users_ / sizeof users_[0]) users_[nUsers_++] = fn;
  }
  void refresh() { if (enabled()) efr32::setWant(want()); }

 private:
  RadioNeedsFn users_[12] = {};
  uint8_t nUsers_ = 0;

  void save() {
    Preferences p;
    if (!p.begin(NVS, false)) return;
    p.putBytes("cfg", &cfg_, sizeof cfg_);
    p.putString("flt", filters_);
    p.putUChar("rfp", rfPath_);
    p.putUChar("mode", mode_);
    p.putUShort("bport", bridge_.portZigbee);
    p.putUShort("tport", bridge_.portThread);
    p.putString("ballow", bridge_.allow);
    p.putBool("beth", bridge_.ethOnly);
    p.putString("img", img_);
    p.putBytes("zpins", zpins_, sizeof zpins_);   // (1.3.2)
    p.putUInt("zpat", zpinsAt_);
    p.end();
  }

  // (radio modes) what a switch installs, kept to name the running image ("EmberZNet router 8.0.3.0 (64 children)"): its mode,
  // product, version and file name (from the pin, or the uploaded file's name), (variants) its variant and the variant's
  // label ("" the standard build) and (1.3.2) the SHA-256 of the image written. Recorded only once the switch has begun
  // (efr::makeImageRecord keeps only file-name characters).
  void recordImage(int m, const char* product, const char* version, const char* file, const char* variant = "", const char* label = "",
                   const char* sha256 = "") {
    efr::ImageRecord r;
    efr::makeImageRecord(&r, m, product, version, file, variant, label, sha256);
    efr::formatImageRecord(r, img_, sizeof img_);
  }
  // the image of the current mode, when the last switch recorded it. (1.3.2) A record without its variant (from before
  // variants, an upload, a switch that lost it) is matched against the pins by its SHA-256 (else its file's name): the
  // variant found is kept (saved) so it survives. image.build_known false: which build runs is not known.
  void imageJson(JsonObject o) {
    efr::ImageRecord r;
    if (!efr::parseImageRecord(img_, &r) || strcmp(r.mode, efr::modeInfo(mode_).id)) { o["image"] = nullptr; return; }
    efr::ThirdParty* pins = (efr::ThirdParty*)bigAlloc(sizeof(efr::ThirdParty) * efr::MAX_THIRD_PARTY);
#if GW_WITH_GECKO
    int n = pins ? ghupdate::radioModePins(pins, efr::MAX_THIRD_PARTY) : 0;
#else
    int n = 0;
#endif
    bool known = false;
    if (efr::resolveImageRecord(&r, pins, n, &known)) {
      char was[sizeof img_];
      copyStr(was, sizeof was, img_);
      efr::formatImageRecord(r, img_, sizeof img_);
      if (strcmp(was, img_)) {
        LOGI(MOD, "the running image's record completed: %s%s%s", r.product, r.variant[0] ? " " : "", r.variant);
        save();
      }
    }
    bigFree(pins);
    JsonObject im = o["image"].to<JsonObject>();
    if (*r.product) im["product"] = r.product;
    if (*r.version) im["version"] = r.version;
    if (*r.file) im["file"] = r.file;
    // (variants) "" the standard build (also for a record from before variants)
    im["variant"] = r.variant;
    if (*r.variant) im["variant_label"] = *r.label ? r.label : r.variant;
    if (*r.sha256) im["sha256"] = r.sha256;
    im["build_known"] = known;
  }

  void freeUpload() {
    if (up_) bigFree(up_);
    up_ = nullptr;
    upSize_ = upGot_ = 0;
  }

  static void ourMac(uint8_t mac[6]) {
    uint64_t m = ESP.getEfuseMac();
    for (int i = 0; i < 6; i++) mac[i] = (uint8_t)(m >> (8 * i));
    mac[0] |= 0xC0;    // a random static address (the top two bits 11)
    mac[5] ^= 0x5A;    // not the ESP32's own
  }

  void sendBeacon(const efr32::Status& s) {
    uint8_t a[31];
    uint8_t n = 0;
    a[n++] = 2; a[n++] = 0x01; a[n++] = 0x06;   // flags
    if (cfg_.beacon == BC_IBEACON) {
      a[n++] = 26; a[n++] = 0xFF; a[n++] = 0x4C; a[n++] = 0x00; a[n++] = 0x02; a[n++] = 0x15;
      memcpy(a + n, cfg_.uuid, 16);
      n += 16;
      a[n++] = (uint8_t)(cfg_.major >> 8); a[n++] = (uint8_t)cfg_.major;
      a[n++] = (uint8_t)(cfg_.minor >> 8); a[n++] = (uint8_t)cfg_.minor;
      a[n++] = (uint8_t)(int8_t)-59;   // the measured power at 1 m (a typical value)
    } else {
      // BTHome v2 (bthome.io): service data 0xFCD2, device info 0x40 (unencrypted), 0x02 temperature (0.01 C)
      int16_t t = s.haveInfo && s.info.tempC10 != 0x7FFF ? (int16_t)(s.info.tempC10 * 10) : 0;
      a[n++] = 7; a[n++] = 0x16; a[n++] = 0xD2; a[n++] = 0xFC; a[n++] = 0x40;
      a[n++] = 0x02; a[n++] = (uint8_t)t; a[n++] = (uint8_t)(t >> 8);
      const char* nm = "ZIGMon";
      a[n++] = (uint8_t)(strlen(nm) + 1); a[n++] = 0x09;
      memcpy(a + n, nm, strlen(nm));
      n += (uint8_t)strlen(nm);
    }
    uint8_t mac[6];
    ourMac(mac);
    efr32::bleAdvertise(1, a, n, cfg_.beaconMs, 0, true, mac);
  }

  void emitNoise(uint8_t ch, const char* what) {
    char eid[32];
    snprintf(eid, sizeof eid, "efr32radio.noise_%u", ch);
    events::emitEntity(eid, what);
  }

  void statusState(JsonObject st) {
    efr32::Status s = efr32::status();
    st["available"] = true;
    st["value"] = efr32::stateName(s.state);
    st["busy"] = s.state == efr32::S_FLASHING || s.state == efr32::S_STARTING;
    JsonObject a = st["attrs"].to<JsonObject>();
    a["firmware"] = efr::firmwareName(s.firmware);
    a["mode"] = efr::modeInfo(mode_).id;
    if (s.state == efr32::S_ROUTER) {   // (radio modes) the router's network and children, when its console answers
      JsonDocument rd(jsonAlloc());   // (1.3.0, RAM) PSRAM
      efr32::routerJson(rd.to<JsonObject>());
      if (!rd["network"].isNull()) a["zigbee_network"] = rd["network"]["state"];
      if (!rd["children"].isNull()) a["children"] = rd["children"]["used"];
    }
    if (s.haveInfo) {
      char v[12];
      snprintf(v, sizeof v, "%u.%u.%u", s.info.ver[0], s.info.ver[1], s.info.ver[2]);
      a["version"] = v;
      if (s.info.tempC10 != 0x7FFF) a["temperature"] = s.info.tempC10 / 10.0;
      if (efr::txKnown(s.info.txDdbm)) a["tx_power"] = s.info.txDdbm / 10.0;
      a["adverts"] = s.info.rxAdv;
    }
    if (cfg_.spectrum) {
      JsonDocument d(jsonAlloc());   // (1.3.0, RAM) PSRAM
      efr32::spectrumJson(d.to<JsonObject>(), false);
      if (d["best_zigbee"].as<int>()) a["best_zigbee"] = d["best_zigbee"].as<int>();
      if (d["best_wifi"].as<int>()) a["best_wifi"] = d["best_wifi"].as<int>();
    }
    st["last"] = nullptr;
  }

  void tempState(JsonObject st) {
    efr32::Status s = efr32::status();
    bool ok = s.state == efr32::S_READY && s.haveInfo && s.info.tempC10 != 0x7FFF;
    st["available"] = ok;
    if (ok) st["value"] = s.info.tempC10 / 10.0;
    else st["value"] = nullptr;
    st["busy"] = false;
    st["attrs"].to<JsonObject>();
    st["last"] = nullptr;
  }

  static void noiseState(int8_t v, JsonObject st) {
    bool ok = v > efr::Spectrum::FLOOR;
    st["available"] = ok;
    if (ok) st["value"] = v;
    else st["value"] = nullptr;
    st["busy"] = false;
    st["attrs"].to<JsonObject>();
    st["last"] = nullptr;
  }

  void uploadInfo(JsonObject o) {
    efr::GblInfo gi;
    const char* why = efr::gblCheck(up_, upSize_, &gi);
    o["size"] = gi.size;
    o["kind"] = efr::gblKindName(gi.kind);
    o["product"] = gi.product;
    o["app_type"] = gi.appType;
    char v[16];
    snprintf(v, sizeof v, "0x%08lX", (unsigned long)gi.appVersion);
    o["app_version"] = v;
    o["signed"] = gi.signedImage;
    o["encrypted"] = gi.encrypted;
    if (why) o["problem"] = why;
  }

  // ---- (radio modes, PROTOCOL.md 14.8) ------------------------------------------------------------------------------
 public:
  void modeJson(JsonObject o) {
    efr32::Status s = efr32::status();
    const efr::ModeInfo& cur = efr::modeInfo(mode_);
    o["available"] = efr32::available();
    o["module_on"] = enabled();
    o["mode"] = cur.id;
    o["label"] = cur.label;
    o["state"] = efr32::stateName(s.state);
    o["mode_state"] = s.state == efr32::S_STARTING || s.state == efr32::S_FLASHING || s.state == efr32::S_OFF
                          ? (s.state == efr32::S_OFF ? "off" : "starting") : efr::modeStateName(s.modeState);
    o["firmware"] = efr::firmwareName(s.firmware);
    o["firmware_label"] = efr::firmwareLabel(s.firmware);
    o["detail"] = s.detail;
    o["note"] = s.note;
    o["radio_resets"] = s.radioResets;
    o["zigmon_features"] = mode_ == efr::MODE_ZIGMON;   // BLE, GFSK, spectrum: only as ZIGMon radio
    o["chip"] = "EFR32MG26";
    o["bootloader"] = s.bootloader;
    imageJson(o);   // (radio modes) the image the last switch installed for this mode, when known
    pinsJson(o, true);   // (1.3.2) ZIGMon radio's UART pins, the image's, whether they fit
    {   // (1.3.2) the UART's layout for what runs: the image's own (swapped on the SLZB-06Mg26U for the community images)
      const efr32::Wiring& w = efr32::wiring();
      efr::UartLayout want = efr::uartLayout(mode_, GW_BOARD_KEY, false, w.tx, w.rx, w.rts, w.cts);
      JsonObject u = o["uart"].to<JsonObject>();
      u["tx"] = s.uartTx || s.uartRx ? s.uartTx : w.tx;   // the ESP32 GPIOs it uses now
      u["rx"] = s.uartTx || s.uartRx ? s.uartRx : w.rx;
      u["swapped"] = s.uartSwapped;
      u["image_swapped"] = want.swapped;   // what the mode's image wants (in place once it was started)
      char words[160];
      if (efr::layoutWords(want, mode_, GW_BOARD_KEY, words, sizeof words)) u["layout"] = words;
    }
    if (s.state == efr32::S_FLASHING && s.switchTo >= 0) {
      JsonObject sw = o["switch"].to<JsonObject>();
      sw["to"] = efr::modeInfo(s.switchTo).id;
      sw["from"] = efr::modeInfo(s.switchFrom).id;
      sw["phase"] = s.flashPhase;
      sw["progress"] = s.flashTotal ? (unsigned)(100ull * s.flashSent / s.flashTotal) : 0;
    } else {
      o["switch"] = nullptr;
    }
    JsonObject last = o["last"].to<JsonObject>();
    last["ok"] = s.flashOk;
    last["msg"] = s.flashResult;
    last["at"] = s.flashAt;
    last["restored"] = s.flashRestored;
    JsonObject gh = o["github"].to<JsonObject>();
    ghupdate::radioModeStatus(gh);
    JsonArray ms = o["modes"].to<JsonArray>();
    for (int m = 0; m < efr::MODE_COUNT; m++) {
      const efr::ModeInfo& mi = efr::modeInfo(m);
      JsonObject e = ms.add<JsonObject>();
      e["id"] = mi.id;
      e["label"] = mi.label;
      e["product"] = mi.product;
      e["third_party"] = mi.thirdParty;
      e["bridge"] = mi.bridge;
      if (mi.bridge) e["port"] = m == efr::MODE_THREAD_RCP ? bridge_.portThread : bridge_.portZigbee;
      if (mi.baud && m != efr::MODE_ZIGMON) e["baud"] = mi.baud;
      if (mi.swFlow) e["flow"] = "software";
      bool pinned = false;
      JsonArray imgs = gh["images"].as<JsonArray>();
      for (JsonObject im : imgs)
        if (!strcmp(im["mode"] | "", mi.id)) pinned = true;
      // where its image comes from: built in (ZIGMon radio), pinned in the signed firmware.json (fetched), or by hand
      e["image"] = m == efr::MODE_ZIGMON ? "builtin" : pinned ? "pinned" : "upload";
      e["warning"] = efr::leaveWarning(mode_, m);
    }
    JsonObject b = o["bridge"].to<JsonObject>();
    efr32bridge::json(b);
    b["running"] = s.state == efr32::S_BRIDGE;
    JsonObject u = o["upload"].to<JsonObject>();
    u["size"] = (uint32_t)upSize_;
    u["got"] = (uint32_t)upGot_;
    if (up_ && upGot_ == upSize_) uploadInfo(u["image"].to<JsonObject>());
    o["confirm_word"] = efr::CONFIRM_SWITCH;
  }

  // (variants) what ZIGMon's repository sent (core_radiofw), recorded as a switch from here: kept for the page
  void recordSent(int m, const char* product, const char* version, const char* file, const char* variant, const char* label,
                  const char* sha256) {
    recordImage(m, product && *product ? product : efr::modeInfo(m).product, version, file, variant, label, sha256);
    save();
  }
  // {mode, source: "builtin"|"upload"|"github"|"none", confirm, variant?}. "none": the mode set, nothing written (its image is
  // there already); every other writes the EFR32 and wants the typed confirm, as leaving a coordinator does in any case.
  // (variants) variant: which pin of the mode github installs ("" or none: the standard build), or what an upload is.
  int modeSet(JsonObjectConst in, JsonObject out, String& err, const char* who) {
    if (!enabled()) { err = "switch the EFR32 radio module on first"; return 409; }
    int m = efr::modeFromId(in["mode"] | "");
    if (m < 0) { err = "mode: zigmon, zigbee_ncp, zigbee_router or thread_rcp"; return 400; }
    const char* variant = in["variant"] | "";
    if (!gh::variantOk(variant)) { err = "variant: a pinned variant's name (64children), or none for the standard build"; return 400; }
    if (*variant && m == efr::MODE_ZIGMON) { err = "variant: ZIGMon radio has none"; return 400; }
    const char* src = in["source"] | "";
    const char* conf = in["confirm"] | "";
    bool writes = strcmp(src, "none") != 0;
    bool leaves = *efr::leaveWarning(mode_, m) != 0;
    if ((writes || leaves) && strcmp(conf, efr::CONFIRM_SWITCH)) {
      err = String("confirm: type ") + efr::CONFIRM_SWITCH + (writes ? " (this replaces the EFR32's firmware)" : "") +
            (leaves ? String(". ") + efr::leaveWarning(mode_, m) : String(""));
      out["warning"] = efr::leaveWarning(mode_, m);
      return 400;
    }
    if (efr32::status().state == efr32::S_FLASHING) { err = "an install is already running"; return 409; }
    if (!strcmp(src, "none")) {
      mode_ = (uint8_t)m;
      save();
      efr32::setMode(m);
      blescan::setEspScan(cfg_.espScan || !cfg_.bleRx || mode_ != efr::MODE_ZIGMON);
      LOGW(MOD, "radio mode set to %s, nothing installed (%s)", efr::modeInfo(m).id, who);
      modeJson(out);
      return 202;
    }
    if (!strcmp(src, "github")) {
      if (m == efr::MODE_ZIGMON) { err = "source: ZIGMon radio is built in (builtin), or from GitHub on the Radio firmware card"; return 400; }
      int st = ghupdate::startRadioMode(m, variant, who, err);
      if (st) return st;
      // (1.3.2) nothing recorded yet: the job records the pin once its image is fetched, checked and its switch has begun
      // (a record written here named a build that a failed download never installed, and lost the running one's variant)
      LOGW(MOD, "switching the radio to %s%s%s: its pinned image from GitHub (%s)", efr::modeInfo(m).id, *variant ? " " : "", variant, who);
      modeJson(out);
      return 202;
    }
    uint8_t* d = nullptr;
    size_t n = 0;
    char upSha[65] = {0};
    if (!strcmp(src, "upload")) {
      if (!up_ || upGot_ != upSize_) { err = "no complete upload: upload the mode's .gbl first"; return 409; }
      efr::GblInfo gi;
      const char* why = efr::gblCheck(up_, upSize_, &gi);
      if (!why) why = efr::imageForMode(m, gi.kind, true);
      if (why) { err = why; return 400; }
      d = up_;
      n = upSize_;
      up_ = nullptr;
      upSize_ = upGot_ = 0;
      // (1.3.2) its SHA-256: a pinned build is told by it (efr::resolveImageRecord), whatever the file is called
      crypto::Sha256 hs;
      hs.begin();
      hs.update(d, n);
      uint8_t dig[32];
      hs.finish(dig);
      for (int i = 0; i < 32; i++) snprintf(upSha + 2 * i, 3, "%02x", dig[i]);
    } else if (strcmp(src, "builtin") || m != efr::MODE_ZIGMON) {
      err = "source: builtin (ZIGMon radio), github (a pinned image), upload or none";
      return 400;
    }
    bool uploaded = d != nullptr;
    if (!efr32::switchMode(m, d, n, uploaded ? "upload" : "builtin", err)) return 409;   // takes d over
    if (uploaded) {   // (1.3.2) an upload: recorded once its switch has begun (the file's name says the version)
      recordImage(m, efr::modeInfo(m).product, "", in["name"] | "", variant, in["variant_label"] | "", upSha);
      save();
    }
    LOGW(MOD, "switching the radio to %s (%s image, %s)", efr::modeInfo(m).id, src, who);
    modeJson(out);
    return 202;
  }

 private:
  // (1.3.2) ZIGMon radio's UART pins as last reported, and - in a third-party mode - the image's pins against them
  void pinsJson(JsonObject o, bool withImage) {
    if (zpins_[1] != 0xFF) {
      JsonObject z = o["zigmon_pins"].to<JsonObject>();
      const char* keys[4] = {"rx", "tx", "rts", "cts"};
      for (int k = 0; k < 4; k++) {
        char pn[6];
        efr::pinName(zpins_[k], pn);
        z[keys[k]] = pn;
      }
      z["at"] = zpinsAt_;
    }
    uint8_t ir, it;
    if (!withImage || mode_ == efr::MODE_ZIGMON || !efr::imagePins(mode_, GW_BOARD_KEY, &ir, &it)) return;
    JsonObject ip = o["image_pins"].to<JsonObject>();
    char pn[6];
    efr::pinName(ir, pn);
    ip["rx"] = pn;
    efr::pinName(it, pn);
    ip["tx"] = pn;
    ip["source"] = "the image's manifest (efr32/third_party_images.json)";
    char hint[300];
    if (zpins_[1] != 0xFF && efr::pinsHint(zpins_[0], zpins_[1], ir, it, hint, sizeof hint)) o["pins_hint"] = hint;
  }

#if GW_RADIO_TI
  // (1.9.0) the Radio firmware card's JSON for the CC2652P: ZIGMon radio is one of its pinned images (Images from GitHub);
  // nothing built in, nothing offered by ZIGMon
  // (1.10.0) the CC2652P's GitHub state on the fw answer (its images are its mode's pins: "mode".github lists them)
  void tiFwGithub(JsonObject o) {
    JsonDocument t(jsonAlloc());
    ghupdate::radioTiStatus(t.to<JsonObject>());
    JsonObject g = o["github"].to<JsonObject>();
    g["enabled"] = t["enabled"];
    g["url"] = t["url"];
    g["available"] = t["available"];
    g["state"] = t["state"] | "idle";
  }
#endif

  void statusJson(JsonObject o) {
    efr32::Status s = efr32::status();
    pinsJson(o, false);   // (1.3.2)
    o["state"] = efr32::stateName(s.state);
    o["chip"] = GW_RADIO_TI ? "cc2652p" : "efr32mg26";   // (1.9.0) the SLZB-06U: its firmware and modes on the Zigbee radio page
    o["mode"] = efr::modeInfo(mode_).id;   // (radio modes)
    o["firmware"] = efr::firmwareName(s.firmware);
    o["firmware_label"] = efr::firmwareLabel(s.firmware);
    o["note"] = s.note;
    o["bootloader"] = s.bootloader;
    o["on"] = enabled();
    if (s.haveInfo) {
      const efr::Info& i = s.info;
      JsonObject f = o["info"].to<JsonObject>();
      char v[12];
      snprintf(v, sizeof v, "%u.%u.%u", i.ver[0], i.ver[1], i.ver[2]);
      f["version"] = v;
      f["uptime"] = i.uptimeS;
      if (i.tempC10 != 0x7FFF) f["temperature"] = i.tempC10 / 10.0;
      if (efr::txKnown(i.txDdbm)) f["tx_power"] = i.txDdbm / 10.0;   // (1.3.0) absent = "not set"
      f["rx_adv"] = i.rxAdv;
      f["rx_gfsk"] = i.rxGfsk;
      f["tx"] = i.tx;
      f["dropped"] = i.dropped;
      f["bad_frames"] = i.badFrames;
      f["radio_error"] = i.radioErr;
      f["flow"] = i.flow != 0;
      char part[12];
      snprintf(part, sizeof part, "0x%06lX", (unsigned long)i.part);
      f["part"] = part;
      f["flash_kb"] = i.flashKb;
      if (i.hasMem) {   // (ZIGMon radio 1.1.5) its memory
        JsonObject m = f["memory"].to<JsonObject>();
        m["ram_kb"] = i.ramKb;
        m["ram_used"] = i.ramUsed;
        m["stack_size"] = i.stackSize;
        m["stack_free"] = i.stackFree;
        if (i.imageBytes) m["image_bytes"] = i.imageBytes;
      }
      JsonArray caps = f["caps"].to<JsonArray>();
      static const struct { uint16_t bit; const char* name; } C[] = {
          {efr::CAP_BLE_RX, "ble_rx"}, {efr::CAP_BLE_TX, "ble_tx"}, {efr::CAP_GFSK, "gfsk"}, {efr::CAP_ENERGY, "energy"},
          {efr::CAP_250K, "250k"}, {efr::CAP_2M, "2m"}, {efr::CAP_FLOW, "flow"}, {efr::CAP_TEMP, "temp"}};
      for (auto& c : C)
        if (i.caps & c.bit) caps.add(c.name);
      if (i.hasExt) {   // (ZIGMon radio 1.0.1) where the radio stands, where packets go
        JsonObject r = f["radio"].to<JsonObject>();
        r["rail_init"] = i.railInit;
        if (i.railInit) r["rail_init_step"] = efr::railStep(i.railInit);   // (1.3.0) the step by its name
        r["cal_status"] = i.calStatus;
        r["pa_status"] = i.paStatus;
        r["power_status"] = i.powerStatus;
        r["ant_status"] = i.antStatus;
        r["rf_path"] = i.rfPath;
        r["rx_status"] = i.rxStatus;
        if (i.rxStatus && i.rxStatus != 0xFF) r["rx_status_name"] = efr::railStatusName(i.rxStatus);
        r["state"] = efr::radioStateName(i.radioState);
        r["hfxo_ready"] = (i.hfxo & 1) != 0;
        r["hfxo_sysclk"] = (i.hfxo & 2) != 0;
        r["dcdc"] = (i.hfxo & 4) != 0;
        r["cpu_mhz"] = i.cpuMhz;
        r["boot_basepri"] = i.bootBasepri;
        r["boot_primask"] = i.bootPrimask;
        if (efr::txKnown(i.txActual)) r["tx_actual"] = i.txActual / 10.0;
        if (i.lastError) {
          r["last_error_step"] = efr::railStep((uint8_t)(i.lastError >> 24));
          r["last_error"] = (uint32_t)(i.lastError & 0xFFFFFF);
          r["last_error_name"] = efr::railStatusName(i.lastError & 0xFFFFFF);   // RAIL_Status_t is an sl_status_t
        }
        if (i.hasCrash) {   // (1.5.1, ZIGMon radio 1.1.1) what ended its run before this one
          char t[200];
          efr::crashText(i.crash, t, sizeof t);
          r["last_crash"] = t;
        }
        JsonObject rx = f["rx"].to<JsonObject>();
        rx["starts"] = i.rxStarts;
        rx["packets"] = i.rxPackets;
        rx["crc_failed"] = i.rxCrc;
        rx["queue_lost"] = i.rxLost;
        rx["filtered"] = i.filtered;
        rx["duplicates"] = i.dupes;
        rx["not_adverts"] = i.notAdv;
        rx["forwarded"] = i.rxAdv;
        rx["rssi_samples"] = i.rssiValid;
        rx["rail_events"] = i.railEvents;
      }
      JsonObject pins = f["pins"].to<JsonObject>();
      const char* keys[4] = {"rx", "tx", "rts", "cts"};
      for (int k = 0; k < 4; k++) {
        char pn[6];
        efr::pinName(i.pins[k], pn);
        pins[keys[k]] = pn;
      }
    }
    JsonObject c = o["counters"].to<JsonObject>();
    c["adverts"] = s.advs;
    c["gfsk"] = s.gfsk;
    c["sweeps"] = s.sweeps;
    c["lost"] = s.lost;
    c["requests"] = s.requests;
    c["timeouts"] = s.timeouts;
    c["boot_requests"] = s.bootRequests;   // (1.3.0) while it started: not losses
    c["boot_timeouts"] = s.bootTimeouts;
    c["resets"] = s.resets;
    JsonArray dr = o["drove"].to<JsonArray>();
    for (int k = 0; k < 4; k++) dr.add(s.drovePins[k]);
    JsonObject fl = o["install"].to<JsonObject>();
    fl["running"] = s.state == efr32::S_FLASHING;
    fl["total"] = s.flashTotal;
    fl["sent"] = s.flashSent;
    fl["kind"] = efr::gblKindName(s.flashKind);
    fl["ok"] = s.flashOk;
    fl["result"] = s.flashResult;
    fl["at"] = s.flashAt;
    fl["phase"] = s.flashPhase;
    fl["source"] = s.flashSource;
    fl["version"] = s.flashVersion;
    fl["from"] = s.flashFrom;
    fl["restored"] = s.flashRestored;
    if (s.keptVersion[0]) {
      JsonObject k = o["kept"].to<JsonObject>();
      k["version"] = s.keptVersion;
      k["size"] = s.keptSize;
      k["data_partition"] = s.keptOnData;
    }
    o["have_info"] = s.haveInfo;
    o["rf_path"] = rfPath_;
    JsonObject lt = o["link_test"].to<JsonObject>();
    lt["running"] = s.pingRunning;
    lt["sent"] = s.ping.sent;
    lt["answered"] = s.ping.answered;
    lt["retried"] = s.ping.retried;
    if (s.ping.answered) {
      lt["min_us"] = s.ping.minUs;
      lt["avg_us"] = s.ping.avgUs();
      lt["max_us"] = s.ping.maxUs;
    }
    lt["at"] = s.pingAt;
    JsonObject stj = o["self_test"].to<JsonObject>();
    stj["running"] = s.selfTestRunning;
    stj["at"] = s.selfTestAt;
    if (s.selfTestAt) stj["verdict"] = s.selfTestVerdict;
    if (s.haveSelfTest) {
      const efr::SelfTest& t = s.selfTest;
      stj["rx_status"] = t.rxStatus;
      if (t.rxStatus && t.rxStatus != 0xFF) stj["rx_status_name"] = efr::railStatusName(t.rxStatus);
      if (t.rxStep) stj["rx_step"] = efr::railStep(t.rxStep);
      stj["radio_state"] = efr::radioStateName(t.radioState);
      stj["rssi_valid"] = t.valid;
      stj["rssi_invalid"] = t.invalid;
      if (t.valid) {
        stj["rssi_min"] = t.rssiMin;
        stj["rssi_max"] = t.rssiMax;
        stj["rssi_avg"] = t.rssiAvg;
      }
      stj["tx_status"] = t.txStatus;
      if (t.txStatus && t.txStatus != 0xFF) stj["tx_status_name"] = efr::railStatusName(t.txStatus);
      if (t.txStep) stj["tx_step"] = efr::railStep(t.txStep);
      stj["tx_done"] = t.txDone == 1 ? "sent" : t.txDone == 2 ? "failed" : "none";
      stj["tx_ms"] = t.txMs;
      stj["rail_events"] = t.railEvents;
      stj["rx_packets"] = t.rxPackets;
      stj["rf_path"] = t.rfPath;
    }
    JsonObject b = o["builtin"].to<JsonObject>();
    b["version"] = EFR32_FW_VERSION;
    b["size"] = EFR32_FW_SIZE;
    b["sha256"] = EFR32_FW_SHA256;
    JsonObject u = o["upload"].to<JsonObject>();
    u["size"] = (uint32_t)upSize_;
    u["got"] = (uint32_t)upGot_;
    if (up_ && upGot_ == upSize_) uploadInfo(u["image"].to<JsonObject>());
    blescan::Stats bs = blescan::stats();
    JsonObject sc = o["scanner"].to<JsonObject>();
    sc["esp_scan"] = bs.espScan;
    sc["external"] = bs.external;
    sc["adverts"] = bs.adverts;
    sc["listeners"] = bs.listeners;
    o["confirm_word"] = CONFIRM;
  }
};

Efr32Radio& efrMod() {   // (1.3.0, RAM) in PSRAM, made on first use (was a static in internal RAM)
  static Efr32Radio* p = bigNew<Efr32Radio>();
  return *p;
}

}  // namespace

Module* efr32radioModule() { return &efrMod(); }

void efr32radioAddUser(RadioNeedsFn fn) { efrMod().addUser(fn); }
void efr32radioRefresh() { efrMod().refresh(); }
bool efr32radioReady() {
  return efrMod().enabled() && efr32::mode() == efr::MODE_ZIGMON && efr32::state() == efr32::S_READY;
}
const char* efr32radioWhy(uint16_t needCap) {
  if (!efrMod().enabled()) return "off";
  if (efr32::mode() != efr::MODE_ZIGMON) return "mode";
  efr32::State st = efr32::state();
  if (st != efr32::S_READY) return efr32::stateName(st);
  if (needCap && !(efr32::caps() & needCap)) return "old";
  return "ready";
}

bool efr32radioBleTx() { return efrMod().enabled() && efrMod().bleTxOn() && efr32::bleTxReady(); }

bool efr32radioGfsk() { return efrMod().enabled() && efrMod().gfskOn() && efr32::mode() == efr::MODE_ZIGMON; }

void efr32radioModeJson(JsonObject o) { efrMod().modeJson(o); }

int efr32radioModeSet(JsonObjectConst in, JsonObject out, String& err, const char* who) { return efrMod().modeSet(in, out, err, who); }

void efr32radioRecordSent(int mode, const char* product, const char* version, const char* file, const char* variant, const char* label,
                          const char* sha256) {
  efrMod().recordSent(mode, product, version, file, variant, label, sha256 ? sha256 : "");
}

int efr32radioReset(String& err) {
  if (!efrMod().enabled()) { err = "the EFR32 radio module is off"; return 409; }
  return efr32::resetRadio(err) ? 202 : 409;
}

bool efr32radioAdvertise(const uint8_t* adv, uint8_t n, uint16_t ms) {
  uint64_t m = ESP.getEfuseMac();
  uint8_t mac[6];
  for (int i = 0; i < 6; i++) mac[i] = (uint8_t)(m >> (8 * i));
  mac[0] |= 0xC0;
  mac[5] ^= 0xA5;   // the Light remotes' own random static address (not the beacon's)
  uint16_t count = (uint16_t)(ms / 20 ? ms / 20 : 1);
  return efr32::bleAdvertise(0, adv, n, 20, count, true, mac);
}

}  // namespace gw

#endif  // GW_WITH_EFR32
