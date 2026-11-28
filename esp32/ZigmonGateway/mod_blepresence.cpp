// ZIGMon ESP32 Gateway - the `blepresence` module (PROTOCOL.md 11.3): BLE presence.
//
// Each tag is a `binary_sensor` "blepresence.<id>" (value true = here) with the attrs `rssi`
// (smoothed, dBm) and `last_seen` (Unix s). A tag is an iBeacon (UUID, and major/minor or any), or a
// device by its static MAC address: a key-finder tag, a band, a beacon. A phone's own address is
// random and changes every few minutes, so a phone is followed by an iBeacon app on it.
//
// Here: the tag's smoothed RSSI reaches its threshold (default -85 dBm); once here, it stays in
// range down to 4 dB below it. Away: nothing in range for "away after" (default 120 s). See
// blepresence_logic.h. Shares the passive scan with `blesense` (core_blescan.h).
//
// Memory: the tag list is a small static table (configurable while off); the trackers and the
// learn list are allocated (PSRAM when there is some) only while the module is on.
#include "mod_blepresence.h"

#include <Preferences.h>

#include "ble_adv.h"
#include "blepresence_logic.h"
#include "core_blescan.h"
#include "core_events.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_util.h"

namespace gw {
namespace {

using namespace blepresence;

const char* const MOD_ID = "blepresence";
const size_t MAX_TAGS = 16;
const size_t MAX_LEARN = 32;
const uint16_t LEARN_S = 20;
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
  char name[20];
  uint32_t lastMs;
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
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "presence"; }

  void begin() override {
    memset(tags_, 0, sizeof tags_);
    set_ = Settings{CFG_VER, 60, 60};   // all the time: arrivals show within seconds
    load();
  }

  bool start() override {
    tr_ = (Tracker*)bigAlloc(sizeof(Tracker) * MAX_TAGS);
    seen_ = (Seen*)bigAlloc(sizeof(Seen) * MAX_LEARN);
    if (!tr_ || !seen_) {
      freeTables();
      LOGE(MOD_ID, "no memory for the tag tables");
      return false;
    }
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
    if (learnUntil_ && (int32_t)(now - learnUntil_) >= 0) learnUntil_ = 0;
  }

  // ---- the scanner ------------------------------------------------------------------------------
  void onAdvert(const bleadv::Advert& a, uint32_t now) override {
    if (!tr_) return;
    Ibeacon ib;
    bool isBeacon = parseIbeacon(a, &ib);
    for (size_t i = 0; i < MAX_TAGS; i++) {
      Tag& t = tags_[i];
      if (!t.used || !matches(t.tid, a, isBeacon ? &ib : nullptr)) continue;
      if (onPacket(tr_[i], a.rssi, t.threshold, t.awayS * 1000u, now, nowUnix())) {
        LOGI(MOD_ID, "%s: here (%d dBm)", t.name, smoothed(tr_[i]));
        events::emitEntity(entityId(t).c_str(), "state");
      }
    }
    if (learning(now)) remember(a, isBeacon ? &ib : nullptr, now);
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
    JsonObject l = f.add<JsonObject>();
    l["key"] = "tags"; l["label"] = "Tags"; l["type"] = "list"; l["max"] = 96; l["max_items"] = MAX_TAGS;
    l["web"] = false;
    l["help"] = "One tag per line: name|ibeacon:<UUID>[:<major>[:<minor>]]|threshold dBm|away after s, or "
                "name|mac:<MAC>|threshold|away. A major or minor of * (or left out) is any. E.g. "
                "Keys|ibeacon:e2c56db5-dffb-48d2-b060-d0f5a71096e0:1:*|-85|120. The list replaces the tags; a name kept keeps its entity.";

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
    d["hint"] = "Listens for 20 s and lists the beacons and devices with a fixed address, strongest first.";
  }

  void settingsGet(JsonObject v) override {
    v["scan_window"] = set_.windowS;
    v["scan_period"] = set_.periodS;
    JsonArray l = v["tags"].to<JsonArray>();
    for (auto& t : tags_) {
      if (!t.used) continue;
      char ident[64], line[128];
      identStr(t.tid, ident, sizeof ident);
      snprintf(line, sizeof line, "%s|%s|%d|%u", t.name, ident, t.threshold, t.awayS);
      l.add(line);
    }
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    Settings s = set_;
    if (!num16(in, "scan_window", 5, 600, &s.windowS, err) || !num16(in, "scan_period", 5, 3600, &s.periodS, err)) return false;
    if (!in["tags"].isNull() && !setList(in["tags"], err)) return false;
    set_ = s;
    save();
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
      o["kind"] = t.tid.kind == K_MAC ? "mac" : "ibeacon";
      if (t.tid.kind == K_MAC) {
        char mac[18];
        bleadv::macStr(t.tid.mac, mac);
        o["mac"] = mac;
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
    Tag n = itemId ? *t : Tag{};
    if (!itemId) { n.threshold = DEF_THRESHOLD; n.awayS = DEF_AWAY_S; n.tid.major = n.tid.minor = ANY; }
    const char* kind = in["kind"] | (itemId ? (t->tid.kind == K_MAC ? "mac" : "ibeacon") : "ibeacon");
    if (strcmp(kind, "mac") == 0) {
      uint8_t mac[6];
      const char* ms = in["mac"] | "";
      if (!*ms && itemId && t->tid.kind == K_MAC) memcpy(mac, t->tid.mac, 6);
      else if (!bleadv::parseMac(ms, mac)) { err = "mac: a MAC address like C3:11:22:33:44:55"; return false; }
      memset(&n.tid, 0, sizeof n.tid);
      n.tid.kind = K_MAC;
      memcpy(n.tid.mac, mac, 6);
    } else if (strcmp(kind, "ibeacon") == 0) {
      uint8_t u[16];
      const char* us = in["uuid"] | "";
      if (!*us && itemId && t->tid.kind == K_IBEACON) memcpy(u, t->tid.uuid, 16);
      else if (!parseUuid(us, u)) { err = "uuid: the iBeacon UUID, 32 hex digits"; return false; }
      int32_t ma = n.tid.kind == K_IBEACON ? n.tid.major : ANY, mi = n.tid.kind == K_IBEACON ? n.tid.minor : ANY;
      if (!optId(in["major"], &ma) || !optId(in["minor"], &mi)) { err = "major, minor: 0 to 65535, or -1 for any"; return false; }
      memset(&n.tid, 0, sizeof n.tid);
      n.tid.kind = K_IBEACON;
      memcpy(n.tid.uuid, u, 16);
      n.tid.major = ma;
      n.tid.minor = mi;
    } else {
      err = "kind: ibeacon or mac";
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
    memset(&tags_[i], 0, sizeof tags_[i]);
    if (tr_) memset(&tr_[i], 0, sizeof(Tracker));
    save();
    events::emitEntity(eid.c_str(), "removed");
    return true;
  }

  bool discoverStart(String& err) override {
    if (!seen_) { err = "the module is off"; return false; }
    memset(seen_, 0, sizeof(Seen) * MAX_LEARN);
    learnUntil_ = (uint32_t)millis() + LEARN_S * 1000u;
    if (!learnUntil_) learnUntil_ = 1;
    blescan::learn(LEARN_S);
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
      if (s.name[0]) o["ble_name"] = s.name;
      char mac[18];
      bleadv::macStr(s.mac, mac);
      o["mac"] = mac;
      if (s.beacon) {
        char u[37];
        uuidStr(s.ib.uuid, u);
        o["uuid"] = u;
        o["major"] = s.ib.major;
        o["minor"] = s.ib.minor;
        o["label"] = s.name[0] ? s.name : "iBeacon";
        char det[64];
        snprintf(det, sizeof det, "%.8s\xE2\x80\xA6 major %u minor %u", u, s.ib.major, s.ib.minor);
        o["detail"] = det;
      } else {
        o["label"] = s.name[0] ? s.name : mac;
        o["detail"] = s.addrType == 0 ? "public address" : "static random address";
      }
      int k = knownSeen(s);
      o["known"] = k >= 0;
      if (k >= 0) o["known_as"] = tags_[k].name;
    }
  }

  // ---- CLI -----------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("blepresence list                           the tags: here or away, signal, last seen");
    p.println("blepresence learn                          listen 20 s for beacons and fixed-address devices");
    p.println("blepresence found                          what the last learn scan heard");
    p.println("blepresence add <name> ibeacon <UUID> [major|*] [minor|*]");
    p.println("blepresence add <name> mac <MAC>           add a tag (threshold -85 dBm, away after 120 s)");
    p.println("blepresence set <id> <threshold dBm> <away s>");
    p.println("blepresence del <id>                       delete a tag");
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argv[1];
    uint32_t now = (uint32_t)millis();
    if (strcmp(sub, "list") == 0) {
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
          p.printf("  %4d dBm  ibeacon %s %u %u  %s\n", s.rssi, u, s.ib.major, s.ib.minor, s.name);
        } else {
          p.printf("  %4d dBm  mac %s  %s\n", s.rssi, mac, s.name);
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

 private:
  void remember(const bleadv::Advert& a, const Ibeacon* ib, uint32_t now) {
    // only what can be followed: an iBeacon, or a device whose address stays
    if (!ib && !bleadv::isStable(a.addrType, a.mac)) return;
    Seen* slot = nullptr;
    Seen* free = nullptr;
    Seen* weakest = nullptr;
    for (size_t i = 0; i < MAX_LEARN && !slot; i++) {
      Seen& s = seen_[i];
      if (!s.used) { if (!free) free = &s; continue; }
      bool same = ib ? (s.beacon && memcmp(s.ib.uuid, ib->uuid, 16) == 0 && s.ib.major == ib->major && s.ib.minor == ib->minor)
                     : (!s.beacon && memcmp(s.mac, a.mac, 6) == 0);
      if (same) slot = &s;
      else if (!weakest || s.rssi < weakest->rssi) weakest = &s;
    }
    if (!slot) slot = free;
    if (!slot) {
      if (!weakest || weakest->rssi >= a.rssi) return;
      slot = weakest;
      slot->used = false;
    }
    if (!slot->used) {
      memset(slot, 0, sizeof *slot);
      slot->used = true;
      slot->beacon = ib != nullptr;
      if (ib) slot->ib = *ib;
      slot->rssi = a.rssi;
    }
    memcpy(slot->mac, a.mac, 6);
    slot->addrType = a.addrType;
    slot->rssi = (int8_t)((slot->rssi * 3 + a.rssi) / 4);   // a little smoothing for the list too
    if (slot->packets < 0xFFFF) slot->packets++;
    if (!slot->name[0]) bleadv::name(a, slot->name, sizeof slot->name);
    slot->lastMs = now;
  }

  int knownSeen(const Seen& s) const {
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
    char u[37], ma[8], mi[8];
    uuidStr(t.uuid, u);
    if (t.major == ANY) snprintf(ma, sizeof ma, "*"); else snprintf(ma, sizeof ma, "%ld", (long)t.major);
    if (t.minor == ANY) snprintf(mi, sizeof mi, "*"); else snprintf(mi, sizeof mi, "%ld", (long)t.minor);
    snprintf(out, cap, "ibeacon:%s:%s:%s", u, ma, mi);
  }

  // "ibeacon:<uuid>[:major[:minor]]" or "mac:<MAC>"
  static bool parseIdent(char* s, TagId* t) {
    memset(t, 0, sizeof *t);
    if (strncmp(s, "mac:", 4) == 0) {
      t->kind = K_MAC;
      return bleadv::parseMac(s + 4, t->mac);
    }
    if (strncmp(s, "ibeacon:", 8) != 0) return false;
    t->kind = K_IBEACON;
    t->major = t->minor = ANY;
    char* u = s + 8;
    char* c1 = strchr(u, ':');
    char* c2 = nullptr;
    if (c1) { *c1 = 0; c2 = strchr(c1 + 1, ':'); if (c2) *c2 = 0; }
    if (!parseUuid(u, t->uuid)) return false;
    if (c1) {
      uint32_t x;
      const char* m = c1 + 1;
      if (strcmp(m, "*") != 0 && *m) { if (!parseU32(m, &x) || x > 65535) return false; t->major = (int32_t)x; }
    }
    if (c2) {
      uint32_t x;
      const char* m = c2 + 1;
      if (strcmp(m, "*") != 0 && *m) { if (!parseU32(m, &x) || x > 65535) return false; t->minor = (int32_t)x; }
    }
    return true;
  }

  bool setList(JsonVariantConst v, String& err) {
    if (!v.is<JsonArrayConst>()) { err = "tags: a list"; return false; }
    JsonArrayConst a = v.as<JsonArrayConst>();
    if (a.size() > MAX_TAGS) { err = "tags: at most 16"; return false; }
    Tag next[MAX_TAGS];
    memset(next, 0, sizeof next);
    size_t n = 0;
    for (JsonVariantConst it : a) {
      const char* s = it.as<const char*>();
      char line[128];
      String bad = String("tags: \"") + (s ? s : "") + "\": ";
      if (!s || !copyStr(line, sizeof line, s)) { err = "tags: each one name|ident|threshold|away, up to 96 characters"; return false; }
      char* f[4] = {line, nullptr, nullptr, nullptr};
      int nf = 1;
      for (char* q = line; *q && nf < 4; q++)
        if (*q == '|') { *q = 0; f[nf++] = q + 1; }
      if (nf < 2) { err = bad + "name|ident|threshold|away"; return false; }
      Tag& t = next[n];
      if (!*f[0] || !isCleanText(f[0], 32)) { err = bad + "a name of 1 to 32 characters"; return false; }
      if (!parseIdent(f[1], &t.tid)) { err = bad + "ibeacon:<UUID>[:major[:minor]] or mac:<MAC>"; return false; }
      long thr = nf > 2 && *f[2] ? strtol(f[2], nullptr, 10) : DEF_THRESHOLD;
      long aw = nf > 3 && *f[3] ? strtol(f[3], nullptr, 10) : DEF_AWAY_S;
      if (thr < -110 || thr > -30) { err = bad + "threshold -110 to -30"; return false; }
      if (aw < 10 || aw > 3600) { err = bad + "away 10 to 3600 s"; return false; }
      for (size_t k = 0; k < n; k++)
        if (sameId(next[k].tid, t.tid) || strcmp(next[k].name, f[0]) == 0) { err = bad + "there twice"; return false; }
      t.used = true;
      t.threshold = (int8_t)thr;
      t.awayS = (uint16_t)aw;
      copyStr(t.name, sizeof t.name, f[0]);
      n++;
    }
    // a tag whose name stays keeps its id (its entity) and its tracker
    for (size_t i = 0; i < MAX_TAGS; i++) {
      if (!tags_[i].used) continue;
      int k = -1;
      for (size_t j = 0; j < n; j++)
        if (strcmp(next[j].name, tags_[i].name) == 0) k = (int)j;
      if (k < 0) {
        String eid = entityId(tags_[i]);
        memset(&tags_[i], 0, sizeof tags_[i]);
        if (tr_) memset(&tr_[i], 0, sizeof(Tracker));
        events::emitEntity(eid.c_str(), "removed");
        continue;
      }
      bool same = sameId(tags_[i].tid, next[k].tid);
      copyStr(next[k].id, sizeof next[k].id, tags_[i].id);
      tags_[i] = next[k];
      next[k].used = false;   // placed
      if (!same && tr_) memset(&tr_[i], 0, sizeof(Tracker));
      events::emitEntity(entityId(tags_[i]).c_str(), "state");
    }
    for (size_t j = 0; j < n; j++) {
      if (!next[j].used) continue;
      Tag* t = freeSlot();
      if (!t) break;
      *t = next[j];
      char id[21];
      makeId(t->name, id, sizeof id);
      copyStr(t->id, sizeof t->id, id);
      if (tr_) memset(&tr_[t - tags_], 0, sizeof(Tracker));
      events::emitEntity(entityId(*t).c_str(), "added");
    }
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
    for (int i = 2; byId(out) >= 0 && i < 100; i++) snprintf(out, cap, "%s_%d", base, i);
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
    tr_ = nullptr;
    seen_ = nullptr;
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
      if (r.ver != 1 || !isSlug(r.id, 20) || (r.tid.kind != K_MAC && r.tid.kind != K_IBEACON)) continue;
      Tag& t = tags_[n++];
      t.used = true;
      t.tid = r.tid;
      t.threshold = r.threshold;
      t.awayS = r.awayS < 10 ? DEF_AWAY_S : r.awayS;
      copyStr(t.id, sizeof t.id, r.id);
      copyStr(t.name, sizeof t.name, r.name);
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
  uint32_t learnUntil_ = 0;
  uint32_t lastTick_ = 0;
};

}  // namespace

Module* blepresenceModule() {
  static BlePresence m;
  return &m;
}

}  // namespace gw
