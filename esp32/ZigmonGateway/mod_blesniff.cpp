// ZIGMon ESP32 Gateway - the `blesniff` module (see mod_blesniff.h, PROTOCOL.md 23).
//
// Threads: onAdvert() runs on the BLE task with the gateway lock held (core_blescan.h): it only feeds the Db
// (core_blesniffdb.h) and the pcap ring, under g_dbMux. loop() (the main loop, without the gateway lock) ticks the
// Db once a second under g_dbMux, then takes the gateway lock to turn the alerts into events and to re-emit the
// sensors (at most every 30 s). Lock order: the gateway lock, then g_dbMux (as mod_wifisniff.cpp).
//
// Memory: start() allocates the device table (core_mem: PSRAM; 384 devices with 8 MB PSRAM, 192 with 2 MB, 48
// without), the Db (its alerts, detectors, history) and - with PSRAM and the pcap setting on - a 64 KB pcap ring;
// stop() frees them (a pcap download that still reads the ring keeps it until it is done). Nothing big in internal
// .bss: the module object is bigStatic<>().
//
// Privacy: the device addresses and names go to ZIGMon only with "Send device addresses to ZIGMon" (entity
// attributes); an alert carries the address it is about. Addresses are never logged at info level; an alert's line
// (at most 6 a minute) has no address.
#include "gw_config.h"
// (1.12.0) BLE (NimBLE): not on a board without it (the WROOM-32, Bluetooth Classic there)
#if GW_WITH_BLESCAN

#include "mod_blesniff.h"

#include <Preferences.h>
#include <math.h>
#include <sys/time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "ble_adv.h"
#include "ble_decode.h"
#include "core_ble.h"
#include "core_blescan.h"
#include "core_blesniffdb.h"
#include "core_board.h"
#include "core_config.h"
#include "core_download.h"
#include "core_events.h"
#include "core_json.h"
#include "core_known.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_sys.h"
#include "core_util.h"
#include "irrf_common.h"
#include "mod_blesense.h"

namespace gw {
namespace {

using namespace bsniff;
using irrf::attrOut;
using irrf::entityOut;

const char* const MOD = "blesniff";
const char* const NVS = "m_blesniff";
const char* const E_DEVS = "blesniff.devices";
const char* const E_TRACK = "blesniff.trackers";
const char* const E_BUSY = "blesniff.busiest";
const char* const E_ALERTS = "blesniff.alerts";
const uint32_t SENSOR_EVENT_S = 30;
const uint32_t ENTITY_WINDOW_S = 300;      // the entities count what was heard in the last 5 minutes
const size_t MAX_ITEMS = 400;              // the devices call's list
const size_t PCAP_BYTES = 64 * 1024;       // with PSRAM
const size_t DETAIL_BYTES = 6 * 1024;      // (23.7) the device sheet's decoded JSON

struct Set {
  uint8_t ver;                 // 1
  bool active, newAlerts, alertsZigmon, shareMacs, pcap;
  uint16_t windowS, periodS;
  uint16_t trackerMin, trackerGap, spamTh, floodTh;
  uint32_t holdS;
  uint16_t learnMin;
  uint8_t trust[MAX_TRUST][6];
  uint8_t nTrust;
};

Set defaults() {
  Set s;
  memset(&s, 0, sizeof s);
  s.ver = 1;
  s.alertsZigmon = true;
  s.windowS = 10;
  s.periodS = 10;              // all the time
  s.trackerMin = 20;
  s.trackerGap = 10;
  s.spamTh = 20;
  s.floodTh = 60;
  s.holdS = 600;
  s.learnMin = 10;
  return s;
}

// ---- shared with the listener (BLE task) and the download (HTTPS task) ------------------------------------------
SemaphoreHandle_t g_dbMux = nullptr;   // the Db, the table, the ring
Db* g_db = nullptr;                    // bigNew'd by start(), freed by stop()
Device* g_devs = nullptr;
size_t g_cap = 0;
PcapRing g_ring;
uint8_t* g_rbuf = nullptr;
size_t g_rcap = 0;
volatile bool g_live = false;          // the tables are there and fed
volatile uint32_t g_frozenAt = 0;      // monoS(): a download holds the ring

struct DbLock {
  DbLock() { xSemaphoreTake(g_dbMux, portMAX_DELAY); }
  ~DbLock() { xSemaphoreGive(g_dbMux); }
};

// What ZIGMon knows, for the detectors (core_known.h; called from onAdvert, with the gateway lock)
class KnownHook : public Known {
 public:
  bool isKnown(const uint8_t mac[6]) override { return known::isKnown(mac); }
  bool nameClash(const char* name, const uint8_t mac[6], char* out, size_t cap) override {
    return known::nameClash(name, mac, out, cap);
  }
};
KnownHook g_known;

void freeRing() {   // with g_dbMux, the ring not frozen
  g_ring.init(nullptr, 0);
  if (g_rbuf) bigFree(g_rbuf);
  g_rbuf = nullptr;
  g_rcap = 0;
}

// ---- the pcap download (core_download.h) ------------------------------------------------------------------------
bool pcapOpen(char* name, size_t cap, uint32_t* len, String& err) {
  if (!havePsram()) { err = "the advertisement capture needs PSRAM (this board has none)"; return false; }
  if (!g_rbuf || !g_ring.enabled()) {
    err = "the capture buffer is off (Bluetooth sniffer settings: Keep advertisements for the pcap download)";
    return false;
  }
  size_t recs;
  {
    DbLock l;
    g_ring.freeze(true);
    *len = (uint32_t)g_ring.size();
    recs = g_ring.records();
  }
  g_frozenAt = monoS();
  if (!recs) {
    DbLock l;
    g_ring.freeze(false);
    g_frozenAt = 0;
    err = "nothing captured yet";
    return false;
  }
  char when[20] = "";
  if (clockSet()) {
    time_t t = (time_t)nowUnix();
    struct tm tmv;
    gmtime_r(&t, &tmv);
    strftime(when, sizeof when, "-%Y%m%d-%H%M%S", &tmv);
  }
  snprintf(name, cap, "%s-ble%s.pcap", config::net().hostname, when);
  return true;
}
size_t pcapRead(uint32_t off, uint8_t* buf, size_t n) { return g_ring.read(off, buf, n); }   // frozen: fixed
void pcapClose() {
  DbLock l;
  g_ring.freeze(false);
  g_frozenAt = 0;
  if (!g_live && g_rbuf) freeRing();   // the module stopped meanwhile
}
const download::Source PCAP_SRC = {"blepcap", true, "application/vnd.tcpdump.pcap", pcapOpen, pcapRead, pcapClose};

void macOut(JsonObject o, const char* k, const uint8_t* m) {
  char s[18];
  bleadv::macStr(m, s);
  o[k] = s;
}
float r1(float v) { return roundf(v * 10) / 10; }
uint32_t unixNowOr0() { return clockSet() ? nowUnix() : 0; }

class BleSniff : public Module, public blescan::Listener {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Bluetooth sniffer"; }
  const char* version() const override { return "1.1.2"; }
  const char* icon() const override { return "bluetooth"; }
  const char* description() const override {
    return "Every Bluetooth device advertising around: trackers (AirTag, SmartTag, Tile), beacons, phones, sensors; "
           "alerts for a tracker following, popup spam, impersonation; a pcap.";
  }

  void begin() override {
    set_ = defaults();
    Preferences p;
    if (p.begin(NVS, true)) {
      Set s;
      if (p.getBytesLength("cfg") == sizeof s && p.getBytes("cfg", &s, sizeof s) == sizeof s && s.ver == 1) set_ = s;
      p.end();
    }
    if (!g_dbMux) g_dbMux = xSemaphoreCreateMutex();
    download::addSource(&PCAP_SRC);
  }

  // the first BLE module starts NimBLE: it must fit (as blesense / blepresence)
  bool fitsToStart(char* why, size_t cap) override { return ble::up() || mem::fits(memwatch::C_NIMBLE, 0, why, cap); }

  bool start() override {
    if (!alloc()) return false;
    if (!blescan::subscribe(this, set_.windowS, set_.periodS)) {
      release();
      LOGE(MOD, "the BLE scanner has no room for another listener");
      return false;
    }
    blescan::setActiveBy(blescan::A_SNIFFER, set_.active);
    lastSensors_ = 0;
    LOGI(MOD, "listening: %u devices at most (%u KB), pcap %u KB, %s scan %u s every %u s", (unsigned)g_cap,
         (unsigned)((sizeof(Device) * g_cap + sizeof(Db) + 1023) / 1024), (unsigned)(g_rbuf ? g_rcap / 1024 : 0),
         set_.active ? "active" : "passive", set_.windowS, set_.periodS);
    return true;
  }

  bool stop() override {
    blescan::unsubscribe(this);   // under the gateway lock: no onAdvert() runs meanwhile
    blescan::setActiveBy(blescan::A_SNIFFER, false);
    release();
    LOGI(MOD, "stopped");
    return true;
  }

  // ---- the scanner (BLE task, the gateway lock held) ----
  void onAdvert(const bleadv::Advert& a, uint32_t nowMs) override {
    if (!g_live) return;
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    uint32_t unixS = clockSet() ? (uint32_t)tv.tv_sec : 0;
    DbLock l;
    if (!g_db) return;
    g_db->onAdvert(a, nowMs, monoS(), unixS);
    if (g_rbuf && g_ring.enabled()) g_ring.append(a, (uint32_t)tv.tv_sec, (uint32_t)tv.tv_usec);
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    if (now - lastSec_ < 1000) return;
    lastSec_ = now;
    if (g_frozenAt && monoS() - g_frozenAt > 600) pcapClose();   // a link offered but never fetched
    if (!g_live) return;
    blescan::Stats st = blescan::stats();   // (EFR32) a second receiver hands adverts in
    if (st.external != extSeen_) {
      extSeen_ = st.external;
      extAtS_ = monoS();
    }
    {
      DbLock l;
      if (!g_live || !g_db) return;
      g_db->tick(monoS(), unixNowOr0());
    }
    publish();
  }

  // ---- entities ----
  void describe(JsonArray out) override {
    sensor(out, E_DEVS, "Bluetooth devices seen", nullptr, [this](JsonArray a) {
      attrOut(a, "randomised", "Randomised addresses", "number", nullptr);
      attrOut(a, "public", "Fixed addresses", "number", nullptr);
      if (set_.shareMacs) {
        attrOut(a, "macs", "Device addresses", "text", nullptr);
        attrOut(a, "names", "Device names", "text", nullptr);
      }
    });
    sensor(out, E_TRACK, "Bluetooth trackers seen", nullptr, [](JsonArray a) {
      attrOut(a, "airtags", "AirTags", "number", nullptr);
      attrOut(a, "separated", "Separated from their owner", "number", nullptr);
      attrOut(a, "names", "Tracker names", "text", nullptr);
    });
    sensor(out, E_BUSY, "Bluetooth adverts per second", "adv/s", [](JsonArray a) {
      attrOut(a, "top_rate", "Busiest device", "number", "adv/s");
      attrOut(a, "top_kind", "Busiest device's kind", "text", nullptr);
    });
    sensor(out, E_ALERTS, "Bluetooth security alerts", nullptr, [](JsonArray a) {
      attrOut(a, "last_kind", "Last alert", "text", nullptr);
      attrOut(a, "last_text", "What happened", "text", nullptr);
      attrOut(a, "last_at", "When", "number", nullptr);
    });
  }

  void state(JsonObject out) override {
    const char* ids[] = {E_DEVS, E_TRACK, E_BUSY, E_ALERTS};
    for (const char* id : ids) fill(id, out[id].to<JsonObject>());
  }
  bool stateOf(const char* eid, JsonObject out) override {
    if (!ours(eid)) return false;
    fill(eid, out);
    return true;
  }
  CommandResult command(const char* eid, const char*, JsonObjectConst) override {
    if (!ours(eid)) return CommandResult::fail(404, "unknown entity");
    return CommandResult::fail(400, "a sensor has no actions");
  }

  void overview(JsonObject out) override {
    char t[96];
    if (!g_live) {
      snprintf(t, sizeof t, "Bluetooth sniffer: not running");
      out["level"] = "info";
    } else {
      DbLock l;
      Now s;
      uint32_t now = monoS();
      g_db->summary(now, ENTITY_WINDOW_S, &s);
      snprintf(t, sizeof t, "Bluetooth sniffer: %u device%s, %u tracker%s", (unsigned)s.devices, s.devices == 1 ? "" : "s",
               (unsigned)s.trackers, s.trackers == 1 ? "" : "s");
      const char* lvl = "ok";
      for (size_t i = 0; i < g_db->alertCount(); i++) {
        const Alert* a = g_db->alert(i);
        if (now - a->mono >= 600) break;
        const char* al = alertLevel(a->kind);
        if (!strcmp(al, "crit")) { lvl = "crit"; break; }
        if (!strcmp(al, "warn")) lvl = "warn";
      }
      out["level"] = lvl;
      out["count"] = s.devices;
    }
    out["text"] = t;
  }

  // ---- settings ----
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    boolF(f, "active", "Ask for names (active scan)", "Off (default): listen only. On: ask every device for its scan "
          "response, which often carries its name - it costs the devices' batteries a little.");
    numF(f, "scan_window", "Scan for", 5, 600, "s", "How long each scan listens. Shared with the other Bluetooth modules: the "
         "longest window any of them asks for wins.");
    numF(f, "scan_period", "Scan every", 5, 3600, "s", "How often a scan starts. The same as \"Scan for\" (or less) = listen "
         "all the time (default).");
    numF(f, "tracker_minutes", "Tracker following after", 5, 240, "min", "A tracker (AirTag, Find My, SmartTag, Tile, Chipolo) "
         "that is not trusted and not one of yours in ZIGMon, heard without a break this long: a critical alert.");
    numF(f, "tracker_gap", "A break longer than", 1, 60, "min", "Not heard this long: its time near the gateway starts again.");
    numF(f, "spam_threshold", "Popup spam from", 5, 200, "addresses/10 s", "Distinct addresses sending pairing popups (Apple, "
         "Fast Pair, Swift Pair, Samsung) in 10 s: a Flipper's \"BLE spam\".");
    numF(f, "flood_threshold", "Advertising flood from", 10, 500, "new addresses/10 s", "Addresses never heard before, in 10 s.");
    numF(f, "alert_hold", "The same alert again after", 60, 3600, "s", "Per kind and address.");
    boolF(f, "new_alerts", "Note new devices", "Off by default. An info line for every device with a fixed address first heard "
          "after the first minutes (below).");
    numF(f, "learn", "Learn for", 0, 120, "min", "After switching on, devices heard are not new.");
    boolF(f, "alerts_zigmon", "Security alerts to ZIGMon", "Warnings and critical alerts as ZIGMon security events.");
    boolF(f, "share_macs", "Send device addresses to ZIGMon", "Off (default): ZIGMon gets counts only, never the devices' "
          "addresses or names.");
    boolF(f, "pcap", "Keep advertisements for the pcap download", "A 64 KB ring of PSRAM (boards with PSRAM); the oldest go first.");
    textF(f, "trusted", "Trusted devices", 600, "Comma-separated addresses (up to 32): never a tracker alert, marked trusted.");
  }

  void settingsGet(JsonObject v) override {
    v["active"] = set_.active;
    v["scan_window"] = set_.windowS;
    v["scan_period"] = set_.periodS;
    v["tracker_minutes"] = set_.trackerMin;
    v["tracker_gap"] = set_.trackerGap;
    v["spam_threshold"] = set_.spamTh;
    v["flood_threshold"] = set_.floodTh;
    v["alert_hold"] = set_.holdS;
    v["new_alerts"] = set_.newAlerts;
    v["learn"] = set_.learnMin;
    v["alerts_zigmon"] = set_.alertsZigmon;
    v["share_macs"] = set_.shareMacs;
    v["pcap"] = set_.pcap;
    String t;
    for (uint8_t i = 0; i < set_.nTrust; i++) {
      char m[18];
      bleadv::macStr(set_.trust[i], m);
      if (t.length()) t += ", ";
      t += m;
    }
    v["trusted"] = t;
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    Set s = set_;
    long n;
    if (!flag(in, "active", &s.active, err) || !flag(in, "new_alerts", &s.newAlerts, err) ||
        !flag(in, "alerts_zigmon", &s.alertsZigmon, err) || !flag(in, "share_macs", &s.shareMacs, err) ||
        !flag(in, "pcap", &s.pcap, err))
      return false;
    if (!num(in, "scan_window", 5, 600, &n, err)) return false;
    if (!in["scan_window"].isNull()) s.windowS = (uint16_t)n;
    if (!num(in, "scan_period", 5, 3600, &n, err)) return false;
    if (!in["scan_period"].isNull()) s.periodS = (uint16_t)n;
    if (!num(in, "tracker_minutes", 5, 240, &n, err)) return false;
    if (!in["tracker_minutes"].isNull()) s.trackerMin = (uint16_t)n;
    if (!num(in, "tracker_gap", 1, 60, &n, err)) return false;
    if (!in["tracker_gap"].isNull()) s.trackerGap = (uint16_t)n;
    if (!num(in, "spam_threshold", 5, 200, &n, err)) return false;
    if (!in["spam_threshold"].isNull()) s.spamTh = (uint16_t)n;
    if (!num(in, "flood_threshold", 10, 500, &n, err)) return false;
    if (!in["flood_threshold"].isNull()) s.floodTh = (uint16_t)n;
    if (!num(in, "alert_hold", 60, 3600, &n, err)) return false;
    if (!in["alert_hold"].isNull()) s.holdS = (uint32_t)n;
    if (!num(in, "learn", 0, 120, &n, err)) return false;
    if (!in["learn"].isNull()) s.learnMin = (uint16_t)n;
    JsonVariantConst v = in["trusted"];
    if (!v.isNull()) {
      const char* w = v.as<const char*>();
      if (!w || strlen(w) > 600) { err = "trusted: Bluetooth addresses, comma-separated"; return false; }
      memset(s.trust, 0, sizeof s.trust);
      s.nTrust = 0;
      char tok[24];
      size_t tl = 0;
      for (const char* p = w;; p++) {
        if (*p == ',' || *p == ' ' || *p == ';' || !*p) {
          tok[tl] = 0;
          if (tl) {
            uint8_t m[6];
            if (!bleadv::parseMac(tok, m)) { err = String("trusted: not a Bluetooth address: ") + tok; return false; }
            bool dup = false;
            for (uint8_t i = 0; i < s.nTrust; i++) dup = dup || memcmp(s.trust[i], m, 6) == 0;
            if (!dup) {
              if (s.nTrust >= MAX_TRUST) { err = "trusted: 32 addresses at most"; return false; }
              memcpy(s.trust[s.nTrust++], m, 6);
            }
          }
          tl = 0;
          if (!*p) break;
        } else if (tl < sizeof tok - 1) {
          tok[tl++] = *p;
        }
      }
    }
    bool shareChanged = s.shareMacs != set_.shareMacs;
    if (!store(s)) {
      err = "the settings could not be stored (NVS full or out of memory): nothing changed, try again";
      LOGE(MOD, "settings not stored: NVS refused");
      return false;
    }
    set_ = s;
    if (enabled() && g_live) {
      blescan::subscribe(this, set_.windowS, set_.periodS);   // already subscribed: the new duty
      blescan::setActiveBy(blescan::A_SNIFFER, set_.active);
      DbLock l;
      g_db->setConfig(dbConfig());
      if (set_.pcap && !g_rbuf && havePsram()) {
        g_rbuf = (uint8_t*)bigAlloc(PCAP_BYTES);
        g_rcap = g_rbuf ? PCAP_BYTES : 0;
        g_ring.init(g_rbuf, g_rcap);
      } else if (!set_.pcap && g_rbuf && !g_ring.frozen()) {
        freeRing();
      }
    }
    if (shareChanged && enabled()) {   // the attributes described change
      const char* ids[] = {E_DEVS, E_TRACK, E_BUSY, E_ALERTS};
      for (const char* id : ids) events::emitEntity(id, "added");
    }
    return true;
  }

  // ---- web calls (/api/m/blesniff/x/...) ----
  int webCall(const char* call, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(call, "status")) { status(out); return 200; }
    if (!strcmp(call, "devices") || !strcmp(call, "alerts")) {
      if (!g_live) {
        out["running"] = false;
        out["items"].to<JsonArray>();
        if (!strcmp(call, "alerts")) out["total_by_kind"].to<JsonObject>();
        return 200;
      }
      if (!strcmp(call, "devices")) devicesOut(out);
      else alertsOut(out);
      return 200;
    }
    // (PROTOCOL.md 23.7) one device's sheet: its row and everything its advertisements say
    if (!strcmp(call, "device") && post) return deviceOut(in, out, err);
    // (PROTOCOL.md 23.8) "Refresh now" on Settings: ZIGMon asked to send its list of your devices again
    if (!strcmp(call, "known_refresh") && post) {
      events::emitGateway("known_wanted", "{}");
      LOGI(MOD, "your devices from ZIGMon: asked ZIGMon to send them again");
      out["asked"] = true;
      return 200;
    }
    if (!strcmp(call, "clear") && post) {
      if (g_live) {
        DbLock l;
        g_db->clear();
        g_db->started(monoS());
        if (g_rbuf && !g_ring.frozen()) g_ring.clear();
      }
      LOGI(MOD, "the device table cleared on the web page");
      out["cleared"] = true;
      return 200;
    }
    if (!strcmp(call, "clear_alerts") && post) {
      size_t n = 0;
      if (g_live) {
        DbLock l;
        n = g_db->forgetAlerts();
      }
      alertsTotal_ = 0;
      LOGI(MOD, "%u alert(s) cleared on the web page", (unsigned)n);
      out["cleared"] = (uint32_t)n;
      return 200;
    }
    if (!strcmp(call, "trust") && post) {
      uint8_t m[6];
      const char* ms = in["mac"] | "";
      bool on = in["trusted"] | true;
      if (!bleadv::parseMac(ms, m)) { err = "mac: a Bluetooth address"; return 400; }
      int at = -1;
      for (uint8_t i = 0; i < set_.nTrust; i++)
        if (memcmp(set_.trust[i], m, 6) == 0) at = i;
      Set s = set_;
      if (on && at < 0) {
        if (s.nTrust >= MAX_TRUST) { err = "32 trusted devices at most"; return 409; }
        memcpy(s.trust[s.nTrust++], m, 6);
      } else if (!on && at >= 0) {
        memmove(s.trust[at], s.trust[at + 1], (size_t)(s.nTrust - at - 1) * 6);
        s.nTrust--;
        memset(s.trust[s.nTrust], 0, 6);
      }
      if (!store(s)) { err = "the setting could not be stored (NVS full): try again"; return 503; }
      set_ = s;
      if (g_live) {
        DbLock l;
        g_db->setConfig(dbConfig());
      }
      out["trusted"] = on;
      return 200;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI ----
  void cliHelp(Print& out) override {
    out.println("  blesniff status              the Bluetooth sniffer's state; blesniff devices | trackers | alerts");
    out.println("  blesniff on|off              switch it on / off");
  }
  bool cliCommand(Print& out, int argc, char** argv) override {
    const char* sub = argc >= 2 ? argv[1] : "";
    if (!*sub || !strcmp(sub, "status") || !strcmp(sub, "state")) {
      JsonDocument d(jsonAlloc());
      status(d.to<JsonObject>());
      out.printf("  %s: %u devices in the table (%u now, %u trackers, %u randomised), %.1f adverts/s, %lu alerts\n",
                 g_live ? "running" : "not running", (unsigned)(d["devices"] | 0), (unsigned)(d["now"] | 0),
                 (unsigned)(d["trackers"] | 0), (unsigned)(d["randomised"] | 0), (double)(d["adverts_s"] | 0.0f),
                 (unsigned long)(d["alerts_n"] | 0));
      out.printf("  scan %s, %u%% of the radio time%s\n", (d["scan"]["active"] | false) ? "active" : "passive",
                 (unsigned)(d["scan"]["duty_pct"] | 0), (d["scan"]["efr"] | false) ? ", the EFR32 feeds it" : "");
      return true;
    }
    if (!g_live) { out.println("  the sniffer is not running"); return true; }
    DbLock l;
    size_t cap;
    const Device* dv = g_db->devices(&cap);
    uint32_t now = monoS();
    if (!strcmp(sub, "devices") || !strcmp(sub, "trackers")) {
      bool tr = !strcmp(sub, "trackers");
      size_t n = 0;
      for (size_t i = 0; i < cap; i++) {
        const Device& d = dv[i];
        if (!d.used || (tr && !isTracker(d.kind))) continue;
        char m[18];
        bleadv::macStr(d.mac, m);
        out.printf("  %s %-6s %4d dBm  %-22s %-20s %lus ago%s%s%s\n", m, addrKindName(d.addrKind), d.rssi16 / 16,
                   kindWords(d.kind), d.name[0] ? d.name : "(no name)", (unsigned long)(now - d.lastS),
                   d.separated ? "  [separated]" : "", d.trusted ? "  [trusted]" : "", d.known ? "  [yours]" : "");
        n++;
      }
      if (!n) out.println(tr ? "  no trackers heard" : "  no devices heard");
      return true;
    }
    if (!strcmp(sub, "alerts")) {
      for (size_t i = 0; i < g_db->alertCount(); i++) {
        char t[200];
        alertText(*g_db->alert(i), t, sizeof t);
        out.printf("  [%s] %s\n", alertLevel(g_db->alert(i)->kind), t);
      }
      if (!g_db->alertCount()) out.println("  no alerts");
      return true;
    }
    return false;
  }

 private:
  Set set_ = defaults();
  uint32_t lastSec_ = 0, lastSensors_ = 0, lastSeq_ = 0;
  uint32_t alertsSent_ = 0, alertsTotal_ = 0;
  uint32_t extSeen_ = 0, extAtS_ = 0;

  Config dbConfig() const {
    Config c;
    c.trackerMinutes = set_.trackerMin;
    c.trackerGap = set_.trackerGap;
    c.spamThreshold = set_.spamTh;
    c.floodThreshold = set_.floodTh;
    c.holdS = set_.holdS;
    c.newAlerts = set_.newAlerts;
    c.learnS = (uint32_t)set_.learnMin * 60u;
    memcpy(c.trust, set_.trust, sizeof c.trust);
    c.nTrust = set_.nTrust;
    return c;
  }

  bool alloc() {
    if (g_live) return true;
    const board::Profile& p = board::current();
    size_t cap = p.smallPsram ? 192 : havePsram() ? 384 : 48;
    Device* devs = (Device*)bigAlloc(sizeof(Device) * cap);
    Db* db = bigNew<Db>();
    if (!devs || !db) {
      if (devs) bigFree(devs);
      if (db) bigFree(db);
      LOGE(MOD, "no memory for the device table");
      return false;
    }
    DbLock l;
    if (g_frozenAt) {
      // a download still reads the old ring: it stays until it is done (pcapClose), a new one is not made now
    } else if (set_.pcap && havePsram()) {
      if (g_rbuf) freeRing();
      g_rbuf = (uint8_t*)bigAlloc(PCAP_BYTES);
      g_rcap = g_rbuf ? PCAP_BYTES : 0;
      g_ring.init(g_rbuf, g_rcap);
    }
    g_devs = devs;
    g_cap = cap;
    g_db = db;
    g_db->init(g_devs, g_cap, dbConfig());
    g_db->setKnown(&g_known);
    g_db->started(monoS());
    lastSeq_ = 0;
    g_live = true;
    return true;
  }

  void release() {
    Device* devs;
    Db* db;
    {
      DbLock l;
      g_live = false;
      devs = g_devs;
      db = g_db;
      g_devs = nullptr;
      g_db = nullptr;
      g_cap = 0;
      if (!g_frozenAt && g_rbuf) freeRing();   // else pcapClose() frees it
    }
    if (devs) bigFree(devs);
    if (db) {
      db->~Db();
      bigFree(db);
    }
  }

  static bool store(const Set& s) {
    Preferences p;
    if (!p.begin(NVS, false)) return false;
    bool ok = p.putBytes("cfg", &s, sizeof s) == sizeof s;
    p.end();
    return ok;
  }

  // ---- events ----
  void publish() {
    Alert out[6];
    size_t no = 0;
    bool sensors = false, alertState = false;
    {
      Guard g;
      if (!enabled() || !g_live) return;
      DbLock l;
      uint32_t now = monoS();
      while (no < 6 && g_db->takeOutgoing(now, &out[no])) no++;
      alertsTotal_ = 0;
      for (uint8_t k = 0; k < N_ALERT_KINDS; k++)
        if (strcmp(alertLevel(k), "info") != 0) alertsTotal_ += g_db->alertsOf(k);
      if (g_db->alertSeq() != lastSeq_) {
        lastSeq_ = g_db->alertSeq();
        alertState = true;
      }
      if (!lastSensors_ || now - lastSensors_ >= SENSOR_EVENT_S) {
        sensors = true;
        lastSensors_ = now;
      }
    }
    Guard g;
    for (size_t k = 0; k < no; k++) {
      char t[200];
      alertText(out[k], t, sizeof t);
      LOGW(MOD, "%s", t);
      alertsSent_++;
      if (!set_.alertsZigmon) continue;
      JsonDocument d(jsonAlloc());
      d["kind"] = alertName(out[k].kind);
      d["level"] = alertLevel(out[k].kind);
      if (out[k].hasMac) macOut(d.as<JsonObject>(), "mac", out[k].mac);
      if (out[k].name[0]) d["name"] = out[k].name;
      d["count"] = out[k].count;
      d["text"] = t;
      String js;
      serializeJson(d, js);
      if (js.length() > 370) {   // the event ring keeps 384 bytes: the text shorter
        size_t over = js.length() - 370, tl = strlen(t);
        t[tl > over + 3 ? tl - over - 3 : 0] = 0;
        d["text"] = t;
        js = "";
        serializeJson(d, js);
      }
      events::emitGateway("ble_alert", js.c_str());
    }
    if (alertState) events::emitEntity(E_ALERTS, "state");
    if (sensors) {
      const char* ids[] = {E_DEVS, E_TRACK, E_BUSY};
      for (const char* id : ids) events::emitEntity(id, "state");
    }
  }

  // ---- entities' state ----
  static bool ours(const char* eid) {
    return !strcmp(eid, E_DEVS) || !strcmp(eid, E_TRACK) || !strcmp(eid, E_BUSY) || !strcmp(eid, E_ALERTS);
  }

  template <typename F>
  void sensor(JsonArray out, const char* id, const char* name, const char* unit, F attrs) {
    JsonObject e = entityOut(out, id, MOD, "sensor", name);
    if (unit) e["unit"] = unit;
    e["category"] = "diagnostic";
    e["actions"].to<JsonArray>();
    attrs(e["attrs"].to<JsonArray>());
    e["confirm"].to<JsonArray>();
  }

  // a, b, c (unique, cut at cap)
  static void listAdd(char* buf, size_t cap, size_t* len, const char* s) {
    if (!s || !*s) return;
    size_t L = strlen(s);
    for (const char* q = buf; *len && (q = strstr(q, s)) != nullptr; q++)
      if ((q == buf || q[-1] == ',') && (q[L] == ',' || q[L] == 0)) return;
    if (*len + L + 2 >= cap) return;
    *len += (size_t)snprintf(buf + *len, cap - *len, "%s%s", *len ? "," : "", s);
  }

  void fill(const char* eid, JsonObject st) {
    st["busy"] = false;
    st["last"] = nullptr;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (!g_live) {
      st["available"] = false;
      st["value"] = nullptr;
      return;
    }
    st["available"] = true;
    DbLock l;
    if (!g_db) { st["value"] = nullptr; return; }
    uint32_t now = monoS();
    size_t cap;
    const Device* dv = g_db->devices(&cap);
    if (!strcmp(eid, E_DEVS) || !strcmp(eid, E_TRACK)) {
      Now s;
      g_db->summary(now, ENTITY_WINDOW_S, &s);
      bool tr = !strcmp(eid, E_TRACK);
      char names[240] = "", macs[240] = "";
      size_t nl = 0, ml = 0;
      if (tr || set_.shareMacs)
        for (size_t i = 0; i < cap; i++) {
          const Device& d = dv[i];
          if (!d.used || now - d.lastS >= ENTITY_WINDOW_S || (tr && !isTracker(d.kind))) continue;
          listAdd(names, sizeof names, &nl, d.name);
          if (!tr) {
            char m[18];
            bleadv::macStr(d.mac, m);
            listAdd(macs, sizeof macs, &ml, m);
          }
        }
      if (tr) {
        st["value"] = s.trackers;
        a["airtags"] = s.airtags;
        a["separated"] = s.separated;
        a["names"] = names;
      } else {
        st["value"] = s.devices;
        a["randomised"] = s.randomised;
        a["public"] = s.publicN;
        if (set_.shareMacs) {   // only with the explicit switch
          a["macs"] = macs;
          a["names"] = names;
        }
      }
    } else if (!strcmp(eid, E_BUSY)) {
      st["value"] = r1(g_db->now().rate);
      const Device* b = g_db->busiest(now);
      if (b) {
        a["top_rate"] = r1(b->rate);
        a["top_kind"] = kindName(b->kind);
      } else {
        a["top_rate"] = nullptr;
        a["top_kind"] = nullptr;
      }
    } else {
      st["value"] = alertsTotal_;
      const Alert* al = nullptr;
      for (size_t i = 0; i < g_db->alertCount() && !al; i++)
        if (strcmp(alertLevel(g_db->alert(i)->kind), "info") != 0) al = g_db->alert(i);
      if (al) {
        char t[200];
        alertText(*al, t, sizeof t);
        a["last_kind"] = alertName(al->kind);
        a["last_text"] = t;
        a["last_at"] = al->at;
      } else {
        a["last_kind"] = nullptr;
        a["last_text"] = nullptr;
        a["last_at"] = nullptr;
      }
    }
  }

  // ---- web: status, devices, alerts ----
  void status(JsonObject o) {
    o["running"] = (bool)g_live;
    blescan::Stats st = blescan::stats();
    blescan::DutyNow du = blescan::dutyNow();
    JsonObject sc = o["scan"].to<JsonObject>();
    sc["active"] = st.active;
    sc["window"] = set_.windowS;
    sc["period"] = set_.periodS;
    sc["duty_pct"] = du.pct;
    sc["efr"] = (extAtS_ && monoS() - extAtS_ < 30) || (g_live && !st.espScan);
    o["dropped"] = st.dropped;
    o["share_macs"] = set_.shareMacs;
    JsonObject p = o["pcap"].to<JsonObject>();
    p["on"] = g_rbuf != nullptr;
    p["setting"] = set_.pcap;
    p["psram"] = havePsram();
    p["capacity"] = (uint32_t)(g_rbuf ? g_rcap : 0);
    p["bytes"] = (uint32_t)g_ring.size();
    p["records"] = (uint32_t)g_ring.records();
    o["capacity"] = (uint32_t)g_cap;
    zigmonOut(o["zigmon"].to<JsonObject>());
    if (!g_live) {
      o["why"] = enabled() ? "not started: no memory for the device table, or the BLE scanner had no room" : "switched off";
      o["devices"] = 0;
      o["now"] = 0;
      o["trackers"] = 0;
      o["randomised"] = 0;
      o["adverts_s"] = 0;
      o["adverts_total"] = 0;
      o["since"] = 0;
      o["learn_left"] = 0;
      o["history"].to<JsonArray>();
      o["kinds"].to<JsonArray>();
      o["alerts_n"] = alertsTotal_;
      return;
    }
    DbLock l;
    uint32_t now = monoS();
    const Now& n = g_db->now();
    o["devices"] = (uint32_t)g_db->count();
    o["now"] = n.devices;
    o["trackers"] = n.trackers;
    o["randomised"] = n.randomised;
    o["adverts_s"] = r1(n.rate);
    o["adverts_total"] = g_db->advertsTotal();
    o["since"] = now - g_db->startedAt();
    o["learn_left"] = g_db->learnLeft(now);
    JsonArray h = o["history"].to<JsonArray>();
    Minute m;
    for (size_t i = 0; g_db->minute(i, &m); i++) {
      JsonObject r = h.add<JsonObject>();
      r["t"] = (uint32_t)i;
      r["devices"] = m.devices;
      r["rate"] = r1(m.rate);
    }
    JsonArray k = o["kinds"].to<JsonArray>();
    for (uint8_t i = 0; i < N_KINDS; i++) {
      if (!n.byKind[i]) continue;
      JsonObject r = k.add<JsonObject>();
      r["kind"] = kindName(i);
      r["words"] = kindWords(i);
      r["n"] = n.byKind[i];
    }
    o["alerts_n"] = alertsTotal_;
  }

  // (PROTOCOL.md 23.8) "Your devices from ZIGMon": what ZIGMon gave (by kind), when, how many of them were heard over
  // Bluetooth in the last minute, how many of the table's devices heard now are yours (ZIGMon's or a sensor set up here)
  void zigmonOut(JsonObject z) {
    known::Summary k;
    known::summary(&k);
    z["have"] = k.have;
    z["count"] = k.count;
    z["gateways"] = k.byVia[known::V_GATEWAY];
    z["zigbee"] = k.byVia[known::V_ZIGBEE];
    z["shelly"] = k.byVia[known::V_SHELLY];
    z["ble"] = k.byVia[known::V_BLE];
    if (k.have) z["ago"] = k.ageS;
    z["heard_now"] = k.heardNow;
    uint32_t mine = 0;
    if (g_live) {
      DbLock l;
      size_t cap;
      const Device* dv = g_db->devices(&cap);
      uint32_t now = monoS();
      for (size_t i = 0; i < cap; i++)
        if (dv[i].used && now - dv[i].lastS < NOW_S && (dv[i].known || blesenseConfigured(dv[i].mac, nullptr, 0, nullptr))) mine++;
    }
    z["yours_now"] = mine;
  }

  void devicesOut(JsonObject o) {
    o["running"] = (bool)g_live;
    JsonArray it = o["items"].to<JsonArray>();
    DbLock l;
    size_t cap;
    const Device* dv = g_db->devices(&cap);
    uint16_t* idx = (uint16_t*)bigAlloc(sizeof(uint16_t) * (cap ? cap : 1));
    if (!idx) { o["error"] = "no memory for the list"; return; }
    size_t n = 0;
    for (size_t i = 0; i < cap; i++)
      if (dv[i].used) idx[n++] = (uint16_t)i;
    for (size_t i = 1; i < n; i++)   // the strongest first
      for (size_t j = i; j > 0 && dv[idx[j]].rssi16 > dv[idx[j - 1]].rssi16; j--) {
        uint16_t t = idx[j];
        idx[j] = idx[j - 1];
        idx[j - 1] = t;
      }
    uint32_t now = monoS();
    for (size_t q = 0; q < n && q < MAX_ITEMS; q++) rowOut(it.add<JsonObject>(), dv[idx[q]], now);
    bigFree(idx);
  }

  // One device's row (the devices call, the device sheet). With the gateway lock (a web call): what ZIGMon has, the
  // BLE sensors module's sensor of that address (its key, if set, reads its encrypted frames for the line "reading").
  static void rowOut(JsonObject r, const Device& d, uint32_t now) {
    macOut(r, "mac", d.mac);
    r["addr"] = addrKindName(d.addrKind);
    if (d.name[0]) r["name"] = d.name;
    if (d.company != 0xFFFF) {
      char v[40];
      vendorWords(d.company, v, sizeof v);
      r["vendor"] = v;
      r["company"] = d.company;
    }
    r["kind"] = kindName(d.kind);
    r["kind_words"] = kindWords(d.kind);
    r["tracker"] = isTracker(d.kind);
    if (d.kind == K_AIRTAG || d.kind == K_FINDMY) r["separated"] = d.separated;
    r["rssi"] = d.rssi16 / 16;
    r["rssi_min"] = d.rssiMin;
    r["rssi_max"] = d.rssiMax;
    r["rate"] = r1(d.rate);
    r["adverts"] = d.adverts;
    JsonArray sv = r["services"].to<JsonArray>();
    for (uint8_t k = 0; k < d.nServices && k < MAX_SERVICES; k++) {
      char u[8];
      snprintf(u, sizeof u, "0x%04X", (unsigned)d.services[k]);
      sv.add(u);
    }
    if (d.txPower != -128) r["tx"] = d.txPower;
    r["discoverable"] = discoverable(d);
    r["first"] = now - d.firstS;
    r["last"] = now - d.lastS;
    r["trusted"] = d.trusted;
    // (23.7) what its last advertisement with data says, in one line ("22.5 °C · 45 %", "encrypted", "iBeacon 1 / 2")
    bleadv::Advert a;
    if (dataAdvert(d, &a)) {
      char t[72];
      bdecode::summary(a, blesenseKeyFor(d.mac), t, sizeof t);
      if (t[0]) r["reading"] = t;
    }
    // (23.8) one of yours: a sensor configured here (BLE sensors), or a device ZIGMon has
    char nm[40];
    bool key = false;
    if (blesenseConfigured(d.mac, nm, sizeof nm, &key)) {
      JsonObject c = r["configured"].to<JsonObject>();
      c["module"] = "blesense";
      c["name"] = nm;
      c["key_set"] = key;
    }
    known::annotate(r);   // "zigmon": {...} when ZIGMon has it (the gateway lock is held: a web call)
  }

  // POST x/device {"mac"}: its row, rssi_last, and "decoded" (ble_decode.h) from the advertisements kept. A frame
  // encrypted is read only with the key set for this very address in BLE sensors; the key is never in the answer.
  int deviceOut(JsonObjectConst in, JsonObject o, String& err) {
    uint8_t m[6];
    if (!bleadv::parseMac(in["mac"] | "", m)) { err = "mac: a Bluetooth address"; return 400; }
    if (!g_live) { err = "the sniffer is not running"; return 409; }
    Device* d = (Device*)bigAlloc(sizeof(Device));
    char* buf = (char*)bigAlloc(DETAIL_BYTES);
    if (!d || !buf) {
      bigFree(d);
      bigFree(buf);
      err = "no memory for the device sheet";
      return 503;
    }
    uint32_t now;
    bool found;
    {
      DbLock l;
      const Device* x = g_db ? g_db->find(m) : nullptr;
      found = x != nullptr;
      if (x) memcpy(d, x, sizeof *d);
      now = monoS();
    }
    if (!found) {
      bigFree(d);
      bigFree(buf);
      err = "not heard (or no longer in the table)";
      return 404;
    }
    o["running"] = true;
    JsonObject r = o["device"].to<JsonObject>();
    rowOut(r, *d, now);
    r["rssi_last"] = d->rssiLast;
    bleadv::Advert last, data;
    bool hl = lastAdvert(*d, &last), hd = dataAdvert(*d, &data);
    size_t n = bdecode::detail(hl ? &last : nullptr, now - d->lastS, hd ? &data : nullptr, now - d->dataS,
                               blesenseKeyFor(d->mac), buf, DETAIL_BYTES);
    if (n) {
      String js(buf);
      r["decoded"] = serialized(js);
    } else {
      r["decoded"] = nullptr;
    }
    secureZero(buf, DETAIL_BYTES);   // a decrypted reading: not left in PSRAM
    bigFree(buf);
    bigFree(d);
    return 200;
  }

  void alertsOut(JsonObject o) {
    o["running"] = (bool)g_live;
    DbLock l;
    o["seq"] = g_db->alertSeq();
    uint32_t now = monoS();
    JsonArray it = o["items"].to<JsonArray>();
    for (size_t i = 0; i < g_db->alertCount(); i++) {
      const Alert& a = *g_db->alert(i);
      JsonObject r = it.add<JsonObject>();
      r["seq"] = a.seq;
      r["at"] = a.at;
      r["ago"] = now - a.mono;
      r["kind"] = alertName(a.kind);
      r["level"] = alertLevel(a.kind);
      if (a.hasMac) macOut(r, "mac", a.mac);
      if (a.name[0]) r["name"] = a.name;
      r["count"] = a.count;
      char t[200];
      alertText(a, t, sizeof t);
      r["text"] = t;
    }
    JsonObject k = o["total_by_kind"].to<JsonObject>();
    for (uint8_t i = 0; i < N_ALERT_KINDS; i++) k[alertName(i)] = g_db->alertsOf(i);
    o["sent"] = alertsSent_;
    o["held_back"] = g_db->outDropped();
  }

  // ---- settings helpers (as mod_wifisniff.cpp's) ----
  static JsonObject field(JsonArray f, const char* k, const char* l, const char* t, const char* h) {
    JsonObject o = f.add<JsonObject>();
    o["key"] = k;
    o["label"] = l;
    o["type"] = t;
    if (h) o["help"] = h;
    return o;
  }
  static void boolF(JsonArray f, const char* k, const char* l, const char* h) { field(f, k, l, "bool", h); }
  static JsonObject textF(JsonArray f, const char* k, const char* l, int max, const char* h) {
    JsonObject o = field(f, k, l, "text", h);
    o["max"] = max;
    o["max_len"] = max;
    return o;
  }
  static void numF(JsonArray f, const char* k, const char* l, long mn, long mx, const char* unit, const char* h) {
    JsonObject o = field(f, k, l, "number", h);
    o["min"] = mn;
    o["max"] = mx;
    if (unit) o["unit"] = unit;
  }
  static bool flag(JsonObjectConst in, const char* k, bool* out, String& err) {
    JsonVariantConst v = in[k];
    if (v.isNull()) return true;
    if (!v.is<bool>()) { err = String(k) + ": true or false"; return false; }
    *out = v.as<bool>();
    return true;
  }
  static bool num(JsonObjectConst in, const char* k, long mn, long mx, long* out, String& err) {
    JsonVariantConst v = in[k];
    if (v.isNull()) return true;
    if (!irrf::jsonLong(v, out) || *out < mn || *out > mx) { err = String(k) + ": " + mn + " to " + mx; return false; }
    return true;
  }
};

}  // namespace

Module* blesniffModule() {
  return bigStatic<BleSniff>();   // in PSRAM, not in internal .bss
}

}  // namespace gw

#endif  // GW_WITH_BLESCAN
