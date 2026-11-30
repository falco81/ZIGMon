// ZIGMon ESP32 Gateway - "your network from ZIGMon" (see core_wifiown.h). Portable.
#include "core_wifiown.h"

#include <ctype.h>
#include <string.h>

#include "core_wifisniff.h"

namespace gw {
namespace wsniff {

namespace {
void cpy(char* d, size_t cap, const char* s) {
  size_t i = 0;
  for (; s && s[i] && i + 1 < cap; i++) d[i] = s[i];
  d[i] = 0;
}
// s contains w, ignoring case
bool has(const char* s, const char* w) {
  size_t n = strlen(w);
  for (; s && *s; s++) {
    size_t i = 0;
    while (i < n && s[i] && tolower((unsigned char)s[i]) == tolower((unsigned char)w[i])) i++;
    if (i == n) return true;
  }
  return false;
}
bool zeroMac(const uint8_t* m) { return (m[0] | m[1] | m[2] | m[3] | m[4] | m[5]) == 0; }
}  // namespace

bool familyMatch(const uint8_t m[6], const uint8_t b[6]) {
  if (!m || !b || isMulticast(m) || isMulticast(b) || zeroMac(m)) return false;
  if (memcmp(m + 1, b + 1, 4) != 0) return false;                    // octets 2-5: the hardware
  bool first = b[0] == m[0] || ((b[0] & 0x02) && (b[0] & 0xF0) == (m[0] & 0xF0));
  bool last = (b[5] & 0xF0) == (m[5] & 0xF0);
  return first && last;
}

uint8_t secFromText(const char* s) {
  if (!s || !*s) return OWN_SEC_UNKNOWN;
  if (has(s, "wpa3")) return has(s, "wpa2") ? SEC_WPA2_WPA3 : SEC_WPA3;
  if (has(s, "wpa2") || has(s, "wpapsk") || has(s, "wpaeap")) return SEC_WPA2;
  if (has(s, "owe")) return SEC_OWE;
  if (has(s, "wpa")) return SEC_WPA;
  if (has(s, "wep")) return SEC_WEP;
  if (has(s, "open") || has(s, "none")) return SEC_OPEN;
  return OWN_SEC_UNKNOWN;
}

uint8_t bandsFromText(const char* s) {
  uint8_t b = 0;
  if (!s) return 0;
  char tok[8];
  size_t n = 0;
  for (const char* p = s;; p++) {
    if (*p == '/' || *p == ',' || *p == ' ' || *p == ';' || !*p) {
      tok[n] = 0;
      for (size_t i = 0; i < n; i++) tok[i] = (char)tolower((unsigned char)tok[i]);
      if (!strcmp(tok, "2.4") || !strcmp(tok, "2") || !strcmp(tok, "2g") || !strcmp(tok, "2.4g") || !strcmp(tok, "ng")) b |= BAND_24;
      else if (!strcmp(tok, "5") || !strcmp(tok, "5g") || !strcmp(tok, "na")) b |= BAND_5;
      else if (!strcmp(tok, "6") || !strcmp(tok, "6g") || !strcmp(tok, "6e")) b |= BAND_6;
      else if (!strcmp(tok, "both")) b |= BAND_24 | BAND_5;
      n = 0;
      if (!*p) break;
    } else if (n < sizeof tok - 1) {
      tok[n++] = *p;
    }
  }
  return b;
}

uint8_t secFloor(uint8_t configured, bool own) {
  if (configured == OWN_SEC_UNKNOWN || configured > SEC_OWE) return 0xFF;
  if (own && configured == SEC_WPA2_WPA3) return secRank(SEC_WPA2);
  return secRank(configured);
}

void OwnNet::clear() {
  memset(ssids_, 0, sizeof ssids_);
  memset(aps_, 0, sizeof aps_);
  memset(bssids_, 0, sizeof bssids_);
  nSsid_ = nAp_ = nBssid_ = dropped_ = 0;
  at_ = 0;
  source_[0] = 0;
  ch24_ = 0;
  memset(chHi_, 0, sizeof chHi_);
  have_ = false;
}

void OwnNet::start(uint32_t atUnix, const char* source) {
  clear();
  at_ = atUnix;
  cpy(source_, sizeof source_, source && *source ? source : "unifi");
}

bool OwnNet::addSsid(const char* ssid, const char* sec, bool pmfRequired, const char* bands, bool hidden) {
  if (!ssid || !*ssid || strlen(ssid) > 32) { dropped_++; return false; }
  if (ssidIndex(ssid) >= 0) return true;    // the same name twice (a WLAN per band): one entry, the first
  if (nSsid_ >= OWN_MAX_SSIDS) { dropped_++; return false; }
  OwnSsid& o = ssids_[nSsid_++];
  cpy(o.ssid, sizeof o.ssid, ssid);
  o.sec = secFromText(sec);
  o.pmfRequired = pmfRequired;
  o.hidden = hidden;
  o.bands = bandsFromText(bands);
  return true;
}

uint8_t OwnNet::addAp(const char* name, const uint8_t mac[6]) {
  if (!mac || isMulticast(mac) || zeroMac(mac)) { dropped_++; return OWN_NO_AP; }
  for (size_t i = 0; i < nAp_; i++)
    if (memcmp(aps_[i].mac, mac, 6) == 0) return (uint8_t)i;
  if (nAp_ >= OWN_MAX_APS || nBssid_ >= OWN_MAX_BSSIDS) { dropped_++; return OWN_NO_AP; }
  OwnAp& a = aps_[nAp_];
  cpy(a.name, sizeof a.name, name);
  memcpy(a.mac, mac, 6);
  OwnBssid& b = bssids_[nBssid_++];
  memcpy(b.mac, mac, 6);
  b.family = true;
  b.ap = (uint8_t)nAp_;
  return (uint8_t)nAp_++;
}

bool OwnNet::addBssid(const uint8_t bssid[6], uint8_t ap) {
  if (!bssid || isMulticast(bssid) || zeroMac(bssid)) { dropped_++; return false; }
  for (size_t i = 0; i < nBssid_; i++)
    if (!bssids_[i].family && memcmp(bssids_[i].mac, bssid, 6) == 0) return true;
  if (nBssid_ >= OWN_MAX_BSSIDS) { dropped_++; return false; }
  OwnBssid& b = bssids_[nBssid_++];
  memcpy(b.mac, bssid, 6);
  b.family = false;
  b.ap = ap < nAp_ ? ap : OWN_NO_AP;
  return true;
}

void OwnNet::addChannel(int ch) {
  if (ch >= 1 && ch <= 14) ch24_ |= (uint16_t)(1u << ch);
  else if (ch > 14 && ch < 256) chHi_[ch / 8] |= (uint8_t)(1u << (ch % 8));
}

size_t OwnNet::channelsOther() const {
  size_t n = 0;
  for (uint8_t b : chHi_)
    for (uint8_t v = b; v; v &= (uint8_t)(v - 1)) n++;
  return n;
}

int OwnNet::ssidIndex(const char* name) const {
  if (!name || !*name) return -1;
  for (size_t i = 0; i < nSsid_; i++)
    if (strcmp(ssids_[i].ssid, name) == 0) return (int)i;
  return -1;
}

const OwnBssid* OwnNet::match(const uint8_t bssid[6]) const {
  if (!have_ || !bssid) return nullptr;
  for (size_t i = 0; i < nBssid_; i++)
    if (!bssids_[i].family && memcmp(bssids_[i].mac, bssid, 6) == 0) return &bssids_[i];
  for (size_t i = 0; i < nBssid_; i++)
    if (bssids_[i].family && familyMatch(bssids_[i].mac, bssid)) return &bssids_[i];
  return nullptr;
}

const char* OwnNet::apName(const OwnBssid* m) const {
  if (!m || m->ap >= nAp_) return "";
  return aps_[m->ap].name;
}

}  // namespace wsniff
}  // namespace gw
