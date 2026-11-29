// ZIGMon ESP32 Gateway - the `blesense` module (PROTOCOL.md 11.3): BLE thermometers and sensors.
//
// Passive: it pairs with nothing and connects to nothing. The shared scanner (core_blescan.h)
// hands it every advertisement; a configured device's packets are decoded (blesense_parse.h)
// into its entity "blesense.<id>", a `sensor` whose value is the temperature (when it has one)
// and whose attrs are what the device reports: temperature, humidity, battery, voltage,
// moisture, conductivity, illuminance, rssi. A device is unavailable after 15 minutes without a
// packet. "Learn" lists every device around whose packets it can read, with RSSI and values.
//
// Memory: the device list (what the user configured) is a small static table, so an off module
// can still be configured; the readings and the learn list are allocated in PSRAM (when the board
// has it) only while the module is on.
#include "mod_blesense.h"

#include <Preferences.h>
#include <math.h>

#include "ble_adv.h"
#include "ble_ident.h"
#include "ble_identjson.h"
#include "blesense_parse.h"
#include "core_ble.h"
#include "core_board.h"
#include "core_blescan.h"
#include "core_events.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_util.h"

namespace gw {
namespace {

using blesense::N_QUANTITIES;
using blesense::Reading;

const char* const MOD_ID = "blesense";
const size_t MAX_DEVICES = 20;
const size_t MAX_LEARN = GW_SMALL_PSRAM ? 16 : 24;   // (Ethernet) 2 MB PSRAM: fewer
const uint32_t STALE_MS = 15UL * 60UL * 1000UL;    // PROTOCOL.md 11.3: unavailable after 15 min
const uint16_t LEARN_S = 30;
const uint8_t CFG_VER = 1;

struct Dev {               // configured: static, also while the module is off
  bool used;
  uint8_t format;          // blesense::Format; F_NONE = any
  uint8_t quantities;      // what the entity describes (from the format, learn, or packets)
  uint8_t mac[6];
  char id[21];
  char name[33];
};

struct Persist {           // NVS record "d<n>" (version 1)
  uint8_t ver;
  uint8_t format;
  uint8_t quantities;
  uint8_t mac[6];
  char id[21];
  char name[33];
};

struct Live {              // per device, allocated by start()
  float v[N_QUANTITIES];
  float sent[N_QUANTITIES];   // as last reported in an event (rounded)
  uint8_t have;
  uint8_t sentHave;
  int8_t rssi;
  bool available;
  uint32_t lastMs;            // millis() of the last packet; 0 = none since start
  uint32_t lastUnix;
  uint32_t packets;
  char model[20];
};

struct Learnt {            // a device the learn scan could read
  bool used;
  uint8_t mac[6];
  uint8_t addrType;
  int8_t rssi;
  bool encrypted;
  uint8_t format;
  uint8_t have;
  float v[N_QUANTITIES];
  char model[20];
  uint32_t lastMs;
  bleid::Ident id;         // (1.1.1) its name, maker, ... (ble_ident.h)
};

struct Settings {
  uint8_t ver;
  uint16_t windowS;        // scan this long ...
  uint16_t periodS;        // ... every this often (period <= window: all the time)
};

class BleSense;
BleSense* g_self = nullptr;

float rounded(int q, float v) {
  float f = powf(10.0f, (float)blesense::quantityDecimals(q));
  return roundf(v * f) / f;
}

// The precision an event waits for: a change smaller than this is only in the next STATE read.
float step(int q) {
  switch (q) {
    case 0: return 0.1f;    // temperature
    case 1: return 1.0f;    // humidity
    case 3: return 0.05f;   // voltage
    default: return 1.0f;
  }
}

class BleSense : public Module, public blescan::Listener {
 public:
  const char* id() const override { return MOD_ID; }
  const char* name() const override { return "BLE sensors"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "thermo"; }
  const char* description() const override {
    return "BLE thermometers and plant sensors, read passively: LYWSD03MMC (ATC/PVVX), MiJia, SwitchBot, Govee, Mi Flora, BTHome.";
  }

  void begin() override {
    g_self = this;
    memset(devs_, 0, sizeof devs_);
    set_ = Settings{CFG_VER, 30, 60};
    load();
  }

  bool start() override {
    live_ = (Live*)bigAlloc(sizeof(Live) * MAX_DEVICES);
    learn_ = (Learnt*)bigAlloc(sizeof(Learnt) * MAX_LEARN);
    if (!live_ || !learn_) {
      freeTables();
      LOGE(MOD_ID, "no memory for the sensor tables");
      return false;
    }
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
        events::emitEntity(entityId(devs_[i]).c_str(), "state");
      }
    }
    if (learnUntil_ && (int32_t)(now - learnUntil_) >= 0) {
      learnUntil_ = 0;
      LOGI(MOD_ID, "learn scan done: %u readable device(s)", (unsigned)learnCount());
    }
  }

  // ---- the scanner ------------------------------------------------------------------------------
  void onAdvert(const bleadv::Advert& a, uint32_t now) override {
    if (!live_) return;
    int i = byMac(a.mac);
    Reading r;
    if (i >= 0) {
      Dev& d = devs_[i];
      if (!blesense::parse(a, &r, d.format == blesense::F_GOVEE)) return;
      if (d.format != blesense::F_NONE && r.format != d.format) return;   // another frame of the same address
      update(i, a, r, now);
      if (learning(now)) remember(a, r, now);
      return;
    }
    if (learning(now) && blesense::parse(a, &r) && (r.have || r.encrypted)) remember(a, r, now);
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
      e["actions"].to<JsonArray>();
      uint8_t q = quantities(d);
      if (q & blesense::Q_TEMP) e["unit"] = blesense::quantityUnit(0);
      JsonArray at = e["attrs"].to<JsonArray>();
      for (int k = 0; k < N_QUANTITIES; k++) {
        if (!(q & (1u << k))) continue;
        JsonObject o = at.add<JsonObject>();
        o["key"] = blesense::quantityKey(k);
        o["label"] = blesense::quantityLabel(k);
        o["type"] = "number";
        o["unit"] = blesense::quantityUnit(k);
      }
      JsonObject r = at.add<JsonObject>();
      r["key"] = "rssi"; r["label"] = "Signal"; r["type"] = "number"; r["unit"] = "dBm";
      e["confirm"].to<JsonArray>();
    }
  }

  void state(JsonObject out) override {
    for (size_t i = 0; i < MAX_DEVICES; i++)
      if (devs_[i].used) fillState(i, out[entityId(devs_[i])].to<JsonObject>());
  }

  bool stateOf(const char* eid, JsonObject out) override {
    int i = byEntity(eid);
    if (i < 0) return false;
    fillState((size_t)i, out);
    return true;
  }

  CommandResult command(const char* eid, const char*, JsonObjectConst) override {
    if (byEntity(eid) < 0) return CommandResult::fail(404, "unknown entity");
    return CommandResult::fail(400, "a sensor has no actions");
  }

  void overview(JsonObject out) override {
    size_t n = 0, up = 0, low = 0;
    for (size_t i = 0; i < MAX_DEVICES; i++) {
      if (!devs_[i].used) continue;
      n++;
      if (live_ && live_[i].available) {
        up++;
        if ((live_[i].have & blesense::Q_BATT) && live_[i].v[2] < 15) low++;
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
    JsonObject i = it.add<JsonObject>();
    i["key"] = "id"; i["label"] = "ID"; i["type"] = "slug"; i["max"] = 20; i["create_only"] = true;
    i["help"] = "Part of the entity id blesense.<id>. Leave empty to derive it from the name.";
    JsonObject d = c["discover"].to<JsonObject>();
    d["label"] = "Find sensors";
    d["hint"] = "Listens for 30 s and lists the devices around whose packets it can read.";
  }

  void settingsGet(JsonObject v) override {
    v["scan_window"] = set_.windowS;
    v["scan_period"] = set_.periodS;
    JsonArray l = v["devices"].to<JsonArray>();
    for (auto& d : devs_) {
      if (!d.used) continue;
      JsonObject o = l.add<JsonObject>();
      char mac[18];
      bleadv::macStr(d.mac, mac);
      o["name"] = d.name;
      o["mac"] = mac;
      o["format"] = blesense::formatName(d.format);
      o["id"] = d.id;
    }
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    Settings s = set_;
    if (!num16(in, "scan_window", 5, 600, &s.windowS, err) || !num16(in, "scan_period", 5, 3600, &s.periodS, err)) return false;
    if (!in["devices"].isNull() && !setObjects(in["devices"], err)) return false;
    set_ = s;
    save();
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
      if (live_ && live_[i].lastMs) {
        o["model"] = live_[i].model;
        o["age"] = (now - live_[i].lastMs) / 1000;
        o["rssi"] = live_[i].rssi;
        o["packets"] = live_[i].packets;
      }
    }
  }

  bool itemSave(const char* itemId, JsonObjectConst in, String& savedId, String& err) override {
    bool okN, okM, okF, okI;
    const char* nm = jstr(in, "name", 32, &okN);
    const char* ms = jstr(in, "mac", 17, &okM);
    const char* fs = jstr(in, "format", 12, &okF);
    const char* wantId = jstr(in, "id", 20, &okI);
    if (!okN || !*nm || !isCleanText(nm, 32) || strchr(nm, '|')) { err = "name: 1 to 32 characters, no |"; return false; }
    uint8_t mac[6];
    if (!okM || !bleadv::parseMac(ms, mac)) { err = "mac: a MAC address like A4:C1:38:12:34:56"; return false; }
    int f = okF ? blesense::parseFormat(fs) : -1;
    if (f < 0) { err = "format: auto, atc1441, pvvx, mibeacon, switchbot, govee or bthome"; return false; }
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
    // the attrs to describe: what learn read from it, else what its format usually has
    const Learnt* l = learnt(mac);
    d->quantities = l && l->have ? l->have : blesense::defaultQuantities((uint8_t)f, l ? l->model : "");
    if (live_ && macChanged) memset(&live_[d - devs_], 0, sizeof(Live));
    save();
    savedId = d->id;
    LOGI(MOD_ID, "sensor %s %s", d->id, itemId ? "updated" : "added");
    events::emitEntity(entityId(*d).c_str(), itemId ? "state" : "added");
    return true;
  }

  bool itemDelete(const char* itemId, String& err) override {
    int i = byId(itemId);
    if (i < 0) { err = "no such sensor"; return false; }
    String eid = entityId(devs_[i]);
    LOGI(MOD_ID, "sensor %s deleted", devs_[i].id);
    memset(&devs_[i], 0, sizeof devs_[i]);
    if (live_) memset(&live_[i], 0, sizeof(Live));
    save();
    events::emitEntity(eid.c_str(), "removed");
    return true;
  }

  bool discoverStart(String& err) override {
    if (!learn_) { err = "the module is off"; return false; }
    memset(learn_, 0, sizeof(Learnt) * MAX_LEARN);
    learnUntil_ = (uint32_t)millis() + LEARN_S * 1000u;
    if (!learnUntil_) learnUntil_ = 1;
    blescan::learn(LEARN_S);
    LOGI(MOD_ID, "learn scan: %u s", LEARN_S);
    return true;
  }

  void discoverGet(JsonObject out) override {
    uint32_t now = (uint32_t)millis();
    out["running"] = learning(now);
    out["left"] = learning(now) ? (learnUntil_ - now + 999) / 1000 : 0;
    blescan::Stats st = blescan::stats();
    JsonObject sc = out["scan"].to<JsonObject>();
    sc["scanning"] = st.scanning;
    sc["window"] = set_.windowS;
    sc["period"] = set_.periodS;
    sc["packets"] = st.adverts;
    sc["dropped"] = st.dropped;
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
      Reading rd;
      memset(&rd, 0, sizeof rd);
      rd.encrypted = l.encrypted;
      rd.have = l.have;
      memcpy(rd.v, l.v, sizeof rd.v);
      char sum[96];
      blesense::summary(rd, sum, sizeof sum);
      o["detail"] = sum;
      o["label"] = l.model[0] ? l.model : blesense::formatLabel(l.format);
      o["age"] = (now - l.lastMs) / 1000;
      JsonObject v = o["values"].to<JsonObject>();
      for (int k = 0; k < N_QUANTITIES; k++)
        if (l.have & (1u << k)) v[blesense::quantityKey(k)] = rounded(k, l.v[k]);
      int known = byMac(l.mac);
      o["known"] = known >= 0;
      if (known >= 0) o["known_as"] = devs_[known].name;
      // (1.1.1) the suggested name: the device's own name when it has one, else model + the MAC's end
      char sug[33];
      if (l.id.name[0]) snprintf(sug, sizeof sug, "%s", l.id.name);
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
    p.println("blesense del <id>                          delete a sensor");
    p.println("blesense scan <window s> <period s>        the scan duty (window = period: all the time)");
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argv[1];
    uint32_t now = (uint32_t)millis();
    if (strcmp(sub, "list") == 0) {
      blescan::Stats st = blescan::stats();
      p.printf("scan %u s every %u s (%s), %lu packets, %lu dropped\n", set_.windowS, set_.periodS,
               st.scanning ? "listening now" : "idle now", (unsigned long)st.adverts, (unsigned long)st.dropped);
      if (!count()) p.println("no sensors yet: blesense learn");
      for (size_t i = 0; i < MAX_DEVICES; i++) {
        Dev& d = devs_[i];
        if (!d.used) continue;
        char mac[18];
        bleadv::macStr(d.mac, mac);
        p.printf("  %-14s %-24s %s  ", d.id, d.name, mac);
        Live& l = live_[i];
        if (!l.lastMs) { p.println("not heard yet"); continue; }
        Reading rd;
        memset(&rd, 0, sizeof rd);
        rd.have = l.have;
        memcpy(rd.v, l.v, sizeof rd.v);
        char sum[96];
        blesense::summary(rd, sum, sizeof sum);
        p.printf("%s  %d dBm  %lus ago%s\n", sum, l.rssi, (unsigned long)((now - l.lastMs) / 1000), l.available ? "" : "  UNAVAILABLE");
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
      for (size_t i = 0; i < MAX_LEARN; i++) {
        const Learnt& l = learn_[i];
        if (!l.used) continue;
        n++;
        Reading rd;
        memset(&rd, 0, sizeof rd);
        rd.encrypted = l.encrypted;
        rd.have = l.have;
        memcpy(rd.v, l.v, sizeof rd.v);
        char mac[18], sum[96];
        bleadv::macStr(l.mac, mac);
        blesense::summary(rd, sum, sizeof sum);
        p.printf("  %s  %4d dBm  %-12s %-18s %s%s\n", mac, l.rssi, blesense::formatName(l.format), l.model, sum,
                 byMac(l.mac) >= 0 ? "  (added)" : "");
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
    return false;
  }

 private:
  // ---- readings ------------------------------------------------------------------------------
  void update(int i, const bleadv::Advert& a, const Reading& r, uint32_t now) {
    Live& l = live_[i];
    Dev& d = devs_[i];
    bool was = l.available;
    for (int k = 0; k < N_QUANTITIES; k++)
      if (r.have & (1u << k)) l.v[k] = r.v[k];
    l.have |= r.have;
    l.rssi = a.rssi;
    l.lastMs = now ? now : 1;
    l.lastUnix = nowUnix();
    l.packets++;
    if (r.model[0]) copyStr(l.model, sizeof l.model, r.model);
    if (r.encrypted) return;   // heard, but nothing to read: not "available" on that alone
    if (r.have) l.available = true;
    if ((l.have & ~quantities(d)) != 0) {   // it reports more than described: describe it again
      d.quantities = (uint8_t)(quantities(d) | l.have);
      save();
      events::emitEntity(entityId(d).c_str(), "added");   // "describe again" (PROTOCOL.md 8)
    }
    bool changed = was != l.available || (l.have & ~l.sentHave) != 0;
    for (int k = 0; k < N_QUANTITIES && !changed; k++)
      if ((l.have & (1u << k)) && fabsf(rounded(k, l.v[k]) - l.sent[k]) >= step(k) - 0.0001f) changed = true;
    if (!changed) return;
    for (int k = 0; k < N_QUANTITIES; k++) l.sent[k] = rounded(k, l.v[k]);
    l.sentHave = l.have;
    if (!was) LOGI(MOD_ID, "%s: reporting (%d dBm)", d.name, a.rssi);
    events::emitEntity(entityId(d).c_str(), "state");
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
    slot->encrypted = r.encrypted && !slot->have;
    slot->format = r.format;
    for (int k = 0; k < N_QUANTITIES; k++)
      if (r.have & (1u << k)) slot->v[k] = r.v[k];
    slot->have |= r.have;
    if (r.model[0]) copyStr(slot->model, sizeof slot->model, r.model);
    bleid::identify(a, &slot->id);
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
    uint8_t q = quantities(devs_[i]);
    for (int k = 0; k < N_QUANTITIES; k++) {
      if (!(q & (1u << k)) && !(l && (l->have & (1u << k)))) continue;
      if (l && (l->have & (1u << k))) a[blesense::quantityKey(k)] = rounded(k, l->v[k]);
      else a[blesense::quantityKey(k)] = nullptr;
    }
    if (l && l->lastMs) a["rssi"] = l->rssi;
    else a["rssi"] = nullptr;
    st["last"] = nullptr;
  }

  uint8_t quantities(const Dev& d) const {
    return d.quantities ? d.quantities : blesense::defaultQuantities(d.format, "");
  }

  // ---- lookups -------------------------------------------------------------------------------
  static String entityId(const Dev& d) { return String(MOD_ID) + "." + d.id; }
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
  int byEntity(const char* eid) const {
    size_t n = strlen(MOD_ID);
    if (strncmp(eid, MOD_ID, n) != 0 || eid[n] != '.') return -1;
    return byId(eid + n + 1);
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
  // (its entity stays), one without is new; a sensor left out is deleted.
  bool setObjects(JsonVariantConst v, String& err) {
    if (!v.is<JsonArrayConst>()) { err = "devices: a list of sensors"; return false; }
    JsonArrayConst a = v.as<JsonArrayConst>();
    if (a.size() > MAX_DEVICES) { err = "devices: at most 20 sensors"; return false; }
    Dev next[MAX_DEVICES];
    int from[MAX_DEVICES];
    memset(next, 0, sizeof next);
    size_t n = 0;
    for (JsonVariantConst it : a) {
      String item = String("devices: item ") + (n + 1) + ": ";
      if (!it.is<JsonObjectConst>()) { err = item + "not an object"; return false; }
      JsonObjectConst o = it.as<JsonObjectConst>();
      Dev& d = next[n];
      const char* id = o["id"] | "";
      from[n] = *id ? byId(id) : -1;
      const char* nm = o["name"] | "";
      if (!*nm || !isCleanText(nm, 32)) { err = item + "a name of 1 to 32 characters"; return false; }
      if (!bleadv::parseMac(o["mac"] | "", d.mac)) { err = item + "not a MAC address"; return false; }
      int f = blesense::parseFormat(o["format"] | "auto");
      if (f < 0) { err = item + "format: auto, atc1441, pvvx, mibeacon, switchbot, govee or bthome"; return false; }
      for (size_t k = 0; k < n; k++) {
        if (memcmp(next[k].mac, d.mac, 6) == 0) { err = item + "the same address as item " + (k + 1); return false; }
        if (from[n] >= 0 && from[k] == from[n]) { err = item + "the same id as item " + (k + 1); return false; }
      }
      d.used = true;
      d.format = (uint8_t)f;
      copyStr(d.name, sizeof d.name, nm);
      if (from[n] >= 0) {
        const Dev& old = devs_[from[n]];
        copyStr(d.id, sizeof d.id, old.id);
        d.quantities = memcmp(old.mac, d.mac, 6) == 0 && old.format == d.format ? old.quantities : 0;
      }
      n++;
    }
    // the readings move with their sensors
    Live* moved = live_ ? (Live*)bigAlloc(sizeof(Live) * MAX_DEVICES) : nullptr;
    if (live_ && !moved) { err = "devices: no memory"; return false; }
    for (size_t i = 0; i < MAX_DEVICES; i++) {
      if (!devs_[i].used) continue;
      bool kept = false;
      for (size_t k = 0; k < n; k++) kept = kept || from[k] == (int)i;
      if (!kept) events::emitEntity(entityId(devs_[i]).c_str(), "removed");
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
      } else if (moved && memcmp(old[from[k]].mac, devs_[k].mac, 6) == 0) {
        moved[k] = live_[from[k]];
      }
      bool same = from[k] >= 0 && strcmp(old[from[k]].name, devs_[k].name) == 0 && old[from[k]].format == devs_[k].format &&
                  memcmp(old[from[k]].mac, devs_[k].mac, 6) == 0;
      if (!same) events::emitEntity(entityId(devs_[k]).c_str(), "added");   // new, or describe it again
    }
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
      if (p.getBytesLength(k) != sizeof(Persist)) continue;
      Persist r;
      p.getBytes(k, &r, sizeof r);
      r.id[sizeof r.id - 1] = r.name[sizeof r.name - 1] = 0;
      if (r.ver != 1 || !isSlug(r.id, 20) || r.format >= blesense::F_COUNT) continue;
      Dev& d = devs_[n++];
      d.used = true;
      d.format = r.format;
      d.quantities = r.quantities;
      memcpy(d.mac, r.mac, 6);
      copyStr(d.id, sizeof d.id, r.id);
      copyStr(d.name, sizeof d.name, r.name);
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
      r.ver = 1;
      r.format = d.format;
      r.quantities = d.quantities;
      memcpy(r.mac, d.mac, 6);
      copyStr(r.id, sizeof r.id, d.id);
      copyStr(r.name, sizeof r.name, d.name);
      char k[5];
      snprintf(k, sizeof k, "d%u", (unsigned)n++);
      p.putBytes(k, &r, sizeof r);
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
  uint32_t lastTick_ = 0;
};

}  // namespace

Module* blesenseModule() {
  static BleSense m;
  return &m;
}

}  // namespace gw
