// ZIGMon ESP32 Gateway - what the Bluetooth sniffer knows (see core_blesniffdb.h). Portable.
#include "core_blesniffdb.h"

#include <stdio.h>
#include <string.h>

#include "ble_decode.h"

namespace gw {
namespace bsniff {

namespace {
const uint8_t ZERO[6] = {0, 0, 0, 0, 0, 0};
inline bool same(const uint8_t* a, const uint8_t* b) { return memcmp(a, b, 6) == 0; }
void cpy(char* d, size_t cap, const char* s) {
  size_t i = 0;
  for (; s && s[i] && i + 1 < cap; i++) d[i] = s[i];
  d[i] = 0;
}
void macText(const uint8_t m[6], char out[18]) {
  snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}
inline void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
}  // namespace

// ---- addresses -------------------------------------------------------------------------------------------------

uint8_t addrKind(uint8_t addrType, const uint8_t mac[6]) {
  if (addrType == 0) return AK_PUBLIC;
  switch (mac[0] >> 6) {
    case 3: return AK_STATIC;
    case 1: return AK_RPA;
    case 0: return AK_NRPA;
    default: return AK_STATIC;   // 10: reserved - kept as it is (not randomised by the rules)
  }
}

const char* addrKindName(uint8_t k) {
  static const char* const N[] = {"public", "static", "rpa", "nrpa"};
  return k < 4 ? N[k] : "public";
}

// ---- kinds -----------------------------------------------------------------------------------------------------

namespace {
struct KindRow { const char* name; const char* words; };
const KindRow kKinds[N_KINDS] = {
    {"generic", "Bluetooth device"},     {"airtag", "Apple AirTag"},          {"findmy", "Apple Find My accessory"},
    {"apple", "Apple device"},           {"airpods", "AirPods"},              {"ibeacon", "iBeacon"},
    {"eddystone", "Eddystone beacon"},   {"altbeacon", "AltBeacon"},          {"smarttag", "Samsung SmartTag"},
    {"samsung", "Samsung device"},       {"tile", "Tile tracker"},            {"chipolo", "Chipolo tracker"},
    {"fastpair", "Google Fast Pair"},    {"google", "Google device"},         {"swiftpair", "Microsoft Swift Pair"},
    {"microsoft", "Microsoft device"},   {"mibeacon", "Xiaomi MiBeacon"},     {"bthome", "BTHome sensor"},
    {"shelly", "Shelly BLU"},            {"tuya", "Tuya device"},             {"yeelock", "Yeelock lock"},
    {"govee", "Govee sensor"},           {"hid", "Keyboard / mouse"},         {"heart", "Heart-rate sensor"},
};
// the tracker's word in an alert's sentence
const char* trackerWord(uint8_t k) {
  switch (k) {
    case K_AIRTAG: return "AirTag";
    case K_FINDMY: return "Find My accessory";
    case K_SMARTTAG: return "Samsung SmartTag";
    case K_TILE: return "Tile tracker";
    case K_CHIPOLO: return "Chipolo tracker";
    default: return k < N_KINDS ? kKinds[k].words : "device";
  }
}
}  // namespace

const char* kindName(uint8_t k) { return k < N_KINDS ? kKinds[k].name : "generic"; }
const char* kindWords(uint8_t k) { return k < N_KINDS ? kKinds[k].words : kKinds[0].words; }
bool isTracker(uint8_t k) { return k == K_AIRTAG || k == K_FINDMY || k == K_SMARTTAG || k == K_TILE || k == K_CHIPOLO; }

const char* popupWords(uint8_t p) {
  switch (p) {
    case P_APPLE: return "Apple pairing popups";
    case P_FASTPAIR: return "Google Fast Pair popups";
    case P_SWIFTPAIR: return "Microsoft Swift Pair popups";
    case P_SAMSUNG: return "Samsung popups";
    default: return "pairing popups";
  }
}

namespace {
enum SvcBit : uint32_t {
  S_EDDYSTONE = 1u << 0, S_SMARTTAG = 1u << 1, S_TILE = 1u << 2, S_CHIPOLO = 1u << 3, S_FASTPAIR = 1u << 4,
  S_MIBEACON = 1u << 5, S_BTHOME = 1u << 6, S_TUYA = 1u << 7, S_HID = 1u << 8, S_HEART = 1u << 9,
};
uint32_t svcBit(uint16_t u) {
  switch (u) {
    case 0xFEAA: return S_EDDYSTONE;
    case 0xFD5A: return S_SMARTTAG;
    case 0xFEED: case 0xFEEC: return S_TILE;
    case 0xFE33: case 0xFE65: return S_CHIPOLO;
    case 0xFE2C: return S_FASTPAIR;
    case 0xFE95: return S_MIBEACON;
    case 0xFCD2: return S_BTHOME;
    case 0xFD50: case 0xA201: return S_TUYA;
    case 0x1812: return S_HID;
    case 0x180D: return S_HEART;
    default: return 0;
  }
}
void addSvc(Info* o, uint16_t u, uint32_t* bits) {
  *bits |= svcBit(u);
  for (uint8_t i = 0; i < o->nServices; i++)
    if (o->services[i] == u) return;
  if (o->nServices < MAX_SERVICES) o->services[o->nServices++] = u;
}
}  // namespace

void classify(const bleadv::Advert& a, Info* o) {
  memset(o, 0, sizeof *o);
  o->kind = K_GENERIC;
  o->company = 0xFFFF;
  o->flags = -1;
  o->txPower = -128;
  uint32_t bits = 0;
  const uint8_t* m = nullptr;   // the manufacturer data after the company id
  size_t mn = 0;
  bool nameComplete = false;
  size_t pos = 0;
  bleadv::Ad ad;
  while (bleadv::next(a.data, a.len, &pos, &ad)) {
    switch (ad.type) {
      case 0x01:
        if (ad.n >= 1 && o->flags < 0) o->flags = ad.p[0];
        break;
      case 0x02: case 0x03:
        for (size_t i = 0; i + 1 < ad.n; i += 2) addSvc(o, bleadv::le16(ad.p + i), &bits);
        break;
      case 0x16:
        if (ad.n >= 2) addSvc(o, bleadv::le16(ad.p), &bits);
        break;
      case 0x0A:
        if (ad.n >= 1 && o->txPower == -128) o->txPower = (int8_t)ad.p[0];
        break;
      case 0x08: case 0x09: {
        if (!ad.n || (o->haveName && (nameComplete || ad.type == 0x08))) break;   // complete over shortened
        size_t k = 0;
        for (; k < ad.n && k < BS_NAME_MAX; k++) {
          uint8_t c = ad.p[k];
          o->name[k] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
        }
        o->name[k] = 0;
        o->haveName = true;
        nameComplete = ad.type == 0x09;
        break;
      }
      case 0xFF:
        if (ad.n >= 2 && o->company == 0xFFFF) {
          o->company = bleadv::le16(ad.p);
          m = ad.p + 2;
          mn = ad.n - 2u;
        }
        break;
      default: break;
    }
  }
  // Apple Continuity: a list of [type][length][data]
  uint8_t apple = K_GENERIC;
  if (o->company == 0x004C && m) {
    bool findmy = false, ibeacon = false, airpods = false;
    for (size_t i = 0; i + 1 < mn;) {
      uint8_t t = m[i], l = m[i + 1];
      if (t == 0x12) {   // offline finding: 0x19 (25) bytes = the full key, separated from its owner
        findmy = true;
        o->separated = l == 0x19;
        uint8_t st = i + 2 < mn ? m[i + 2] : 0;
        apple = ((st >> 4) & 0x03) == 0x01 ? K_AIRTAG : K_FINDMY;
      } else if (t == 0x02 && l == 0x15) {
        ibeacon = true;
      } else if (t == 0x07) {   // proximity pairing (AirPods): a popup
        airpods = true;
        o->popup = P_APPLE;
      } else if (t == 0x0F) {   // nearby action: a popup ("Set up new iPhone", ...)
        o->popup = P_APPLE;
      }
      i += 2u + l;
    }
    if (!findmy) apple = ibeacon ? K_IBEACON : airpods ? K_AIRPODS : K_APPLE;
  }
  bool swift = false, samsungPopup = false;
  if (o->company == 0x0006 && m && mn >= 3 && m[0] == 0x03 && m[1] == 0x00 && m[2] == 0x80) swift = true;
  if (o->company == 0x0075 && m && mn >= 4 && m[0] == 0x01 && m[1] == 0x00 && m[2] == 0x02 && m[3] == 0x00) samsungPopup = true;
  if (swift) o->popup = P_SWIFTPAIR;
  else if (samsungPopup) o->popup = P_SAMSUNG;
  if ((bits & S_FASTPAIR) && !o->popup) o->popup = P_FASTPAIR;
  bool alt = m && mn >= 2 && m[0] == 0xBE && m[1] == 0xAC;
  bool yee = o->haveName && strncmp(o->name, "EL_", 3) == 0;
  // (1.11.2) a Shelly BLU device's own model name ("SBHT-203C", "SBBT-102C", "SBDW-002C"...): its BTHome frames
  // carry no company id, only some of its adverts do - by the name it is a Shelly BLU whichever frame came
  bool shellyName = o->haveName && o->name[0] == 'S' && o->name[1] == 'B' && o->name[2] >= 'A' && o->name[2] <= 'Z' &&
                    o->name[3] >= 'A' && o->name[3] <= 'Z' && o->name[4] == '-';

  uint8_t k = K_GENERIC;
  if (apple == K_AIRTAG || apple == K_FINDMY) k = apple;
  else if (bits & S_SMARTTAG) k = K_SMARTTAG;
  else if (bits & S_TILE) k = K_TILE;
  else if (bits & S_CHIPOLO) k = K_CHIPOLO;
  else if (apple == K_IBEACON) k = K_IBEACON;
  else if (bits & S_EDDYSTONE) k = K_EDDYSTONE;
  else if (alt) k = K_ALTBEACON;
  else if (bits & S_FASTPAIR) k = K_FASTPAIR;
  else if (swift) k = K_SWIFTPAIR;
  else if (apple == K_AIRPODS) k = K_AIRPODS;
  else if (o->company == 0x0BA9 || ((bits & S_BTHOME) && shellyName)) k = K_SHELLY;
  else if (bits & S_MIBEACON) k = K_MIBEACON;
  else if (bits & S_BTHOME) k = K_BTHOME;
  else if (bits & S_TUYA) k = K_TUYA;
  else if (yee) k = K_YEELOCK;
  else if (o->company == 0xEC88) k = K_GOVEE;
  else if (bits & S_HID) k = K_HID;
  else if (bits & S_HEART) k = K_HEART;
  else if (apple == K_APPLE) k = K_APPLE;
  else if (o->company == 0x0075) k = K_SAMSUNG;
  else if (o->company == 0x00E0) k = K_GOOGLE;
  else if (o->company == 0x0006) k = K_MICROSOFT;
  o->kind = k;
}

// ---- vendors ---------------------------------------------------------------------------------------------------

namespace {
struct Co { uint16_t id; const char* name; };
// Bluetooth SIG company identifiers (sorted). 0xEC88 is not the SIG's: Govee's sensors put it there.
const Co kCo[] = {
    {0x0001, "Nokia"}, {0x0002, "Intel"}, {0x0006, "Microsoft"}, {0x0008, "Motorola"}, {0x000A, "Qualcomm"},
    {0x000D, "Texas Instruments"}, {0x000F, "Broadcom"}, {0x001D, "Qualcomm"}, {0x004C, "Apple"},
    {0x0057, "Harman (JBL)"}, {0x0059, "Nordic Semiconductor"}, {0x005D, "Realtek"}, {0x006B, "Polar"},
    {0x0075, "Samsung"}, {0x0087, "Garmin"}, {0x009E, "Bose"}, {0x00C4, "LG"}, {0x00CC, "Beats"}, {0x00D1, "Polar"},
    {0x00E0, "Google"}, {0x012D, "Sony"}, {0x0131, "Cypress"}, {0x0157, "Anhui Huami"}, {0x0171, "Amazon"},
    {0x018E, "Google"}, {0x01AB, "Meta"}, {0x01DA, "Logitech"}, {0x01DD, "Philips"}, {0x0211, "Telink"},
    {0x0224, "Fitbit (Google)"}, {0x027D, "Huawei"}, {0x02E5, "Espressif"}, {0x02FF, "Silicon Labs"},
    {0x0310, "SGL Italia"}, {0x038F, "Xiaomi"}, {0x0499, "Ruuvi"}, {0x058E, "Meta"}, {0x05A7, "Sonos"},
    {0x067C, "Tile"}, {0x072F, "OnePlus"}, {0x07D0, "Tuya"}, {0x0822, "OnePlus"}, {0x08C3, "Chipolo"},
    {0x0969, "SwitchBot"}, {0x0B27, "Aqara"}, {0x0BA9, "Shelly (Allterco)"}, {0xEC88, "Govee"},
};
}  // namespace

const char* vendorName(uint16_t c) {
  size_t lo = 0, hi = sizeof kCo / sizeof kCo[0];
  while (lo < hi) {
    size_t mid = (lo + hi) / 2;
    if (kCo[mid].id < c) lo = mid + 1;
    else hi = mid;
  }
  return lo < sizeof kCo / sizeof kCo[0] && kCo[lo].id == c ? kCo[lo].name : nullptr;
}

void vendorWords(uint16_t c, char* out, size_t cap) {
  if (!cap) return;
  if (c == 0xFFFF) { out[0] = 0; return; }
  const char* v = vendorName(c);
  if (v) cpy(out, cap, v);
  else snprintf(out, cap, "Company 0x%04X", (unsigned)c);
}

// ---- alerts ----------------------------------------------------------------------------------------------------

const char* alertName(uint8_t k) {
  static const char* const N[N_ALERT_KINDS] = {"tracker_following", "ble_spam", "adv_flood", "impersonation", "new_tracker",
                                               "new_device"};
  return k < N_ALERT_KINDS ? N[k] : "?";
}

const char* alertLevel(uint8_t k) {
  switch (k) {
    case A_TRACKER: case A_SPAM: case A_IMPERSONATION: return "crit";
    case A_FLOOD: return "warn";
    default: return "info";
  }
}

void alertText(const Alert& a, char* out, size_t cap) {
  if (!cap) return;
  char m[18] = "";
  if (a.hasMac) macText(a.mac, m);
  const char* sep = a.separated ? " (separated from its owner)" : "";
  switch (a.kind) {
    case A_TRACKER:
      snprintf(out, cap, "Unknown %s%s near the gateway for %lu min, signal %d dBm", trackerWord(a.devKind), sep,
               (unsigned long)a.count, (int)a.rssi);
      break;
    case A_SPAM:
      snprintf(out, cap, "Bluetooth popup spam: %lu addresses in 10 s (%s)", (unsigned long)a.count, popupWords(a.devKind));
      break;
    case A_FLOOD:
      snprintf(out, cap, "Bluetooth advertising flood: %lu new addresses in 10 s", (unsigned long)a.count);
      break;
    case A_IMPERSONATION:
      snprintf(out, cap, "Something is using the name of your device \"%s\" from another address", a.name);
      break;
    case A_NEW_TRACKER:
      snprintf(out, cap, "New tracker heard: %s%s, %s, signal %d dBm", trackerWord(a.devKind), sep, m, (int)a.rssi);
      break;
    case A_NEW_DEVICE:
      if (a.name[0])
        snprintf(out, cap, "New Bluetooth device: %s \"%s\", %s, signal %d dBm", kindWords(a.devKind), a.name, m, (int)a.rssi);
      else snprintf(out, cap, "New Bluetooth device: %s, %s, signal %d dBm", kindWords(a.devKind), m, (int)a.rssi);
      break;
    default: snprintf(out, cap, "?"); break;
  }
}

// ---- Db: setup -------------------------------------------------------------------------------------------------

void Db::init(Device* devs, size_t cap, const Config& cfg) {
  devs_ = devs;
  cap_ = devs ? cap : 0;
  cfg_ = cfg;
  clear();
}

void Db::setConfig(const Config& cfg) {
  cfg_ = cfg;
  for (size_t i = 0; i < cap_; i++)
    if (devs_[i].used) devs_[i].trusted = trusted(devs_[i].mac);
}

void Db::clear() {
  if (devs_) memset(devs_, 0, sizeof(Device) * cap_);
  memset(held_, 0, sizeof held_);
  memset(pop_, 0, sizeof pop_);
  popNext_ = 0;
  newAddrs_ = newStartMs_ = 0;
  newWin_ = false;
  adverts_ = advAtTick_ = lastTickS_ = evicted_ = 0;
  rateInit_ = false;
  infoWinS_ = 0;
  infoInWin_ = 0;
  memset(&now_, 0, sizeof now_);
  memset(hist_, 0, sizeof hist_);
  histHead_ = nHist_ = 0;
  minStartS_ = minAdverts_ = 0;
  minDevices_ = 0;
}

size_t Db::forgetAlerts() {
  size_t n = nAlerts_;
  memset(ring_, 0, sizeof ring_);
  head_ = nAlerts_ = 0;
  outSeq_ = seq_;
  memset(perKind_, 0, sizeof perKind_);
  return n;
}

void Db::started(uint32_t nowS) {
  startS_ = nowS;
  minStartS_ = nowS;
  minAdverts_ = 0;
}

bool Db::trusted(const uint8_t mac[6]) const {
  for (uint8_t i = 0; i < cfg_.nTrust && i < MAX_TRUST; i++)
    if (same(cfg_.trust[i], mac)) return true;
  return false;
}

// ---- Db: the table ---------------------------------------------------------------------------------------------

Device* Db::deviceFor(const bleadv::Advert& a, uint32_t nowS, bool* isNew) {
  *isNew = false;
  Device* freeD = nullptr;
  Device* oldest = nullptr;
  for (size_t i = 0; i < cap_; i++) {
    Device& d = devs_[i];
    if (d.used && same(d.mac, a.mac)) return &d;
    if (!d.used) { if (!freeD) freeD = &d; }
    else if (!oldest || (int32_t)(d.lastS - oldest->lastS) < 0) oldest = &d;
  }
  if (!cap_) return nullptr;
  Device* d = freeD;
  if (!d) { d = oldest; evicted_++; }
  memset(d, 0, sizeof *d);
  memcpy(d->mac, a.mac, 6);
  d->addrType = a.addrType;
  d->addrKind = addrKind(a.addrType, a.mac);
  d->kind = K_GENERIC;
  d->company = 0xFFFF;
  d->flags = -1;
  d->txPower = -128;
  d->used = true;
  d->firstS = d->lastS = d->nearS = nowS;
  d->trusted = trusted(a.mac);
  *isNew = true;
  return d;
}

namespace {
bool asAdvert(const Device& d, const uint8_t* data, uint8_t len, bleadv::Advert* out) {
  memset(out, 0, sizeof *out);
  memcpy(out->mac, d.mac, 6);
  out->addrType = d.addrType;
  out->rssi = d.rssiLast;
  out->len = len > bleadv::ADV_MAX ? (uint8_t)bleadv::ADV_MAX : len;
  memcpy(out->data, data, out->len);
  return len > 0;
}
}  // namespace

bool lastAdvert(const Device& d, bleadv::Advert* out) { return asAdvert(d, d.raw, d.rawLen, out); }
bool dataAdvert(const Device& d, bleadv::Advert* out) { return asAdvert(d, d.data, d.dataLen, out); }

const Device* Db::find(const uint8_t mac[6]) const {
  for (size_t i = 0; i < cap_; i++)
    if (devs_[i].used && same(devs_[i].mac, mac)) return &devs_[i];
  return nullptr;
}

size_t Db::count() const {
  size_t n = 0;
  for (size_t i = 0; i < cap_; i++) n += devs_[i].used;
  return n;
}

void Db::summary(uint32_t nowS, uint32_t windowS, Now* o) const {
  float rate = now_.rate;
  memset(o, 0, sizeof *o);
  o->rate = rate;
  for (size_t i = 0; i < cap_; i++) {
    const Device& d = devs_[i];
    if (!d.used || nowS - d.lastS >= windowS) continue;
    o->devices++;
    if (randomisedKind(d.addrKind)) o->randomised++;
    else o->publicN++;
    if (isTracker(d.kind)) o->trackers++;
    if (d.kind == K_AIRTAG) o->airtags++;
    if (d.separated) o->separated++;
    if (d.kind < N_KINDS) o->byKind[d.kind]++;
  }
}

const Device* Db::busiest(uint32_t nowS) const {
  const Device* b = nullptr;
  for (size_t i = 0; i < cap_; i++) {
    const Device& d = devs_[i];
    if (d.used && nowS - d.lastS < NOW_S && (!b || d.rate > b->rate)) b = &d;
  }
  return b;
}

bool Db::minute(size_t i, Minute* out) const {
  if (i >= nHist_) return false;
  *out = hist_[(histHead_ + HISTORY - 1 - i) % HISTORY];
  return true;
}

// ---- Db: alerts ------------------------------------------------------------------------------------------------

// info lines (a new tracker, a new device): at most INFO_PER_MIN a minute, so a flood of made-up trackers cannot push the
// critical alerts out of the ring before they are read or sent
bool Db::infoRoom(uint32_t nowS) {
  if (!infoWinS_ || nowS - infoWinS_ >= 60) {
    infoWinS_ = nowS ? nowS : 1;
    infoInWin_ = 0;
  }
  if (infoInWin_ >= INFO_PER_MIN) return false;
  infoInWin_++;
  return true;
}

bool Db::held(uint8_t kind, const uint8_t* mac, uint32_t nowS) {
  const uint8_t* k = mac ? mac : ZERO;
  Held* slot = nullptr;
  Held* oldest = nullptr;
  for (auto& x : held_)
    if (x.used && x.kind == kind && same(x.mac, k)) { slot = &x; break; }
  if (!slot)
    for (auto& x : held_) {
      if (!x.used) { oldest = &x; break; }
      if (!oldest || (int32_t)(x.atS - oldest->atS) < 0) oldest = &x;
    }
  if (slot && nowS - slot->atS < cfg_.holdS) return true;
  if (!slot) slot = oldest;
  slot->used = true;
  slot->kind = kind;
  memcpy(slot->mac, k, 6);
  slot->atS = nowS;
  return false;
}

void Db::raise(uint8_t kind, const uint8_t* mac, const Device* d, uint32_t count, const char* name, uint32_t nowS,
               uint32_t unixS) {
  Alert& a = ring_[head_];
  memset(&a, 0, sizeof a);
  a.seq = ++seq_;
  a.at = unixS;
  a.mono = nowS;
  a.kind = kind;
  if (mac) {
    a.hasMac = true;
    memcpy(a.mac, mac, 6);
  }
  if (d) {
    a.devKind = d->kind;
    a.separated = d->separated;
    a.rssi = (int8_t)(d->rssi16 / 16);
  }
  a.count = count;
  cpy(a.name, sizeof a.name, name ? name : d ? d->name : nullptr);
  head_ = (head_ + 1) % MAX_ALERTS;
  if (nAlerts_ < MAX_ALERTS) nAlerts_++;
  if (kind < N_ALERT_KINDS) perKind_[kind]++;
}

const Alert* Db::alert(size_t i) const {
  if (i >= nAlerts_) return nullptr;
  return &ring_[(head_ + MAX_ALERTS - 1 - i) % MAX_ALERTS];
}

bool Db::takeOutgoing(uint32_t nowS, Alert* out) {
  if (nowS - outWinS_ >= 60) {
    outWinS_ = nowS;
    outInWin_ = 0;
  }
  const Alert* oldest = nAlerts_ ? alert(nAlerts_ - 1) : nullptr;
  if (oldest && (int32_t)(oldest->seq - outSeq_) > 1) {   // overwritten before they went out: lost (counted)
    outDropped_ += oldest->seq - outSeq_ - 1;
    outSeq_ = oldest->seq - 1;
  }
  for (size_t i = nAlerts_; i-- > 0;) {   // the oldest first
    const Alert* a = alert(i);
    if ((int32_t)(a->seq - outSeq_) <= 0) continue;
    if (strcmp(alertLevel(a->kind), "info") == 0) { outSeq_ = a->seq; continue; }
    if (outInWin_ >= cfg_.maxOutPerMin) return false;   // the rest waits for the next minute
    outSeq_ = a->seq;
    outInWin_++;
    *out = *a;
    return true;
  }
  return false;
}

// ---- Db: advertisements ------------------------------------------------------------------------------------------

void Db::checkTracker(Device& d, uint32_t nowS, uint32_t unixS) {
  if (!isTracker(d.kind) || d.trusted || d.known || !cfg_.trackerMinutes) return;
  uint32_t gapS = (uint32_t)(cfg_.trackerGap ? cfg_.trackerGap : 1) * 60u;
  if (nowS - d.lastS >= gapS) return;   // gone quiet: its time starts again when it is heard
  uint32_t near = d.lastS - d.nearS;   // what was heard of it, not the silence since
  if (near < (uint32_t)cfg_.trackerMinutes * 60u) return;
  if (held(A_TRACKER, d.mac, nowS)) return;
  raise(A_TRACKER, d.mac, &d, near / 60, nullptr, nowS, unixS);
}

void Db::onPopup(const uint8_t mac[6], uint8_t popup, uint32_t nowMs, uint32_t nowS, uint32_t unixS) {
  PopupSeen* s = nullptr;
  for (auto& x : pop_)
    if (x.popup && same(x.mac, mac)) { s = &x; break; }
  if (!s) {
    s = &pop_[popNext_];
    popNext_ = (popNext_ + 1) % POPUP_SLOTS;
    memcpy(s->mac, mac, 6);
  }
  s->popup = popup;
  s->ms = nowMs;
  uint32_t n = 0, per[N_POPUPS] = {};
  for (const auto& x : pop_)
    if (x.popup && nowMs - x.ms < WINDOW_MS) {
      n++;
      if (x.popup < N_POPUPS) per[x.popup]++;
    }
  if (!cfg_.spamThreshold || n < cfg_.spamThreshold || held(A_SPAM, nullptr, nowS)) return;
  uint8_t main = P_APPLE;
  for (uint8_t p = 1; p < N_POPUPS; p++)
    if (per[p] > per[main]) main = p;
  raise(A_SPAM, nullptr, nullptr, n, nullptr, nowS, unixS);
  ring_[(head_ + MAX_ALERTS - 1) % MAX_ALERTS].devKind = main;
}

void Db::onAdvert(const bleadv::Advert& a, uint32_t nowMs, uint32_t nowS, uint32_t unixS) {
  adverts_++;
  minAdverts_++;
  if (!cap_) return;
  Info inf;
  classify(a, &inf);
  bool isNew;
  Device* d = deviceFor(a, nowS, &isNew);
  if (!d) return;
  // an advertising flood: many addresses never heard before, at once
  if (isNew) {
    if (!newWin_ || nowMs - newStartMs_ >= WINDOW_MS) {
      newWin_ = true;
      newStartMs_ = nowMs;
      newAddrs_ = 0;
    }
    newAddrs_++;
    if (cfg_.floodThreshold && newAddrs_ >= cfg_.floodThreshold && nowS - startS_ >= FLOOD_QUIET_S &&
        !held(A_FLOOD, nullptr, nowS))
      raise(A_FLOOD, nullptr, nullptr, newAddrs_, nullptr, nowS, unixS);
  }
  // the device
  uint32_t gapS = (uint32_t)(cfg_.trackerGap ? cfg_.trackerGap : 1) * 60u;
  if (!isNew && nowS - d->lastS >= gapS) d->nearS = nowS;   // it was away: its time near starts again
  d->rssi16 = smoothRssi(d->rssi16, a.rssi, isNew);
  if (isNew || a.rssi < d->rssiMin) d->rssiMin = a.rssi;
  if (isNew || a.rssi > d->rssiMax) d->rssiMax = a.rssi;
  d->rssiLast = a.rssi;
  d->lastS = nowS;
  d->adverts++;
  uint8_t n = a.len > bleadv::ADV_MAX ? (uint8_t)bleadv::ADV_MAX : a.len;
  d->rawLen = n;
  memcpy(d->raw, a.data, n);
  if (bdecode::carries(a)) {
    d->dataLen = n;
    memcpy(d->data, a.data, n);
    d->dataS = nowS;
  }
  bool wasTracker = isTracker(d->kind);
  // (1.11.2) a Shelly BLU stays one: its plain BTHome frames (no company id, no name) said "BTHome sensor" between them
  if (inf.kind != K_GENERIC && (!wasTracker || isTracker(inf.kind)) && !(d->kind == K_SHELLY && inf.kind == K_BTHOME))
    d->kind = inf.kind;
  if (inf.kind == K_AIRTAG || inf.kind == K_FINDMY) d->separated = inf.separated;
  bool nameChanged = false;
  if (inf.haveName && strcmp(d->name, inf.name) != 0) {
    cpy(d->name, sizeof d->name, inf.name);
    nameChanged = true;
  }
  if (inf.flags >= 0) d->flags = inf.flags;
  if (inf.txPower != -128) d->txPower = inf.txPower;
  if (inf.company != 0xFFFF) d->company = inf.company;
  for (uint8_t i = 0; i < inf.nServices; i++) {
    bool have = false;
    for (uint8_t k = 0; k < d->nServices; k++) have = have || d->services[k] == inf.services[i];
    if (!have && d->nServices < MAX_SERVICES) d->services[d->nServices++] = inf.services[i];
  }
  // what ZIGMon knows: on a new device or name, and every minute
  if (known_ && (isNew || nameChanged || nowS - d->checkS >= 60)) {
    d->checkS = nowS;
    d->known = known_->isKnown(d->mac);
    char kn[BS_NAME_MAX + 1];
    if (d->name[0] && stableKind(d->addrKind) && !d->trusted && known_->nameClash(d->name, d->mac, kn, sizeof kn) &&
        !held(A_IMPERSONATION, d->mac, nowS))
      raise(A_IMPERSONATION, d->mac, d, 1, kn, nowS, unixS);
  }
  if (!wasTracker && isTracker(d->kind) && !d->trusted && !d->known && infoRoom(nowS) && !held(A_NEW_TRACKER, d->mac, nowS))
    raise(A_NEW_TRACKER, d->mac, d, 1, nullptr, nowS, unixS);
  if (isNew && cfg_.newAlerts && stableKind(d->addrKind) && !d->known && !d->trusted && nowS - startS_ >= cfg_.learnS &&
      infoRoom(nowS) && !held(A_NEW_DEVICE, d->mac, nowS))
    raise(A_NEW_DEVICE, d->mac, d, 1, nullptr, nowS, unixS);
  if (inf.popup) onPopup(d->mac, inf.popup, nowMs, nowS, unixS);
  checkTracker(*d, nowS, unixS);
}

void Db::tick(uint32_t nowS, uint32_t unixS) {
  uint32_t dt = 0;
  if (!lastTickS_) {
    lastTickS_ = nowS;
    advAtTick_ = adverts_;
  } else if (nowS != lastTickS_) {
    dt = nowS - lastTickS_;
    lastTickS_ = nowS;
  }
  const bool rates = dt > 0;
  float total = now_.rate;
  memset(&now_, 0, sizeof now_);
  if (rates) {
    float inst = (float)(adverts_ - advAtTick_) / (float)dt;
    total = rateInit_ ? total + (inst - total) * 0.3f : inst;
    rateInit_ = true;
    advAtTick_ = adverts_;
  }
  now_.rate = total;
  uint32_t inMinute = 0;
  for (size_t i = 0; i < cap_; i++) {
    Device& d = devs_[i];
    if (!d.used) continue;
    if (rates) {
      float inst = (float)(d.adverts - d.advAtTick) / (float)dt;
      d.rate = d.advAtTick ? d.rate + (inst - d.rate) * 0.3f : inst;
      d.advAtTick = d.adverts;
    }
    if (nowS - d.lastS >= NOW_S) {
      if (nowS - d.lastS > 2 * NOW_S) d.rate = 0;
    } else {
      now_.devices++;
      if (randomisedKind(d.addrKind)) now_.randomised++;
      else now_.publicN++;
      if (isTracker(d.kind)) now_.trackers++;
      if (d.kind == K_AIRTAG) now_.airtags++;
      if (d.separated) now_.separated++;
      if (d.kind < N_KINDS) now_.byKind[d.kind]++;
    }
    if (minStartS_ && d.lastS >= minStartS_) inMinute++;
    checkTracker(d, nowS, unixS);
  }
  // the history: one entry a minute
  if (!minStartS_) {
    minStartS_ = nowS;
    minAdverts_ = 0;
  } else if (nowS - minStartS_ >= 60) {
    Minute& m = hist_[histHead_];
    m.devices = (uint16_t)(inMinute > 0xFFFF ? 0xFFFF : inMinute);
    m.rate = (float)minAdverts_ / (float)(nowS - minStartS_);
    histHead_ = (histHead_ + 1) % HISTORY;
    if (nHist_ < HISTORY) nHist_++;
    minStartS_ = nowS;
    minAdverts_ = 0;
  }
}

// ---- the pcap --------------------------------------------------------------------------------------------------

size_t llPacket(uint8_t pduType, uint8_t addrType, const uint8_t mac[6], const uint8_t* data, size_t n, uint8_t* out) {
  if (n > bleadv::ADV_MAX) n = bleadv::ADV_MAX;
  put32(out, ACCESS_ADDRESS);
  out[4] = (uint8_t)((pduType & 0x0F) | (addrType ? 0x40 : 0x00));   // TxAdd: AdvA is random
  out[5] = (uint8_t)(6 + n);
  for (int i = 0; i < 6; i++) out[6 + i] = mac[5 - i];             // on air: the least significant byte first
  if (n) memcpy(out + 12, data, n);
  memset(out + 12 + n, 0, 3);                                      // the CRC: not known (zeroed)
  return 12 + n + 3;
}

size_t advPackets(const bleadv::Advert& a, uint8_t out[2][PDU_MAX], size_t len[2]) {
  size_t n = a.len > bleadv::ADV_MAX ? bleadv::ADV_MAX : a.len;
  bool disc = false;
  size_t pos = 0, cut = 0;
  bleadv::Ad ad;
  while (bleadv::next(a.data, n, &pos, &ad)) {
    if (ad.type == 0x01 && ad.n >= 1 && (ad.p[0] & 0x03)) disc = true;
    if (pos <= 31) cut = pos;
  }
  uint8_t type = disc ? PDU_ADV_IND : PDU_ADV_NONCONN_IND;
  if (n <= 31 || !cut || n - cut > 31) {   // one packet (an extended advertisement, or nothing to split)
    len[0] = llPacket(type, a.addrType, a.mac, a.data, n, out[0]);
    len[1] = 0;
    return 1;
  }
  len[0] = llPacket(type, a.addrType, a.mac, a.data, cut, out[0]);
  len[1] = llPacket(PDU_SCAN_RSP, a.addrType, a.mac, a.data + cut, n - cut, out[1]);
  return 2;
}

void pcapGlobal(uint8_t o[PCAP_GLOBAL]) {
  put32(o, 0xA1B2C3D4);
  put16(o + 4, 2);
  put16(o + 6, 4);
  put32(o + 8, 0);
  put32(o + 12, 0);
  put32(o + 16, (uint32_t)PCAP_SNAP);
  put32(o + 20, LINKTYPE_BLE_LL);
}

void PcapRing::init(uint8_t* buf, size_t cap) {
  buf_ = buf;
  cap_ = buf ? cap : 0;
  frozen_ = false;
  clear();
}

void PcapRing::clear() { head_ = used_ = n_ = 0; }

void PcapRing::put(size_t at, const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; i++) buf_[(at + i) % cap_] = p[i];
}

void PcapRing::get(size_t at, uint8_t* p, size_t n) const {
  for (size_t i = 0; i < n; i++) p[i] = buf_[(at + i) % cap_];
}

void PcapRing::dropOldest() {
  uint8_t h[PCAP_REC];
  get(head_, h, PCAP_REC);
  size_t rec = PCAP_REC + rd32(h + 8);
  head_ = (head_ + rec) % cap_;
  used_ -= rec;
  n_--;
}

bool PcapRing::appendPacket(const uint8_t* p, size_t n, uint32_t sec, uint32_t usec) {
  if (!cap_ || frozen_ || !n) return false;
  size_t rec = PCAP_REC + n;
  if (rec > cap_) return false;
  while (used_ + rec > cap_ && n_) dropOldest();
  uint8_t h[PCAP_REC];
  put32(h, sec);
  put32(h + 4, usec);
  put32(h + 8, (uint32_t)n);
  put32(h + 12, (uint32_t)n);
  size_t at = (head_ + used_) % cap_;
  put(at, h, sizeof h);
  put((at + sizeof h) % cap_, p, n);
  used_ += rec;
  n_++;
  return true;
}

bool PcapRing::append(const bleadv::Advert& a, uint32_t sec, uint32_t usec) {
  if (!cap_ || frozen_) return false;
  uint8_t pk[2][PDU_MAX];
  size_t len[2];
  size_t k = advPackets(a, pk, len);
  bool ok = appendPacket(pk[0], len[0], sec, usec);
  if (k > 1) ok = appendPacket(pk[1], len[1], sec, usec) && ok;
  return ok;
}

size_t PcapRing::read(size_t off, uint8_t* out, size_t n) const {
  size_t total = size(), done = 0;
  if (off >= total) return 0;
  if (n > total - off) n = total - off;
  if (off < PCAP_GLOBAL) {
    uint8_t g[PCAP_GLOBAL];
    pcapGlobal(g);
    size_t k = PCAP_GLOBAL - off < n ? PCAP_GLOBAL - off : n;
    memcpy(out, g + off, k);
    done = k;
    off += k;
  }
  if (done < n) get((head_ + (off - PCAP_GLOBAL)) % (cap_ ? cap_ : 1), out + done, n - done);
  return n;
}

}  // namespace bsniff
}  // namespace gw
