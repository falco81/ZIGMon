// ZIGMon ESP32 Gateway - what the Bluetooth sniffer knows (firmware 1.11.0, PROTOCOL.md 23): the devices heard
// advertising, what each is (an AirTag, a Tile, an iBeacon, a BTHome sensor... from its advertisement), their
// signal and rate, the security detectors and their alerts, the per-minute history, and the pcap ring of the
// advertisements heard. Portable (no Arduino, no ESP-IDF, no NimBLE), fed advert by advert by mod_blesniff.cpp's
// listener of the shared scanner (core_blescan.h); unit-tested natively in esp32/tests/test_blesniff.cpp.
//
// Memory: the device table is an array the caller hands in (PSRAM on the gateway), sized per board (384 with 8 MB
// PSRAM, 192 with 2 MB, 48 without). When it is full, the device heard longest ago makes room. Nothing here keeps a
// connection's content (there is none: advertising only); the pcap ring keeps the advertisements as heard.
//
// Alerts (Db::alert): an unknown tracker following (a tracker - AirTag, Find My, SmartTag, Tile, Chipolo - neither
// trusted nor known to ZIGMon, heard continuously for trackerMinutes), Bluetooth popup spam (many addresses sending
// pairing popups in 10 s: a Flipper's "BLE spam"), an advertising flood (many new addresses in 10 s), impersonation
// (the name of a device ZIGMon knows from another stable address), and info lines: a new tracker, a new device after
// the learn period (newAlerts). Each (kind, address) once per holdS; at most maxOutPerMin a minute go out
// (takeOutgoing); info alerts never do.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "ble_adv.h"

namespace gw {
namespace bsniff {

static const size_t BS_NAME_MAX = 32;
static const size_t MAX_SERVICES = 4;
static const size_t MAX_ALERTS = 32;       // kept for the web page
static const size_t MAX_TRUST = 32;        // trusted addresses
static const size_t HISTORY = 60;          // minutes of history
static const size_t POPUP_SLOTS = 224;     // distinct addresses the spam detector remembers (threshold <= 200)
static const uint32_t WINDOW_MS = 10000;   // the detectors' window
static const uint32_t NOW_S = 60;          // "now": heard within the last minute
static const uint32_t FLOOD_QUIET_S = 60;  // no advertising flood in the first minute (everything is new then)

// ---- addresses -----------------------------------------------------------------------------------------------
enum AddrKind : uint8_t { AK_PUBLIC = 0, AK_STATIC, AK_RPA, AK_NRPA };
// addrType 0 public, 1 random: a random address's two top bits: 11 static, 01 resolvable private, 00 non-resolvable
uint8_t addrKind(uint8_t addrType, const uint8_t mac[6]);
const char* addrKindName(uint8_t k);       // "public", "static", "rpa", "nrpa"
inline bool stableKind(uint8_t k) { return k == AK_PUBLIC || k == AK_STATIC; }
inline bool randomisedKind(uint8_t k) { return k == AK_RPA || k == AK_NRPA; }

// ---- kinds (B.2) ---------------------------------------------------------------------------------------------
enum Kind : uint8_t {
  K_GENERIC = 0, K_AIRTAG, K_FINDMY, K_APPLE, K_AIRPODS, K_IBEACON, K_EDDYSTONE, K_ALTBEACON, K_SMARTTAG, K_SAMSUNG,
  K_TILE, K_CHIPOLO, K_FASTPAIR, K_GOOGLE, K_SWIFTPAIR, K_MICROSOFT, K_MIBEACON, K_BTHOME, K_SHELLY, K_TUYA,
  K_YEELOCK, K_GOVEE, K_HID, K_HEART, N_KINDS
};
const char* kindName(uint8_t k);           // "generic", "airtag", "findmy", ...
const char* kindWords(uint8_t k);          // "Bluetooth device", "Apple AirTag", ...
bool isTracker(uint8_t k);                 // airtag, findmy, smarttag, tile, chipolo

// The popups a phone shows for an advertisement (what "BLE spam" abuses)
enum Popup : uint8_t { P_NONE = 0, P_APPLE, P_FASTPAIR, P_SWIFTPAIR, P_SAMSUNG, N_POPUPS };
const char* popupWords(uint8_t p);         // "Apple pairing popups", "Google Fast Pair popups", ...

// What one advertisement says.
struct Info {
  uint8_t kind;            // Kind
  uint8_t popup;           // Popup
  bool separated;          // an Apple Find My device separated from its owner (offline finding, long form)
  bool haveName;
  char name[BS_NAME_MAX + 1];
  uint16_t company;        // 0xFFFF none
  int16_t flags;           // AD 0x01's byte, -1 none
  int8_t txPower;          // AD 0x0A, -128 none
  uint8_t nServices;
  uint16_t services[MAX_SERVICES];   // 16-bit UUIDs: 0x02/0x03 lists and 0x16 service data, each once
};
void classify(const bleadv::Advert& a, Info* out);

// ---- vendors (B.3) -------------------------------------------------------------------------------------------
const char* vendorName(uint16_t company);  // "Apple", ...; nullptr when not in the table (or 0xFFFF)
void vendorWords(uint16_t company, char* out, size_t cap);   // the name, else "Company 0x1234"; "" for 0xFFFF

// ---- a device (B.1) ------------------------------------------------------------------------------------------
struct Device {
  uint8_t mac[6];
  uint8_t addrType;        // 0 public, 1 random
  uint8_t addrKind;        // AddrKind
  uint8_t kind;            // Kind (the most specific seen; a tracker stays one)
  bool separated;
  bool trusted;            // the user's list
  bool known;              // ZIGMon has it (checked on the advertisements, every minute)
  bool used;
  bool tracked;            // (following) counted as near since nearS
  int16_t flags;
  int8_t txPower;
  uint8_t nServices;
  uint16_t services[MAX_SERVICES];
  uint16_t company;
  char name[BS_NAME_MAX + 1];
  int16_t rssi16;          // smoothed x16
  int8_t rssiMin, rssiMax, rssiLast;
  uint32_t firstS, lastS;  // monotonic s
  uint32_t nearS;          // the start of its continuous presence (gaps < trackerGap)
  uint32_t checkS;         // when the ZIGMon checks (known, the name) last ran
  uint32_t adverts, advAtTick;
  float rate;              // adverts per second, smoothed (tick)
  // (PROTOCOL.md 23.7) the device sheet decodes these when it is opened (ble_decode.h): the last advertisement as
  // heard, and the last that carried readings or a beacon frame (a sensor alternating frames keeps its reading)
  uint8_t rawLen, dataLen;
  uint8_t raw[bleadv::ADV_MAX];
  uint8_t data[bleadv::ADV_MAX];
  uint32_t dataS;          // when that one was heard (monotonic s)
};
// The device's kept advertisements as Adverts (its address and type with them); false when it has none of that one.
bool lastAdvert(const Device& d, bleadv::Advert* out);
bool dataAdvert(const Device& d, bleadv::Advert* out);
inline bool discoverable(const Device& d) { return d.flags >= 0 && (d.flags & 0x03); }

// ---- alerts (B.4) --------------------------------------------------------------------------------------------
enum AlertKind : uint8_t { A_TRACKER = 0, A_SPAM, A_FLOOD, A_IMPERSONATION, A_NEW_TRACKER, A_NEW_DEVICE, N_ALERT_KINDS };
const char* alertName(uint8_t k);   // "tracker_following", "ble_spam", "adv_flood", "impersonation", "new_tracker", "new_device"
const char* alertLevel(uint8_t k);  // "crit" | "warn" | "info"

struct Alert {
  uint32_t seq;
  uint32_t at;             // Unix s (0: the clock is not set)
  uint32_t mono;           // monotonic s
  uint8_t kind;            // AlertKind
  bool hasMac;
  uint8_t mac[6];
  uint8_t devKind;         // the device's Kind (tracker, new_*); spam: the main Popup
  bool separated;
  int8_t rssi;
  uint32_t count;          // tracker: minutes near; spam / flood: addresses in 10 s; else 1
  char name[BS_NAME_MAX + 1]; // the device's name; impersonation: the name of yours it uses
};
// One line: "Unknown AirTag (separated from its owner) near the gateway for 23 min, signal -61 dBm", ...
void alertText(const Alert& a, char* out, size_t cap);

struct Config {
  uint16_t trackerMinutes = 20;      // 5-240
  uint16_t trackerGap = 10;          // min, 1-60: a longer silence starts its time again
  uint16_t spamThreshold = 20;       // distinct popup addresses in 10 s
  uint16_t floodThreshold = 60;      // new addresses in 10 s
  uint32_t holdS = 600;              // the same (kind, address) again only after this
  bool newAlerts = false;            // info: a new stable-address device after the learn period
  uint32_t learnS = 600;
  uint8_t maxOutPerMin = 6;
  uint8_t trust[MAX_TRUST][6] = {};
  uint8_t nTrust = 0;
};

// What ZIGMon knows (core_known.h on the gateway, a fake in the tests). Called from onAdvert only (the gateway's
// lock is held there).
class Known {
 public:
  virtual ~Known() {}
  virtual bool isKnown(const uint8_t mac[6]) = 0;
  // the name of a device ZIGMon has from an address of none of them: true, that device's name into out
  virtual bool nameClash(const char* name, const uint8_t mac[6], char* out, size_t cap) = 0;
};

// One minute of the history.
struct Minute {
  uint16_t devices;        // heard in that minute
  float rate;              // adverts per second over it
};

// What tick() counts, of the devices heard within the last NOW_S.
struct Now {
  uint32_t devices, randomised, publicN, trackers, airtags, separated;
  uint32_t byKind[N_KINDS];
  float rate;              // adverts per second (smoothed)
};

class Db {
 public:
  // The table (zeroed here); cfg copied.
  void init(Device* devs, size_t cap, const Config& cfg);
  void setConfig(const Config& cfg);      // keeps the table, re-marks trusted devices
  const Config& config() const { return cfg_; }
  void setKnown(Known* k) { known_ = k; }
  void clear();                           // the table, the history and the detectors (the alerts stay)
  size_t forgetAlerts();                  // the alerts and their counts; returns how many
  void started(uint32_t nowS);            // the sniffer starts (again): the learn period starts now
  uint32_t startedAt() const { return startS_; }
  uint32_t learnLeft(uint32_t nowS) const { return nowS - startS_ >= cfg_.learnS ? 0 : cfg_.learnS - (nowS - startS_); }

  // An advertisement at nowMs (millis), nowS (monotonic s), unixS (0 unknown).
  void onAdvert(const bleadv::Advert& a, uint32_t nowMs, uint32_t nowS, uint32_t unixS);
  // Once a second: rates, the trackers' time, the history.
  void tick(uint32_t nowS, uint32_t unixS = 0);

  // ---- what it knows ----
  size_t count() const;
  size_t capacity() const { return cap_; }
  const Device* devices(size_t* cap) const { *cap = cap_; return devs_; }
  const Device* find(const uint8_t mac[6]) const;
  bool trusted(const uint8_t mac[6]) const;
  const Now& now() const { return now_; }
  // devices heard within windowS (the entities: 5 min): counts as Now
  void summary(uint32_t nowS, uint32_t windowS, Now* out) const;
  uint32_t advertsTotal() const { return adverts_; }
  uint32_t evicted() const { return evicted_; }
  // the history, i = 0 the minute just over; false past what is kept
  bool minute(size_t i, Minute* out) const;
  size_t minutes() const { return nHist_; }
  // the busiest device now (nullptr: none)
  const Device* busiest(uint32_t nowS) const;

  // ---- alerts ----
  const Alert* alert(size_t i) const;     // 0 = the newest
  size_t alertCount() const { return nAlerts_; }
  uint32_t alertSeq() const { return seq_; }
  uint32_t alertsOf(uint8_t kind) const { return kind < N_ALERT_KINDS ? perKind_[kind] : 0; }
  bool takeOutgoing(uint32_t nowS, Alert* out);
  uint32_t outDropped() const { return outDropped_; }

 private:
  Device* devs_ = nullptr;
  size_t cap_ = 0;
  Config cfg_;
  Known* known_ = nullptr;
  uint32_t startS_ = 0;
  Alert ring_[MAX_ALERTS] = {};
  size_t head_ = 0, nAlerts_ = 0;
  uint32_t seq_ = 0, outSeq_ = 0, outWinS_ = 0, outDropped_ = 0;
  uint8_t outInWin_ = 0;
  uint32_t perKind_[N_ALERT_KINDS] = {};
  struct Held { uint8_t kind; uint8_t mac[6]; uint32_t atS; bool used; };
  static const size_t HELD = 48;
  Held held_[HELD] = {};
  struct PopupSeen { uint8_t mac[6]; uint8_t popup; uint32_t ms; };
  PopupSeen pop_[POPUP_SLOTS] = {};
  size_t popNext_ = 0;
  uint32_t newAddrs_ = 0, newStartMs_ = 0;
  bool newWin_ = false;
  uint32_t adverts_ = 0, advAtTick_ = 0, lastTickS_ = 0, evicted_ = 0;
  bool rateInit_ = false;
  static const uint8_t INFO_PER_MIN = 6;
  uint32_t infoWinS_ = 0;
  uint8_t infoInWin_ = 0;
  bool infoRoom(uint32_t nowS);
  Now now_ = {};
  Minute hist_[HISTORY] = {};
  size_t histHead_ = 0, nHist_ = 0;
  uint32_t minStartS_ = 0, minAdverts_ = 0;
  uint16_t minDevices_ = 0;

  Device* deviceFor(const bleadv::Advert& a, uint32_t nowS, bool* isNew);
  void raise(uint8_t kind, const uint8_t* mac, const Device* d, uint32_t count, const char* name, uint32_t nowS,
             uint32_t unixS);
  bool held(uint8_t kind, const uint8_t* mac, uint32_t nowS);
  void checkTracker(Device& d, uint32_t nowS, uint32_t unixS);
  void onPopup(const uint8_t mac[6], uint8_t popup, uint32_t nowMs, uint32_t nowS, uint32_t unixS);
};

// ---- the pcap (libpcap 2.4, LINKTYPE_BLUETOOTH_LE_LL 251) ---------------------------------------------------------
static const uint32_t LINKTYPE_BLE_LL = 251;
static const uint32_t ACCESS_ADDRESS = 0x8E89BED6;   // the advertising channels'
static const size_t PCAP_GLOBAL = 24, PCAP_REC = 16;
static const size_t PDU_MAX = 4 + 2 + 6 + bleadv::ADV_MAX + 3;   // one advertisement as a link-layer packet
static const size_t PCAP_SNAP = 4 + 2 + 255 + 3;

enum PduType : uint8_t { PDU_ADV_IND = 0, PDU_ADV_NONCONN_IND = 2, PDU_SCAN_RSP = 4 };
// One link-layer packet: the access address, the PDU header (type, TxAdd, length), AdvA (little-endian as on air),
// data (at most bleadv::ADV_MAX), the CRC as three zero bytes. Its length.
size_t llPacket(uint8_t pduType, uint8_t addrType, const uint8_t mac[6], const uint8_t* data, size_t n, uint8_t* out);
// An advertisement as heard: one packet (ADV_IND when it says it is discoverable, else ADV_NONCONN_IND), and when the
// scan response came with it (more than 31 bytes, split at an AD boundary) a SCAN_RSP. Returns how many (1 or 2).
size_t advPackets(const bleadv::Advert& a, uint8_t out[2][PDU_MAX], size_t len[2]);
void pcapGlobal(uint8_t out[PCAP_GLOBAL]);

class PcapRing {
 public:
  void init(uint8_t* buf, size_t cap);
  bool enabled() const { return cap_ > 0; }
  // The advertisement's packets at Unix time sec.usec; false when frozen or off.
  bool append(const bleadv::Advert& a, uint32_t sec, uint32_t usec);
  bool appendPacket(const uint8_t* p, size_t n, uint32_t sec, uint32_t usec);
  void clear();
  void freeze(bool on) { frozen_ = on; }
  bool frozen() const { return frozen_; }
  size_t size() const { return PCAP_GLOBAL + used_; }
  size_t records() const { return n_; }
  size_t capacity() const { return cap_; }
  size_t read(size_t off, uint8_t* out, size_t n) const;
 private:
  uint8_t* buf_ = nullptr;
  size_t cap_ = 0, head_ = 0, used_ = 0, n_ = 0;
  bool frozen_ = false;
  void put(size_t at, const uint8_t* p, size_t n);
  void get(size_t at, uint8_t* p, size_t n) const;
  void dropOldest();
};

// Exponential smoothing of an RSSI kept x16 (first sample: as it is).
inline int16_t smoothRssi(int16_t cur16, int8_t rssi, bool first) {
  return first ? (int16_t)(rssi * 16) : (int16_t)(cur16 + ((rssi * 16 - cur16) / 8));
}

}  // namespace bsniff
}  // namespace gw
