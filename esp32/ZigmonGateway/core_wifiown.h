// ZIGMon ESP32 Gateway - "your network from ZIGMon" for the Wi-Fi sniffer's security monitor (PROTOCOL.md 18.5).
// Portable (no Arduino, no ESP-IDF); unit-tested natively in esp32/tests/test_wifisniff.cpp.
//
// ZIGMon reads the user's UniFi controller (opt-in there, an administrator's setting) and pushes a compact
// description of the user's own Wi-Fi to each paired gateway with the wifisniff module: the WLANs (SSID, the
// configured security, PMF required, bands) and every own access point (its name, its MAC, the per-radio BSSIDs
// when the controller lists them, the channels it uses). Kept in RAM (PSRAM) only - a restart forgets it until
// ZIGMon sends it again after the next hello.
//
// What it decides (Db::onBeacon, core_wifisniffdb.cpp): an access point beaconing one of your SSIDs is YOURS when
// its BSSID is in the list - exactly, or in the "AP MAC family" of an own access point (familyMatch) - AND its
// security is not below the WLAN's configured one. Your SSID on a BSSID outside the list is still an evil twin;
// your SSID with weaker security than configured is still a "twin with weaker security", whatever its BSSID.
//
// The AP MAC family (familyMatch): UniFi derives the BSSIDs of an access point's radios and SSIDs from the access
// point's own MAC: the middle four octets stay, the first octet gets the locally administered bit (0x02) and its
// low nibble varies, and some models number the radios in the last octet's low nibble. So a BSSID is in the family
// of MAC m when: both are unicast; octets 2-5 equal m's; octet 1 equals m's, or has the locally administered bit set
// and the same high nibble; and octet 6 has m's high nibble. Exact BSSIDs (the controller's vap_table) need no rule.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace wsniff {

static const size_t OWN_MAX_SSIDS = 32;
static const size_t OWN_MAX_APS = 64;
static const size_t OWN_MAX_BSSIDS = 256;    // exact BSSIDs and AP MAC families together
static const uint8_t OWN_SEC_UNKNOWN = 0xFF;
static const uint8_t OWN_NO_AP = 0xFF;

enum OwnBand : uint8_t { BAND_24 = 1, BAND_5 = 2, BAND_6 = 4 };

struct OwnSsid {
  char ssid[33];
  uint8_t sec;           // Sec (core_wifisniff.h), OWN_SEC_UNKNOWN when the controller did not say
  bool pmfRequired;
  bool hidden;
  uint8_t bands;         // OwnBand bits, 0 unknown
};

struct OwnBssid {
  uint8_t mac[6];
  bool family;           // true: an access point's MAC (its family matches); false: one exact BSSID
  uint8_t ap;            // the access point (index into aps), OWN_NO_AP when none
};

struct OwnAp {
  char name[33];
  uint8_t mac[6];
};

// A BSSID in the AP MAC family of mac (see above). An exact match is in the family too.
bool familyMatch(const uint8_t mac[6], const uint8_t bssid[6]);
// "WPA2/WPA3", "WPA3", "WPA2", "WPA2 Enterprise", "WPA", "WEP", "OWE", "Open" (any case; also "wpa2_wpa3_personal",
// "wpapsk", "none") -> Sec; OWN_SEC_UNKNOWN for "" or anything else.
uint8_t secFromText(const char* s);
// "2.4/5", "2.4,5,6", "5" -> OwnBand bits (0: unknown).
uint8_t bandsFromText(const char* s);
// The floor an access point's security must reach: for one of yours (own) a WPA2/WPA3 network may beacon WPA2 (an
// access point that falls back); for any other BSSID the configured security itself. 0xFF: no floor (unknown).
uint8_t secFloor(uint8_t configured, bool own);

class OwnNet {
 public:
  void clear();                     // nothing known (have() false)
  // Filling: start(), then add*, then done(). Bounds: OWN_MAX_*; what does not fit is counted in dropped().
  void start(uint32_t atUnix, const char* source);
  bool addSsid(const char* ssid, const char* sec, bool pmfRequired, const char* bands, bool hidden);
  // An access point: its family (its MAC) and its name; returns its index or OWN_NO_AP (no room, a bad MAC).
  uint8_t addAp(const char* name, const uint8_t mac[6]);
  bool addBssid(const uint8_t bssid[6], uint8_t ap);    // one exact BSSID of access point ap (OWN_NO_AP: none)
  void addChannel(int ch);                              // a channel in use (2.4 GHz 1-14 kept as a mask; others counted)
  void done() { have_ = true; }

  bool have() const { return have_; }
  uint32_t at() const { return at_; }                   // Unix s when ZIGMon read the controller (0 unknown)
  const char* source() const { return source_; }        // "unifi"
  size_t ssidCount() const { return nSsid_; }
  size_t apCount() const { return nAp_; }
  size_t bssidCount() const { return nBssid_; }         // exact BSSIDs and families
  size_t dropped() const { return dropped_; }
  uint16_t channels24() const { return ch24_; }         // bit n = channel n in use
  size_t channelsOther() const;                         // 5 / 6 GHz channels in use (count)
  const OwnSsid* ssid(size_t i) const { return i < nSsid_ ? &ssids_[i] : nullptr; }
  const OwnAp* ap(size_t i) const { return i < nAp_ ? &aps_[i] : nullptr; }

  int ssidIndex(const char* name) const;                // -1 when not one of yours
  // The entry bssid matches (an exact BSSID first, then an access point's family); nullptr when none.
  const OwnBssid* match(const uint8_t bssid[6]) const;
  // The name of the access point a match belongs to ("" when none).
  const char* apName(const OwnBssid* m) const;

 private:
  OwnSsid ssids_[OWN_MAX_SSIDS] = {};
  OwnAp aps_[OWN_MAX_APS] = {};
  OwnBssid bssids_[OWN_MAX_BSSIDS] = {};
  size_t nSsid_ = 0, nAp_ = 0, nBssid_ = 0, dropped_ = 0;
  uint32_t at_ = 0;
  char source_[12] = {};
  uint16_t ch24_ = 0;
  uint8_t chHi_[32] = {};                               // channels 15-255 (5 / 6 GHz), a bit per channel
  bool have_ = false;
};

}  // namespace wsniff
}  // namespace gw
