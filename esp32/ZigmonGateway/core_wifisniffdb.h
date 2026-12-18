// ZIGMon ESP32 Gateway - what the Wi-Fi sniffer knows (1.3.0): the access points and stations heard, each
// channel's traffic and air time, the security monitor's detectors and alerts, the channel hopper, and
// presence by Wi-Fi. Portable (no Arduino, no ESP-IDF), fed frame by frame by mod_wifisniff.cpp's parse
// task; unit-tested natively in esp32/tests/test_wifisniff.cpp.
//
// Memory: the tables are arrays the caller hands in (PSRAM on the gateway), sized per board profile
// (64 APs and 128 stations on the SLZB-06Mg26U's 2 MB PSRAM). When one is full, the entry heard longest
// ago makes room. Nothing here keeps a payload: a frame is read and forgotten; probe requests' SSIDs are
// kept per station (at most PROBES_PER_STA) for the web page only.
//
// Alerts (Detector, Db::alerts): a deauthentication or disassociation flood (per transmitter, and all of
// them together), a beacon flood (many new BSSIDs at once), an evil twin (one of your SSIDs - the watched
// list, by default the gateway's own Wi-Fi - on a BSSID that is not trusted, or with weaker security or
// without the PMF your network requires), a new access point on a watched channel, a probe flood from one
// address, and an EAPOL handshake seen (counted only; never its key data). Each is rate-limited per kind
// and address (holdS), and the alerts that go to ZIGMon are limited again overall (Db::takeOutgoing).
//
// (PROTOCOL.md 18.5) Your network from ZIGMon (UniFi), core_wifiown.h: with an OwnNet set (setOwn), an access point
// whose BSSID is in it (exactly or by its AP MAC family) and whose SSID and security match your network's is yours
// (Ap::own, also trusted); your SSID on any other BSSID is still an evil twin, and your SSID with weaker security
// than the WLAN's configuration is a twin with weaker security whatever its BSSID. Without a manual watched list
// (Config::watchOwn) the pushed SSIDs are watched too (with the gateway's own Wi-Fi). Alerts already raised for an
// access point now known as yours are marked cleared (Alert::cleared) and never go to ZIGMon.
//
// (PROTOCOL.md 18.6, off by default) Attacks on your network: with Config::ownAttacks and ZIGMon's description, a
// deauthentication / disassociation storm against one of YOUR access points (its BSSID or AP MAC family) is said on its
// own, from a lower threshold (ownDeauthThreshold), as broadcast (every station) or targeted (one station); and frames
// claiming to come from your access point that cannot be its own (spoofed: heard on a channel 4+ away from the one it
// beacons on, or a sequence number far off the one its last probe response carried) after 3 of them in 10 s. And
// (core_wifijam.h, its own switch) possible jamming of the 2.4 GHz band, with its end.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "core_wifijam.h"
#include "core_wifiown.h"
#include "core_wifisniff.h"

namespace gw {
namespace wsniff {

static const uint8_t MAX_CH = 14;          // 2.4 GHz channels 1-14 (index 1..14)
static const size_t PROBES_PER_STA = 4;
static const size_t MAX_WATCH = 16;        // watched SSIDs (1.3.0: 16, was 4)
static const size_t MAX_TRUST = 16;        // trusted BSSIDs (configured + learned)
static const size_t MAX_TRACK = 8;         // presence by Wi-Fi
static const size_t MAX_ALERTS = 32;       // kept for the web page
static const uint32_t WINDOW_MS = 10000;   // the detectors' window

// What the radio says about a frame (wifi_pkt_rx_ctrl_t, reduced).
struct Meta {
  uint32_t ms;         // when it was copied (millis)
  int8_t rssi;
  int8_t noise;        // the noise floor, dBm (0 unknown)
  uint8_t channel;
  uint8_t sigMode, rate, mcs;
  bool cwb, sgi;
  uint16_t len;        // the frame's length on air without the FCS
};

struct Ap {
  uint8_t bssid[6];
  ApInfo info;
  int16_t rssi16;      // smoothed RSSI x16
  int8_t rssiMin, rssiMax, rssiLast;
  uint32_t firstS, lastS;    // monotonic seconds
  uint32_t beacons, frames;
  uint32_t dwellAtFirstMs;   // the channel's listen time when first heard (for beacons/s)
  uint16_t clients;          // stations seen talking to it
  float beaconRate;          // beacons per second of listening on its channel
  bool trusted;              // one of the trusted BSSIDs of a watched SSID
  bool revealed;             // a hidden SSID learned from a probe response
  bool used;
  bool own;                  // (18.5) yours by ZIGMon's description of your network (UniFi)
  uint8_t ownAp;             // ... the access point (OwnNet::ap), OWN_NO_AP when none
  uint16_t seq;              // (18.6) the sequence number of its last probe response (own access points only)
  uint32_t seqMs;            // ... when (millis; 0 none)
};

struct Station {
  uint8_t mac[6];
  uint8_t bssid[6];          // associated with (all zero: none seen)
  int16_t rssi16;
  int8_t rssiLast;
  uint8_t ch;                // the channel it was last heard on (0 unknown); in the padding before firstS
  uint32_t firstS, lastS;
  uint32_t frames, bytes;    // bytes: the frames' lengths on air (headers' length fields; no payload read)
  uint32_t framesAtTick;
  float fps;
  uint8_t nProbes;
  char probes[PROBES_PER_STA][33];
  bool used;
};

struct Channel {
  uint32_t frames, mgmt, ctrl, data, beacons;
  uint32_t ownBeacons;       // (18.6) of your access points
  // (18.6) what the jamming detector was last given (the deltas from these)
  uint64_t jamListenUs;
  uint32_t jamBeacons, jamOwn, jamNoiseN;
  int32_t jamNoiseSum;
  uint64_t busyUs;           // the air time of the frames heard
  uint64_t listenUs;         // how long the radio listened here
  int32_t noiseSum;
  uint32_t noiseN;
  // smoothed, updated by tick(): utilisation in % and frames/s while listening here
  float util, fps;
  uint64_t busyAtTick, listenAtTick;
  uint32_t framesAtTick;
};

enum AlertKind : uint8_t {
  A_DEAUTH = 0, A_DISASSOC, A_BEACON_FLOOD, A_EVIL_TWIN, A_WEAK_TWIN, A_NEW_AP, A_PROBE_FLOOD, A_EAPOL,
  // (18.6) appended: the kinds above keep their numbers
  A_OWN_DEAUTH, A_SPOOF_DEAUTH, A_JAMMING, A_JAMMING_OVER, N_ALERT_KINDS
};
const char* alertName(uint8_t k);     // "deauth_flood", "disassoc_flood", "beacon_flood", "evil_twin", ...
const char* alertLevel(uint8_t k);    // "crit" | "warn" | "info"

struct Alert {
  uint32_t seq;
  uint32_t at;               // Unix s (0: the clock is not set)
  uint32_t mono;             // monotonic s
  uint8_t kind;
  uint8_t channel;
  uint8_t mac[6];            // the transmitter / the AP
  uint8_t target[6];         // the station attacked (FF..FF: everyone), or zero
  uint32_t count;            // frames in the window (floods), new BSSIDs (beacon flood)
  char ssid[33];
  uint8_t sec;               // the twin's security (evil twin)
  uint8_t cleared;           // (18.5) 1: the access point turned out to be yours (ZIGMon's UniFi description)
  // (18.6) own_deauth: 1 disassociation (else deauthentication); spoofed_deauth: 2 wrong channel, 4 sequence off;
  // jamming: JamWhy bits
  uint8_t why;
  uint8_t rise;              // jamming: the noise / EFR32 rise, dB (0 unknown)
  uint16_t chMask;           // jamming: bit n = channel n affected
  uint8_t expectCh;          // spoofed_deauth: the channel your access point beacons on
};

// One line for the web page and ZIGMon's event: what happened, the addresses, the channel.
void alertText(const Alert& a, char* out, size_t cap);

struct Config {
  uint16_t deauthThreshold = 30;     // deauth / disassoc frames per 10 s from one transmitter
  uint16_t beaconFlood = 30;         // new BSSIDs per 10 s
  uint16_t probeFlood = 60;          // probe requests per 10 s from one address
  uint32_t holdS = 300;              // the same alert (kind + address) again only after this
  uint32_t learnS = 600;             // the first minutes: the BSSIDs of a watched SSID are learned as trusted
  uint16_t channelMask = 0;          // watched channels (bit n = channel n) for "new access point"
  bool alertEapol = true;            // "handshake seen" as an info alert
  uint8_t maxOutPerMin = 6;          // alerts to ZIGMon per minute, at most
  char watch[MAX_WATCH][33] = {};    // your SSIDs
  uint8_t trust[MAX_TRUST][6] = {};  // configured trusted BSSIDs
  uint8_t nTrust = 0;
  bool watchOwn = false;             // (18.5) no manual watched list: the SSIDs of ZIGMon's description are watched too
  bool ownAttacks = false;           // (18.6) attacks on your network (own_deauth, spoofed_deauth); off by default
  uint16_t ownDeauthThreshold = 10;  // ... deauth / disassoc frames per 10 s against one of your access points
};

// Counts per key in a window, with a hold-off once it fired (the flood detectors).
class Detector {
 public:
  static const size_t SLOTS = 16;
  // count one for key at nowMs; true when it reaches threshold (once per hold per key). *count: the window's.
  bool hit(const uint8_t key[6], uint32_t nowMs, uint16_t threshold, uint32_t holdMs, uint32_t* count);
  void reset();
 private:
  struct Slot { uint8_t key[6]; uint32_t start, count, firedAt; bool used, fired; };
  Slot s_[SLOTS] = {};
};

// The channel hopper: a list of channels, each listened to for dwellMs, or one fixed channel.
class Hopper {
 public:
  // channels: a list (1..14); n 0 = fixed only. fixed: 0 = hop.
  void configure(const uint8_t* channels, size_t n, uint16_t dwellMs, uint8_t fixed);
  uint8_t current() const { return cur_; }
  bool hopping() const { return !fixed_ && n_ > 1; }
  // Called often: true when it is time to move; *next the channel to go to. nowMs: millis.
  bool due(uint32_t nowMs, uint8_t* next);
  void moved(uint32_t nowMs) { since_ = nowMs; }
  uint16_t dwellMs() const { return dwell_; }
  size_t count() const { return n_; }
  uint8_t at(size_t i) const { return i < n_ ? ch_[i] : 0; }
 private:
  uint8_t ch_[MAX_CH] = {};
  size_t n_ = 0, i_ = 0;
  uint16_t dwell_ = 250;
  uint8_t fixed_ = 0, cur_ = 1;
  uint32_t since_ = 0;
  bool started_ = false;
};
// The channels of "1,6,11" (or "1-13"), within 1..maxCh, into out (sorted, unique). 0 when none / bad.
size_t parseChannels(const char* s, uint8_t maxCh, uint8_t out[MAX_CH]);
// The highest channel a country allows ("JP": 14, "US"/"CA"/"TW": 11, else 13).
uint8_t maxChannelFor(const char* country);

// Presence by Wi-Fi: a fixed MAC "here" while heard within awayS.
struct Track {
  char id[21];
  char name[33];
  uint8_t mac[6];
  uint32_t awayS;
  uint32_t lastS;          // monotonic, 0 never
  int8_t rssi;
  bool here;
  bool used;
};

class Db {
 public:
  // The tables (zeroed here); cfg copied.
  void init(Ap* aps, size_t maxAps, Station* stas, size_t maxStas, const Config& cfg);
  void setConfig(const Config& cfg);     // keeps the tables, re-marks trusted APs
  const Config& config() const { return cfg_; }
  void clear();                          // forget what was heard (not the tracked MACs)
  size_t forgetAlerts();                 // (1.5.5) forget the alerts and their counts only; returns how many
  // The sniffer starts (again): the learn period starts now.
  void started(uint32_t nowS);
  // Seconds left of the learn period (0: over, or BSSIDs are configured). With ZIGMon's description of your network
  // only SSIDs that are not in it are learned.
  uint32_t learnLeft(uint32_t nowS) const {
    return cfg_.nTrust || nowS - startS_ >= cfg_.learnS ? 0 : cfg_.learnS - (nowS - startS_);
  }
  // A BSSID the gateway's own station is (or was) connected to: trusted for its SSID.
  void trustOwn(const uint8_t bssid[6]);
  // (18.5) Your network from ZIGMon (nullptr: none). Re-marks the access points heard and clears the alerts of those
  // now known as yours; returns how many alerts it cleared. The OwnNet must outlive the Db's use (the caller's lock).
  size_t setOwn(const OwnNet* own);
  const OwnNet* own() const { return own_; }
  size_t ownHeard() const;             // access points heard that are yours

  // A frame: f (n bytes, without the FCS) as the callback copied it (captureLen), its metadata. nowS: monotonic
  // seconds, unixS: Unix seconds (0 unknown).
  void onFrame(const Meta& m, const uint8_t* f, size_t n, uint32_t nowS, uint32_t unixS);
  // The radio listened on ch for us.
  void onListen(uint8_t ch, uint32_t us);
  // Once a second: rates, the smoothed utilisation, presence; (18.6) the jamming detector. unixS: for its alert.
  void tick(uint32_t nowS, uint32_t unixS = 0);
  // (18.6) the jamming detector: its configuration (JamConfig::on false: off, its state forgotten), the EFR32's
  // quiet floor from a new sweep (Jam::observeEfr), what it knows.
  void setJam(const JamConfig& c) { jam_.configure(c); }
  void onEfrFloor(int8_t floorDbm, uint32_t nowS) { jam_.observeEfr(floorDbm, nowS); }
  const Jam& jam() const { return jam_; }

  // ---- what it knows ----
  size_t apCount() const;
  size_t stationCount() const;
  const Ap* aps(size_t* cap) const { *cap = maxAps_; return aps_; }
  const Station* stations(size_t* cap) const { *cap = maxStas_; return stas_; }
  const Channel& channel(uint8_t ch) const { return ch_[ch <= MAX_CH ? ch : 0]; }
  const Ap* findAp(const uint8_t bssid[6]) const;
  const Station* findStation(const uint8_t mac[6]) const;
  float noise(uint8_t ch) const;     // mean noise floor, 0 when unknown
  // The busiest / quietest channel among 1..maxCh that were listened to (0 when none yet).
  uint8_t busiest(uint8_t maxCh) const;
  // The best channel for a new network: the least overlapped load among 1, 6, 11 (and 13 when allowed).
  uint8_t recommend(uint8_t maxCh) const;
  float overlapLoad(uint8_t c, uint8_t maxCh) const;   // the score recommend() minimises
  // What ZIGMon may get of the stations (PROTOCOL.md 18.3): their count and how many are randomised; their
  // addresses and the networks they search for (comma-separated, unique, cut at cap) ONLY with share - else both
  // strings stay empty.
  size_t stationSummary(bool share, size_t* randomised, char* macs, size_t macsCap, char* probes, size_t probesCap) const;
  uint32_t eapolSeen() const { return eapol_; }
  uint32_t framesSeen() const { return frames_; }
  uint32_t apsEvicted() const { return apEvicted_; }
  uint32_t stasEvicted() const { return staEvicted_; }

  // ---- alerts ----
  const Alert* alert(size_t i) const;   // 0 = the newest; nullptr past the end
  size_t alertCount() const { return nAlerts_; }
  uint32_t alertSeq() const { return seq_; }
  uint32_t alertsOf(uint8_t kind) const { return kind < N_ALERT_KINDS ? perKind_[kind] : 0; }
  // The next alert for ZIGMon (warn and crit only), at most maxOutPerMin a minute (the rest waits; what the
// ring overwrote before it went out is counted in outDropped): false when none now.
  bool takeOutgoing(uint32_t nowS, Alert* out);
  uint32_t outDropped() const { return outDropped_; }

  // ---- presence by Wi-Fi ----
  bool setTracks(const Track* t, size_t n);   // copies (keeps the state of the same MACs)
  const Track* track(size_t i) const { return i < MAX_TRACK && tr_[i].used ? &tr_[i] : nullptr; }
  // A track whose here/away changed since the last call (its index), -1 when none.
  int takeChangedTrack();

  bool watched(const char* ssid) const;
  bool trusted(const uint8_t bssid[6]) const;
  // (18.5) What ZIGMon's description says of an access point: 0 not yours, 1 yours, 2 your BSSID or family but weaker
  // security than your network's configuration (or an SSID that is not yours on it: 0).
  uint8_t ownVerdict(const uint8_t bssid[6], const char* ssid, uint8_t sec, bool pmfRequired, uint8_t* ap = nullptr) const;

 private:
  Ap* aps_ = nullptr;
  Station* stas_ = nullptr;
  size_t maxAps_ = 0, maxStas_ = 0;
  Config cfg_;
  Channel ch_[MAX_CH + 1] = {};
  uint8_t learned_[MAX_TRUST][6] = {};
  uint8_t nLearned_ = 0;
  static const size_t N_RANK = MAX_WATCH + OWN_MAX_SSIDS;   // watch[i], then (18.5) the pushed SSIDs
  uint8_t bestRank_[N_RANK] = {};          // the strongest security seen on a trusted BSSID of watch[i]
  bool pmfReq_[N_RANK] = {};
  const OwnNet* own_ = nullptr;
  uint32_t startS_ = 0;
  Alert ring_[MAX_ALERTS] = {};
  size_t head_ = 0, nAlerts_ = 0;
  uint32_t seq_ = 0, outSeq_ = 0, outWinS_ = 0, outDropped_ = 0;
  uint8_t outInWin_ = 0;
  uint32_t perKind_[N_ALERT_KINDS] = {};
  Detector deauth_, disassoc_, probe_;
  Detector ownDeauth_, spoof_;             // (18.6)
  Jam jam_;                                // (18.6)
  struct Held { uint8_t kind; uint8_t mac[6]; uint32_t atMs; bool used; };
  static const size_t HELD = 32;
  Held held_[HELD] = {};
  uint32_t deauthAll_ = 0, deauthAllStart_ = 0, disAll_ = 0, disAllStart_ = 0;
  uint32_t newAps_ = 0, newApsStart_ = 0;
  uint32_t eapol_ = 0, frames_ = 0, apEvicted_ = 0, staEvicted_ = 0;
  Track tr_[MAX_TRACK] = {};
  uint8_t trChanged_ = 0;                 // bit i: track i changed

  Ap* apFor(const uint8_t bssid[6], uint32_t nowS, bool create, bool* isNew);
  Station* staFor(const uint8_t mac[6], uint32_t nowS, bool create);
  int watchIndex(const char* ssid) const;
  void remark();                           // trusted / own of every access point heard, again (a new config or OwnNet)
  void learn(const uint8_t bssid[6]);
  void raise(uint8_t kind, uint8_t ch, const uint8_t* mac, const uint8_t* target, uint32_t count, const char* ssid,
             uint8_t sec, uint32_t nowS, uint32_t unixS, uint32_t nowMs);
  bool held(uint8_t kind, const uint8_t* mac, uint32_t nowMs);
  void onBeacon(const Meta& m, const Header& h, const uint8_t* f, size_t n, uint32_t nowS, uint32_t unixS);
  void seenMac(const uint8_t* mac, int8_t rssi, uint32_t nowS);
  void onOwnDeauth(const Meta& m, const Header& h, uint8_t chn, uint32_t nowS, uint32_t unixS);   // (18.6)
  void jamTick(uint32_t nowS, uint32_t unixS);                                                   // (18.6)
  Alert* newest();                         // the alert raise() just wrote
  bool jamSynced_ = false;
};

// Exponential smoothing of an RSSI kept x16 (first sample: as it is).
inline int16_t smoothRssi(int16_t cur16, int8_t rssi, bool first) {
  return first ? (int16_t)(rssi * 16) : (int16_t)(cur16 + ((rssi * 16 - cur16) / 8));
}

}  // namespace wsniff
}  // namespace gw
