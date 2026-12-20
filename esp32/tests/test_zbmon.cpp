// ZIGMon ESP32 Gateway - (1.5.0) native tests: 802.15.4 / Zigbee frames (zb_frame) and the Zigbee monitor's logic
// (zbmon_logic) - devices and networks learned, the link counters, every alert, the pcap export.
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/zb_frame.h"
#include "../ZigmonGateway/zbmon_logic.h"

using namespace gw;

static int g_fail, g_pass;
#define CHECK(c)                                                         \
  do {                                                                   \
    if (c) g_pass++;                                                     \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } \
  } while (0)

static const uint16_t PAN = 0x1A62;
static const uint64_t EXT = 0xDDDDDDDDDDDDDDDDull;

static void put16(std::vector<uint8_t>& v, uint16_t x) { v.push_back((uint8_t)x); v.push_back((uint8_t)(x >> 8)); }
static void put64(std::vector<uint8_t>& v, uint64_t x) { for (int i = 0; i < 8; i++) v.push_back((uint8_t)(x >> (8 * i))); }

// a MAC data frame (short addresses, PAN ID compression) carrying a NWK header
static std::vector<uint8_t> data(uint8_t seq, uint16_t pan, uint16_t macSrc, uint16_t macDst, bool ackReq, uint16_t nwkSrc,
                                 uint16_t nwkDst, bool secured, uint64_t secSrc, bool unsecRejoin = false, uint64_t nwkSrc64 = 0) {
  std::vector<uint8_t> v;
  put16(v, (uint16_t)(0x0001 | (ackReq ? 0x20 : 0) | 0x40 | 0x0800 | 0x8000 | 0x1000));
  v.push_back(seq);
  put16(v, pan);
  put16(v, macDst);
  put16(v, macSrc);
  uint16_t nfc = (uint16_t)((unsecRejoin ? 1 : 0) | 2 << 2 | (secured ? 0x0200 : 0) | (nwkSrc64 ? 0x1000 : 0));
  put16(v, nfc);
  put16(v, nwkDst);
  put16(v, nwkSrc);
  v.push_back(30);
  v.push_back(seq);
  if (nwkSrc64) put64(v, nwkSrc64);
  if (secured) {
    v.push_back(0x28);   // key id 1 (network key), extended nonce
    v.push_back(1); v.push_back(0); v.push_back(0); v.push_back(0);
    put64(v, secSrc);
    v.push_back(0);      // key sequence
    for (int i = 0; i < 12; i++) v.push_back((uint8_t)(0xA0 + i));   // the encrypted payload and its MIC
  } else if (unsecRejoin) {
    v.push_back(0x06);
    v.push_back(0x8E);
  }
  return v;
}

static std::vector<uint8_t> beacon(uint8_t seq, uint16_t pan, uint16_t src, bool permit, uint64_t ext) {
  std::vector<uint8_t> v;
  put16(v, (uint16_t)(0x0000 | 0x8000));   // beacon, source short, no destination
  v.push_back(seq);
  put16(v, pan);
  put16(v, src);
  put16(v, (uint16_t)(0x0CFF | (permit ? 0x8000 : 0) | (src == 0 ? 0x4000 : 0)));
  v.push_back(0);   // GTS
  v.push_back(0);   // pending addresses
  v.push_back(0);   // protocol id: Zigbee
  v.push_back(0x22);   // stack profile 2, protocol version 2
  v.push_back(0x84);   // router and end device capacity
  put64(v, ext);
  v.push_back(0xFF); v.push_back(0xFF); v.push_back(0xFF);
  v.push_back(0);
  return v;
}

static std::vector<uint8_t> assocReq(uint8_t seq, uint16_t pan, uint64_t ieee) {
  std::vector<uint8_t> v;
  put16(v, (uint16_t)(0x0003 | 0x20 | 0x0800 | 0xC000));   // command, ack request, dst short, src ext (no PAN comp)
  v.push_back(seq);
  put16(v, pan);
  put16(v, 0x0000);
  put16(v, 0xFFFF);   // the source PAN: none yet
  put64(v, ieee);
  v.push_back(0x01);
  v.push_back(0x8E);
  return v;
}

static std::vector<uint8_t> ack(uint8_t seq) { return {0x02, 0x00, seq}; }

static zbmon::Monitor g_m;
static uint32_t g_us = 1000;
static uint8_t g_ch = 15;   // (1.5.6) the channel the frames come on
static void feed(const std::vector<uint8_t>& v, uint32_t s, int8_t rssi = -60, uint8_t lqi = 200, bool ok = true, uint32_t dUs = 5000) {
  g_us += dUs;
  zbmon::Frame f{g_ch, rssi, lqi, ok, g_us, s, v.data(), (uint8_t)v.size()};
  g_m.feed(f);
}
static std::vector<zbmon::Alert> alerts(uint32_t after = 0) {
  std::vector<zbmon::Alert> a(zbmon::MAX_ALERTS);
  a.resize(g_m.alertsAfter(after, a.data(), a.size()));
  return a;
}
static int countKind(uint8_t k, uint32_t after = 0) {
  int n = 0;
  for (const auto& a : alerts(after)) n += a.kind == k;
  return n;
}

static void testFrames() {
  printf("802.15.4 / Zigbee frames: the FCS, MAC headers, a beacon, NWK and its security header, Green Power, IEEE text\n");
  CHECK(zb::fcs((const uint8_t*)"123456789", 9) == 0x2189);   // CRC-16/KERMIT's check value
  auto d = data(7, PAN, 0x1234, 0x0000, true, 0x1234, 0x0000, true, 0x00124B0001020304ull);
  zb::Mac m;
  CHECK(zb::parseMac(d.data(), d.size(), &m) && m.type == zb::F_DATA && m.ackReq && m.panComp && m.dstPan == PAN && m.srcPan == PAN &&
        m.dst16 == 0 && m.src16 == 0x1234 && m.seq == 7 && m.hdrLen == 9);
  zb::Nwk w;
  CHECK(zb::parseNwk(d.data() + m.hdrLen, d.size() - m.hdrLen, &w) && w.protocol == 2 && w.security && w.secParsed && w.keyId == 1 &&
        w.hasSecSrc64 && w.secSrc64 == 0x00124B0001020304ull && w.src16 == 0x1234 && w.counter == 1);
  auto b = beacon(1, PAN, 0x0000, true, EXT);
  zb::Beacon bc;
  CHECK(zb::parseMac(b.data(), b.size(), &m) && m.type == zb::F_BEACON && m.src16 == 0 && m.srcPan == PAN);
  CHECK(zb::parseBeacon(m, b.data(), b.size(), &bc) && bc.permitJoin && bc.panCoordinator && bc.zigbee && bc.extPan == EXT &&
        bc.stackProfile == 2 && bc.routerCapacity && bc.endDeviceCapacity);
  auto a = assocReq(9, PAN, 0x00158D0000ABCDEFull);
  CHECK(zb::parseMac(a.data(), a.size(), &m) && m.type == zb::F_CMD && m.cmd == 0x01 && m.srcMode == zb::A_EXT &&
        m.src64 == 0x00158D0000ABCDEFull && m.srcPan == 0xFFFF);
  CHECK(std::string(zb::macCmdName(0x07)) == "beacon request" && std::string(zb::nwkCmdName(0x06)) == "rejoin request");
  auto k = ack(9);
  CHECK(zb::parseMac(k.data(), k.size(), &m) && m.type == zb::F_ACK && m.seq == 9);
  const uint8_t bad[3] = {0x04, 0x00, 1};   // frame type 4: reserved
  CHECK(!zb::parseMac(bad, 3, &m));
  CHECK(!zb::parseMac(d.data(), 6, &m));   // cut in its addresses
  const uint8_t gp[5] = {0x0C, 0x78, 0x56, 0x34, 0x12};
  CHECK(zb::isGreenPower(gp, 5) && !zb::isGreenPower(d.data() + 9, d.size() - 9));
  char s[24];
  zb::ieeeStr(0x00124B0001020304ull, s);
  CHECK(std::string(s) == "00:12:4b:00:01:02:03:04");
  uint64_t v;
  CHECK(zb::parseIeee(s, &v) && v == 0x00124B0001020304ull && zb::parseIeee("0x00124b0001020304", &v) && !zb::parseIeee("00:12", &v) &&
        !zb::parseIeee("zz:12:4b:00:01:02:03:04", &v));
  uint8_t h[zb::PCAP_HEADER], r[zb::PCAP_RECORD];
  zb::pcapHeader(h);
  CHECK(h[0] == 0xD4 && h[3] == 0xA1 && h[20] == 195 && h[16] == 128);
  zb::pcapRecord(r, 1700000000u, 5, 20);
  CHECK(r[8] == 20 && r[12] == 20 && r[4] == 5);
  CHECK(zb::airtimeUs(20) == 832);
}

static void testMonitor() {
  printf("Zigbee monitor: networks and devices learned, IEEE from the NWK security header, acks and retries, every alert\n");
  g_m.reset(1000);
  CHECK(g_m.learning(1000) && g_m.knownCount() == 0);
  // the coordinator's beacon, open for joining - while learning nothing is "new", but an open network is said
  feed(beacon(1, PAN, 0x0000, true, EXT), 1001);
  feed(data(2, PAN, 0x1234, 0x0000, true, 0x1234, 0x0000, true, 0x00124B0001020304ull), 1002);
  feed(ack(2), 1002, -60, 200, true, 800);
  feed(data(3, PAN, 0x0000, 0x1234, true, 0x0000, 0x1234, true, 0x00124B00000000AAull), 1003);
  feed(data(3, PAN, 0x0000, 0x1234, true, 0x0000, 0x1234, true, 0x00124B00000000AAull), 1003, -61);   // sent again: no ack
  CHECK(g_m.myPan() == PAN && g_m.netCount() == 1 && g_m.net(0).hasCoordinator && g_m.net(0).extPan == EXT && g_m.net(0).permitJoin);
  const zbmon::Dev* dv = g_m.findIeee(0x00124B0001020304ull);
  CHECK(dv && dv->addr == 0x1234 && dv->known && dv->ackReq == 1 && dv->acked == 1 && dv->frames == 1);
  const zbmon::Dev* co = g_m.findIeee(0x00124B00000000AAull);
  CHECK(co && co->addr == 0 && co->role == zbmon::R_COORDINATOR && co->retries == 1 && co->ackReq == 2 && co->acked == 0);
  CHECK(g_m.knownCount() == 2 && countKind(zbmon::K_PERMIT) == 1 && countKind(zbmon::K_NEW_DEVICE) == 0);
  // learning over: a new IEEE on our PAN is an alert, a router relaying is a router
  uint32_t seq0 = g_m.alertSeq();
  feed(data(4, PAN, 0x5678, 0x0000, true, 0x9ABC, 0x0000, true, 0x00158D0000112233ull), 2000);
  CHECK(countKind(zbmon::K_NEW_DEVICE, seq0) == 1);
  const zbmon::Dev* nd = g_m.findIeee(0x00158D0000112233ull);
  CHECK(nd && nd->addr == 0x5678 && !nd->known && nd->role == zbmon::R_ROUTER);
  auto al = alerts(seq0);
  CHECK(!al.empty() && strstr(al.back().text, "00:15:8d:00:00:11:22:33") && al.back().addr == 0x5678 && al.back().ieee == 0x00158D0000112233ull);
  // a join attempt by an unknown device, then a storm of them
  seq0 = g_m.alertSeq();
  for (int i = 0; i < 5; i++) feed(assocReq((uint8_t)(10 + i), PAN, 0x00158D0000ABCDEFull), (uint32_t)(2100 + i * 10));
  CHECK(countKind(zbmon::K_JOIN, seq0) == 5 && countKind(zbmon::K_NEW_DEVICE, seq0) == 1 && countKind(zbmon::K_STORM, seq0) == 1);
  // an unsecured rejoin request
  seq0 = g_m.alertSeq();
  feed(data(20, PAN, 0x2222, 0x0000, false, 0x2222, 0x0000, false, 0, true, 0x00124B0001020304ull), 2300);
  CHECK(countKind(zbmon::K_REJOIN, seq0) == 1);
  // another network with our PAN ID (another extended PAN ID): a conflict; another PAN: a foreign network
  seq0 = g_m.alertSeq();
  feed(beacon(5, PAN, 0x0000, false, 0xEEEEEEEEEEEEEEEEull), 2400);
  CHECK(countKind(zbmon::K_PAN_CONFLICT, seq0) == 1);
  for (int i = 0; i < 5; i++) feed(data((uint8_t)(30 + i), 0x7777, 0x0001, 0x0000, false, 0x0001, 0x0000, true, 0x1111ull), 2500);
  CHECK(countKind(zbmon::K_FOREIGN, seq0) == 1 && g_m.netCount() == 2 && g_m.myPan() == PAN);
  // FCS failures: counted, never read
  uint32_t f0 = g_m.frames();
  feed(data(40, PAN, 0x4444, 0x0000, false, 0x4444, 0x0000, true, 0x00124B00DEADBEEFull), 2600, -90, 40, false);
  CHECK(g_m.frames() == f0 + 1 && g_m.fcsBad() == 1 && !g_m.findIeee(0x00124B00DEADBEEFull));
  // the minute's airtime and rate
  g_m.tick(2590);
  for (int i = 0; i < 6; i++) feed(data((uint8_t)(50 + i), PAN, 0x1234, 0x0000, false, 0x1234, 0, true, 0x00124B0001020304ull), 2600);
  g_m.tick(2655);
  CHECK(g_m.perMinute() >= 5 && g_m.perMinute() <= 6 && g_m.airtimePct() == 0);
  // silent: a known device not heard for 24 h, once; heard again, it may be said again later
  seq0 = g_m.alertSeq();
  g_m.tick(2600 + 24 * 3600 + 5);
  int silent = countKind(zbmon::K_SILENT, seq0);
  CHECK(silent >= 1);
  g_m.tick(2600 + 24 * 3600 + 50);
  CHECK(countKind(zbmon::K_SILENT, seq0) == silent);
  // the known list: removed and added by hand, learnAll
  CHECK(g_m.removeKnown(0x00124B0001020304ull) && !g_m.isKnown(0x00124B0001020304ull) && !g_m.findIeee(0x00124B0001020304ull)->known);
  g_m.learnAll();
  CHECK(g_m.isKnown(0x00124B0001020304ull) && g_m.isKnown(0x00158D0000112233ull));
  // the permit window closes on its own
  g_m.tick(2400 + 600);
  CHECK(!g_m.net(0).permitJoin);
  // a fixed PAN: alerts only for it
  g_m.cfg().myPan = 0x7777;
  CHECK(g_m.myPan() == 0x7777);
  g_m.cfg().myPan = 0xFFFF;
  // many devices: the table stays bounded, known ones kept longest
  for (int i = 0; i < 200; i++) feed(data((uint8_t)i, PAN, (uint16_t)(0x3000 + i), 0x0000, false, (uint16_t)(0x3000 + i), 0, false, 0), (uint32_t)(5000 + i));
  CHECK(g_m.devCount() == zbmon::MAX_DEV && g_m.findIeee(0x00124B00000000AAull));
  // the alert ring keeps the newest
  CHECK(alerts().size() <= zbmon::MAX_ALERTS && alerts().back().seq == g_m.alertSeq());
}

// (1.5.4) a data request: an end device polls its parent
static std::vector<uint8_t> poll(uint8_t seq, uint16_t pan, uint16_t src, uint16_t parent) {
  std::vector<uint8_t> v;
  put16(v, (uint16_t)(0x0003 | 0x20 | 0x40 | 0x0800 | 0x8000));   // command, ack request, PAN comp, short / short
  v.push_back(seq);
  put16(v, pan);
  put16(v, parent);
  put16(v, src);
  v.push_back(0x04);
  return v;
}

static bool knownByZigmon(uint64_t ieee) { return ieee == 0x00124B00000000EEull; }

// (1.5.4) what a device's own frames tell: types, its parent, next hops, NWK security, its join, beacon, the minutes
static void testDetail() {
  g_m.reset(1000);
  g_m.cfg().learnS = 0;
  g_m.cfg().alsoKnown = nullptr;
  uint32_t t = 1800000000u;   // a unix time: minute 30000000
  feed(beacon(1, PAN, 0x0000, false, EXT), t);
  // an end device 0x2222 polls 0x0000 twice and sends two secured data frames to it, one a minute later
  feed(poll(10, PAN, 0x2222, 0x0000), t + 1, -70);
  feed(poll(11, PAN, 0x2222, 0x0000), t + 11, -70);
  feed(data(12, PAN, 0x2222, 0x0000, true, 0x2222, 0x0000, true, 0x00124B00000000E1ull), t + 21, -66);
  feed(data(13, PAN, 0x2222, 0x0000, true, 0x2222, 0x0000, true, 0x00124B00000000E1ull), t + 81, -50);
  const zbmon::Dev* e = g_m.find(PAN, 0x2222);
  CHECK(e && e->nPoll == 2 && e->pollTo == 0x0000 && e->nCmd == 2 && e->nData == 2 && e->nSecured == 2 && e->nPlain == 0);
  CHECK(e && e->haveCounter && e->nwkCounter == 1 && e->keySeq == 0 && e->ieee == 0x00124B00000000E1ull);
  CHECK(e && e->peer[0].addr == 0x0000 && e->peer[0].n == 4 && e->peer[1].n == 0);
  CHECK(e && e->gapN == 3 && e->gapSumS == 80);
  // the minutes: 3 frames in the first (avg -68 or so), 1 in the next, the rest empty
  uint8_t fr[5];
  int8_t rs[5];
  zbmon::Monitor::minutes(*e, t + 81, 5, fr, rs);
  uint32_t m0 = (t + 1) / 60, m1 = (t + 81) / 60;
  CHECK(m1 == m0 + 1 && fr[4] == 1 && rs[4] == -50 && fr[3] == 3 && rs[3] <= -66 && rs[3] >= -70 && fr[2] == 0 && rs[2] == 0);
  // much later: what is older than the ring is gone
  zbmon::Monitor::minutes(*e, t + 81 + 60 * 40, 5, fr, rs);
  CHECK(fr[0] == 0 && fr[4] == 0);
  // a router 0x3333 relays for 0x2222 (NWK source differs from the MAC sender) and sends a broadcast, unsecured
  feed(data(20, PAN, 0x3333, 0x0000, true, 0x2222, 0x0000, true, 0x00124B00000000E3ull), t + 90);
  feed(data(21, PAN, 0x3333, 0xFFFF, false, 0x3333, 0xFFFC, false, 0), t + 91);
  feed(data(22, PAN, 0x3333, 0x1111, true, 0x3333, 0x1111, true, 0x00124B00000000E3ull), t + 92);
  const zbmon::Dev* r = g_m.find(PAN, 0x3333);
  CHECK(r && r->nRelayed == 1 && r->nBcast == 1 && r->nPlain == 1 && r->nSecured == 2 && r->role == zbmon::R_ROUTER);
  CHECK(r && r->peer[0].addr == 0x0000 && r->peer[0].n == 1 && r->peer[1].addr == 0x1111 && r->pollTo == 0xFFFF);
  // a router's beacon: room for routers and end devices, its depth
  feed(beacon(2, PAN, 0x3333, false, EXT), t + 93);
  r = g_m.find(PAN, 0x3333);
  CHECK(r && r->haveBeacon && r->routerRoom && r->endRoom && r->depth == 0 && r->nBeacon == 1);
  // a join: its capability byte (FFD, mains, receiver on when idle)
  feed(assocReq(30, PAN, 0x00124B00000000E4ull), t + 100);
  const zbmon::Dev* j = g_m.findIeee(0x00124B00000000E4ull);
  CHECK(j && j->haveCap && zbmon::capFfd(j->cap) && zbmon::capMains(j->cap) && zbmon::capRxIdle(j->cap) && !zbmon::capSecure(j->cap));
  // ZIGMon's list counts as known: no new-device alert for its devices, and the ones heard before become known
  uint32_t seq0 = g_m.alertSeq();
  feed(data(40, PAN, 0x4444, 0x0000, true, 0x4444, 0x0000, true, 0x00124B00000000EEull), t + 110);
  CHECK(countKind(zbmon::K_NEW_DEVICE, seq0) == 1 && !g_m.find(PAN, 0x4444)->known);
  auto newOf = [](uint64_t ieee) { int n = 0; for (const auto& a : alerts()) n += a.kind == zbmon::K_NEW_DEVICE && a.ieee == ieee; return n; };
  size_t before = alerts().size();
  int stays = 0, goes = 0;   // new-device alerts of devices not known / known by now (EE: by ZIGMon in a moment)
  for (const auto& a : alerts())
    if (a.kind == zbmon::K_NEW_DEVICE) (a.ieee == 0x00124B00000000EEull || g_m.isKnown(a.ieee) ? goes : stays)++;
  CHECK(newOf(0x00124B00000000EEull) == 1 && stays >= 1);
  g_m.cfg().alsoKnown = knownByZigmon;
  g_m.recheckKnown();
  // the alerts of devices known now went; the others stay, in their order
  CHECK(alerts().size() == before - goes && newOf(0x00124B00000000EEull) == 0 && countKind(zbmon::K_NEW_DEVICE) == stays);
  { auto al = alerts(); bool up = true; for (size_t i = 1; i < al.size(); i++) up = up && al[i].seq > al[i - 1].seq; CHECK(up); }
  CHECK(g_m.find(PAN, 0x4444)->known && g_m.isKnown(0x00124B00000000EEull) && g_m.knownCount() == 0 + g_m.knownCount());
  seq0 = g_m.alertSeq();
  feed(data(41, PAN, 0x4445, 0x0000, true, 0x4445, 0x0000, true, 0x00124B00000000EEull), t + 111);
  CHECK(countKind(zbmon::K_NEW_DEVICE, seq0) == 0 && g_m.find(PAN, 0x4445)->known);
  CHECK(!g_m.addKnown(0x00124B00000000EEull));   // already known by ZIGMon: not taken into the gateway's own list
  CHECK(!g_m.find(PAN, 0x9999));
  g_m.cfg().alsoKnown = nullptr;
}

// (1.5.6) the survey: networks heard on other channels are listed, never ours, and do not count as our traffic
static void testSurvey() {
  printf("Zigbee monitor: the networks surveyed on other channels\n");
  g_m.reset(5000);
  g_m.setMyChannel(15);
  g_ch = 15;
  feed(beacon(1, PAN, 0x0000, false, EXT), 5001);
  feed(data(2, PAN, 0x1234, 0x0000, false, 0x1234, 0x0000, true, 0x00124B0001020304ull), 5002);
  CHECK(g_m.myPan() == PAN);
  uint32_t seq0 = g_m.alertSeq();
  // a busier network with a coordinator on channel 20: listed, not ours, no "another network on the channel"
  const uint16_t OTHER = 0x5A5A;
  g_ch = 20;
  for (int i = 0; i < 12; i++) feed(data((uint8_t)(10 + i), OTHER, 0x0000, 0x2222, false, 0x0000, 0x2222, true, 0x00124B00BBBBBB00ull), 5003);
  feed(data(30, OTHER, 0x2222, 0x0000, false, 0x2222, 0x0000, true, 0x00124B00BBBBBB22ull), 5003);
  CHECK(g_m.myPan() == PAN);
  CHECK(countKind(zbmon::K_FOREIGN, seq0) == 0);
  // the same PAN ID on another channel: another network, not ours
  feed(data(40, PAN, 0x0000, 0x3333, false, 0x0000, 0x3333, true, 0x00124B00CCCCCC00ull), 5004);
  size_t mine = 0, other = 0, samePanElsewhere = 0;
  for (size_t i = 0; i < g_m.netCount(); i++) {
    const zbmon::Net& n = g_m.net(i);
    if (n.pan == PAN && n.ch == 15) mine++;
    if (n.pan == OTHER && n.ch == 20) other++;
    if (n.pan == PAN && n.ch == 20) samePanElsewhere++;
  }
  CHECK(mine == 1 && other == 1 && samePanElsewhere == 1 && g_m.netCount() == 3);
  CHECK(g_m.myPan() == PAN);
  // traffic a minute: ours only
  g_ch = 15;
  feed(data(50, PAN, 0x1234, 0x0000, false, 0x1234, 0x0000, true, 0x00124B0001020304ull), 5005);
  g_m.tick(5060);   // a minute after the reset: 3 frames of ours (the 14 on channel 20 not)
  CHECK(g_m.perMinute() == 3);
  // a network on another channel on its own, before ours is known: the monitor does not take it as ours once told
  zbmon::Monitor m2;
  m2.reset(100);
  m2.setMyChannel(25);
  zbmon::Frame f{11, -50, 200, true, 10, 101, nullptr, 0};
  auto v = data(1, OTHER, 0x0000, 0x2222, false, 0x0000, 0x2222, true, 0x00124B00BBBBBB00ull);
  f.d = v.data(); f.n = (uint8_t)v.size();
  for (int i = 0; i < 5; i++) m2.feed(f);
  CHECK(m2.myPan() == 0xFFFF && m2.netCount() == 1);
  g_ch = 15;
}

// (1.7.0) a Thread network (Matter): MLE advertisements from long MAC addresses, 6LoWPAN payloads - its devices are
// listed (by their IEEE address) and the network is told apart from a Zigbee one
static std::vector<uint8_t> threadFrame(uint8_t seq, uint16_t pan, uint64_t src64) {
  std::vector<uint8_t> v;
  // data, PAN ID compression, dst short, frame version 2006, src long: 0x41 0xD8
  v.push_back(0x41); v.push_back(0xD8);
  v.push_back(seq);
  put16(v, pan);
  put16(v, 0xFFFF);
  put64(v, src64);
  const uint8_t lowpan[] = {0x7F, 0x33, 0xF0, 0x4D, 0x4C, 0x4D, 0x4C, 0x00, 0x15, 0x00};   // IPHC + UDP to MLE (19788)
  v.insert(v.end(), lowpan, lowpan + sizeof lowpan);
  return v;
}

static void testThread() {
  printf("Zigbee monitor: a Thread network around - its devices by their long address\n");
  g_m.reset(9000);
  g_m.setMyChannel(15);
  g_ch = 15;
  feed(beacon(1, PAN, 0x0000, false, EXT), 9001);
  const uint16_t TPAN = 0xF920;
  const uint64_t A = 0x9A2B3C4D5E6F7081ull, B = 0x9A2B3C4D5E6F7082ull;
  g_ch = 25;
  for (int i = 0; i < 5; i++) feed(threadFrame((uint8_t)(20 + i), TPAN, A), 9002);
  for (int i = 0; i < 4; i++) feed(threadFrame((uint8_t)(30 + i), TPAN, B), 9003);
  const zbmon::Net* tn = nullptr;
  for (size_t i = 0; i < g_m.netCount(); i++) if (g_m.net(i).pan == TPAN) tn = &g_m.net(i);
  CHECK(tn && tn->ch == 25 && tn->frames == 9 && tn->kind == zbmon::NK_THREAD);
  CHECK(strcmp(zbmon::netKindName(zbmon::NK_THREAD), "thread") == 0 && strcmp(zbmon::netKindName(zbmon::NK_ZIGBEE), "zigbee") == 0);
  // its two devices, each by its IEEE address (before: none - the frames had no short source)
  const zbmon::Dev* da = g_m.findLong(TPAN, A);
  const zbmon::Dev* db = g_m.findLong(TPAN, B);
  CHECK(da && db && da != db && da->addr == zbmon::ADDR_LONG && da->frames == 5 && db->frames == 4 && da->nData == 5);
  size_t nd = 0;
  for (size_t i = 0; i < g_m.devCount(); i++) nd += g_m.dev(i).pan == TPAN;
  CHECK(nd == 2);
  CHECK(g_m.findLong(TPAN, 0x1111ull) == nullptr && g_m.findLong(PAN, A) == nullptr);
  // a Zigbee network: its kind from its beacon, its NWK frames
  for (size_t i = 0; i < g_m.netCount(); i++)
    if (g_m.net(i).pan == PAN) CHECK(g_m.net(i).kind == zbmon::NK_ZIGBEE);
  // 6LoWPAN dispatches against Zigbee NWK frame controls
  const uint8_t iphc[] = {0x7A, 0x33}, mesh[] = {0x80, 0x00}, frag[] = {0xC0, 0x50}, nwk[] = {0x08, 0x02}, nwkCmd[] = {0x09, 0x12};
  CHECK(zbmon::isLowpan(iphc, 2) && zbmon::isLowpan(mesh, 2) && zbmon::isLowpan(frag, 2));
  CHECK(!zbmon::isLowpan(nwk, 2) && !zbmon::isLowpan(nwkCmd, 2) && !zbmon::isLowpan(iphc, 1));
  g_ch = 15;
}

// (1.6.1) the survey: one other channel after another, round and round; a step's length
static void testSurveyRotation() {
  CHECK(zbmon::nextOtherChannel(10, 26) == 11 && zbmon::nextOtherChannel(0, 11) == 12);
  CHECK(zbmon::nextOtherChannel(25, 26) == 11 && zbmon::nextOtherChannel(26, 15) == 11);
  CHECK(zbmon::nextOtherChannel(14, 15) == 16);
  int visited[27] = {0};
  uint8_t c = 10;
  for (int i = 0; i < 15; i++) { c = zbmon::nextOtherChannel(c, 20); visited[c]++; }
  bool once = visited[20] == 0;
  for (int k = 11; k <= 26; k++) if (k != 20) once = once && visited[k] == 1;
  CHECK(once);
  CHECK(zbmon::surveyStepMs(15, 16000) == 60000);    // a round in 15 min: a channel a minute
  CHECK(zbmon::surveyStepMs(5, 16000) == 32000);     // never shorter than twice the dwell
}

int main() {
  testSurveyRotation();
  testFrames();
  testMonitor();
  testDetail();
  testSurvey();
  testThread();
  printf("\nZigbee monitor: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
