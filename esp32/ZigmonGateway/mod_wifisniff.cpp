// ZIGMon ESP32 Gateway - the `wifisniff` module (see mod_wifisniff.h, PROTOCOL.md 18).
//
// Threads: the Wi-Fi driver's task calls onPkt() for every frame heard (promiscuous mode): it copies at
// most captureLen() bytes (a management frame up to 512, a control frame whole, of a data frame its header
// and the 8-byte LLC/SNAP - never a payload) into the lock-free FrameQueue and returns. The parse task
// ("gw_wsniff") drains it into the Db (core_wifisniffdb.h) and the pcap ring, accounts the listen time per
// channel and hops. Both tables live in PSRAM, sized per board (64 access points and 128 stations on the
// SLZB-06Mg26U). Lock order: the gateway lock, then g_dbMux; the parse task never takes the gateway lock.
// loop() (the main loop) switches promiscuous mode on and off by the Wi-Fi mode and what the radio does
// (net::radioState()), and turns the Db's alerts and presence changes into events.
//
// Entities (while the sniffer is on): wifisniff.aps (access points heard), wifisniff.stations (stations
// heard; their MACs and probe SSIDs only with "Send station MACs to ZIGMon"), wifisniff.busiest and
// wifisniff.quietest (channels), wifisniff.own_util (the own network's channel, %), wifisniff.alerts
// (security alerts since boot) - all "category":"diagnostic" - and with presence on one binary_sensor
// per tracked device (wifisniff.<id>, device_class presence). Alerts of level warn/crit go to ZIGMon as
// gateway events "wifi_alert" (PROTOCOL.md 18.4) when "Security alerts to ZIGMon" is on (default).
// Web calls (/api/m/wifisniff/x/...): status, aps, clients, channels, alerts, trust, clear. The pcap
// is a download ("what":"wifipcap", core_download.h: the admin password again, a one-time link).
//
// (PROTOCOL.md 18.5) Your network from ZIGMon (UniFi): POST /zigmon/v1/wifi-own (api_zigmon.cpp) hands the body to
// wifisniffOwnPush() - parsed outside the gateway lock, swapped in under g_dbMux. Kept in PSRAM only (an OwnNet, about
// 6 KB); a restart or an unpair forgets it and ZIGMon sends it again after the next hello. Only counts are logged.
#include "mod_wifisniff.h"

#include <Preferences.h>
#include <WiFi.h>
#include <ctype.h>
#include <math.h>
#include <sys/time.h>

#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "core_board.h"
#include "core_config.h"
#include "core_download.h"
#include "core_events.h"
#include "core_https.h"
#include "core_json.h"
#include "core_known.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_net.h"
#include "core_settings.h"
#include "core_sys.h"
#include "core_util.h"
#include "core_wifijam.h"
#if GW_WITH_EFR32
#include "core_efr32.h"
#endif
#include "core_wifimode.h"
#include "core_wifipcap.h"
#include "core_wifisniff.h"
#include "core_wifisniffdb.h"
#include "irrf_common.h"

namespace gw {
namespace {

using namespace wsniff;
using irrf::attrOut;
using irrf::entityOut;

const char* const MOD = "wifisniff";
const char* const NVS = "m_wifisniff";
const char* const E_APS = "wifisniff.aps";
const char* const E_STAS = "wifisniff.stations";
const char* const E_BUSY = "wifisniff.busiest";
const char* const E_QUIET = "wifisniff.quietest";
const char* const E_OWN = "wifisniff.own_util";
const char* const E_ALERTS = "wifisniff.alerts";
const uint32_t SENSOR_EVENT_S = 60;

enum HopMode : uint8_t { H_ALL = 0, H_LIST = 1, H_FIXED = 2 };
const char* hopName(uint8_t h) { return h == H_LIST ? "list" : h == H_FIXED ? "fixed" : "all"; }

// (1.3.0) the record as firmware before 16 watched SSIDs stored it (ver 1, four of them): read once, then written as ver 2
static const size_t V1_WATCH = 4;
struct SetV1 {
  uint8_t ver;
  uint8_t hop, fixed, region;
  uint16_t dwellMs;
  char channels[40];
  bool dataHeaders, alertsZigmon, eapolAlerts, shareMacs, showProbes, pcap, presence;
  uint16_t deauthTh, beaconTh, probeTh;
  uint32_t holdS;
  char watch[V1_WATCH][33];
  uint8_t trust[MAX_TRUST][6];
  uint8_t nTrust;
  char watchCh[40];
};

struct Set {
  uint8_t ver;                 // 2 (1: SetV1)
  uint8_t hop, fixed, region;  // region: 0 auto (the driver's country), else the highest channel (11, 13, 14)
  uint16_t dwellMs;
  char channels[40];
  bool dataHeaders, alertsZigmon, eapolAlerts, shareMacs, showProbes, pcap, presence;
  uint16_t deauthTh, beaconTh, probeTh;
  uint32_t holdS;
  char watch[MAX_WATCH][33];
  uint8_t trust[MAX_TRUST][6];
  uint8_t nTrust;
  char watchCh[40];
};

// (PROTOCOL.md 18.6) attacks on your network and jamming: their own record ("atk"), so the "cfg" record above keeps its
// size and version (a firmware before them reads it as it was; one after reads a missing "atk" as all off).
struct AtkSet {
  uint8_t ver;                 // 1
  bool ownAttacks;             // deauth against your access points, spoofed deauth (needs ZIGMon's description)
  uint16_t ownDeauthTh;        // frames / 10 s against one of your access points
  bool jam;                    // possible jamming on 2.4 GHz
  uint8_t jamRise;             // dB the noise floor rises
  uint8_t jamDrop;             // % the beacons fall
  uint16_t jamMinS;            // s before it is said
  uint16_t jamClearS;          // s clean before it is over
  uint8_t efrRise;             // dB the EFR32's quiet floor rises
};
AtkSet atkDefaults() {
  AtkSet a;
  memset(&a, 0, sizeof a);
  a.ver = 1;
  a.ownDeauthTh = 10;
  a.jamRise = 10;
  a.jamDrop = 80;
  a.jamMinS = 30;
  a.jamClearS = 60;
  a.efrRise = 10;
  return a;
}

Set defaults();
Set fromV1(const SetV1& o) {
  Set s = defaults();
  s.hop = o.hop; s.fixed = o.fixed; s.region = o.region; s.dwellMs = o.dwellMs;
  memcpy(s.channels, o.channels, sizeof s.channels);
  s.dataHeaders = o.dataHeaders; s.alertsZigmon = o.alertsZigmon; s.eapolAlerts = o.eapolAlerts; s.shareMacs = o.shareMacs;
  s.showProbes = o.showProbes; s.pcap = o.pcap; s.presence = o.presence;
  s.deauthTh = o.deauthTh; s.beaconTh = o.beaconTh; s.probeTh = o.probeTh; s.holdS = o.holdS;
  for (size_t i = 0; i < V1_WATCH; i++) memcpy(s.watch[i], o.watch[i], 33);
  memcpy(s.trust, o.trust, sizeof s.trust);
  s.nTrust = o.nTrust;
  memcpy(s.watchCh, o.watchCh, sizeof s.watchCh);
  return s;
}

Set defaults() {
  Set s;
  memset(&s, 0, sizeof s);
  s.ver = 2;
  s.hop = H_ALL;
  s.dwellMs = 250;
  copyStr(s.channels, sizeof s.channels, "1,6,11");
  s.fixed = 6;
  s.dataHeaders = true;
  s.alertsZigmon = true;
  s.eapolAlerts = true;
  s.showProbes = true;
  s.pcap = true;
  s.deauthTh = 30;
  s.beaconTh = 30;
  s.probeTh = 60;
  s.holdS = 300;
  return s;
}

// ---- shared with the driver's callback and the parse task ------------------------------------------------
FrameQueue g_q;
PcapRing g_ring;
// (1.3.0, RAM) in PSRAM, made on first use (was a static in internal RAM). (1.12.2) Tried again while it
// could not be made (a board without PSRAM, its heap short for a moment): the static before stayed null and
// the next call crashed - ZIGMon's description of your network reaches every gateway, the sniffer off or on.
Db* g_dbPtr = nullptr;
Db* sniffDbTry() {
  if (!g_dbPtr) g_dbPtr = bigNew<Db>();
  return g_dbPtr;
}
// only where sniffDbTry() said yes: the running sniffer (ensureAlloc), the guarded entry points below
Db& sniffDb() { return *g_dbPtr; }
Hopper g_hop;
SemaphoreHandle_t g_dbMux = nullptr;      // the Db and the hopper
SemaphoreHandle_t g_ringMux = nullptr;    // the pcap ring
TaskHandle_t g_task = nullptr;
volatile bool g_active = false;           // promiscuous mode on, the task works
volatile bool g_hopAllowed = false;       // the task may change channels (false: the station's channel)
volatile bool g_wantData = true;
volatile uint8_t g_curCh = 1;
volatile uint32_t g_frozenAt = 0;
uint8_t* g_qbuf = nullptr;
uint8_t* g_rbuf = nullptr;
Ap* g_aps = nullptr;
Station* g_stas = nullptr;
size_t g_maxAps = 0, g_maxStas = 0, g_qcap = 0, g_rcap = 0;
volatile uint32_t g_hops = 0;

struct DbLock {
  DbLock() { xSemaphoreTake(g_dbMux, portMAX_DELAY); }
  ~DbLock() { xSemaphoreGive(g_dbMux); }
};

// (PROTOCOL.md 18.5) your network from ZIGMon (UniFi), with g_dbMux: made on the first push, kept (PSRAM)
OwnNet* g_own = nullptr;
uint32_t g_ownAtMono = 0;      // monoS() when it came
uint32_t g_ownCleared = 0;     // alerts it cleared since then
const OwnNet* ownPtr() { return g_own && g_own->have() ? g_own : nullptr; }

void onPkt(void* buf, wifi_promiscuous_pkt_type_t type) {
  if (!g_active || type == WIFI_PKT_MISC) return;
  if (type == WIFI_PKT_DATA && !g_wantData) return;
  const wifi_promiscuous_pkt_t* p = (const wifi_promiscuous_pkt_t*)buf;
  uint32_t len = p->rx_ctrl.sig_len;
  if (len < 14) return;                     // 10-byte ACK/CTS + the FCS
  len -= 4;                                 // the FCS
  size_t n = captureLen(p->payload, len);
  if (!n) return;
  Meta m;
  m.ms = (uint32_t)millis();
  m.rssi = (int8_t)p->rx_ctrl.rssi;
  m.noise = (int8_t)p->rx_ctrl.noise_floor;
  m.channel = (uint8_t)p->rx_ctrl.channel;
#if CONFIG_SOC_WIFI_HE_SUPPORT
  // (1.7.0) a Wi-Fi 6 chip (the ESP32-C5): another rx_ctrl, with the frame's format in place of sig_mode
  // (11b/11g 0, HT 1, VHT 3, HE 4 - as sig_mode counts them, HE added); its MCS, width and GI are in the
  // HE-SIG fields this header does not carry, so they stay 0 (the rate is right for 11b/g)
  {
    unsigned f = p->rx_ctrl.cur_bb_format;
    m.sigMode = f <= 1 ? 0 : f == 2 ? 1 : f == 3 || f == 11 ? 3 : 4;
  }
  m.rate = (uint8_t)p->rx_ctrl.rate;
  m.mcs = 0;
  m.cwb = p->rx_ctrl.second != 0;
  m.sgi = false;
#else
  m.sigMode = (uint8_t)p->rx_ctrl.sig_mode;
  m.rate = (uint8_t)p->rx_ctrl.rate;
  m.mcs = (uint8_t)p->rx_ctrl.mcs;
  m.cwb = p->rx_ctrl.cwb != 0;
  m.sgi = p->rx_ctrl.sgi != 0;
#endif
  m.len = (uint16_t)len;
  g_q.push(m, p->payload, n);
}

void parseTask(void*) {
  static uint8_t f[MGMT_CAP];
  uint32_t lastAcc = 0, lastTick = 0;
  for (;;) {
    if (!g_active) {
      lastAcc = 0;
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    uint32_t now = (uint32_t)millis();
    uint8_t next = 0;
    bool move = false;
    {
      DbLock l;
      if (lastAcc) sniffDb().onListen(g_curCh, (now - lastAcc) * 1000u);
      lastAcc = now;
      if (g_hopAllowed) move = g_hop.due(now, &next);
    }
    if (move && next && esp_wifi_set_channel(next, WIFI_SECOND_CHAN_NONE) == ESP_OK) {
      g_curCh = next;
      g_hops = g_hops + 1;
    }
    Meta m;
    size_t n;
    int k = 0;
    while (k < 64 && g_active && (n = g_q.pop(&m, f, sizeof f)) > 0) {
      k++;
      struct timeval tv;
      gettimeofday(&tv, nullptr);
      uint32_t ago = (uint32_t)millis() - m.ms;
      int64_t us = (int64_t)tv.tv_sec * 1000000 + tv.tv_usec - (int64_t)ago * 1000;
      uint32_t unixS = clockSet() ? (uint32_t)(us / 1000000) : 0;
      {
        DbLock l;
        sniffDb().onFrame(m, f, n, monoS(), unixS);
      }
      if (g_rbuf && g_ring.enabled()) {
        xSemaphoreTake(g_ringMux, portMAX_DELAY);
        g_ring.append(m, f, n, (uint32_t)(us / 1000000), (uint32_t)(us % 1000000));
        xSemaphoreGive(g_ringMux);
      }
    }
    if (now - lastTick >= 1000) {
      lastTick = now;
      DbLock l;
      sniffDb().tick(monoS(), clockSet() ? nowUnix() : 0);
    }
    vTaskDelay(pdMS_TO_TICKS(k >= 64 ? 1 : 10));
  }
}

// ---- the pcap download (core_download.h) ---------------------------------------------------------------------
bool pcapOpen(char* name, size_t cap, uint32_t* len, String& err) {
  if (!g_rbuf || !g_ring.enabled()) { err = "the capture buffer is off (Settings: Keep frames for the pcap download)"; return false; }
  xSemaphoreTake(g_ringMux, portMAX_DELAY);
  g_ring.freeze(true);
  *len = (uint32_t)g_ring.size();
  size_t recs = g_ring.records();
  xSemaphoreGive(g_ringMux);
  g_frozenAt = monoS();
  if (!recs) { g_ring.freeze(false); err = "nothing captured yet"; return false; }
  char when[20] = "";
  if (clockSet()) {
    time_t t = (time_t)nowUnix();
    struct tm tmv;
    gmtime_r(&t, &tmv);
    // (1.12.0) not strftime(): on a classic ESP32 libc's strftime sits in IRAM (3 KB), which Bluetooth Classic needs
    snprintf(when, sizeof when, "-%04u%02u%02u-%02u%02u%02u", (unsigned)(tmv.tm_year + 1900) % 10000u,
             (unsigned)(tmv.tm_mon + 1) % 100u, (unsigned)tmv.tm_mday % 100u, (unsigned)tmv.tm_hour % 100u,
             (unsigned)tmv.tm_min % 100u, (unsigned)tmv.tm_sec % 100u);
  }
  snprintf(name, cap, "%s-wifi%s.pcap", config::net().hostname, when);
  return true;
}
size_t pcapRead(uint32_t off, uint8_t* buf, size_t n) { return g_ring.read(off, buf, n); }
void pcapClose() {
  g_ring.freeze(false);
  g_frozenAt = 0;
}
const download::Source PCAP_SRC = {"wifipcap", true, "application/vnd.tcpdump.pcap", pcapOpen, pcapRead, pcapClose};

// ---- helpers ---------------------------------------------------------------------------------------------------
void macOut(JsonObject o, const char* k, const uint8_t* m) {
  char s[18];
  macStr(m, s);
  o[k] = s;
}
bool isZero(const uint8_t* m) {
  for (int i = 0; i < 6; i++)
    if (m[i]) return false;
  return true;
}
float r1(float v) { return roundf(v * 10) / 10; }

class Sniff : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Wi-Fi sniffer"; }
  const char* version() const override { return "1.1.2"; }
  const char* icon() const override { return "wifi"; }
  const char* description() const override {
    return "The Wi-Fi radio as a monitor while Ethernet carries the network: access points, stations, channel load, "
           "attack alerts (deauth floods, evil twins), a pcap of headers.";
  }
  // its switch is the Wi-Fi mode "sniffer" (the Wi-Fi page): stored with the network settings
  bool enabled() const override { return config::net().sniffer; }
  bool ownsSwitch() const override { return true; }

  void begin() override {
    set_ = defaults();
    atk_ = atkDefaults();
    Preferences p;
    if (p.begin(NVS, true)) {
      Set s;
      size_t have = p.getBytesLength("cfg");
      if (have == sizeof s && p.getBytes("cfg", &s, sizeof s) == sizeof s && s.ver == 2) {
        set_ = s;
      } else if (have == sizeof(SetV1)) {   // (1.3.0) four watched SSIDs before: kept, the rest as it was
        SetV1 o;
        if (p.getBytes("cfg", &o, sizeof o) == sizeof o && o.ver == 1) set_ = fromV1(o);
      }
      AtkSet a;
      if (p.getBytesLength("atk") == sizeof a && p.getBytes("atk", &a, sizeof a) == sizeof a && a.ver == 1) atk_ = a;
      size_t n = p.getBytesLength("trk") / sizeof(Track);
      if (n > MAX_TRACK) n = 0;
      if (n) p.getBytes("trk", tracks_, n * sizeof(Track));
      nTracks_ = n;
      p.end();
    }
    for (size_t i = 0; i < nTracks_; i++) tracks_[i].used = true;
    if (!g_dbMux) g_dbMux = xSemaphoreCreateMutex();
    if (!g_ringMux) g_ringMux = xSemaphoreCreateMutex();
    download::addSource(&PCAP_SRC);
  }

  // ---- running -------------------------------------------------------------------------------------------------
  void loop() override {
    uint32_t now = (uint32_t)millis();
    if (now - lastLoop_ < 200) return;
    lastLoop_ = now;
    bool on, emitAll = false;
    uint8_t r;
    {
      Guard g;
      on = enabled();
      r = net::radioState();
      bool want = on && (r == wifimode::R_SNIFF_HOP || r == wifimode::R_SNIFF_SAME);
      if (want && !g_active) {
        activate(r);
      } else if (!want && g_active) {
        deactivate();
      } else if (want && r != radio_) {
        reconfigure(r);
      }
      if (want && r == wifimode::R_SNIFF_SAME) g_curCh = (uint8_t)WiFi.channel();
      if (!on && allocated_) release();
      if (on != described_) emitAll = true;
    }
    if (emitAll) {
      Guard g;
      announce(on);
    }
    // a pcap link offered but never fetched
    if (g_frozenAt && monoS() - g_frozenAt > 600) pcapClose();
    if (!g_active || now - lastSec_ < 1000) return;
    lastSec_ = now;
    feedEfr();
    publish();
  }

  // ---- entities ------------------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    if (!enabled()) return;
    sensor(out, E_APS, "Wi-Fi access points seen", nullptr, [](JsonArray a) {
      attrOut(a, "hidden", "Hidden networks", "number", nullptr);
      attrOut(a, "open", "Open networks", "number", nullptr);
      attrOut(a, "wpa3", "WPA3 networks", "number", nullptr);
    });
    sensor(out, E_STAS, "Wi-Fi stations seen", nullptr, [this](JsonArray a) {
      attrOut(a, "randomised", "Randomised addresses", "number", nullptr);
      if (set_.shareMacs) {
        attrOut(a, "macs", "Station addresses", "text", nullptr);
        attrOut(a, "probes", "Networks searched for", "text", nullptr);
      }
    });
    sensor(out, E_BUSY, "Busiest Wi-Fi channel", nullptr, [](JsonArray a) { attrOut(a, "util", "Utilisation", "number", "%"); });
    sensor(out, E_QUIET, "Quietest Wi-Fi channel", nullptr, [](JsonArray a) { attrOut(a, "util", "Utilisation", "number", "%"); });
    sensor(out, E_OWN, "Own Wi-Fi channel utilisation", "%", [](JsonArray a) { attrOut(a, "channel", "Channel", "number", nullptr); });
    sensor(out, E_ALERTS, "Wi-Fi security alerts", nullptr, [](JsonArray a) {
      attrOut(a, "last_kind", "Last alert", "text", nullptr);
      attrOut(a, "last_text", "What happened", "text", nullptr);
      attrOut(a, "last_at", "When", "number", nullptr);
    });
    if (!set_.presence) return;
    for (size_t i = 0; i < nTracks_; i++) {
      char eid[40];
      snprintf(eid, sizeof eid, "%s.%s", MOD, tracks_[i].id);
      JsonObject e = entityOut(out, eid, MOD, "binary_sensor", tracks_[i].name);
      e["device_class"] = "presence";
      char tag[24], m[18];
      macStr(tracks_[i].mac, m);
      snprintf(tag, sizeof tag, "wifi:%s", m);
      e["tag"] = tag;
      e["actions"].to<JsonArray>();
      JsonArray at = e["attrs"].to<JsonArray>();
      attrOut(at, "rssi", "Signal", "number", "dBm");
      attrOut(at, "last_seen", "Last seen", "number", "s");
      e["confirm"].to<JsonArray>();
    }
  }

  void state(JsonObject out) override {
    if (!enabled() || !sniffDbTry()) return;
    const char* ids[] = {E_APS, E_STAS, E_BUSY, E_QUIET, E_OWN, E_ALERTS};
    for (const char* id : ids) fill(id, out[id].to<JsonObject>());
    if (set_.presence)
      for (size_t i = 0; i < nTracks_; i++) {
        char eid[40];
        snprintf(eid, sizeof eid, "%s.%s", MOD, tracks_[i].id);
        fill(eid, out[eid].to<JsonObject>());
      }
  }
  bool stateOf(const char* eid, JsonObject out) override {
    if (!enabled() || !known(eid) || !sniffDbTry()) return false;
    fill(eid, out);
    return true;
  }
  CommandResult command(const char* eid, const char*, JsonObjectConst) override {
    if (!enabled() || !known(eid)) return CommandResult::fail(404, "unknown entity");
    return CommandResult::fail(400, "a sensor has no actions");
  }

  void overview(JsonObject out) override {
    char chip[80];
    chipText(chip, sizeof chip);
    char t[140];
    if (!g_active || !g_dbPtr) {
      snprintf(t, sizeof t, "%s", chip);
      out["level"] = "info";
    } else {
      DbLock l;
      snprintf(t, sizeof t, "%s: %u access points, %u stations", chip, (unsigned)sniffDb().apCount(), (unsigned)sniffDb().stationCount());
      const Alert* a = sniffDb().alert(0);
      bool recent = a && monoS() - a->mono < 600 && strcmp(alertLevel(a->kind), "info") != 0;
      out["level"] = recent ? (strcmp(alertLevel(a->kind), "crit") == 0 ? "crit" : "warn") : "ok";
    }
    out["text"] = t;
  }

  // ---- settings ------------------------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    boolF(f, "enabled", "Sniffer (Wi-Fi mode)", "On: the Wi-Fi mode is Sniffer (the Wi-Fi page). It needs Ethernet carrying the network "
          "(then it hops the channels), or Wi-Fi connected (then it listens on that channel only).");
    JsonObject h = field(f, "hop", "Channels", "select", "All channels of the region, a list, or one fixed channel.");
    JsonArray ho = h["options"].to<JsonArray>();
    irrf::optionOut(ho, "all", "All (hop)");
    irrf::optionOut(ho, "list", "A list (hop)");
    irrf::optionOut(ho, "fixed", "One fixed channel");
    textF(f, "channels", "Channel list", 39, "With Channels = a list: e.g. 1,6,11 or 1-13.");
    numF(f, "fixed_channel", "Fixed channel", 1, 14, nullptr, "With Channels = one fixed channel.");
    numF(f, "dwell_ms", "Time per channel", 100, 2000, "ms", "How long each channel is listened to while hopping.");
    JsonObject rg = field(f, "region", "Region", "select", "Which channels exist: from the Wi-Fi driver's country, or set here.");
    JsonArray ro = rg["options"].to<JsonArray>();
    irrf::optionOut(ro, "auto", "Automatic");
    irrf::optionOut(ro, "11", "1-11 (US, CA)");
    irrf::optionOut(ro, "13", "1-13 (EU, most)");
    irrf::optionOut(ro, "14", "1-14 (JP)");
    boolF(f, "data_headers", "Data frame headers", "Count data frames (their 802.11 headers only, never a payload): stations, "
          "volume, EAPOL handshakes. Off: management and control frames only.");
    textF(f, "watch_ssids", "Your networks (SSIDs)", 560, "Comma-separated, up to 16. An access point with one of these names "
          "that is not trusted raises an evil twin alert. Empty: the gateway's own Wi-Fi, and the SSIDs of your network when ZIGMon "
          "sends it (UniFi); a list here wins over ZIGMon's.");
    textF(f, "trusted_bssids", "Trusted access points", 300, "Comma-separated BSSIDs (MAC addresses) of your own access points. "
          "Empty: those heard in the first 10 minutes are learned.");
    textF(f, "watch_channels", "Watched channels", 39, "A new access point on these channels raises an alert, e.g. 6 or 1,6,11. Empty: none.");
    numF(f, "deauth_threshold", "Deauthentication flood from", 5, 1000, "frames/10 s", "Deauthentication or disassociation frames "
         "from one transmitter in 10 s.");
    numF(f, "beacon_threshold", "Beacon flood from", 5, 1000, "new APs/10 s", "New access points in 10 s.");
    numF(f, "probe_threshold", "Probe flood from", 10, 2000, "requests/10 s", "Probe requests from one address in 10 s.");
    numF(f, "alert_hold", "The same alert again after", 30, 86400, "s", "Per kind and address.");
    boolF(f, "attack_alerts", "Attacks on your network", "Off by default. Needs your network from ZIGMon (UniFi). A "
          "deauthentication or disassociation storm against one of your access points (broadcast to every station, or targeted "
          "at one), and frames that claim to come from your access point but cannot be its own (heard on another channel, or "
          "with sequence numbers far from its own): critical alerts.");
    numF(f, "own_deauth_threshold", "Attack on your network from", 3, 500, "frames/10 s", "Deauthentication or disassociation "
         "frames against one of your access points in 10 s. A station leaving sends one or two.");
    boolF(f, "jam_detect", "Possible jamming on 2.4 GHz", "Off by default. Beacons lost and the noise floor raised across the "
          "band (hopping: on most channels; with an EFR32 whose spectrum runs, its sweeps too), for longer than the time below: "
          "a critical alert, and a warning when it is over. A microwave oven (a few channels) or an access point restarting "
          "(one channel) is not the whole band. The first minutes after switching on learn what is normal.");
    numF(f, "jam_min_s", "Jamming said after", 10, 600, "s", "Shorter bursts are ignored.");
    numF(f, "jam_clear_s", "Jamming over after", 30, 3600, "s", "Clean this long before it is said to be over.");
    numF(f, "jam_noise_rise", "Noise floor rise", 5, 40, "dB", "Above what each channel normally reads.");
    numF(f, "jam_beacon_drop", "Beacons lost", 50, 100, "%", "Fewer beacons than each channel normally carries.");
    numF(f, "jam_efr_rise", "EFR32 band rise", 5, 40, "dB", "The EFR32 spectrum's quietest Zigbee channels above normal "
         "(gateways with an EFR32, its spectrum on).");
    boolF(f, "alerts_zigmon", "Security alerts to ZIGMon", "Warnings and critical alerts as ZIGMon security events.");
    boolF(f, "eapol_alerts", "Note WPA handshakes", "An info line when a WPA handshake (EAPOL) is seen. Counted only: never its key data.");
    boolF(f, "share_macs", "Send station MACs to ZIGMon", "Off (default): ZIGMon gets counts only, never stations' addresses or the "
          "networks they search for.");
    boolF(f, "show_probes", "Show probe requests", "The networks each station searches for, on this page.");
    boolF(f, "pcap", "Keep frames for the pcap download", "Management and control frames, data frames' headers only, in a ring "
          "of PSRAM; the oldest go first.");
    boolF(f, "presence", "Presence by Wi-Fi", "Here / away for the devices below, by their MAC address. Phones and laptops "
          "randomise their address: this works for fixed devices (a TV, a printer, a console).");
    JsonObject l = f.add<JsonObject>();
    l["key"] = "tracked"; l["label"] = "Tracked devices"; l["type"] = "objects"; l["item_label"] = "device";
    l["max_items"] = MAX_TRACK; l["can_add"] = true; l["web"] = false;
    l["help"] = "Name, MAC address and away after (minutes, 1-120). The id is the entity's (wifisniff.<id>).";
    JsonArray it = l["fields"].to<JsonArray>();
    textF(it, "name", "Name", 32, nullptr);
    textF(it, "mac", "MAC address", 17, nullptr);
    numF(it, "away", "Away after", 1, 120, "min", nullptr);
    JsonObject idf = textF(it, "id", "ID", 20, nullptr);
    idf["readonly"] = true;
    s["eth_board"] = board::current().ethernet;
  }

  void settingsGet(JsonObject v) override {
    v["enabled"] = enabled();
    v["hop"] = hopName(set_.hop);
    v["channels"] = set_.channels;
    v["fixed_channel"] = set_.fixed;
    v["dwell_ms"] = set_.dwellMs;
    char rg[6];
    snprintf(rg, sizeof rg, "%u", (unsigned)set_.region);
    v["region"] = set_.region ? rg : "auto";
    v["data_headers"] = set_.dataHeaders;
    String w;
    for (size_t i = 0; i < MAX_WATCH; i++)
      if (set_.watch[i][0]) { if (w.length()) w += ", "; w += set_.watch[i]; }
    v["watch_ssids"] = w;
    String t;
    for (uint8_t i = 0; i < set_.nTrust; i++) {
      char m[18];
      macStr(set_.trust[i], m);
      if (t.length()) t += ", ";
      t += m;
    }
    v["trusted_bssids"] = t;
    v["watch_channels"] = set_.watchCh;
    v["deauth_threshold"] = set_.deauthTh;
    v["beacon_threshold"] = set_.beaconTh;
    v["probe_threshold"] = set_.probeTh;
    v["alert_hold"] = set_.holdS;
    v["attack_alerts"] = atk_.ownAttacks;
    v["own_deauth_threshold"] = atk_.ownDeauthTh;
    v["jam_detect"] = atk_.jam;
    v["jam_min_s"] = atk_.jamMinS;
    v["jam_clear_s"] = atk_.jamClearS;
    v["jam_noise_rise"] = atk_.jamRise;
    v["jam_beacon_drop"] = atk_.jamDrop;
    v["jam_efr_rise"] = atk_.efrRise;
    v["alerts_zigmon"] = set_.alertsZigmon;
    v["eapol_alerts"] = set_.eapolAlerts;
    v["share_macs"] = set_.shareMacs;
    v["show_probes"] = set_.showProbes;
    v["pcap"] = set_.pcap;
    v["presence"] = set_.presence;
    JsonArray tr = v["tracked"].to<JsonArray>();
    for (size_t i = 0; i < nTracks_; i++) {
      JsonObject o = tr.add<JsonObject>();
      o["name"] = tracks_[i].name;
      macOut(o, "mac", tracks_[i].mac);
      o["away"] = tracks_[i].awayS / 60;
      o["id"] = tracks_[i].id;
    }
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    Set s = set_;
    JsonVariantConst v;
    v = in["hop"];
    if (!v.isNull()) {
      const char* h = v.as<const char*>();
      if (!h || (strcmp(h, "all") && strcmp(h, "list") && strcmp(h, "fixed"))) { err = "hop: all, list or fixed"; return false; }
      s.hop = strcmp(h, "list") == 0 ? H_LIST : strcmp(h, "fixed") == 0 ? H_FIXED : H_ALL;
    }
    if (!txt(in, "channels", s.channels, sizeof s.channels, err)) return false;
    if (s.hop == H_LIST || !in["channels"].isNull()) {
      uint8_t ch[MAX_CH];
      if (!parseChannels(s.channels, 14, ch)) { err = "channels: e.g. 1,6,11 or 1-13 (1 to 14)"; return false; }
    }
    long n;
    if (!num(in, "fixed_channel", 1, 14, &n, err)) return false;
    if (!in["fixed_channel"].isNull()) s.fixed = (uint8_t)n;
    if (!num(in, "dwell_ms", 100, 2000, &n, err)) return false;
    if (!in["dwell_ms"].isNull()) s.dwellMs = (uint16_t)n;
    v = in["region"];
    if (!v.isNull()) {
      const char* rg = v.as<const char*>();
      if (rg && strcmp(rg, "auto") == 0) s.region = 0;
      else if (rg && (!strcmp(rg, "11") || !strcmp(rg, "13") || !strcmp(rg, "14"))) s.region = (uint8_t)atoi(rg);
      else { err = "region: auto, 11, 13 or 14"; return false; }
    }
    if (!flag(in, "data_headers", &s.dataHeaders, err) || !flag(in, "alerts_zigmon", &s.alertsZigmon, err) ||
        !flag(in, "eapol_alerts", &s.eapolAlerts, err) || !flag(in, "share_macs", &s.shareMacs, err) ||
        !flag(in, "show_probes", &s.showProbes, err) || !flag(in, "pcap", &s.pcap, err) || !flag(in, "presence", &s.presence, err))
      return false;
    v = in["watch_ssids"];
    if (!v.isNull()) {
      const char* w = v.as<const char*>();
      if (!w || strlen(w) > 560) { err = "watch_ssids: up to 16 names, comma-separated"; return false; }
      memset(s.watch, 0, sizeof s.watch);
      size_t k = 0;
      String cur;
      for (const char* p = w;; p++) {
        if (*p == ',' || !*p) {
          cur.trim();
          if (cur.length()) {
            if (k >= MAX_WATCH || cur.length() > 32) { err = "watch_ssids: up to 16 names of up to 32 bytes"; return false; }
            copyStr(s.watch[k++], 33, cur.c_str());
          }
          cur = "";
          if (!*p) break;
        } else {
          cur += *p;
        }
      }
    }
    v = in["trusted_bssids"];
    if (!v.isNull()) {
      const char* w = v.as<const char*>();
      if (!w || strlen(w) > 300) { err = "trusted_bssids: MAC addresses, comma-separated"; return false; }
      memset(s.trust, 0, sizeof s.trust);
      s.nTrust = 0;
      char tok[24];
      size_t tl = 0;
      for (const char* p = w;; p++) {
        if (*p == ',' || *p == ' ' || !*p) {
          tok[tl] = 0;
          if (tl) {
            if (s.nTrust >= MAX_TRUST || !parseMac(tok, s.trust[s.nTrust])) {
              err = String("trusted_bssids: not a MAC address (or more than 16): ") + tok;
              return false;
            }
            s.nTrust++;
          }
          tl = 0;
          if (!*p) break;
        } else if (tl < sizeof tok - 1) {
          tok[tl++] = *p;
        }
      }
    }
    if (!txt(in, "watch_channels", s.watchCh, sizeof s.watchCh, err)) return false;
    if (s.watchCh[0]) {
      uint8_t ch[MAX_CH];
      if (!parseChannels(s.watchCh, 14, ch)) { err = "watch_channels: e.g. 6 or 1,6,11"; return false; }
    }
    if (!num(in, "deauth_threshold", 5, 1000, &n, err)) return false;
    if (!in["deauth_threshold"].isNull()) s.deauthTh = (uint16_t)n;
    if (!num(in, "beacon_threshold", 5, 1000, &n, err)) return false;
    if (!in["beacon_threshold"].isNull()) s.beaconTh = (uint16_t)n;
    if (!num(in, "probe_threshold", 10, 2000, &n, err)) return false;
    if (!in["probe_threshold"].isNull()) s.probeTh = (uint16_t)n;
    if (!num(in, "alert_hold", 30, 86400, &n, err)) return false;
    if (!in["alert_hold"].isNull()) s.holdS = (uint32_t)n;
    // (18.6)
    AtkSet a = atk_;
    if (!flag(in, "attack_alerts", &a.ownAttacks, err) || !flag(in, "jam_detect", &a.jam, err)) return false;
    if (!num(in, "own_deauth_threshold", 3, 500, &n, err)) return false;
    if (!in["own_deauth_threshold"].isNull()) a.ownDeauthTh = (uint16_t)n;
    if (!num(in, "jam_min_s", 10, 600, &n, err)) return false;
    if (!in["jam_min_s"].isNull()) a.jamMinS = (uint16_t)n;
    if (!num(in, "jam_clear_s", 30, 3600, &n, err)) return false;
    if (!in["jam_clear_s"].isNull()) a.jamClearS = (uint16_t)n;
    if (!num(in, "jam_noise_rise", 5, 40, &n, err)) return false;
    if (!in["jam_noise_rise"].isNull()) a.jamRise = (uint8_t)n;
    if (!num(in, "jam_beacon_drop", 50, 100, &n, err)) return false;
    if (!in["jam_beacon_drop"].isNull()) a.jamDrop = (uint8_t)n;
    if (!num(in, "jam_efr_rise", 5, 40, &n, err)) return false;
    if (!in["jam_efr_rise"].isNull()) a.efrRise = (uint8_t)n;
    Track tr[MAX_TRACK];
    size_t nt = nTracks_;
    memcpy(tr, tracks_, sizeof tr);
    if (!in["tracked"].isNull() && !readTracks(in["tracked"], tr, &nt, err)) return false;
    // the switch last: the Wi-Fi mode, by its own rules
    v = in["enabled"];
    if (!v.isNull() && !v.is<bool>()) { err = "enabled: true or false"; return false; }
    if (!v.isNull() && v.as<bool>() != enabled()) {
      int st = settings::wifiModeSet(v.as<bool>() ? "sniffer" : "client", "Wi-Fi sniffer", err);
      if (st) return false;
    }
    bool sharedChanged = s.shareMacs != set_.shareMacs || s.presence != set_.presence || nt != nTracks_ ||
                         memcmp(tr, tracks_, sizeof(Track) * nt) != 0;
    if (!store(s, tr, nt) || (memcmp(&a, &atk_, sizeof a) != 0 && !storeAtk(a))) {
      err = "the settings could not be stored (NVS full or out of memory): nothing changed, try again";
      LOGE(MOD, "settings not stored: NVS refused");
      return false;
    }
    set_ = s;
    atk_ = a;
    memcpy(tracks_, tr, sizeof tracks_);
    nTracks_ = nt;
    if (g_active) {
      DbLock l;
      applyConfig();
      configureHop(radio_);
    }
    if (sharedChanged && described_) announce(true);
    return true;
  }

  // ---- web calls -------------------------------------------------------------------------------------------------
  int webCall(const char* call, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!sniffDbTry()) {   // (1.12.2) the page asks while its table cannot be made
      err = "not enough memory for the sniffer's table (internal RAM)";
      return 503;
    }
    if (strcmp(call, "status") == 0) { status(out); return 200; }
    // (1.3.5) your network from ZIGMon (UniFi) whole, for Settings' "Fill in from UniFi": its SSIDs, its access points,
    // the BSSIDs of yours heard here (the strongest first) and the 2.4 GHz channels in use - this page only
    if (strcmp(call, "own") == 0) {
      DbLock l;
      const OwnNet* n = ownPtr();
      out["have"] = n != nullptr;
      if (!n) return 200;
      out["ago"] = monoS() - g_ownAtMono;
      JsonArray ss = out["ssids"].to<JsonArray>();
      for (size_t i = 0; i < n->ssidCount(); i++) {
        const OwnSsid* s = n->ssid(i);
        if (s && s->ssid[0]) ss.add(s->ssid);
      }
      JsonArray aa = out["aps"].to<JsonArray>();
      for (size_t i = 0; i < n->apCount(); i++) {
        const OwnAp* a = n->ap(i);
        if (!a) continue;
        JsonObject o = aa.add<JsonObject>();
        o["name"] = a->name;
        macOut(o, "mac", a->mac);
      }
      struct Heard { uint8_t b[6]; int16_t rssi; };
      static Heard heard[64];
      size_t nh = 0;
      if (g_aps) {
        size_t cap;
        const Ap* ap = sniffDb().aps(&cap);
        for (size_t i = 0; i < cap && nh < 64; i++)
          if (ap[i].used && ap[i].own) { memcpy(heard[nh].b, ap[i].bssid, 6); heard[nh].rssi = ap[i].rssi16; nh++; }
      }
      for (size_t i = 1; i < nh; i++)
        for (size_t j = i; j > 0 && heard[j].rssi > heard[j - 1].rssi; j--) { Heard t = heard[j]; heard[j] = heard[j - 1]; heard[j - 1] = t; }
      JsonArray hb = out["heard"].to<JsonArray>();
      for (size_t i = 0; i < nh; i++) {
        char t[18];
        snprintf(t, sizeof t, "%02X:%02X:%02X:%02X:%02X:%02X", heard[i].b[0], heard[i].b[1], heard[i].b[2], heard[i].b[3], heard[i].b[4], heard[i].b[5]);
        hb.add(t);
      }
      JsonArray ch = out["channels"].to<JsonArray>();
      for (uint8_t c = 1; c <= 14; c++)
        if (n->channels24() & (1u << c)) ch.add(c);
      return 200;
    }
    // (1.3.5) "Ask ZIGMon now": the gateway's event asks ZIGMon to read the controller and send your network again
    if (strcmp(call, "own_refresh") == 0 && post) {
      events::emitGateway("wifi_own_wanted", "{}");
      LOGI(MOD, "your network from ZIGMon: asked ZIGMon to send it again");
      out["asked"] = true;
      return 200;
    }
    if (!g_aps) {
      if (strcmp(call, "aps") == 0 || strcmp(call, "clients") == 0 || strcmp(call, "channels") == 0 || strcmp(call, "alerts") == 0) {
        out["running"] = false;
        out["items"].to<JsonArray>();
        return 200;
      }
    }
    if (strcmp(call, "aps") == 0) { DbLock l; apsOut(out); return 200; }
    if (strcmp(call, "clients") == 0) { DbLock l; clientsOut(out); return 200; }
    if (strcmp(call, "channels") == 0) { DbLock l; channelsOut(out); return 200; }
    if (strcmp(call, "alerts") == 0) { DbLock l; alertsOut(out); return 200; }
    if (strcmp(call, "clear_alerts") == 0 && post) {   // (1.5.5) the Alerts card's Clear
      size_t n = 0;
      if (g_aps) { DbLock l; n = sniffDb().forgetAlerts(); }
      LOGI(MOD, "%u alert(s) cleared on the web page", (unsigned)n);
      out["cleared"] = (uint32_t)n;
      return 200;
    }
    if (strcmp(call, "clear") == 0 && post) {
      if (g_aps) {
        DbLock l;
        sniffDb().clear();
        sniffDb().started(monoS());
      }
      if (g_rbuf) {
        xSemaphoreTake(g_ringMux, portMAX_DELAY);
        if (!g_ring.frozen()) g_ring.clear();
        xSemaphoreGive(g_ringMux);
      }
      return 200;
    }
    if (strcmp(call, "trust") == 0 && post) {
      uint8_t b[6];
      const char* bs = in["bssid"] | "";
      bool on = in["trusted"] | true;
      if (!parseMac(bs, b)) { err = "bssid: a MAC address"; return 400; }
      int at = -1;
      for (uint8_t i = 0; i < set_.nTrust; i++)
        if (memcmp(set_.trust[i], b, 6) == 0) at = i;
      if (on && at < 0) {
        if (set_.nTrust >= MAX_TRUST) { err = "16 trusted access points at most"; return 409; }
        memcpy(set_.trust[set_.nTrust++], b, 6);
      } else if (!on && at >= 0) {
        memmove(set_.trust[at], set_.trust[at + 1], (size_t)(set_.nTrust - at - 1) * 6);
        set_.nTrust--;
      }
      save();
      if (g_aps) { DbLock l; applyConfig(); }
      out["trusted"] = on;
      return 200;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI -------------------------------------------------------------------------------------------------------
  void cliHelp(Print& out) override {
    out.println("  wifisniff                    the sniffer's state; wifisniff aps | stations | channels | alerts");
    out.println("  wifisniff on|off             the Wi-Fi mode sniffer / client (= wifi mode ...)");
  }
  bool cliCommand(Print& out, int argc, char** argv) override {
    const char* sub = argc >= 2 ? argv[1] : "";
    if (!sniffDbTry()) {   // (1.12.2)
      out.println("not enough memory for the sniffer's table (internal RAM)");
      return true;
    }
    Guard g;
    if (!*sub) {
      JsonDocument d(jsonAlloc());
      status(d.to<JsonObject>());
      out.printf("  %s\n  frames %lu, dropped %lu, %u access points, %u stations, %lu alerts\n", (const char*)(d["chip"] | ""),
                 (unsigned long)(d["frames"] | 0), (unsigned long)(d["dropped"] | 0), (unsigned)(d["aps"] | 0),
                 (unsigned)(d["stations"] | 0), (unsigned long)(d["alerts"] | 0));
      return true;
    }
    if (!strcmp(sub, "on") || !strcmp(sub, "off")) {
      String err;
      int st = settings::wifiModeSet(!strcmp(sub, "on") ? "sniffer" : "client", "CLI", err);
      out.println(st ? ("refused: " + err).c_str() : "ok");
      return true;
    }
    if (!g_aps) { out.println("  the sniffer is not running"); return true; }
    DbLock l;
    size_t cap;
    if (!strcmp(sub, "aps")) {
      const Ap* a = sniffDb().aps(&cap);
      for (size_t i = 0; i < cap; i++) {
        if (!a[i].used) continue;
        char m[18];
        macStr(a[i].bssid, m);
        out.printf("  %s  ch %2u  %4d dBm  %-9s %s%s\n", m, (unsigned)a[i].info.channel, a[i].rssi16 / 16, secName(a[i].info.sec),
                   a[i].info.hidden && !a[i].revealed ? "(hidden)" : a[i].info.ssid,
                   a[i].own ? "  [yours, UniFi]" : a[i].trusted ? "  [trusted]" : "");
      }
      return true;
    }
    if (!strcmp(sub, "stations")) {
      const Station* s = sniffDb().stations(&cap);
      for (size_t i = 0; i < cap; i++) {
        if (!s[i].used) continue;
        char m[18], b[18];
        macStr(s[i].mac, m);
        macStr(s[i].bssid, b);
        out.printf("  %s%s  %4d dBm  %lu frames  %s\n", m, isRandomised(s[i].mac) ? "*" : " ", s[i].rssi16 / 16,
                   (unsigned long)s[i].frames, isZero(s[i].bssid) ? "not associated" : b);
      }
      return true;
    }
    if (!strcmp(sub, "channels")) {
      for (uint8_t c = 1; c <= maxCh(); c++) {
        const Channel& ch = sniffDb().channel(c);
        out.printf("  ch %2u  %5.1f %%  %6.1f frames/s  noise %.0f dBm\n", (unsigned)c, (double)ch.util, (double)ch.fps, (double)sniffDb().noise(c));
      }
      out.printf("  quietest for a new network: %u\n", (unsigned)sniffDb().recommend(maxCh()));
      return true;
    }
    if (!strcmp(sub, "alerts")) {
      for (size_t i = 0; i < sniffDb().alertCount(); i++) {
        char t[200];
        alertText(*sniffDb().alert(i), t, sizeof t);
        out.printf("  [%s] %s\n", alertLevel(sniffDb().alert(i)->kind), t);
      }
      return true;
    }
    return false;
  }

 private:
  Set set_;
  Track tracks_[MAX_TRACK] = {};
  size_t nTracks_ = 0;
  bool allocated_ = false, described_ = false;
  uint8_t radio_ = wifimode::R_CLIENT;
  uint32_t lastLoop_ = 0, lastSec_ = 0, lastSensors_ = 0;
  uint32_t ramRefusedAt_ = 0;   // (1.3.0, RAM) millis(): the sniffer did not fit
  uint32_t alertsSent_ = 0, alertsTotal_ = 0;
  AtkSet atk_ = atkDefaults();   // (18.6)
  uint32_t efrSweeps_ = 0;

  // ---- start and stop ----
  bool ensureAlloc() {
    if (allocated_) return true;
    if (!sniffDbTry()) return false;   // (1.12.2) its table first: nothing runs without it
    const board::Profile& p = board::current();
    if (p.smallPsram) { g_maxAps = 64; g_maxStas = 128; g_qcap = 32 * 1024; g_rcap = 256 * 1024; }
    else if (havePsram()) { g_maxAps = 192; g_maxStas = 384; g_qcap = 64 * 1024; g_rcap = 1024 * 1024; }
    else { g_maxAps = 32; g_maxStas = 48; g_qcap = 12 * 1024; g_rcap = 0; }
    g_aps = (Ap*)bigAlloc(sizeof(Ap) * g_maxAps);
    g_stas = (Station*)bigAlloc(sizeof(Station) * g_maxStas);
    g_qbuf = (uint8_t*)bigAlloc(g_qcap);
    if (set_.pcap && g_rcap) g_rbuf = (uint8_t*)bigAlloc(g_rcap);
    if (!g_aps || !g_stas || !g_qbuf) {
      LOGE(MOD, "no memory for the sniffer's tables");
      release();
      return false;
    }
    g_q.init(g_qbuf, g_qcap);
    {
      xSemaphoreTake(g_ringMux, portMAX_DELAY);
      g_ring.init(g_rbuf, g_rbuf ? g_rcap : 0);
      xSemaphoreGive(g_ringMux);
    }
    {
      DbLock l;
      sniffDb().init(g_aps, g_maxAps, g_stas, g_maxStas, dbConfig());
      sniffDb().setTracks(tracks_, nTracks_);
    }
    if (!g_task && xTaskCreatePinnedToCore(parseTask, "gw_wsniff", 5120, nullptr, 2, &g_task, 1) != pdPASS) {
      LOGE(MOD, "the parse task did not start");
      g_task = nullptr;
      release();
      return false;
    }
    allocated_ = true;
    LOGI(MOD, "tables: %u access points, %u stations (%u KB), queue %u KB, pcap %u KB", (unsigned)g_maxAps, (unsigned)g_maxStas,
         (unsigned)((sizeof(Ap) * g_maxAps + sizeof(Station) * g_maxStas) / 1024), (unsigned)(g_qcap / 1024),
         (unsigned)(g_rbuf ? g_rcap / 1024 : 0));
    return true;
  }

  void release() {
    if (g_active) {
      deactivate();
      vTaskDelay(pdMS_TO_TICKS(50));   // a callback or the parse task still in its last frame
    }
    if (g_frozenAt) return;   // a download reads the ring: later
    {
      DbLock l;
      sniffDb().init(nullptr, 0, nullptr, 0, dbConfig());
    }
    xSemaphoreTake(g_ringMux, portMAX_DELAY);
    g_ring.init(nullptr, 0);
    xSemaphoreGive(g_ringMux);
    g_q.init(nullptr, 0);
    if (g_aps) bigFree(g_aps);
    if (g_stas) bigFree(g_stas);
    if (g_qbuf) bigFree(g_qbuf);
    if (g_rbuf) bigFree(g_rbuf);
    g_aps = nullptr;
    g_stas = nullptr;
    g_qbuf = g_rbuf = nullptr;
    allocated_ = false;
  }

  bool activate(uint8_t r) {
    // (1.3.0, RAM) not into the last of internal RAM (NimBLE, Ethernet and a TLS session need it too): looked at
    // again every minute while refused (the System page's banner and the log say why)
    uint32_t before = mem::costBefore();
    if (!allocated_) {
      uint32_t now = (uint32_t)millis();
      if (ramRefusedAt_ && now - ramRefusedAt_ < 60000) return false;
      char why[220];
      if (!mem::fits(memwatch::C_SNIFFER, 0, why, sizeof why)) {
        ramRefusedAt_ = now ? now : 1;
        return false;
      }
      ramRefusedAt_ = 0;
    }
    if (!ensureAlloc()) return false;
    {
      DbLock l;
      sniffDb().started(monoS());
      uint8_t own[6];
      if (net::ownBssid(own)) sniffDb().trustOwn(own);
      applyConfig();
      configureHop(r);
    }
    wifi_promiscuous_filter_t flt;
    flt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_CTRL | WIFI_PROMIS_FILTER_MASK_DATA;
    esp_wifi_set_promiscuous_filter(&flt);
    wifi_promiscuous_filter_t cf;
    cf.filter_mask = WIFI_PROMIS_CTRL_FILTER_MASK_ALL;
    esp_wifi_set_promiscuous_ctrl_filter(&cf);
    esp_wifi_set_promiscuous_rx_cb(onPkt);
    if (esp_wifi_set_promiscuous(true) != ESP_OK) {
      LOGE(MOD, "promiscuous mode refused by the Wi-Fi driver");
      return false;
    }
    g_wantData = set_.dataHeaders;
    g_active = true;
    radio_ = r;
    char chip[80];
    chipText(chip, sizeof chip);
    LOGI(MOD, "listening: %s", chip);
    mem::costAfter(memwatch::C_SNIFFER, before);
    return true;
  }

  void deactivate() {
    g_active = false;
    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(nullptr);
    radio_ = wifimode::R_CLIENT;
    LOGI(MOD, "stopped listening");
  }

  void reconfigure(uint8_t r) {
    DbLock l;
    configureHop(r);
    radio_ = r;
  }

  uint8_t maxCh() const {
    if (set_.region) return set_.region;
    wifi_country_t c;
    memset(&c, 0, sizeof c);
    if (esp_wifi_get_country(&c) == ESP_OK && c.nchan) {
      int last = c.schan + c.nchan - 1;
      return (uint8_t)(last < 11 ? 11 : last > 14 ? 14 : last);
    }
    return 13;
  }

  // with g_dbMux
  void configureHop(uint8_t r) {
    if (r == wifimode::R_SNIFF_SAME) {   // the station's channel only: never moved
      uint8_t ch = (uint8_t)WiFi.channel();
      g_hop.configure(&ch, 1, set_.dwellMs, ch);
      g_hopAllowed = false;
      g_curCh = ch;
      return;
    }
    uint8_t ch[MAX_CH];
    size_t n = 0;
    uint8_t mc = maxCh();
    if (set_.hop == H_LIST) n = parseChannels(set_.channels, mc, ch);
    if (set_.hop == H_ALL || !n)
      for (uint8_t c = 1; c <= mc; c++) ch[n++] = c;
    g_hop.configure(ch, n, set_.dwellMs, set_.hop == H_FIXED ? (set_.fixed <= mc ? set_.fixed : mc) : 0);
    g_hopAllowed = true;
    g_wantData = set_.dataHeaders;
    sniffDb().setJam(jamConfig());           // (18.6) its window follows the hop cycle
  }

  // (18.6) with g_dbMux: the jamming detector's configuration; its window two hop cycles (5..90 s)
  JamConfig jamConfig() const {
    JamConfig j;
    j.on = atk_.jam;
    j.noiseRiseDb = atk_.jamRise;
    j.beaconDropPct = atk_.jamDrop;
    j.minS = atk_.jamMinS;
    j.clearS = atk_.jamClearS;
    j.efrRiseDb = atk_.efrRise;
    uint32_t cycle = g_hop.hopping() ? (uint32_t)g_hop.count() * g_hop.dwellMs() : 1000;
    uint32_t w = 2 * cycle / 1000 + 2;
    j.windowS = (uint16_t)(w < 5 ? 5 : w > 90 ? 90 : w);
    j.oneChannel = !g_hop.hopping();
    return j;
  }

  // (18.6) once a second while it listens: a new EFR32 sweep's quiet floor to the jamming detector (only with it on,
  // and an EFR32 that runs; a copy of one number under the EFR32's lock - nothing waits on the radio)
  void feedEfr() {
#if GW_WITH_EFR32
    if (!atk_.jam || !efr32::available() || !efr32::running()) return;
    int8_t f;
    uint32_t n;
    if (!efr32::quietFloor(&f, &n) || n == efrSweeps_) return;
    efrSweeps_ = n;
    DbLock l;
    sniffDb().onEfrFloor(f, monoS());
#endif
  }

  Config dbConfig() const {
    Config c;
    c.deauthThreshold = set_.deauthTh;
    c.beaconFlood = set_.beaconTh;
    c.probeFlood = set_.probeTh;
    c.holdS = set_.holdS;
    c.alertEapol = set_.eapolAlerts;
    c.ownAttacks = atk_.ownAttacks;          // (18.6)
    c.ownDeauthThreshold = atk_.ownDeauthTh;
    size_t k = 0;
    for (size_t i = 0; i < MAX_WATCH; i++)
      if (set_.watch[i][0]) copyStr(c.watch[k++], 33, set_.watch[i]);
    c.watchOwn = k == 0;   // (18.5) no list of yours: the SSIDs ZIGMon sent (UniFi) are watched too
    if (!k && config::net().ssid[0]) copyStr(c.watch[0], 33, config::net().ssid);   // default: the gateway's own Wi-Fi
    memcpy(c.trust, set_.trust, sizeof c.trust);
    c.nTrust = set_.nTrust;
    uint8_t ch[MAX_CH];
    size_t n = set_.watchCh[0] ? parseChannels(set_.watchCh, 14, ch) : 0;
    for (size_t i = 0; i < n; i++) c.channelMask |= (uint16_t)(1u << ch[i]);
    return c;
  }
  // with g_dbMux
  void applyConfig() {
    if (!sniffDbTry()) return;   // (1.12.2) no table (no memory): set when the sniffer starts
    sniffDb().setConfig(dbConfig());
    sniffDb().setJam(jamConfig());           // (18.6)
    g_ownCleared += (uint32_t)sniffDb().setOwn(ownPtr());   // (18.5)
    sniffDb().setTracks(tracks_, nTracks_);
  }

 public:
  // (18.5) with g_dbMux: a new description came (or went) - the Db re-marks what it heard
  // (1.12.2) only into a table already made: a sniffer that is off takes no RAM for it (applyConfig() sets it on start)
  void ownChanged() {
    if (g_dbPtr) g_ownCleared += (uint32_t)sniffDb().setOwn(ownPtr());
  }
  void ownOutPublic(JsonObject w) { w["v"] = 1; ownOut(w); }
  bool manualWatch() const {
    for (size_t i = 0; i < MAX_WATCH; i++)
      if (set_.watch[i][0]) return true;
    return false;
  }

 private:

  void save() { store(set_, tracks_, nTracks_); }
  static bool storeAtk(const AtkSet& a) {   // (18.6)
    Preferences p;
    if (!p.begin(NVS, false)) return false;
    bool ok = p.putBytes("atk", &a, sizeof a) == sizeof a;
    p.end();
    return ok;
  }
  // Writes the settings and the tracked devices: false when NVS refused (full, or no memory to open it) - then
  // settingsSet() reports it instead of "Saved" and keeps what is stored (a restart would bring that back).
  static bool store(const Set& s, const Track* tr, size_t nt) {
    Preferences p;
    if (!p.begin(NVS, false)) return false;
    bool ok = p.putBytes("cfg", &s, sizeof s) == sizeof s;
    if (ok && nt) ok = p.putBytes("trk", tr, nt * sizeof(Track)) == nt * sizeof(Track);
    else if (ok && p.isKey("trk")) ok = p.remove("trk");
    p.end();
    return ok;
  }

  void chipText(char* out, size_t cap) const {
    uint8_t r = net::radioState();
    if (!enabled()) { wifimode::chip(r, 0, 0, 0, 0, 0, out, cap); return; }
    wifimode::chip(r, g_hop.at(0), g_hop.at(g_hop.count() ? g_hop.count() - 1 : 0), (uint8_t)g_hop.count(),
                   g_hopAllowed && !g_hop.hopping() ? g_hop.current() : 0, g_curCh, out, cap);
  }

  // ---- events ----
  void announce(bool on) {
    JsonDocument d(jsonAlloc());
    JsonArray a = d.to<JsonArray>();
    if (on) {
      describe(a);
      described_ = true;
    } else {
      // what was described goes: the six sensors and the tracks
      const char* ids[] = {E_APS, E_STAS, E_BUSY, E_QUIET, E_OWN, E_ALERTS};
      for (const char* id : ids) events::emitEntity(id, "removed");
      for (size_t i = 0; i < nTracks_; i++) {
        char eid[40];
        snprintf(eid, sizeof eid, "%s.%s", MOD, tracks_[i].id);
        events::emitEntity(eid, "removed");
      }
      described_ = false;
      return;
    }
    for (JsonObject e : a) events::emitEntity(e["id"] | "", "added");
  }

  void publish() {
    Alert out[6];
    size_t no = 0;
    int changed[MAX_TRACK];
    size_t nc = 0;
    bool sensors = false;
    {
      Guard g;
      if (!enabled()) return;
      DbLock l;
      while (no < 6 && sniffDb().takeOutgoing(monoS(), &out[no])) no++;
      int i;
      while (nc < MAX_TRACK && (i = sniffDb().takeChangedTrack()) >= 0) changed[nc++] = i;
      alertsTotal_ = 0;
      for (uint8_t k = 0; k < N_ALERT_KINDS; k++)
        if (strcmp(alertLevel(k), "info") != 0) alertsTotal_ += sniffDb().alertsOf(k);
      uint32_t now = monoS();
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
      events::emitEntity(E_ALERTS, "state");
      if (!set_.alertsZigmon) continue;
      JsonDocument d(jsonAlloc());
      d["kind"] = alertName(out[k].kind);
      d["level"] = alertLevel(out[k].kind);
      d["channel"] = out[k].channel;
      if (!isZero(out[k].mac)) macOut(d.as<JsonObject>(), "mac", out[k].mac);
      if (!isZero(out[k].target)) macOut(d.as<JsonObject>(), "target", out[k].target);
      d["count"] = out[k].count;
      if (out[k].ssid[0]) d["ssid"] = out[k].ssid;
      if (out[k].chMask) {   // (18.6) jamming: the channels affected
        JsonArray cs = d["channels"].to<JsonArray>();
        for (uint8_t c = 1; c <= MAX_CH; c++)
          if (out[k].chMask & (1u << c)) cs.add(c);
      }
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
      events::emitGateway("wifi_alert", js.c_str());
    }
    if (set_.presence)
      for (size_t k = 0; k < nc; k++) {
        char eid[40];
        snprintf(eid, sizeof eid, "%s.%s", MOD, tracks_[changed[k]].id);
        events::emitEntity(eid, "state");
      }
    if (sensors) {
      const char* ids[] = {E_APS, E_STAS, E_BUSY, E_QUIET, E_OWN};
      for (const char* id : ids) events::emitEntity(id, "state");
    }
  }

  // ---- entities' state ----
  bool known(const char* eid) const {
    const char* ids[] = {E_APS, E_STAS, E_BUSY, E_QUIET, E_OWN, E_ALERTS};
    for (const char* id : ids)
      if (strcmp(id, eid) == 0) return true;
    return set_.presence && trackOf(eid) >= 0;
  }
  int trackOf(const char* eid) const {
    size_t ml = strlen(MOD);
    if (strncmp(eid, MOD, ml) != 0 || eid[ml] != '.') return -1;
    for (size_t i = 0; i < nTracks_; i++)
      if (strcmp(tracks_[i].id, eid + ml + 1) == 0) return (int)i;
    return -1;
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

  uint8_t ownChannel() const {   // with g_dbMux
    uint8_t own[6];
    if (net::ownBssid(own)) {
      const Ap* a = sniffDb().findAp(own);
      if (a && a->info.channel) return a->info.channel;
    }
    size_t cap;
    const Ap* a = sniffDb().aps(&cap);
    const Ap* best = nullptr;
    for (size_t i = 0; i < cap; i++)
      if (a[i].used && a[i].trusted && (!best || a[i].rssi16 > best->rssi16)) best = &a[i];
    if (best) return best->info.channel;
    return net::wifiConnected() ? (uint8_t)WiFi.channel() : 0;
  }

  void fill(const char* eid, JsonObject st) {
    st["busy"] = false;
    st["last"] = nullptr;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (!g_aps) {
      st["available"] = false;
      st["value"] = nullptr;
      return;
    }
    st["available"] = g_active;
    DbLock l;
    size_t cap;
    if (!strcmp(eid, E_APS)) {
      const Ap* ap = sniffDb().aps(&cap);
      unsigned n = 0, hid = 0, open = 0, w3 = 0;
      for (size_t i = 0; i < cap; i++) {
        if (!ap[i].used) continue;
        n++;
        hid += ap[i].info.hidden;
        open += ap[i].info.sec == SEC_OPEN;
        w3 += ap[i].info.sec == SEC_WPA3 || ap[i].info.sec == SEC_WPA2_WPA3;
      }
      st["value"] = n;
      a["hidden"] = hid;
      a["open"] = open;
      a["wpa3"] = w3;
    } else if (!strcmp(eid, E_STAS)) {
      size_t rnd = 0;
      char macs[240], probes[240];
      st["value"] = (uint32_t)sniffDb().stationSummary(set_.shareMacs, &rnd, macs, sizeof macs, probes, sizeof probes);
      a["randomised"] = (uint32_t)rnd;
      if (set_.shareMacs) {   // only with the explicit switch (PROTOCOL.md 18.3)
        a["macs"] = macs;
        a["probes"] = probes;
      }
    } else if (!strcmp(eid, E_BUSY) || !strcmp(eid, E_QUIET)) {
      uint8_t c = !strcmp(eid, E_BUSY) ? sniffDb().busiest(maxCh()) : sniffDb().recommend(maxCh());
      if (c) st["value"] = c;
      else st["value"] = nullptr;
      a["util"] = c ? r1(sniffDb().channel(c).util) : 0;
    } else if (!strcmp(eid, E_OWN)) {
      uint8_t c = ownChannel();
      if (c && sniffDb().channel(c).listenAtTick) st["value"] = r1(sniffDb().channel(c).util);
      else st["value"] = nullptr;
      a["channel"] = c;
    } else if (!strcmp(eid, E_ALERTS)) {
      st["value"] = alertsTotal_;
      const Alert* al = nullptr;
      for (size_t i = 0; i < sniffDb().alertCount() && !al; i++)
        if (strcmp(alertLevel(sniffDb().alert(i)->kind), "info") != 0) al = sniffDb().alert(i);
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
    } else {
      int i = trackOf(eid);
      const Track* t = i >= 0 ? sniffDb().track((size_t)i) : nullptr;
      st["value"] = t && t->here;
      if (t && t->lastS) {
        a["rssi"] = t->rssi;
        a["last_seen"] = monoS() - t->lastS;
      } else {
        a["rssi"] = nullptr;
        a["last_seen"] = nullptr;
      }
    }
  }

  // ---- web: the tables ----
  void status(JsonObject o) {
    char chip[80];
    chipText(chip, sizeof chip);
    o["chip"] = chip;
    o["enabled"] = enabled();
    o["active"] = (bool)g_active;
    o["radio"] = wifimode::radioName(net::radioState());
    o["channel"] = (uint8_t)g_curCh;
    o["hopping"] = g_active && g_hopAllowed && g_hop.hopping();
    o["dwell_ms"] = g_hop.dwellMs();
    JsonArray ch = o["channels"].to<JsonArray>();
    for (size_t i = 0; i < g_hop.count(); i++) ch.add(g_hop.at(i));
    o["max_channel"] = maxCh();
    o["hops"] = (uint32_t)g_hops;
    o["queue_kb"] = (uint32_t)(g_qcap / 1024);
    o["dropped"] = g_q.dropped();
    o["eth_up"] = strcmp(net::activeName(), "eth") == 0;
    o["board_eth"] = board::current().ethernet;
    o["share_macs"] = set_.shareMacs;
    o["show_probes"] = set_.showProbes;
    JsonObject m = o["memory"].to<JsonObject>();
    m["aps_max"] = (uint32_t)g_maxAps;
    m["stations_max"] = (uint32_t)g_maxStas;
    m["tables_kb"] = (uint32_t)((sizeof(Ap) * g_maxAps + sizeof(Station) * g_maxStas + 1023) / 1024);
    JsonObject p = o["pcap"].to<JsonObject>();
    p["on"] = g_rbuf != nullptr;
    p["setting"] = set_.pcap;
    p["capacity"] = (uint32_t)(g_rbuf ? g_rcap : 0);
    p["bytes"] = (uint32_t)g_ring.size();
    p["records"] = (uint32_t)g_ring.records();
    p["psram"] = havePsram();
    {
      DbLock l;
      ownOut(o["own"].to<JsonObject>());
      attacksOut(o["attacks"].to<JsonObject>());   // (18.6)
    }
    if (!g_aps) return;
    DbLock l;
    o["frames"] = sniffDb().framesSeen();
    o["aps"] = (uint32_t)sniffDb().apCount();
    o["stations"] = (uint32_t)sniffDb().stationCount();
    o["eapol"] = sniffDb().eapolSeen();
    o["alerts"] = alertsTotal_;
    o["alert_seq"] = sniffDb().alertSeq();
    o["learn_left"] = sniffDb().learnLeft(monoS());
  }

  // (18.6) with g_dbMux: what the attack monitor does - its switches and the jamming detector's state
  void attacksOut(JsonObject a) {
    a["own"] = atk_.ownAttacks;
    a["own_ready"] = ownPtr() != nullptr;
    a["jam"] = atk_.jam;
    if (!atk_.jam) return;
    const Jam& j = sniffDb().jam();
    uint32_t now = monoS();
    a["jamming"] = j.active();
    if (j.active()) a["since"] = now - j.since();
    a["suspect_s"] = j.suspectS();
    a["min_s"] = atk_.jamMinS;
    JsonArray bad = a["bad"].to<JsonArray>();
    uint16_t m = j.active() ? j.incidentMask() : j.mask();
    for (uint8_t c = 1; c <= MAX_CH; c++)
      if (m & (1u << c)) bad.add(c);
    uint8_t learned = 0, listened = 0;
    JsonArray lc = a["learned_ch"].to<JsonArray>();
    for (uint8_t c = 1; c <= MAX_CH; c++) {
      listened += sniffDb().channel(c).listenUs > 0;
      if (j.learned(c)) {
        learned++;
        lc.add(c);
      }
    }
    a["learned"] = learned;
    a["listened"] = listened;
    a["efr"] = j.efrSeen();
    if (j.active()) {
      JsonArray w = a["why"].to<JsonArray>();
      if (j.why() & J_BEACONS) w.add("beacons");
      if (j.why() & J_OWN) w.add("own");
      if (j.why() & J_NOISE) w.add("noise");
      if (j.why() & J_EFR) w.add("efr");
      if (j.rise()) a["rise"] = j.rise();
    }
  }

  // (18.5) with g_dbMux: what ZIGMon said of your network (counts, when; never the addresses here)
  void ownOut(JsonObject w) {
    const OwnNet* n = ownPtr();
    w["have"] = n != nullptr;
    if (!n) return;
    w["source"] = n->source();
    w["at"] = n->at();
    w["ago"] = monoS() - g_ownAtMono;
    w["ssids"] = (uint32_t)n->ssidCount();
    w["aps"] = (uint32_t)n->apCount();
    w["bssids"] = (uint32_t)n->bssidCount();
    w["dropped"] = (uint32_t)n->dropped();
    w["heard"] = (uint32_t)(g_aps ? sniffDb().ownHeard() : 0);
    w["cleared"] = g_ownCleared;
    w["watch"] = manualWatch() ? "manual" : "zigmon";
    JsonArray ch = w["channels"].to<JsonArray>();
    for (uint8_t c = 1; c <= 14; c++)
      if (n->channels24() & (1u << c)) ch.add(c);
    w["channels_other"] = (uint32_t)n->channelsOther();
  }

  void apsOut(JsonObject o) {
    size_t cap;
    const Ap* a = sniffDb().aps(&cap);
    uint32_t now = monoS();
    o["running"] = (bool)g_active;
    JsonArray it = o["items"].to<JsonArray>();
    for (size_t i = 0; i < cap; i++) {
      const Ap& x = a[i];
      if (!x.used) continue;
      JsonObject r = it.add<JsonObject>();
      macOut(r, "bssid", x.bssid);
      r["ssid"] = x.info.ssid;
      r["hidden"] = x.info.hidden;
      r["revealed"] = x.revealed;
      const char* v = vendorOf(x.bssid);
      if (v) r["vendor"] = v;
      r["random"] = isRandomised(x.bssid);
      r["ch"] = x.info.channel;
      r["width"] = x.info.width;
      r["std"] = x.info.he ? "ax" : x.info.vht ? "ac" : x.info.ht ? "n" : "b/g";
      if (x.info.streams) r["streams"] = x.info.streams;
      r["rssi"] = x.rssi16 / 16;
      r["min"] = x.rssiMin;
      r["max"] = x.rssiMax;
      r["sec"] = secName(x.info.sec);
      r["pmf"] = x.info.pmfRequired ? "required" : x.info.pmfCapable ? "capable" : "";
      r["ent"] = x.info.enterprise;
      r["wps"] = x.info.wps;
      r["bi"] = x.info.beaconInt;
      if (x.info.country[0]) r["cc"] = x.info.country;
      r["clients"] = x.clients;
      if (x.info.stations >= 0) r["bss_sta"] = x.info.stations;
      if (x.info.chanUtil >= 0) r["bss_util"] = x.info.chanUtil;
      r["bps"] = r1(x.beaconRate);
      r["seen"] = now - x.firstS;
      r["ago"] = now - x.lastS;
      r["trusted"] = x.trusted;
      r["watched"] = sniffDb().watched(x.info.ssid);
      if (x.own) {   // (18.5) yours by ZIGMon's description of your network (UniFi)
        r["own"] = true;
        const OwnAp* oa = g_own ? g_own->ap(x.ownAp) : nullptr;
        if (oa && oa->name[0]) r["own_ap"] = oa->name;
      }
      known::annotateWifi(r, "bssid");   // (PROTOCOL.md 23.8) a Shelly's or a gateway's soft AP ZIGMon has
    }
  }

  void clientsOut(JsonObject o) {
    size_t cap;
    const Station* s = sniffDb().stations(&cap);
    uint32_t now = monoS();
    o["running"] = (bool)g_active;
    o["probes_shown"] = set_.showProbes;
    JsonArray it = o["items"].to<JsonArray>();
    for (size_t i = 0; i < cap; i++) {
      const Station& x = s[i];
      if (!x.used) continue;
      JsonObject r = it.add<JsonObject>();
      macOut(r, "mac", x.mac);
      r["random"] = isRandomised(x.mac);
      const char* v = vendorOf(x.mac);
      if (v) r["vendor"] = v;
      if (!isZero(x.bssid)) {
        macOut(r, "bssid", x.bssid);
        const Ap* a = sniffDb().findAp(x.bssid);
        if (a && a->info.ssid[0]) r["ssid"] = a->info.ssid;
      }
      r["rssi"] = x.frames ? x.rssi16 / 16 : 0;
      if (x.ch) r["ch"] = x.ch;   // the channel it was last heard on (the tracked-devices picker shows it)
      r["fps"] = r1(x.fps);
      r["frames"] = x.frames;
      r["bytes"] = x.bytes;
      if (set_.showProbes) {
        JsonArray p = r["probes"].to<JsonArray>();
        for (uint8_t k = 0; k < x.nProbes && k < PROBES_PER_STA; k++) p.add(x.probes[k]);
      }
      r["seen"] = now - x.firstS;
      r["ago"] = now - x.lastS;
      known::annotateWifi(r, "mac");     // (PROTOCOL.md 23.8) a Shelly or a gateway ZIGMon has: "zigmon": {...}
    }
  }

  void channelsOut(JsonObject o) {
    uint8_t mc = maxCh();
    o["running"] = (bool)g_active;
    o["max"] = mc;
    o["current"] = (uint8_t)g_curCh;
    uint16_t onCh[MAX_CH + 1] = {};
    size_t cap;
    const Ap* a = sniffDb().aps(&cap);
    for (size_t i = 0; i < cap; i++)
      if (a[i].used && a[i].info.channel <= MAX_CH) onCh[a[i].info.channel]++;
    JsonArray it = o["items"].to<JsonArray>();
    bool noisy = false;
    for (uint8_t c = 1; c <= mc; c++) {
      const Channel& ch = sniffDb().channel(c);
      JsonObject r = it.add<JsonObject>();
      r["ch"] = c;
      r["util"] = r1(ch.util);
      r["fps"] = r1(ch.fps);
      r["frames"] = ch.frames;
      r["mgmt"] = ch.mgmt;
      r["ctrl"] = ch.ctrl;
      r["data"] = ch.data;
      r["beacons"] = ch.beacons;
      r["aps"] = onCh[c];
      float nz = sniffDb().noise(c);
      if (nz) r["noise"] = r1(nz);
      if (nz > -85) noisy = true;
      r["listen_s"] = (uint32_t)(ch.listenUs / 1000000);
      r["load"] = r1(sniffDb().overlapLoad(c, mc));
    }
    o["busiest"] = sniffDb().busiest(mc);
    o["recommend"] = sniffDb().recommend(mc);
    o["own"] = ownChannel();
    o["hint"] = noisy ? "A high noise floor on some channels: non-Wi-Fi interference (a microwave oven, a video sender, a "
                        "baby monitor) is likely there." : "";
  }

  void alertsOut(JsonObject o) {
    o["running"] = (bool)g_active;
    o["seq"] = sniffDb().alertSeq();
    uint32_t now = monoS();
    JsonArray it = o["items"].to<JsonArray>();
    for (size_t i = 0; i < sniffDb().alertCount(); i++) {
      const Alert& a = *sniffDb().alert(i);
      JsonObject r = it.add<JsonObject>();
      r["seq"] = a.seq;
      r["at"] = a.at;
      r["ago"] = now - a.mono;
      r["kind"] = alertName(a.kind);
      r["level"] = alertLevel(a.kind);
      r["ch"] = a.channel;
      if (!isZero(a.mac)) macOut(r, "mac", a.mac);
      if (!isZero(a.target)) macOut(r, "target", a.target);
      r["count"] = a.count;
      if (a.ssid[0]) r["ssid"] = a.ssid;
      if (a.chMask) {   // (18.6)
        JsonArray cs = r["channels"].to<JsonArray>();
        for (uint8_t c = 1; c <= MAX_CH; c++)
          if (a.chMask & (1u << c)) cs.add(c);
      }
      char t[200];
      alertText(a, t, sizeof t);
      r["text"] = t;
      if (a.cleared) {   // (18.5) the access point turned out to be yours
        r["cleared"] = true;
        const OwnNet* n = ownPtr();
        const char* nm = n ? n->apName(n->match(a.mac)) : "";
        char note[96];
        snprintf(note, sizeof note, "Your access point%s%s (from ZIGMon, UniFi): cleared automatically", *nm ? " " : "", nm);
        r["note"] = note;
      }
    }
    JsonObject k = o["per_kind"].to<JsonObject>();
    for (uint8_t i = 0; i < N_ALERT_KINDS; i++) k[alertName(i)] = sniffDb().alertsOf(i);
    o["eapol"] = sniffDb().eapolSeen();
    o["sent"] = alertsSent_;
    o["held_back"] = sniffDb().outDropped();
  }

  // ---- settings helpers ----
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
  static bool txt(JsonObjectConst in, const char* k, char* out, size_t cap, String& err) {
    JsonVariantConst v = in[k];
    if (v.isNull()) return true;
    const char* s = v.as<const char*>();
    if (!s || strlen(s) >= cap) { err = String(k) + ": text of up to " + (unsigned)(cap - 1) + " characters"; return false; }
    copyStr(out, cap, s);
    return true;
  }
  bool readTracks(JsonVariantConst v, Track* out, size_t* n, String& err) {
    if (!v.is<JsonArrayConst>() || v.size() > MAX_TRACK) { err = "tracked: up to 8 devices"; return false; }
    Track t[MAX_TRACK] = {};
    size_t k = 0;
    for (JsonVariantConst e : v.as<JsonArrayConst>()) {
      Track& x = t[k];
      const char* nm = e["name"] | "";
      const char* mc = e["mac"] | "";
      long away = 10;
      if (!e["away"].isNull() && (!irrf::jsonLong(e["away"], &away) || away < 1 || away > 120)) {
        err = String("tracked: item ") + (unsigned)(k + 1) + ": away after 1 to 120 minutes";
        return false;
      }
      if (!*nm || strlen(nm) > 32) { err = String("tracked: item ") + (unsigned)(k + 1) + ": a name of 1-32 bytes"; return false; }
      if (!parseMac(mc, x.mac) || isMulticast(x.mac)) {
        err = String("tracked: item ") + (unsigned)(k + 1) + ": a MAC address (a device's own, not a group address)";
        return false;
      }
      copyStr(x.name, sizeof x.name, nm);
      x.awayS = (uint32_t)away * 60;
      const char* id = e["id"] | "";
      if (*id && strlen(id) < sizeof x.id) copyStr(x.id, sizeof x.id, id);
      else {
        // from the name: a-z, 0-9, _
        size_t j = 0;
        for (const char* p = nm; *p && j < 16; p++) {
          char c = (char)tolower((unsigned char)*p);
          if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) x.id[j++] = c;
          else if (j && x.id[j - 1] != '_') x.id[j++] = '_';
        }
        while (j && x.id[j - 1] == '_') j--;
        if (!j) { memcpy(x.id, "device", 6); j = 6; }
        x.id[j] = 0;
      }
      for (size_t q = 0; q < k; q++)
        if (strcmp(t[q].id, x.id) == 0) { size_t l = strlen(x.id); if (l < 18) { x.id[l] = '_'; x.id[l + 1] = (char)('0' + k); x.id[l + 2] = 0; } }
      // the entity id's rules: [a-z0-9_]
      for (char* p = x.id; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) { err = "tracked: id: a-z, 0-9 and _"; return false; }
      x.used = true;
      k++;
    }
    memcpy(out, t, sizeof t);
    *n = k;
    return true;
  }
};

}  // namespace

Module* wifisniffModule() {
  return bigStatic<Sniff>();   // (1.3.0, RAM) in PSRAM, not in internal .bss
}

// ---- (PROTOCOL.md 18.5) your network from ZIGMon (UniFi) ---------------------------------------------------------
namespace {
const char* jtxt(JsonVariantConst v) { const char* s = v.as<const char*>(); return s ? s : ""; }
}  // namespace

void wifisniffOwnPush(const uint8_t* body, size_t len, https::Response& r) {
  if (!body || !len) { https::error(r, 400, "empty body"); return; }
  if (!g_dbMux) { https::error(r, 503, "the sniffer module is not ready"); return; }
  JsonDocument doc(jsonAlloc());
  DeserializationError de = deserializeJson(doc, (const char*)body, len, DeserializationOption::NestingLimit(5));
  if (de) { https::error(r, 400, (String("bad JSON: ") + de.c_str()).c_str()); return; }
  JsonArrayConst ss = doc["ssids"].as<JsonArrayConst>();
  JsonArrayConst aps = doc["aps"].as<JsonArrayConst>();
  if (!doc.is<JsonObject>() || (ss.isNull() && aps.isNull())) { https::error(r, 400, "ssids, aps: lists are expected"); return; }
  OwnNet* n = bigNew<OwnNet>();
  if (!n) { https::error(r, 503, "no memory for the description"); return; }
  long at = 0;
  irrf::jsonLong(doc["at"], &at);
  n->start(at > 0 ? (uint32_t)at : 0, jtxt(doc["source"]));
  for (JsonVariantConst v : ss) {
    JsonObjectConst o = v.as<JsonObjectConst>();
    if (o.isNull()) continue;
    bool pmf = o["pmf"].is<bool>() ? o["pmf"].as<bool>() : strcmp(jtxt(o["pmf"]), "required") == 0;
    n->addSsid(jtxt(o["ssid"]), jtxt(o["sec"]), pmf, jtxt(o["bands"]), o["hidden"] | false);
  }
  for (JsonVariantConst v : aps) {
    JsonObjectConst o = v.as<JsonObjectConst>();
    uint8_t mac[6];
    if (o.isNull() || !parseMac(jtxt(o["mac"]), mac)) continue;
    uint8_t ap = n->addAp(jtxt(o["name"]), mac);
    for (JsonVariantConst b : o["bssids"].as<JsonArrayConst>()) {
      uint8_t bm[6];
      if (parseMac(jtxt(b), bm)) n->addBssid(bm, ap);
    }
    for (JsonVariantConst c : o["channels"].as<JsonArrayConst>()) {
      long ch;
      if (irrf::jsonLong(c, &ch)) n->addChannel((int)ch);
    }
  }
  n->done();
  const bool forget = !n->ssidCount() && !n->apCount();   // ZIGMon switched it off: nothing of yours any more
  size_t ns = n->ssidCount(), na = n->apCount(), nb = n->bssidCount(), dropped = n->dropped();
  uint32_t cleared;
  {
    Guard g;   // the gateway lock, then g_dbMux (the order of this file)
    DbLock l;
    if (forget) {
      if (g_own) g_own->clear();
    } else {
      if (!g_own) g_own = bigNew<OwnNet>();
      if (g_own) *g_own = *n;
    }
    g_ownAtMono = monoS();
    uint32_t before = g_ownCleared;
    static_cast<Sniff*>(wifisniffModule())->ownChanged();
    cleared = g_ownCleared - before;
  }
  n->~OwnNet();
  bigFree(n);
  if (!forget && !g_own) { https::error(r, 503, "no memory for the description"); return; }
  if (forget) LOGI(MOD, "your network from ZIGMon: forgotten (switched off there)");
  else LOGI(MOD, "your network from ZIGMon: %u SSIDs, %u access points, %u BSSIDs and families (%u left out), %u alerts cleared",
            (unsigned)ns, (unsigned)na, (unsigned)nb, (unsigned)dropped, (unsigned)cleared);
  JsonDocument d(jsonAlloc());
  d["ok"] = true;
  d["ssids"] = (uint32_t)ns;
  d["aps"] = (uint32_t)na;
  d["bssids"] = (uint32_t)nb;
  d["dropped"] = (uint32_t)dropped;
  d["cleared"] = cleared;
  d["max_ssids"] = (uint32_t)OWN_MAX_SSIDS;
  d["max_aps"] = (uint32_t)OWN_MAX_APS;
  d["max_bssids"] = (uint32_t)OWN_MAX_BSSIDS;
  serializeJson(d, r.body);
}

void wifisniffOwnGet(https::Response& r) {
  JsonDocument d(jsonAlloc());
  d["v"] = 1;
  if (g_dbMux) {
    DbLock l;
    static_cast<Sniff*>(wifisniffModule())->ownOutPublic(d.to<JsonObject>());
  } else {
    d["have"] = false;
  }
  serializeJson(d, r.body);
}

void wifisniffOwnForget() {
  if (!g_dbMux) return;
  DbLock l;
  if (g_own) g_own->clear();
  static_cast<Sniff*>(wifisniffModule())->ownChanged();
}

}  // namespace gw
