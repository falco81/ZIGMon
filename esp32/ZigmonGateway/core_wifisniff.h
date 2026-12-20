// ZIGMon ESP32 Gateway - the Wi-Fi sniffer's 802.11 parsing (1.3.0). Portable: no Arduino, no ESP-IDF;
// unit-tested natively in esp32/tests/test_wifisniff.cpp against hand-built frames.
//
// What it reads of a frame the radio heard in promiscuous mode (mod_wifisniff.cpp):
//   * the MAC header: type, subtype, the DS bits, duration, the addresses, the header's length;
//   * a beacon or probe response's body: SSID (hidden detection), channel, beacon interval, security
//     (Open / WEP / WPA / WPA2 / WPA3 / WPA2+WPA3 / OWE, PMF capable / required, enterprise), HT / VHT / HE,
//     the channel width, the spatial streams, the country, BSS Load (stations, utilisation);
//   * a probe request's SSID; a deauthentication's or disassociation's reason;
//   * whether a data frame is EAPOL (a WPA handshake) - only to count it: no key material is ever kept.
// What may be kept of a frame (keepLen): management and control frames (up to a cap), and of a data frame
// its 802.11 header only - never a payload; an EAPOL frame is a data frame, so its header only too.
// How long a frame kept the air busy (airtimeUs), and the vendor of a MAC address (a compact table of
// common makers; a locally administered address is "randomised").
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace wsniff {

enum FType : uint8_t { T_MGMT = 0, T_CTRL = 1, T_DATA = 2, T_EXT = 3 };
enum MgmtSub : uint8_t {
  ST_ASSOC_REQ = 0, ST_ASSOC_RESP = 1, ST_REASSOC_REQ = 2, ST_REASSOC_RESP = 3, ST_PROBE_REQ = 4,
  ST_PROBE_RESP = 5, ST_BEACON = 8, ST_ATIM = 9, ST_DISASSOC = 10, ST_AUTH = 11, ST_DEAUTH = 12, ST_ACTION = 13,
};
enum CtrlSub : uint8_t { CT_BAR = 8, CT_BA = 9, CT_PSPOLL = 10, CT_RTS = 11, CT_CTS = 12, CT_ACK = 13 };

// The largest part of a management frame the callback copies (a beacon's information elements).
static const size_t MGMT_CAP = 512;
// The LLC/SNAP header after a data frame's MAC header (read for EAPOL, never kept).
static const size_t LLC_LEN = 8;

struct Header {
  uint8_t type;        // FType
  uint8_t subtype;
  bool toDs, fromDs, retry, prot, order, qos;
  uint16_t duration;   // the Duration/ID field (us when < 32768)
  const uint8_t* a1;   // receiver
  const uint8_t* a2;   // transmitter (nullptr for CTS / ACK)
  const uint8_t* a3;
  const uint8_t* a4;   // WDS / mesh only
  uint16_t seq;
  uint8_t len;         // the MAC header's length (24, 26, 30, 32, ... ; 10 / 16 for control frames)
};

// The MAC header of frame f (n bytes, without the FCS). False when it is too short for its kind.
bool parseHeader(const uint8_t* f, size_t n, Header* h);
size_t headerLen(const uint8_t* f, size_t n);          // 0 when too short
// What the promiscuous callback copies of a frame of n bytes: a management frame up to MGMT_CAP, a control
// frame whole, a data frame its header plus LLC_LEN (to tell EAPOL) - nothing of its payload beyond that.
size_t captureLen(const uint8_t* f, size_t n);
// What may be kept (the pcap ring) of a frame of n bytes: management / control up to cap; data: the header only.
size_t keepLen(const uint8_t* f, size_t n, size_t cap);
// The BSSID a frame is about (beacons, data frames by their DS bits); nullptr when it names none.
const uint8_t* bssidOf(const Header& h);
// A data frame's station (the side that is not the AP) and the AP; false for WDS or no-DS frames.
bool stationOf(const Header& h, const uint8_t** sta, const uint8_t** ap);
// An unencrypted data frame whose LLC/SNAP says EtherType 0x888E (EAPOL).
bool isEapol(const uint8_t* f, size_t n);

// ---- security ----------------------------------------------------------------------------------
enum Sec : uint8_t { SEC_OPEN = 0, SEC_WEP, SEC_WPA, SEC_WPA2, SEC_WPA2_WPA3, SEC_WPA3, SEC_OWE };
const char* secName(uint8_t s);   // "Open", "WEP", "WPA", "WPA2", "WPA2/WPA3", "WPA3", "OWE"
// How strong it is, for "weaker security than your network's" (Open 0 ... WPA3 5).
uint8_t secRank(uint8_t s);

struct ApInfo {
  char ssid[33];          // NUL-terminated; printable bytes as they are
  uint8_t ssidLen;        // as sent (0 or all NUL bytes: hidden)
  bool hidden;
  uint8_t channel;        // DS Parameter Set, else HT Operation's primary channel, 0 unknown
  uint16_t beaconInt;     // TU
  uint16_t capab;         // the capability field
  uint8_t sec;            // Sec
  bool enterprise;        // 802.1X AKM
  bool pmfCapable, pmfRequired;
  bool ht, vht, he;
  uint16_t width;         // MHz: 20, 40, 80, 160
  uint8_t streams;        // spatial streams (HT MCS set), 0 unknown
  char country[3];        // "CZ", "" unknown
  int16_t stations;       // BSS Load's station count, -1 unknown
  int16_t chanUtil;       // BSS Load's channel utilisation in %, -1 unknown
  bool wps;
};
// A beacon's or probe response's fields. False when it is not one or too short.
bool parseBeacon(const uint8_t* f, size_t n, ApInfo* out);
// A probe request's SSID (out[33]); *wildcard when it asks for any network. False when it is not one.
bool parseProbeReq(const uint8_t* f, size_t n, char out[33], bool* wildcard);
// The reason code of a deauthentication / disassociation (0 when it is not one).
uint16_t reasonCode(const uint8_t* f, size_t n);

// ---- air time ----------------------------------------------------------------------------------------
// How long a frame of `bytes` (with its FCS) kept the channel busy, in us, from the radio's rx metadata:
// sigMode 0 non-HT (rate: the ESP-IDF rate code), 1 HT, 3 VHT (mcs), cwb 40 MHz, sgi short guard interval.
// (1.7.0) sigMode 4: HE (Wi-Fi 6, an ESP32-C5), its MCS unknown: HE-MCS 7, one stream, 20 MHz.
uint32_t airtimeUs(uint16_t bytes, uint8_t sigMode, uint8_t rate, uint8_t mcs, bool cwb, bool sgi);
// The non-HT rate code's speed in kbit/s (0 unknown).
uint32_t legacyKbps(uint8_t rate);

// ---- addresses --------------------------------------------------------------------------------------
inline bool isMulticast(const uint8_t* m) { return (m[0] & 1) != 0; }
// Locally administered: phones' and laptops' private (randomised) addresses.
inline bool isRandomised(const uint8_t* m) { return (m[0] & 2) != 0 && !isMulticast(m); }
bool isBroadcast(const uint8_t* m);
const char* vendorOf(const uint8_t* m);    // nullptr when unknown or randomised
size_t vendorCount();                       // the table's entries (for the tests)
void vendorOui(size_t i, uint8_t out[3]);   // ... and the i-th one's OUI
void macStr(const uint8_t* m, char out[18]);   // "AA:BB:CC:DD:EE:FF"
bool parseMac(const char* s, uint8_t out[6]);  // also "aa-bb-...", "aabbccddeeff"

}  // namespace wsniff
}  // namespace gw
