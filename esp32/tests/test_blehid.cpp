// Native unit tests of the BLE HID remote (module `blehid`, PROTOCOL.md 19): the report map checked by a small HID
// descriptor parser (items, collections, report ids and lengths, usage pages and ranges), the key set and its
// usages, the reports packed for a key down and up (keyboard and consumer), text on a US layout, the hosts
// (3 at most, forget, rename, the preferred one, NimBLE's bonds, the NVS blob), and the BLE role scheduling
// (advertising, the scan's share while a link is up, the connection parameters, who is let in, the AD bytes).
// Run with esp32/tests/run.sh. Every address here is made up.
#include <stdio.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

#include "../ZigmonGateway/core_bleduty.h"
#include "../ZigmonGateway/hid_bonds.h"
#include "../ZigmonGateway/hid_report.h"
#include "../ZigmonGateway/hid_sched.h"

using namespace gw;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                              \
  do {                                                                           \
    if (cond) g_pass++;                                                          \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)
#define CHECK_STR(a, b)                                                                                     \
  do {                                                                                                      \
    std::string _a = (a), _b = (b);                                                                         \
    if (_a == _b) g_pass++;                                                                                 \
    else { g_fail++; printf("  FAIL %s:%d: %s\n    got  %s\n    want %s\n", __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); } \
  } while (0)

// ---- a small HID report descriptor parser (HID 1.11, 6.2.2): short items only ----------------------------------
struct Field {
  uint8_t main;        // 8 input, 9 output, 11 feature
  uint8_t reportId;
  uint16_t page;
  uint32_t size, count;
  int32_t logMin, logMax;
  uint32_t usageMin, usageMax;
  bool constant, variable;
};
struct Parsed {
  bool ok = true;
  std::string error;
  std::vector<Field> fields;
  std::vector<std::pair<uint16_t, uint32_t>> collections;   // (page, usage) of each application collection
  int depthMax = 0;
  // bits per (main, report id)
  std::map<std::pair<uint8_t, uint8_t>, uint32_t> bits;
};

static Parsed parse(const uint8_t* d, size_t n) {
  Parsed p;
  uint16_t page = 0;
  uint32_t size = 0, count = 0, uMin = 0, uMax = 0, usage = 0;
  int32_t lMin = 0, lMax = 0;
  uint8_t rid = 0;
  int depth = 0;
  bool haveUsage = false;
  size_t i = 0;
  while (i < n) {
    uint8_t pre = d[i++];
    if (pre == 0xFE) { p.ok = false; p.error = "long item"; return p; }
    uint8_t sz = pre & 3;
    size_t len = sz == 3 ? 4 : sz;
    if (i + len > n) { p.ok = false; p.error = "item runs past the end"; return p; }
    uint32_t u = 0;
    for (size_t k = 0; k < len; k++) u |= (uint32_t)d[i + k] << (8 * k);
    int32_t s = len == 1 ? (int8_t)u : len == 2 ? (int16_t)u : (int32_t)u;
    i += len;
    uint8_t type = (pre >> 2) & 3, tag = pre >> 4;
    if (type == 0) {   // main
      if (tag == 8 || tag == 9 || tag == 11) {
        Field f{tag, rid, page, size, count, lMin, lMax, uMin, uMax, (u & 1) != 0, (u & 2) != 0};
        if (!f.constant && f.variable && uMax < uMin) { p.ok = false; p.error = "usage range"; return p; }
        p.fields.push_back(f);
        p.bits[{tag, rid}] += size * count;
      } else if (tag == 10) {
        if (depth == 0 && u == 1) p.collections.push_back({page, usage});
        depth++;
        if (depth > p.depthMax) p.depthMax = depth;
      } else if (tag == 12) {
        if (--depth < 0) { p.ok = false; p.error = "End Collection without a Collection"; return p; }
      } else { p.ok = false; p.error = "unknown main item"; return p; }
      uMin = uMax = 0;
      haveUsage = false;
    } else if (type == 1) {   // global
      switch (tag) {
        case 0: page = (uint16_t)u; break;
        case 1: lMin = s; break;
        case 2: lMax = len == 2 && u > 0x7FFF ? (int32_t)u : s; break;   // 0x26 FF 03 is 1023
        case 7: size = u; break;
        case 8: rid = (uint8_t)u; if (!rid) { p.ok = false; p.error = "report id 0"; return p; } break;
        case 9: count = u; break;
        default: break;
      }
    } else if (type == 2) {   // local
      if (tag == 0) { usage = u; haveUsage = true; }
      else if (tag == 1) uMin = u;
      else if (tag == 2) uMax = u;
    } else { p.ok = false; p.error = "reserved item type"; return p; }
  }
  (void)haveUsage;
  if (depth != 0) { p.ok = false; p.error = "collections not closed"; }
  return p;
}

static void testDescriptor() {
  printf("report map\n");
  Parsed p = parse(hid::REPORT_MAP, hid::REPORT_MAP_LEN);
  CHECK(p.ok);
  if (!p.ok) printf("    %s\n", p.error.c_str());
  CHECK(hid::REPORT_MAP_LEN == 90);
  CHECK(p.collections.size() == 2);
  CHECK(p.collections.size() == 2 && p.collections[0].first == 0x01 && p.collections[0].second == 0x06);   // keyboard
  CHECK(p.collections.size() == 2 && p.collections[1].first == 0x0C && p.collections[1].second == 0x01);   // consumer
  CHECK(p.depthMax == 1);
  // report 1: 8 input bytes (the boot keyboard's), 1 output byte (the LEDs); report 2: 2 input bytes
  CHECK((p.bits[{8, hid::REPORT_KEYBOARD}]) == 64);
  CHECK((p.bits[{9, hid::REPORT_KEYBOARD}]) == 8);
  CHECK((p.bits[{8, hid::REPORT_CONSUMER}]) == 16);
  CHECK(p.bits.size() == 3);   // nothing else: no feature report, no report without an id
  CHECK((hid::KEYBOARD_LEN * 8 == p.bits[{8, hid::REPORT_KEYBOARD}]));
  CHECK((hid::CONSUMER_LEN * 8 == p.bits[{8, hid::REPORT_CONSUMER}]));
  // the fields: modifiers E0-E7 as bits, a constant byte, the 6 key slots 0-101 as an array; the LEDs 1-5
  bool mods = false, keys = false, leds = false, cons = false, reserved = false;
  for (const Field& f : p.fields) {
    if (f.main == 8 && f.reportId == 1 && f.page == 7 && f.variable && f.usageMin == 0xE0 && f.usageMax == 0xE7 && f.size == 1 && f.count == 8) mods = true;
    if (f.main == 8 && f.reportId == 1 && f.constant && f.size == 8 && f.count == 1) reserved = true;
    if (f.main == 8 && f.reportId == 1 && f.page == 7 && !f.variable && !f.constant && f.count == 6 && f.size == 8 && f.logMax == 101 && f.usageMax == 101) keys = true;
    if (f.main == 9 && f.reportId == 1 && f.page == 8 && f.usageMin == 1 && f.usageMax == 5 && f.count == 5) leds = true;
    if (f.main == 8 && f.reportId == 2 && f.page == 0x0C && !f.variable && f.size == 16 && f.count == 1 && f.logMax == 1023 && f.usageMax == 1023) cons = true;
  }
  CHECK(mods);
  CHECK(reserved);
  CHECK(keys);
  CHECK(leds);
  CHECK(cons);
  // every key's usage fits the field it is sent in
  for (size_t i = 0; i < hid::keyCount(); i++) {
    const hid::Key& k = hid::keyAt(i);
    if (k.page == hid::P_KEYBOARD) CHECK(k.usage >= 0x04 && k.usage <= 101);
    else CHECK(k.page == hid::P_CONSUMER && k.usage >= 1 && k.usage <= 1023);
  }
  // the parser itself refuses broken maps
  const uint8_t open[] = {0x05, 0x01, 0x09, 0x06, 0xA1, 0x01};
  CHECK(!parse(open, sizeof open).ok);
  const uint8_t cut[] = {0x05, 0x01, 0x26, 0xFF};
  CHECK(!parse(cut, sizeof cut).ok);
  const uint8_t close[] = {0xC0};
  CHECK(!parse(close, sizeof close).ok);
}

static void testKeys() {
  printf("keys\n");
  struct { const char* name; uint8_t page; uint16_t usage; } want[] = {
      {"up", hid::P_KEYBOARD, 0x52}, {"down", hid::P_KEYBOARD, 0x51}, {"left", hid::P_KEYBOARD, 0x50}, {"right", hid::P_KEYBOARD, 0x4F},
      {"ok", hid::P_KEYBOARD, 0x28}, {"esc", hid::P_KEYBOARD, 0x29}, {"back", hid::P_CONSUMER, 0x224}, {"home", hid::P_CONSUMER, 0x223},
      {"menu", hid::P_CONSUMER, 0x40}, {"power", hid::P_CONSUMER, 0x30}, {"volup", hid::P_CONSUMER, 0xE9}, {"voldown", hid::P_CONSUMER, 0xEA},
      {"mute", hid::P_CONSUMER, 0xE2}, {"playpause", hid::P_CONSUMER, 0xCD}, {"next", hid::P_CONSUMER, 0xB5}, {"prev", hid::P_CONSUMER, 0xB6},
      {"chup", hid::P_CONSUMER, 0x9C}, {"chdown", hid::P_CONSUMER, 0x9D}, {"1", hid::P_KEYBOARD, 0x1E}, {"9", hid::P_KEYBOARD, 0x26},
      {"0", hid::P_KEYBOARD, 0x27}, {"backspace", hid::P_KEYBOARD, 0x2A}, {"f12", hid::P_KEYBOARD, 0x45},
  };
  for (auto& w : want) {
    const hid::Key* k = hid::findKey(w.name);
    CHECK(k != nullptr);
    if (!k) { printf("    %s missing\n", w.name); continue; }
    CHECK(k->page == w.page);
    CHECK(k->usage == w.usage);
  }
  // aliases and case
  CHECK(hid::findKey("ENTER") == hid::findKey("ok"));
  CHECK(hid::findKey("Select") == hid::findKey("ok"));
  CHECK(hid::findKey("return") == hid::findKey("back"));
  CHECK(hid::findKey("Vol_Up") == hid::findKey("volup"));
  CHECK(hid::findKey("play_pause") == hid::findKey("playpause"));
  CHECK(hid::findKey("previous") == hid::findKey("prev"));
  CHECK(hid::findKey("nope") == nullptr);
  CHECK(hid::findKey("") == nullptr);
  CHECK(hid::findKey(nullptr) == nullptr);
  // names: unique, [a-z0-9_], at most 12
  std::map<std::string, int> seen;
  for (size_t i = 0; i < hid::keyCount(); i++) {
    const hid::Key& k = hid::keyAt(i);
    CHECK(seen[k.name]++ == 0);
    bool ok = strlen(k.name) >= 1 && strlen(k.name) <= 12;
    for (const char* c = k.name; *c; c++) ok = ok && ((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_');
    CHECK(ok);
    CHECK(strcmp(hid::groupName(k.group), "other") != 0);
    CHECK(k.label && *k.label);
  }
  CHECK(hid::keyCount() >= 50);
  CHECK(hid::isMedia(*hid::findKey("volup")));
  CHECK(hid::isMedia(*hid::findKey("playpause")));
  CHECK(hid::isMedia(*hid::findKey("power")));
  CHECK(!hid::isMedia(*hid::findKey("up")));
  CHECK(!hid::isMedia(*hid::findKey("home")));
}

static std::string hex(const uint8_t* p, size_t n) {
  std::string s;
  char b[4];
  for (size_t i = 0; i < n; i++) { snprintf(b, sizeof b, "%02x", p[i]); s += b; }
  return s;
}

static void testReports() {
  printf("reports\n");
  uint8_t r[8], id = 0;
  size_t n = 0;
  CHECK(hid::reportDown(*hid::findKey("up"), &id, r, &n));
  CHECK(id == 1 && n == 8);
  CHECK_STR(hex(r, n), "0000520000000000");
  CHECK(hid::reportUp(*hid::findKey("up"), &id, r, &n));
  CHECK(id == 1 && n == 8);
  CHECK_STR(hex(r, n), "0000000000000000");
  CHECK(hid::reportDown(*hid::findKey("back"), &id, r, &n));
  CHECK(id == 2 && n == 2);
  CHECK_STR(hex(r, n), "2402");                     // 0x0224, little-endian
  CHECK(hid::reportDown(*hid::findKey("volup"), &id, r, &n));
  CHECK_STR(hex(r, n), "e900");
  CHECK(hid::reportUp(*hid::findKey("volup"), &id, r, &n));
  CHECK(id == 2);
  CHECK_STR(hex(r, n), "0000");
  // the keyboard report: modifiers, the reserved byte, 6 keys at most
  const uint8_t keys[] = {4, 5, 6, 7, 8, 9, 10};
  CHECK(hid::packKeyboard(hid::MOD_LSHIFT, keys, 7, r) == 8);
  CHECK_STR(hex(r, 8), "0200040506070809");
  CHECK(hid::packConsumer(0x3FF, r) == 2);
  CHECK_STR(hex(r, 2), "ff03");
  hid::Key bad{"x", 9, 1, 0, "x"};
  CHECK(!hid::reportDown(bad, &id, r, &n));
}

static void testText() {
  printf("text\n");
  uint8_t k = 0, m = 0;
  CHECK(hid::asciiKey('a', &k, &m) && k == 0x04 && m == 0);
  CHECK(hid::asciiKey('Z', &k, &m) && k == 0x1D && m == hid::MOD_LSHIFT);
  CHECK(hid::asciiKey('1', &k, &m) && k == 0x1E && m == 0);
  CHECK(hid::asciiKey('0', &k, &m) && k == 0x27 && m == 0);
  CHECK(hid::asciiKey(' ', &k, &m) && k == 0x2C && m == 0);
  CHECK(hid::asciiKey('!', &k, &m) && k == 0x1E && m == hid::MOD_LSHIFT);
  CHECK(hid::asciiKey('@', &k, &m) && k == 0x1F && m == hid::MOD_LSHIFT);
  CHECK(hid::asciiKey('?', &k, &m) && k == 0x38 && m == hid::MOD_LSHIFT);
  CHECK(hid::asciiKey('/', &k, &m) && k == 0x38 && m == 0);
  CHECK(hid::asciiKey('"', &k, &m) && k == 0x34 && m == hid::MOD_LSHIFT);
  CHECK(hid::asciiKey('\n', &k, &m) && k == 0x28);
  CHECK(!hid::asciiKey('\x01', &k, &m));
  CHECK(!hid::asciiKey((char)0xC3, &k, &m));   // é's first byte: not on a US keyboard
  const char* why = nullptr;
  CHECK(hid::textOk("Netflix 2024!", &why));
  CHECK(!hid::textOk("", &why));
  CHECK(!hid::textOk("caf\xc3\xa9", &why) && strstr(why, "US keyboard"));
  std::string big(200, 'x');
  CHECK(hid::textOk(big.c_str(), &why));
  big += 'x';
  CHECK(!hid::textOk(big.c_str(), &why) && strstr(why, "200"));
  // every printable ASCII character is typeable
  for (char c = 0x20; c < 0x7F; c++) CHECK(hid::asciiKey(c, &k, &m));
}

static void A(uint8_t* a, uint8_t last) {
  const uint8_t base[6] = {0x5C, 0x49, 0x7D, 0x10, 0x20, 0x00};
  memcpy(a, base, 6);
  a[5] = last;
}

static void testBonds() {
  printf("hosts\n");
  hidbond::Store s;
  uint8_t a1[6], a2[6], a3[6], a4[6], ev[6];
  A(a1, 1); A(a2, 2); A(a3, 3); A(a4, 4);
  bool did = true;
  CHECK(s.add(a1, 0, 1000, ev, &did) == 0 && !did);
  CHECK_STR(s.at(0).id, "102001");
  CHECK_STR(s.at(0).name, "Host 10:20:01");
  CHECK(s.at(0).pairedAt == 1000);
  CHECK(s.add(a1, 1, 1500, ev, &did) == 0 && !did && s.count() == 1);   // again: the same host
  CHECK(s.at(0).lastSeen == 1500 && s.at(0).addrType == 1 && s.at(0).pairedAt == 1000);
  CHECK(s.add(a2, 0, 2000, ev, &did) == 1);
  CHECK(s.add(a3, 0, 3000, ev, &did) == 2 && s.count() == 3);
  // the preferred one, and active switching
  CHECK(s.setPreferred(0));
  CHECK(s.preferred() == 0);
  CHECK(!s.setPreferred(3));
  // full: the one connected longest ago that is not the preferred makes room (a1 is preferred: a2 goes)
  CHECK(s.add(a4, 0, 4000, ev, &did) == 2 && did);
  CHECK(memcmp(ev, a2, 6) == 0);
  CHECK(s.count() == 3 && s.find(a2) < 0 && s.find(a4) == 2);
  CHECK(s.preferred() == 0);
  CHECK(s.count() <= hidbond::MAX_HOSTS);
  // rename (cleaned), forget
  CHECK(s.rename("102004", "  Living  room\tTV "));
  CHECK_STR(s.at(2).name, "Living room TV");
  CHECK(!s.rename("102004", "   "));
  CHECK(!s.rename("nope", "x"));
  CHECK(s.rename("102004", "Obývák ěščřžýáíé ěščřžýáíé ěščřžýáíé"));   // cut to fit, never inside a character
  CHECK(strlen(s.at(2).name) < hidbond::NAME_LEN);
  CHECK(((unsigned char)s.at(2).name[strlen(s.at(2).name) - 1] & 0xC0) != 0xC0);
  CHECK(s.setPreferred(2));
  CHECK(s.remove("102001"));          // the first goes: the preferred index follows its host
  CHECK(s.preferred() == 1 && strcmp(s.at(1).id, "102004") == 0);
  CHECK(s.remove("102004"));
  CHECK(s.preferred() == -1);
  CHECK(!s.remove("102004"));
  CHECK(s.count() == 1);
  // an id clash (the same last three bytes): a digit added
  uint8_t b[6] = {0x01, 0x02, 0x03, 0x10, 0x20, 0x03};
  int j = s.add(b, 0, 5000, ev, &did);
  CHECK(j == 1);
  CHECK_STR(s.at(1).id, "1020032");
  // the blob round trip, and broken blobs refused
  s.setPreferred(1);
  s.rename("1020032", "PC");
  uint8_t blob[hidbond::Store::BLOB_MAX];
  size_t n = s.save(blob, sizeof blob);
  CHECK(n == 3 + 2 * (hidbond::ID_LEN + 6 + 1 + hidbond::NAME_LEN + 8));
  hidbond::Store t;
  CHECK(t.load(blob, n));
  CHECK(t.count() == 2 && t.preferred() == 1);
  CHECK_STR(t.at(1).name, "PC");
  CHECK(memcmp(t.at(1).addr, b, 6) == 0 && t.at(1).lastSeen == 5000);
  CHECK(!t.load(blob, n - 1));
  blob[0] = 2;
  CHECK(!t.load(blob, n));
  blob[0] = 1;
  blob[3] = 'X';                       // an id that is not [a-z0-9]
  CHECK(!t.load(blob, n));
  CHECK(t.count() == 2);               // a refused blob leaves the store as it was
  CHECK(s.save(blob, 10) == 0);
  // reconcile with NimBLE's bonds: one gone, one new
  uint8_t bonded[2][6];
  memcpy(bonded[0], b, 6);
  A(bonded[1], 9);
  uint8_t types[2] = {0, 1};
  CHECK(s.reconcile(bonded, types, 2) == 1);   // a3 is not bonded any more
  CHECK(s.count() == 2 && s.find(a3) < 0 && s.find(bonded[1]) == 1);
  CHECK(s.at(1).addrType == 1 && s.at(1).pairedAt == 0);
  CHECK(s.preferred() == 0);                   // b is still the preferred one (now first)
  CHECK(s.reconcile(nullptr, nullptr, 0) == 2 && s.count() == 0);
  char t2[18];
  hidbond::Store::addrText(a1, t2);
  CHECK_STR(t2, "5C:49:7D:10:20:01");
}

static void testSched() {
  printf("scheduling\n");
  using namespace hidsched;
  In in{true, false, false, 0, 0, 0};
  CHECK(advertising(in).mode == ADV_NONE);                 // nobody paired: nothing to advertise for
  in.pairingLeftMs = 120000;
  AdvPlan p = advertising(in);
  CHECK(p.mode == ADV_PAIRING && p.flags == 0x06 && p.minUnits <= 48);
  in.jobRunning = true;
  CHECK(advertising(in).mode == ADV_NONE);                 // a job has the radio
  in.jobRunning = false;
  in.pairingLeftMs = 0;
  in.bonded = 2;
  p = advertising(in);
  CHECK(p.mode == ADV_RECONNECT_FAST && p.flags == 0x04);  // not discoverable: bonded hosts only
  in.idleMs = RECONNECT_FAST_MS + 1;
  p = advertising(in);
  CHECK(p.mode == ADV_RECONNECT_SLOW && p.minUnits >= 400 && p.minUnits <= p.maxUnits);
  in.connected = true;
  CHECK(advertising(in).mode == ADV_NONE);                 // one link at a time
  in.enabled = false;
  CHECK(advertising(in).mode == ADV_NONE);
  CHECK_STR(advWord(ADV_RECONNECT_SLOW), "reconnecting");
  CHECK_STR(advWord(ADV_PAIRING), "pairing");

  // the scan beside a link: 40 of 100 -> 30; 100 of 100 -> 60; nothing changes without a link
  bleduty::Duty coex = bleduty::choose(false, false, true, false);
  bleduty::Duty d = scanDuty(coex, true);
  CHECK(d.windowMs == 30 && d.intervalMs == 100 && d.pct == 30);
  CHECK_STR(d.why, "hid link");
  d = scanDuty(coex, false);
  CHECK(d.windowMs == 40);
  bleduty::Duty full = bleduty::choose(true, true, false, true);
  CHECK(full.windowMs == 100);
  d = scanDuty(full, true);
  CHECK(d.windowMs == 60 && d.pct == 60);
  bleduty::Duty small{100, 20, 20, "x"};
  d = scanDuty(small, true);
  CHECK(d.windowMs == 20);                                 // already small: kept

  // the connection parameters: valid for every profile, by name
  for (uint8_t i = 0; i < N_PROFILES; i++) {
    ConnParams c = connParams(i);
    CHECK(connParamsValid(c));
    CHECK(profileOf(profileName(i)) == i);
  }
  CHECK(connParams(P_BALANCED).minUnits == 24 && connParams(P_BALANCED).maxUnits == 40 && connParams(P_BALANCED).latency == 4);
  CHECK(connParams(P_FAST).maxUnits <= 24 && connParams(P_FAST).latency == 0);
  CHECK(profileOf("turbo") == -1);
  CHECK(!connParamsValid(ConnParams{40, 24, 0, 400}));      // min > max
  CHECK(!connParamsValid(ConnParams{4, 24, 0, 400}));       // below 7.5 ms
  CHECK(!connParamsValid(ConnParams{40, 80, 30, 100}));     // the timeout is too short for the latency

  // who is let in
  CHECK(accept(-1, false, false, -1, false) == REJECT_UNKNOWN);
  CHECK(accept(-1, true, false, -1, false) == ACCEPT_NEW);
  CHECK(accept(1, false, false, 0, false) == ACCEPT);
  CHECK(accept(1, false, true, 0, false) == REJECT_NOT_PREFERRED);   // a switch to host 0 goes on
  CHECK(accept(0, false, true, 0, false) == ACCEPT);
  CHECK(accept(1, false, true, -1, false) == ACCEPT);
  CHECK(accept(0, false, false, 0, true) != ACCEPT);                 // the link is not encrypted
  CHECK(accept(-1, true, false, -1, true) == REJECT_UNKNOWN);

  // the AD bytes
  uint8_t ad[31];
  uint8_t n = advData(0x06, "ZIGMon Remote", ad);
  CHECK(n == 11 + 2 + 13);
  CHECK_STR(hex(ad, 11), "0201060319c10303031218");   // the appearance 0x03C1 little-endian
  CHECK(ad[11] == 14 && ad[12] == 0x09 && memcmp(ad + 13, "ZIGMon Remote", 13) == 0);
  n = advData(0x04, "A name far too long for one advertisement", ad);
  CHECK(n == 31 && ad[12] == 0x08);                         // shortened
  n = advData(0x04, "Obývák ěščřžýáíé dálkový", ad);   // cut, never inside a character
  CHECK(n <= 31 && ((ad[n - 1] & 0xC0) != 0xC0));
  n = advData(0x04, "", ad);
  CHECK(n == 11);
}

int main() {
  testDescriptor();
  testKeys();
  testReports();
  testText();
  testBonds();
  testSched();
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
