// Native unit tests of the BLE device identification (ble_ident, firmware 1.1.1): the name from
// the advertisement and the scan response, the manufacturer, the recognised kinds, Appearance,
// services, TX power and the address type. Run with esp32/tests/run.sh.
//
// Each vector is built byte by byte from the public format it stands for (Apple's iBeacon
// specification, Google's Eddystone and Fast Pair, Microsoft's Swift Pair and CDP beacons, the
// Apple Continuity messages as documented by furiousMAC/continuity, the Bluetooth SIG's assigned
// numbers, the sensor formats of test_ble.cpp). Every MAC address, UUID and name here is made up.
#include <stdio.h>
#include <string.h>

#include <initializer_list>
#include <string>
#include <vector>

#include "../ZigmonGateway/ble_adv.h"
#include "../ZigmonGateway/ble_ident.h"

using namespace gw;
using namespace gw::bleid;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                  \
  do {                                                                               \
    if (cond) g_pass++;                                                              \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); }     \
  } while (0)
#define CHECK_STR(a, b)                                                                   \
  do {                                                                                    \
    std::string _a = (a), _b = (b);                                                       \
    if (_a == _b) g_pass++;                                                               \
    else { g_fail++; printf("  FAIL %s:%d: %s\n    got  %s\n    want %s\n", __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); } \
  } while (0)

static bleadv::Advert adv(std::vector<int> bytes, const char* mac = "C2:00:00:00:00:01", int type = 1, int rssi = -60) {
  bleadv::Advert a;
  memset(&a, 0, sizeof a);
  for (int b : bytes)
    if (a.len < bleadv::ADV_MAX) a.data[a.len++] = (uint8_t)b;
  a.rssi = (int8_t)rssi;
  a.addrType = (uint8_t)type;
  bleadv::parseMac(mac, a.mac);
  return a;
}
// one AD structure
static std::vector<int> ad(int type, std::vector<int> data) {
  std::vector<int> v = {(int)data.size() + 1, type};
  v.insert(v.end(), data.begin(), data.end());
  return v;
}
static std::vector<int> str(const char* s) {
  std::vector<int> v;
  for (const char* p = s; *p; p++) v.push_back((uint8_t)*p);
  return v;
}
static std::vector<int> cat(std::initializer_list<std::vector<int>> parts) {
  std::vector<int> v;
  for (auto& p : parts) v.insert(v.end(), p.begin(), p.end());
  return v;
}
static std::vector<int> fill(int n, int b) { return std::vector<int>((size_t)n, b); }
static const std::vector<int> FLAGS = {0x02, 0x01, 0x06};

static Ident idOf(const bleadv::Advert& a) {
  Ident id;
  reset(&id);
  identify(a, &id);
  return id;
}
static std::string titleOf(const Ident& id) {
  char t[48];
  title(id, t, sizeof t);
  return t;
}
static std::string makerOf(const Ident& id) {
  const char* m = maker(id);
  return m ? m : "";
}

static void testAddress() {
  printf("address types\n");
  uint8_t m[6];
  bleadv::parseMac("12:34:56:78:9A:BC", m);
  CHECK(addrKind(0, m) == ADDR_PUBLIC);
  bleadv::parseMac("D4:00:11:22:33:44", m);          // 11xxxxxx: static random
  CHECK(addrKind(1, m) == ADDR_STATIC);
  bleadv::parseMac("5E:00:11:22:33:44", m);          // 01xxxxxx: resolvable private
  CHECK(addrKind(1, m) == ADDR_RPA);
  bleadv::parseMac("1E:00:11:22:33:44", m);          // 00xxxxxx: non-resolvable
  CHECK(addrKind(1, m) == ADDR_NRPA);
  CHECK_STR(addrKindName(ADDR_RPA), "rpa");
  CHECK_STR(addrKindName(ADDR_STATIC), "static");
  CHECK_STR(catName(CAT_KEYBOARD), "keyboard");
  CHECK_STR(catName(200), "unknown");
  CHECK_STR(kindName(K_FINDMY), "findmy");
}

static void testNames() {
  printf("local names: complete, shortened, the scan response, UTF-8, 32 bytes\n");
  Ident id = idOf(adv(cat({FLAGS, ad(0x08, str("Kitch"))})));
  CHECK_STR(id.name, "Kitch");
  CHECK(!(id.flags & F_NAME_COMPLETE));
  // the scan response brings the complete name: it replaces the shortened one
  identify(adv(ad(0x09, str("Kitchen speaker"))), &id);
  CHECK_STR(id.name, "Kitchen speaker");
  CHECK(id.flags & F_NAME_COMPLETE);
  // ... and a later shortened one does not replace it
  identify(adv(ad(0x08, str("K"))), &id);
  CHECK_STR(id.name, "Kitchen speaker");
  // complete over shortened in one packet, whatever the order
  CHECK_STR(idOf(adv(cat({ad(0x08, str("Ab")), ad(0x09, str("Abcdef"))}))).name, "Abcdef");
  // UTF-8 kept; control characters and invalid bytes as '?'
  CHECK_STR(idOf(adv(ad(0x09, {'C', 'a', 'f', 0xC3, 0xA9, ' ', 0x01, 0xFF, 'x'}))).name, "Caf\xC3\xA9 ??x");
  CHECK_STR(idOf(adv(ad(0x09, {0xE2, 0x82}))).name, "??");            // a cut 3-byte sequence
  CHECK_STR(idOf(adv(ad(0x09, {0xC0, 0x80}))).name, "??");            // overlong NUL
  CHECK_STR(idOf(adv(ad(0x09, {0xED, 0xA0, 0x80}))).name, "???");     // a surrogate
  CHECK_STR(idOf(adv(ad(0x09, {'A', 'B', 0, 0, 0}))).name, "AB");     // NUL padding
  CHECK_STR(idOf(adv(ad(0x09, str("Tag   ")))).name, "Tag");           // trailing blanks
  // at most 32 bytes, never half a character: 31 'a' then "é" (2 bytes) -> the é does not fit
  std::vector<int> longName = fill(31, 'a');
  longName.push_back(0xC3);
  longName.push_back(0xA9);
  Ident l = idOf(adv(ad(0x09, longName)));
  CHECK(strlen(l.name) == 31 && l.name[30] == 'a');
  l = idOf(adv(ad(0x09, fill(40, 'b'))));
  CHECK(strlen(l.name) == 32);
  char small[6];
  bool complete = false;
  CHECK(localName(adv(ad(0x09, str("Hello world"))), small, sizeof small, &complete) && complete);
  CHECK_STR(small, "Hello");
  CHECK(!localName(adv(FLAGS), small, sizeof small, &complete));
}

static void testBeacons() {
  printf("iBeacon and Eddystone\n");
  // iBeacon from a phone app: Apple 4C 00, 02 15, UUID, major 10, minor 7, -59 dBm; a rotating address
  Ident id = idOf(adv(cat({FLAGS, ad(0xFF, {0x4C, 0x00, 0x02, 0x15, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0x4D, 0xEF, 0x80, 0x01,
                                           0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x00, 0x0A, 0x00, 0x07, 0xC5})}),
                      "4A:11:22:33:44:55"));
  CHECK(id.kind == K_IBEACON && id.cat == CAT_BEACON && id.addr == ADDR_RPA);
  CHECK_STR(id.what, "iBeacon");
  CHECK_STR(id.detail, "12345678\xE2\x80\xA6 major 10 minor 7 \xC2\xB7 -59 dBm at 1 m");
  CHECK_STR(makerOf(id), "Apple");
  CHECK_STR(titleOf(id), "iBeacon");
  // Eddystone UID: frame 00, tx -20, namespace 10 bytes, instance 6 bytes
  id = idOf(adv(cat({FLAGS, ad(0x03, {0xAA, 0xFE}), ad(0x16, {0xAA, 0xFE, 0x00, 0xEC, 0xA1, 0xB2, 0xC3, 0xD4, 5, 6, 7, 8, 9, 10,
                                                               0x00, 0x00, 0x00, 0x00, 0x00, 0x2A, 0x00, 0x00})})));
  CHECK(id.kind == K_EDDYSTONE && id.cat == CAT_BEACON && (id.flags & F_TX) && id.tx == -20);
  CHECK_STR(id.what, "Eddystone UID");
  CHECK_STR(id.detail, "ns a1b2c3d4\xE2\x80\xA6 inst 00000000002a");
  CHECK_STR(makerOf(id), "Google");
  // Eddystone URL: https:// "example" .com/ "door"
  id = idOf(adv(cat({FLAGS, ad(0x16, cat({{0xAA, 0xFE, 0x10, 0xF4, 0x03}, str("example"), {0x00}, str("door")}))})));
  CHECK_STR(id.what, "Eddystone URL");
  CHECK_STR(id.detail, "https://example.com/door");
  id = idOf(adv(ad(0x16, cat({{0xAA, 0xFE, 0x10, 0xF4, 0x00}, str("example"), {0x07}}))));
  CHECK_STR(id.detail, "http://www.example.com");
  // Eddystone TLM: version 0, 3000 mV, 22.5 °C (0x1680), counts
  id = idOf(adv(ad(0x16, {0xAA, 0xFE, 0x20, 0x00, 0x0B, 0xB8, 0x16, 0x80, 0, 0, 0, 9, 0, 0, 1, 0})));
  CHECK_STR(id.what, "Eddystone TLM");
  CHECK_STR(id.detail, "battery 3.00 V \xC2\xB7 22.5 \xC2\xB0" "C");
  id = idOf(adv(ad(0x16, {0xAA, 0xFE, 0x20, 0x00, 0x0B, 0xB8, 0x80, 0x00, 0, 0, 0, 9, 0, 0, 1, 0})));
  CHECK_STR(id.detail, "battery 3.00 V");                                    // no temperature
  id = idOf(adv(ad(0x16, {0xAA, 0xFE, 0x30, 0xF4, 1, 2, 3, 4, 5, 6, 7, 8})));
  CHECK_STR(id.what, "Eddystone EID");
}

static void testApple() {
  printf("Apple Continuity: AirPods, Find My, nearby info, Handoff, AirPlay\n");
  // AirPods Pro: proximity pairing 07, length 25, prefix 01, model 0E 20, then status bytes
  Ident id = idOf(adv(cat({FLAGS, ad(0xFF, cat({{0x4C, 0x00, 0x07, 0x19, 0x01, 0x0E, 0x20}, fill(22, 0x55)}))}), "6C:01:02:03:04:05"));
  CHECK(id.kind == K_AIRPODS && id.cat == CAT_AUDIO && id.addr == ADDR_RPA);
  CHECK_STR(id.what, "AirPods Pro");
  CHECK_STR(titleOf(id), "AirPods Pro");
  id = idOf(adv(ad(0xFF, cat({{0x4C, 0x00, 0x07, 0x19, 0x01, 0x99, 0x20}, fill(22, 0)}))));
  CHECK_STR(id.what, "AirPods / Beats");                                       // a model not in the table
  // AirTag / Find My away from its owner: 12, length 25 (the key), static random address
  id = idOf(adv(ad(0xFF, cat({{0x4C, 0x00, 0x12, 0x19, 0x10}, fill(24, 0x33)})), "E1:02:03:04:05:06"));
  CHECK(id.kind == K_FINDMY && id.cat == CAT_TAG && id.addr == ADDR_STATIC);
  CHECK_STR(id.what, "AirTag / Find My");
  CHECK_STR(id.detail, "Find My, away from its owner");
  id = idOf(adv(ad(0xFF, {0x4C, 0x00, 0x12, 0x02, 0x00, 0x01})));
  CHECK_STR(id.detail, "Find My, near its owner");
  // an iPhone: nearby info (10) and Handoff (0C) in one packet -> nearby info
  id = idOf(adv(cat({FLAGS, ad(0xFF, cat({{0x4C, 0x00, 0x0C, 0x0E, 0x00}, fill(13, 0x11), {0x10, 0x05, 0x01, 0x18, 0x44, 0x2B, 0x7C}}))}),
                "71:AA:BB:CC:DD:EE"));
  CHECK(id.kind == K_APPLE && id.cat == CAT_PHONE && id.addr == ADDR_RPA);
  CHECK_STR(id.what, "Apple device (nearby info)");
  id = idOf(adv(ad(0xFF, cat({{0x4C, 0x00, 0x0C, 0x0E, 0x00}, fill(13, 0x11)}))));
  CHECK_STR(id.what, "Apple device (Handoff)");
  id = idOf(adv(ad(0xFF, {0x4C, 0x00, 0x09, 0x06, 0x03, 0x00, 0xC0, 0xA8, 0x01, 0x20})));
  CHECK(id.cat == CAT_TV);
  CHECK_STR(id.what, "AirPlay target");
  // Apple data with a truncated message, and with none at all
  id = idOf(adv(ad(0xFF, {0x4C, 0x00, 0x10, 0x09, 0x01})));
  CHECK_STR(id.what, "Apple device");
  id = idOf(adv(ad(0xFF, {0x4C, 0x00})));
  CHECK_STR(id.what, "Apple device");
  CHECK_STR(makerOf(id), "Apple");
}

static void testMicrosoftGoogleSamsungTile() {
  printf("Swift Pair, CDP, Fast Pair, SmartTag, Tile, Chipolo, Exposure Notification\n");
  // a Windows PC: CDP scenario 01, version 1 | device type 9 (Windows desktop)
  Ident id = idOf(adv(ad(0xFF, cat({{0x06, 0x00, 0x01, 0x29, 0x20, 0x00}, fill(20, 0x42)})), "5B:01:02:03:04:05"));
  CHECK(id.kind == K_MS_CDP && id.cat == CAT_COMPUTER && id.addr == ADDR_RPA);
  CHECK_STR(id.what, "Windows PC");
  CHECK_STR(makerOf(id), "Microsoft");
  CHECK_STR(idOf(adv(ad(0xFF, {0x06, 0x00, 0x01, 0x21}))).what, "Xbox");
  CHECK_STR(idOf(adv(ad(0xFF, {0x06, 0x00, 0x01, 0x28}))).what, "Android phone (Microsoft app)");
  CHECK_STR(idOf(adv(ad(0xFF, {0x06, 0x00, 0x01, 0x3F}))).what, "Windows device");
  // a keyboard in Swift Pair mode: 03, sub-scenario 00, RSSI 0x80, its display name; Appearance keyboard (0x03C1)
  id = idOf(adv(cat({FLAGS, ad(0xFF, cat({{0x06, 0x00, 0x03, 0x00, 0x80}, str("Desk Keys")})), ad(0x19, {0xC1, 0x03})})));
  CHECK(id.kind == K_SWIFTPAIR && id.cat == CAT_KEYBOARD);
  CHECK_STR(id.name, "Desk Keys");
  CHECK_STR(titleOf(id), "Desk Keys");
  CHECK_STR(appearanceName(id.appearance), "Keyboard");
  // Microsoft data of another scenario: not recognised, still Microsoft
  id = idOf(adv(ad(0xFF, {0x06, 0x00, 0x07, 0x01})));
  CHECK(id.kind == K_NONE);
  CHECK_STR(titleOf(id), "Microsoft device");
  // Google Fast Pair in pairing mode: service data FE2C with the 3-byte model id
  id = idOf(adv(cat({FLAGS, ad(0x16, {0x2C, 0xFE, 0x12, 0xAB, 0x34}), ad(0x0A, {0xF6})})));
  CHECK(id.kind == K_FASTPAIR && id.cat == CAT_AUDIO && (id.flags & F_TX) && id.tx == -10);
  CHECK_STR(id.detail, "model 12AB34, pairing mode");
  CHECK_STR(makerOf(id), "Google");
  // Samsung SmartTag: service data FD5A
  id = idOf(adv(cat({FLAGS, ad(0x16, cat({{0x5A, 0xFD}, fill(18, 0x21)}))}), "C9:00:00:00:12:34"));
  CHECK(id.kind == K_SMARTTAG && id.cat == CAT_TAG && id.addr == ADDR_STATIC);
  CHECK_STR(makerOf(id), "Samsung");
  // Tile: the service list FEED and its service data
  id = idOf(adv(cat({FLAGS, ad(0x03, {0xED, 0xFE}), ad(0x16, {0xED, 0xFE, 0x02, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66})}), "DA:00:00:00:56:78"));
  CHECK(id.kind == K_TILE && id.cat == CAT_TAG);
  CHECK_STR(id.what, "Tile tracker");
  CHECK_STR(makerOf(id), "Tile");
  CHECK(idOf(adv(ad(0x16, {0xEC, 0xFE, 1, 2}))).kind == K_TILE);
  CHECK(idOf(adv(ad(0x03, {0x33, 0xFE}))).kind == K_CHIPOLO);
  // Exposure Notification: service list FD6F, service data FD6F with 20 bytes
  id = idOf(adv(cat({FLAGS, ad(0x03, {0x6F, 0xFD}), ad(0x16, cat({{0x6F, 0xFD}, fill(20, 0x7A)}))}), "4F:00:00:00:00:01"));
  CHECK(id.kind == K_EXPOSURE && id.cat == CAT_PHONE && id.addr == ADDR_RPA);
  CHECK_STR(id.what, "Phone (COVID app)");
}

static void testSensors() {
  printf("the blesense formats, with their values\n");
  // PVVX on a Xiaomi LYWSD03MMC: 22.50 °C, 42.78 %, 2.967 V, 89 %
  Ident id = idOf(adv(cat({FLAGS, ad(0x16, {0x1A, 0x18, 0x56, 0x34, 0x12, 0x38, 0xC1, 0xA4, 0xCA, 0x08, 0xB6, 0x10, 0x97, 0x0B, 0x59, 0x2A, 0x04})}),
                      "A4:C1:38:12:34:56", 0));
  CHECK(id.kind == K_SENSOR && id.cat == CAT_SENSOR && id.addr == ADDR_PUBLIC);
  CHECK_STR(id.what, "Thermometer (PVVX)");
  CHECK_STR(id.detail, "22.5 \xC2\xB0" "C \xC2\xB7 43 % \xC2\xB7 89 % \xC2\xB7 2.97 V");
  CHECK_STR(makerOf(id), "Xiaomi");
  // the scan response with its name merges in; the title is the name, the kind stays
  identify(adv(ad(0x09, str("ATC_123456")), "A4:C1:38:12:34:56", 0), &id);
  CHECK(id.kind == K_SENSOR);
  CHECK_STR(titleOf(id), "ATC_123456");
  // MiBeacon LYWSDCGQ (0x01AA): 25.4 °C, 58.4 %
  id = idOf(adv(ad(0x16, {0x95, 0xFE, 0x50, 0x20, 0xAA, 0x01, 0x3E, 0x56, 0x34, 0x12, 0xAA, 0xBB, 0xCC, 0x0D, 0x10, 0x04, 0xFE, 0x00, 0x48, 0x02}), "CC:BB:AA:12:34:56", 0));
  CHECK_STR(id.what, "Thermometer (Xiaomi LYWSDCGQ)");
  CHECK_STR(makerOf(id), "Xiaomi");
  // Govee H5075: its name, company 0xEC88
  id = idOf(adv(cat({ad(0x09, str("GVH5075_1234")), ad(0xFF, {0x88, 0xEC, 0x00, 0x03, 0x70, 0xC7, 0x59, 0x00})}), "E3:60:59:00:12:34", 0));
  CHECK_STR(id.what, "Thermometer (Govee H5075)");
  CHECK_STR(id.detail, "22.5 \xC2\xB0" "C \xC2\xB7 48 % \xC2\xB7 89 %");
  CHECK_STR(makerOf(id), "Govee");
  CHECK_STR(titleOf(id), "GVH5075_1234");
  // the encrypted PVVX/ATC frame: a sensor, not readable
  id = idOf(adv(ad(0x16, {0x1A, 0x18, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11})));
  CHECK_STR(id.what, "Sensor (PVVX)");
  CHECK_STR(id.detail, "encrypted: not readable");
}

static void testAppearanceServicesCompany() {
  printf("Appearance, services, TX power, the company table\n");
  // a heart-rate strap: Appearance 0x0341 (heart rate belt), services 180D and 180F, TX +4 dBm, Polar's data
  Ident id = idOf(adv(cat({FLAGS, ad(0x03, {0x0D, 0x18, 0x0F, 0x18}), ad(0x19, {0x41, 0x03}), ad(0x0A, {0x04}),
                           ad(0xFF, {0x6B, 0x00, 0x01, 0x02})}), "D0:11:22:33:44:55"));
  CHECK(id.cat == CAT_HEALTH && id.nSvc == 2 && id.svc[0] == 0x180D && id.svc[1] == 0x180F);
  CHECK((id.flags & F_TX) && id.tx == 4 && (id.flags & F_APPEARANCE) && id.appearance == 0x0341);
  CHECK_STR(appearanceName(id.appearance), "Heart rate sensor");
  CHECK_STR(serviceName(0x180D), "Heart rate");
  CHECK_STR(serviceName(0x180F), "Battery");
  CHECK_STR(makerOf(id), "Polar");
  CHECK_STR(titleOf(id), "Polar device");
  // services from the service list alone give a category
  CHECK(idOf(adv(ad(0x03, {0x12, 0x18}))).cat == CAT_INPUT);
  CHECK(idOf(adv(ad(0x03, {0x0F, 0xFE}))).cat == CAT_LIGHT);
  CHECK_STR(makerOf(idOf(adv(ad(0x03, {0x0F, 0xFE})))), "Signify (Philips Hue)");
  // each UUID once, at most MAX_SVC
  id = idOf(adv(ad(0x03, {0x01, 0x18, 0x01, 0x18, 0x02, 0x18, 0x03, 0x18, 0x04, 0x18, 0x05, 0x18, 0x06, 0x18, 0x07, 0x18})));
  CHECK(id.nSvc == MAX_SVC && id.svc[0] == 0x1801 && id.svc[1] == 0x1802);
  // Appearance names and categories
  CHECK_STR(appearanceName(0x0040), "Phone");
  CHECK(appearanceCat(0x0040) == CAT_PHONE);
  CHECK_STR(appearanceName(0x0080), "Computer");
  CHECK_STR(appearanceName(0x00C2), "Smartwatch");
  CHECK(appearanceCat(0x00C2) == CAT_WATCH);
  CHECK_STR(appearanceName(0x03C2), "Mouse");
  CHECK(appearanceCat(0x03C2) == CAT_MOUSE);
  CHECK(appearanceCat(0x0200) == CAT_TAG);
  CHECK(appearanceCat(0x0941) == CAT_AUDIO);
  CHECK_STR(appearanceName(0x0941), "Earbud");
  CHECK(appearanceName(0xFFC0) == nullptr && appearanceCat(0xFFC0) == CAT_UNKNOWN);
  // the company table: the vendors asked for, by their SIG ids
  struct { uint16_t id; const char* n; } want[] = {
      {0x004C, "Apple"}, {0x0006, "Microsoft"}, {0x0075, "Samsung"}, {0x00E0, "Google"}, {0x038F, "Xiaomi"}, {0x027D, "Huawei"},
      {0x012D, "Sony"}, {0x009E, "Bose"}, {0x0057, "Harman (JBL)"}, {0x0087, "Garmin"}, {0x067C, "Tile"}, {0x0171, "Amazon"},
      {0x01DA, "Logitech"}, {0x0059, "Nordic Semiconductor"}, {0x02E5, "Espressif"}, {0x0211, "Telink"}, {0xEC88, "Govee"},
      {0x0969, "SwitchBot"}, {0x0781, "Qingping"}, {0x006B, "Polar"}, {0x03FF, "Withings"}, {0x072F, "OnePlus"}, {0x079A, "Oppo"},
      {0x08A4, "Realme"}, {0x0CCB, "Nothing"}, {0x060F, "Signify (Philips Hue)"}, {0x01DD, "Philips"}};
  for (auto& w : want) CHECK(companyName(w.id) && strcmp(companyName(w.id), w.n) == 0);
  CHECK(companyName(0x1234) == nullptr && companyName(0x0000) == nullptr && companyName(0xFFFF) == nullptr);
  // an unknown company: no maker, its raw id
  id = idOf(adv(ad(0xFF, {0x34, 0x12, 0x01})));
  int32_t raw = 0;
  CHECK(maker(id, &raw) == nullptr && raw == 0x1234);
  CHECK_STR(titleOf(id), "");
  // member UUIDs name their company
  CHECK_STR(serviceVendor(0xFE95), "Xiaomi");
  CHECK_STR(serviceVendor(0xFDCD), "Qingping");
  CHECK(serviceVendor(0x180F) == nullptr && serviceName(0x1234) == nullptr);
  // an unnamed device with a static address and nothing else
  id = idOf(adv(FLAGS, "F7:12:34:56:78:9A"));
  CHECK(id.kind == K_NONE && id.cat == CAT_UNKNOWN && id.addr == ADDR_STATIC && !id.name[0]);
  CHECK_STR(titleOf(id), "");
}

static void testRobust() {
  printf("malformed and random packets\n");
  // structures running past the end, zero lengths, empty data: no crash, nothing invented
  Ident id = idOf(adv({0x1E, 0xFF, 0x4C, 0x00, 0x12}));
  CHECK(id.kind == K_NONE);
  id = idOf(adv({0x00, 0x09, 'x'}));
  CHECK(!id.name[0]);
  id = idOf(adv({}));
  CHECK(id.kind == K_NONE);
  // Apple messages whose lengths run past the data
  id = idOf(adv(ad(0xFF, {0x4C, 0x00, 0x07, 0x40, 0x01, 0x0E})));
  CHECK_STR(id.what, "Apple device");
  // Eddystone URL with a scheme byte out of range and junk
  id = idOf(adv(ad(0x16, {0xAA, 0xFE, 0x10, 0x00, 0x09, 0x01, 0x80, 0xFF, 'a'})));
  CHECK(id.kind == K_EDDYSTONE);
  CHECK_STR(id.detail, ".org/??a");
  // random bytes (a fixed LCG): the sanitizers watch
  uint32_t x = 12345;
  for (int k = 0; k < 20000; k++) {
    bleadv::Advert a;
    memset(&a, 0, sizeof a);
    x = x * 1103515245u + 12345u;
    a.len = (uint8_t)(x % (bleadv::ADV_MAX + 1));
    for (uint8_t i = 0; i < a.len; i++) {
      x = x * 1103515245u + 12345u;
      a.data[i] = (uint8_t)(x >> 16);
    }
    // a few known prefixes now and then
    if (k % 5 == 1 && a.len > 6) { a.data[0] = (uint8_t)(a.len - 1); a.data[1] = 0xFF; a.data[2] = 0x4C; a.data[3] = 0x00; }
    if (k % 5 == 2 && a.len > 6) { a.data[0] = (uint8_t)(a.len - 1); a.data[1] = 0x16; a.data[2] = 0xAA; a.data[3] = 0xFE; }
    a.addrType = (uint8_t)(x & 1);
    a.mac[0] = (uint8_t)(x >> 24);
    Ident r;
    reset(&r);
    identify(a, &r);
    identify(a, &r);
    char t[48];
    title(r, t, sizeof t);
    CHECK(strlen(r.name) <= IDENT_NAME_MAX && strlen(r.what) < sizeof r.what && strlen(r.detail) < sizeof r.detail && r.nSvc <= MAX_SVC);
  }
}

int main() {
  testAddress();
  testNames();
  testBeacons();
  testApple();
  testMicrosoftGoogleSamsungTile();
  testSensors();
  testAppearanceServicesCompany();
  testRobust();
  printf("\nBLE identification: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
