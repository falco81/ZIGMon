// Native unit tests of what ZIGMon already has (ble_known, PROTOCOL.md 11.11): the Zigbee IEEE address
// (EUI-64) and the BLE MAC-48 both ways, the ESP32 base-MAC scheme (Bluetooth = Wi-Fi + 2; + 1 / + 3 likely),
// the list's entries and its cap, the lookup a list row is annotated from, the packets noted, the row's sentence.
// Run with esp32/tests/run.sh. Every address and name here is made up.
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/ble_known.h"

using namespace gw;
using namespace gw::known;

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

static std::string hex(const uint8_t* p, size_t n) {
  std::string s;
  char b[4];
  for (size_t i = 0; i < n; i++) { snprintf(b, sizeof b, "%02X", p[i]); s += b; }
  return s;
}

static void mac(const char* s, uint8_t out[6]) {
  bool ok = parseId(s, out);
  if (!ok) printf("  (test) bad mac %s\n", s);
}

// A table on the heap, as core_known.cpp has it (bigAlloc there).
struct T {
  std::vector<Entry> e;
  std::vector<Cand> c;
  std::vector<Seen> s;
  Table t;
  explicit T(size_t cap) : e(cap), c(cap * MAX_CANDS_PER_ENTRY), s(cap) {
    t.e = e.data(); t.c = c.data(); t.s = s.data(); t.cap = cap;
  }
};

static void testEui() {
  uint8_t m[6], e[8];
  // IEEE 0xC02CEDFFFE2126A8 <-> MAC C0:2C:ED:21:26:A8
  const uint8_t eui[8] = {0xC0, 0x2C, 0xED, 0xFF, 0xFE, 0x21, 0x26, 0xA8};
  CHECK(euiToMac(eui, m));
  CHECK_STR(hex(m, 6), "C02CED2126A8");
  macToEui(m, e);
  CHECK_STR(hex(e, 8), "C02CEDFFFE2126A8");
  CHECK(memcmp(e, eui, 8) == 0);
  // an EUI-64 not made from a MAC-48 (no FF:FE in the middle) has none
  const uint8_t other[8] = {0x00, 0x12, 0x4B, 0x00, 0x24, 0xC1, 0x5E, 0x07};
  CHECK(!euiToMac(other, m));
  const uint8_t ffff[8] = {0xC0, 0x2C, 0xED, 0xFF, 0xFF, 0x21, 0x26, 0xA8};   // EUI-48 in an EUI-64 (FF:FF): not this rule
  CHECK(!euiToMac(ffff, m));
  // parseId: every spelling ZIGMon or a person might use
  bool wasEui = false;
  CHECK(parseId("0xC02CEDFFFE2126A8", m, &wasEui) && wasEui);
  CHECK_STR(hex(m, 6), "C02CED2126A8");
  CHECK(parseId("c0:2c:ed:ff:fe:21:26:a8", m, &wasEui) && wasEui);
  CHECK_STR(hex(m, 6), "C02CED2126A8");
  CHECK(parseId("C02CED2126A8", m, &wasEui) && !wasEui);
  CHECK(parseId("c0-2c-ed-21-26-a8", m));
  CHECK_STR(hex(m, 6), "C02CED2126A8");
  CHECK(!parseId("0x00124B0024C15E07", m, &wasEui) && wasEui);   // an EUI-64 without FF:FE
  CHECK(!parseId("C02CED2126", m));                               // 10 digits
  CHECK(!parseId("C02CED2126A8AA", m));                           // 14
  CHECK(!parseId("C02CED2126AZ", m));
  CHECK(!parseId("C02CEDFFFE2126A8FF", m));                       // too long
  CHECK(!parseId("", m) && !parseId(nullptr, m));
  char h[13];
  hex12(m, h);
  CHECK(strlen(h) == 12);
}

static void testOffsets() {
  uint8_t a[6], b[6];
  mac("3C:61:05:A1:B2:FE", a);
  addLast(a, 2, b);
  CHECK_STR(hex(b, 6), "3C6105A1B200");   // ESP-IDF: the last byte wraps
  addCarry(a, 2, b);
  CHECK_STR(hex(b, 6), "3C6105A1B300");   // as a number: it carries
  addLast(a, 1, b);
  CHECK_STR(hex(b, 6), "3C6105A1B2FF");
  mac("FF:FF:FF:FF:FF:FF", a);
  addCarry(a, 1, b);
  CHECK_STR(hex(b, 6), "000000000000");   // 48 bits
  CHECK(u64(a) == 0xFFFFFFFFFFFFull);
  fromU64(0x0102030405AAull, b);
  CHECK_STR(hex(b, 6), "0102030405AA");
}

static void testListAndLookup() {
  T x(8);
  Table& t = x.t;
  clear(t);
  // a Zigbee twin (as ZIGMon sends it, and as an EUI-64), a Shelly Wi-Fi device, a sensor added on another gateway,
  // a gateway, and some that are refused
  CHECK(add(t, "C02CED2126A8", "Temp-Obyvak", "zigbee", "SBHT-203C", "exact", nullptr) == nullptr);
  CHECK(add(t, "0xC02CEDFFFE3301B4", "Button-Hall", "zigbee", "SBBT-102C", nullptr, nullptr) == nullptr);
  CHECK(add(t, "3C:61:05:A1:B2:10", "Kitchen plug", "shelly", "S3PL-00112EU", "exact", nullptr) == nullptr);
  CHECK(add(t, "A4:C1:38:77:10:4E", "Bedroom", "ble", "LYWSD03MMC", "exact", "Hall gateway") == nullptr);
  CHECK(add(t, "f412fa0a1b20", "Attic gateway", "gateway", "", "", nullptr) == nullptr);
  CHECK(add(t, "0x00124B0024C15E07", "Old Zigbee", "zigbee", "", "", nullptr) != nullptr);   // no MAC-48 in it
  CHECK(add(t, "C02CED2126A8", "Thing", "wifi", "", "", nullptr) != nullptr);               // unknown via
  CHECK(add(t, "C02CED2126A8", "", "zigbee", "", "", nullptr) != nullptr);                  // no name
  CHECK(add(t, "nonsense", "Thing", "ble", "", "", nullptr) != nullptr);
  CHECK(t.n == 5 && t.skipped == 4 && t.dropped == 0);
  finish(t);
  uint8_t m[6], mt = 9;
  // the Zigbee twin: the same MAC-48
  mac("C0:2C:ED:21:26:A8", m);
  CHECK(lookup(t, m, &mt) == 0 && mt == M_EXACT);
  mac("C0:2C:ED:33:01:B4", m);
  CHECK(lookup(t, m, &mt) == 1 && mt == M_EXACT);
  // the Shelly: Wi-Fi + 2 is its Bluetooth (exact, as ZIGMon said), + 1 and + 3 likely, + 0 and + 4 nothing
  mac("3C:61:05:A1:B2:12", m);
  CHECK(lookup(t, m, &mt) == 2 && mt == M_EXACT);
  mac("3C:61:05:A1:B2:11", m);
  CHECK(lookup(t, m, &mt) == 2 && mt == M_LIKELY);
  mac("3C:61:05:A1:B2:13", m);
  CHECK(lookup(t, m, &mt) == 2 && mt == M_LIKELY);
  mac("3C:61:05:A1:B2:10", m);
  CHECK(lookup(t, m, &mt) == -1);
  mac("3C:61:05:A1:B2:14", m);
  CHECK(lookup(t, m, &mt) == -1);
  // the sensor on another gateway, the gateway (its Bluetooth = its id + 2)
  mac("A4:C1:38:77:10:4E", m);
  CHECK(lookup(t, m, &mt) == 3 && mt == M_EXACT);
  mac("F4:12:FA:0A:1B:22", m);
  CHECK(lookup(t, m, &mt) == 4 && mt == M_EXACT);
  // a stranger
  mac("D9:4C:77:20:5E:13", m);
  CHECK(lookup(t, m, &mt) == -1);
  // the row's sentence
  char s[96];
  uint8_t z[6];
  mac("C0:2C:ED:21:26:A8", z);
  { int i = lookup(t, z, &mt); label(t.e[i], mt, s, sizeof s); }
  CHECK_STR(s, "Already in ZIGMon as Temp-Obyvak (Zigbee)");
  mac("3C:61:05:A1:B2:13", z);
  { int i = lookup(t, z, &mt); label(t.e[i], mt, s, sizeof s); }
  CHECK_STR(s, "Probably in ZIGMon as Kitchen plug (Shelly Wi-Fi)");
  label(t.e[3], M_EXACT, s, sizeof s);
  CHECK_STR(s, "Already added on Hall gateway as Bedroom");
  label(t.e[4], M_EXACT, s, sizeof s);
  CHECK_STR(s, "This is the gateway Attic gateway");
  CHECK_STR(viaName(t.e[2].via), "shelly");
  CHECK_STR(t.e[2].model, "S3PL-00112EU");
  CHECK_STR(t.e[3].gw, "Hall gateway");
  // "likely" from ZIGMon stays likely at + 2
  T y(2);
  clear(y.t);
  add(y.t, "3C:61:05:00:00:40", "Guess", "shelly", "", "likely", nullptr);
  finish(y.t);
  mac("3C:61:05:00:00:42", m);
  CHECK(lookup(y.t, m, &mt) == 0 && mt == M_LIKELY);
}

static void testCarryAndOverlap() {
  // a Wi-Fi MAC at the end of its last byte: ESP-IDF's wrapped + 2 and the carried one both match
  T x(4);
  clear(x.t);
  add(x.t, "3C:61:05:A1:B2:FE", "Edge", "shelly", "", "", nullptr);
  // an exact Zigbee entry on the address the Shelly's + 3 would give: exact wins
  add(x.t, "3C:61:05:A1:B2:01", "Zig", "zigbee", "", "", nullptr);
  finish(x.t);
  uint8_t m[6], mt = 9;
  mac("3C:61:05:A1:B2:00", m);
  CHECK(lookup(x.t, m, &mt) == 0 && mt == M_EXACT);
  mac("3C:61:05:A1:B3:00", m);
  CHECK(lookup(x.t, m, &mt) == 0 && mt == M_EXACT);
  mac("3C:61:05:A1:B2:01", m);
  CHECK(lookup(x.t, m, &mt) == 1 && mt == M_EXACT);
  CHECK(x.t.nc <= x.t.cap * MAX_CANDS_PER_ENTRY);
}

static void testCap() {
  T x(3);
  clear(x.t);
  char m[16], n[16];
  for (int i = 0; i < 5; i++) {
    snprintf(m, sizeof m, "C02CED0000%02X", i);
    snprintf(n, sizeof n, "Dev %d", i);
    const char* why = add(x.t, m, n, "zigbee", "", "", nullptr);
    CHECK((i < 3) == (why == nullptr));
  }
  CHECK(x.t.n == 3 && x.t.dropped == 2 && x.t.skipped == 0);
  finish(x.t);
  uint8_t a[6], mt;
  mac("C0:2C:ED:00:00:02", a);
  CHECK(lookup(x.t, a, &mt) == 2);
  mac("C0:2C:ED:00:00:03", a);
  CHECK(lookup(x.t, a, &mt) == -1);   // over the cap: not kept
  // a fresh list replaces everything (clear + add + finish), the seen slots too
  CHECK(heard(x.t, (mac("C0:2C:ED:00:00:01", a), a), -70, 1795900000, 1000) == 1);
  clear(x.t);
  add(x.t, "C02CED0000AA", "Only", "zigbee", "", "", nullptr);
  finish(x.t);
  CHECK(x.t.n == 1 && x.s[0].n == 0 && x.s[1].n == 0);
  mac("C0:2C:ED:00:00:01", a);
  CHECK(lookup(x.t, a, &mt) == -1);
  // a list of none
  T e(0);
  clear(e.t);
  CHECK(add(e.t, "C02CED0000AA", "Only", "zigbee", "", "", nullptr) != nullptr && e.t.dropped == 1);
  finish(e.t);
  CHECK(lookup(e.t, a, &mt) == -1);
}

static void testTexts() {
  char o[8];
  cleanText("Obývák", o, sizeof o);           // 7 bytes: "Obýv" + "á" would be 8
  CHECK_STR(o, "Obýv\xc3\xa1");
  cleanText("Obývák", o, 6);
  CHECK_STR(o, "Obýv");                       // never half a character
  cleanText("a\tb\nc", o, sizeof o);
  CHECK_STR(o, "a b c");
  cleanText("x\xff\xfey", o, sizeof o);       // stray bytes left out
  CHECK_STR(o, "xy");
  cleanText(nullptr, o, sizeof o);
  CHECK_STR(o, "");
  T x(2);
  clear(x.t);
  std::string longName(60, 'N');
  add(x.t, "C02CED2126A8", longName.c_str(), "zigbee", "A-very-long-model-name-of-40-characters!", "", "");
  CHECK(strlen(x.t.e[0].name) == KNOWN_NAME_MAX && strlen(x.t.e[0].model) == KNOWN_MODEL_MAX);
  CHECK(viaOf("gateway") == V_GATEWAY && viaOf("Zigbee") == -1 && viaOf(nullptr) == -1);
  CHECK_STR(matchName(M_LIKELY), "likely");
  CHECK_STR(viaLabel(V_SHELLY), "Shelly Wi-Fi");
}

static void testHeard() {
  T x(4);
  clear(x.t);
  add(x.t, "C02CED2126A8", "Temp-Obyvak", "zigbee", "", "", nullptr);
  add(x.t, "3C:61:05:A1:B2:10", "Kitchen plug", "shelly", "", "", nullptr);
  finish(x.t);
  uint8_t m[6];
  mac("C0:2C:ED:21:26:A8", m);
  CHECK(heard(x.t, m, -80, 1795900000, 5000) == 0);
  CHECK(heard(x.t, m, -62, 1795900010, 15000) == 0);
  CHECK(heard(x.t, m, -75, 1795900020, 25000) == 0);
  const Seen& s = x.s[0];
  CHECK(s.n == 3 && s.rssi == -75 && s.best == -62 && s.at == 1795900020 && s.ms == 25000 && s.match == M_EXACT);
  CHECK_STR(hex(s.heard, 6), "C02CED2126A8");
  mac("3C:61:05:A1:B2:13", m);
  CHECK(heard(x.t, m, -90, 0, 30000) == 1);
  CHECK(x.s[1].match == M_LIKELY && x.s[1].at == 0 && x.s[1].n == 1);
  mac("D9:4C:77:20:5E:13", m);
  CHECK(heard(x.t, m, -50, 1, 1) == -1);   // a stranger: nothing noted
  // no seen slots: the lookup still answers
  Table t2 = x.t;
  t2.s = nullptr;
  mac("C0:2C:ED:21:26:A8", m);
  CHECK(heard(t2, m, -50, 1, 1) == 0);
}

// (PROTOCOL.md 23.8) the Wi-Fi side (a Shelly's or a gateway's station MAC; + 1 its soft AP), the counts by kind,
// what was heard within the last minute
static void testWifiAndCounts() {
  printf("the Wi-Fi side, the counts by kind, heard within a window\n");
  T x(8);
  clear(x.t);
  add(x.t, "C02CED2126A8", "Temp-Obyvak", "zigbee", "", "", nullptr);
  add(x.t, "3C:61:05:A1:B2:10", "Kitchen plug", "shelly", "", "", nullptr);
  add(x.t, "A4:C1:38:77:10:4E", "Bedroom", "ble", "", "", "Hall gateway");
  add(x.t, "f412fa0a1b20", "Attic gateway", "gateway", "", "", nullptr);
  add(x.t, "3C:61:05:A1:C0:00", "Garage relay", "shelly", "", "likely", nullptr);
  finish(x.t);
  uint8_t m[6], mt = 9;
  mac("3C:61:05:A1:B2:10", m);
  CHECK(lookupWifi(x.t, m, &mt) == 1 && mt == M_EXACT);
  mac("3C:61:05:A1:B2:11", m);   // the Shelly's soft AP
  CHECK(lookupWifi(x.t, m, &mt) == 1 && mt == M_LIKELY);
  mac("3C:61:05:A1:B2:12", m);   // its Bluetooth: not a Wi-Fi address
  CHECK(lookupWifi(x.t, m, &mt) == -1);
  mac("F4:12:FA:0A:1B:20", m);
  CHECK(lookupWifi(x.t, m, &mt) == 3 && mt == M_EXACT);
  mac("3C:61:05:A1:C0:00", m);   // as ZIGMon said: likely
  CHECK(lookupWifi(x.t, m, &mt) == 4 && mt == M_LIKELY);
  mac("C0:2C:ED:21:26:A8", m);   // Zigbee and Bluetooth entries: never on Wi-Fi
  CHECK(lookupWifi(x.t, m, &mt) == -1);
  mac("A4:C1:38:77:10:4E", m);
  CHECK(lookupWifi(x.t, m, &mt) == -1);
  uint32_t by[V_COUNT] = {9, 9, 9, 9};
  countVia(x.t, by);
  CHECK(by[V_ZIGBEE] == 1 && by[V_SHELLY] == 2 && by[V_BLE] == 1 && by[V_GATEWAY] == 1);
  CHECK(heardWithin(x.t, 100000, 60000) == 0);
  mac("C0:2C:ED:21:26:A8", m);
  heard(x.t, m, -70, 0, 90000);
  mac("3C:61:05:A1:B2:12", m);
  heard(x.t, m, -70, 0, 20000);
  CHECK(heardWithin(x.t, 100000, 60000) == 1);    // the Shelly 80 s ago: not now
  CHECK(heardWithin(x.t, 100000, 120000) == 2);
  CHECK(heardWithin(x.t, 5000, 60000) == 0);      // millis() wrapped: the Zigbee twin is "in the future" - not counted
  Table t2 = x.t;
  t2.s = nullptr;
  CHECK(heardWithin(t2, 100000, 60000) == 0);
}

int main() {
  testEui();
  testWifiAndCounts();
  testOffsets();
  testListAndLookup();
  testCarryAndOverlap();
  testCap();
  testTexts();
  testHeard();
  printf("\nWhat ZIGMon already has (ble_known): %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
