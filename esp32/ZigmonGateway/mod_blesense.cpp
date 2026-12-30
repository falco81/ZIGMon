// ZIGMon ESP32 Gateway - the `blesense` module (PROTOCOL.md 11.3, 11.10): BLE thermometers and sensors.
//
// Passive: it pairs with nothing and connects to nothing. The shared scanner (core_blescan.h)
// hands it every advertisement; a configured device's packets are decoded (blesense_parse.h)
// into its entity "blesense.<id>", a `sensor` whose value is the temperature (when it has one)
// and whose attrs are what the device reports (temperature, humidity, battery, ... and, 1.3.0, every
// BTHome quantity), rssi. A device is unavailable after 15 minutes without a packet. "Learn" lists
// every device around whose packets it can read, with RSSI and values; (1.3.0) its scan is active,
// so a device's name (a Shelly BLU's "SBHT-003C") comes with its scan response.
//
// (1.3.0) A device's events and binary sensors are entities of their own:
//   blesense.<id>_<binary>   binary_sensor (motion, window, opening, smoke, ...), device_class
//   blesense.<id>_button     button with "input": true - its presses (press, double_press, ...) as
//                            "press" events; blesense.<id>_button1.._button4 for a device of several
//   blesense.<id>_dimmer     the same for a dimmer's turns (rotate_left / rotate_right, attr steps)
// They appear when the device first sends them ("added"), and are kept (NVS). A device's 16-byte key
// (BTHome encryption, a MiBeacon bindkey) decrypts its frames; the key is write-only (shown ••xx) and
// never logged. BTHome's packet id drops a repeated frame; an encrypted frame's counter a replayed one.
// Presses, dimmer turns and binary changes are local events too (core_localevents.h).
//
// Memory: the device list (what the user configured) is a small static table, so an off module
// can still be configured; the readings and the learn list are allocated in PSRAM (when the board
// has it) only while the module is on.
#include "gw_config.h"
// (1.12.0) BLE (NimBLE): not on a board without it (the WROOM-32, Bluetooth Classic there)
#if GW_WITH_BLESCAN

#include "mod_blesense.h"

#include <Preferences.h>
#include <math.h>

#include "ble_adv.h"
#include "ble_ident.h"
#include "ble_identjson.h"
#include "blesense_parse.h"
#include "core_aesccm.h"
#include "core_ble.h"
#include "core_board.h"
#include "core_blescan.h"
#include "core_events.h"
#include "core_json.h"
#include "core_known.h"
#include "core_localevents.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_sys.h"
#include "core_util.h"

namespace gw {
namespace {

using blesense::N_BINARY;
using blesense::N_QUANTITIES;
using blesense::QMask;
using blesense::Reading;
using blesense::qbit;

const char* const MOD_ID = "blesense";
const size_t MAX_DEVICES = 20;
const size_t MAX_LEARN = GW_SMALL_PSRAM ? 16 : 24;   // (Ethernet) 2 MB PSRAM: fewer
const uint32_t STALE_MS = 15UL * 60UL * 1000UL;    // PROTOCOL.md 11.3: unavailable after 15 min
const uint16_t LEARN_S = 30;
const uint32_t LEARN_KEEP_MS = 10UL * 60UL * 1000UL;   // (privacy) what Find sensors read is forgotten this long after
const uint8_t CFG_VER = 1;
const uint8_t DIMMER_BIT = 0x80;   // Dev::buttons: bit 7 = it has a dimmer, bits 0-2 the buttons (0-4)

struct Dev {               // configured: static, also while the module is off
  bool used;
  uint8_t format;          // blesense::Format; F_NONE = any
  QMask quantities;        // what the entity describes (from the format, learn, or packets)
  uint32_t binaries;       // (1.3.0) its binary sensors (entities of their own)
  uint8_t buttons;         // (1.3.0) its buttons (bits 0-2) and dimmer (bit 7)
  bool keySet;             // (1.3.0) a 16-byte key (BTHome / MiBeacon bindkey)
  uint8_t key[16];
  uint8_t mac[6];
  char id[21];
  char name[33];
};

struct PersistV1 {         // NVS record "d<n>" (version 1, firmware 1.1.0-1.2.0)
  uint8_t ver;
  uint8_t format;
  uint8_t quantities;
  uint8_t mac[6];
  char id[21];
  char name[33];
};

struct Persist {           // (1.3.0) NVS record "d<n>" (version 2)
  uint8_t ver;
  uint8_t format;
  uint8_t buttons;
  uint8_t keySet;
  uint8_t mac[6];
  char id[21];
  char name[33];
  uint32_t binaries;
  uint64_t quantities;
  uint8_t key[16];
};

struct Live {              // per device, allocated by start()
  float v[N_QUANTITIES];
  float sent[N_QUANTITIES];   // as last reported in an event (rounded)
  QMask have;
  QMask sentHave;
  uint32_t binHave, binVal;   // (1.3.0) its binary sensors as last heard
  uint8_t lastPress[blesense::MAX_BUTTONS];   // (1.3.0) the last press of each button
  uint32_t pressCount[blesense::MAX_BUTTONS];
  uint32_t pressAt[blesense::MAX_BUTTONS];
  uint8_t lastDimmer, lastSteps;
  uint32_t dimmerCount, dimmerAt;
  bool havePid;               // (1.3.0) BTHome's packet id
  uint8_t pid;
  uint32_t pidMs;
  bool haveCounter;           // (1.3.0) the last encrypted frame's counter
  uint32_t counter;
  bool keyFailed;             // (1.3.0) its frames do not verify with the key set
  int8_t rssi;
  bool available;
  uint32_t lastMs;            // millis() of the last packet; 0 = none since start
  uint32_t lastUnix;
  uint32_t packets;
  uint32_t repeats;           // (1.3.0) frames dropped as repeats (packet id / counter)
  char model[24];
};

struct Learnt {            // a device the learn scan could read
  bool used;
  uint8_t mac[6];
  uint8_t addrType;
  int8_t rssi;
  bool encrypted;
  uint8_t format;
  QMask have;
  uint32_t binHave, binVal;
  uint8_t nButtons;
  bool dimmer;
  float v[N_QUANTITIES];
  char model[24];
  uint32_t lastMs;
  bleid::Ident id;         // (1.1.1) its name, maker, ... (ble_ident.h)
};

struct Settings {
  uint8_t ver;
  uint16_t windowS;        // scan this long ...
  uint16_t periodS;        // ... every this often (period <= window: all the time)
};

// The kinds of entity a device has: its sensor, a binary sensor, a button, its dimmer.
enum Sub : uint8_t { SUB_SENSOR = 0, SUB_BINARY, SUB_BUTTON, SUB_DIMMER };

class BleSense;
BleSense* g_self = nullptr;

float rounded(int q, float v) {
  float f = powf(10.0f, (float)blesense::quantityDecimals(q));
  return roundf(v * f) / f;
}

uint8_t nButtons(uint8_t b) { return b & 0x07; }

const char* const kPresses[] = {"press", "double_press", "triple_press", "long_press", "long_double_press",
                                "long_triple_press", "hold_press"};

class BleSense : public Module, public blescan::Listener {
 public:
  const char* id() const override { return MOD_ID; }
  const char* name() const override { return "BLE sensors"; }
  const char* version() const override { return "1.2.3"; }
  const char* icon() const override { return "thermo"; }
  const char* description() const override {
    return "BLE sensors read passively: LYWSD03MMC (ATC/PVVX), MiJia, SwitchBot, Govee, Mi Flora, BTHome (Shelly BLU), "
           "buttons and motion; encrypted with the device's key.";
  }

  void begin() override {
    g_self = this;
    memset(devs_, 0, sizeof devs_);
    set_ = Settings{CFG_VER, 30, 60};
    load();
  }

  // (1.3.0, RAM) the first BLE module starts NimBLE: it must fit
  bool fitsToStart(char* why, size_t cap) override { return ble::up() || mem::fits(memwatch::C_NIMBLE, 0, why, cap); }
  bool start() override {
    live_ = (Live*)bigAlloc(sizeof(Live) * MAX_DEVICES);
    learn_ = (Learnt*)bigAlloc(sizeof(Learnt) * MAX_LEARN);
    if (!live_ || !learn_) {
      freeTables();
      LOGE(MOD_ID, "no memory for the sensor tables");
      return false;
    }
    memset(live_, 0, sizeof(Live) * MAX_DEVICES);
    memset(learn_, 0, sizeof(Learnt) * MAX_LEARN);
    if (!blescan::subscribe(this, set_.windowS, set_.periodS)) {
      freeTables();
      LOGE(MOD_ID, "the BLE scanner has no room for another listener");
      return false;
    }
    LOGI(MOD_ID, "%u sensor(s); scanning %u s every %u s", (unsigned)count(), set_.windowS, set_.periodS);
    return true;
  }

  bool stop() override {
    blescan::unsubscribe(this);   // under the gateway lock: no onAdvert() runs meanwhile
    freeTables();
    learnUntil_ = 0;
    return true;
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    if (now - lastTick_ < 5000) return;
    lastTick_ = now;
    Guard g;
    if (!enabled() || !live_) return;
    for (size_t i = 0; i < MAX_DEVICES; i++) {
      if (!devs_[i].used || !live_[i].available) continue;
      if (now - live_[i].lastMs > STALE_MS) {
        live_[i].available = false;
        LOGW(MOD_ID, "%s: no packet for 15 min: unavailable", devs_[i].name);
        emitAll(i, "state");
      }
    }
    if (learnUntil_ && (int32_t)(now - learnUntil_) >= 0) {
      learnUntil_ = 0;
      forgetAt_ = now + LEARN_KEEP_MS;
      if (!forgetAt_) forgetAt_ = 1;
      LOGI(MOD_ID, "learn scan done: %u readable device(s)", (unsigned)learnCount());
    }
    if (forgetAt_ && (int32_t)(now - forgetAt_) >= 0) {   // (privacy) what was around is not kept
      forgetAt_ = 0;
      memset(learn_, 0, sizeof(Learnt) * MAX_LEARN);
    }
  }

  // ---- the scanner ------------------------------------------------------------------------------
  void onAdvert(const bleadv::Advert& a, uint32_t now) override {
    if (!live_) return;
    int i = byMac(a.mac);
    Reading r;
    if (i >= 0) {
      Dev& d = devs_[i];
      if (!blesense::parse(a, &r, d.format == blesense::F_GOVEE, d.keySet ? d.key : nullptr)) return;
      if (d.format != blesense::F_NONE && r.format != d.format) return;   // another frame of the same address
      update(i, a, r, now);
      if (learning(now)) remember(a, r, now);
      return;
    }
    if (learning(now) && blesense::parse(a, &r) &&
        (r.have || r.encrypted || r.binHave || r.nButtons || r.hasDimmer || r.format == blesense::F_BTHOME))
      remember(a, r, now);
  }

  // ---- entities ------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    for (auto& d : devs_) {
      if (!d.used) continue;
      JsonObject e = out.add<JsonObject>();
      e["id"] = entityId(d);
      e["module"] = MOD_ID;
      e["type"] = "sensor";
      e["name"] = d.name;
      char em[18];
      bleadv::macStr(d.mac, em);
      e["mac"] = em;   // (PROTOCOL.md 11.11) additive: ZIGMon tells the other gateways it is added here
      // (PROTOCOL.md 5.3) what it is, whatever it is called: its address; a sub-entity's adds its place under it
      const String base = entityId(d);
      const String uidBase = String("mac:") + em;
      e["uid"] = uidBase;
      e["actions"].to<JsonArray>();
      QMask q = quantities(d);
      if (q & blesense::Q_TEMP) e["unit"] = blesense::quantityUnit(0);
      JsonArray at = e["attrs"].to<JsonArray>();
      for (int k = 0; k < N_QUANTITIES; k++) {
        if (!(q & qbit(k))) continue;
        JsonObject o = at.add<JsonObject>();
        o["key"] = blesense::quantityKey(k);
        o["label"] = blesense::quantityLabel(k);
        o["type"] = "number";
        o["unit"] = blesense::quantityUnit(k);
      }
      JsonObject r = at.add<JsonObject>();
      r["key"] = "rssi"; r["label"] = "Signal"; r["type"] = "number"; r["unit"] = "dBm";
      e["confirm"].to<JsonArray>();
      // (1.3.0) its binary sensors, buttons and dimmer
      for (int b = 0; b < N_BINARY; b++) {
        if (!(d.binaries & (1u << b))) continue;
        JsonObject x = out.add<JsonObject>();
        const String sid = subId(d, SUB_BINARY, b);
        x["id"] = sid;
        x["uid"] = uidBase + "#" + sid.substring(base.length() + 1);
        x["module"] = MOD_ID;
        x["type"] = "binary_sensor";
        x["name"] = String(d.name) + " " + blesense::binaryLabel(b);
        x["device_class"] = blesense::binaryClass(b);
        x["parent"] = entityId(d);
        x["actions"].to<JsonArray>();
        x["attrs"].to<JsonArray>();
        x["confirm"].to<JsonArray>();
      }
      const uint8_t nb = nButtons(d.buttons);
      for (int k = 0; k < nb; k++) {
        JsonObject x = out.add<JsonObject>();
        const String sid = subId(d, SUB_BUTTON, nb > 1 ? k + 1 : 0);
        x["id"] = sid;
        x["uid"] = uidBase + "#" + sid.substring(base.length() + 1);
        x["module"] = MOD_ID;
        x["type"] = "button";
        x["input"] = true;
        x["name"] = nb > 1 ? String(d.name) + " button " + (k + 1) : String(d.name) + " button";
        x["parent"] = entityId(d);
        x["actions"].to<JsonArray>();
        JsonArray pr = x["presses"].to<JsonArray>();
        for (const char* w : kPresses) pr.add(w);
        pressAttrs(x["attrs"].to<JsonArray>(), false);
        x["confirm"].to<JsonArray>();
      }
      if (d.buttons & DIMMER_BIT) {
        JsonObject x = out.add<JsonObject>();
        const String sid = subId(d, SUB_DIMMER, 0);
        x["id"] = sid;
        x["uid"] = uidBase + "#" + sid.substring(base.length() + 1);
        x["module"] = MOD_ID;
        x["type"] = "button";
        x["input"] = true;
        x["name"] = String(d.name) + " dimmer";
        x["parent"] = entityId(d);
        x["actions"].to<JsonArray>();
        JsonArray pr = x["presses"].to<JsonArray>();
        pr.add("rotate_left");
        pr.add("rotate_right");
        pressAttrs(x["attrs"].to<JsonArray>(), true);
        x["confirm"].to<JsonArray>();
      }
    }
  }

  void state(JsonObject out) override {
    for (size_t i = 0; i < MAX_DEVICES; i++) {
      Dev& d = devs_[i];
      if (!d.used) continue;
      fillState(i, out[entityId(d)].to<JsonObject>());
      for (int b = 0; b < N_BINARY; b++)
        if (d.binaries & (1u << b)) fillSub(i, SUB_BINARY, b, out[subId(d, SUB_BINARY, b)].to<JsonObject>());
      const uint8_t nb = nButtons(d.buttons);
      for (int k = 0; k < nb; k++) fillSub(i, SUB_BUTTON, k, out[subId(d, SUB_BUTTON, nb > 1 ? k + 1 : 0)].to<JsonObject>());
      if (d.buttons & DIMMER_BIT) fillSub(i, SUB_DIMMER, 0, out[subId(d, SUB_DIMMER, 0)].to<JsonObject>());
    }
  }

  bool stateOf(const char* eid, JsonObject out) override {
    uint8_t sub;
    int which;
    int i = byEntity(eid, &sub, &which);
    if (i < 0) return false;
    if (sub == SUB_SENSOR) fillState((size_t)i, out);
    else fillSub((size_t)i, sub, which, out);
    return true;
  }

  CommandResult command(const char* eid, const char*, JsonObjectConst) override {
    if (byEntity(eid, nullptr, nullptr) < 0) return CommandResult::fail(404, "unknown entity");
    return CommandResult::fail(400, "a sensor has no actions");
  }

  void overview(JsonObject out) override {
    size_t n = 0, up = 0, low = 0;
    for (size_t i = 0; i < MAX_DEVICES; i++) {
      if (!devs_[i].used) continue;
      n++;
      if (live_ && live_[i].available) {
        up++;
        if ((live_[i].have & blesense::Q_BATT) && live_[i].v[blesense::Q_I_BATT] < 15) low++;
      }
    }
    char t[64];
    if (!n) snprintf(t, sizeof t, "No sensors yet: use Find sensors");
    else snprintf(t, sizeof t, "%u sensor%s%s", (unsigned)n, n == 1 ? "" : "s",
                  up < n ? (up ? ", some not heard" : ", none heard yet") : low ? ", battery low" : ", all reporting");
    out["text"] = t;
    out["level"] = !n ? "info" : up < n ? "warn" : low ? "warn" : "ok";
    out["count"] = n;
  }

  // ---- settings ------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    numField(f, "scan_window", "Scan for", "How long each scan listens. The sensors send every few seconds to a minute.", 5, 600, "s");
    numField(f, "scan_period", "Scan every", "How often a scan starts. The same as \"Scan for\" (or less) = listen all the time. "
             "It pauses while a lock job runs.", 5, 3600, "s");
    JsonObject fd = f.add<JsonObject>();   // (1.3.0) the scanner's, shared with blepresence
    fd["key"] = "full_duty"; fd["label"] = "Full radio time on Ethernet"; fd["type"] = "bool";
    fd["help"] = "While Ethernet carries the gateway and Wi-Fi is idle, the scanner listens all the time instead of "
                 "40 ms of every 100. Shared with BLE presence.";
    JsonObject l = f.add<JsonObject>();   // (PROTOCOL.md 11.5.3) the sensors, for ZIGMon's remote configuration
    l["key"] = "devices"; l["label"] = "Sensors"; l["type"] = "objects"; l["item_label"] = "sensor";
    l["max_items"] = MAX_DEVICES; l["can_add"] = true;
    l["web"] = false;   // the web UI has its own list with learn
    l["help"] = "Each sensor by its BLE address. Format Any reads whichever format it sends; pick one only for a Govee "
                "H5101/H5102/H5177 that does not send its name. The id is the entity's (blesense.<id>).";
    JsonArray itf = l["item_fields"].to<JsonArray>();
    JsonObject f1 = itf.add<JsonObject>();
    f1["key"] = "name"; f1["label"] = "Name"; f1["type"] = "text"; f1["max_len"] = 32;
    JsonObject f2 = itf.add<JsonObject>();
    f2["key"] = "mac"; f2["label"] = "Address"; f2["type"] = "text"; f2["max_len"] = 17; f2["help"] = "A4:C1:38:12:34:56";
    JsonObject f3 = itf.add<JsonObject>();
    f3["key"] = "format"; f3["label"] = "Format"; f3["type"] = "select"; f3["default"] = "auto";
    JsonArray f3o = f3["options"].to<JsonArray>();
    for (int k = 0; k < blesense::F_COUNT; k++) {
      JsonObject o = f3o.add<JsonObject>();
      o["value"] = blesense::formatName((uint8_t)k);
      o["label"] = blesense::formatLabel((uint8_t)k);
    }
    JsonObject fk = itf.add<JsonObject>();   // (1.3.0, PROTOCOL.md 11.10) write-only
    fk["key"] = "key"; fk["label"] = "Encryption key"; fk["type"] = "secret"; fk["max_len"] = 32;
    fk["help"] = "32 hex digits: the BTHome key or the Xiaomi bindkey. Left empty: unchanged; \"-\" removes it.";
    JsonObject f4 = itf.add<JsonObject>();
    f4["key"] = "id"; f4["label"] = "ID"; f4["type"] = "text"; f4["readonly"] = true;

    JsonObject c = s["collection"].to<JsonObject>();
    c["key"] = "devices";
    c["title"] = "Sensors";
    c["item"] = "sensor";
    c["max"] = MAX_DEVICES;
    c["entity_prefix"] = "blesense.";
    JsonArray it = c["fields"].to<JsonArray>();
    JsonObject n = it.add<JsonObject>();
    n["key"] = "name"; n["label"] = "Name"; n["type"] = "text"; n["required"] = true; n["max"] = 32; n["placeholder"] = "Living room";
    JsonObject m = it.add<JsonObject>();
    m["key"] = "mac"; m["label"] = "MAC address"; m["type"] = "text"; m["required"] = true; m["max"] = 17;
    m["pattern"] = "^([0-9A-Fa-f]{2}[:-]?){5}[0-9A-Fa-f]{2}$"; m["placeholder"] = "A4:C1:38:12:34:56";
    JsonObject fm = it.add<JsonObject>();
    fm["key"] = "format"; fm["label"] = "Format"; fm["type"] = "select";
    fm["help"] = "Any: whichever it sends. Pick one for a Govee H5101/H5102/H5177 without its name in the packets.";
    JsonArray fo = fm["options"].to<JsonArray>();
    for (int k = 0; k < blesense::F_COUNT; k++) {
      JsonObject o = fo.add<JsonObject>();
      o["value"] = blesense::formatName((uint8_t)k);
      o["label"] = blesense::formatLabel((uint8_t)k);
    }
    JsonObject ck = it.add<JsonObject>();
    ck["key"] = "key"; ck["label"] = "Encryption key"; ck["type"] = "secret"; ck["max"] = 40;
    ck["placeholder"] = "32 hex digits (encrypted BTHome / Xiaomi)";
    ck["help"] = "Only for a device that encrypts: the BTHome key (Shelly app: the device's encryption key) or the "
                 "Xiaomi bindkey. Never shown again; - removes it.";
    JsonObject i = it.add<JsonObject>();
    i["key"] = "id"; i["label"] = "ID"; i["type"] = "slug"; i["max"] = 20; i["create_only"] = true;
    i["help"] = "Part of the entity id blesense.<id>. Leave empty to derive it from the name.";
    JsonObject d = c["discover"].to<JsonObject>();
    d["label"] = "Find sensors";
    d["hint"] = "Listens for 30 s (actively: names come with the scan responses) and lists the devices around whose packets it can read.";
  }

  void settingsGet(JsonObject v) override {
    v["scan_window"] = set_.windowS;
    v["scan_period"] = set_.periodS;
    v["full_duty"] = blescan::fullDuty();
    JsonArray l = v["devices"].to<JsonArray>();
    for (auto& d : devs_) {
      if (!d.used) continue;
      JsonObject o = l.add<JsonObject>();
      char mac[18];
      bleadv::macStr(d.mac, mac);
      o["name"] = d.name;
      o["mac"] = mac;
      o["format"] = blesense::formatName(d.format);
      o["key_set"] = d.keySet;        // (1.3.0) never the key: whether one is set, its last two digits
      if (d.keySet) o["key_hint"] = keyHint(d);
      o["id"] = d.id;
    }
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    Settings s = set_;
    if (!num16(in, "scan_window", 5, 600, &s.windowS, err) || !num16(in, "scan_period", 5, 3600, &s.periodS, err)) return false;
    JsonVariantConst fd = in["full_duty"];
    if (!fd.isNull() && !fd.is<bool>()) { err = "full_duty: true or false"; return false; }
    if (!in["devices"].isNull() && !setObjects(in["devices"], err)) return false;
    set_ = s;
    save();
    if (!fd.isNull()) blescan::setFullDuty(fd.as<bool>());
    if (enabled()) blescan::subscribe(this, set_.windowS, set_.periodS);
    return true;
  }

  // ---- items (the sensors) -----------------------------------------------------------------
  void itemsGet(JsonArray out) override {
    uint32_t now = (uint32_t)millis();
    for (size_t i = 0; i < MAX_DEVICES; i++) {
      Dev& d = devs_[i];
      if (!d.used) continue;
      JsonObject o = out.add<JsonObject>();
      o["id"] = d.id;
      o["name"] = d.name;
      char mac[18];
      bleadv::macStr(d.mac, mac);
      o["mac"] = mac;
      o["format"] = blesense::formatName(d.format);
      o["entity"] = entityId(d);
      o["key"] = d.keySet ? keyMask(d) : "";        // (1.3.0) "••a8": the web UI's "unchanged (…)"
      o["key_set"] = d.keySet;
      JsonArray subs = o["entities"].to<JsonArray>();   // (1.3.0) its binary sensors and buttons
      for (int b = 0; b < N_BINARY; b++)
        if (d.binaries & (1u << b)) subs.add(subId(d, SUB_BINARY, b));
      const uint8_t nb = nButtons(d.buttons);
      for (int k = 0; k < nb; k++) subs.add(subId(d, SUB_BUTTON, nb > 1 ? k + 1 : 0));
      if (d.buttons & DIMMER_BIT) subs.add(subId(d, SUB_DIMMER, 0));
      if (live_ && live_[i].lastMs) {
        const Live& l = live_[i];
        o["model"] = l.model;
        o["age"] = (now - l.lastMs) / 1000;
        o["rssi"] = l.rssi;
        o["packets"] = l.packets;
        if (l.repeats) o["repeats"] = l.repeats;
        if (l.keyFailed) o["key_failed"] = true;
        if (l.binHave) {
          JsonObject bv = o["binary"].to<JsonObject>();
          for (int b = 0; b < N_BINARY; b++)
            if (l.binHave & (1u << b)) bv[blesense::binaryKey(b)] = (l.binVal & (1u << b)) != 0;
        }
        for (int k = 0; k < nb; k++)
          if (l.lastPress[k]) {
            JsonObject lp = o["last_press"].to<JsonObject>();
            lp["button"] = nb > 1 ? k + 1 : 0;
            lp["press"] = blesense::pressName(l.lastPress[k]);
            lp["age"] = l.pressAt[k] ? (nowUnix() - l.pressAt[k]) : 0;
          }
      }
    }
  }

  bool itemSave(const char* itemId, JsonObjectConst in, String& savedId, String& err) override {
    bool okN, okM, okF, okI, okK;
    const char* nm = jstr(in, "name", 32, &okN);
    const char* ms = jstr(in, "mac", 17, &okM);
    const char* fs = jstr(in, "format", 12, &okF);
    const char* wantId = jstr(in, "id", 20, &okI);
    const char* ks = jstr(in, "key", 48, &okK);
    if (!okN || !*nm || !isCleanText(nm, 32) || strchr(nm, '|')) { err = "name: 1 to 32 characters, no |"; return false; }
    uint8_t mac[6];
    if (!okM || !bleadv::parseMac(ms, mac)) { err = "mac: a MAC address like A4:C1:38:12:34:56"; return false; }
    int f = okF ? blesense::parseFormat(fs) : -1;
    if (f < 0) { err = "format: auto, atc1441, pvvx, mibeacon, switchbot, govee or bthome"; return false; }
    int keyOp = 0;   // 0 keep, 1 set, 2 clear
    uint8_t key[16];
    if (!okK) { err = "key: 32 hex digits"; return false; }
    if (*ks && !keyInput(ks, key, &keyOp)) { err = "key: 32 hex digits (16 bytes), or - to remove it"; return false; }
    Dev* d;
    if (itemId) {
      int i = byId(itemId);
      if (i < 0) { err = "no such sensor"; return false; }
      d = &devs_[i];
    } else {
      d = freeSlot();
      if (!d) { err = "at most 20 sensors"; return false; }
    }
    int other = byMac(mac);
    if (other >= 0 && &devs_[other] != d) { err = String("that MAC is already ") + devs_[other].name; return false; }
    if (!itemId) {
      char id[21];
      if (*wantId) {
        if (!okI || !isSlug(wantId, 20)) { err = "id: a-z, 0-9, _ and -, up to 20"; return false; }
        if (byId(wantId) >= 0) { err = "id already used"; return false; }
        copyStr(id, sizeof id, wantId);
      } else {
        makeId(nm, id, sizeof id);
      }
      memset(d, 0, sizeof *d);
      d->used = true;
      copyStr(d->id, sizeof d->id, id);
    }
    bool macChanged = memcmp(d->mac, mac, 6) != 0;
    memcpy(d->mac, mac, 6);
    copyStr(d->name, sizeof d->name, nm);
    d->format = (uint8_t)f;
    applyKey(*d, keyOp, key);
    secureZero(key, sizeof key);
    // the attrs to describe: what learn read from it, else what its format usually has
    const Learnt* l = learnt(mac);
    if (!itemId || macChanged) {
      d->quantities = l && l->have ? l->have : blesense::defaultQuantities((uint8_t)f, l ? l->model : "");
      d->binaries = l ? l->binHave : 0;
      d->buttons = l ? (uint8_t)((l->nButtons & 0x07) | (l->dimmer ? DIMMER_BIT : 0)) : 0;
    }
    if (live_ && (macChanged || keyOp)) memset(&live_[d - devs_], 0, sizeof(Live));
    save();
    savedId = d->id;
    LOGI(MOD_ID, "sensor %s %s%s", d->id, itemId ? "updated" : "added", keyOp == 1 ? " (key set)" : keyOp == 2 ? " (key removed)" : "");
    emitAll((size_t)(d - devs_), itemId ? "state" : "added");
    return true;
  }

  bool itemDelete(const char* itemId, String& err) override {
    int i = byId(itemId);
    if (i < 0) { err = "no such sensor"; return false; }
    LOGI(MOD_ID, "sensor %s deleted", devs_[i].id);
    emitAll((size_t)i, "removed");
    secureZero(devs_[i].key, sizeof devs_[i].key);
    memset(&devs_[i], 0, sizeof devs_[i]);
    if (live_) memset(&live_[i], 0, sizeof(Live));
    save();
    return true;
  }

  bool discoverStart(String& err) override {
    if (!learn_) { err = "the module is off"; return false; }
    memset(learn_, 0, sizeof(Learnt) * MAX_LEARN);
    forgetAt_ = 0;
    learnUntil_ = (uint32_t)millis() + LEARN_S * 1000u;
    if (!learnUntil_) learnUntil_ = 1;
    blescan::learn(LEARN_S, true);   // (1.3.0) active: the names come with the scan responses
    LOGI(MOD_ID, "learn scan: %u s (active)", LEARN_S);
    return true;
  }

  void discoverGet(JsonObject out) override {
    uint32_t now = (uint32_t)millis();
    out["running"] = learning(now);
    out["left"] = learning(now) ? (learnUntil_ - now + 999) / 1000 : 0;
    blescan::Stats st = blescan::stats();
    JsonObject sc = out["scan"].to<JsonObject>();
    sc["scanning"] = st.scanning;
    sc["active"] = st.active;
    sc["window"] = set_.windowS;
    sc["period"] = set_.periodS;
    sc["packets"] = st.adverts;
    sc["dropped"] = st.dropped;
    blescan::DutyNow du = blescan::dutyNow();   // (1.3.0) the radio's share
    sc["duty_pct"] = du.pct;
    sc["duty_why"] = du.why;
    sc["full_duty"] = blescan::fullDuty();
    JsonArray r = out["results"].to<JsonArray>();
    if (!learn_) return;
    for (size_t i = 0; i < MAX_LEARN; i++) {
      const Learnt& l = learn_[i];
      if (!l.used) continue;
      JsonObject o = r.add<JsonObject>();
      char mac[18];
      bleadv::macStr(l.mac, mac);
      o["mac"] = mac;
      o["rssi"] = l.rssi;
      o["format"] = blesense::formatName(l.format);
      o["format_label"] = blesense::formatLabel(l.format);
      o["model"] = l.model;
      bleid::toJson(o, l.id);    // (1.1.1) title, what, maker, category, addr, ble_name, ...
      o["readable"] = !l.encrypted;
      if (l.encrypted) o["needs_key"] = true;   // (1.3.0) add it with its key
      Reading rd;
      learntReading(l, &rd);
      char sum[96];
      blesense::summary(rd, sum, sizeof sum);
      o["detail"] = sum;
      o["label"] = l.model[0] ? l.model : blesense::formatLabel(l.format);
      o["age"] = (now - l.lastMs) / 1000;
      JsonObject v = o["values"].to<JsonObject>();
      for (int k = 0; k < N_QUANTITIES; k++)
        if (l.have & qbit(k)) v[blesense::quantityKey(k)] = rounded(k, l.v[k]);
      for (int b = 0; b < N_BINARY; b++)
        if (l.binHave & (1u << b)) v[blesense::binaryKey(b)] = (l.binVal & (1u << b)) != 0;
      if (l.nButtons) o["buttons"] = l.nButtons;
      if (l.dimmer) o["dimmer"] = true;
      int known = byMac(l.mac);
      o["known"] = known >= 0;
      if (known >= 0) o["known_as"] = devs_[known].name;
      // (1.1.1) the suggested name: the device's own model (a Shelly BLU), its own name, else model + the MAC's end
      char sug[33];
      if (strncmp(l.model, "Shelly ", 7) == 0) snprintf(sug, sizeof sug, "%.20s %02X%02X", l.model + 7, l.mac[4], l.mac[5]);
      else if (l.id.name[0]) snprintf(sug, sizeof sug, "%s", l.id.name);
      else snprintf(sug, sizeof sug, "%s %02X%02X", l.model[0] ? l.model : blesense::formatLabel(l.format), l.mac[4], l.mac[5]);
      o["name"] = sug;
    }
  }

  // ---- CLI -----------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("blesense list                              the sensors, their readings and signal");
    p.println("blesense learn                             listen 30 s for readable devices (then: blesense found)");
    p.println("blesense found                             what the last learn scan read");
    p.println("blesense add <MAC> <name...>               add a sensor (format: any)");
    p.println("blesense key <id> <32 hex>|-               set (or remove) a sensor's encryption key");
    p.println("blesense del <id>                          delete a sensor");
    p.println("blesense scan <window s> <period s>        the scan duty (window = period: all the time)");
    p.println("blesense duty full|coex                    full radio time on Ethernet (Wi-Fi idle), or not");
  }

  const cli::SecretRule* cliSecrets(size_t* n) override {
    static const cli::SecretRule kRules[] = {{"blesense", "key", 3}};
    *n = 1;
    return kRules;
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argv[1];
    uint32_t now = (uint32_t)millis();
    if (strcmp(sub, "list") == 0) {
      blescan::Stats st = blescan::stats();
      blescan::DutyNow du = blescan::dutyNow();
      p.printf("scan %u s every %u s (%s, radio %u%%: %s), %lu packets, %lu dropped\n", set_.windowS, set_.periodS,
               st.scanning ? "listening now" : "idle now", du.pct, du.why, (unsigned long)st.adverts, (unsigned long)st.dropped);
      if (!count()) p.println("no sensors yet: blesense learn");
      for (size_t i = 0; i < MAX_DEVICES; i++) {
        Dev& d = devs_[i];
        if (!d.used) continue;
        char mac[18];
        bleadv::macStr(d.mac, mac);
        p.printf("  %-14s %-24s %s%s  ", d.id, d.name, mac, d.keySet ? " (key)" : "");
        Live& l = live_[i];
        if (!l.lastMs) { p.println("not heard yet"); continue; }
        Reading rd;
        liveReading(l, &rd);
        char sum[96];
        blesense::summary(rd, sum, sizeof sum);
        p.printf("%s  %d dBm  %lus ago%s%s\n", sum, l.rssi, (unsigned long)((now - l.lastMs) / 1000), l.available ? "" : "  UNAVAILABLE",
                 l.keyFailed ? "  KEY DOES NOT FIT" : "");
      }
      return true;
    }
    if (strcmp(sub, "learn") == 0) {
      String err;
      discoverStart(err);
      p.printf("listening %u s; then: blesense found\n", LEARN_S);
      return true;
    }
    if (strcmp(sub, "found") == 0) {
      size_t n = 0;
      for (size_t i = 0; learn_ && i < MAX_LEARN; i++) {
        const Learnt& l = learn_[i];
        if (!l.used) continue;
        n++;
        Reading rd;
        learntReading(l, &rd);
        char mac[18], sum[96];
        bleadv::macStr(l.mac, mac);
        blesense::summary(rd, sum, sizeof sum);
        char zk[96];
        bool z = known::text(l.mac, zk, sizeof zk);   // (PROTOCOL.md 11.11)
        p.printf("  %s  %4d dBm  %-12s %-22s %s%s%s%s\n", mac, l.rssi, blesense::formatName(l.format), l.model, sum,
                 byMac(l.mac) >= 0 ? "  (added)" : "", z ? "  - " : "", z ? zk : "");
      }
      if (!n) p.println(learning(now) ? "nothing yet; still listening" : "nothing found (blesense learn first)");
      return true;
    }
    if (strcmp(sub, "add") == 0 && argc >= 4) {
      String nm;
      for (int i = 3; i < argc; i++) { if (i > 3) nm += ' '; nm += argv[i]; }
      JsonDocument d(jsonAlloc());
      d["mac"] = argv[2];
      d["name"] = nm;
      d["format"] = "auto";
      String saved, err;
      if (itemSave(nullptr, d.as<JsonObjectConst>(), saved, err)) p.printf("added: blesense.%s\n", saved.c_str());
      else p.println(err);
      return true;
    }
    if (strcmp(sub, "key") == 0 && argc == 4) {
      int i = byId(argv[2]);
      if (i < 0) { p.println("no such sensor"); return true; }
      int op = 0;
      uint8_t key[16];
      if (!keyInput(argv[3], key, &op)) { p.println("key: 32 hex digits, or - to remove it"); return true; }
      applyKey(devs_[i], op, key);
      secureZero(key, sizeof key);
      if (live_) memset(&live_[i], 0, sizeof(Live));
      save();
      p.println(op == 1 ? "key set" : "key removed");
      return true;
    }
    if (strcmp(sub, "del") == 0 && argc == 3) {
      String err;
      if (itemDelete(argv[2], err)) p.println("deleted");
      else p.println(err);
      return true;
    }
    if (strcmp(sub, "scan") == 0 && argc == 4) {
      JsonDocument d(jsonAlloc());
      d["scan_window"] = atoi(argv[2]);
      d["scan_period"] = atoi(argv[3]);
      String err;
      if (settingsSet(d.as<JsonObjectConst>(), err)) p.printf("scan %u s every %u s\n", set_.windowS, set_.periodS);
      else p.println(err);
      return true;
    }
    if (strcmp(sub, "duty") == 0 && argc == 3 && (strcmp(argv[2], "full") == 0 || strcmp(argv[2], "coex") == 0)) {
      blescan::setFullDuty(strcmp(argv[2], "full") == 0);
      blescan::DutyNow du = blescan::dutyNow();
      p.printf("full radio time on Ethernet %s; now %u%% (%s)\n", blescan::fullDuty() ? "allowed" : "off", du.pct, du.why);
      return true;
    }
    return false;
  }

 private:
  // ---- keys (never logged, never shown: ••xx) ------------------------------------------------
  static bool keyInput(const char* s, uint8_t key[16], int* op) {
    if (strcmp(s, "-") == 0) { *op = 2; return true; }
    if (!aes::parseKey(s, key)) return false;
    *op = 1;
    return true;
  }
  static void applyKey(Dev& d, int op, const uint8_t key[16]) {
    if (op == 1) {
      memcpy(d.key, key, 16);
      d.keySet = true;
    } else if (op == 2) {
      secureZero(d.key, sizeof d.key);
      d.keySet = false;
    }
  }
  static const char* keyHint(const Dev& d) {
    static char h[3];
    snprintf(h, sizeof h, "%02x", d.key[15]);
    return h;
  }
  static const char* keyMask(const Dev& d) {
    static char m[12];
    snprintf(m, sizeof m, "\xE2\x80\xA2\xE2\x80\xA2%02x", d.key[15]);
    return m;
  }

  // ---- readings ------------------------------------------------------------------------------
  static void liveReading(const Live& l, Reading* rd) {
    memset(rd, 0, sizeof *rd);
    rd->have = l.have;
    memcpy(rd->v, l.v, sizeof rd->v);
    rd->binHave = l.binHave;
    rd->binVal = l.binVal;
  }
  static void learntReading(const Learnt& l, Reading* rd) {
    memset(rd, 0, sizeof *rd);
    rd->encrypted = l.encrypted;
    rd->keyable = l.format == blesense::F_BTHOME || l.format == blesense::F_MIBEACON;
    rd->have = l.have;
    memcpy(rd->v, l.v, sizeof rd->v);
    rd->binHave = l.binHave;
    rd->binVal = l.binVal;
  }

  void update(int i, const bleadv::Advert& a, const Reading& r, uint32_t now) {
    Live& l = live_[i];
    Dev& d = devs_[i];
    bool was = l.available;
    l.rssi = a.rssi;
    l.lastMs = now ? now : 1;
    l.lastUnix = nowUnix();
    l.packets++;
    if (r.model[0]) copyStr(l.model, sizeof l.model, r.model);
    l.keyFailed = r.keyFailed;
    if (r.encrypted) return;   // heard, but nothing to read: not "available" on that alone
    // (1.3.0) the same frame again (BTHome's packet id), or an old encrypted one (its counter): dropped
    if (r.decrypted) {
      if (!blesense::newCounter(l.haveCounter, l.counter, r.counter)) { l.repeats++; return; }
      l.haveCounter = true;
      l.counter = r.counter;
    }
    if (r.hasPacketId) {
      if (!blesense::newPacket(l.havePid, l.pid, l.pidMs, r.packetId, now)) { l.pidMs = now; l.repeats++; return; }
      l.havePid = true;
      l.pid = r.packetId;
      l.pidMs = now;
    }
    for (int k = 0; k < N_QUANTITIES; k++)
      if (r.have & qbit(k)) l.v[k] = r.v[k];
    l.have |= r.have;
    if (r.have || r.binHave || r.nButtons || r.hasDimmer) l.available = true;
    // it reports more than described: describe it again
    QMask moreQ = l.have & ~quantities(d);
    uint32_t moreB = r.binHave & ~d.binaries;
    uint8_t nb = r.nButtons > nButtons(d.buttons) ? r.nButtons : nButtons(d.buttons);
    bool moreBtn = nb != nButtons(d.buttons) || (r.hasDimmer && !(d.buttons & DIMMER_BIT));
    if (moreQ || moreB || moreBtn) {
      d.quantities = quantities(d) | l.have;
      d.binaries |= moreB;
      d.buttons = (uint8_t)((nb & 0x07) | ((d.buttons & DIMMER_BIT) | (r.hasDimmer ? DIMMER_BIT : 0)));
      save();
      emitAll((size_t)i, "added");   // "describe again" (PROTOCOL.md 8); each new entity is new to ZIGMon
    }
    // (1.3.0) the binary sensors that changed, the presses, the dimmer
    for (int b = 0; b < N_BINARY; b++) {
      if (!(r.binHave & (1u << b))) continue;
      bool on = (r.binVal & (1u << b)) != 0;
      bool had = (l.binHave & (1u << b)) != 0, before = (l.binVal & (1u << b)) != 0;
      l.binHave |= 1u << b;
      if (on) l.binVal |= 1u << b;
      else l.binVal &= ~(1u << b);
      if (!had || before != on) {
        String eid = subId(d, SUB_BINARY, b);
        events::emitEntity(eid.c_str(), "state");
        localevents::publish(localevents::Event{eid.c_str(), localevents::K_BINARY, on ? "on" : "off", 0, nowUnix()});
      }
    }
    const uint8_t nbNow = nButtons(d.buttons);
    for (int k = 0; k < r.nButtons && k < blesense::MAX_BUTTONS; k++) {
      const char* w = blesense::pressName(r.button[k]);
      if (!w || r.button[k] == blesense::P_HOLD_RELEASE) continue;
      l.lastPress[k] = r.button[k];
      l.pressCount[k]++;
      l.pressAt[k] = nowUnix();
      String eid = subId(d, SUB_BUTTON, nbNow > 1 ? k + 1 : 0);
      emitPress(eid.c_str(), w);
      localevents::publish(localevents::Event{eid.c_str(), localevents::K_PRESS, w, (int32_t)l.pressCount[k], nowUnix()});
    }
    if (r.hasDimmer && blesense::dimmerName(r.dimmer)) {
      l.lastDimmer = r.dimmer;
      l.lastSteps = r.dimmerSteps;
      l.dimmerCount++;
      l.dimmerAt = nowUnix();
      String eid = subId(d, SUB_DIMMER, 0);
      emitPress(eid.c_str(), blesense::dimmerName(r.dimmer));
      localevents::publish(localevents::Event{eid.c_str(), localevents::K_DIMMER, blesense::dimmerName(r.dimmer), r.dimmerSteps, nowUnix()});
    }
    if (r.hasCommand && blesense::commandName(r.command) && nbNow) {
      String eid = subId(d, SUB_BUTTON, nbNow > 1 ? 1 : 0);
      localevents::publish(localevents::Event{eid.c_str(), localevents::K_COMMAND, blesense::commandName(r.command), 0, nowUnix()});
    }
    // the sensor's own event: a quantity that moved far enough, or it became available
    bool changed = was != l.available || (l.have & ~l.sentHave) != 0;
    for (int k = 0; k < N_QUANTITIES && !changed; k++)
      if ((l.have & qbit(k)) && fabsf(rounded(k, l.v[k]) - l.sent[k]) >= blesense::quantityStep(k) - 0.0001f) changed = true;
    if (!changed) return;
    for (int k = 0; k < N_QUANTITIES; k++) l.sent[k] = rounded(k, l.v[k]);
    l.sentHave = l.have;
    if (!was) LOGI(MOD_ID, "%s: reporting (%d dBm)", d.name, a.rssi);
    if (!was) emitAll((size_t)i, "state");
    else events::emitEntity(entityId(d).c_str(), "state");
  }

  // A press: the "press" event (PROTOCOL.md 11.10) with the word beside the entity's state.
  static void emitPress(const char* eid, const char* word) {
    char extra[40];
    snprintf(extra, sizeof extra, "{\"press\":\"%s\"}", word);
    events::emitEntityWith(eid, "press", extra);
  }

  void remember(const bleadv::Advert& a, const Reading& r, uint32_t now) {
    // the same device, else a free row, else the weakest one if this one is stronger
    Learnt* slot = nullptr;
    Learnt* free = nullptr;
    Learnt* weakest = nullptr;
    for (size_t i = 0; i < MAX_LEARN && !slot; i++) {
      Learnt& l = learn_[i];
      if (!l.used) { if (!free) free = &l; continue; }
      if (memcmp(l.mac, a.mac, 6) == 0) slot = &l;
      else if (!weakest || l.rssi < weakest->rssi) weakest = &l;
    }
    if (!slot) slot = free;
    if (!slot) {
      if (!weakest || weakest->rssi >= a.rssi) return;   // full of stronger ones
      slot = weakest;
    }
    if (!slot->used || memcmp(slot->mac, a.mac, 6) != 0) {
      memset(slot, 0, sizeof *slot);
      slot->used = true;
      memcpy(slot->mac, a.mac, 6);
      bleid::reset(&slot->id);
    }
    slot->addrType = a.addrType;
    slot->rssi = a.rssi;
    slot->encrypted = r.encrypted && !slot->have && !slot->binHave;
    slot->format = r.format;
    for (int k = 0; k < N_QUANTITIES; k++)
      if (r.have & qbit(k)) slot->v[k] = r.v[k];
    slot->have |= r.have;
    slot->binHave |= r.binHave;
    slot->binVal = (slot->binVal & ~r.binHave) | (r.binVal & r.binHave);
    if (r.nButtons > slot->nButtons) slot->nButtons = r.nButtons;
    slot->dimmer = slot->dimmer || r.hasDimmer;
    if (r.model[0]) copyStr(slot->model, sizeof slot->model, r.model);
    bleid::identify(a, &slot->id);
    // the Shelly name may come only with the scan response: look again with what the ident has seen
    if (!r.model[0] || strncmp(r.model, "Shelly ", 7) != 0) {
      const char* sh = blesense::shellyModel(slot->id.name, r.deviceType);
      if (sh) copyStr(slot->model, sizeof slot->model, sh);
    }
    slot->lastMs = now;
  }

  void fillState(size_t i, JsonObject st) {
    const Live* l = live_ ? &live_[i] : nullptr;
    bool avail = l && l->available;
    st["available"] = avail;
    if (l && (l->have & blesense::Q_TEMP)) st["value"] = rounded(0, l->v[0]);
    else st["value"] = nullptr;
    st["busy"] = false;
    JsonObject a = st["attrs"].to<JsonObject>();
    QMask q = quantities(devs_[i]);
    for (int k = 0; k < N_QUANTITIES; k++) {
      if (!(q & qbit(k)) && !(l && (l->have & qbit(k)))) continue;
      if (l && (l->have & qbit(k))) a[blesense::quantityKey(k)] = rounded(k, l->v[k]);
      else a[blesense::quantityKey(k)] = nullptr;
    }
    if (l && l->lastMs) a["rssi"] = l->rssi;
    else a["rssi"] = nullptr;
    st["last"] = nullptr;
  }

  // (1.3.0) a binary sensor, a button or the dimmer of device i
  void fillSub(size_t i, uint8_t sub, int which, JsonObject st) {
    const Live* l = live_ ? &live_[i] : nullptr;
    st["available"] = l && l->available;
    st["busy"] = false;
    st["last"] = nullptr;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (sub == SUB_BINARY) {
      if (l && (l->binHave & (1u << which))) st["value"] = (l->binVal & (1u << which)) != 0;
      else st["value"] = nullptr;
      return;
    }
    if (sub == SUB_BUTTON) {
      int k = which > 0 ? which - 1 : 0;
      const char* w = l ? blesense::pressName(l->lastPress[k]) : nullptr;
      if (w) st["value"] = w;
      else st["value"] = nullptr;
      a["press"] = w ? w : nullptr;
      a["presses"] = l ? l->pressCount[k] : 0;
      if (l && l->pressAt[k]) a["at"] = l->pressAt[k];
      else a["at"] = nullptr;
      return;
    }
    const char* w = l ? blesense::dimmerName(l->lastDimmer) : nullptr;
    if (w) st["value"] = w;
    else st["value"] = nullptr;
    a["press"] = w ? w : nullptr;
    a["steps"] = l ? l->lastSteps : 0;
    a["presses"] = l ? l->dimmerCount : 0;
    if (l && l->dimmerAt) a["at"] = l->dimmerAt;
    else a["at"] = nullptr;
  }

  static void pressAttrs(JsonArray at, bool dimmer) {
    JsonObject p = at.add<JsonObject>();
    p["key"] = "press"; p["label"] = "Last press"; p["type"] = "string";
    JsonObject c = at.add<JsonObject>();
    c["key"] = "presses"; c["label"] = "Presses"; c["type"] = "number";
    if (dimmer) {
      JsonObject s = at.add<JsonObject>();
      s["key"] = "steps"; s["label"] = "Steps"; s["type"] = "number";
    }
    JsonObject t = at.add<JsonObject>();
    t["key"] = "at"; t["label"] = "Pressed at"; t["type"] = "number"; t["unit"] = "s";
  }

  // Every entity of device i: the sensor, its binary sensors, buttons and dimmer.
  void emitAll(size_t i, const char* what) {
    const Dev& d = devs_[i];
    events::emitEntity(entityId(d).c_str(), what);
    for (int b = 0; b < N_BINARY; b++)
      if (d.binaries & (1u << b)) events::emitEntity(subId(d, SUB_BINARY, b).c_str(), what);
    const uint8_t nb = nButtons(d.buttons);
    for (int k = 0; k < nb; k++) events::emitEntity(subId(d, SUB_BUTTON, nb > 1 ? k + 1 : 0).c_str(), what);
    if (d.buttons & DIMMER_BIT) events::emitEntity(subId(d, SUB_DIMMER, 0).c_str(), what);
  }

  QMask quantities(const Dev& d) const {
    if (d.quantities) return d.quantities;
    QMask q = blesense::defaultQuantities(d.format, "");
    return q;
  }

  // ---- lookups -------------------------------------------------------------------------------
  static String entityId(const Dev& d) { return String(MOD_ID) + "." + d.id; }
  static String subId(const Dev& d, uint8_t sub, int which) {
    String s = entityId(d);
    if (sub == SUB_BINARY) s += String("_") + blesense::binaryKey(which);
    else if (sub == SUB_BUTTON) s += which > 0 ? String("_button") + which : String("_button");
    else if (sub == SUB_DIMMER) s += "_dimmer";
    return s;
  }
 public:
  // (blesniff) see mod_blesense.h
  const Dev* configured(const uint8_t mac[6]) const {
    int i = byMac(mac);
    return i >= 0 ? &devs_[i] : nullptr;
  }

 private:
  int byMac(const uint8_t mac[6]) const {
    for (size_t i = 0; i < MAX_DEVICES; i++)
      if (devs_[i].used && memcmp(devs_[i].mac, mac, 6) == 0) return (int)i;
    return -1;
  }
  int byId(const char* id) const {
    for (size_t i = 0; i < MAX_DEVICES; i++)
      if (devs_[i].used && strcmp(devs_[i].id, id) == 0) return (int)i;
    return -1;
  }
  // "blesense.<id>" or (1.3.0) "blesense.<id>_<binary>" / "_button[n]" / "_dimmer" of a device that has it;
  // the device whose id matches exactly first (an id may hold "_" itself)
  int byEntity(const char* eid, uint8_t* sub, int* which) const {
    size_t n = strlen(MOD_ID);
    if (!eid || strncmp(eid, MOD_ID, n) != 0 || eid[n] != '.') return -1;
    const char* rest = eid + n + 1;
    int i = byId(rest);
    if (i >= 0) {
      if (sub) *sub = SUB_SENSOR;
      if (which) *which = 0;
      return i;
    }
    for (size_t k = 0; k < MAX_DEVICES; k++) {
      const Dev& d = devs_[k];
      if (!d.used) continue;
      size_t m = strlen(d.id);
      if (strncmp(rest, d.id, m) != 0 || rest[m] != '_') continue;
      const char* tail = rest + m + 1;
      for (int b = 0; b < N_BINARY; b++)
        if ((d.binaries & (1u << b)) && strcmp(tail, blesense::binaryKey(b)) == 0) {
          if (sub) *sub = SUB_BINARY;
          if (which) *which = b;
          return (int)k;
        }
      const uint8_t nb = nButtons(d.buttons);
      if (nb == 1 && strcmp(tail, "button") == 0) {
        if (sub) *sub = SUB_BUTTON;
        if (which) *which = 0;
        return (int)k;
      }
      if (nb > 1 && strncmp(tail, "button", 6) == 0 && tail[6] >= '1' && tail[6] <= '0' + nb && !tail[7]) {
        if (sub) *sub = SUB_BUTTON;
        if (which) *which = tail[6] - '0';
        return (int)k;
      }
      if ((d.buttons & DIMMER_BIT) && strcmp(tail, "dimmer") == 0) {
        if (sub) *sub = SUB_DIMMER;
        if (which) *which = 0;
        return (int)k;
      }
    }
    return -1;
  }
  Dev* freeSlot() {
    for (auto& d : devs_)
      if (!d.used) return &d;
    return nullptr;
  }
  size_t count() const {
    size_t n = 0;
    for (auto& d : devs_) n += d.used ? 1 : 0;
    return n;
  }
  const Learnt* learnt(const uint8_t mac[6]) const {
    if (!learn_) return nullptr;
    for (size_t i = 0; i < MAX_LEARN; i++)
      if (learn_[i].used && memcmp(learn_[i].mac, mac, 6) == 0) return &learn_[i];
    return nullptr;
  }
  size_t learnCount() const {
    size_t n = 0;
    for (size_t i = 0; learn_ && i < MAX_LEARN; i++) n += learn_[i].used ? 1 : 0;
    return n;
  }
  bool learning(uint32_t now) const { return learnUntil_ && (int32_t)(learnUntil_ - now) > 0; }

  void makeId(const char* name, char* out, size_t cap) {
    char base[21];
    size_t n = 0;
    bool us = false;
    for (const char* p = name; *p && n < 16; p++) {
      char c = *p;
      if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
      bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
      if (ok) { base[n++] = c; us = false; }
      else if (n && !us) { base[n++] = '_'; us = true; }
    }
    while (n && base[n - 1] == '_') n--;
    base[n] = 0;
    if (!n) copyStr(base, sizeof base, "sensor");
    copyStr(out, cap, base);
    for (int i = 2; byId(out) >= 0 && i < 100; i++) snprintf(out, cap, "%.16s_%d", base, i);   // 16 + "_99": fits the 20 of an id
  }

  // (PROTOCOL.md 11.5.3) The whole list, in its new order: an item with a known id is that sensor
  // (its entity stays), one without is new; a sensor left out is deleted. (1.3.0) An item's "key":
  // absent or "" keeps the stored key, "-" removes it, 32 hex digits set it.
  bool setObjects(JsonVariantConst v, String& err) {
    if (!v.is<JsonArrayConst>()) { err = "devices: a list of sensors"; return false; }
    JsonArrayConst a = v.as<JsonArrayConst>();
    if (a.size() > MAX_DEVICES) { err = "devices: at most 20 sensors"; return false; }
    Dev next[MAX_DEVICES];
    int from[MAX_DEVICES];
    int keyOps[MAX_DEVICES];
    memset(next, 0, sizeof next);
    size_t n = 0;
    for (JsonVariantConst it : a) {
      String item = String("devices: item ") + (n + 1) + ": ";
      if (!it.is<JsonObjectConst>()) { err = item + "not an object"; secureZero(next, sizeof next); return false; }
      JsonObjectConst o = it.as<JsonObjectConst>();
      Dev& d = next[n];
      const char* id = o["id"] | "";
      from[n] = *id ? byId(id) : -1;
      const char* nm = o["name"] | "";
      if (!*nm || !isCleanText(nm, 32)) { err = item + "a name of 1 to 32 characters"; secureZero(next, sizeof next); return false; }
      if (!bleadv::parseMac(o["mac"] | "", d.mac)) { err = item + "not a MAC address"; secureZero(next, sizeof next); return false; }
      int f = blesense::parseFormat(o["format"] | "auto");
      if (f < 0) { err = item + "format: auto, atc1441, pvvx, mibeacon, switchbot, govee or bthome"; secureZero(next, sizeof next); return false; }
      keyOps[n] = 0;
      const char* ks = o["key"] | "";
      if (*ks && !keyInput(ks, d.key, &keyOps[n])) { err = item + "key: 32 hex digits, or - to remove it"; secureZero(next, sizeof next); return false; }
      for (size_t k = 0; k < n; k++) {
        if (memcmp(next[k].mac, d.mac, 6) == 0) { err = item + "the same address as item " + (k + 1); secureZero(next, sizeof next); return false; }
        if (from[n] >= 0 && from[k] == from[n]) { err = item + "the same id as item " + (k + 1); secureZero(next, sizeof next); return false; }
      }
      d.used = true;
      d.format = (uint8_t)f;
      copyStr(d.name, sizeof d.name, nm);
      if (from[n] >= 0) {
        const Dev& old = devs_[from[n]];
        copyStr(d.id, sizeof d.id, old.id);
        bool same = memcmp(old.mac, d.mac, 6) == 0;
        d.quantities = same && old.format == d.format ? old.quantities : 0;
        d.binaries = same ? old.binaries : 0;
        d.buttons = same ? old.buttons : 0;
        if (keyOps[n] == 0 && same) {
          d.keySet = old.keySet;
          memcpy(d.key, old.key, 16);
        }
      }
      if (keyOps[n] == 1) d.keySet = true;
      if (keyOps[n] == 2) { d.keySet = false; secureZero(d.key, sizeof d.key); }
      n++;
    }
    // the readings move with their sensors
    Live* moved = live_ ? (Live*)bigAlloc(sizeof(Live) * MAX_DEVICES) : nullptr;
    if (live_ && !moved) { err = "devices: no memory"; secureZero(next, sizeof next); return false; }
    if (moved) memset(moved, 0, sizeof(Live) * MAX_DEVICES);
    for (size_t i = 0; i < MAX_DEVICES; i++) {
      if (!devs_[i].used) continue;
      bool kept = false;
      for (size_t k = 0; k < n; k++) kept = kept || from[k] == (int)i;
      if (!kept) emitAll(i, "removed");
    }
    Dev old[MAX_DEVICES];
    memcpy(old, devs_, sizeof old);
    memset(devs_, 0, sizeof devs_);
    for (size_t k = 0; k < n; k++) {
      devs_[k] = next[k];
      if (from[k] < 0) {
        char id[21];
        makeId(devs_[k].name, id, sizeof id);
        copyStr(devs_[k].id, sizeof devs_[k].id, id);
      } else if (moved && memcmp(old[from[k]].mac, devs_[k].mac, 6) == 0 && !keyOps[k]) {
        moved[k] = live_[from[k]];
      }
      bool same = from[k] >= 0 && strcmp(old[from[k]].name, devs_[k].name) == 0 && old[from[k]].format == devs_[k].format &&
                  memcmp(old[from[k]].mac, devs_[k].mac, 6) == 0;
      if (!same) emitAll(k, "added");   // new, or describe it again
    }
    secureZero(old, sizeof old);
    secureZero(next, sizeof next);
    if (moved) {
      memcpy(live_, moved, sizeof(Live) * MAX_DEVICES);
      bigFree(moved);
    }
    return true;
  }

  static void numField(JsonArray f, const char* key, const char* label, const char* help, int mn, int mx, const char* unit) {
    JsonObject o = f.add<JsonObject>();
    o["key"] = key; o["label"] = label; o["type"] = "number"; o["help"] = help;
    o["min"] = mn; o["max"] = mx; o["unit"] = unit;
  }
  static bool num16(JsonObjectConst in, const char* key, int mn, int mx, uint16_t* out, String& err) {
    JsonVariantConst v = in[key];
    if (v.isNull()) return true;
    if (!v.is<int>()) { err = String(key) + ": a number"; return false; }
    int x = v.as<int>();
    if (x < mn || x > mx) { err = String(key) + ": " + mn + " to " + mx; return false; }
    *out = (uint16_t)x;
    return true;
  }

  void freeTables() {
    if (live_) bigFree(live_);
    if (learn_) bigFree(learn_);
    live_ = nullptr;
    learn_ = nullptr;
  }

  // ---- NVS -----------------------------------------------------------------------------------
  void load() {
    Preferences p;
    String ns = nvsNamespace();
    if (!p.begin(ns.c_str(), true)) return;
    if (p.getBytesLength("cfg") == sizeof(Settings)) {
      Settings s;
      p.getBytes("cfg", &s, sizeof s);
      if (s.ver == CFG_VER && s.windowS >= 5 && s.periodS >= 5) set_ = s;
    }
    size_t n = 0;
    for (size_t i = 0; i < MAX_DEVICES; i++) {
      char k[5];
      snprintf(k, sizeof k, "d%u", (unsigned)i);
      size_t len = p.getBytesLength(k);
      Persist r;
      memset(&r, 0, sizeof r);
      if (len == sizeof(Persist)) {
        p.getBytes(k, &r, sizeof r);
        if (r.ver != 2) continue;
      } else if (len == sizeof(PersistV1)) {   // 1.1.0-1.2.0: no key, the seven quantities
        PersistV1 o;
        p.getBytes(k, &o, sizeof o);
        if (o.ver != 1) continue;
        r.ver = 2;
        r.format = o.format;
        r.quantities = o.quantities;
        memcpy(r.mac, o.mac, 6);
        memcpy(r.id, o.id, sizeof r.id);
        memcpy(r.name, o.name, sizeof r.name);
      } else {
        continue;
      }
      r.id[sizeof r.id - 1] = r.name[sizeof r.name - 1] = 0;
      if (!isSlug(r.id, 20) || r.format >= blesense::F_COUNT) continue;
      Dev& d = devs_[n++];
      d.used = true;
      d.format = r.format;
      d.quantities = r.quantities;
      d.binaries = r.binaries;
      d.buttons = r.buttons;
      d.keySet = r.keySet == 1;
      memcpy(d.key, r.key, 16);
      memcpy(d.mac, r.mac, 6);
      copyStr(d.id, sizeof d.id, r.id);
      copyStr(d.name, sizeof d.name, r.name);
      secureZero(&r, sizeof r);
    }
    p.end();
  }

  void save() {
    Preferences p;
    String ns = nvsNamespace();
    if (!p.begin(ns.c_str(), false)) { LOGE(MOD_ID, "NVS open failed"); return; }
    p.putBytes("cfg", &set_, sizeof set_);
    size_t n = 0;
    for (auto& d : devs_) {
      if (!d.used) continue;
      Persist r;
      memset(&r, 0, sizeof r);
      r.ver = 2;
      r.format = d.format;
      r.quantities = d.quantities;
      r.binaries = d.binaries;
      r.buttons = d.buttons;
      r.keySet = d.keySet ? 1 : 0;
      memcpy(r.key, d.key, 16);
      memcpy(r.mac, d.mac, 6);
      copyStr(r.id, sizeof r.id, d.id);
      copyStr(r.name, sizeof r.name, d.name);
      char k[5];
      snprintf(k, sizeof k, "d%u", (unsigned)n++);
      p.putBytes(k, &r, sizeof r);
      secureZero(&r, sizeof r);
    }
    for (size_t i = n; i < MAX_DEVICES; i++) {
      char k[5];
      snprintf(k, sizeof k, "d%u", (unsigned)i);
      if (p.isKey(k)) p.remove(k);
    }
    p.end();
  }

  Dev devs_[MAX_DEVICES];
  Settings set_;
  Live* live_ = nullptr;
  Learnt* learn_ = nullptr;
  uint32_t learnUntil_ = 0;
  uint32_t forgetAt_ = 0;     // (privacy) millis() when the learn list is wiped; 0 = nothing to wipe
  uint32_t lastTick_ = 0;
};

}  // namespace

Module* blesenseModule() {
  return bigStatic<BleSense>();   // (1.3.0, RAM) in PSRAM, not in internal .bss
}

bool blesenseConfigured(const uint8_t mac[6], char* name, size_t cap, bool* hasKey) {
  const Dev* d = g_self ? g_self->configured(mac) : nullptr;
  if (!d) return false;
  if (name && cap) copyStr(name, cap, d->name);
  if (hasKey) *hasKey = d->keySet;
  return true;
}

const uint8_t* blesenseKeyFor(const uint8_t mac[6]) {
  const Dev* d = g_self ? g_self->configured(mac) : nullptr;
  return d && d->keySet ? d->key : nullptr;
}

}  // namespace gw

#endif  // GW_WITH_BLESCAN
