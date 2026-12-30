// ZIGMon ESP32 Gateway - the `blepresence` module (PROTOCOL.md 11.3): BLE presence.
//
// Each tag is a `binary_sensor` "blepresence.<id>" (value true = here) with the attrs `rssi`
// (smoothed, dBm) and `last_seen` (Unix s). A tag is an iBeacon (UUID, and major/minor or any), or a
// device by its static MAC address: a key-finder tag, a band, a beacon. A phone's own address is
// random and changes every few minutes: (phones) a phone is a tag by its identity key (IRK), which it
// hands over once when it pairs with the gateway (the Bluetooth remote, mod_blehid.h: "Add a phone")
// or which is typed in; it is recognised behind every new address (blepresence_logic.h: resolve(),
// once per address, at most one AES block per phone key). The key is write-only, like a sensor's
// bindkey: shown as ••xx, never logged, never in describe (its "tag" is a fingerprint).
//
// Privacy: only the tags the user added are followed and kept. "Find nearby" lists what is around in
// memory only, while its dialog is open (forgotten 10 minutes after the scan); nothing of it is
// logged or sent to ZIGMon.
//
// Here: the tag's smoothed RSSI reaches its threshold (default -85 dBm); once here, it stays in
// range down to 4 dB below it. Away: nothing in range for "away after" (default 120 s). See
// blepresence_logic.h. Shares the passive scan with `blesense` (core_blescan.h).
//
// Memory: the tag list is a small static table (configurable while off); the trackers and the
// learn list are allocated (PSRAM when there is some) only while the module is on.
#include "gw_config.h"
// (1.12.0) BLE (NimBLE): not on a board without it (the WROOM-32, Bluetooth Classic there)
#if GW_WITH_BLESCAN

#include "mod_blepresence.h"

#include <Preferences.h>

#include "ble_adv.h"
#include "ble_ident.h"
#include "ble_identjson.h"
#include "blepresence_logic.h"
#include "core_board.h"
#include "core_blescan.h"
#include "core_events.h"
#include "core_json.h"
#include "core_known.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_ble.h"
#include "core_memdiag.h"
#include "core_sys.h"
#include "core_util.h"
#include "mod_blehid.h"

namespace gw {
namespace {

using namespace blepresence;

const char* const MOD_ID = "blepresence";
const size_t MAX_TAGS = 16;
const size_t MAX_LEARN = GW_SMALL_PSRAM ? 32 : 48;   // (1.1.1) rotating addresses too; (Ethernet) 2 MB PSRAM: fewer
const uint16_t LEARN_S = 20;
const uint32_t LEARN_KEEP_MS = 10UL * 60UL * 1000UL;   // (privacy) what Find nearby heard is forgotten this long after
const int DEF_THRESHOLD = -85;
const uint16_t DEF_AWAY_S = 120;
const uint8_t CFG_VER = 1;

struct Tag {               // configured: static, also while the module is off
  bool used;
  TagId tid;
  int8_t threshold;        // dBm
  uint16_t awayS;
  char id[21];
  char name[33];
};

struct Persist {           // NVS record "t<n>" (version 1)
  uint8_t ver;
  TagId tid;
  int8_t threshold;
  uint16_t awayS;
  char id[21];
  char name[33];
};

struct Seen {              // the learn list: an iBeacon (by UUID/major/minor) or a device (by MAC)
  bool used;
  bool beacon;
  Ibeacon ib;
  uint8_t mac[6];
  uint8_t addrType;
  int8_t rssi;
  uint16_t packets;
  uint32_t lastMs;
  int8_t phone;            // (phones) the phone tag its rotating address resolved to, or -1
  bleid::Ident id;         // (1.1.1) what it is: name, maker, kind, ... (ble_ident.h)
};

struct PhoneKeys {         // (phones) allocated with the trackers: the phone tags' expanded keys, the memo
  aes::Key128 key[MAX_TAGS];
  const aes::Key128* ptr[MAX_TAGS];   // nullptr: tag i is no phone
  RpaMemo memo;
  uint8_t phones;          // how many phone tags
  uint32_t aesOps;         // AES blocks computed since start (the cost, for `blepresence list`)
};

struct Settings {
  uint8_t ver;
  uint16_t windowS;
  uint16_t periodS;
};

class BlePresence : public Module, public blescan::Listener {
 public:
  const char* id() const override { return MOD_ID; }
  const char* name() const override { return "BLE presence"; }
  const char* version() const override { return "1.0.3"; }
  const char* icon() const override { return "presence"; }
  const char* description() const override {
    return "Who is here, by BLE tags, iBeacons and phones (paired once, then known behind their rotating address): "
           "here or away, with the signal.";
  }

  void begin() override {
    memset(tags_, 0, sizeof tags_);
    set_ = Settings{CFG_VER, 60, 60};   // all the time: arrivals show within seconds
    load();
  }

  // (1.3.0, RAM) the first BLE module starts NimBLE: it must fit
  bool fitsToStart(char* why, size_t cap) override { return ble::up() || mem::fits(memwatch::C_NIMBLE, 0, why, cap); }
  bool start() override {
    tr_ = (Tracker*)bigAlloc(sizeof(Tracker) * MAX_TAGS);
    seen_ = (Seen*)bigAlloc(sizeof(Seen) * MAX_LEARN);
    pk_ = (PhoneKeys*)bigAlloc(sizeof(PhoneKeys));   // (phones) ~3 KB, PSRAM when the board has it
    if (!tr_ || !seen_ || !pk_) {
      freeTables();
      LOGE(MOD_ID, "no memory for the tag tables");
      return false;
    }
    memset(tr_, 0, sizeof(Tracker) * MAX_TAGS);
    memset(seen_, 0, sizeof(Seen) * MAX_LEARN);
    memset(pk_, 0, sizeof(PhoneKeys));
    phoneKeys();
    if (!blescan::subscribe(this, set_.windowS, set_.periodS)) {
      freeTables();
      LOGE(MOD_ID, "the BLE scanner has no room for another listener");
      return false;
    }
    LOGI(MOD_ID, "%u tag(s)", (unsigned)count());
    return true;
  }

  bool stop() override {
    blescan::unsubscribe(this);
    freeTables();
    learnUntil_ = 0;
    return true;
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    if (now - lastTick_ < 1000) return;
    lastTick_ = now;
    Guard g;
    if (!enabled() || !tr_) return;
    for (size_t i = 0; i < MAX_TAGS; i++) {
      if (!tags_[i].used) continue;
      if (onTick(tr_[i], tags_[i].awayS * 1000u, now)) {
        LOGI(MOD_ID, "%s: away", tags_[i].name);
        events::emitEntity(entityId(tags_[i]).c_str(), "state");
      }
    }
    if (learnUntil_ && (int32_t)(now - learnUntil_) >= 0) {
      learnUntil_ = 0;
      forgetAt_ = now + LEARN_KEEP_MS;
      if (!forgetAt_) forgetAt_ = 1;
    }
    if (forgetAt_ && (int32_t)(now - forgetAt_) >= 0) {   // (privacy) what was around is not kept
      forgetAt_ = 0;
      memset(seen_, 0, sizeof(Seen) * MAX_LEARN);
    }
  }

  // ---- the scanner ------------------------------------------------------------------------------
  void onAdvert(const bleadv::Advert& a, uint32_t now) override {
    if (!tr_) return;
    Ibeacon ib;
    bool isBeacon = parseIbeacon(a, &ib);
    // (phones) a rotating address: the phone it belongs to, from the memo or at most one AES block per phone
    // key (only when phones are added; a public / static address costs nothing)
    const int phone = pk_->phones ? resolve(pk_->memo, a.addrType, a.mac, pk_->ptr, MAX_TAGS, &pk_->aesOps) : -1;
    for (size_t i = 0; i < MAX_TAGS; i++) {
      Tag& t = tags_[i];
      if (!t.used) continue;
      if (t.tid.kind == K_IRK ? phone != (int)i : !matches(t.tid, a, isBeacon ? &ib : nullptr)) continue;
      if (onPacket(tr_[i], a.rssi, t.threshold, t.awayS * 1000u, now, nowUnix())) {
        LOGI(MOD_ID, "%s: here (%d dBm)", t.name, smoothed(tr_[i]));
        events::emitEntity(entityId(t).c_str(), "state");
      }
    }
    if (learning(now)) remember(a, isBeacon ? &ib : nullptr, now, phone);
  }

  // ---- entities ------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    for (auto& t : tags_) {
      if (!t.used) continue;
      JsonObject e = out.add<JsonObject>();
      e["id"] = entityId(t);
      e["module"] = MOD_ID;
      e["type"] = "binary_sensor";
      e["name"] = t.name;
      e["device_class"] = "presence";   // additive: a hint for the icon
      // (1.3.0, PROTOCOL.md 11.10) what the tag is, the same on every gateway: ZIGMon follows one tag across
      // gateways by it (the room it is in). "mac:AA:BB:CC:DD:EE:FF" or "ibeacon:<uuid>:<major>:<minor>" (-1 = any)
      {
        char key[72];
        if (t.tid.kind == K_MAC) {
          char mac[18];
          bleadv::macStr(t.tid.mac, mac);
          snprintf(key, sizeof key, "mac:%s", mac);
        } else if (t.tid.kind == K_IRK) {
          irkFingerprint(t.tid.irk, key);   // (phones) "irk:<16 hex>": never the key itself
        } else {
          char u[37];
          uuidStr(t.tid.uuid, u);
          snprintf(key, sizeof key, "ibeacon:%s:%ld:%ld", u, (long)t.tid.major, (long)t.tid.minor);
        }
        e["tag"] = key;
        e["uid"] = key;   // (PROTOCOL.md 5.3) the tag itself, whatever it is called
      }
      e["actions"].to<JsonArray>();
      JsonArray at = e["attrs"].to<JsonArray>();
      JsonObject r = at.add<JsonObject>();
      r["key"] = "rssi"; r["label"] = "Signal"; r["type"] = "number"; r["unit"] = "dBm";
      JsonObject l = at.add<JsonObject>();
      l["key"] = "last_seen"; l["label"] = "Last seen"; l["type"] = "number"; l["unit"] = "s";
      e["confirm"].to<JsonArray>();
    }
  }

  void state(JsonObject out) override {
    for (size_t i = 0; i < MAX_TAGS; i++)
      if (tags_[i].used) fillState(i, out[entityId(tags_[i])].to<JsonObject>());
  }

  bool stateOf(const char* eid, JsonObject out) override {
    int i = byEntity(eid);
    if (i < 0) return false;
    fillState((size_t)i, out);
    return true;
  }

  CommandResult command(const char* eid, const char*, JsonObjectConst) override {
    if (byEntity(eid) < 0) return CommandResult::fail(404, "unknown entity");
    return CommandResult::fail(400, "a presence sensor has no actions");
  }

  void overview(JsonObject out) override {
    size_t n = 0, here = 0;
    for (size_t i = 0; i < MAX_TAGS; i++) {
      if (!tags_[i].used) continue;
      n++;
      if (tr_ && tr_[i].here) here++;
    }
    char t[64];
    if (!n) snprintf(t, sizeof t, "No tags yet: use Find nearby");
    else snprintf(t, sizeof t, "%u of %u tag%s here", (unsigned)here, (unsigned)n, n == 1 ? "" : "s");
    out["text"] = t;
    out["level"] = n ? "ok" : "info";
    out["count"] = n;
    out["here"] = here;
  }

  // ---- settings ------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    numField(f, "scan_window", "Scan for", "How long each scan listens.", 5, 600, "s");
    numField(f, "scan_period", "Scan every", "How often a scan starts; the same as \"Scan for\" = listen all the time "
             "(the default: arrivals show within seconds). A tag's \"away after\" should be at least twice this.", 5, 3600, "s");
    JsonObject fd = f.add<JsonObject>();   // (1.3.0) the scanner's, shared with blesense
    fd["key"] = "full_duty"; fd["label"] = "Full radio time on Ethernet"; fd["type"] = "bool";
    fd["help"] = "While Ethernet carries the gateway and Wi-Fi is idle, the scanner listens all the time instead of "
                 "40 ms of every 100. Shared with BLE sensors.";
    JsonObject l = f.add<JsonObject>();   // (PROTOCOL.md 11.5.3) the tags, for ZIGMon's remote configuration
    l["key"] = "tags"; l["label"] = "Tags"; l["type"] = "objects"; l["item_label"] = "tag";
    l["max_items"] = MAX_TAGS; l["can_add"] = true;
    l["web"] = false;
    l["help"] = "An iBeacon (UUID, major and minor; -1 = any) or a device with a fixed MAC address. Here from: the smoothed "
                "signal that counts as here; away after: seconds with nothing in range. The id is the entity's (blepresence.<id>).";
    JsonArray itf = l["item_fields"].to<JsonArray>();
    JsonObject f1 = itf.add<JsonObject>();
    f1["key"] = "name"; f1["label"] = "Name"; f1["type"] = "text"; f1["max_len"] = 32;
    JsonObject f2 = itf.add<JsonObject>();
    f2["key"] = "kind"; f2["label"] = "Identified by"; f2["type"] = "select"; f2["default"] = "ibeacon";
    JsonArray f2o = f2["options"].to<JsonArray>();
    JsonObject k1 = f2o.add<JsonObject>(); k1["value"] = "ibeacon"; k1["label"] = "iBeacon";
    JsonObject k2 = f2o.add<JsonObject>(); k2["value"] = "mac"; k2["label"] = "MAC address";
    JsonObject k3 = f2o.add<JsonObject>(); k3["value"] = "irk"; k3["label"] = "Phone (identity key)";
    JsonObject fi = itf.add<JsonObject>();   // (phones, PROTOCOL.md 11.13) write-only, like a sensor's key
    fi["key"] = "irk"; fi["label"] = "Phone's identity key (IRK)"; fi["type"] = "secret"; fi["max_len"] = 48;
    fi["help"] = "32 hex digits, or the base64 an iPhone's keychain shows. Left empty: unchanged. "
                 "Easier: pair the phone with the gateway (its page: BLE presence, Add a phone).";
    JsonObject f3 = itf.add<JsonObject>();
    f3["key"] = "uuid"; f3["label"] = "iBeacon UUID"; f3["type"] = "text"; f3["max_len"] = 36;
    JsonObject f4 = itf.add<JsonObject>();
    f4["key"] = "major"; f4["label"] = "Major"; f4["type"] = "number"; f4["min"] = -1; f4["max"] = 65535; f4["step"] = 1; f4["default"] = -1;
    JsonObject f5 = itf.add<JsonObject>();
    f5["key"] = "minor"; f5["label"] = "Minor"; f5["type"] = "number"; f5["min"] = -1; f5["max"] = 65535; f5["step"] = 1; f5["default"] = -1;
    JsonObject f6 = itf.add<JsonObject>();
    f6["key"] = "mac"; f6["label"] = "MAC address"; f6["type"] = "text"; f6["max_len"] = 17;
    JsonObject f7 = itf.add<JsonObject>();
    f7["key"] = "threshold"; f7["label"] = "Here from"; f7["type"] = "number"; f7["min"] = -110; f7["max"] = -30; f7["step"] = 1;
    f7["unit"] = "dBm"; f7["default"] = DEF_THRESHOLD;
    JsonObject f8 = itf.add<JsonObject>();
    f8["key"] = "away"; f8["label"] = "Away after"; f8["type"] = "number"; f8["min"] = 10; f8["max"] = 3600; f8["step"] = 1;
    f8["unit"] = "s"; f8["default"] = DEF_AWAY_S;
    JsonObject f9 = itf.add<JsonObject>();
    f9["key"] = "id"; f9["label"] = "ID"; f9["type"] = "text"; f9["readonly"] = true;

    JsonObject c = s["collection"].to<JsonObject>();
    c["key"] = "tags";
    c["title"] = "Tags";
    c["item"] = "tag";
    c["max"] = MAX_TAGS;
    c["entity_prefix"] = "blepresence.";
    JsonArray it = c["fields"].to<JsonArray>();
    JsonObject n = it.add<JsonObject>();
    n["key"] = "name"; n["label"] = "Name"; n["type"] = "text"; n["required"] = true; n["max"] = 32; n["placeholder"] = "Anna's keys";
    JsonObject k = it.add<JsonObject>();
    k["key"] = "kind"; k["label"] = "Identified by"; k["type"] = "select";
    JsonArray ko = k["options"].to<JsonArray>();
    JsonObject o1 = ko.add<JsonObject>(); o1["value"] = "ibeacon"; o1["label"] = "iBeacon";
    JsonObject o2 = ko.add<JsonObject>(); o2["value"] = "mac"; o2["label"] = "MAC address";
    JsonObject o3 = ko.add<JsonObject>(); o3["value"] = "irk"; o3["label"] = "Phone (identity key)";
    JsonObject ik = it.add<JsonObject>();
    ik["key"] = "irk"; ik["label"] = "Identity key (IRK)"; ik["type"] = "secret"; ik["max"] = 48;
    ik["placeholder"] = "32 hex digits, or base64";
    ik["help"] = "The phone's Identity Resolving Key: 32 hex digits, or the base64 an iPhone's keychain shows. "
                 "Never shown again. Easier: Add a phone pairs it once and takes the key itself.";
    JsonObject u = it.add<JsonObject>();
    u["key"] = "uuid"; u["label"] = "iBeacon UUID"; u["type"] = "text"; u["max"] = 36;
    u["pattern"] = "^[0-9A-Fa-f]{8}-?[0-9A-Fa-f]{4}-?[0-9A-Fa-f]{4}-?[0-9A-Fa-f]{4}-?[0-9A-Fa-f]{12}$";
    JsonObject ma = it.add<JsonObject>();
    ma["key"] = "major"; ma["label"] = "Major"; ma["type"] = "number"; ma["min"] = -1; ma["max"] = 65535; ma["help"] = "-1 = any";
    JsonObject mi = it.add<JsonObject>();
    mi["key"] = "minor"; mi["label"] = "Minor"; mi["type"] = "number"; mi["min"] = -1; mi["max"] = 65535; mi["help"] = "-1 = any";
    JsonObject mc = it.add<JsonObject>();
    mc["key"] = "mac"; mc["label"] = "MAC address"; mc["type"] = "text"; mc["max"] = 17;
    mc["pattern"] = "^([0-9A-Fa-f]{2}[:-]?){5}[0-9A-Fa-f]{2}$";
    JsonObject th = it.add<JsonObject>();
    th["key"] = "threshold"; th["label"] = "Here from"; th["type"] = "number"; th["min"] = -110; th["max"] = -30; th["unit"] = "dBm";
    th["help"] = "The smoothed signal must reach this to count as here; -85 suits a room or two, -70 the same room.";
    JsonObject aw = it.add<JsonObject>();
    aw["key"] = "away"; aw["label"] = "Away after"; aw["type"] = "number"; aw["min"] = 10; aw["max"] = 3600; aw["unit"] = "s";
    aw["help"] = "Nothing in range this long = away. Tags send every 1-10 s; more makes it steadier.";
    JsonObject i = it.add<JsonObject>();
    i["key"] = "id"; i["label"] = "ID"; i["type"] = "slug"; i["max"] = 20; i["create_only"] = true;
    i["help"] = "Part of the entity id blepresence.<id>. Leave empty to derive it from the name.";
    JsonObject d = c["discover"].to<JsonObject>();
    d["label"] = "Find nearby";
    d["hint"] = "Listens for 20 s and lists the beacons and devices around with what they are, strongest first.";
  }

  void settingsGet(JsonObject v) override {
    v["scan_window"] = set_.windowS;
    v["scan_period"] = set_.periodS;
    v["full_duty"] = blescan::fullDuty();
    JsonArray l = v["tags"].to<JsonArray>();
    for (auto& t : tags_)
      if (t.used) tagObject(t, l.add<JsonObject>());
  }

  static void tagObject(const Tag& t, JsonObject o) {
    o["name"] = t.name;
    o["kind"] = kindName(t.tid.kind);
    char u[37] = "", mac[18] = "";
    if (t.tid.kind == K_IBEACON) uuidStr(t.tid.uuid, u);
    else if (t.tid.kind == K_MAC) bleadv::macStr(t.tid.mac, mac);
    o["uuid"] = u;
    o["major"] = t.tid.kind == K_IBEACON ? t.tid.major : ANY;
    o["minor"] = t.tid.kind == K_IBEACON ? t.tid.minor : ANY;
    o["mac"] = mac;
    o["irk_set"] = t.tid.kind == K_IRK;   // (phones) never the key: whether one is set, its last two digits
    if (t.tid.kind == K_IRK) o["irk_hint"] = irkHint(t);
    o["threshold"] = t.threshold;
    o["away"] = t.awayS;
    o["id"] = t.id;
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    Settings s = set_;
    if (!num16(in, "scan_window", 5, 600, &s.windowS, err) || !num16(in, "scan_period", 5, 3600, &s.periodS, err)) return false;
    JsonVariantConst fd = in["full_duty"];
    if (!fd.isNull() && !fd.is<bool>()) { err = "full_duty: true or false"; return false; }
    if (!in["tags"].isNull() && !setObjects(in["tags"], err)) return false;
    set_ = s;
    save();
    if (!fd.isNull()) blescan::setFullDuty(fd.as<bool>());
    if (enabled()) blescan::subscribe(this, set_.windowS, set_.periodS);
    return true;
  }

  // ---- items (the tags) ----------------------------------------------------------------------
  void itemsGet(JsonArray out) override {
    uint32_t now = (uint32_t)millis();
    for (size_t i = 0; i < MAX_TAGS; i++) {
      Tag& t = tags_[i];
      if (!t.used) continue;
      JsonObject o = out.add<JsonObject>();
      o["id"] = t.id;
      o["name"] = t.name;
      o["entity"] = entityId(t);
      o["kind"] = kindName(t.tid.kind);
      if (t.tid.kind == K_MAC) {
        char mac[18];
        bleadv::macStr(t.tid.mac, mac);
        o["mac"] = mac;
      } else if (t.tid.kind == K_IRK) {
        o["irk"] = irkMask(t);   // (phones) "••9b": the web UI's "unchanged (…)"
        o["irk_set"] = true;
      } else {
        char u[37];
        uuidStr(t.tid.uuid, u);
        o["uuid"] = u;
        o["major"] = t.tid.major;
        o["minor"] = t.tid.minor;
      }
      o["threshold"] = t.threshold;
      o["away"] = t.awayS;
      if (tr_) {
        o["here"] = tr_[i].here;
        if (tr_[i].have && tr_[i].lastSeenMs) {
          o["rssi"] = smoothed(tr_[i]);
          o["raw_rssi"] = tr_[i].lastRssi;
          o["age"] = (now - tr_[i].lastSeenMs) / 1000;
        }
      }
    }
  }

  bool itemSave(const char* itemId, JsonObjectConst in, String& savedId, String& err) override {
    bool okN, okI;
    const char* nm = jstr(in, "name", 32, &okN);
    const char* wantId = jstr(in, "id", 20, &okI);
    if (!okN || !*nm || !isCleanText(nm, 32) || strchr(nm, '|')) { err = "name: 1 to 32 characters, no |"; return false; }
    Tag* t;
    if (itemId) {
      int i = byId(itemId);
      if (i < 0) { err = "no such tag"; return false; }
      t = &tags_[i];
    } else {
      t = freeSlot();
      if (!t) { err = "at most 16 tags"; return false; }
    }
    Tag n;
    if (!parseTag(in, itemId ? t : nullptr, &n, err)) return false;
    for (auto& o : tags_)
      if (o.used && &o != t && sameId(o.tid, n.tid)) { err = String("the same tag is already ") + o.name; return false; }
    if (!itemId) {
      char id[21];
      if (*wantId) {
        if (!okI || !isSlug(wantId, 20)) { err = "id: a-z, 0-9, _ and -, up to 20"; return false; }
        if (byId(wantId) >= 0) { err = "id already used"; return false; }
        copyStr(id, sizeof id, wantId);
      } else {
        makeId(nm, id, sizeof id);
      }
      copyStr(n.id, sizeof n.id, id);
    }
    bool idChanged = !itemId || !sameId(n.tid, t->tid);
    n.used = true;
    copyStr(n.name, sizeof n.name, nm);
    *t = n;
    if (tr_ && idChanged) memset(&tr_[t - tags_], 0, sizeof(Tracker));
    secureZero(&n, sizeof n);
    phoneKeys();
    save();
    savedId = t->id;
    LOGI(MOD_ID, "tag %s %s", t->id, itemId ? "updated" : "added");
    events::emitEntity(entityId(*t).c_str(), itemId ? "state" : "added");
    return true;
  }

  bool itemDelete(const char* itemId, String& err) override {
    int i = byId(itemId);
    if (i < 0) { err = "no such tag"; return false; }
    String eid = entityId(tags_[i]);
    secureZero(&tags_[i], sizeof tags_[i]);
    if (tr_) memset(&tr_[i], 0, sizeof(Tracker));
    phoneKeys();
    save();
    events::emitEntity(eid.c_str(), "removed");
    return true;
  }

  bool discoverStart(String& err) override {
    if (!seen_) { err = "the module is off"; return false; }
    memset(seen_, 0, sizeof(Seen) * MAX_LEARN);
    forgetAt_ = 0;
    learnUntil_ = (uint32_t)millis() + LEARN_S * 1000u;
    if (!learnUntil_) learnUntil_ = 1;
    blescan::learn(LEARN_S, true);   // (1.1.1) active: the scan responses carry most names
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
    blescan::DutyNow du = blescan::dutyNow();   // (1.3.0) the radio's share
    sc["duty_pct"] = du.pct;
    sc["duty_why"] = du.why;
    sc["full_duty"] = blescan::fullDuty();
    JsonArray r = out["results"].to<JsonArray>();
    if (!seen_) return;
    // strongest first
    bool done[MAX_LEARN] = {};
    for (;;) {
      int best = -1;
      for (size_t i = 0; i < MAX_LEARN; i++)
        if (seen_[i].used && !done[i] && (best < 0 || seen_[i].rssi > seen_[best].rssi)) best = (int)i;
      if (best < 0) break;
      done[best] = true;
      const Seen& s = seen_[best];
      JsonObject o = r.add<JsonObject>();
      o["kind"] = s.beacon ? "ibeacon" : "mac";
      o["rssi"] = s.rssi;
      o["packets"] = s.packets;
      o["age"] = (now - s.lastMs) / 1000;
      char mac[18];
      bleadv::macStr(s.mac, mac);
      o["mac"] = mac;
      bleid::toJson(o, s.id);    // (1.1.1) title, what, maker, category, addr, rotating, ble_name, ...
      if (s.beacon) {
        char u[37];
        uuidStr(s.ib.uuid, u);
        o["uuid"] = u;
        o["major"] = s.ib.major;
        o["minor"] = s.ib.minor;
        o["label"] = s.id.name[0] ? s.id.name : "iBeacon";
        char det[64];
        snprintf(det, sizeof det, "%.8s\xE2\x80\xA6 major %u minor %u", u, s.ib.major, s.ib.minor);
        o["detail"] = det;
      } else {
        char t[48];
        bleid::title(s.id, t, sizeof t);
        o["label"] = t[0] ? t : mac;
        o["detail"] = s.id.addr == bleid::ADDR_PUBLIC ? "public address" : s.id.addr == bleid::ADDR_STATIC ? "static random address"
                    : s.id.addr == bleid::ADDR_RPA ? "rotating private address" : "non-resolvable random address";
      }
      int k = knownSeen(s);
      o["known"] = k >= 0;
      if (k >= 0) o["known_as"] = tags_[k].name;
      if (k >= 0 && tags_[k].tid.kind == K_IRK) o["phone"] = true;   // (phones) recognised by its key
    }
  }

  // ---- CLI -----------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("blepresence list                           the tags: here or away, signal, last seen");
    p.println("blepresence learn                          listen 20 s (active scan): beacons and devices");
    p.println("blepresence found                          what the last learn scan heard");
    p.println("blepresence add <name> ibeacon <UUID> [major|*] [minor|*]");
    p.println("blepresence add <name> mac <MAC>           add a tag (threshold -85 dBm, away after 120 s)");
    p.println("blepresence set <id> <threshold dBm> <away s>");
    p.println("blepresence del <id>                       delete a tag");
    p.println("blepresence phones                         phones paired with the Bluetooth remote (their keys for presence)");
    p.println("blepresence phone <host> [name]            add a paired phone as a tag (by its identity key)");
    p.println("blepresence addphone <name> <IRK>          add a phone by its identity key (32 hex digits or base64)");
  }

  const cli::SecretRule* cliSecrets(size_t* n) override {
    static const cli::SecretRule kRules[] = {{"blepresence", "addphone", 3}};   // (phones) the IRK is not echoed
    *n = 1;
    return kRules;
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argv[1];
    uint32_t now = (uint32_t)millis();
    if (strcmp(sub, "phones") == 0) {
      blehid::Status rs = blehid::status();
      blehid::HostInfo hs[4];
      size_t n = blehid::hosts(hs, 4);
      if (!rs.compiled) { p.println("this firmware has no Bluetooth remote: addphone <name> <IRK> instead"); return true; }
      p.printf("Bluetooth remote %s%s\n", rs.enabled ? "on" : "off (switch it on to pair a phone)",
               rs.pairLeftS ? " - pairing now" : "");
      if (!n) p.println("no phone paired yet: pair it as \"blehid pair\", then: blepresence phone <host>");
      for (size_t i = 0; i < n; i++) {
        int t = tagOfHost(hs[i].id);
        p.printf("  %-8s %-24s %s%s\n", hs[i].id, hs[i].name, hs[i].hasIrk ? "has its key" : "no key (not a phone?)",
                 t >= 0 ? (String("  - tag ") + tags_[t].id).c_str() : "");
      }
      return true;
    }
    if (strcmp(sub, "phone") == 0 && argc >= 3) {
      JsonDocument d(jsonAlloc());
      d["kind"] = "irk";
      d["from_host"] = argv[2];
      String nm = argc > 3 ? String(argv[3]) : String();
      for (int i = 4; i < argc; i++) nm += String(" ") + argv[i];
      if (!nm.length()) nm = hostName(argv[2]);
      d["name"] = nm;
      String saved, err;
      if (itemSave(nullptr, d.as<JsonObjectConst>(), saved, err)) p.printf("added: blepresence.%s\n", saved.c_str());
      else p.println(err);
      return true;
    }
    if (strcmp(sub, "addphone") == 0 && argc == 4) {
      JsonDocument d(jsonAlloc());
      d["kind"] = "irk";
      d["name"] = argv[2];
      d["irk"] = argv[3];
      String saved, err;
      bool ok = itemSave(nullptr, d.as<JsonObjectConst>(), saved, err);
      secureZero(argv[3], strlen(argv[3]));
      if (ok) p.printf("added: blepresence.%s\n", saved.c_str());
      else p.println(err);
      return true;
    }
    if (strcmp(sub, "list") == 0) {
      if (pk_ && pk_->phones) p.printf("%u phone(s) by their key; %lu AES block(s) since start\n", pk_->phones, (unsigned long)pk_->aesOps);
      if (!count()) p.println("no tags yet: blepresence learn");
      for (size_t i = 0; i < MAX_TAGS; i++) {
        Tag& t = tags_[i];
        if (!t.used) continue;
        char ident[64];
        identStr(t.tid, ident, sizeof ident);
        const Tracker& k = tr_[i];
        p.printf("  %-14s %-20s %-5s ", t.id, t.name, k.here ? "HERE" : "away");
        if (k.have && k.lastSeenMs) p.printf("%4d dBm (from %d) %4lus ago  ", smoothed(k), t.threshold, (unsigned long)((now - k.lastSeenMs) / 1000));
        else p.printf("not seen          ");
        p.println(ident);
      }
      return true;
    }
    if (strcmp(sub, "learn") == 0) {
      String err;
      discoverStart(err);
      p.printf("listening %u s; then: blepresence found\n", LEARN_S);
      return true;
    }
    if (strcmp(sub, "found") == 0) {
      size_t n = 0;
      for (size_t i = 0; i < MAX_LEARN; i++) {
        const Seen& s = seen_[i];
        if (!s.used) continue;
        n++;
        char mac[18];
        bleadv::macStr(s.mac, mac);
        if (s.beacon) {
          char u[37];
          uuidStr(s.ib.uuid, u);
          p.printf("  %4d dBm  ibeacon %s %u %u  %s\n", s.rssi, u, s.ib.major, s.ib.minor, s.id.name);
        } else {
          char t[48];
          bleid::title(s.id, t, sizeof t);
          const char* m = bleid::maker(s.id);
          const bool sayMaker = m && !strstr(t, m);
          char zk[96];
          bool z = known::text(s.mac, zk, sizeof zk);   // (PROTOCOL.md 11.11)
          p.printf("  %4d dBm  mac %s %-7s %s%s%s%s%s%s\n", s.rssi, mac, bleid::addrKindName(s.id.addr), t[0] ? t : "?",
                   sayMaker ? " (" : "", sayMaker ? m : "", sayMaker ? ")" : "", z ? "  - " : "", z ? zk : "");
        }
      }
      if (!n) p.println(learning(now) ? "nothing yet; still listening" : "nothing heard (blepresence learn first)");
      return true;
    }
    if (strcmp(sub, "add") == 0 && argc >= 5) {
      JsonDocument d(jsonAlloc());
      d["name"] = argv[2];
      d["kind"] = argv[3];
      if (strcmp(argv[3], "mac") == 0) {
        d["mac"] = argv[4];
      } else {
        d["uuid"] = argv[4];
        d["major"] = argc > 5 && strcmp(argv[5], "*") != 0 ? atol(argv[5]) : -1L;
        d["minor"] = argc > 6 && strcmp(argv[6], "*") != 0 ? atol(argv[6]) : -1L;
      }
      String saved, err;
      if (itemSave(nullptr, d.as<JsonObjectConst>(), saved, err)) p.printf("added: blepresence.%s\n", saved.c_str());
      else p.println(err);
      return true;
    }
    if (strcmp(sub, "set") == 0 && argc == 5) {
      int i = byId(argv[2]);
      if (i < 0) { p.println("no such tag"); return true; }
      JsonDocument d(jsonAlloc());
      d["name"] = tags_[i].name;
      d["threshold"] = atoi(argv[3]);
      d["away"] = atoi(argv[4]);
      String saved, err;
      if (itemSave(argv[2], d.as<JsonObjectConst>(), saved, err)) p.println("saved");
      else p.println(err);
      return true;
    }
    if (strcmp(sub, "del") == 0 && argc == 3) {
      String err;
      if (itemDelete(argv[2], err)) p.println("deleted");
      else p.println(err);
      return true;
    }
    return false;
  }

  // ---- (phones) the web UI's "Add a phone" (PROTOCOL.md 11.13) -------------------------------------------
  //  GET  x/phones      {remote:{available,on,ready,pairing,name}, phones:[{host,name,has_key,connected,tag,tag_name}]}
  //  POST x/phone_pair  {seconds?}: the remote's pairing window (the phone pairs from its Bluetooth settings)
  //  POST x/phone_add   {host, name?, forget?}: a tag by the paired phone's key; forget: the remote forgets the
  //                     host afterwards (the phone stops connecting as a keyboard; the key stays with the tag)
  int webCall(const char* name, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (strcmp(name, "phones") == 0) {
      phonesJson(out);
      return 200;
    }
    if (!post) { err = "POST"; return 405; }
    if (strcmp(name, "phone_pair") == 0) {
      if (!blehid::startPairing(in["seconds"] | 0, err)) return 409;
      phonesJson(out);
      return 200;
    }
    if (strcmp(name, "phone_add") == 0) {
      const char* host = in["host"] | "";
      if (!*host) { err = "host: which paired phone"; return 400; }
      if (tagOfHost(host) >= 0) { err = String("that phone is already the tag ") + tags_[tagOfHost(host)].name; return 409; }
      JsonDocument d(jsonAlloc());
      d["kind"] = "irk";
      d["from_host"] = host;
      const char* nm = in["name"] | "";
      d["name"] = *nm ? String(nm) : hostName(host);
      if (!in["threshold"].isNull()) d["threshold"] = in["threshold"];
      if (!in["away"].isNull()) d["away"] = in["away"];
      String saved;
      if (!itemSave(nullptr, d.as<JsonObjectConst>(), saved, err)) return 400;
      out["id"] = saved;
      out["entity"] = String(MOD_ID) + "." + saved;
      if (in["forget"] | false) {
        String why;
        out["forgot"] = blehid::forgetHost(host, why);
        if (why.length()) out["forget_error"] = why;
      }
      phonesJson(out);
      return 200;
    }
    err = "unknown call";
    return 404;
  }

 private:
  // the tag made from a paired phone (its key fingerprint is the same), or -1
  int tagOfHost(const char* host) const {
    uint8_t k[16];
    if (!blehid::hostIrk(host, k)) return -1;
    int found = -1;
    for (size_t i = 0; i < MAX_TAGS && found < 0; i++)
      if (tags_[i].used && tags_[i].tid.kind == K_IRK && memcmp(tags_[i].tid.irk, k, 16) == 0) found = (int)i;
    secureZero(k, sizeof k);
    return found;
  }
  static String hostName(const char* host) {
    blehid::HostInfo hs[4];
    size_t n = blehid::hosts(hs, 4);
    for (size_t i = 0; i < n; i++)
      if (strcmp(hs[i].id, host) == 0 && hs[i].name[0]) return String(hs[i].name).substring(0, 32);
    return String("Phone");
  }
  void phonesJson(JsonObject out) {
    blehid::Status rs = blehid::status();
    JsonObject r = out["remote"].to<JsonObject>();
    r["available"] = rs.compiled;
    r["on"] = rs.enabled;
    r["ready"] = rs.ready;
    r["pairing"] = rs.pairLeftS;
    r["name"] = rs.advName;
    JsonArray a = out["phones"].to<JsonArray>();
    blehid::HostInfo hs[4];
    size_t n = blehid::hosts(hs, 4);
    for (size_t i = 0; i < n; i++) {
      JsonObject o = a.add<JsonObject>();
      o["host"] = hs[i].id;
      o["name"] = hs[i].name;
      o["has_key"] = hs[i].hasIrk;
      o["connected"] = hs[i].connected;
      int t = hs[i].hasIrk ? tagOfHost(hs[i].id) : -1;
      if (t >= 0) {
        o["tag"] = tags_[t].id;
        o["tag_name"] = tags_[t].name;
      }
    }
    out["phone_tags"] = pk_ ? pk_->phones : phoneCount();
  }
  size_t phoneCount() const {
    size_t n = 0;
    for (auto& t : tags_) n += t.used && t.tid.kind == K_IRK ? 1 : 0;
    return n;
  }
  // The phone tags' expanded keys, after every change of the tags (the memo's answers start afresh).
  void phoneKeys() {
    if (!pk_) return;
    uint8_t n = 0;
    for (size_t i = 0; i < MAX_TAGS; i++) {
      if (tags_[i].used && tags_[i].tid.kind == K_IRK) {
        aes::expand(tags_[i].tid.irk, &pk_->key[i]);
        pk_->ptr[i] = &pk_->key[i];
        n++;
      } else {
        secureZero(&pk_->key[i], sizeof pk_->key[i]);
        pk_->ptr[i] = nullptr;
      }
    }
    pk_->phones = n;
    memoClear(pk_->memo);
  }
  static const char* kindName(uint8_t k) { return k == K_MAC ? "mac" : k == K_IRK ? "irk" : "ibeacon"; }
  static const char* irkHint(const Tag& t) {
    static char h[3];
    snprintf(h, sizeof h, "%02x", t.tid.irk[15]);
    return h;
  }
  static const char* irkMask(const Tag& t) {
    static char m[12];
    snprintf(m, sizeof m, "\xE2\x80\xA2\xE2\x80\xA2%02x", t.tid.irk[15]);
    return m;
  }

  // (1.1.1) Every device is listed, also one whose address rotates (a phone: it can't be followed as
  // a tag, the page says so), so the user sees what is around. When the list is full, a rotating
  // one makes room before a stable one, then the weakest.
  static bool rotating(const Seen& x) { return !x.beacon && x.id.addr == bleid::ADDR_RPA && x.phone < 0; }   // a known phone stays
  void remember(const bleadv::Advert& a, const Ibeacon* ib, uint32_t now, int phone) {
    const bool newRotating = !ib && bleid::addrKind(a.addrType, a.mac) == bleid::ADDR_RPA;
    Seen* slot = nullptr;
    Seen* free = nullptr;
    Seen* victim = nullptr;   // rotating before stable, then the weakest
    for (size_t i = 0; i < MAX_LEARN && !slot; i++) {
      Seen& s = seen_[i];
      if (!s.used) { if (!free) free = &s; continue; }
      bool same = ib ? (s.beacon && memcmp(s.ib.uuid, ib->uuid, 16) == 0 && s.ib.major == ib->major && s.ib.minor == ib->minor)
                     : (!s.beacon && memcmp(s.mac, a.mac, 6) == 0);
      if (same) slot = &s;
      else if (!victim || (rotating(s) != rotating(*victim) ? rotating(s) : s.rssi < victim->rssi)) victim = &s;
    }
    if (!slot) slot = free;
    if (!slot) {
      if (!victim) return;
      // a stable one pushes out a rotating one; otherwise only a stronger one of the same sort
      const bool takes = rotating(*victim) != newRotating ? !newRotating : victim->rssi < a.rssi;
      if (!takes) return;
      slot = victim;
      slot->used = false;
    }
    if (!slot->used) {
      memset(slot, 0, sizeof *slot);
      slot->used = true;
      slot->beacon = ib != nullptr;
      if (ib) slot->ib = *ib;
      slot->rssi = a.rssi;
      bleid::reset(&slot->id);
    }
    memcpy(slot->mac, a.mac, 6);
    slot->addrType = a.addrType;
    slot->phone = (int8_t)(ib ? -1 : phone);
    slot->rssi = (int8_t)((slot->rssi * 3 + a.rssi) / 4);   // a little smoothing for the list too
    if (slot->packets < 0xFFFF) slot->packets++;
    bleid::identify(a, &slot->id);
    slot->lastMs = now;
  }

  int knownSeen(const Seen& s) const {
    if (!s.beacon && s.phone >= 0 && (size_t)s.phone < MAX_TAGS && tags_[s.phone].used && tags_[s.phone].tid.kind == K_IRK)
      return s.phone;   // (phones) a rotating address that resolved with a phone's key
    for (size_t i = 0; i < MAX_TAGS; i++) {
      const Tag& t = tags_[i];
      if (!t.used) continue;
      if (s.beacon && t.tid.kind == K_IBEACON && memcmp(t.tid.uuid, s.ib.uuid, 16) == 0 &&
          (t.tid.major == ANY || t.tid.major == s.ib.major) && (t.tid.minor == ANY || t.tid.minor == s.ib.minor))
        return (int)i;
      if (!s.beacon && t.tid.kind == K_MAC && memcmp(t.tid.mac, s.mac, 6) == 0) return (int)i;
    }
    return -1;
  }

  void fillState(size_t i, JsonObject st) {
    const Tracker* k = tr_ ? &tr_[i] : nullptr;
    st["available"] = k != nullptr;
    st["value"] = k && k->here;
    st["busy"] = false;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (k && k->have && k->lastSeenMs) a["rssi"] = smoothed(*k);
    else a["rssi"] = nullptr;
    if (k && k->seenUnix && clockSet()) a["last_seen"] = k->seenUnix;
    else a["last_seen"] = nullptr;
    st["last"] = nullptr;
  }

  static bool sameId(const TagId& a, const TagId& b) {
    if (a.kind != b.kind) return false;
    if (a.kind == K_MAC) return memcmp(a.mac, b.mac, 6) == 0;
    if (a.kind == K_IRK) return memcmp(a.irk, b.irk, 16) == 0;
    return memcmp(a.uuid, b.uuid, 16) == 0 && a.major == b.major && a.minor == b.minor;
  }

  static bool optId(JsonVariantConst v, int32_t* out) {
    if (v.isNull()) return true;
    if (v.is<const char*>()) {
      const char* s = v.as<const char*>();
      if (!*s || strcmp(s, "*") == 0) { *out = ANY; return true; }
      uint32_t x;
      if (!parseU32(s, &x) || x > 65535) return false;
      *out = (int32_t)x;
      return true;
    }
    if (!v.is<long>()) return false;
    long x = v.as<long>();
    if (x < -1 || x > 65535) return false;
    *out = (int32_t)x;
    return true;
  }

  static void identStr(const TagId& t, char* out, size_t cap) {
    if (t.kind == K_MAC) {
      char mac[18];
      bleadv::macStr(t.mac, mac);
      snprintf(out, cap, "mac:%s", mac);
      return;
    }
    if (t.kind == K_IRK) {   // (phones) never the key
      snprintf(out, cap, "phone (key \xE2\x80\xA2\xE2\x80\xA2%02x)", t.irk[15]);
      return;
    }
    char u[37], ma[8], mi[8];
    uuidStr(t.uuid, u);
    if (t.major == ANY) snprintf(ma, sizeof ma, "*"); else snprintf(ma, sizeof ma, "%ld", (long)t.major);
    if (t.minor == ANY) snprintf(mi, sizeof mi, "*"); else snprintf(mi, sizeof mi, "%ld", (long)t.minor);
    snprintf(out, cap, "ibeacon:%s:%s:%s", u, ma, mi);
  }

  // A tag's identity, threshold and away time from a form or a remote-configuration item; `base` is
  // the tag it edits (its values stay where `in` leaves them out), or nullptr for a new one.
  static bool parseTag(JsonObjectConst in, const Tag* base, Tag* out, String& err) {
    Tag n = base ? *base : Tag{};
    if (!base) { n.threshold = DEF_THRESHOLD; n.awayS = DEF_AWAY_S; n.tid.major = n.tid.minor = ANY; }
    const char* kind = in["kind"] | (base ? kindName(base->tid.kind) : "ibeacon");
    if (strcmp(kind, "irk") == 0) {
      // (phones) the key typed (hex or base64), or a paired phone's (from_host); empty on an edit: unchanged
      uint8_t k[16];
      const char* ks = in["irk"] | "";
      const char* host = in["from_host"] | "";
      bool have = false;
      if (*host) {
        if (!blehid::hostIrk(host, k)) { err = "from_host: no paired phone with that id, or its pairing gave no identity key"; return false; }
        have = true;
      } else if (*ks && strcmp(ks, "-") != 0) {
        if (!parseIrk(ks, k)) { err = "irk: 32 hex digits, or the base64 of 16 bytes"; return false; }
        have = true;
      } else if (base && base->tid.kind == K_IRK) {
        memcpy(k, base->tid.irk, 16);
        have = true;
      }
      if (!have) { err = "irk: the phone's identity key (or pair the phone: Add a phone)"; return false; }
      memset(&n.tid, 0, sizeof n.tid);
      n.tid.kind = K_IRK;
      memcpy(n.tid.irk, k, 16);
      secureZero(k, sizeof k);
    } else if (strcmp(kind, "mac") == 0) {
      uint8_t mac[6];
      const char* ms = in["mac"] | "";
      if (!*ms && base && base->tid.kind == K_MAC) memcpy(mac, base->tid.mac, 6);
      else if (!bleadv::parseMac(ms, mac)) { err = "mac: a MAC address like C3:11:22:33:44:55"; return false; }
      memset(&n.tid, 0, sizeof n.tid);
      n.tid.kind = K_MAC;
      memcpy(n.tid.mac, mac, 6);
    } else if (strcmp(kind, "ibeacon") == 0) {
      uint8_t u[16];
      const char* us = in["uuid"] | "";
      if (!*us && base && base->tid.kind == K_IBEACON) memcpy(u, base->tid.uuid, 16);
      else if (!parseUuid(us, u)) { err = "uuid: the iBeacon UUID, 32 hex digits"; return false; }
      int32_t ma = n.tid.kind == K_IBEACON ? n.tid.major : ANY, mi = n.tid.kind == K_IBEACON ? n.tid.minor : ANY;
      if (!optId(in["major"], &ma) || !optId(in["minor"], &mi)) { err = "major, minor: 0 to 65535, or -1 for any"; return false; }
      memset(&n.tid, 0, sizeof n.tid);
      n.tid.kind = K_IBEACON;
      memcpy(n.tid.uuid, u, 16);
      n.tid.major = ma;
      n.tid.minor = mi;
    } else {
      err = "kind: ibeacon, mac or irk";
      return false;
    }
    JsonVariantConst tv = in["threshold"], av = in["away"];
    if (!tv.isNull()) {
      if (!tv.is<int>() || tv.as<int>() < -110 || tv.as<int>() > -30) { err = "threshold: -110 to -30 dBm"; return false; }
      n.threshold = (int8_t)tv.as<int>();
    }
    if (!av.isNull()) {
      if (!av.is<int>() || av.as<int>() < 10 || av.as<int>() > 3600) { err = "away: 10 to 3600 s"; return false; }
      n.awayS = (uint16_t)av.as<int>();
    }
    *out = n;
    return true;
  }

  // (PROTOCOL.md 11.5.3) The whole list, in its new order: an item with a known id is that tag (its
  // entity and tracker stay), one without is new; a tag left out is deleted.
  bool setObjects(JsonVariantConst v, String& err) {
    if (!v.is<JsonArrayConst>()) { err = "tags: a list of tags"; return false; }
    JsonArrayConst a = v.as<JsonArrayConst>();
    if (a.size() > MAX_TAGS) { err = "tags: at most 16 tags"; return false; }
    Tag next[MAX_TAGS];
    int from[MAX_TAGS];
    memset(next, 0, sizeof next);
    size_t n = 0;
    for (JsonVariantConst it : a) {
      String item = String("tags: item ") + (n + 1) + ": ";
      if (!it.is<JsonObjectConst>()) { err = item + "not an object"; return false; }
      JsonObjectConst o = it.as<JsonObjectConst>();
      const char* id = o["id"] | "";
      from[n] = *id ? byId(id) : -1;
      const char* nm = o["name"] | "";
      if (!*nm || !isCleanText(nm, 32)) { err = item + "a name of 1 to 32 characters"; return false; }
      // a remote item carries every field: an empty uuid/mac of the other kind is not an error
      JsonDocument d(jsonAlloc());
      for (JsonPairConst kv : o) {
        const char* k = kv.key().c_str();
        if ((strcmp(k, "uuid") == 0 || strcmp(k, "mac") == 0) && !*(kv.value() | "")) continue;
        d[k] = kv.value();
      }
      String why;
      if (!parseTag(d.as<JsonObjectConst>(), from[n] >= 0 ? &tags_[from[n]] : nullptr, &next[n], why)) { err = item + why; return false; }
      for (size_t k = 0; k < n; k++) {
        if (sameId(next[k].tid, next[n].tid)) { err = item + "the same tag as item " + (k + 1); return false; }
        if (from[n] >= 0 && from[k] == from[n]) { err = item + "the same id as item " + (k + 1); return false; }
      }
      next[n].used = true;
      copyStr(next[n].name, sizeof next[n].name, nm);
      n++;
    }
    Tracker* moved = tr_ ? (Tracker*)bigAlloc(sizeof(Tracker) * MAX_TAGS) : nullptr;
    if (tr_ && !moved) { err = "tags: no memory"; return false; }
    for (size_t i = 0; i < MAX_TAGS; i++) {
      if (!tags_[i].used) continue;
      bool kept = false;
      for (size_t k = 0; k < n; k++) kept = kept || from[k] == (int)i;
      if (!kept) events::emitEntity(entityId(tags_[i]).c_str(), "removed");
    }
    Tag old[MAX_TAGS];
    memcpy(old, tags_, sizeof old);
    memset(tags_, 0, sizeof tags_);
    for (size_t k = 0; k < n; k++) {
      tags_[k] = next[k];
      if (from[k] < 0) {
        char id[21];
        makeId(tags_[k].name, id, sizeof id);
        copyStr(tags_[k].id, sizeof tags_[k].id, id);
        events::emitEntity(entityId(tags_[k]).c_str(), "added");
        continue;
      }
      copyStr(tags_[k].id, sizeof tags_[k].id, old[from[k]].id);
      if (moved && sameId(old[from[k]].tid, tags_[k].tid)) moved[k] = tr_[from[k]];
      if (strcmp(old[from[k]].name, tags_[k].name) != 0) events::emitEntity(entityId(tags_[k]).c_str(), "added");   // describe again
      else events::emitEntity(entityId(tags_[k]).c_str(), "state");
    }
    if (moved) {
      memcpy(tr_, moved, sizeof(Tracker) * MAX_TAGS);
      bigFree(moved);
    }
    secureZero(old, sizeof old);    // (phones) copies of the keys
    secureZero(next, sizeof next);
    phoneKeys();
    return true;
  }

  static String entityId(const Tag& t) { return String(MOD_ID) + "." + t.id; }
  int byId(const char* id) const {
    for (size_t i = 0; i < MAX_TAGS; i++)
      if (tags_[i].used && strcmp(tags_[i].id, id) == 0) return (int)i;
    return -1;
  }
  int byEntity(const char* eid) const {
    size_t n = strlen(MOD_ID);
    if (strncmp(eid, MOD_ID, n) != 0 || eid[n] != '.') return -1;
    return byId(eid + n + 1);
  }
  Tag* freeSlot() {
    for (auto& t : tags_)
      if (!t.used) return &t;
    return nullptr;
  }
  size_t count() const {
    size_t n = 0;
    for (auto& t : tags_) n += t.used ? 1 : 0;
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
    if (!n) copyStr(base, sizeof base, "tag");
    copyStr(out, cap, base);
    for (int i = 2; byId(out) >= 0 && i < 100; i++) snprintf(out, cap, "%.16s_%d", base, i);   // 16 + "_99": fits the 20 of an id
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
    if (tr_) bigFree(tr_);
    if (seen_) bigFree(seen_);
    if (pk_) {
      secureZero(pk_, sizeof(PhoneKeys));
      bigFree(pk_);
    }
    tr_ = nullptr;
    seen_ = nullptr;
    pk_ = nullptr;
  }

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
    for (size_t i = 0; i < MAX_TAGS; i++) {
      char k[5];
      snprintf(k, sizeof k, "t%u", (unsigned)i);
      if (p.getBytesLength(k) != sizeof(Persist)) continue;
      Persist r;
      p.getBytes(k, &r, sizeof r);
      r.id[sizeof r.id - 1] = r.name[sizeof r.name - 1] = 0;
      if (r.ver != 1 || !isSlug(r.id, 20) || (r.tid.kind != K_MAC && r.tid.kind != K_IBEACON && r.tid.kind != K_IRK)) continue;
      Tag& t = tags_[n++];
      t.used = true;
      t.tid = r.tid;
      t.threshold = r.threshold;
      t.awayS = r.awayS < 10 ? DEF_AWAY_S : r.awayS;
      copyStr(t.id, sizeof t.id, r.id);
      copyStr(t.name, sizeof t.name, r.name);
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
    for (auto& t : tags_) {
      if (!t.used) continue;
      Persist r;
      memset(&r, 0, sizeof r);
      r.ver = 1;
      r.tid = t.tid;
      r.threshold = t.threshold;
      r.awayS = t.awayS;
      copyStr(r.id, sizeof r.id, t.id);
      copyStr(r.name, sizeof r.name, t.name);
      char k[5];
      snprintf(k, sizeof k, "t%u", (unsigned)n++);
      p.putBytes(k, &r, sizeof r);
      secureZero(&r, sizeof r);
    }
    for (size_t i = n; i < MAX_TAGS; i++) {
      char k[5];
      snprintf(k, sizeof k, "t%u", (unsigned)i);
      if (p.isKey(k)) p.remove(k);
    }
    p.end();
  }

  Tag tags_[MAX_TAGS];
  Settings set_;
  Tracker* tr_ = nullptr;
  Seen* seen_ = nullptr;
  PhoneKeys* pk_ = nullptr;   // (phones) with the trackers, while the module is on
  uint32_t learnUntil_ = 0;
  uint32_t forgetAt_ = 0;     // (privacy) millis() when the Find nearby list is wiped; 0 = nothing to wipe
  uint32_t lastTick_ = 0;
};

}  // namespace

Module* blepresenceModule() {
  return bigStatic<BlePresence>();   // (1.3.0, RAM) in PSRAM, not in internal .bss
}

}  // namespace gw

#endif  // GW_WITH_BLESCAN
