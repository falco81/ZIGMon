// ZIGMon ESP32 Gateway - native tests of the Bluetooth sniffer (firmware 1.11.0, PROTOCOL.md 23): core_blesniffdb
// (what an advertisement is - AirTag separated / near its owner, Find My, iBeacon, Eddystone, AltBeacon, Fast Pair,
// Swift Pair, SmartTag, Samsung popups, Tile, Chipolo, MiBeacon, BTHome, Shelly BLU, Tuya, Govee, HID, heart rate;
// the address kinds; the vendors), the table (eviction when full), the detectors (an unknown tracker following, with
// its gaps; popup spam by distinct addresses; an advertising flood; impersonation of a name ZIGMon knows - random
// resolvable addresses do not count), the alert hold, the outgoing rate limit, the history, the pcap writer; and
// ble_known's nameClash. Advertisements are built here byte by byte; every address and name is made up.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/ble_adv.h"
#include "../ZigmonGateway/ble_decode.h"
#include "../ZigmonGateway/core_aesccm.h"
#include "../ZigmonGateway/ble_known.h"
#include "../ZigmonGateway/core_blesniffdb.h"

using namespace gw;
using namespace gw::bsniff;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                  \
  do {                                                                               \
    if (cond) g_pass++;                                                              \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); }      \
  } while (0)
#define CHECK_STR(a, b)                                                                              \
  do {                                                                                               \
    if (strcmp((a), (b)) == 0) g_pass++;                                                             \
    else { g_fail++; printf("  FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); }      \
  } while (0)

typedef std::vector<uint8_t> Bytes;

// one AD structure: [length][type][data]
static void ad(Bytes& b, uint8_t type, const Bytes& d) {
  b.push_back((uint8_t)(d.size() + 1));
  b.push_back(type);
  b.insert(b.end(), d.begin(), d.end());
}
static Bytes rep(uint8_t v, size_t n) { return Bytes(n, v); }
static Bytes cat(Bytes a, const Bytes& b) { a.insert(a.end(), b.begin(), b.end()); return a; }
static Bytes txt(const char* s) { return Bytes(s, s + strlen(s)); }

static bleadv::Advert adv(const uint8_t mac[6], uint8_t addrType, int8_t rssi, const Bytes& data) {
  bleadv::Advert a;
  memset(&a, 0, sizeof a);
  memcpy(a.mac, mac, 6);
  a.addrType = addrType;
  a.rssi = rssi;
  a.len = (uint8_t)(data.size() > bleadv::ADV_MAX ? bleadv::ADV_MAX : data.size());
  if (a.len) memcpy(a.data, data.data(), a.len);
  return a;
}

// made-up addresses: public (type 0), random static (11......), resolvable private (01......), non-resolvable (00......)
static const uint8_t PUB[6] = {0x00, 0x1A, 0x2B, 0x3C, 0x4D, 0x5E};
static const uint8_t STAT[6] = {0xC1, 0x02, 0x03, 0x04, 0x05, 0x06};
static const uint8_t RPA[6] = {0x5A, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t NRPA[6] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC};

static void macN(uint8_t out[6], uint8_t top, uint32_t n) {
  out[0] = top;
  out[1] = 0x42;
  out[2] = (uint8_t)(n >> 24);
  out[3] = (uint8_t)(n >> 16);
  out[4] = (uint8_t)(n >> 8);
  out[5] = (uint8_t)n;
}

// ---- the advertisements --------------------------------------------------------------------------------------------
static Bytes airtag(bool separated, uint8_t status = 0x10) {
  Bytes m = {0x4C, 0x00, 0x12};
  if (separated) {
    m.push_back(0x19);           // 25 bytes: status, the 22 remaining key bytes, the key's top bits, a hint
    m.push_back(status);
    Bytes k = rep(0xA5, 22);
    m = cat(m, k);
    m.push_back(0x01);
    m.push_back(0x00);
  } else {
    m.push_back(0x02);           // near its owner: status + 1 byte
    m.push_back(status);
    m.push_back(0x03);
  }
  Bytes b;
  ad(b, 0xFF, m);
  return b;
}
static Bytes ibeacon() {
  Bytes b;
  ad(b, 0x01, {0x06});
  Bytes m = {0x4C, 0x00, 0x02, 0x15};
  m = cat(m, rep(0x11, 16));     // a made-up proximity UUID
  m = cat(m, {0x00, 0x01, 0x00, 0x02, 0xC5});
  ad(b, 0xFF, m);
  return b;
}
static Bytes apple(uint8_t type, uint8_t len) {
  Bytes b;
  ad(b, 0x01, {0x1A});
  Bytes m = {0x4C, 0x00, type, len};
  m = cat(m, rep(0x01, len));
  ad(b, 0xFF, m);
  return b;
}
static Bytes svcData(uint16_t uuid, const Bytes& d) {
  Bytes b;
  Bytes x = {(uint8_t)uuid, (uint8_t)(uuid >> 8)};
  ad(b, 0x16, cat(x, d));
  return b;
}
static Bytes svcList(uint16_t uuid) {
  Bytes b;
  ad(b, 0x03, {(uint8_t)uuid, (uint8_t)(uuid >> 8)});
  return b;
}
static Bytes mfr(uint16_t company, const Bytes& d) {
  Bytes b;
  Bytes x = {(uint8_t)company, (uint8_t)(company >> 8)};
  ad(b, 0xFF, cat(x, d));
  return b;
}

static Info info(const Bytes& b, const uint8_t* mac = STAT, uint8_t type = 1) {
  bleadv::Advert a = adv(mac, type, -60, b);
  Info i;
  classify(a, &i);
  return i;
}

static void testClassify() {
  printf("classify: what an advertisement is\n");
  Info i = info(airtag(true));
  CHECK(i.kind == K_AIRTAG && i.separated && i.company == 0x004C && i.popup == P_NONE);
  CHECK(isTracker(i.kind));
  i = info(airtag(false));
  CHECK(i.kind == K_AIRTAG && !i.separated);
  i = info(airtag(true, 0x20));   // status bits 4-5 = 10: not an AirTag for sure
  CHECK(i.kind == K_FINDMY && i.separated && isTracker(i.kind));
  i = info(airtag(false, 0x00));
  CHECK(i.kind == K_FINDMY && !i.separated);
  i = info(ibeacon());
  CHECK(i.kind == K_IBEACON && i.flags == 0x06 && !isTracker(i.kind));
  i = info(apple(0x07, 0x19));    // proximity pairing: AirPods, a popup
  CHECK(i.kind == K_AIRPODS && i.popup == P_APPLE);
  i = info(apple(0x0F, 0x05));    // nearby action: a popup
  CHECK(i.kind == K_APPLE && i.popup == P_APPLE);
  i = info(apple(0x10, 0x05));    // nearby info: no popup
  CHECK(i.kind == K_APPLE && i.popup == P_NONE);
  i = info(apple(0x0C, 0x0E));    // handoff
  CHECK(i.kind == K_APPLE && i.popup == P_NONE);
  // two Continuity messages in one: nearby info, then offline finding -> Find My wins
  {
    Bytes m = {0x4C, 0x00, 0x10, 0x02, 0x01, 0x02, 0x12, 0x02, 0x20, 0x00};
    Bytes b;
    ad(b, 0xFF, m);
    CHECK(info(b).kind == K_FINDMY);
  }
  i = info(cat(svcList(0xFEAA), svcData(0xFEAA, {0x10, 0xEE, 0x03, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 0x07})));
  CHECK(i.kind == K_EDDYSTONE && i.nServices == 1 && i.services[0] == 0xFEAA);
  i = info(mfr(0x0118, cat({0xBE, 0xAC}, rep(0x22, 24))));
  CHECK(i.kind == K_ALTBEACON && i.company == 0x0118);
  i = info(cat(svcList(0xFE2C), svcData(0xFE2C, {0x00, 0x01, 0x02})));
  CHECK(i.kind == K_FASTPAIR && i.popup == P_FASTPAIR);
  i = info(mfr(0x0006, {0x03, 0x00, 0x80, 0x01, 0x02, 0x03}));
  CHECK(i.kind == K_SWIFTPAIR && i.popup == P_SWIFTPAIR);
  i = info(mfr(0x0006, {0x01, 0x09, 0x20, 0x02}));
  CHECK(i.kind == K_MICROSOFT && i.popup == P_NONE);
  i = info(cat(svcData(0xFD5A, rep(0x33, 12)), mfr(0x0075, {0x42, 0x04})));
  CHECK(i.kind == K_SMARTTAG && isTracker(i.kind));
  i = info(mfr(0x0075, {0x01, 0x00, 0x02, 0x00, 0x01, 0x01, 0xFF}));
  CHECK(i.kind == K_SAMSUNG && i.popup == P_SAMSUNG);
  i = info(mfr(0x0075, {0x42, 0x09, 0x81}));
  CHECK(i.kind == K_SAMSUNG && i.popup == P_NONE);
  i = info(cat(svcList(0xFEED), svcData(0xFEED, rep(0x01, 10))));
  CHECK(i.kind == K_TILE && isTracker(i.kind));
  CHECK(info(svcList(0xFEEC)).kind == K_TILE);
  CHECK(info(svcData(0xFE33, {0x01})).kind == K_CHIPOLO && info(svcList(0xFE65)).kind == K_CHIPOLO);
  i = info(svcData(0xFE95, {0x50, 0x20, 0x5B, 0x05, 0x01}));
  CHECK(i.kind == K_MIBEACON);
  i = info(svcData(0xFCD2, {0x40, 0x00, 0x5A, 0x01, 0x64}));
  CHECK(i.kind == K_BTHOME);
  i = info(cat(svcData(0xFCD2, {0x44, 0x00, 0x01}), mfr(0x0BA9, {0x01, 0x02, 0x03})));   // Shelly BLU: BTHome + its company
  CHECK(i.kind == K_SHELLY && i.nServices == 1);
  {                                                    // (1.11.2) a BTHome frame named as a Shelly BLU model is one
    Bytes b;
    ad(b, 0x09, txt("SBHT-203C"));
    CHECK(info(cat(svcData(0xFCD2, {0x44, 0x00, 0x01}), b)).kind == K_SHELLY);
    Bytes c;
    ad(c, 0x09, txt("SB-Temp"));
    CHECK(info(cat(svcData(0xFCD2, {0x44, 0x00, 0x01}), c)).kind == K_BTHOME);
  }
  CHECK(info(svcData(0xFD50, {0x01})).kind == K_TUYA && info(svcData(0xA201, {0x01})).kind == K_TUYA);
  CHECK(info(mfr(0xEC88, {0x00, 0x01, 0x02, 0x03})).kind == K_GOVEE);
  CHECK(info(svcList(0x1812)).kind == K_HID && info(svcList(0x180D)).kind == K_HEART);
  {
    Bytes b;
    ad(b, 0x09, txt("EL_0123456789"));
    CHECK(info(b).kind == K_YEELOCK);
  }
  CHECK(info(mfr(0x00E0, {0x01})).kind == K_GOOGLE);
  // generic, with a name (complete over shortened), the TX power, flags, several services kept once
  {
    Bytes b;
    ad(b, 0x01, {0x06});
    ad(b, 0x08, txt("Short"));
    ad(b, 0x09, txt("Test thing 1"));
    ad(b, 0x0A, {0xF4});
    ad(b, 0x03, {0x0F, 0x18, 0x0A, 0x18, 0x0F, 0x18});
    i = info(b);
    CHECK(i.kind == K_GENERIC && i.haveName);
    CHECK_STR(i.name, "Test thing 1");
    CHECK(i.txPower == -12 && i.flags == 6 && i.nServices == 2 && i.services[0] == 0x180F && i.services[1] == 0x180A);
    Bytes c;
    ad(c, 0x09, {'A', 0x01, 'B'});   // a control byte becomes '?'
    i = info(c);
    CHECK_STR(i.name, "A?B");
  }
  i = info({});
  CHECK(i.kind == K_GENERIC && !i.haveName && i.company == 0xFFFF && i.flags == -1 && i.txPower == -128);
  // a structure that runs past the data is ignored, what came before it stays
  {
    Bytes b = svcList(0xFEED);
    b.push_back(0x09);
    b.push_back(0xFF);
    CHECK(info(b).kind == K_TILE);
  }
  // words
  CHECK_STR(kindName(K_AIRTAG), "airtag");
  CHECK_STR(kindWords(K_AIRTAG), "Apple AirTag");
  CHECK_STR(kindWords(K_GENERIC), "Bluetooth device");
  CHECK_STR(kindName(K_HEART), "heart");
  CHECK_STR(kindName(200), "generic");
  for (uint8_t k = 0; k < N_KINDS; k++) CHECK(kindName(k)[0] && kindWords(k)[0]);
}

static void testAddresses() {
  printf("addresses and vendors\n");
  CHECK(addrKind(0, PUB) == AK_PUBLIC);
  CHECK(addrKind(0, RPA) == AK_PUBLIC);     // a public address is public, whatever its bits
  CHECK(addrKind(1, STAT) == AK_STATIC);
  CHECK(addrKind(1, RPA) == AK_RPA);
  CHECK(addrKind(1, NRPA) == AK_NRPA);
  CHECK_STR(addrKindName(AK_PUBLIC), "public");
  CHECK_STR(addrKindName(AK_STATIC), "static");
  CHECK_STR(addrKindName(AK_RPA), "rpa");
  CHECK_STR(addrKindName(AK_NRPA), "nrpa");
  CHECK(stableKind(AK_PUBLIC) && stableKind(AK_STATIC) && !stableKind(AK_RPA) && !stableKind(AK_NRPA));
  CHECK(randomisedKind(AK_RPA) && randomisedKind(AK_NRPA) && !randomisedKind(AK_STATIC));
  char v[32];
  vendorWords(0x004C, v, sizeof v);
  CHECK_STR(v, "Apple");
  vendorWords(0x0BA9, v, sizeof v);
  CHECK_STR(v, "Shelly (Allterco)");
  vendorWords(0x0224, v, sizeof v);
  CHECK_STR(v, "Fitbit (Google)");
  vendorWords(0xEC88, v, sizeof v);
  CHECK_STR(v, "Govee");
  vendorWords(0x1234, v, sizeof v);
  CHECK_STR(v, "Company 0x1234");
  vendorWords(0xFFFF, v, sizeof v);
  CHECK_STR(v, "");
  CHECK(vendorName(0x1234) == nullptr && vendorName(0x0002) && vendorName(0x0006) && vendorName(0x005D));
  const uint16_t want[] = {0x004C, 0x0006, 0x0075, 0x00E0, 0x038F, 0x027D, 0x0087, 0x012D, 0x009E, 0x0BA9, 0x0059, 0x02E5,
                           0x0211, 0x01DA, 0x0171, 0x01AB, 0x0224, 0x006B, 0x0157, 0x0822, 0xEC88, 0x0499, 0x0310, 0x07D0,
                           0x000D, 0x0131, 0x0002, 0x000F, 0x001D, 0x005D};
  for (uint16_t c : want) CHECK(vendorName(c) != nullptr);
}

// ---- the Db ------------------------------------------------------------------------------------------------------
class FakeKnown : public Known {
 public:
  std::vector<std::string> names;
  std::vector<std::vector<uint8_t>> macs;   // the address of each name
  std::vector<std::vector<uint8_t>> knownMacs;
  int calls = 0;
  bool isKnown(const uint8_t mac[6]) override {
    for (auto& m : knownMacs)
      if (memcmp(m.data(), mac, 6) == 0) return true;
    return false;
  }
  bool nameClash(const char* name, const uint8_t mac[6], char* out, size_t cap) override {
    calls++;
    if (strlen(name) < 4) return false;
    for (size_t i = 0; i < names.size(); i++) {
      if (strcasecmp(names[i].c_str(), name) != 0) continue;
      if (memcmp(macs[i].data(), mac, 6) == 0) return false;
      snprintf(out, cap, "%s", names[i].c_str());
      return true;
    }
    return false;
  }
};

struct Rig {
  std::vector<Device> t;
  Db* db;
  Rig(size_t cap, const Config& c) : t(cap), db(new Db()) { db->init(t.data(), cap, c); }
  ~Rig() { delete db; }
};

static size_t alertsOfKind(const Db& db, uint8_t k) {
  size_t n = 0;
  for (size_t i = 0; i < db.alertCount(); i++) n += db.alert(i)->kind == k;
  return n;
}

static void testTable() {
  printf("the table: devices, smoothing, merge, eviction\n");
  Config c;
  Rig r(4, c);
  Db& db = *r.db;
  db.started(1);
  uint8_t m[6];
  for (uint32_t i = 0; i < 4; i++) {
    macN(m, 0xC0, i);
    db.onAdvert(adv(m, 1, (int8_t)(-50 - (int)i), svcList(0x180F)), 1000 + i, 10 + i, 0);
  }
  CHECK(db.count() == 4 && db.evicted() == 0 && db.capacity() == 4);
  macN(m, 0xC0, 1);
  db.onAdvert(adv(m, 1, -40, {}), 2000, 20, 0);   // device 1 again: the oldest is now device 0
  macN(m, 0xC0, 9);
  db.onAdvert(adv(m, 1, -70, {}), 3000, 21, 0);
  CHECK(db.count() == 4 && db.evicted() == 1);
  macN(m, 0xC0, 0);
  CHECK(db.find(m) == nullptr);
  macN(m, 0xC0, 9);
  CHECK(db.find(m) != nullptr);
  macN(m, 0xC0, 1);
  const Device* d = db.find(m);
  CHECK(d && d->adverts == 2 && d->rssiMin == -51 && d->rssiMax == -40 && d->rssiLast == -40 && d->firstS == 11 && d->lastS == 20);
  CHECK(d && d->rssi16 == (int16_t)(-51 * 16 + ((-40 * 16 + 51 * 16) / 8)));
  CHECK(d && d->nServices == 1 && d->services[0] == 0x180F && d->addrKind == AK_STATIC);
  CHECK(db.advertsTotal() == 6);
  // the name is kept once seen; a scan response adds what the advertisement lacks; a tracker stays a tracker
  Rig r2(8, c);
  Db& d2 = *r2.db;
  Bytes nm;
  ad(nm, 0x09, txt("Fake Tag"));
  d2.onAdvert(adv(STAT, 1, -60, svcList(0xFEED)), 1, 1, 0);
  d2.onAdvert(adv(STAT, 1, -60, nm), 2, 2, 0);
  d2.onAdvert(adv(STAT, 1, -60, mfr(0x0059, {0x01})), 3, 3, 0);
  d = d2.find(STAT);
  CHECK(d && d->kind == K_TILE && d->company == 0x0059);
  CHECK_STR(d ? d->name : "", "Fake Tag");
  d2.onAdvert(adv(STAT, 1, -60, svcList(0xFEED)), 4, 4, 0);
  CHECK(d && strcmp(d->name, "Fake Tag") == 0);
  // discoverable from the flags
  Bytes f;
  ad(f, 0x01, {0x06});
  d2.onAdvert(adv(PUB, 0, -60, f), 5, 5, 0);
  CHECK(d2.find(PUB) && discoverable(*d2.find(PUB)) && d2.find(PUB)->addrKind == AK_PUBLIC);
  Bytes f2;
  ad(f2, 0x01, {0x04});
  d2.onAdvert(adv(RPA, 1, -60, f2), 6, 6, 0);
  CHECK(d2.find(RPA) && !discoverable(*d2.find(RPA)));
  d2.onAdvert(adv(NRPA, 1, -60, {}), 7, 7, 0);
  CHECK(d2.find(NRPA) && !discoverable(*d2.find(NRPA)));
  // no table: nothing kept, nothing breaks
  Db* none = new Db();
  none->init(nullptr, 0, c);
  none->onAdvert(adv(STAT, 1, -60, airtag(true)), 1, 1, 0);
  none->tick(2);
  CHECK(none->count() == 0 && none->alertCount() == 0 && none->advertsTotal() == 1);
  delete none;
}

static void testShellyKind() {
  printf("(1.11.2) a Shelly BLU stays one between its plain BTHome frames\n");
  Config c;
  Rig r(8, c);
  Db& db = *r.db;
  db.started(1);
  uint8_t sm[6];
  macN(sm, 0xC2, 1);
  db.onAdvert(adv(sm, 0, -60, cat(svcData(0xFCD2, {0x44, 0x00, 0x01}), mfr(0x0BA9, {0x01, 0x02, 0x03}))), 4000, 30, 0);
  db.onAdvert(adv(sm, 0, -60, svcData(0xFCD2, {0x44, 0x00, 0x01})), 4100, 31, 0);
  const Device* sd = db.find(sm);
  CHECK(sd && sd->kind == K_SHELLY);
}

static void testTracker() {
  printf("tracker_following: continuous presence, gaps, trusted / known, the hold\n");
  Config c;   // 20 min, gap 10 min, hold 600 s
  Rig r(16, c);
  Db& db = *r.db;
  FakeKnown k;
  db.setKnown(&k);
  db.started(1);
  // an AirTag separated from its owner, heard every minute
  uint32_t t = 100;
  for (int i = 0; i <= 19; i++) db.onAdvert(adv(STAT, 1, -61, airtag(true)), t * 1000 + i * 60000, t + i * 60, 0);
  CHECK(alertsOfKind(db, A_TRACKER) == 0);
  CHECK(alertsOfKind(db, A_NEW_TRACKER) == 1);   // the info line when it was first heard
  db.tick(t + 19 * 60 + 30);
  CHECK(alertsOfKind(db, A_TRACKER) == 0);       // the silence since it was heard does not count
  db.onAdvert(adv(STAT, 1, -61, airtag(true)), (t + 20 * 60) * 1000, t + 20 * 60, 1700000000);
  CHECK(alertsOfKind(db, A_TRACKER) == 1);
  const Alert* a = db.alert(0);
  CHECK(a && a->kind == A_TRACKER && a->count == 20 && a->hasMac && memcmp(a->mac, STAT, 6) == 0 && a->separated &&
        a->devKind == K_AIRTAG && a->at == 1700000000);
  char txtb[200];
  alertText(*a, txtb, sizeof txtb);
  CHECK_STR(txtb, "Unknown AirTag (separated from its owner) near the gateway for 20 min, signal -61 dBm");
  CHECK_STR(alertLevel(A_TRACKER), "crit");
  // held: not again within alert_hold (600 s), then again with the time so far
  for (int i = 21; i <= 29; i++) db.onAdvert(adv(STAT, 1, -61, airtag(true)), (t + i * 60) * 1000, t + i * 60, 0);
  CHECK(alertsOfKind(db, A_TRACKER) == 1);
  db.onAdvert(adv(STAT, 1, -61, airtag(true)), (t + 30 * 60) * 1000, t + 30 * 60, 0);
  CHECK(alertsOfKind(db, A_TRACKER) == 2 && db.alert(0)->count == 30);

  // a Tile with a 9-minute gap (shorter than 10): continuous; then an 11-minute gap starts its time again
  const uint8_t TILE[6] = {0xD0, 0x0F, 0x0E, 0x0D, 0x0C, 0x0B};
  Bytes tile = svcList(0xFEED);
  uint32_t s = 5000;
  db.onAdvert(adv(TILE, 1, -70, tile), s * 1000, s, 0);
  db.onAdvert(adv(TILE, 1, -70, tile), (s + 5 * 60) * 1000, s + 5 * 60, 0);
  db.onAdvert(adv(TILE, 1, -70, tile), (s + 14 * 60) * 1000, s + 14 * 60, 0);   // 9 min gap
  db.onAdvert(adv(TILE, 1, -70, tile), (s + 20 * 60) * 1000, s + 20 * 60, 0);
  size_t tilesFollowing = 0;
  for (size_t i = 0; i < db.alertCount(); i++)
    tilesFollowing += db.alert(i)->kind == A_TRACKER && memcmp(db.alert(i)->mac, TILE, 6) == 0;
  CHECK(tilesFollowing == 1);
  alertText(*db.alert(0), txtb, sizeof txtb);
  CHECK_STR(txtb, "Unknown Tile tracker near the gateway for 20 min, signal -70 dBm");

  const uint8_t TILE2[6] = {0xD0, 0x0F, 0x0E, 0x0D, 0x0C, 0x0C};
  s = 9000;
  db.onAdvert(adv(TILE2, 1, -70, tile), s * 1000, s, 0);
  db.onAdvert(adv(TILE2, 1, -70, tile), (s + 9 * 60) * 1000, s + 9 * 60, 0);
  db.onAdvert(adv(TILE2, 1, -70, tile), (s + 19 * 60) * 1000, s + 19 * 60, 0);   // a 10 min gap (not < 10): starts again
  CHECK(db.find(TILE2) && db.find(TILE2)->nearS == s + 19 * 60);
  db.onAdvert(adv(TILE2, 1, -70, tile), (s + 21 * 60) * 1000, s + 21 * 60, 0);
  db.onAdvert(adv(TILE2, 1, -70, tile), (s + 21 * 60) * 1000, s + 21 * 60, 0);
  CHECK(db.find(TILE2) && db.find(TILE2)->nearS == s + 19 * 60);
  // ... and 11 minutes of silence too
  db.onAdvert(adv(TILE2, 1, -70, tile), (s + 32 * 60) * 1000, s + 32 * 60, 0);
  CHECK(db.find(TILE2) && db.find(TILE2)->nearS == s + 32 * 60);
  s += 11 * 60;   // its time since s + 21 min below
  db.onAdvert(adv(TILE2, 1, -70, tile), (s + 30 * 60) * 1000, s + 30 * 60, 0);
  db.onAdvert(adv(TILE2, 1, -70, tile), (s + 39 * 60) * 1000, s + 39 * 60, 0);
  db.onAdvert(adv(TILE2, 1, -70, tile), (s + 40 * 60) * 1000, s + 40 * 60, 0);   // 19 min since the gap
  const Device* d = db.find(TILE2);
  CHECK(d && d->nearS == s + 21 * 60);
  bool t2 = false;
  for (size_t i = 0; i < db.alertCount(); i++)
    t2 = t2 || (db.alert(i)->kind == A_TRACKER && memcmp(db.alert(i)->mac, TILE2, 6) == 0);
  CHECK(!t2);
  db.onAdvert(adv(TILE2, 1, -70, tile), (s + 41 * 60) * 1000, s + 41 * 60, 0);   // 20 min
  t2 = false;
  for (size_t i = 0; i < db.alertCount(); i++)
    t2 = t2 || (db.alert(i)->kind == A_TRACKER && memcmp(db.alert(i)->mac, TILE2, 6) == 0);
  CHECK(t2);

  // trusted and ZIGMon-known trackers never alert; a non-tracker never does
  Config ct;
  memcpy(ct.trust[0], TILE, 6);
  ct.nTrust = 1;
  Rig r2(16, ct);
  Db& d2 = *r2.db;
  FakeKnown k2;
  k2.knownMacs.push_back(std::vector<uint8_t>(STAT, STAT + 6));
  d2.setKnown(&k2);
  d2.started(1);
  for (int i = 0; i <= 40; i++) {
    uint32_t now = 100 + i * 60;
    d2.onAdvert(adv(TILE, 1, -50, tile), now * 1000, now, 0);
    d2.onAdvert(adv(STAT, 1, -50, airtag(true)), now * 1000, now, 0);
    d2.onAdvert(adv(PUB, 0, -50, ibeacon()), now * 1000, now, 0);
  }
  CHECK(d2.alertCount() == 0);
  CHECK(d2.find(TILE)->trusted && d2.find(STAT)->known && !d2.find(PUB)->known);
  // trusting it later (setConfig) re-marks what is in the table
  Config cu;
  Rig r3(4, cu);
  r3.db->onAdvert(adv(TILE, 1, -50, tile), 1000, 1, 0);
  CHECK(!r3.db->find(TILE)->trusted && r3.db->trusted(TILE) == false);
  r3.db->setConfig(ct);
  CHECK(r3.db->find(TILE)->trusted);
}

static void testSpam() {
  printf("ble_spam: distinct addresses with popups in 10 s\n");
  Config c;   // threshold 20
  Rig r(256, c);
  Db& db = *r.db;
  db.started(1);
  uint8_t m[6];
  // one address repeating popups is not spam
  for (int i = 0; i < 50; i++) db.onAdvert(adv(RPA, 1, -40, apple(0x07, 0x19)), 1000 + i * 10, 2, 0);
  CHECK(alertsOfKind(db, A_SPAM) == 0);
  // 19 more distinct addresses within 10 s: 20 with the first - spam at the 20th
  for (uint32_t i = 0; i < 18; i++) {
    macN(m, 0x40, i);
    db.onAdvert(adv(m, 1, -40, apple(0x07, 0x19)), 2000 + i * 100, 3, 0);
  }
  CHECK(alertsOfKind(db, A_SPAM) == 0);
  macN(m, 0x40, 18);
  db.onAdvert(adv(m, 1, -40, apple(0x0F, 0x05)), 4000, 4, 0);
  CHECK(alertsOfKind(db, A_SPAM) == 1);
  const Alert* a = db.alert(0);
  CHECK(a && a->kind == A_SPAM && a->count == 20 && !a->hasMac && a->devKind == P_APPLE);
  char t[200];
  alertText(*a, t, sizeof t);
  CHECK_STR(t, "Bluetooth popup spam: 20 addresses in 10 s (Apple pairing popups)");
  // held: more of the same within the hold says nothing new
  for (uint32_t i = 100; i < 140; i++) {
    macN(m, 0x40, i);
    db.onAdvert(adv(m, 1, -40, apple(0x07, 0x19)), 5000, 5, 0);
  }
  CHECK(alertsOfKind(db, A_SPAM) == 1);
  // spread over more than 10 s: not spam (Fast Pair, a fresh Db)
  Rig r2(256, c);
  Db& d2 = *r2.db;
  Bytes fp = cat(svcList(0xFE2C), svcData(0xFE2C, {0x00, 0x01, 0x02}));
  for (uint32_t i = 0; i < 40; i++) {
    macN(m, 0x41, i);
    d2.onAdvert(adv(m, 1, -40, fp), 1000 + i * 1000, 1 + i, 0);   // one a second: at most 10 in any 10 s
  }
  CHECK(alertsOfKind(d2, A_SPAM) == 0);
  // Fast Pair / Swift Pair / Samsung at once: the most frequent named
  for (uint32_t i = 0; i < 12; i++) {
    macN(m, 0x42, i);
    d2.onAdvert(adv(m, 1, -40, fp), 100000 + i, 100, 0);
  }
  for (uint32_t i = 0; i < 5; i++) {
    macN(m, 0x43, i);
    d2.onAdvert(adv(m, 1, -40, mfr(0x0006, {0x03, 0x00, 0x80, 0x01})), 100100 + i, 100, 0);
  }
  for (uint32_t i = 0; i < 3; i++) {
    macN(m, 0x44, i);
    d2.onAdvert(adv(m, 1, -40, mfr(0x0075, {0x01, 0x00, 0x02, 0x00, 0x01})), 100200 + i, 100, 0);
  }
  CHECK(alertsOfKind(d2, A_SPAM) == 1 && d2.alert(0)->devKind == P_FASTPAIR && d2.alert(0)->count == 20);
  alertText(*d2.alert(0), t, sizeof t);
  CHECK_STR(t, "Bluetooth popup spam: 20 addresses in 10 s (Google Fast Pair popups)");
  CHECK_STR(alertLevel(A_SPAM), "crit");
  // a lower threshold from the settings
  Config c5;
  c5.spamThreshold = 5;
  Rig r3(64, c5);
  for (uint32_t i = 0; i < 5; i++) {
    macN(m, 0x45, i);
    r3.db->onAdvert(adv(m, 1, -40, mfr(0x0006, {0x03, 0x00, 0x80})), 500 + i, 1, 0);
  }
  CHECK(alertsOfKind(*r3.db, A_SPAM) == 1 && r3.db->alert(0)->devKind == P_SWIFTPAIR);
}

static void testFlood() {
  printf("adv_flood: new addresses in 10 s, not in the first minute\n");
  Config c;   // 60
  Rig r(512, c);
  Db& db = *r.db;
  db.started(1);
  uint8_t m[6];
  for (uint32_t i = 0; i < 80; i++) {   // the first minute: everything is new, no alert
    macN(m, 0x10, i);
    db.onAdvert(adv(m, 1, -80, {}), 1000 + i * 10, 2, 0);
  }
  CHECK(alertsOfKind(db, A_FLOOD) == 0);
  // later: 59 new in 10 s - nothing; addresses heard before do not count
  for (uint32_t i = 0; i < 80; i++) {
    macN(m, 0x10, i);
    db.onAdvert(adv(m, 1, -80, {}), 100000 + i, 100, 0);
  }
  for (uint32_t i = 0; i < 59; i++) {
    macN(m, 0x11, i);
    db.onAdvert(adv(m, 1, -80, {}), 200000 + i * 100, 200, 0);
  }
  CHECK(alertsOfKind(db, A_FLOOD) == 0);
  macN(m, 0x11, 59);
  db.onAdvert(adv(m, 1, -80, {}), 209000, 209, 0);
  CHECK(alertsOfKind(db, A_FLOOD) == 1);
  const Alert* a = db.alert(0);
  CHECK(a && a->count == 60 && !a->hasMac);
  char t[200];
  alertText(*a, t, sizeof t);
  CHECK_STR(t, "Bluetooth advertising flood: 60 new addresses in 10 s");
  CHECK_STR(alertLevel(A_FLOOD), "warn");
  // a new window: 30 then 30 more after the window ended - no second alert (and held anyway)
  for (uint32_t i = 0; i < 30; i++) {
    macN(m, 0x12, i);
    db.onAdvert(adv(m, 1, -80, {}), 300000 + i, 300, 0);
  }
  for (uint32_t i = 30; i < 60; i++) {
    macN(m, 0x12, i);
    db.onAdvert(adv(m, 1, -80, {}), 311000 + i, 311, 0);
  }
  CHECK(alertsOfKind(db, A_FLOOD) == 1);
}

static void testImpersonation() {
  printf("impersonation: your device's name from another stable address\n");
  Config c;
  Rig r(32, c);
  Db& db = *r.db;
  FakeKnown k;
  const uint8_t MINE[6] = {0xE0, 0x11, 0x22, 0x33, 0x44, 0x55};
  k.names.push_back("Kitchen sensor");
  k.macs.push_back(std::vector<uint8_t>(MINE, MINE + 6));
  db.setKnown(&k);
  db.started(1);
  Bytes nm;
  ad(nm, 0x09, txt("kitchen SENSOR"));
  db.onAdvert(adv(MINE, 1, -50, nm), 1000, 10, 0);             // its own address: fine
  db.onAdvert(adv(RPA, 1, -50, nm), 1000, 10, 0);              // a resolvable private address: does not count
  db.onAdvert(adv(NRPA, 1, -50, nm), 1000, 10, 0);             // nor a non-resolvable one
  CHECK(alertsOfKind(db, A_IMPERSONATION) == 0);
  db.onAdvert(adv(STAT, 1, -50, nm), 2000, 11, 0);             // a random static address
  CHECK(alertsOfKind(db, A_IMPERSONATION) == 1);
  const Alert* a = db.alert(0);
  CHECK(a && a->hasMac && memcmp(a->mac, STAT, 6) == 0 && strcmp(a->name, "Kitchen sensor") == 0);
  char t[200];
  alertText(*a, t, sizeof t);
  CHECK_STR(t, "Something is using the name of your device \"Kitchen sensor\" from another address");
  CHECK_STR(alertLevel(A_IMPERSONATION), "crit");
  db.onAdvert(adv(PUB, 0, -50, nm), 3000, 12, 0);              // a public one
  CHECK(alertsOfKind(db, A_IMPERSONATION) == 2);
  // the hold: the same address within alert_hold - checked again every minute, said once
  for (uint32_t s = 13; s < 600; s += 61) db.onAdvert(adv(STAT, 1, -50, nm), s * 1000, s, 0);
  CHECK(alertsOfKind(db, A_IMPERSONATION) == 2);
  db.onAdvert(adv(STAT, 1, -50, nm), 700000, 700, 0);
  CHECK(alertsOfKind(db, A_IMPERSONATION) == 3);
  // the checks run on a new device, a new name and once a minute, not on every advertisement
  int before = k.calls;
  for (int i = 0; i < 20; i++) db.onAdvert(adv(PUB, 0, -50, nm), 701000 + i, 701, 0);
  CHECK(k.calls - before <= 1);
  // a short name never counts; another name never does; a trusted address never does
  FakeKnown k2;
  k2.names.push_back("Hub");
  k2.macs.push_back(std::vector<uint8_t>(MINE, MINE + 6));
  Config ct;
  memcpy(ct.trust[0], PUB, 6);
  ct.nTrust = 1;
  Rig r2(8, ct);
  r2.db->setKnown(&k2);
  Bytes hub;
  ad(hub, 0x09, txt("Hub"));
  r2.db->onAdvert(adv(STAT, 1, -50, hub), 1, 1, 0);
  k2.names.push_back("Hall lamp");
  k2.macs.push_back(std::vector<uint8_t>(MINE, MINE + 6));
  Bytes hall;
  ad(hall, 0x09, txt("Hall lamp"));
  r2.db->onAdvert(adv(PUB, 0, -50, hall), 2, 2, 0);
  Bytes other;
  ad(other, 0x09, txt("Hall lamp 2"));
  r2.db->onAdvert(adv(NRPA, 0, -50, other), 3, 3, 0);
  CHECK(r2.db->alertCount() == 0);
}

static void testKnownClash() {
  printf("ble_known nameClash: the list ZIGMon pushes\n");
  known::Table t;
  t.cap = 4;
  std::vector<known::Entry> e(t.cap);
  std::vector<known::Cand> cand(t.cap * known::MAX_CANDS_PER_ENTRY);
  t.e = e.data();
  t.c = cand.data();
  CHECK(known::add(t, "E0:11:22:33:44:55", "Kitchen sensor", "ble", nullptr, nullptr, "Hall") == nullptr);
  CHECK(known::add(t, "02:AA:BB:CC:DD:10", "Plug Desk", "shelly", nullptr, nullptr, nullptr) == nullptr);
  CHECK(known::add(t, "00124BFFFE123456", "Door", "zigbee", nullptr, nullptr, nullptr) == nullptr);
  known::finish(t);
  const uint8_t mine[6] = {0xE0, 0x11, 0x22, 0x33, 0x44, 0x55};
  const uint8_t other[6] = {0xC7, 0x01, 0x02, 0x03, 0x04, 0x05};
  const uint8_t plugBt[6] = {0x02, 0xAA, 0xBB, 0xCC, 0xDD, 0x12};   // the Wi-Fi MAC + 2: its Bluetooth address
  CHECK(known::nameClash(t, "Kitchen sensor", mine) == -1);
  CHECK(known::nameClash(t, "KITCHEN sensor", other) == 0);
  CHECK(known::nameClash(t, "Kitchen", other) == -1);
  CHECK(known::nameClash(t, "Plug desk", plugBt) == -1);
  CHECK(known::nameClash(t, "Plug desk", other) == 1);
  CHECK(known::nameClash(t, "Door", other) == 2);        // 4 characters: counts
  CHECK(known::nameClash(t, "Doo", other) == -1);
  CHECK(known::nameClash(t, "", other) == -1 && known::nameClash(t, nullptr, other) == -1);
  known::Table empty;
  CHECK(known::nameClash(empty, "Kitchen sensor", other) == -1);
}

static void testInfoAlerts() {
  printf("new_tracker / new_device, the learn period\n");
  Config c;
  c.newAlerts = true;
  c.learnS = 600;
  Rig r(64, c);
  Db& db = *r.db;
  db.started(100);
  CHECK(db.learnLeft(100) == 600 && db.learnLeft(400) == 300 && db.learnLeft(800) == 0);
  uint8_t m[6];
  macN(m, 0xC3, 1);
  db.onAdvert(adv(m, 1, -60, {}), 1, 200, 0);   // learning: no new_device
  CHECK(alertsOfKind(db, A_NEW_DEVICE) == 0);
  macN(m, 0xC3, 2);
  db.onAdvert(adv(m, 1, -60, {}), 2, 800, 0);
  CHECK(alertsOfKind(db, A_NEW_DEVICE) == 1);
  char t[200];
  alertText(*db.alert(0), t, sizeof t);
  CHECK_STR(t, "New Bluetooth device: Bluetooth device, C3:42:00:00:00:02, signal -60 dBm");
  db.onAdvert(adv(RPA, 1, -60, {}), 3, 801, 0);   // randomised: never a new_device
  CHECK(alertsOfKind(db, A_NEW_DEVICE) == 1);
  db.onAdvert(adv(NRPA, 1, -61, airtag(false)), 4, 802, 0);   // a tracker: new_tracker, whatever its address
  CHECK(alertsOfKind(db, A_NEW_TRACKER) == 1 && strcmp(alertLevel(A_NEW_TRACKER), "info") == 0);
  alertText(*db.alert(0), t, sizeof t);
  CHECK_STR(t, "New tracker heard: AirTag, 12:34:56:78:9A:BC, signal -61 dBm");
  Bytes nm;
  ad(nm, 0x09, txt("Fake Speaker"));
  macN(m, 0xC3, 3);
  db.onAdvert(adv(m, 1, -55, nm), 5, 803, 0);
  alertText(*db.alert(0), t, sizeof t);
  CHECK_STR(t, "New Bluetooth device: Bluetooth device \"Fake Speaker\", C3:42:00:00:00:03, signal -55 dBm");
  // info alerts never go out
  Alert o;
  CHECK(!db.takeOutgoing(900, &o));
  // a flood of made-up trackers: at most 6 info lines a minute
  Rig r2(256, c);
  for (uint32_t i = 0; i < 50; i++) {
    macN(m, 0x05, i);
    r2.db->onAdvert(adv(m, 1, -60, airtag(true)), 1000 + i, 5, 0);
  }
  CHECK(alertsOfKind(*r2.db, A_NEW_TRACKER) == 6);
  // new_alerts off (the default): no new_device
  Config off;
  Rig r3(16, off);
  r3.db->started(1);
  macN(m, 0xC3, 9);
  r3.db->onAdvert(adv(m, 1, -60, {}), 1, 5000, 0);
  CHECK(alertsOfKind(*r3.db, A_NEW_DEVICE) == 0);
}

static void testOutgoing() {
  printf("alerts to ZIGMon: 6 a minute, the rest waits, info never\n");
  Config c;
  Rig r(64, c);
  Db& db = *r.db;
  FakeKnown k;
  k.names.push_back("Front door");
  const uint8_t MINE[6] = {0xE0, 0x00, 0x00, 0x00, 0x00, 0x01};
  k.macs.push_back(std::vector<uint8_t>(MINE, MINE + 6));
  db.setKnown(&k);
  Bytes nm;
  ad(nm, 0x09, txt("Front door"));
  uint8_t m[6];
  for (uint32_t i = 0; i < 10; i++) {
    macN(m, 0xC8, i);
    db.onAdvert(adv(m, 1, -50, nm), 1000 + i, 100, 0);
  }
  CHECK(alertsOfKind(db, A_IMPERSONATION) == 10 && db.alertsOf(A_IMPERSONATION) == 10);
  Alert o;
  int n = 0;
  while (db.takeOutgoing(100, &o)) n++;
  CHECK(n == 6);
  CHECK(!db.takeOutgoing(130, &o));
  n = 0;
  while (db.takeOutgoing(161, &o)) n++;
  CHECK(n == 4);
  CHECK(!db.takeOutgoing(300, &o));
  // the oldest first
  Rig r2(64, c);
  r2.db->setKnown(&k);
  for (uint32_t i = 0; i < 3; i++) {
    macN(m, 0xC9, i);
    r2.db->onAdvert(adv(m, 1, -50, nm), 1000 + i, 100 + i, 0);
  }
  CHECK(r2.db->takeOutgoing(200, &o) && o.mac[5] == 0 && r2.db->takeOutgoing(200, &o) && o.mac[5] == 1);
  // the ring overwrote what had not gone out: counted
  Rig r3(128, c);
  r3.db->setKnown(&k);
  for (uint32_t i = 0; i < 40; i++) {
    macN(m, 0xCA, i);
    r3.db->onAdvert(adv(m, 1, -50, nm), 1000 + i, 100, 0);
  }
  CHECK(r3.db->alertCount() == MAX_ALERTS);
  CHECK(r3.db->takeOutgoing(100, &o) && r3.db->outDropped() == 40 - MAX_ALERTS);
  // forgetAlerts: the page's Clear
  CHECK(r3.db->forgetAlerts() == MAX_ALERTS && r3.db->alertCount() == 0 && r3.db->alertsOf(A_IMPERSONATION) == 0);
  CHECK(!r3.db->takeOutgoing(1000, &o));
  CHECK_STR(alertName(A_TRACKER), "tracker_following");
  CHECK_STR(alertName(A_SPAM), "ble_spam");
  CHECK_STR(alertName(A_FLOOD), "adv_flood");
  CHECK_STR(alertName(A_IMPERSONATION), "impersonation");
  CHECK_STR(alertName(A_NEW_TRACKER), "new_tracker");
  CHECK_STR(alertName(A_NEW_DEVICE), "new_device");
}

static void testStats() {
  printf("stats: rates, now, the history\n");
  Config c;
  Rig r(64, c);
  Db& db = *r.db;
  db.started(1);
  db.tick(1);
  uint8_t m[6];
  // 3 devices, 10 adverts a second together, for 3 minutes; a tracker among them, a randomised one
  for (uint32_t s = 2; s <= 181; s++) {
    for (int k = 0; k < 6; k++) db.onAdvert(adv(STAT, 1, -50, svcList(0xFEED)), s * 1000 + k, s, 0);
    for (int k = 0; k < 3; k++) db.onAdvert(adv(RPA, 1, -60, {}), s * 1000 + 10 + k, s, 0);
    db.onAdvert(adv(PUB, 0, -70, ibeacon()), s * 1000 + 20, s, 0);
    db.tick(s);
  }
  const Now& n = db.now();
  CHECK(n.devices == 3 && n.trackers == 1 && n.randomised == 1 && n.publicN == 2 && n.byKind[K_TILE] == 1 &&
        n.byKind[K_IBEACON] == 1 && n.byKind[K_GENERIC] == 1);
  CHECK(n.rate > 9.5f && n.rate < 10.5f);
  const Device* d = db.find(STAT);
  CHECK(d && d->rate > 5.5f && d->rate < 6.5f);
  CHECK(db.busiest(181) == d);
  CHECK(db.minutes() == 2 || db.minutes() == 3);
  Minute mi;
  CHECK(db.minute(0, &mi) && mi.devices == 3 && mi.rate > 9.0f && mi.rate < 10.5f);
  CHECK(!db.minute(5, &mi));
  // a minute with only one device
  for (uint32_t s = 182; s <= 301; s++) {
    db.onAdvert(adv(PUB, 0, -70, ibeacon()), s * 1000, s, 0);
    db.tick(s);
  }
  CHECK(db.minute(0, &mi) && mi.devices == 1 && mi.rate > 0.9f && mi.rate < 1.1f);
  CHECK(db.now().devices == 1);
  Now five;
  db.summary(301, 300, &five);
  CHECK(five.devices == 3 && five.trackers == 1);
  // the history keeps 60 minutes
  for (uint32_t s = 301; s <= 301 + 70 * 60; s += 1) db.tick(s);
  CHECK(db.minutes() == HISTORY);
  CHECK(db.minute(0, &mi) && mi.devices == 0);
  // clear: the table and the history
  macN(m, 0xC0, 1);
  db.onAdvert(adv(m, 1, -50, {}), 1, 5000, 0);
  db.clear();
  CHECK(db.count() == 0 && db.minutes() == 0 && db.advertsTotal() == 0);
}

static void testPcap() {
  printf("the pcap: link type 251, the PDU, split scan responses, the ring\n");
  uint8_t g[PCAP_GLOBAL];
  pcapGlobal(g);
  CHECK(g[0] == 0xD4 && g[1] == 0xC3 && g[2] == 0xB2 && g[3] == 0xA1 && g[4] == 2 && g[6] == 4);
  CHECK(g[20] == 251 && g[21] == 0 && g[22] == 0 && g[23] == 0);
  CHECK((uint32_t)(g[16] | g[17] << 8) == PCAP_SNAP);
  // a non-connectable advertisement from a random address
  Bytes d = svcList(0xFEED);
  bleadv::Advert a = adv(STAT, 1, -60, d);
  uint8_t pk[2][PDU_MAX];
  size_t len[2];
  CHECK(advPackets(a, pk, len) == 1 && len[0] == 4 + 2 + 6 + d.size() + 3 && len[1] == 0);
  const uint8_t aa[4] = {0xD6, 0xBE, 0x89, 0x8E};
  CHECK(memcmp(pk[0], aa, 4) == 0);
  CHECK(pk[0][4] == (PDU_ADV_NONCONN_IND | 0x40) && pk[0][5] == 6 + d.size());
  CHECK(pk[0][6] == STAT[5] && pk[0][11] == STAT[0]);   // AdvA little-endian
  CHECK(memcmp(pk[0] + 12, d.data(), d.size()) == 0);
  CHECK(pk[0][12 + d.size()] == 0 && pk[0][13 + d.size()] == 0 && pk[0][14 + d.size()] == 0);
  // discoverable, public: ADV_IND, TxAdd 0
  Bytes f;
  ad(f, 0x01, {0x06});
  a = adv(PUB, 0, -60, f);
  advPackets(a, pk, len);
  CHECK(pk[0][4] == PDU_ADV_IND);
  // an advertisement with its scan response (active scan): split at the AD boundary
  Bytes adv1 = ibeacon();                    // 30 bytes
  Bytes rsp;
  ad(rsp, 0x09, txt("Made-up beacon"));      // 16 bytes
  a = adv(PUB, 0, -60, cat(adv1, rsp));
  CHECK(advPackets(a, pk, len) == 2);
  CHECK(len[0] == 15 + adv1.size() && pk[0][4] == PDU_ADV_IND && pk[0][5] == 6 + adv1.size());
  CHECK(len[1] == 15 + rsp.size() && pk[1][4] == PDU_SCAN_RSP && memcmp(pk[1] + 12, rsp.data(), rsp.size()) == 0);
  // the ring: records, read back, the oldest dropped when full, frozen
  std::vector<uint8_t> buf(400);
  PcapRing ring;
  ring.init(buf.data(), buf.size());
  CHECK(ring.enabled() && ring.size() == PCAP_GLOBAL && ring.records() == 0);
  a = adv(STAT, 1, -60, d);
  CHECK(ring.append(a, 1700000000, 5));
  size_t one = PCAP_REC + 15 + d.size();
  CHECK(ring.records() == 1 && ring.size() == PCAP_GLOBAL + one);
  std::vector<uint8_t> file(ring.size());
  CHECK(ring.read(0, file.data(), file.size()) == file.size());
  CHECK(memcmp(file.data(), g, PCAP_GLOBAL) == 0);
  const uint8_t* rec = file.data() + PCAP_GLOBAL;
  CHECK((uint32_t)(rec[0] | rec[1] << 8 | rec[2] << 16 | (uint32_t)rec[3] << 24) == 1700000000u && rec[4] == 5);
  CHECK(rec[8] == 15 + d.size() && rec[12] == 15 + d.size());
  CHECK(memcmp(rec + PCAP_REC, aa, 4) == 0);
  for (int i = 0; i < 30; i++) ring.append(a, 1700000001 + i, 0);
  CHECK(ring.size() <= PCAP_GLOBAL + buf.size() && ring.records() == (buf.size() / one));
  file.assign(ring.size(), 0);
  ring.read(0, file.data(), file.size());
  rec = file.data() + PCAP_GLOBAL;
  CHECK((uint32_t)(rec[0] | rec[1] << 8 | rec[2] << 16 | (uint32_t)rec[3] << 24) == 1700000030u - ring.records() + 1);
  ring.freeze(true);
  size_t before = ring.records();
  CHECK(!ring.append(a, 1, 0) && ring.records() == before);
  ring.freeze(false);
  // read in pieces gives the same bytes
  std::vector<uint8_t> pieces(ring.size());
  for (size_t off = 0; off < pieces.size(); off += 7) ring.read(off, pieces.data() + off, 7);
  std::vector<uint8_t> whole(ring.size());
  ring.read(0, whole.data(), whole.size());
  CHECK(pieces == whole);
  CHECK(ring.read(ring.size(), whole.data(), 10) == 0);
  ring.clear();
  CHECK(ring.records() == 0);
  PcapRing off;
  off.init(nullptr, 0);
  CHECK(!off.enabled() && !off.append(a, 1, 0));
}


// ---- (PROTOCOL.md 23.7) the device sheet: what an advertisement says, decrypted only with the key set here -----------
static std::vector<std::string> g_docs;   // every sheet's JSON, written out for run.sh's JSON check
static std::string sheet(const char* what, const bleadv::Advert* last, const bleadv::Advert* data, const uint8_t* key) {
  static char buf[4096];
  size_t n = bdecode::detail(last, 3, data, 9, key, buf, sizeof buf);
  CHECK(n > 0 && n == strlen(buf));
  std::string s(buf, n);
  g_docs.push_back(std::string("{\"what\":\"") + what + "\",\"decoded\":" + s + "}");
  return s;
}
static bool has(const std::string& s, const char* part) {
  bool ok = s.find(part) != std::string::npos;
  if (!ok) printf("    (not in %s: %s)\n", s.substr(0, 300).c_str(), part);
  return ok;
}
static std::string hexOf(const uint8_t* p, size_t n, bool upper) {
  std::string o;
  char t[4];
  for (size_t i = 0; i < n; i++) { snprintf(t, sizeof t, upper ? "%02X" : "%02x", p[i]); o += t; }
  return o;
}
// made-up keys: never a real device's
static const uint8_t KEY[16] = {0x3B, 0x7E, 0x01, 0x9C, 0x55, 0x2D, 0xA8, 0x10, 0xC4, 0x6F, 0x93, 0x08, 0xEE, 0x21, 0x7A, 0x4D};
static const uint8_t WRONG[16] = {0x3B, 0x7E, 0x01, 0x9C, 0x55, 0x2D, 0xA8, 0x10, 0xC4, 0x6F, 0x93, 0x08, 0xEE, 0x21, 0x7A, 0x4E};

// a BTHome v2 frame encrypted with KEY for mac (the format's nonce: MAC, UUID, info byte, counter)
static Bytes btEncrypted(const uint8_t mac[6], const Bytes& objects, uint32_t counter) {
  uint8_t info = 0x41, nonce[13], ct[32], tag[4];
  memcpy(nonce, mac, 6);
  nonce[6] = 0xD2;
  nonce[7] = 0xFC;
  nonce[8] = info;
  uint8_t c4[4] = {(uint8_t)counter, (uint8_t)(counter >> 8), (uint8_t)(counter >> 16), (uint8_t)(counter >> 24)};
  memcpy(nonce + 9, c4, 4);
  CHECK(aes::ccmEncrypt(KEY, nonce, 13, nullptr, 0, objects.data(), objects.size(), ct, tag, 4));
  Bytes d = {info};
  d.insert(d.end(), ct, ct + objects.size());
  d.insert(d.end(), c4, c4 + 4);
  d.insert(d.end(), tag, tag + 4);
  return svcData(0xFCD2, d);
}
// a MiBeacon v5 frame (frame control 0x5858: encrypted, with the MAC, with objects) encrypted with KEY
static Bytes miEncrypted(const uint8_t mac[6], const Bytes& objects) {
  Bytes head = {0x58, 0x58, 0x5B, 0x05, 0x21};             // frame control, product id 0x055B, frame counter
  uint8_t macLe[6];
  for (int k = 0; k < 6; k++) macLe[k] = mac[5 - k];
  uint8_t ext[3] = {0x01, 0x00, 0x00};
  uint8_t nonce[12], ct[32], tag[4], aad = 0x11;
  memcpy(nonce, macLe, 6);
  memcpy(nonce + 6, head.data() + 2, 3);
  memcpy(nonce + 9, ext, 3);
  CHECK(aes::ccmEncrypt(KEY, nonce, 12, &aad, 1, objects.data(), objects.size(), ct, tag, 4));
  Bytes d = head;
  d.insert(d.end(), macLe, macLe + 6);
  d.insert(d.end(), ct, ct + objects.size());
  d.insert(d.end(), ext, ext + 3);
  d.insert(d.end(), tag, tag + 4);
  return svcData(0xFE95, d);
}

static void testDecodePlain() {
  printf("the device sheet: BTHome, Govee, Ruuvi, Inkbird, Eddystone, iBeacon, Apple, the AD structures\n");
  // BTHome v2, plain: temperature, humidity, battery, a window, a button press, the packet id
  Bytes bt;
  ad(bt, 0x01, {0x06});
  ad(bt, 0x09, txt("Balcony"));
  bt = cat(bt, svcData(0xFCD2, {0x40, 0x00, 0x2A, 0x02, 0xCA, 0x09, 0x03, 0xBF, 0x13, 0x01, 0x5D, 0x2D, 0x01, 0x3A, 0x01}));
  bleadv::Advert a = adv(PUB, 0, -70, bt);
  CHECK(bdecode::carries(a));
  std::string j = sheet("bthome", &a, nullptr, nullptr);
  CHECK(has(j, "\"readings\":{\"source\":\"bthome\",\"source_words\":\"BTHome v2\""));
  CHECK(has(j, "\"state\":\"plain\""));
  CHECK(has(j, "{\"k\":\"temperature\",\"label\":\"Temperature\",\"v\":25.06,\"unit\":\"\xC2\xB0" "C\",\"d\":2}"));
  CHECK(has(j, "{\"k\":\"humidity\",\"label\":\"Humidity\",\"v\":50.55,\"unit\":\"%\",\"d\":2}"));
  CHECK(has(j, "\"k\":\"battery\""));
  CHECK(has(j, "\"binary\":[{\"k\":\"window\",\"label\":\"Window\",\"on\":true}]"));
  CHECK(has(j, "\"events\":[{\"k\":\"button\",\"n\":1,\"v\":\"press\"}]"));
  CHECK(has(j, "\"packet_id\":42"));
  CHECK(j.find("encryption") == std::string::npos && j.find("key_on_gateway") == std::string::npos);
  CHECK(has(j, "\"adv\":{\"ago\":3,\"len\":"));
  CHECK(has(j, "\"name\":\"Balcony\",\"name_complete\":true"));
  CHECK(has(j, "\"flags\":{\"v\":6,\"words\":[\"LE general discoverable\",\"BR/EDR not supported\"]}"));
  CHECK(has(j, "\"service_data\":[{\"uuid\":\"0xFCD2\",\"name\":\"BTHome\",\"hex\":\"40002A02CA09"));
  CHECK(j.find("data_adv") == std::string::npos);   // no separate data advertisement given
  char sm[96];
  bdecode::summary(a, nullptr, sm, sizeof sm);
  CHECK(strstr(sm, "25.1 \xC2\xB0" "C") && strstr(sm, "51 %") && strstr(sm, "Window on"));
  // an advertisement that says nothing: not kept as data; Apple's message types named
  Bytes ph = apple(0x10, 5);
  ph = cat(ph, apple(0x0C, 3));
  bleadv::Advert ap = adv(RPA, 1, -50, ph);
  CHECK(!bdecode::carries(ap));
  const char* at[4];
  CHECK(bdecode::appleTypes(ap, at, 4) == 1 && !strcmp(at[0], "Nearby info"));   // the first 0xFF structure only
  j = sheet("apple", &ap, nullptr, nullptr);
  CHECK(has(j, "\"apple\":[\"Nearby info\"]") && j.find("\"readings\"") == std::string::npos && has(j, "\"company\":\"0x004C\",\"vendor\":\"Apple\""));
  bdecode::summary(ap, nullptr, sm, sizeof sm);
  CHECK(sm[0] == 0);
  // Govee H5075 (company 0xEC88): 22.5 °C, 45.0 %, battery 89 %
  Bytes gv;
  ad(gv, 0x09, txt("GVH5075_9F01"));
  gv = cat(gv, mfr(0xEC88, {0x00, 0x03, 0x70, 0xAA, 0x59, 0x00}));
  bleadv::Advert g = adv(PUB, 0, -77, gv);
  CHECK(bdecode::carries(g));
  j = sheet("govee", &g, &g, nullptr);
  CHECK(has(j, "\"source\":\"govee\"") && has(j, "\"model\":\"H5075\"") && has(j, "\"k\":\"temperature\",\"label\":\"Temperature\",\"v\":22.5") &&
        has(j, "\"k\":\"humidity\",\"label\":\"Humidity\",\"v\":45") && has(j, "\"v\":89"));
  CHECK(j.find("data_adv") == std::string::npos);   // the same bytes as the last one: once
  // Ruuvi RAWv2 (the format's own example values, the address in it made up)
  Bytes rv5 = {0x05, 0x12, 0xFC, 0x53, 0x94, 0xC3, 0x7C, 0x00, 0x04, 0xFF, 0xFC, 0x04, 0x0C, 0xAC, 0x36, 0x42, 0x00, 0xCD,
               0xC2, 0x00, 0x00, 0x11, 0x22, 0x33};
  bleadv::Advert rv = adv(STAT, 1, -66, mfr(0x0499, rv5));
  bdecode::Ruuvi R;
  CHECK(bdecode::ruuvi(rv, &R) && R.format == 5 && R.hasT && R.hasH && R.hasP && R.hasAcc && R.hasBatt && R.hasTx);
  CHECK(fabs(R.t - 24.3f) < 0.01f && fabs(R.h - 53.49f) < 0.01f && fabs(R.p - 1000.44f) < 0.01f);
  CHECK(fabs(R.ax - 0.004f) < 1e-4f && fabs(R.ay + 0.004f) < 1e-4f && fabs(R.az - 1.036f) < 1e-4f);
  CHECK(fabs(R.batt - 2.977f) < 1e-3f && R.tx == 4 && R.move == 66 && R.seq == 205 && R.mac[0] == 0xC2 && R.mac[5] == 0x33);
  CHECK(bdecode::carries(rv));
  j = sheet("ruuvi", &rv, &rv, nullptr);
  CHECK(has(j, "\"source\":\"ruuvi\",\"source_words\":\"Ruuvi RAWv2 (format 5)\"") && has(j, "\"v\":24.30") && has(j, "\"k\":\"pressure\",\"label\":\"Pressure\",\"v\":1000.44,\"unit\":\"hPa\"") &&
        has(j, "\"k\":\"voltage\",\"label\":\"Battery\",\"v\":2.977,\"unit\":\"V\"") && has(j, "\"k\":\"accel_z\",\"label\":\"Acceleration Z\",\"v\":1.036") &&
        has(j, "\"k\":\"tx_power\",\"label\":\"TX power\",\"v\":4") && has(j, "\"k\":\"movement\",\"label\":\"Movements\",\"v\":66") && has(j, "\"packet_id\":205") &&
        has(j, "\"company\":\"0x0499\",\"vendor\":\"Ruuvi\""));
  // the "not available" values: left out
  Bytes rvx = rv5;
  rvx[1] = 0x80; rvx[2] = 0x00; rvx[3] = 0xFF; rvx[4] = 0xFF; rvx[13] = 0xFF; rvx[14] = 0xFF;
  rv = adv(STAT, 1, -66, mfr(0x0499, rvx));
  CHECK(bdecode::ruuvi(rv, &R) && !R.hasT && !R.hasH && R.hasP && !R.hasBatt && !R.hasTx);
  j = sheet("ruuvi-na", &rv, &rv, nullptr);
  CHECK(j.find("\"temperature\"") == std::string::npos && j.find("\"humidity\"") == std::string::npos);
  // Ruuvi RAWv1: -1.25 °C (sign bit), 50 %, 1013.25 hPa, battery 2.9 V
  Bytes rv3 = {0x03, 0x64, 0x81, 0x19, 0xC8, 0x7D, 0x00, 0x00, 0x00, 0x00, 0x03, 0xE8, 0x0B, 0x54};
  rv = adv(STAT, 1, -66, mfr(0x0499, rv3));
  CHECK(bdecode::ruuvi(rv, &R) && R.format == 3 && fabs(R.t + 1.25f) < 0.01f && fabs(R.h - 50.0f) < 0.01f &&
        fabs(R.p - 1013.25f) < 0.01f && fabs(R.az - 1.0f) < 1e-4f && fabs(R.batt - 2.9f) < 1e-3f);
  // Inkbird IBS-TH ("sps"): the temperature where a company id would be
  Bytes ik;
  ad(ik, 0x09, txt("sps"));
  ik = cat(ik, mfr(0x0929, {0xD7, 0x11, 0x00, 0x12, 0x34, 0x55, 0x08}));
  bleadv::Advert k = adv(PUB, 0, -80, ik);
  bdecode::Inkbird K;
  CHECK(bdecode::inkbird(k, &K) && fabs(K.t - 23.45f) < 0.01f && K.hasH && fabs(K.h - 45.67f) < 0.01f && K.batt == 85 && !K.external);
  CHECK(bdecode::carries(k));
  j = sheet("inkbird", &k, &k, nullptr);
  CHECK(has(j, "\"source\":\"inkbird\"") && has(j, "\"v\":23.45") && has(j, "\"v\":45.67") && has(j, "\"v\":85"));
  Bytes ik2;
  ad(ik2, 0x09, txt("other"));
  ik2 = cat(ik2, mfr(0x0929, {0xD7, 0x11, 0x00, 0x12, 0x34, 0x55, 0x08}));
  CHECK(!bdecode::inkbird(adv(PUB, 0, -80, ik2), &K));   // only by its name
  // Eddystone TLM: 3.00 V, 21.5 °C, 12345 adverts, 1000 s; then UID and URL; an encrypted TLM
  Bytes tlm = svcData(0xFEAA, {0x20, 0x00, 0x0B, 0xB8, 0x15, 0x80, 0x00, 0x00, 0x30, 0x39, 0x00, 0x00, 0x27, 0x10});
  bleadv::Advert e = adv(STAT, 1, -80, tlm);
  bdecode::Eddystone E;
  CHECK(bdecode::eddystone(e, &E) && E.frame == bdecode::E_TLM && E.mv == 3000 && E.hasTemp && fabs(E.temp - 21.5f) < 0.01f &&
        E.advCount == 12345 && E.uptime10 == 10000);
  CHECK(bdecode::carries(e));
  j = sheet("eddystone-tlm", &e, &e, nullptr);
  CHECK(has(j, "\"beacon\":{\"type\":\"eddystone_tlm\"") && has(j, "\"k\":\"voltage\",\"label\":\"Battery\",\"v\":3.00,\"unit\":\"V\"") &&
        has(j, "\"v\":21.5") && has(j, "\"k\":\"adverts\",\"label\":\"Adverts sent\",\"v\":12345") && has(j, "\"k\":\"uptime\",\"label\":\"Uptime\",\"v\":1000,\"unit\":\"s\""));
  bdecode::summary(e, nullptr, sm, sizeof sm);
  CHECK(!strcmp(sm, "3.00 V \xC2\xB7 21.5 \xC2\xB0" "C"));
  Bytes uid = {0x00, 0xEB};
  for (int i = 0; i < 16; i++) uid.push_back((uint8_t)(0xA0 + i));
  e = adv(STAT, 1, -80, svcData(0xFEAA, uid));
  j = sheet("eddystone-uid", &e, &e, nullptr);
  CHECK(has(j, "\"type\":\"eddystone_uid\"") && has(j, "\"namespace\":\"A0A1A2A3A4A5A6A7A8A9\"") && has(j, "\"instance\":\"AAABACADAEAF\"") && has(j, "\"tx0\":-21"));
  Bytes url = {0x10, 0xEE, 0x03};
  url = cat(url, txt("example"));
  url.push_back(0x07);
  e = adv(STAT, 1, -80, svcData(0xFEAA, url));
  CHECK(bdecode::eddystone(e, &E) && E.frame == bdecode::E_URL && !strcmp(E.url, "https://example.com"));
  j = sheet("eddystone-url", &e, nullptr, nullptr);
  CHECK(has(j, "\"url\":\"https://example.com\""));
  e = adv(STAT, 1, -80, svcData(0xFEAA, {0x20, 0x01, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x01}));
  CHECK(bdecode::eddystone(e, &E) && E.frame == bdecode::E_ETLM);
  j = sheet("eddystone-etlm", &e, nullptr, nullptr);
  CHECK(has(j, "\"type\":\"eddystone_etlm\"") && has(j, "\"state\":\"unreadable\""));
  // iBeacon
  bleadv::Advert ib = adv(STAT, 1, -84, ibeacon());
  CHECK(bdecode::carries(ib));
  j = sheet("ibeacon", &ib, &ib, nullptr);
  CHECK(has(j, "\"beacon\":{\"type\":\"ibeacon\",\"words\":\"iBeacon\",\"uuid\":\"11111111-1111-1111-1111-111111111111\",\"major\":1,\"minor\":2,\"power\":-59}"));
  bdecode::summary(ib, nullptr, sm, sizeof sm);
  CHECK(!strcmp(sm, "iBeacon 1 / 2"));
  // the last advertisement and the last with data differ: both described
  bleadv::Advert nm = adv(PUB, 0, -70, cat(Bytes{0x02, 0x01, 0x06}, Bytes{0x05, 0x09, 'B', 'a', 'l', 'c'}));
  j = sheet("bthome-two", &nm, &a, nullptr);
  CHECK(has(j, "\"adv\":{\"ago\":3,\"len\":9") && has(j, "\"data_adv\":{\"ago\":9,") && has(j, "\"source\":\"bthome\"") && has(j, "\"name_complete\":true"));
  // a 128-bit service UUID and an AD type not otherwise described
  Bytes u128;
  Bytes uu;
  for (int i = 0; i < 16; i++) uu.push_back((uint8_t)i);
  ad(u128, 0x07, uu);
  ad(u128, 0x24, {0x01, 0x02});
  bleadv::Advert ux = adv(STAT, 1, -60, u128);
  j = sheet("uuid128", &ux, nullptr, nullptr);
  CHECK(has(j, "\"services128\":[\"0f0e0d0c-0b0a-0908-0706-050403020100\"]") && has(j, "\"other\":[{\"type\":\"0x24\",\"hex\":\"0102\"}]"));
  // too small a buffer: nothing, never half a document
  char tiny[40];
  CHECK(bdecode::detail(&a, 1, nullptr, 0, nullptr, tiny, sizeof tiny) == 0 && tiny[0] == 0);
  // the writer escapes
  char jb[64];
  bdecode::Json w(jb, sizeof jb);
  w.obj();
  w.str("s", "a\"b\\c\n");
  w.num("n", -0.001, 2);
  w.end();
  CHECK(w.ok() && !strcmp(jb, "{\"s\":\"a\\\"b\\\\c\\u000a\",\"n\":0.00}"));
}

static void testDecodeEncrypted() {
  printf("the device sheet: encrypted frames - read only with the key set for that address here, never written\n");
  static const uint8_t MAC[6] = {0x02, 0x5E, 0x11, 0x22, 0x33, 0x44};   // made up
  Bytes plain = {0x02, 0xCA, 0x09, 0x03, 0xBF, 0x13};                 // 25.06 °C, 50.55 %
  bleadv::Advert a = adv(MAC, 0, -64, btEncrypted(MAC, plain, 0x00000105));
  CHECK(bdecode::carries(a));   // an encrypted frame is kept: the sheet says it is encrypted
  const std::string kU = hexOf(KEY, 16, true), kL = hexOf(KEY, 16, false);
  // no key on this gateway: encrypted, nothing decoded
  std::string j = sheet("bthome-encrypted-nokey", &a, &a, nullptr);
  CHECK(has(j, "\"encryption\":\"BTHome\",\"key_on_gateway\":false,\"state\":\"encrypted\"") && has(j, "\"counter\":261"));
  CHECK(j.find("\"values\"") == std::string::npos && j.find("25.06") == std::string::npos && j.find("temperature") == std::string::npos);
  char sm[96];
  bdecode::summary(a, nullptr, sm, sizeof sm);
  CHECK(!strcmp(sm, "encrypted"));
  // the key set for it: decrypted, the values
  j = sheet("bthome-encrypted-key", &a, &a, KEY);
  CHECK(has(j, "\"encryption\":\"BTHome\",\"key_on_gateway\":true,\"state\":\"decrypted\"") && has(j, "\"v\":25.06") && has(j, "\"v\":50.55"));
  CHECK(j.find(kU) == std::string::npos && j.find(kL) == std::string::npos);
  bdecode::summary(a, KEY, sm, sizeof sm);
  CHECK(strstr(sm, "25.1 \xC2\xB0" "C") != nullptr);
  // a wrong key (a key set for this address that does not fit): not read, said so
  j = sheet("bthome-encrypted-wrong", &a, &a, WRONG);
  CHECK(has(j, "\"state\":\"key_failed\"") && j.find("25.06") == std::string::npos && j.find("\"values\"") == std::string::npos);
  bdecode::summary(a, WRONG, sm, sizeof sm);
  CHECK(!strcmp(sm, "encrypted (the key does not fit)"));
  // the same frame from another address (another nonce): the key does not open it
  static const uint8_t OTHER[6] = {0x02, 0x5E, 0x11, 0x22, 0x33, 0x45};
  bleadv::Advert b = adv(OTHER, 0, -64, btEncrypted(MAC, plain, 0x00000105));
  j = sheet("bthome-encrypted-other", &b, &b, KEY);
  CHECK(has(j, "\"state\":\"key_failed\"") && j.find("25.06") == std::string::npos);
  // MiBeacon v5 encrypted: no key - encrypted; the key - the humidity (0x1006: 46.7 %)
  bleadv::Advert m = adv(MAC, 0, -70, miEncrypted(MAC, {0x06, 0x10, 0x02, 0xD3, 0x01}));
  j = sheet("mibeacon-encrypted-nokey", &m, &m, nullptr);
  CHECK(has(j, "\"source\":\"mibeacon\"") && has(j, "\"encryption\":\"MiBeacon\",\"key_on_gateway\":false,\"state\":\"encrypted\"") &&
        j.find("46.7") == std::string::npos);
  j = sheet("mibeacon-encrypted-key", &m, &m, KEY);
  CHECK(has(j, "\"state\":\"decrypted\"") && has(j, "\"k\":\"humidity\",\"label\":\"Humidity\",\"v\":46.7") && has(j, "\"model\":\"LYWSD03MMC\""));
  CHECK(j.find(kU) == std::string::npos && j.find(kL) == std::string::npos);
  // no document of all the test wrote holds the key
  for (const std::string& d : g_docs) CHECK(d.find(kU) == std::string::npos && d.find(kL) == std::string::npos);
  // the table keeps the frames: the last one heard and the last with data
  Config c;
  Rig r(4, c);
  r.db->started(1);
  r.db->onAdvert(a, 1000, 10, 0);
  Bytes nameOnly;
  ad(nameOnly, 0x09, txt("SBHT-003C"));
  r.db->onAdvert(adv(MAC, 0, -66, nameOnly), 2000, 12, 0);   // a scan response with the name only
  const Device* d = r.db->find(MAC);
  bleadv::Advert la, da;
  CHECK(d && lastAdvert(*d, &la) && dataAdvert(*d, &da) && d->dataS == 10 && d->lastS == 12);
  CHECK(la.len == nameOnly.size() && !memcmp(la.data, nameOnly.data(), la.len) && !memcmp(la.mac, MAC, 6) && la.addrType == 0);
  CHECK(da.len == a.len && !memcmp(da.data, a.data, da.len));
  j = sheet("table", &la, &da, KEY);
  CHECK(has(j, "\"state\":\"decrypted\"") && has(j, "\"data_adv\":{\"ago\":9"));
  // a device heard with nothing to decode keeps no data
  r.db->onAdvert(adv(RPA, 1, -50, apple(0x10, 5)), 3000, 13, 0);
  d = r.db->find(RPA);
  CHECK(d && d->rawLen > 0 && d->dataLen == 0 && !dataAdvert(*d, &da));
}

int main(int argc, char** argv) {
  testClassify();
  testAddresses();
  testTable();
  testShellyKind();
  testTracker();
  testSpam();
  testFlood();
  testImpersonation();
  testKnownClash();
  testInfoAlerts();
  testOutgoing();
  testStats();
  testPcap();
  testDecodePlain();
  testDecodeEncrypted();
  if (argc > 1) {   // run.sh checks that every sheet is valid JSON
    FILE* f = fopen(argv[1], "w");
    if (f) {
      fputs("[", f);
      for (size_t i = 0; i < g_docs.size(); i++) fprintf(f, "%s%s\n", i ? "," : "", g_docs[i].c_str());
      fputs("]\n", f);
      fclose(f);
    }
  }
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
