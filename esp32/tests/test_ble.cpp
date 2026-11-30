// Native unit tests of the BLE sensor formats (blesense_parse) and the presence logic
// (blepresence_logic). Run with esp32/tests/run.sh.
//
// The advertisement vectors are built byte by byte from the formats as their projects document
// them (the layouts are summarised in blesense_parse.cpp; the BTHome values are the per-object
// examples of bthome.io's format table). The device MACs are made up. Each vector is the raw
// advertisement as NimBLE hands it over: AD structures [length][type][data]. Before trusting a
// new decoder, compare it with a capture of the real device (README: "BLE sensors").
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <initializer_list>
#include <string>

#include "../ZigmonGateway/ble_adv.h"
#include "../ZigmonGateway/blepresence_logic.h"
#include "../ZigmonGateway/blesense_parse.h"
#include "../ZigmonGateway/core_aesccm.h"
#include "../ZigmonGateway/core_bleduty.h"
#include "vectors_bthome.h"

using namespace gw;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                  \
  do {                                                                               \
    if (cond) g_pass++;                                                              \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); }     \
  } while (0)
#define NEAR(a, b) CHECK(fabs((double)(a) - (double)(b)) < 0.0051)

static bleadv::Advert adv(std::initializer_list<int> bytes, int rssi = -60, const char* mac = "A4:C1:38:12:34:56", int type = 0) {
  bleadv::Advert a;
  memset(&a, 0, sizeof a);
  for (int b : bytes) a.data[a.len++] = (uint8_t)b;
  a.rssi = (int8_t)rssi;
  a.addrType = (uint8_t)type;
  bleadv::parseMac(mac, a.mac);
  return a;
}

using namespace blesense;
enum { T = 0, H, B, V, M, C, L };
static bool has(const Reading& r, int q) { return (r.have & qbit(q)) != 0; }

static void testAdv() {
  printf("BLE advertisement structures\n");
  // flags, then a name, then a structure that runs past the end (ignored)
  bleadv::Advert a = adv({0x02, 0x01, 0x06, 0x05, 0x09, 'G', 'V', 'H', '5', 0x09, 0xFF, 0x01});
  char nm[16];
  CHECK(bleadv::name(a, nm, sizeof nm) && strcmp(nm, "GVH5") == 0);
  uint16_t co;
  const uint8_t* p;
  size_t n;
  CHECK(!bleadv::manufacturer(a, &co, &p, &n));
  // a zero length ends the data
  a = adv({0x02, 0x01, 0x06, 0x00, 0x03, 0xFF, 0x4C, 0x00});
  CHECK(!bleadv::manufacturer(a, &co, &p, &n));
  uint8_t m[6];
  CHECK(bleadv::parseMac("a4-c1-38-00-11-22", m) && m[0] == 0xA4 && m[5] == 0x22);
  CHECK(bleadv::parseMac("A4C138001122", m) && m[3] == 0x00);
  CHECK(!bleadv::parseMac("A4:C1:38:00:11", m) && !bleadv::parseMac("A4:C1:38:00:11:2G", m) && !bleadv::parseMac("A4C1;38:00:11:22", m));
  char s[18];
  bleadv::macStr(m, s);
  CHECK(strcmp(s, "A4:C1:38:00:11:22") == 0);
  uint8_t pub[6] = {0x12, 0, 0, 0, 0, 1}, stat[6] = {0xC3, 0, 0, 0, 0, 1}, rpa[6] = {0x5A, 0, 0, 0, 0, 1};
  CHECK(bleadv::isStable(0, pub) && bleadv::isStable(1, stat) && !bleadv::isStable(1, rpa));
}

static void testAtcPvvx() {
  printf("ATC1441 and PVVX formats (service data 0x181A)\n");
  Reading r;
  // ATC1441: MAC A4:C1:38:12:34:56, 22.5 °C (0x00E1), 45 %, 89 %, 2967 mV (0x0B97), counter 0x2A
  bleadv::Advert a = adv({0x02, 0x01, 0x06, 0x10, 0x16, 0x1A, 0x18, 0xA4, 0xC1, 0x38, 0x12, 0x34, 0x56, 0x00, 0xE1, 0x2D,
                          0x59, 0x0B, 0x97, 0x2A});
  CHECK(parse(a, &r) && r.format == F_ATC && !r.encrypted);
  NEAR(r.v[T], 22.5); NEAR(r.v[H], 45); NEAR(r.v[B], 89); NEAR(r.v[V], 2.967);
  CHECK(has(r, T) && has(r, H) && has(r, B) && has(r, V) && !has(r, M));
  // below zero: 0xFF9C = -100 -> -10.0 °C
  a = adv({0x10, 0x16, 0x1A, 0x18, 0xA4, 0xC1, 0x38, 0x12, 0x34, 0x56, 0xFF, 0x9C, 0x50, 0x10, 0x0A, 0x28, 0x01});
  CHECK(parse(a, &r));
  NEAR(r.v[T], -10.0); NEAR(r.v[H], 80); NEAR(r.v[B], 16); NEAR(r.v[V], 2.6);
  // PVVX custom: MAC lowest byte first, 22.50 °C (0x08CA), 42.78 % (0x10B6), 2967 mV, 89 %, counter, flags
  a = adv({0x12, 0x16, 0x1A, 0x18, 0x56, 0x34, 0x12, 0x38, 0xC1, 0xA4, 0xCA, 0x08, 0xB6, 0x10, 0x97, 0x0B, 0x59, 0x2A, 0x04});
  CHECK(parse(a, &r) && r.format == F_PVVX && strcmp(r.model, "LYWSD03MMC") == 0);
  NEAR(r.v[T], 22.50); NEAR(r.v[H], 42.78); NEAR(r.v[V], 2.967); NEAR(r.v[B], 89);
  // PVVX: -3.25 °C (0xFEBB)
  a = adv({0x12, 0x16, 0x1A, 0x18, 0x56, 0x34, 0x12, 0x38, 0xC1, 0xA4, 0xBB, 0xFE, 0x10, 0x27, 0xB8, 0x0B, 0x64, 0x01, 0x00});
  CHECK(parse(a, &r));
  NEAR(r.v[T], -3.25); NEAR(r.v[H], 100.00); NEAR(r.v[V], 3.0); NEAR(r.v[B], 100);
  // the encrypted PVVX/ATC frame (11 bytes): recognised, not readable
  a = adv({0x0E, 0x16, 0x1A, 0x18, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11});
  CHECK(parse(a, &r) && r.encrypted && r.have == 0);
  // another length is not ours
  a = adv({0x07, 0x16, 0x1A, 0x18, 1, 2, 3, 4});
  CHECK(!parse(a, &r));
}

static void testMiBeacon() {
  printf("Xiaomi MiBeacon (service data 0xFE95), unencrypted\n");
  Reading r;
  // LYWSDCGQ (product 0x01AA), frame control 0x2050 (v2, MAC, object), object 0x100D:
  // 25.4 °C (0x00FE), 58.4 % (0x0248)
  bleadv::Advert a = adv({0x15, 0x16, 0x95, 0xFE, 0x50, 0x20, 0xAA, 0x01, 0x3E, 0x56, 0x34, 0x12, 0xAA, 0xBB, 0xCC, 0x0D,
                          0x10, 0x04, 0xFE, 0x00, 0x48, 0x02});
  CHECK(parse(a, &r) && r.format == F_MIBEACON && strcmp(r.model, "LYWSDCGQ") == 0);
  NEAR(r.v[T], 25.4); NEAR(r.v[H], 58.4); CHECK(!has(r, B));
  // 0x1004 temperature alone, below zero: 0xFF9C -> -10.0
  a = adv({0x13, 0x16, 0x95, 0xFE, 0x50, 0x20, 0xAA, 0x01, 0x3F, 0x56, 0x34, 0x12, 0xAA, 0xBB, 0xCC, 0x04, 0x10, 0x02, 0x9C, 0xFF});
  CHECK(parse(a, &r) && has(r, T) && !has(r, H));
  NEAR(r.v[T], -10.0);
  // 0x1006 humidity 0x01C2 -> 45.0 %; 0x100A battery 0x5D -> 93 %
  a = adv({0x13, 0x16, 0x95, 0xFE, 0x50, 0x20, 0xAA, 0x01, 0x40, 0x56, 0x34, 0x12, 0xAA, 0xBB, 0xCC, 0x06, 0x10, 0x02, 0xC2, 0x01});
  CHECK(parse(a, &r)); NEAR(r.v[H], 45.0);
  a = adv({0x12, 0x16, 0x95, 0xFE, 0x50, 0x20, 0xAA, 0x01, 0x41, 0x56, 0x34, 0x12, 0xAA, 0xBB, 0xCC, 0x0A, 0x10, 0x01, 0x5D});
  CHECK(parse(a, &r) && r.have == Q_BATT); NEAR(r.v[B], 93);
  // Mi Flora (HHCCJCY01, product 0x0098), frame control 0x2071 (v2, MAC, capability, object),
  // capability 0x0D, one object per packet: 0x1004 24.4 °C, 0x1008 43 %, 0x1009 1000 µS/cm, 0x1007 100 lx
  a = adv({0x14, 0x16, 0x95, 0xFE, 0x71, 0x20, 0x98, 0x00, 0x12, 0x11, 0x22, 0x33, 0x6D, 0x8D, 0xC4, 0x0D, 0x04, 0x10, 0x02, 0xF4, 0x00});
  CHECK(parse(a, &r) && strcmp(r.model, "HHCCJCY01") == 0); NEAR(r.v[T], 24.4);
  a = adv({0x13, 0x16, 0x95, 0xFE, 0x71, 0x20, 0x98, 0x00, 0x13, 0x11, 0x22, 0x33, 0x6D, 0x8D, 0xC4, 0x0D, 0x08, 0x10, 0x01, 0x2B});
  CHECK(parse(a, &r) && r.have == Q_MOIST); NEAR(r.v[M], 43);
  a = adv({0x14, 0x16, 0x95, 0xFE, 0x71, 0x20, 0x98, 0x00, 0x14, 0x11, 0x22, 0x33, 0x6D, 0x8D, 0xC4, 0x0D, 0x09, 0x10, 0x02, 0xE8, 0x03});
  CHECK(parse(a, &r) && r.have == Q_COND); NEAR(r.v[C], 1000);
  a = adv({0x15, 0x16, 0x95, 0xFE, 0x71, 0x20, 0x98, 0x00, 0x15, 0x11, 0x22, 0x33, 0x6D, 0x8D, 0xC4, 0x0D, 0x07, 0x10, 0x03, 0x64, 0x00, 0x00});
  CHECK(parse(a, &r) && r.have == Q_LUX); NEAR(r.v[L], 100);
  CHECK(defaultQuantities(F_MIBEACON, "HHCCJCY01") == (Q_TEMP | Q_MOIST | Q_COND | Q_LUX));
  // the LYWSD03MMC's stock firmware: MiBeacon v5, encrypted (frame control 0x5858) - not readable
  a = adv({0x15, 0x16, 0x95, 0xFE, 0x58, 0x58, 0x5B, 0x05, 0x50, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13});
  CHECK(parse(a, &r) && r.encrypted && r.have == 0 && strcmp(r.model, "LYWSD03MMC") == 0);
  // an object that runs past the data stops the parse, without reading past it
  a = adv({0x13, 0x16, 0x95, 0xFE, 0x50, 0x20, 0xAA, 0x01, 0x42, 0x56, 0x34, 0x12, 0xAA, 0xBB, 0xCC, 0x0D, 0x10, 0x04, 0xFE, 0x00});
  CHECK(parse(a, &r) && r.have == 0);
}

static void testSwitchBot() {
  printf("SwitchBot meters\n");
  Reading r;
  // Meter ('T'), service data 0x0D00: battery 100 %, 21.2 °C (tenths 2, 0x95 = above zero, 21), 59 %
  bleadv::Advert a = adv({0x02, 0x01, 0x06, 0x09, 0x16, 0x00, 0x0D, 0x54, 0x00, 0x64, 0x02, 0x95, 0x3B}, -70, "C3:11:22:33:44:55", 1);
  CHECK(parse(a, &r) && r.format == F_SWITCHBOT && strcmp(r.model, "Meter") == 0);
  NEAR(r.v[B], 100); NEAR(r.v[T], 21.2); NEAR(r.v[H], 59);
  // below zero (sign bit clear): -5.3 °C; Meter Plus ('i'), the display in °F (humidity bit 7) changes nothing
  a = adv({0x09, 0x16, 0x00, 0x0D, 0x69, 0x00, 0x52, 0x03, 0x05, 0xAA}, -70, "C3:11:22:33:44:55", 1);
  CHECK(parse(a, &r) && strcmp(r.model, "Meter Plus") == 0);
  NEAR(r.v[T], -5.3); NEAR(r.v[H], 42); NEAR(r.v[B], 82);
  // Outdoor Meter ('w'), new frames: 3 bytes in 0xFD3D, the reading in company 0x0969's data at 8-10
  a = adv({0x06, 0x16, 0x3D, 0xFD, 0x77, 0x00, 0xE4, 0x0E, 0xFF, 0x69, 0x09, 0xC3, 0x11, 0x22, 0x33, 0x44, 0x55, 0x2C, 0x00,
           0x04, 0x98, 0x37}, -75, "C3:11:22:33:44:55", 1);
  CHECK(parse(a, &r) && strcmp(r.model, "Outdoor Meter") == 0);
  NEAR(r.v[B], 100); NEAR(r.v[T], 24.4); NEAR(r.v[H], 55);
  // a SwitchBot Bot ('H') is not a sensor
  a = adv({0x06, 0x16, 0x3D, 0xFD, 0x48, 0x00, 0x64});
  CHECK(!parse(a, &r));
}

static void testGovee() {
  printf("Govee, by model\n");
  Reading r;
  // H5075: company 0xEC88, 00, packed 0x0370C7 = 225479 -> 22.5 °C 47.9 %, battery 0x59 = 89 %
  bleadv::Advert a = adv({0x0D, 0x09, 'G', 'V', 'H', '5', '0', '7', '5', '_', '1', '2', '3', '4', 0x09, 0xFF, 0x88, 0xEC, 0x00,
                          0x03, 0x70, 0xC7, 0x59, 0x00});
  CHECK(parse(a, &r) && r.format == F_GOVEE && strcmp(r.model, "H5075") == 0);
  NEAR(r.v[T], 22.5); NEAR(r.v[H], 47.9); NEAR(r.v[B], 89);
  // below zero: the sign bit, 0x801388 -> 5000 -> -0.5 °C, 0.0 %
  a = adv({0x09, 0xFF, 0x88, 0xEC, 0x00, 0x80, 0x13, 0x88, 0x40, 0x00});
  CHECK(parse(a, &r)); NEAR(r.v[T], -0.5); NEAR(r.v[H], 0.0);
  // H5074: 00, int16 LE 0x06F6 = 17.82 °C, 0x1C6B = 72.75 %, battery 100 %
  a = adv({0x0A, 0xFF, 0x88, 0xEC, 0x00, 0xF6, 0x06, 0x6B, 0x1C, 0x64, 0x02});
  CHECK(parse(a, &r) && strcmp(r.model, "H5074") == 0);
  NEAR(r.v[T], 17.82); NEAR(r.v[H], 72.75); NEAR(r.v[B], 100);
  // H5179: 00 01 01, 0x0A0A = 25.70 °C, 0x0B8E = 29.58 %, 100 %
  a = adv({0x0B, 0xFF, 0x88, 0xEC, 0x00, 0x01, 0x01, 0x0A, 0x0A, 0x8E, 0x0B, 0x64});
  CHECK(parse(a, &r) && strcmp(r.model, "H5179") == 0);
  NEAR(r.v[T], 25.70); NEAR(r.v[H], 29.58);
  // H5102: company 0x0001, 01 01, packed 0x03165B = 202331 -> 20.2 °C 33.1 %, 80 % - only with its
  // GV name, or when the device is configured as Govee (0x0001 is another maker's id too)
  bleadv::Advert bare = adv({0x09, 0xFF, 0x01, 0x00, 0x01, 0x01, 0x03, 0x16, 0x5B, 0x50});
  CHECK(!parse(bare, &r));
  CHECK(parse(bare, &r, true) && strcmp(r.model, "H5102") == 0);
  NEAR(r.v[T], 20.2); NEAR(r.v[H], 33.1); NEAR(r.v[B], 80);
  a = adv({0x0D, 0x09, 'G', 'V', 'H', '5', '1', '7', '7', '_', 'A', 'B', 'C', 'D', 0x09, 0xFF, 0x01, 0x00, 0x01, 0x01, 0x03, 0x16,
           0x5B, 0x50});
  CHECK(parse(a, &r) && strcmp(r.model, "H5177") == 0);
}

static void testBtHome() {
  printf("BTHome v2 (service data 0xFCD2), unencrypted\n");
  Reading r;
  // after the format page's example (bthome.io): 02 01 06 | 0A 16 D2 FC 40 02 C4 09 03 BF 13 -> 25.00 °C, 50.55 %
  bleadv::Advert a = adv({0x02, 0x01, 0x06, 0x0A, 0x16, 0xD2, 0xFC, 0x40, 0x02, 0xC4, 0x09, 0x03, 0xBF, 0x13});
  CHECK(parse(a, &r) && r.format == F_BTHOME && !r.encrypted);
  NEAR(r.v[T], 25.00); NEAR(r.v[H], 50.55);
  // the format table's per-object examples: packet id 00 09 (skipped), 01 61 battery 97 %, 02 CA 09 25.06 °C,
  // 05 13 8A 14 13460.67 lx, 0C 02 0C 3.074 V
  a = adv({0x12, 0x16, 0xD2, 0xFC, 0x40, 0x00, 0x09, 0x01, 0x61, 0x02, 0xCA, 0x09, 0x05, 0x13, 0x8A, 0x14, 0x0C, 0x02, 0x0C});
  CHECK(parse(a, &r));
  NEAR(r.v[B], 97); NEAR(r.v[T], 25.06); NEAR(r.v[L], 13460.67); NEAR(r.v[V], 3.074);
  // a sensor with moisture (0x14, 0.01 %) and conductivity (0x56) after a text (0x53, its own length)
  a = adv({0x0E, 0x16, 0xD2, 0xFC, 0x40, 0x14, 0x02, 0x0C, 0x53, 0x02, 'h', 'i', 0x56, 0xE8, 0x03});
  CHECK(parse(a, &r)); NEAR(r.v[M], 30.74); NEAR(r.v[C], 1000);
  // 0x45 temperature 0.1 (0xFF38 = -20.0 °C), 0x2E humidity 1 % (0x37)
  a = adv({0x09, 0x16, 0xD2, 0xFC, 0x40, 0x45, 0x38, 0xFF, 0x2E, 0x37});
  CHECK(parse(a, &r)); NEAR(r.v[T], -20.0); NEAR(r.v[H], 55);
  // an unknown object id ends the parse; what came before counts
  a = adv({0x0A, 0x16, 0xD2, 0xFC, 0x40, 0x01, 0x50, 0x31, 0x02, 0xC4, 0x09});
  CHECK(parse(a, &r) && r.have == Q_BATT); NEAR(r.v[B], 80);
  // encrypted (device info bit 0): recognised, not readable; BTHome v1 (0x20) is not this format
  a = adv({0x0C, 0x16, 0xD2, 0xFC, 0x41, 1, 2, 3, 4, 5, 6, 7, 8});
  CHECK(parse(a, &r) && r.encrypted && r.have == 0);
  a = adv({0x06, 0x16, 0xD2, 0xFC, 0x20, 0x01, 0x50});
  CHECK(!parse(a, &r));
  // a truncated value stops without reading past the data
  a = adv({0x07, 0x16, 0xD2, 0xFC, 0x40, 0x01, 0x50, 0x02});
  CHECK(parse(a, &r) && r.have == Q_BATT);
}

static void testOther() {
  printf("not a sensor; formats and the summary\n");
  Reading r;
  CHECK(!parse(adv({0x02, 0x01, 0x06, 0x03, 0x03, 0x0F, 0x18}), &r));
  CHECK(parseFormat("pvvx") == F_PVVX && parseFormat("auto") == F_NONE && parseFormat("") == F_NONE && parseFormat("x") == -1);
  CHECK(strcmp(formatName(F_BTHOME), "bthome") == 0);
  bleadv::Advert a = adv({0x10, 0x16, 0x1A, 0x18, 0xA4, 0xC1, 0x38, 0x12, 0x34, 0x56, 0x00, 0xE1, 0x2D, 0x59, 0x0B, 0x97, 0x2A});
  parse(a, &r);
  char s[96];
  summary(r, s, sizeof s);
  CHECK(std::string(s) == "22.5 \xC2\xB0" "C \xC2\xB7 45 % \xC2\xB7 89 % \xC2\xB7 2.97 V");
  char tiny[8];
  summary(r, tiny, sizeof tiny);
  CHECK(strlen(tiny) < sizeof tiny);
  // random bytes never crash a parser
  uint32_t x = 12345;
  for (int k = 0; k < 20000; k++) {
    bleadv::Advert z;
    memset(&z, 0, sizeof z);
    z.len = (uint8_t)(x % (bleadv::ADV_MAX + 1));
    for (int i = 0; i < z.len; i++) { x = x * 1103515245u + 12345u; z.data[i] = (uint8_t)(x >> 16); }
    // make the start look like one of ours now and then
    if (z.len > 4 && k % 3 == 0) { z.data[0] = (uint8_t)(z.len - 1); z.data[1] = 0x16; z.data[2] = (k & 1) ? 0xD2 : 0x95; z.data[3] = (k & 1) ? 0xFC : 0xFE; }
    parse(z, &r, true);
    blepresence::Ibeacon ib;
    blepresence::parseIbeacon(z, &ib);
    x += (uint32_t)k;
  }
  CHECK(true);
}

static void testPresence() {
  using namespace blepresence;
  printf("BLE presence: iBeacon, matching, threshold, hysteresis, away timer\n");
  // iBeacon, documented layout (Apple): 4C 00 02 15, UUID E2C56DB5-DFFB-48D2-B060-D0F5A71096E0 (the
  // AirLocate sample's), major 1, minor 2, measured power -59 (0xC5)
  bleadv::Advert a = adv({0x02, 0x01, 0x06, 0x1A, 0xFF, 0x4C, 0x00, 0x02, 0x15, 0xE2, 0xC5, 0x6D, 0xB5, 0xDF, 0xFB, 0x48, 0xD2, 0xB0, 0x60,
                          0xD0, 0xF5, 0xA7, 0x10, 0x96, 0xE0, 0x00, 0x01, 0x00, 0x02, 0xC5}, -70, "5A:11:22:33:44:55", 1);
  Ibeacon ib;
  CHECK(parseIbeacon(a, &ib) && ib.major == 1 && ib.minor == 2 && ib.txPower == -59);
  char u[37];
  uuidStr(ib.uuid, u);
  CHECK(std::string(u) == "e2c56db5-dffb-48d2-b060-d0f5a71096e0");
  TagId t;
  memset(&t, 0, sizeof t);
  t.kind = K_IBEACON;
  CHECK(parseUuid("E2C56DB5-DFFB-48D2-B060-D0F5A71096E0", t.uuid));
  t.major = 1; t.minor = 2;
  CHECK(matches(t, a, &ib));
  t.minor = 3; CHECK(!matches(t, a, &ib));
  t.minor = ANY; CHECK(matches(t, a, &ib));
  t.major = ANY; CHECK(matches(t, a, &ib));
  CHECK(!matches(t, a, nullptr));
  t.uuid[15] ^= 1; CHECK(!matches(t, a, &ib));
  uint8_t tmp[16];
  CHECK(parseUuid("e2c56db5dffb48d2b060d0f5a71096e0", tmp) && !parseUuid("e2c56db5-dffb-48d2-b060-d0f5a71096e", tmp) &&
        !parseUuid("e2c56db5xdffb-48d2-b060-d0f5a71096e0", tmp) && !parseUuid("g2c56db5-dffb-48d2-b060-d0f5a71096e0", tmp));
  // a short manufacturer frame of Apple's (not 02 15) is no iBeacon
  CHECK(!parseIbeacon(adv({0x06, 0xFF, 0x4C, 0x00, 0x10, 0x05, 0x01}), &ib));
  // by MAC
  TagId mt;
  memset(&mt, 0, sizeof mt);
  mt.kind = K_MAC;
  bleadv::parseMac("C3:11:22:33:44:55", mt.mac);
  CHECK(matches(mt, adv({0x02, 0x01, 0x06}, -60, "C3:11:22:33:44:55", 1), nullptr));
  CHECK(!matches(mt, adv({0x02, 0x01, 0x06}, -60, "C3:11:22:33:44:56", 1), nullptr));

  // ---- the tracker: threshold -85, away after 120 s
  const int thr = -85;
  const uint32_t away = 120000;
  Tracker k;
  memset(&k, 0, sizeof k);
  CHECK(!onPacket(k, -95, thr, away, 1000, 1700000000) && !k.here);        // too weak
  CHECK(smoothed(k) == -95 && k.lastRssi == -95 && k.seenUnix == 1700000000);
  // stronger packets pull the average up a quarter of the way each: -95 -> -90 -> -86.25 -> -83.4
  CHECK(!onPacket(k, -75, thr, away, 2000, 0)); CHECK(smoothed(k) == -90);
  CHECK(!onPacket(k, -75, thr, away, 3000, 0)); CHECK(smoothed(k) == -86);
  CHECK(onPacket(k, -75, thr, away, 4000, 0) && k.here);                    // -83: here
  CHECK(!onPacket(k, -75, thr, away, 5000, 0));                             // no change: no event
  // hysteresis: a dip to -87 (smoothed) keeps it in range (>= -89) and refreshes the timer
  memset(&k, 0, sizeof k);
  CHECK(onPacket(k, -80, thr, away, 0, 0) && k.here);
  for (int i = 1; i <= 6; i++) onPacket(k, -88, thr, away, (uint32_t)i * 1000, 0);
  CHECK(smoothed(k) <= -87 && smoothed(k) >= -89 && k.here && k.lastInMs == 6000);
  // much weaker packets: seen, but no longer in range; the away timer runs from the last in-range one
  for (int i = 7; i <= 20; i++) onPacket(k, -99, thr, away, (uint32_t)i * 1000, 0);
  CHECK(k.here && k.lastInMs < 9000 && k.lastSeenMs == 20000);
  CHECK(!onTick(k, away, k.lastInMs + away));                               // exactly at the limit: still here
  CHECK(onTick(k, away, k.lastInMs + away + 1) && !k.here);                 // then away, once
  CHECK(!onTick(k, away, k.lastInMs + away + 5000));
  // back after being away: the average starts afresh from the first packet
  CHECK(onPacket(k, -70, thr, away, 400000, 0) && k.here && smoothed(k) == -70);
  // millis() wrapping around
  memset(&k, 0, sizeof k);
  CHECK(onPacket(k, -60, thr, away, 0xFFFFF000u, 0));
  CHECK(!onTick(k, away, 0x00010000u));                                     // 69 s later, across the wrap
  CHECK(onTick(k, away, 0x00020000u));                                      // 135 s later
  // an RSSI of 0 / 127 is "none" and is ignored
  memset(&k, 0, sizeof k);
  CHECK(!onPacket(k, 0, thr, away, 1, 0) && !k.have);
  CHECK(!onPacket(k, 127, thr, away, 1, 0) && !k.have);
}

// ---- (1.3.0) AES-CCM, BTHome complete and encrypted, MiBeacon encrypted, Shelly names, the scan duty -----

static void hexTo(const char* h, uint8_t* out, size_t n) {
  for (size_t i = 0; i < n; i++) {
    unsigned v;
    sscanf(h + 2 * i, "%2x", &v);
    out[i] = (uint8_t)v;
  }
}

static void testAes() {
  printf("AES-128 (FIPS-197 C.1) and AES-CCM (RFC 3610 packet vector #1)\n");
  uint8_t key[16], in[16], out[16], want[16];
  hexTo("000102030405060708090a0b0c0d0e0f", key, 16);
  hexTo("00112233445566778899aabbccddeeff", in, 16);
  hexTo("69c4e0d86a7b0430d8cdb78070b4c55a", want, 16);
  aes::Key128 k;
  aes::expand(key, &k);
  aes::encryptBlock(k, in, out);
  CHECK(memcmp(out, want, 16) == 0);
  uint8_t ck[16], nonce[13], aad[8], pt[23], ct[23], tag[8], back[23], wct[31];
  for (int i = 0; i < 16; i++) ck[i] = (uint8_t)(0xC0 + i);
  hexTo("00000003020100a0a1a2a3a4a5", nonce, 13);
  for (int i = 0; i < 8; i++) aad[i] = (uint8_t)i;
  for (int i = 0; i < 23; i++) pt[i] = (uint8_t)(8 + i);
  hexTo("588c979a61c663d2f066d0c2c0f989806d5f6b61dac38417e8d12cfdf926e0", wct, 31);
  CHECK(aes::ccmEncrypt(ck, nonce, 13, aad, 8, pt, 23, ct, tag, 8));
  CHECK(memcmp(ct, wct, 23) == 0 && memcmp(tag, wct + 23, 8) == 0);
  CHECK(aes::ccmDecrypt(ck, nonce, 13, aad, 8, ct, 23, tag, 8, back) && memcmp(back, pt, 23) == 0);
  ct[3] ^= 1;   // one bit off: refused, and nothing of it is handed out
  CHECK(!aes::ccmDecrypt(ck, nonce, 13, aad, 8, ct, 23, tag, 8, back));
  bool zero = true;
  for (uint8_t b : back) zero = zero && b == 0;
  CHECK(zero);
  CHECK(!aes::ccmDecrypt(ck, nonce, 6, aad, 8, ct, 23, tag, 8, back));   // a nonce of 6: not CCM
  uint8_t pk[16];
  CHECK(aes::parseKey("231d39c1d7cc1ab1aee224cd096db932", pk) && pk[0] == 0x23 && pk[15] == 0x32);
  CHECK(aes::parseKey("23:1d:39:c1:d7:cc:1a:b1:ae:e2:24:cd:09:6d:b9:32", pk));
  CHECK(!aes::parseKey("231d39c1d7cc1ab1aee224cd096db9", pk) && !aes::parseKey("231d39c1d7cc1ab1aee224cd096db932ff", pk) &&
        !aes::parseKey("zz1d39c1d7cc1ab1aee224cd096db932", pk) && !aes::parseKey(nullptr, pk));
}

// The service data 0xFCD2 of a vector, as an advertisement.
static bleadv::Advert btAdv(const unsigned char* d, unsigned n, const char* mac = "54:48:E6:8F:80:A5", const char* name = nullptr) {
  bleadv::Advert a;
  memset(&a, 0, sizeof a);
  bleadv::parseMac(mac, a.mac);
  a.rssi = -60;
  a.data[a.len++] = (uint8_t)(n + 3);
  a.data[a.len++] = 0x16;
  a.data[a.len++] = 0xD2;
  a.data[a.len++] = 0xFC;
  for (unsigned i = 0; i < n; i++) a.data[a.len++] = d[i];
  if (name) {
    size_t l = strlen(name);
    a.data[a.len++] = (uint8_t)(l + 1);
    a.data[a.len++] = 0x09;
    for (size_t i = 0; i < l; i++) a.data[a.len++] = (uint8_t)name[i];
  }
  return a;
}

static int qIndex(const char* key) {
  for (int i = 0; i < N_QUANTITIES; i++)
    if (strcmp(quantityKey(i), key) == 0) return i;
  return -1;
}
static int bIndex(const char* key) {
  if (strcmp(key, "battery") == 0) return B_BATTERY_LOW;
  if (strcmp(key, "battery_charging") == 0) return B_CHARGING;
  if (strcmp(key, "moisture") == 0) return B_WET;
  for (int i = 0; i < N_BINARY; i++)
    if (strcmp(binaryKey(i), key) == 0) return i;
  return -1;
}

static void testBtHomeAll() {
  printf("BTHome v2: every object of the BTHome project's own parser tests (%u frames)\n",
         (unsigned)(sizeof kBtVectors / sizeof kBtVectors[0]));
  int checked = 0;
  for (const BtVector& v : kBtVectors) {
    Reading r;
    bleadv::Advert a = btAdv(v.data, v.len);
    bool ok = parse(a, &r) && r.format == F_BTHOME && !r.encrypted;
    if (!ok) { printf("  FAIL %s: not parsed\n", v.name); g_fail++; continue; }
    for (unsigned k = 0; k < v.nv; k++) {
      // the same key for two objects in their table: mass in kg and lb, distance in mm and m, volume in L and mL
      std::string key = v.vals[k].key;
      const uint8_t id = v.data[1] == 0x00 && v.len > 3 ? v.data[3] : v.data[1];
      if (key == "mass" && id == 0x07) key = "mass_lb";
      if (key == "distance" && id == 0x41) key = "distance_m";
      if (key == "volume" && id == 0x48) key = "volume_ml";
      if (key == "speed" && id == 0x62) key = "speed";
      int q = qIndex(key.c_str());
      bool good = q >= 0 && (r.have & qbit(q)) && fabs((double)r.v[q] - v.vals[k].v) <= fabs(v.vals[k].v) * 1e-5 + 0.0006;
      if (!good) { printf("  FAIL %s: %s = %g (want %g)\n", v.name, key.c_str(), q >= 0 ? (double)r.v[q] : -1.0, v.vals[k].v); g_fail++; }
      else { g_pass++; checked++; }
    }
    for (unsigned k = 0; k < v.nb; k++) {
      int b = bIndex(v.bins[k].key);
      bool good = b >= 0 && (r.binHave & (1u << b)) && (((r.binVal >> b) & 1) != 0) == v.bins[k].on;
      if (!good) { printf("  FAIL %s: binary %s\n", v.name, v.bins[k].key); g_fail++; }
      else { g_pass++; checked++; }
    }
    unsigned bi = 0;
    for (unsigned k = 0; k < v.ne; k++) {
      const BtEv& e = v.evs[k];
      bool good = false;
      if (strcmp(e.kind, "dimmer") == 0) good = r.hasDimmer && strcmp(dimmerName(r.dimmer), e.type) == 0 && r.dimmerSteps == e.steps;
      else if (strcmp(e.kind, "command") == 0) good = r.hasCommand && strcmp(commandName(r.command), e.type) == 0;
      else {
        while (bi < r.nButtons && !pressName(r.button[bi])) bi++;   // a 0 holds its button's place
        good = bi < r.nButtons && strcmp(pressName(r.button[bi]), e.type) == 0;
        bi++;
      }
      if (!good) { printf("  FAIL %s: event %s %s\n", v.name, e.kind, e.type); g_fail++; }
      else { g_pass++; checked++; }
    }
  }
  CHECK(checked > 70);
  // the place of each button in a frame of several (the Wall Switch 4: 3A 00, 3A 01, 3A 03 = 2 press, 3 triple)
  static const unsigned char three[] = {0x40, 0x3a, 0x00, 0x3a, 0x01, 0x3a, 0x03};
  Reading r;
  CHECK(parse(btAdv(three, sizeof three), &r) && r.nButtons == 3 && r.button[0] == 0 && r.button[1] == P_PRESS && r.button[2] == P_TRIPLE);
  // every object id of the format has a size: a frame of each id followed by a battery object reads the battery
  int known = 0;
  for (int id = 0; id <= 0xFF; id++) {
    unsigned char f[16] = {0x40, (unsigned char)id};
    unsigned n = 2;
    for (int k = 0; k < 8; k++) f[n++] = 0x01;   // enough bytes for any fixed size, a length byte of 1
    Reading x;
    if (!parse(btAdv(f, n), &x)) continue;
    if (x.have || x.binHave || x.nButtons || x.hasDimmer || x.hasCommand || x.hasPacketId || x.deviceType || x.fwVersion || x.text[0]) known++;
  }
  CHECK(known >= 0x68 - 10 + 3 - 2);   // 0x00-0x2F (less the unassigned), 0x3A-0x67, 0xF0-0xF2
  // packet id, device type, firmware version, text
  static const unsigned char info[] = {0x40, 0x00, 0x21, 0xF0, 0x08, 0x00, 0xF2, 0x01, 0x02, 0x03, 0x53, 0x03, 'h', 'i', '!'};
  CHECK(parse(btAdv(info, sizeof info), &r) && r.hasPacketId && r.packetId == 0x21 && r.deviceType == 8 && r.fwVersion == 0x030201 &&
        strcmp(r.text, "hi!") == 0);
  // the MAC in the payload (info bit 1), as a device on a random address sends it
  static const unsigned char withMac[] = {0x42, 0xb2, 0x18, 0x8d, 0x38, 0xc1, 0xa4, 0x04, 0x13, 0x8a, 0x01};
  CHECK(parse(btAdv(withMac, sizeof withMac), &r) && (r.have & qbit(Q_I_PRESSURE)));
  NEAR(r.v[Q_I_PRESSURE], 1008.83);
}

static void testBtHomeEncrypted() {
  printf("BTHome v2 encrypted (AES-CCM, the BTHome example: key 231d39c1..., counter 0x00112233)\n");
  uint8_t key[16], wrong[16];
  aes::parseKey("231d39c1d7cc1ab1aee224cd096db932", key);
  aes::parseKey("814aac74c4f17b6c1581e1ab87816b99", wrong);
  static const unsigned char enc[] = {0x41, 0xa4, 0x72, 0x66, 0xc9, 0x5f, 0x73, 0x00, 0x11, 0x22, 0x33, 0x78, 0x23, 0x72, 0x14};
  Reading r;
  bleadv::Advert a = btAdv(enc, sizeof enc, "54:48:E6:8F:80:A5", "SBHT-003C");
  CHECK(parse(a, &r) && r.encrypted && !r.decrypted && r.have == 0 && r.counter == 0x33221100);
  CHECK(parse(a, &r, false, key) && !r.encrypted && r.decrypted && !r.keyFailed);
  NEAR(r.v[T], 25.06); NEAR(r.v[H], 50.55);
  CHECK(strcmp(r.model, "Shelly BLU H&T") == 0);
  CHECK(parse(a, &r, false, wrong) && r.encrypted && r.keyFailed && r.have == 0);
  // another address: another nonce, the tag does not fit
  bleadv::Advert b = btAdv(enc, sizeof enc, "54:48:E6:8F:80:A6");
  CHECK(parse(b, &r, false, key) && r.keyFailed);
  char s[96];
  summary(r, s, sizeof s);
  CHECK(strstr(s, "key") != nullptr);
  // the counter: a replayed frame is refused, a restarted device accepted
  CHECK(newCounter(false, 0, 5) && newCounter(true, 5, 6) && !newCounter(true, 6, 6) && !newCounter(true, 900, 500) &&
        newCounter(true, 900, 3));
  // the packet id: the same frame repeated is dropped, a new one taken, after 4 s any
  CHECK(newPacket(false, 0, 0, 7, 100) && !newPacket(true, 7, 100, 7, 600) && newPacket(true, 7, 100, 8, 600) &&
        !newPacket(true, 7, 100, 6, 600) && newPacket(true, 7, 100, 7, 4200) && newPacket(true, 250, 100, 3, 600));
}

static void testMiEncrypted() {
  printf("Xiaomi MiBeacon v4/v5 encrypted (the xiaomi-ble project's published frames and bindkeys)\n");
  struct V { const char* hex; const char* key; const char* mac; };
  static const V vs[] = {
      {"58585b0550f4830238c1a495ef58763c26000097e2abb5", "e9ea895fac7cca6d30532432a516f3a8", "A4:C1:38:02:83:F4"},
      {"48590312a41b776e7c96add7000000f2bf545b", "b2cf9a553d53571b5657defd582d676e", "2C:11:65:25:70:04"},
      {"58588b09a3ae2181ecaae40e2c553c040000d28a500c", "017e52d2684779298709b117c0a75a7b", "E4:AA:EC:81:21:AE"},
  };
  Reading r;
  for (int k = 0; k < 3; k++) {
    uint8_t sd[40], key[16];
    size_t n = strlen(vs[k].hex) / 2;
    hexTo(vs[k].hex, sd, n);
    aes::parseKey(vs[k].key, key);
    bleadv::Advert a;
    memset(&a, 0, sizeof a);
    bleadv::parseMac(vs[k].mac, a.mac);
    a.data[a.len++] = (uint8_t)(n + 3);
    a.data[a.len++] = 0x16;
    a.data[a.len++] = 0x95;
    a.data[a.len++] = 0xFE;
    memcpy(a.data + a.len, sd, n);
    a.len = (uint8_t)(a.len + n);
    CHECK(parse(a, &r) && r.format == F_MIBEACON && r.encrypted && r.have == 0);
    CHECK(parse(a, &r, false, key) && r.decrypted && !r.encrypted);
    if (k == 0) { CHECK(r.have == Q_HUM && strcmp(r.model, "LYWSD03MMC") == 0); NEAR(r.v[H], 46.7); }   // 0x1006: 0x01D3
    if (k == 1) { CHECK(r.have == Q_HUM && strcmp(r.model, "XMWSDJ04MMC") == 0); NEAR(r.v[H], 45.0); }  // 0x4C08: a float
    if (k == 2) CHECK((r.binHave & (1u << B_OPENING)) && (r.binVal & (1u << B_OPENING)) && strcmp(r.model, "MCCGQ02HL") == 0);   // 0x1019: 2 = left open
    key[0] ^= 1;
    CHECK(parse(a, &r, false, key) && r.keyFailed && r.have == 0 && !r.binHave);
  }
}

static void testShelly() {
  printf("Shelly BLU names\n");
  CHECK(strcmp(shellyModel("SBHT-003C", 0), "Shelly BLU H&T") == 0);
  CHECK(strcmp(shellyModel("SBBT-002C", 0), "Shelly BLU Button1") == 0);
  CHECK(strcmp(shellyModel("SBDW-002C", 0), "Shelly BLU Door/Window") == 0);
  CHECK(strcmp(shellyModel("SBMO-003Z", 0), "Shelly BLU Motion") == 0);
  CHECK(strcmp(shellyModel("SBBT-004CEU", 0), "Shelly BLU Wall Switch 4") == 0);
  CHECK(strcmp(shellyModel("SBBT-004CUS", 0), "Shelly BLU RC Button 4") == 0);
  CHECK(strcmp(shellyModel("SBTR-001AEU", 0), "Shelly BLU TRV") == 0);
  CHECK(strcmp(shellyModel("SBDI-003E", 0), "Shelly BLU Distance") == 0);
  CHECK(strcmp(shellyModel(nullptr, 8), "Shelly BLU TRV") == 0);
  CHECK(shellyModel("LYWSD03MMC", 0) == nullptr && shellyModel("", 0) == nullptr);
  // a BLU Button1's press with its name in the scan response: the model, a button
  static const unsigned char press[] = {0x40, 0x00, 0x52, 0x01, 0x64, 0x3a, 0x01};
  Reading r;
  CHECK(parse(btAdv(press, sizeof press, "3C:2E:F5:11:22:33", "SBBT-002C"), &r) && strcmp(r.model, "Shelly BLU Button1") == 0 &&
        r.nButtons == 1 && r.button[0] == P_PRESS);
  char s[96];
  summary(r, s, sizeof s);
  CHECK(std::string(s) == "100 % \xC2\xB7 button press");
}

static void testDuty() {
  printf("the BLE scan's share of the radio\n");
  bleduty::Duty d = bleduty::choose(true, false, true, false);    // Wi-Fi carries it
  CHECK(d.windowMs == 40 && d.intervalMs == 100 && d.pct == 40 && strcmp(d.why, "coexistence") == 0);
  d = bleduty::choose(true, true, false, true);                   // eth_only: the Wi-Fi radio is off
  CHECK(d.windowMs == 100 && d.pct == 100 && strcmp(d.why, "ethernet") == 0);
  d = bleduty::choose(true, true, false, false);                  // eth_first, Ethernet up, Wi-Fi idle
  CHECK(d.pct == 100);
  d = bleduty::choose(true, true, true, false);                   // both up (Wi-Fi joined as the fallback)
  CHECK(d.pct == 40 && strcmp(d.why, "wifi in use") == 0);
  d = bleduty::choose(false, true, false, true);                  // the setting off (the default)
  CHECK(d.pct == 40 && strcmp(d.why, "setting off") == 0);
}

// (phones) A phone behind its rotating address: the IRK (Bluetooth Core Vol 3 Part H, Appendix D.7's
// ah() vector: k = ec0234a3 57c8ad05 341010a6 0a397d9b, prand 708194 -> hash 0dfbaa), the IRK as typed
// (hex, "irk:", base64 reversed), NimBLE's byte order, the fingerprint, the per-address memo.
static void testPhones() {
  using namespace blepresence;
  printf("BLE presence: phones by their IRK (resolvable private addresses)\n");
  const char* kHex = "ec0234a357c8ad05341010a60a397d9b";
  uint8_t irk[16], tmp[16];
  CHECK(parseIrk(kHex, irk) && irk[0] == 0xec && irk[15] == 0x9b);
  CHECK(parseIrk("irk:EC:02:34:A3:57:C8:AD:05:34:10:10:A6:0A:39:7D:9B", tmp) && memcmp(tmp, irk, 16) == 0);
  CHECK(parseIrk("  IRK:ec0234a3-57c8ad05-341010a6-0a397d9b", tmp) && memcmp(tmp, irk, 16) == 0);
  // base64, least significant byte first (an iPhone keychain's "Remote IRK"): the same key reversed
  memset(tmp, 0, sizeof tmp);
  CHECK(parseIrk("m305CqYQEDQFrchXozQC7A==", tmp) && memcmp(tmp, irk, 16) == 0);
  CHECK(parseIrk("m305CqYQEDQFrchXozQC7A", tmp) && memcmp(tmp, irk, 16) == 0);
  CHECK(!parseIrk("m305CqYQEDQFrchXozQC7B==", tmp));          // stray bits in the last character
  CHECK(!parseIrk("m305CqYQEDQFrchXozQC==", tmp) && !parseIrk("m305Cq!QEDQFrchXozQC7A==", tmp));
  CHECK(!parseIrk("00000000000000000000000000000000", tmp));  // all zero: no key
  CHECK(!parseIrk("ec0234a357c8ad05341010a60a397d9", tmp) && !parseIrk("", tmp) && !parseIrk(nullptr, tmp));
  uint8_t stored[16];
  for (int i = 0; i < 16; i++) stored[i] = irk[15 - i];       // as NimBLE's bond store holds it
  irkFromStore(stored, tmp);
  CHECK(memcmp(tmp, irk, 16) == 0);

  aes::Key128 k;
  aes::expand(irk, &k);
  const uint8_t rpa[6] = {0x70, 0x81, 0x94, 0x0D, 0xFB, 0xAA};
  CHECK(isRpa(1, rpa) && !isRpa(0, rpa));
  const uint8_t stat[6] = {0xC3, 0x11, 0x22, 0x33, 0x44, 0x55}, nrpa[6] = {0x30, 0x11, 0x22, 0x33, 0x44, 0x55};
  CHECK(!isRpa(1, stat) && !isRpa(1, nrpa));
  CHECK(rpaMatches(k, rpa));
  uint8_t other[6];
  memcpy(other, rpa, 6);
  other[5] ^= 1;
  CHECK(!rpaMatches(k, other));
  memcpy(other, rpa, 6);
  other[2] ^= 1;
  CHECK(!rpaMatches(k, other));

  // the fingerprint: the same for the same key, another for another; never the key's digits
  char fp[21], fp2[21];
  irkFingerprint(irk, fp);
  CHECK(std::string(fp) == "irk:c90f1d7b0315307e");
  irkFingerprint(irk, fp2);
  CHECK(strcmp(fp, fp2) == 0 && strstr(fp, "ec0234") == nullptr);
  uint8_t irk2[16];
  CHECK(parseIrk("0f0e0d0c0b0a09080706050403020100", irk2));   // a made-up second phone
  irkFingerprint(irk2, fp2);
  CHECK(strcmp(fp, fp2) != 0 && strlen(fp2) == 20);

  // a TagId of a phone keeps the NVS record's size (the key shares the UUID's bytes) and matches nothing by itself
  TagId t;
  memset(&t, 0, sizeof t);
  t.kind = K_IRK;
  memcpy(t.irk, irk, 16);
  CHECK(sizeof(TagId) == 36 && (const uint8_t*)&t.major - (const uint8_t*)&t == 20);   // as firmware 1.1.0-1.3.2 wrote it
  CHECK(memcmp(t.uuid, irk, 16) == 0);
  CHECK(!matches(t, adv({0x02, 0x01, 0x06}, -60, "70:81:94:0D:FB:AA", 1), nullptr));

  // the memo: tag 0 an iBeacon (no key), tag 1 the phone, tag 2 another phone
  aes::Key128 k2;
  aes::expand(irk2, &k2);
  const aes::Key128* keys[3] = {nullptr, &k, &k2};
  static RpaMemo m;
  memoClear(m);
  uint32_t ops = 0;
  CHECK(resolve(m, 1, rpa, keys, 3, &ops) == 1 && ops == 1);   // found with the first key tried
  CHECK(resolve(m, 1, rpa, keys, 3, &ops) == 1 && ops == 1);   // again: from the memo, no AES
  const uint8_t foreign[6] = {0x5A, 0x11, 0x22, 0x33, 0x44, 0x55};   // somebody else's phone
  ops = 0;
  CHECK(resolve(m, 1, foreign, keys, 3, &ops) == -1 && ops == 2);
  CHECK(resolve(m, 1, foreign, keys, 3, &ops) == -1 && ops == 2);   // remembered as nobody's
  ops = 0;
  CHECK(resolve(m, 1, stat, keys, 3, &ops) == -1 && resolve(m, 0, rpa, keys, 3, &ops) == -1 && ops == 0);   // no RPA: nothing
  const aes::Key128* none[3] = {nullptr, nullptr, nullptr};
  memoClear(m);
  CHECK(resolve(m, 1, rpa, none, 3, &ops) == -1 && ops == 0 && m.used == 0);   // no phone added: nothing, nothing kept
  // the ring: 48 other addresses push the oldest answer out; it is computed again, still right
  memoClear(m);
  CHECK(resolve(m, 1, rpa, keys, 3, &ops) == 1);
  for (int i = 0; i < RpaMemo::N; i++) {
    uint8_t x[6] = {0x41, 0x00, 0x00, 0x00, (uint8_t)(i >> 8), (uint8_t)i};
    resolve(m, 1, x, keys, 3, nullptr);
  }
  CHECK(m.used == RpaMemo::N);
  ops = 0;
  CHECK(resolve(m, 1, rpa, keys, 3, &ops) == 1 && ops == 1);
  // the phone's tracker is the same as a tag's: here from its first strong packet, away after the timer
  Tracker tr;
  memset(&tr, 0, sizeof tr);
  CHECK(onPacket(tr, -60, -85, 120000, 1000, 0) && tr.here);
  CHECK(onTick(tr, 120000, 1000 + 120001) && !tr.here);
}

int main() {
  testAdv();
  testAtcPvvx();
  testMiBeacon();
  testSwitchBot();
  testGovee();
  testBtHome();
  testOther();
  testPresence();
  testPhones();
  testAes();
  testBtHomeAll();
  testBtHomeEncrypted();
  testMiEncrypted();
  testShelly();
  testDuty();
  printf("\n%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
