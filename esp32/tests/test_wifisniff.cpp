// ZIGMon ESP32 Gateway - native tests of the Wi-Fi mode and the Wi-Fi sniffer (1.3.0): core_wifimode
// (the safety rules: Off refused without Ethernet; what the radio does), core_wifisniff (802.11 frames:
// beacons with RSN / WPA / OWE / PMF, HT / VHT / HE, hidden SSIDs, probe requests and responses,
// deauthentication / disassociation, data headers, EAPOL; the OUI table and randomised addresses; air
// time), core_wifisniffdb (the tables, channel utilisation, the hop scheduler, the alert detectors with
// their thresholds and rate limits, presence by Wi-Fi) and core_wifipcap (the lock-free queue, the pcap
// writer: valid headers, read back, payloads never kept). Frames are built here by hand.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <functional>
#include <string>
#include <vector>

#include "../ZigmonGateway/core_bleduty.h"
#include "../ZigmonGateway/core_ethlogic.h"
#include "../ZigmonGateway/core_wifijam.h"
#include "../ZigmonGateway/core_wifimode.h"
#include "../ZigmonGateway/core_wifiown.h"
#include "../ZigmonGateway/core_wifipcap.h"
#include "../ZigmonGateway/core_wifisniff.h"
#include "../ZigmonGateway/core_wifisniffdb.h"

using namespace gw;
using namespace gw::wsniff;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                  \
  do {                                                                               \
    if (cond) g_pass++;                                                              \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); }      \
  } while (0)
#define CHECK_STR(a, b) CHECK(strcmp((a), (b)) == 0)

typedef std::vector<uint8_t> Bytes;

static const uint8_t AP1[6] = {0x3C, 0xA6, 0x2F, 0x11, 0x22, 0x33};      // an AVM OUI
static const uint8_t AP2[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};      // locally administered
static const uint8_t STA1[6] = {0xA4, 0x5E, 0x60, 0x01, 0x02, 0x03};     // an Apple OUI
static const uint8_t STA2[6] = {0xDA, 0x01, 0x02, 0x03, 0x04, 0x05};     // randomised
static const uint8_t BC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static void mac(Bytes& b, const uint8_t* m) { b.insert(b.end(), m, m + 6); }
static void u16(Bytes& b, uint16_t v) { b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); }
static void ie(Bytes& b, uint8_t id, const Bytes& d) { b.push_back(id); b.push_back((uint8_t)d.size()); b.insert(b.end(), d.begin(), d.end()); }
static Bytes str(const char* s) { return Bytes(s, s + strlen(s)); }

// a management frame header: subtype, a1 (to), a2 (from), a3 (BSSID)
static Bytes mgmt(uint8_t sub, const uint8_t* a1, const uint8_t* a2, const uint8_t* a3) {
  Bytes b;
  u16(b, (uint16_t)(sub << 4));
  u16(b, 314);
  mac(b, a1); mac(b, a2); mac(b, a3);
  u16(b, 0x1230);
  return b;
}
// the RSN element: AKMs, the capability bits
static Bytes rsn(std::vector<uint8_t> akms, uint16_t cap) {
  Bytes d;
  u16(d, 1);
  d.insert(d.end(), {0x00, 0x0F, 0xAC, 4});    // group CCMP
  u16(d, 1);
  d.insert(d.end(), {0x00, 0x0F, 0xAC, 4});    // pairwise CCMP
  u16(d, (uint16_t)akms.size());
  for (uint8_t a : akms) d.insert(d.end(), {0x00, 0x0F, 0xAC, a});
  u16(d, cap);
  return d;
}
struct BOpt {
  const char* ssid = "Home";
  int ssidLen = -1;            // -1: strlen; else that many zero bytes (hidden)
  uint8_t ch = 6;
  Bytes rsnIe;
  bool wpa1 = false, privacy = false, ht = false, ht40 = false, vht = false, he = false, bssLoad = false, country = false;
  uint8_t sub = ST_BEACON;
};
static Bytes beacon(const uint8_t* bssid, const BOpt& o) {
  Bytes b = mgmt(o.sub, o.sub == ST_BEACON ? BC : STA1, bssid, bssid);
  for (int i = 0; i < 8; i++) b.push_back((uint8_t)i);   // timestamp
  u16(b, 100);                                            // beacon interval
  u16(b, (uint16_t)(0x0001 | (o.privacy || !o.rsnIe.empty() || o.wpa1 ? 0x0010 : 0)));
  if (o.ssidLen >= 0) ie(b, 0, Bytes((size_t)o.ssidLen, 0));
  else ie(b, 0, str(o.ssid));
  ie(b, 1, {0x82, 0x84, 0x8B, 0x96});
  ie(b, 3, {o.ch});
  if (o.country) ie(b, 7, {'C', 'Z', ' ', 1, 13, 20});
  if (o.bssLoad) ie(b, 11, {7, 0, 128, 0, 0});
  if (o.ht) {
    Bytes c(26, 0);
    c[0] = o.ht40 ? 0x02 : 0x00;
    c[3] = 0xFF; c[4] = 0xFF;                            // MCS 0-15: two streams
    ie(b, 45, c);
    Bytes op(22, 0);
    op[0] = o.ch;
    op[1] = o.ht40 ? (uint8_t)(0x04 | 0x01) : 0;
    ie(b, 61, op);
  }
  if (o.vht) { ie(b, 191, Bytes(12, 0)); ie(b, 192, {1, 42, 0, 0, 0}); }
  if (o.he) { Bytes h(1, 35); h.resize(22, 0); ie(b, 255, h); }
  if (!o.rsnIe.empty()) ie(b, 48, o.rsnIe);
  if (o.wpa1) {
    Bytes w = {0x00, 0x50, 0xF2, 1};
    u16(w, 1);
    w.insert(w.end(), {0x00, 0x50, 0xF2, 2});
    u16(w, 1);
    w.insert(w.end(), {0x00, 0x50, 0xF2, 2});
    u16(w, 1);
    w.insert(w.end(), {0x00, 0x50, 0xF2, 2});
    ie(b, 221, w);
  }
  return b;
}
static Bytes probeReq(const uint8_t* sta, const char* ssid) {
  Bytes b = mgmt(ST_PROBE_REQ, BC, sta, BC);
  ie(b, 0, str(ssid));
  ie(b, 1, {0x02, 0x04});
  return b;
}
static Bytes deauth(uint8_t sub, const uint8_t* to, const uint8_t* from, const uint8_t* bssid, uint16_t reason) {
  Bytes b = mgmt(sub, to, from, bssid);
  u16(b, reason);
  return b;
}
// a data frame: toDs (station -> AP) or fromDs, QoS, an LLC/SNAP of ethertype et, a payload
static Bytes data(bool toDs, bool qos, const uint8_t* sta, const uint8_t* ap, uint16_t et, size_t payload, bool prot = false) {
  Bytes b;
  uint16_t fc = (uint16_t)(2 << 2) | (uint16_t)((qos ? 8 : 0) << 4) | (toDs ? 0x0100 : 0x0200) | (prot ? 0x4000 : 0);
  u16(b, fc);
  u16(b, 44);
  if (toDs) { mac(b, ap); mac(b, sta); mac(b, BC); } else { mac(b, sta); mac(b, ap); mac(b, AP2); }
  u16(b, 0x0010);
  if (qos) u16(b, 0x0006);
  b.insert(b.end(), {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, (uint8_t)(et >> 8), (uint8_t)et});
  for (size_t i = 0; i < payload; i++) b.push_back((uint8_t)(0xC0 + i));   // "key data", "user data"
  return b;
}
static Meta meta(uint32_t ms, uint8_t ch, int8_t rssi, uint16_t len) {
  Meta m;
  memset(&m, 0, sizeof m);
  m.ms = ms; m.channel = ch; m.rssi = rssi; m.noise = -95; m.sigMode = 0; m.rate = 11; m.len = len;   // 6 Mbit/s OFDM
  return m;
}

// ---- the Wi-Fi mode -------------------------------------------------------------------------------------------

static void testWifiMode() {
  printf("the Wi-Fi mode: Off refused without Ethernet, the sniffer's radio, the chips\n");
  uint8_t p;
  bool sn;
  wifimode::Facts f{false, false, true, true, eth::P_WIFI};
  CHECK(wifimode::plan(wifimode::M_OFF, f, &p, &sn) != nullptr);          // no Ethernet at all
  f.ethAvailable = true;
  f.priority = eth::P_ETH_FIRST;
  const char* e = wifimode::plan(wifimode::M_OFF, f, &p, &sn);
  CHECK(e && strstr(e, "address"));                                        // the cable is out: refused
  f.ethUp = true;
  CHECK(wifimode::plan(wifimode::M_OFF, f, &p, &sn) == nullptr && p == eth::P_ETH_ONLY && !sn);
  // Off is eth_only (one concept): the mode read back
  CHECK(wifimode::modeOf(eth::P_ETH_ONLY, false) == wifimode::M_OFF);
  CHECK(wifimode::modeOf(eth::P_ETH_FIRST, false) == wifimode::M_CLIENT);
  CHECK(wifimode::modeOf(eth::P_ETH_ONLY, true) == wifimode::M_SNIFFER);
  // Client from Off: eth_first (Ethernet stays the network, Wi-Fi the fallback)
  f.priority = eth::P_ETH_ONLY;
  CHECK(wifimode::plan(wifimode::M_CLIENT, f, &p, &sn) == nullptr && p == eth::P_ETH_FIRST && !sn);
  // Sniffer on Ethernet: the priority stays
  CHECK(wifimode::plan(wifimode::M_SNIFFER, f, &p, &sn) == nullptr && p == eth::P_ETH_ONLY && sn);
  f.priority = eth::P_ETH_FIRST;
  CHECK(wifimode::plan(wifimode::M_SNIFFER, f, &p, &sn) == nullptr && p == eth::P_ETH_FIRST && sn);
  // Wi-Fi only, connected: the same-channel sniffer is allowed; not connected: refused
  wifimode::Facts w{false, false, true, true, eth::P_WIFI};
  CHECK(wifimode::plan(wifimode::M_SNIFFER, w, &p, &sn) == nullptr && sn && p == eth::P_WIFI);
  w.wifiConnected = false;
  CHECK(wifimode::plan(wifimode::M_SNIFFER, w, &p, &sn) != nullptr);
  CHECK(wifimode::plan(9, w, &p, &sn) != nullptr);
  uint8_t m;
  CHECK(wifimode::parse("off", &m) && m == wifimode::M_OFF && !wifimode::parse("OFF", &m));
  CHECK_STR(wifimode::name(wifimode::M_SNIFFER), "sniffer");
  // what the radio does
  using namespace wifimode;
  CHECK(radio(eth::P_ETH_ONLY, false, true, true, false, false) == R_OFF);
  CHECK(radio(eth::P_ETH_ONLY, false, false, false, false, true) == R_CLIENT);    // the W5500 did not start: Wi-Fi stays
  CHECK(radio(eth::P_ETH_ONLY, true, true, true, false, false) == R_SNIFF_HOP);
  CHECK(radio(eth::P_ETH_FIRST, true, true, true, false, false) == R_SNIFF_HOP);
  CHECK(radio(eth::P_ETH_FIRST, true, true, false, true, false) == R_SNIFF_WAIT);  // the cable out: Wi-Fi joins first
  CHECK(radio(eth::P_ETH_FIRST, true, true, false, true, true) == R_SNIFF_SAME);
  CHECK(radio(eth::P_WIFI, true, false, false, true, true) == R_SNIFF_SAME);       // a Wi-Fi-only board
  CHECK(radio(eth::P_WIFI, false, false, false, true, true) == R_CLIENT);
  // (1.3.0, RAM) eth_first while Ethernet carries the network: the idle station's driver is not kept (parked)
  CHECK(radio(eth::P_ETH_FIRST, false, true, true, false, false) == R_PARKED);
  CHECK(!radioOn(R_PARKED) && !radioOn(R_OFF) && radioOn(R_CLIENT) && radioOn(R_SNIFF_HOP) && radioOn(R_SNIFF_WAIT));
  CHECK(radio(eth::P_ETH_FIRST, false, true, true, false, false, true) == R_CLIENT);   // a scan holds it on
  CHECK(radio(eth::P_ETH_FIRST, false, true, true, true, false) == R_CLIENT);   // Wi-Fi wanted (Ethernet lost it 12 s)
  CHECK(radio(eth::P_ETH_FIRST, false, true, true, false, true) == R_CLIENT);   // still connected: it leaves first
  CHECK(radio(eth::P_ETH_FIRST, false, true, false, false, false) == R_CLIENT);   // no address on Ethernet: never parked
  CHECK(radio(eth::P_ETH_FIRST, false, false, true, false, false) == R_CLIENT);   // no W5500 running
  CHECK(radio(eth::P_WIFI, false, true, true, false, false) == R_CLIENT);       // "wifi": the station always
  CHECK(radio(eth::P_ETH_FIRST, true, true, true, false, false) == R_SNIFF_HOP);   // the sniffer takes it back
  CHECK_STR(radioName(R_PARKED), "parked");
  CHECK_STR(radioName(R_SNIFF_WAIT), "sniffer_wait");
  // (1.3.0, RAM) the sniffer refused when internal RAM is short, whatever else would allow it
  {
    wifimode::Facts e{true, true, false, false, eth::P_ETH_FIRST};
    CHECK(e.ramShortBy == 0);
    CHECK(wifimode::plan(wifimode::M_SNIFFER, e, &p, &sn) == nullptr && sn);
    e.ramShortBy = 4096;
    CHECK(wifimode::plan(wifimode::M_SNIFFER, e, &p, &sn) == wifimode::RAM_SHORT);
    CHECK(wifimode::plan(wifimode::M_CLIENT, e, &p, &sn) == nullptr);   // only the sniffer needs it
    CHECK(wifimode::plan(wifimode::M_OFF, e, &p, &sn) == nullptr);
  }
  char c[80];
  chip(R_OFF, 1, 13, 13, 0, 1, c, sizeof c);
  CHECK_STR(c, "Wi-Fi off (Ethernet only)");
  chip(R_PARKED, 1, 13, 13, 0, 1, c, sizeof c);
  CHECK_STR(c, "Client \xE2\x80\x94 radio idle (Ethernet carries the network)");
  chip(R_SNIFF_HOP, 1, 13, 13, 0, 4, c, sizeof c);
  CHECK_STR(c, "Sniffer \xE2\x80\x94 hopping 1-13");
  chip(R_SNIFF_HOP, 1, 11, 3, 0, 6, c, sizeof c);
  CHECK_STR(c, "Sniffer \xE2\x80\x94 hopping 3 channels");
  chip(R_SNIFF_HOP, 1, 13, 13, 6, 6, c, sizeof c);
  CHECK_STR(c, "Sniffer \xE2\x80\x94 channel 6");
  chip(R_SNIFF_SAME, 0, 0, 0, 0, 11, c, sizeof c);
  CHECK(strstr(c, "same channel 11") != nullptr);
  // BLE: with Wi-Fi off the scanner may have the radio; while the sniffer listens it shares it
  CHECK(bleduty::choose(true, true, false, true, false).pct == 100);
  bleduty::Duty d = bleduty::choose(true, true, false, false, true);
  CHECK(d.pct == 40 && strcmp(d.why, "wifi sniffer") == 0);
  CHECK(bleduty::choose(true, true, false, true, true).pct == 100);              // off wins (no sniffer then)
}

// ---- frames ---------------------------------------------------------------------------------------------------

static void testHeaders() {
  printf("802.11 headers: lengths, DS bits, the capture and keep lengths, EAPOL\n");
  Header h;
  Bytes d = data(true, true, STA1, AP1, 0x0800, 40);
  CHECK(parseHeader(d.data(), d.size(), &h) && h.type == T_DATA && h.qos && h.len == 26 && h.toDs && !h.fromDs);
  CHECK(h.duration == 44);
  const uint8_t *sta, *ap;
  CHECK(stationOf(h, &sta, &ap) && memcmp(sta, STA1, 6) == 0 && memcmp(ap, AP1, 6) == 0);
  CHECK(memcmp(bssidOf(h), AP1, 6) == 0);
  CHECK(captureLen(d.data(), d.size()) == 26 + LLC_LEN);           // never the payload
  CHECK(keepLen(d.data(), d.size(), 512) == 26);                    // the header only
  CHECK(!isEapol(d.data(), d.size()));
  Bytes e = data(false, false, STA1, AP1, 0x888E, 95);              // EAPOL key frame from the AP
  CHECK(isEapol(e.data(), e.size()) && keepLen(e.data(), e.size(), 512) == 24);
  CHECK(parseHeader(e.data(), e.size(), &h) && stationOf(h, &sta, &ap) && memcmp(sta, STA1, 6) == 0);
  Bytes enc = data(true, false, STA1, AP1, 0x888E, 10, true);       // protected: not readable, not EAPOL
  CHECK(!isEapol(enc.data(), enc.size()));
  // control frames
  Bytes ack = {0xD4, 0x00, 0x00, 0x00, 1, 2, 3, 4, 5, 6};
  CHECK(parseHeader(ack.data(), ack.size(), &h) && h.type == T_CTRL && h.subtype == CT_ACK && h.len == 10 && !h.a2);
  Bytes rts = {0xB4, 0x00, 0x10, 0x01};
  mac(rts, AP1); mac(rts, STA1);
  CHECK(parseHeader(rts.data(), rts.size(), &h) && h.subtype == CT_RTS && h.len == 16 && memcmp(h.a2, STA1, 6) == 0);
  CHECK(captureLen(rts.data(), rts.size()) == 16 && keepLen(rts.data(), rts.size(), 512) == 16);
  // too short
  CHECK(!parseHeader(d.data(), 20, &h) && headerLen(d.data(), 9) == 0);
  // a management frame is captured up to MGMT_CAP and kept whole
  BOpt o;
  o.ht = true;
  Bytes b = beacon(AP1, o);
  CHECK(captureLen(b.data(), b.size()) == b.size() && keepLen(b.data(), b.size(), 512) == b.size());
  Bytes big(900, 0);
  big[0] = 0x80;
  CHECK(captureLen(big.data(), big.size()) == MGMT_CAP && keepLen(big.data(), big.size(), 300) == 300);
  // 4-address (WDS) data: 30 bytes, no station
  Bytes w;
  u16(w, (uint16_t)((2 << 2) | 0x0300));
  u16(w, 0);
  mac(w, AP1); mac(w, AP2); mac(w, STA1); u16(w, 0); mac(w, STA2);
  CHECK(parseHeader(w.data(), w.size(), &h) && h.len == 30 && h.a4 && !stationOf(h, &sta, &ap) && !bssidOf(h));
}

static void testBeacons() {
  printf("beacons and probe responses: security, PMF, HT/VHT/HE, hidden, country, BSS Load\n");
  ApInfo a;
  BOpt o;
  CHECK(parseBeacon(beacon(AP1, o).data(), beacon(AP1, o).size(), &a));
  CHECK_STR(a.ssid, "Home");
  CHECK(a.sec == SEC_OPEN && a.channel == 6 && a.beaconInt == 100 && !a.hidden && a.width == 20 && a.stations == -1);
  o.privacy = true;
  Bytes b = beacon(AP1, o);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.sec == SEC_WEP);
  o.privacy = false;
  o.wpa1 = true;
  b = beacon(AP1, o);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.sec == SEC_WPA);
  o.wpa1 = false;
  o.rsnIe = rsn({2}, 0x0000);
  b = beacon(AP1, o);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.sec == SEC_WPA2 && !a.pmfCapable && !a.pmfRequired && !a.enterprise);
  o.rsnIe = rsn({2, 8}, 0x0080);   // WPA2/WPA3 transition, PMF capable
  b = beacon(AP1, o);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.sec == SEC_WPA2_WPA3 && a.pmfCapable && !a.pmfRequired);
  o.rsnIe = rsn({8}, 0x00C0);      // WPA3-SAE, PMF required
  b = beacon(AP1, o);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.sec == SEC_WPA3 && a.pmfRequired);
  o.rsnIe = rsn({18}, 0x00C0);     // OWE
  b = beacon(AP1, o);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.sec == SEC_OWE);
  o.rsnIe = rsn({1}, 0x0000);      // WPA2-Enterprise
  b = beacon(AP1, o);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.sec == SEC_WPA2 && a.enterprise);
  o.rsnIe = rsn({12}, 0x00C0);     // WPA3-Enterprise 192-bit
  b = beacon(AP1, o);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.sec == SEC_WPA3 && a.enterprise);
  CHECK(secRank(SEC_OPEN) < secRank(SEC_WPA2) && secRank(SEC_WPA2) < secRank(SEC_WPA3) && secRank(SEC_WEP) < secRank(SEC_WPA));
  CHECK_STR(secName(SEC_WPA2_WPA3), "WPA2/WPA3");
  // capabilities
  o.rsnIe = rsn({2}, 0);
  o.ht = true;
  o.ht40 = true;
  o.country = true;
  o.bssLoad = true;
  b = beacon(AP1, o);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.ht && a.width == 40 && a.streams == 2 && !a.vht && !a.he);
  CHECK_STR(a.country, "CZ");
  CHECK(a.stations == 7 && a.chanUtil == 50);
  o.ht40 = false;
  o.vht = true;
  o.he = true;
  b = beacon(AP1, o);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.vht && a.he && a.width == 80);
  // hidden: an empty SSID and one of zero bytes
  BOpt hd;
  hd.ssidLen = 0;
  b = beacon(AP2, hd);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.hidden && a.ssid[0] == 0);
  hd.ssidLen = 7;
  b = beacon(AP2, hd);
  CHECK(parseBeacon(b.data(), b.size(), &a) && a.hidden && a.ssidLen == 7);
  // a probe response, and a truncated beacon (an IE running past the end is ignored)
  BOpt pr;
  pr.sub = ST_PROBE_RESP;
  pr.ssid = "Attic";
  b = beacon(AP2, pr);
  CHECK(parseBeacon(b.data(), b.size(), &a));
  CHECK_STR(a.ssid, "Attic");
  b = beacon(AP1, o);
  CHECK(parseBeacon(b.data(), b.size() - 3, &a));
  CHECK(!parseBeacon(b.data(), 30, &a));
  Bytes pq = probeReq(STA2, "Cafe Wi-Fi");
  CHECK(!parseBeacon(pq.data(), pq.size(), &a));
  // probe requests
  char s[33];
  bool wild;
  CHECK(parseProbeReq(pq.data(), pq.size(), s, &wild) && !wild);
  CHECK_STR(s, "Cafe Wi-Fi");
  Bytes any = probeReq(STA2, "");
  CHECK(parseProbeReq(any.data(), any.size(), s, &wild) && wild);
  // non-printable SSID bytes are shown as '?'
  Bytes odd = probeReq(STA2, "a\x01" "b");
  CHECK(parseProbeReq(odd.data(), odd.size(), s, &wild));
  CHECK_STR(s, "a?b");
  // deauthentication / disassociation reasons
  Bytes de = deauth(ST_DEAUTH, BC, AP1, AP1, 7);
  CHECK(reasonCode(de.data(), de.size()) == 7);
  Bytes di = deauth(ST_DISASSOC, STA1, AP1, AP1, 8);
  CHECK(reasonCode(di.data(), di.size()) == 8 && reasonCode(pq.data(), pq.size()) == 0);
}

static void testAddresses() {
  printf("addresses: the OUI table, randomised (locally administered) addresses, parsing\n");
  CHECK_STR(vendorOf(AP1), "AVM (FRITZ!)");
  CHECK_STR(vendorOf(STA1), "Apple");
  const uint8_t esp[6] = {0x24, 0x0A, 0xC4, 0, 0, 1};
  CHECK_STR(vendorOf(esp), "Espressif");
  CHECK(vendorOf(STA2) == nullptr && isRandomised(STA2) && !isRandomised(STA1));
  CHECK(!isRandomised(BC) && isMulticast(BC) && isBroadcast(BC));
  const uint8_t unk[6] = {0x00, 0x00, 0x01, 1, 2, 3};
  CHECK(vendorOf(unk) == nullptr);
  // the table: no OUI twice, none locally administered or multicast
  CHECK(vendorCount() > 150);
  bool dup = false, bad = false;
  for (size_t i = 0; i < vendorCount(); i++) {
    uint8_t a[3], b[3];
    vendorOui(i, a);
    if (a[0] & 3) bad = true;
    for (size_t j = i + 1; j < vendorCount(); j++) {
      vendorOui(j, b);
      if (memcmp(a, b, 3) == 0) dup = true;
    }
  }
  CHECK(!dup && !bad);
  uint8_t m[6];
  CHECK(parseMac("3c:a6:2f:11:22:33", m) && memcmp(m, AP1, 6) == 0);
  CHECK(parseMac("3C-A6-2F-11-22-33", m) && parseMac("3ca62f112233", m) && memcmp(m, AP1, 6) == 0);
  CHECK(!parseMac("3c:a6:2f:11:22", m) && !parseMac("3c:a6:2f:11:22:33:44", m) && !parseMac("zz:a6:2f:11:22:33", m));
  CHECK(!parseMac("3:ca6:2f:11:22:33", m) && !parseMac(nullptr, m));
  char s[18];
  macStr(AP1, s);
  CHECK_STR(s, "3C:A6:2F:11:22:33");
}

static void testAirtime() {
  printf("air time: DSSS, OFDM, HT; channel utilisation\n");
  // 1 Mbit/s, long preamble: 192 us + 8 us per byte
  CHECK(airtimeUs(100, 0, 0, 0, false, false) == 192 + 800);
  // (1.7.0) HE (Wi-Fi 6, an ESP32-C5): 86 Mbit/s and a 44 us preamble, whatever MCS field it carries
  CHECK(airtimeUs(1500, 4, 0, 0, false, false) == 44 + (uint32_t)(((uint64_t)(8 * 1500 + 22) * 1000 + 85999) / 86000));
  CHECK(airtimeUs(1500, 4, 0, 0, false, false) < airtimeUs(1500, 3, 0, 0, false, false));   // not HT/VHT MCS 0
  CHECK(airtimeUs(100, 0, 5, 0, false, false) == 96 + 400);          // 2 Mbit/s short preamble
  // 6 Mbit/s OFDM, 100 bytes: 20 + 4 * ceil((16 + 800 + 6) / 24) = 20 + 4 * 35
  CHECK(airtimeUs(100, 0, 11, 0, false, false) == 160);
  CHECK(airtimeUs(1500, 0, 12, 0, false, false) < airtimeUs(1500, 0, 11, 0, false, false));   // 54 < 6 Mbit/s
  CHECK(legacyKbps(12) == 54000 && legacyKbps(4) == 0 && legacyKbps(99) == 0);
  // HT MCS 7 at 20 MHz: 65 Mbit/s; MCS 15 (2 streams) about twice as fast; 40 MHz and SGI faster still
  uint32_t m7 = airtimeUs(1500, 1, 0, 7, false, false), m15 = airtimeUs(1500, 1, 0, 15, false, false);
  CHECK(m7 > 36 + 180 && m7 < 36 + 190);
  CHECK(m15 < m7 && airtimeUs(1500, 1, 0, 7, true, false) < m7 && airtimeUs(1500, 1, 0, 7, false, true) < m7);
  // the database: 10 frames of 160 us on channel 6 in 100 ms of listening = 1.6 %
  Ap aps[4];
  Station st[4];
  Db db;
  Config c;
  db.init(aps, 4, st, 4, c);
  Bytes ack = {0xD4, 0x00, 0x00, 0x00, 1, 2, 3, 4, 5, 6};
  for (int i = 0; i < 10; i++) db.onFrame(meta(10 * i, 6, -50, 96), ack.data(), ack.size(), 1, 0);   // 96 + 4 FCS = 100 bytes
  db.onListen(6, 100000);
  db.tick(1);
  CHECK(fabs(db.channel(6).util - 1.6f) < 0.01f);
  CHECK(fabs(db.channel(6).fps - 100.0f) < 0.5f);
  CHECK(db.busiest(13) == 6);
  CHECK(fabs(db.noise(6) + 95.0f) < 0.01f && db.noise(5) == 0);
  // busy beyond the listen time is capped at 100 %
  for (int i = 0; i < 2000; i++) db.onFrame(meta(200, 1, -50, 1496), ack.data(), ack.size(), 2, 0);
  db.onListen(1, 100000);
  db.tick(2);
  CHECK(db.channel(1).util == 100.0f);
  // the recommendation: 1 and 6 loaded, 11 quiet
  CHECK(db.recommend(13) == 11 || db.recommend(13) == 13);
  CHECK(db.recommend(11) == 11);
  CHECK(db.overlapLoad(1, 13) > db.overlapLoad(11, 13));
}

// the channel byte sits in the padding: a station is no bigger than before (128-384 of them in PSRAM)
static_assert(sizeof(Station) == 176, "Station grew");

static void testTables() {
  printf("the tables: access points, stations, probes, clients, hidden revealed, eviction\n");
  Ap aps[3];
  Station st[3];
  Db db;
  Config c;
  db.init(aps, 3, st, 3, c);
  db.started(1);
  BOpt o;
  o.rsnIe = rsn({2}, 0);
  Bytes b = beacon(AP1, o);
  db.onFrame(meta(0, 6, -60, (uint16_t)b.size()), b.data(), b.size(), 1, 0);
  db.onFrame(meta(100, 6, -40, (uint16_t)b.size()), b.data(), b.size(), 2, 0);
  const Ap* a = db.findAp(AP1);
  CHECK(a && a->beacons == 2 && a->rssiMin == -60 && a->rssiMax == -40 && a->rssi16 > -60 * 16 && a->rssi16 < -40 * 16);
  CHECK(a->info.sec == SEC_WPA2 && a->firstS == 1 && a->lastS == 2);
  // a hidden network, then named by a probe response
  BOpt hd;
  hd.ssidLen = 0;
  b = beacon(AP2, hd);
  db.onFrame(meta(200, 11, -70, (uint16_t)b.size()), b.data(), b.size(), 3, 0);
  CHECK(db.findAp(AP2)->info.hidden && !db.findAp(AP2)->revealed);
  BOpt pr;
  pr.sub = ST_PROBE_RESP;
  pr.ssid = "Attic";
  pr.ch = 11;
  b = beacon(AP2, pr);
  db.onFrame(meta(300, 11, -70, (uint16_t)b.size()), b.data(), b.size(), 3, 0);
  CHECK(db.findAp(AP2)->revealed && strcmp(db.findAp(AP2)->info.ssid, "Attic") == 0 && db.findAp(AP2)->info.hidden);
  b = beacon(AP2, hd);   // its next beacon hides it again: the name stays known
  db.onFrame(meta(400, 11, -70, (uint16_t)b.size()), b.data(), b.size(), 4, 0);
  CHECK(strcmp(db.findAp(AP2)->info.ssid, "Attic") == 0);
  // a station: probe requests (their SSIDs, at most 4 kept, no duplicates), then data to AP1
  const char* nets[] = {"Cafe", "Office", "Cafe", "Train", "Hotel", "Gym"};
  for (const char* n : nets) {
    Bytes p = probeReq(STA2, n);
    db.onFrame(meta(500, 6, -55, (uint16_t)p.size()), p.data(), p.size(), 5, 0);
  }
  const Station* s = db.findStation(STA2);
  CHECK(s && s->nProbes == 5 && s->frames == 6);
  bool cafe = false;
  for (size_t i = 0; i < PROBES_PER_STA; i++) cafe = cafe || strcmp(s->probes[i], "Gym") == 0;
  CHECK(cafe);
  Bytes d = data(true, true, STA1, AP1, 0x0800, 0);
  db.onFrame(meta(600, 6, -52, 1200), d.data(), captureLen(d.data(), d.size()), 6, 0);
  s = db.findStation(STA1);
  CHECK(s && memcmp(s->bssid, AP1, 6) == 0 && s->bytes == 1200 && s->rssiLast == -52);
  // (the tracked-devices picker) the channel each station was last heard on: probes on 6, then data on 11
  CHECK(s->ch == 6 && db.findStation(STA2)->ch == 6);
  d = data(true, true, STA1, AP1, 0x0800, 0);
  db.onFrame(meta(650, 11, -52, 1200), d.data(), captureLen(d.data(), d.size()), 6, 0);
  CHECK(db.findStation(STA1)->ch == 11 && db.findStation(STA2)->ch == 6);
  db.onFrame(meta(660, 0, -52, 1200), d.data(), captureLen(d.data(), d.size()), 6, 0);   // channel unknown: kept
  CHECK(db.findStation(STA1)->ch == 11);
  db.tick(7);
  CHECK(db.findAp(AP1)->clients == 1);
  // what ZIGMon may get: counts always, addresses and probe SSIDs only when shared
  char macs[200], probes[200];
  size_t rnd = 9;
  CHECK(db.stationSummary(false, &rnd, macs, sizeof macs, probes, sizeof probes) == 2 && rnd == 1);
  CHECK(macs[0] == 0 && probes[0] == 0);
  CHECK(db.stationSummary(true, &rnd, macs, sizeof macs, probes, sizeof probes) == 2);
  CHECK(strstr(macs, "A4:5E:60:01:02:03") && strstr(macs, "DA:01:02:03:04:05") && strstr(probes, "Gym") && strstr(probes, "Office"));
  const char* tr = strstr(probes, "Train");
  CHECK(tr && !strstr(tr + 1, "Train"));   // once
  char tiny[20];
  CHECK(db.stationSummary(true, &rnd, tiny, sizeof tiny, probes, 8) == 2 && strlen(tiny) <= 17 && strlen(probes) < 8);
  CHECK(db.findStation(AP1) == nullptr);   // an AP is not a station
  // full: the station heard longest ago makes room
  const uint8_t S3[6] = {0x00, 0x16, 0x32, 9, 9, 9};
  Bytes p3 = probeReq(S3, "X");
  db.onFrame(meta(700, 6, -55, (uint16_t)p3.size()), p3.data(), p3.size(), 8, 0);
  CHECK(db.stationCount() == 3);
  const uint8_t S4[6] = {0x00, 0x16, 0x32, 9, 9, 8};
  Bytes p4 = probeReq(S4, "Y");
  db.onFrame(meta(800, 6, -55, (uint16_t)p4.size()), p4.data(), p4.size(), 9, 0);
  CHECK(db.stationCount() == 3 && db.findStation(STA2) == nullptr && db.stasEvicted() == 1);
  // broadcast and multicast are never stations
  CHECK(db.findStation(BC) == nullptr);
  db.clear();
  CHECK(db.apCount() == 0 && db.stationCount() == 0);
}

static void testHopper() {
  printf("the hop scheduler: the list, the dwell, a fixed channel; channel lists; the region\n");
  uint8_t ch[MAX_CH];
  size_t n = parseChannels("1,6,11", 13, ch);
  CHECK(n == 3 && ch[0] == 1 && ch[1] == 6 && ch[2] == 11);
  CHECK(parseChannels("1-13", 13, ch) == 13 && parseChannels("1-14", 13, ch) == 0 && parseChannels("14", 14, ch) == 1);
  CHECK(parseChannels("11, 1 ,6,6", 13, ch) == 3 && ch[0] == 1);
  CHECK(parseChannels("x", 13, ch) == 0 && parseChannels("0", 13, ch) == 0 && parseChannels("", 13, ch) == 0);
  CHECK(maxChannelFor("JP") == 14 && maxChannelFor("US") == 11 && maxChannelFor("CZ") == 13 && maxChannelFor("") == 13);
  Hopper h;
  n = parseChannels("1,6,11", 13, ch);
  h.configure(ch, n, 200, 0);
  uint8_t next = 0;
  CHECK(h.due(1000, &next) && next == 1 && h.hopping());       // the first call: go there now
  CHECK(!h.due(1100, &next));
  CHECK(h.due(1200, &next) && next == 6);
  CHECK(!h.due(1399, &next) && h.due(1400, &next) && next == 11);
  CHECK(h.due(1600, &next) && next == 1 && h.current() == 1);
  h.configure(ch, n, 10, 0);
  CHECK(h.dwellMs() == 50);                                     // at least 50 ms
  h.configure(ch, n, 200, 6);
  CHECK(h.due(0, &next) && next == 6 && !h.hopping() && !h.due(5000, &next));
  h.configure(ch, 1, 200, 0);
  CHECK(h.due(0, &next) && next == 1 && !h.due(9000, &next));   // one channel: no hopping
}

static void testDetectors() {
  printf("the security monitor: deauth / disassoc floods, beacon flood, evil twin, new AP, probe flood, EAPOL, limits\n");
  Ap aps[64];
  Station st[16];
  Db db;
  Config c;
  c.deauthThreshold = 10;
  c.beaconFlood = 20;
  c.probeFlood = 30;
  c.holdS = 60;
  c.learnS = 100;
  c.maxOutPerMin = 3;
  strcpy(c.watch[0], "Home");
  db.init(aps, 64, st, 16, c);
  db.started(1);
  // 9 deauths in 10 s: nothing; the 10th: an alert; more in the same hold: none
  Bytes de = deauth(ST_DEAUTH, BC, AP1, AP1, 7);
  for (int i = 0; i < 9; i++) db.onFrame(meta(1000 + i * 100, 6, -50, 26), de.data(), de.size(), 2, 1795867385);
  CHECK(db.alertCount() == 0);
  db.onFrame(meta(2000, 6, -50, 26), de.data(), de.size(), 2, 1795867385);
  CHECK(db.alertCount() == 1 && db.alert(0)->kind == A_DEAUTH && db.alert(0)->count == 10);
  CHECK(memcmp(db.alert(0)->mac, AP1, 6) == 0 && isBroadcast(db.alert(0)->target) && db.alert(0)->at == 1795867385);
  for (int i = 0; i < 30; i++) db.onFrame(meta(2100 + i, 6, -50, 26), de.data(), de.size(), 2, 0);
  CHECK(db.alertCount() == 1);
  // slower than the threshold (the window restarts): never
  Db slow;
  slow.init(aps, 64, st, 16, c);
  for (int i = 0; i < 40; i++) slow.onFrame(meta(i * 1200, 6, -50, 26), de.data(), de.size(), 2, 0);
  CHECK(slow.alertCount() == 0);
  // after the hold, again
  for (int i = 0; i < 10; i++) db.onFrame(meta(70000 + i, 6, -50, 26), de.data(), de.size(), 80, 0);
  CHECK(db.alertCount() == 2 && db.alertsOf(A_DEAUTH) == 2);
  // a disassociation flood at a single station
  Bytes di = deauth(ST_DISASSOC, STA1, AP2, AP2, 8);
  for (int i = 0; i < 10; i++) db.onFrame(meta(80000 + i, 6, -50, 26), di.data(), di.size(), 81, 0);
  CHECK(db.alert(0)->kind == A_DISASSOC && memcmp(db.alert(0)->target, STA1, 6) == 0);
  char t[200];
  alertText(*db.alert(0), t, sizeof t);
  CHECK(strstr(t, "Disassociation flood: 10 frames in 10 s from 02:11:22:33:44:55 to A4:5E:60:01:02:03") != nullptr);
  // spoofed from many addresses: 3x the threshold all together
  Db many;
  many.init(aps, 64, st, 16, c);
  for (int i = 0; i < 30; i++) {
    uint8_t src[6] = {0x02, 0, 0, 0, (uint8_t)(i >> 8), (uint8_t)i};
    Bytes x = deauth(ST_DEAUTH, BC, src, src, 7);
    many.onFrame(meta(1000 + i, 1, -50, 26), x.data(), x.size(), 2, 0);
  }
  CHECK(many.alertCount() == 1 && many.alert(0)->count == 30);
  alertText(*many.alert(0), t, sizeof t);
  CHECK(strstr(t, "from many addresses to every station") != nullptr);
  // the evil twin: during the learn period "Home" on AP1 is learned (trusted), after it "Home" on AP2 alerts
  BOpt home;
  home.rsnIe = rsn({8}, 0x00C0);   // WPA3, PMF required
  Bytes b = beacon(AP1, home);
  db.onFrame(meta(90000, 6, -50, (uint16_t)b.size()), b.data(), b.size(), 82, 0);
  CHECK(db.findAp(AP1)->trusted && db.trusted(AP1));   // 81 s after the start: still learning
  size_t before = db.alertCount();
  BOpt twin;
  twin.rsnIe = rsn({8}, 0x00C0);
  twin.ch = 11;
  Bytes tb = beacon(AP2, twin);
  db.onFrame(meta(91000, 11, -50, (uint16_t)tb.size()), tb.data(), tb.size(), 200, 0);
  CHECK(db.alertCount() == before + 1 && db.alert(0)->kind == A_EVIL_TWIN && db.alert(0)->channel == 11);
  CHECK(strcmp(db.alert(0)->ssid, "Home") == 0 && !db.findAp(AP2)->trusted);
  db.onFrame(meta(92000, 11, -50, (uint16_t)tb.size()), tb.data(), tb.size(), 201, 0);
  CHECK(db.alertCount() == before + 1);   // held
  // an open twin: weaker security (crit)
  const uint8_t AP3[6] = {0x00, 0x14, 0x6C, 7, 7, 7};
  BOpt open;
  Bytes ob = beacon(AP3, open);
  db.onFrame(meta(93000, 1, -40, (uint16_t)ob.size()), ob.data(), ob.size(), 202, 0);
  CHECK(db.alert(0)->kind == A_WEAK_TWIN && db.alert(0)->sec == SEC_OPEN && strcmp(alertLevel(A_WEAK_TWIN), "crit") == 0);
  // a twin without the PMF the network requires: weaker too
  const uint8_t AP4[6] = {0x00, 0x14, 0x6C, 7, 7, 8};
  BOpt nopmf;
  nopmf.rsnIe = rsn({8}, 0x0080);
  Bytes nb = beacon(AP4, nopmf);
  db.onFrame(meta(94000, 1, -40, (uint16_t)nb.size()), nb.data(), nb.size(), 203, 0);
  CHECK(db.alert(0)->kind == A_WEAK_TWIN);
  // a configured trusted BSSID: no alert, and nothing learned any more
  Config c2 = c;
  memcpy(c2.trust[0], AP2, 6);
  c2.nTrust = 1;
  db.setConfig(c2);
  CHECK(db.findAp(AP2)->trusted);
  before = db.alertCount();
  db.onFrame(meta(95000, 11, -50, (uint16_t)tb.size()), tb.data(), tb.size(), 400, 0);
  CHECK(db.alertCount() == before);
  // other SSIDs never alert as twins
  BOpt other;
  other.ssid = "Neighbour";
  const uint8_t AP5[6] = {0x00, 0x14, 0x6C, 7, 7, 9};
  Bytes ot = beacon(AP5, other);
  db.onFrame(meta(96000, 6, -50, (uint16_t)ot.size()), ot.data(), ot.size(), 401, 0);
  CHECK(db.alertCount() == before);
  // a beacon flood: 20 new BSSIDs within 10 s
  Db fl;
  Config cf = c;
  fl.init(aps, 64, st, 16, cf);
  for (int i = 0; i < 25; i++) {
    uint8_t bs[6] = {0x02, 0xBE, 0xAC, 0, 0, (uint8_t)i};
    BOpt r;
    r.ssid = "FREE";
    Bytes fb = beacon(bs, r);
    fl.onFrame(meta(1000 + i * 10, 1, -60, (uint16_t)fb.size()), fb.data(), fb.size(), 2, 0);
  }
  CHECK(fl.alertsOf(A_BEACON_FLOOD) == 1 && fl.alert(0)->count == 20);
  // a probe flood from one address
  for (int i = 0; i < 30; i++) {
    Bytes p = probeReq(STA2, "x");
    fl.onFrame(meta(5000 + i, 1, -60, (uint16_t)p.size()), p.data(), p.size(), 3, 0);
  }
  CHECK(fl.alertsOf(A_PROBE_FLOOD) == 1);
  // a new AP on a watched channel, after the learn period only
  Db nw;
  Config cn = c;
  cn.channelMask = 1u << 6;
  nw.init(aps, 64, st, 16, cn);
  nw.started(1);
  Bytes n1 = beacon(AP5, other);
  nw.onFrame(meta(1000, 6, -60, (uint16_t)n1.size()), n1.data(), n1.size(), 50, 0);
  CHECK(nw.alertsOf(A_NEW_AP) == 0);
  const uint8_t AP6[6] = {0x00, 0x14, 0x6C, 1, 1, 1};
  Bytes n2 = beacon(AP6, other);
  nw.onFrame(meta(2000, 6, -60, (uint16_t)n2.size()), n2.data(), n2.size(), 200, 0);
  CHECK(nw.alertsOf(A_NEW_AP) == 1);
  BOpt on11 = other;
  on11.ch = 11;
  const uint8_t AP7[6] = {0x00, 0x14, 0x6C, 1, 1, 2};
  Bytes n3 = beacon(AP7, on11);
  nw.onFrame(meta(3000, 11, -60, (uint16_t)n3.size()), n3.data(), n3.size(), 201, 0);
  CHECK(nw.alertsOf(A_NEW_AP) == 1);   // channel 11 is not watched
  // EAPOL: counted, an info alert once per hold per BSSID, never to ZIGMon
  Bytes e = data(false, false, STA1, AP1, 0x888E, 95);
  for (int i = 0; i < 4; i++) nw.onFrame(meta(4000 + i, 6, -60, (uint16_t)e.size()), e.data(), captureLen(e.data(), e.size()), 202, 0);
  CHECK(nw.eapolSeen() == 4 && nw.alertsOf(A_EAPOL) == 1 && strcmp(alertLevel(A_EAPOL), "info") == 0);
  Alert out;
  int sent = 0;
  while (nw.takeOutgoing(300, &out)) { sent++; CHECK(out.kind != A_EAPOL); }
  CHECK(sent == 0);   // new_ap and eapol are info
  // the outgoing limit: 3 a minute, the rest waits for the next minute (oldest first)
  sent = 0;
  size_t queued = db.alertCount();
  while (db.takeOutgoing(500, &out)) sent++;
  CHECK(sent == 3 && db.outDropped() == 0);
  CHECK(!db.takeOutgoing(520, &out));
  Bytes de2 = deauth(ST_DEAUTH, BC, AP6, AP6, 7);
  for (int i = 0; i < 10; i++) db.onFrame(meta(200000 + i, 6, -50, 26), de2.data(), de2.size(), 530, 0);
  CHECK(!db.takeOutgoing(530, &out));   // still the same minute
  sent = 0;
  uint8_t lastKind = 0;
  while (db.takeOutgoing(561, &out)) { sent++; lastKind = out.kind; }
  CHECK(sent == 3);
  while (db.takeOutgoing(622, &out)) { sent++; lastKind = out.kind; }
  CHECK(sent == (int)queued - 3 + 1 && lastKind == A_DEAUTH);
  // more than the ring holds before they go out: the overwritten ones are counted as lost
  Db lots;
  lots.init(aps, 64, st, 16, c);
  for (int i = 0; i < 40; i++) {
    uint8_t src[6] = {0x00, 0x14, 0x6C, 0, 0, (uint8_t)i};
    Bytes x = deauth(ST_DEAUTH, BC, src, src, 7);
    for (int k = 0; k < 10; k++) lots.onFrame(meta(1000 + k, 1, -50, 26), x.data(), x.size(), 2, 0);
  }
  CHECK(lots.alertCount() == MAX_ALERTS && lots.takeOutgoing(10, &out) && lots.outDropped() >= 40 - MAX_ALERTS);
  CHECK(strcmp(alertName(A_EVIL_TWIN), "evil_twin") == 0 && strcmp(alertName(A_DEAUTH), "deauth_flood") == 0);
}

static void testPresence() {
  printf("presence by Wi-Fi: here when heard, away after awayS, changes reported once\n");
  Ap aps[4];
  Station st[4];
  Db db;
  Config c;
  db.init(aps, 4, st, 4, c);
  Track t[1] = {};
  strcpy(t[0].id, "tv");
  strcpy(t[0].name, "TV");
  memcpy(t[0].mac, STA1, 6);
  t[0].awayS = 120;
  CHECK(db.setTracks(t, 1) && db.track(0) && !db.track(0)->here && !db.track(1));
  Bytes d = data(true, false, STA1, AP1, 0x0800, 0);
  db.onFrame(meta(0, 6, -61, 100), d.data(), captureLen(d.data(), d.size()), 10, 0);
  CHECK(db.track(0)->here && db.track(0)->rssi == -61 && db.takeChangedTrack() == 0 && db.takeChangedTrack() == -1);
  db.tick(100);
  CHECK(db.track(0)->here);
  db.tick(131);
  CHECK(!db.track(0)->here && db.takeChangedTrack() == 0);
  // setTracks keeps the state of a MAC already tracked
  db.onFrame(meta(0, 6, -61, 100), d.data(), captureLen(d.data(), d.size()), 140, 0);
  db.takeChangedTrack();
  CHECK(db.setTracks(t, 1) && db.track(0)->here);
  Track many[MAX_TRACK + 1] = {};
  CHECK(!db.setTracks(many, MAX_TRACK + 1));
}

static void testQueue() {
  printf("the frame queue: FIFO, wrap-around, a full queue drops\n");
  static uint8_t buf[300];
  FrameQueue q;
  q.init(buf, sizeof buf);
  Meta m = meta(1, 6, -50, 10), o;
  uint8_t f[64], g[64];
  for (int i = 0; i < 64; i++) f[i] = (uint8_t)i;
  size_t pushed = 0, popped = 0;
  for (int round = 0; round < 50; round++) {
    m.ms = (uint32_t)round;
    size_t n = (size_t)(round % 7) * 9 + 1;
    if (q.push(m, f, n)) pushed++;
    if (round % 3 != 0) {
      size_t k = q.pop(&o, g, sizeof g);
      if (k) {
        popped++;
        CHECK(memcmp(g, f, k) == 0);
      }
    }
  }
  while (q.pop(&o, g, sizeof g)) popped++;
  CHECK(pushed == popped && pushed + q.dropped() == 50 && q.pushed() == pushed);
  // in order, across the wrap
  FrameQueue q2;
  q2.init(buf, sizeof buf);
  uint32_t want = 0;
  for (uint32_t i = 0; i < 200; i++) {
    m.ms = i;
    q2.push(m, f, 40);
    if (q2.pop(&o, g, sizeof g)) { CHECK(o.ms == want); want++; }
  }
  // nothing fits a queue without a buffer
  FrameQueue q3;
  q3.init(nullptr, 0);
  CHECK(!q3.push(m, f, 4) && q3.dropped() == 1 && q3.pop(&o, g, 8) == 0);
}

static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static void testPcap() {
  printf("pcap: the global and record headers, radiotap, read back, the ring, no payload ever\n");
  static uint8_t buf[2048];
  PcapRing r;
  r.init(buf, sizeof buf);
  BOpt o;
  o.rsnIe = rsn({2}, 0);
  Bytes b = beacon(AP1, o);
  Bytes e = data(false, true, STA1, AP1, 0x888E, 95);            // EAPOL with "key data"
  Bytes d = data(true, false, STA1, AP1, 0x0800, 300);           // a data frame with "user data"
  CHECK(r.append(meta(1, 6, -51, (uint16_t)b.size()), b.data(), b.size(), 1795867385, 250000));
  CHECK(r.append(meta(2, 6, -52, (uint16_t)e.size()), e.data(), e.size(), 1795867386, 0));
  CHECK(r.append(meta(3, 6, -53, (uint16_t)d.size()), d.data(), d.size(), 1795867387, 0));
  std::vector<uint8_t> file(r.size());
  CHECK(r.read(0, file.data(), file.size()) == file.size());
  CHECK(rd32(&file[0]) == PCAP_MAGIC && file[4] == 2 && file[6] == 4 && rd32(&file[20]) == LINKTYPE_RADIOTAP);
  CHECK(rd32(&file[16]) == RADIOTAP_LEN + PCAP_SNAP);
  // parse it back: three records
  size_t off = PCAP_GLOBAL, recs = 0;
  std::vector<size_t> incl, orig;
  while (off + PCAP_REC <= file.size()) {
    uint32_t il = rd32(&file[off + 8]), ol = rd32(&file[off + 12]);
    incl.push_back(il);
    orig.push_back(ol);
    const uint8_t* rt = &file[off + PCAP_REC];
    CHECK(rt[0] == 0 && rt[2] == RADIOTAP_LEN && (rd32(rt + 4) & 0x6A) == 0x6A);
    CHECK((rt[10] | rt[11] << 8) == 2437 && (int8_t)rt[15] == -95);
    if (recs == 0) CHECK(rd32(&file[off]) == 1795867385 && rd32(&file[off + 4]) == 250000 && (int8_t)rt[14] == -51);
    off += PCAP_REC + il;
    recs++;
  }
  CHECK(off == file.size() && recs == 3 && r.records() == 3);
  CHECK(incl[0] == RADIOTAP_LEN + b.size());                     // management: whole
  CHECK(incl[1] == RADIOTAP_LEN + 26 && orig[1] == RADIOTAP_LEN + e.size());   // EAPOL: the QoS header only
  CHECK(incl[2] == RADIOTAP_LEN + 24 && orig[2] == RADIOTAP_LEN + d.size());   // data: the header only
  // no byte of a payload anywhere in the file (they are all 0xC0 + i; the beacon has none of 0xC0..0xC9 runs)
  bool leak = false;
  for (size_t i = 0; i + 4 <= file.size(); i++)
    if (file[i] == 0xC0 && file[i + 1] == 0xC1 && file[i + 2] == 0xC2 && file[i + 3] == 0xC3) leak = true;
  CHECK(!leak);
  bool llc = false;   // nor the LLC/SNAP the callback copies to tell EAPOL
  for (size_t i = 0; i + 8 <= file.size(); i++)
    if (file[i] == 0xAA && file[i + 1] == 0xAA && file[i + 2] == 0x03 && file[i + 6] == 0x88 && file[i + 7] == 0x8E) llc = true;
  CHECK(!llc);
  // read in pieces gives the same bytes
  std::vector<uint8_t> pieces(file.size());
  for (size_t o2 = 0; o2 < file.size(); o2 += 7) r.read(o2, pieces.data() + o2, 7);
  CHECK(pieces == file && r.read(file.size(), pieces.data(), 4) == 0);
  // frozen: nothing appended; the oldest go when full
  r.freeze(true);
  CHECK(!r.append(meta(4, 6, -50, (uint16_t)b.size()), b.data(), b.size(), 0, 0) && r.records() == 3);
  r.freeze(false);
  for (int i = 0; i < 40; i++) r.append(meta(5, 1, -50, (uint16_t)b.size()), b.data(), b.size(), 1795867390 + i, 0);
  CHECK(r.size() <= PCAP_GLOBAL + sizeof buf && r.records() < 43 && r.appended() == 43);
  file.assign(r.size(), 0);
  r.read(0, file.data(), file.size());
  off = PCAP_GLOBAL;
  uint32_t lastT = 0;
  bool ordered = true;
  while (off + PCAP_REC <= file.size()) {
    uint32_t tt = rd32(&file[off]);
    if (tt < lastT) ordered = false;
    lastT = tt;
    off += PCAP_REC + rd32(&file[off + 8]);
  }
  CHECK(off == file.size() && ordered && lastT == 1795867429);
  // off: no buffer
  PcapRing none;
  none.init(nullptr, 0);
  CHECK(!none.enabled() && !none.append(meta(1, 1, -1, 30), b.data(), b.size(), 0, 0) && none.size() == PCAP_GLOBAL);
  uint8_t rt[RADIOTAP_LEN];
  Meta cck = meta(1, 14, -70, 10);
  cck.rate = 0;
  radiotap(cck, rt);
  CHECK((rt[10] | rt[11] << 8) == 2484 && (rt[12] | rt[13] << 8) == (0x0080 | 0x0020));
  CHECK(channelMhz(1) == 2412 && channelMhz(13) == 2472 && channelMhz(0) == 0);
}

// (PROTOCOL.md 18.5) Your network from ZIGMon (UniFi): the AP MAC family, the security words, the bounds, what an
// older or partial payload gives, and the security monitor's verdicts: your access point, an evil twin, a twin with
// weaker security. Every address is made up (02:00:5E:.. locally administered, documentation-style); every SSID too.
static void testOwnNet() {
  printf("your network from ZIGMon (UniFi): the AP MAC family, the bounds, own AP vs evil twin vs weaker security\n");
  const uint8_t APM[6] = {0x02, 0x00, 0x5E, 0x10, 0x20, 0x30};     // an own access point's MAC
  // the family: the locally administered variants of the first octet, the last octet's low nibble
  const uint8_t F1[6] = {0x06, 0x00, 0x5E, 0x10, 0x20, 0x30};
  const uint8_t F2[6] = {0x0E, 0x00, 0x5E, 0x10, 0x20, 0x31};
  const uint8_t F3[6] = {0x02, 0x00, 0x5E, 0x10, 0x20, 0x3F};
  const uint8_t N1[6] = {0x02, 0x00, 0x5E, 0x10, 0x20, 0x40};     // another high nibble at the end
  const uint8_t N2[6] = {0x02, 0x00, 0x5E, 0x10, 0x21, 0x30};     // another middle
  const uint8_t N3[6] = {0x12, 0x00, 0x5E, 0x10, 0x20, 0x30};     // another high nibble at the start
  const uint8_t N4[6] = {0x03, 0x00, 0x5E, 0x10, 0x20, 0x30};     // a group address
  CHECK(familyMatch(APM, APM) && familyMatch(APM, F1) && familyMatch(APM, F2) && familyMatch(APM, F3));
  CHECK(!familyMatch(APM, N1) && !familyMatch(APM, N2) && !familyMatch(APM, N3) && !familyMatch(APM, N4));
  // a globally administered AP MAC (the documentation OUI 00:00:5E): itself and its locally administered variants only
  const uint8_t G[6] = {0x00, 0x00, 0x5E, 0x00, 0x53, 0x10};
  const uint8_t GL[6] = {0x02, 0x00, 0x5E, 0x00, 0x53, 0x12};
  const uint8_t GX[6] = {0x01, 0x00, 0x5E, 0x00, 0x53, 0x10};
  const uint8_t GY[6] = {0x04, 0x00, 0x5E, 0x00, 0x53, 0x10};     // not locally administered, another first octet
  CHECK(familyMatch(G, GL) && !familyMatch(G, GX) && !familyMatch(G, GY));
  // the words the controller uses
  CHECK(secFromText("WPA2/WPA3") == SEC_WPA2_WPA3 && secFromText("WPA3") == SEC_WPA3 && secFromText("WPA2") == SEC_WPA2);
  CHECK(secFromText("WPA2 Enterprise") == SEC_WPA2 && secFromText("wpapsk") == SEC_WPA2 && secFromText("Open") == SEC_OPEN);
  CHECK(secFromText("WPA2_WPA3_PERSONAL") == SEC_WPA2_WPA3 && secFromText("") == OWN_SEC_UNKNOWN && secFromText("ZZZ") == OWN_SEC_UNKNOWN);
  CHECK(bandsFromText("2.4/5") == (BAND_24 | BAND_5) && bandsFromText("5") == BAND_5 && bandsFromText("2.4,5,6") == 7);
  CHECK(bandsFromText("both") == (BAND_24 | BAND_5) && bandsFromText("") == 0);
  CHECK(secFloor(SEC_WPA2_WPA3, true) == secRank(SEC_WPA2) && secFloor(SEC_WPA2_WPA3, false) == secRank(SEC_WPA2_WPA3));
  CHECK(secFloor(OWN_SEC_UNKNOWN, false) == 0xFF);

  // the bounds: 32 SSIDs, 64 access points, 256 BSSIDs and families together; the rest counted as dropped
  OwnNet* big = new OwnNet();
  big->start(1795867385, "unifi");
  for (int i = 0; i < 40; i++) {
    char n[32];
    snprintf(n, sizeof n, "Fake-Net-%d", i);
    big->addSsid(n, "WPA2", false, "2.4", false);
  }
  big->addSsid("Fake-Net-1", "Open", false, "", false);     // the same name again: one entry, the first kept
  big->addSsid("This SSID is far longer than 32 bytes", "WPA2", false, "", false);
  CHECK(big->ssidCount() == OWN_MAX_SSIDS && big->ssid(1)->sec == SEC_WPA2);
  uint8_t apIdx[70];
  for (int i = 0; i < 70; i++) {
    uint8_t m[6] = {0x02, 0x00, 0x5E, 0x01, (uint8_t)i, 0x00};
    apIdx[i] = big->addAp("Fake AP", m);
  }
  CHECK(big->apCount() == OWN_MAX_APS && apIdx[63] == 63 && apIdx[64] == OWN_NO_AP && big->dropped() == 8 + 1 + 6);
  for (int i = 0; i < 70; i++)
    for (int k = 0; k < 4; k++) {
      uint8_t b[6] = {0x06, 0x00, 0x5E, 0x01, (uint8_t)i, (uint8_t)(0x80 + k)};
      big->addBssid(b, apIdx[i]);
    }
  big->done();
  CHECK(big->bssidCount() == OWN_MAX_BSSIDS);
  CHECK(big->dropped() == 8 + 1 + 6 + (70 * 4 - (OWN_MAX_BSSIDS - OWN_MAX_APS)));
  const uint8_t lastB[6] = {0x06, 0x00, 0x5E, 0x01, 69, 0x83};      // an AP that did not fit: its BSSID neither
  CHECK(!big->match(lastB));
  delete big;

  // an older / partial payload: no security, no bands, no BSSIDs (the family only), no channels - it still works
  OwnNet* own = new OwnNet();
  own->start(0, nullptr);
  CHECK(!own->have() && strcmp(own->source(), "unifi") == 0);
  own->addSsid("Fake-Home", "", false, nullptr, false);
  uint8_t a0 = own->addAp("", APM);
  own->done();
  CHECK(own->have() && own->ssid(0)->sec == OWN_SEC_UNKNOWN && a0 == 0 && own->match(F1) && !own->match(N1));
  // the full one: WPA2/WPA3 with PMF optional, an exact BSSID from the controller's vap_table, a second AP
  own->start(1795867385, "unifi");
  own->addSsid("Fake-Home", "WPA2/WPA3", false, "2.4/5", false);
  own->addSsid("Fake-Guest", "Open", false, "2.4", false);
  own->addSsid("Fake-Strict", "WPA3", true, "2.4/5/6", false);
  a0 = own->addAp("Hall AP", APM);
  const uint8_t AP_B[6] = {0x02, 0x00, 0x5E, 0x10, 0x55, 0x60};
  uint8_t a1 = own->addAp("Attic AP", AP_B);
  const uint8_t EXACT[6] = {0x42, 0x00, 0x5E, 0x77, 0x88, 0x99};  // derived otherwise: listed exactly
  CHECK(own->addBssid(EXACT, a1) && own->addBssid(EXACT, a1));     // twice: one entry
  own->addChannel(6);
  own->addChannel(11);
  own->addChannel(36);
  own->addChannel(36);
  own->done();
  CHECK(own->ssidCount() == 3 && own->apCount() == 2 && own->bssidCount() == 3 && own->dropped() == 0);
  CHECK(own->channels24() == ((1u << 6) | (1u << 11)) && own->channelsOther() == 1);
  CHECK(strcmp(own->apName(own->match(F2)), "Hall AP") == 0 && strcmp(own->apName(own->match(EXACT)), "Attic AP") == 0);
  CHECK(own->ssidIndex("Fake-Guest") == 1 && own->ssidIndex("Fake-Other") < 0);

  // the security monitor with it
  Ap aps[32];
  Station st[8];
  Db db;
  Config c;
  c.holdS = 60;
  c.learnS = 100;
  c.watchOwn = true;                     // no manual watched list
  strcpy(c.watch[0], "Gateway-Wifi");    // the gateway's own Wi-Fi, as dbConfig() adds it
  db.init(aps, 32, st, 8, c);
  db.started(1);
  // before ZIGMon's description: "Fake-Home" is nobody's - no alert, nothing watched
  BOpt home;
  home.ssid = "Fake-Home";
  home.rsnIe = rsn({2, 8}, 0x0080);      // WPA2/WPA3, PMF capable
  Bytes hb = beacon(F1, home);
  db.onFrame(meta(1000, 6, -50, (uint16_t)hb.size()), hb.data(), hb.size(), 300, 0);
  CHECK(db.alertCount() == 0 && !db.watched("Fake-Home") && !db.findAp(F1)->own);
  CHECK(db.setOwn(own) == 0);
  CHECK(db.watched("Fake-Home") && db.watched("Fake-Strict") && db.watched("Gateway-Wifi") && db.own() == own);
  CHECK(db.findAp(F1)->own && db.findAp(F1)->trusted && db.findAp(F1)->ownAp == a0 && db.ownHeard() == 1);
  // your access point, another radio of it (the family): yours, no alert
  Bytes h2 = beacon(F2, home);
  db.onFrame(meta(2000, 11, -55, (uint16_t)h2.size()), h2.data(), h2.size(), 301, 0);
  CHECK(db.alertCount() == 0 && db.findAp(F2)->own && db.findAp(F2)->trusted);
  // the exact BSSID of the second access point: yours
  Bytes h3 = beacon(EXACT, home);
  db.onFrame(meta(2100, 1, -70, (uint16_t)h3.size()), h3.data(), h3.size(), 302, 0);
  CHECK(db.alertCount() == 0 && db.findAp(EXACT)->own && db.findAp(EXACT)->ownAp == a1);
  // your SSID on an unknown BSSID: still an evil twin (that is the point)
  const uint8_t EVIL[6] = {0x02, 0x00, 0x5E, 0xEE, 0xEE, 0x01};
  Bytes eb = beacon(EVIL, home);
  db.onFrame(meta(3000, 6, -45, (uint16_t)eb.size()), eb.data(), eb.size(), 303, 0);
  CHECK(db.alertCount() == 1 && db.alert(0)->kind == A_EVIL_TWIN && !db.findAp(EVIL)->own && !db.findAp(EVIL)->trusted);
  // ... and within the learn period too: ZIGMon said which BSSIDs are yours, nothing of that SSID is learned
  Ap aps2[8];
  Db fresh;
  fresh.init(aps2, 8, st, 8, c);
  fresh.started(1);
  fresh.setOwn(own);
  fresh.onFrame(meta(100, 6, -45, (uint16_t)eb.size()), eb.data(), eb.size(), 5, 0);
  CHECK(fresh.alertsOf(A_EVIL_TWIN) == 1 && !fresh.trusted(EVIL));
  // your BSSID but weaker security than the WLAN's: a twin with weaker security (an open one)
  BOpt openHome;
  openHome.ssid = "Fake-Home";
  Bytes ow = beacon(F3, openHome);
  db.onFrame(meta(4000, 6, -45, (uint16_t)ow.size()), ow.data(), ow.size(), 304, 0);
  CHECK(db.alert(0)->kind == A_WEAK_TWIN && db.alert(0)->sec == SEC_OPEN && !db.findAp(F3)->own);
  // your access point falling back to WPA2 on a WPA2/WPA3 network: still yours
  const uint8_t F4[6] = {0x0A, 0x00, 0x5E, 0x10, 0x20, 0x32};
  BOpt wpa2;
  wpa2.ssid = "Fake-Home";
  wpa2.rsnIe = rsn({2}, 0);
  Bytes w2 = beacon(F4, wpa2);
  size_t before = db.alertCount();
  db.onFrame(meta(4100, 6, -45, (uint16_t)w2.size()), w2.data(), w2.size(), 305, 0);
  CHECK(db.alertCount() == before && db.findAp(F4)->own);
  // ... but a WPA2-only twin on an unknown BSSID is weaker than the WLAN's WPA2/WPA3
  const uint8_t EV2[6] = {0x02, 0x00, 0x5E, 0xEE, 0xEE, 0x02};
  Bytes w3 = beacon(EV2, wpa2);
  db.onFrame(meta(4200, 6, -45, (uint16_t)w3.size()), w3.data(), w3.size(), 306, 0);
  CHECK(db.alert(0)->kind == A_WEAK_TWIN && memcmp(db.alert(0)->mac, EV2, 6) == 0);
  // the WPA3 network that requires PMF: your access point without PMF required is weaker
  BOpt strict;
  strict.ssid = "Fake-Strict";
  strict.rsnIe = rsn({8}, 0x0080);       // WPA3, PMF capable only
  const uint8_t F5[6] = {0x06, 0x00, 0x5E, 0x10, 0x20, 0x35};
  Bytes sb = beacon(F5, strict);
  db.onFrame(meta(4300, 6, -45, (uint16_t)sb.size()), sb.data(), sb.size(), 307, 0);
  CHECK(db.alert(0)->kind == A_WEAK_TWIN && !db.findAp(F5)->own);
  strict.rsnIe = rsn({8}, 0x00C0);
  const uint8_t F6[6] = {0x06, 0x00, 0x5E, 0x10, 0x20, 0x36};
  Bytes sb2 = beacon(F6, strict);
  before = db.alertCount();
  db.onFrame(meta(4400, 6, -45, (uint16_t)sb2.size()), sb2.data(), sb2.size(), 308, 0);
  CHECK(db.alertCount() == before && db.findAp(F6)->own);
  // an SSID that is not yours on your BSSID: not yours, not watched - no alert
  BOpt other;
  other.ssid = "Fake-Neighbour";
  const uint8_t F7[6] = {0x06, 0x00, 0x5E, 0x10, 0x20, 0x37};
  Bytes nb = beacon(F7, other);
  db.onFrame(meta(4500, 6, -45, (uint16_t)nb.size()), nb.data(), nb.size(), 309, 0);
  CHECK(db.alertCount() == before && !db.findAp(F7)->own);
  // a hidden SSID on your access point: yours
  BOpt hidden;
  hidden.ssidLen = 0;
  hidden.rsnIe = rsn({2, 8}, 0x0080);
  const uint8_t F8[6] = {0x06, 0x00, 0x5E, 0x10, 0x20, 0x38};
  Bytes hd = beacon(F8, hidden);
  db.onFrame(meta(4600, 6, -45, (uint16_t)hd.size()), hd.data(), hd.size(), 310, 0);
  CHECK(db.findAp(F8)->own && db.alertCount() == before);
  // a manual watched list wins: the pushed SSIDs are watched then only where they are in it
  Config cm = c;
  cm.watchOwn = false;
  memset(cm.watch, 0, sizeof cm.watch);
  strcpy(cm.watch[0], "Fake-Guest");
  db.setConfig(cm);
  CHECK(!db.watched("Fake-Home") && db.watched("Fake-Guest") && db.findAp(F1)->own && !db.findAp(F1)->trusted);
  db.setConfig(c);
  // manual trusted BSSIDs keep working beside it
  Config ct = c;
  memcpy(ct.trust[0], EVIL, 6);
  ct.nTrust = 1;
  db.setConfig(ct);
  CHECK(db.findAp(EVIL)->trusted && !db.findAp(EVIL)->own);
  db.setConfig(c);
  CHECK(!db.findAp(EVIL)->trusted);

  // alerts raised before the description for access points now known as yours: cleared, never sent to ZIGMon
  Db early;
  Config ce = c;
  ce.learnS = 0;                         // no learn period: every BSSID of a watched SSID alerts
  strcpy(ce.watch[1], "Fake-Home");
  early.init(aps2, 8, st, 8, ce);
  early.started(1);
  early.onFrame(meta(1000, 6, -50, (uint16_t)hb.size()), hb.data(), hb.size(), 10, 0);   // F1: yours, not known yet
  early.onFrame(meta(1100, 6, -50, (uint16_t)eb.size()), eb.data(), eb.size(), 11, 0);   // EVIL
  early.onFrame(meta(1200, 6, -50, (uint16_t)ow.size()), ow.data(), ow.size(), 12, 0);   // F3 open (weaker: not cleared)
  CHECK(early.alertsOf(A_EVIL_TWIN) == 3);
  CHECK(early.setOwn(own) == 1);
  const Alert* cl = nullptr;
  for (size_t i = 0; i < early.alertCount(); i++)
    if (memcmp(early.alert(i)->mac, F1, 6) == 0) cl = early.alert(i);
  CHECK(cl && cl->cleared == 1);
  for (size_t i = 0; i < early.alertCount(); i++)
    if (memcmp(early.alert(i)->mac, F1, 6) != 0) CHECK(early.alert(i)->cleared == 0);
  Alert out;
  int sent = 0;
  while (early.takeOutgoing(100, &out)) {
    sent++;
    CHECK(memcmp(out.mac, F1, 6) != 0);
  }
  CHECK(sent == 2);
  CHECK(early.setOwn(own) == 0);         // once
  // (1.5.5) the count of evil twins follows what stands: the cleared one is not counted any more
  CHECK(early.alertsOf(A_EVIL_TWIN) == 2);
  // (1.5.5) "Clear" on the Alerts card: the alerts and their counts forgotten, nothing pending for ZIGMon
  {
    Db fa;
    fa.init(aps2, 8, st, 8, ce);
    fa.started(1);
    fa.onFrame(meta(1100, 6, -50, (uint16_t)eb.size()), eb.data(), eb.size(), 11, 0);
    CHECK(fa.alertCount() == 1 && fa.alertsOf(A_EVIL_TWIN) == 1);
    CHECK(fa.forgetAlerts() == 1);
    Alert o2;
    CHECK(fa.alertCount() == 0 && fa.alertsOf(A_EVIL_TWIN) == 0 && !fa.takeOutgoing(200, &o2));
    CHECK(fa.findAp(EVIL) != nullptr);   // what it heard stays
    CHECK(fa.forgetAlerts() == 0);
  }
  // ZIGMon switched it off (an empty description): nothing is yours any more, nothing watched by it
  OwnNet* none = new OwnNet();
  none->start(0, "unifi");
  none->done();
  CHECK(none->have() && none->ssidCount() == 0);
  db.setOwn(none);
  CHECK(!db.watched("Fake-Home") && !db.findAp(F1)->own && db.ownHeard() == 0);
  db.setOwn(nullptr);
  CHECK(db.own() == nullptr && !db.findAp(F2)->own);
  delete none;
  delete own;
}

// ---- (PROTOCOL.md 18.6) attacks on your network, jamming --------------------------------------------------------

// a management frame with its own sequence number
static Bytes mgmtSeq(uint8_t sub, const uint8_t* a1, const uint8_t* a2, const uint8_t* a3, uint16_t seq) {
  Bytes b = mgmt(sub, a1, a2, a3);
  b[22] = (uint8_t)(seq << 4);
  b[23] = (uint8_t)(seq >> 4);
  return b;
}
static Bytes deauthSeq(uint8_t sub, const uint8_t* to, const uint8_t* from, const uint8_t* bssid, uint16_t seq) {
  Bytes b = mgmtSeq(sub, to, from, bssid, seq);
  u16(b, 7);
  return b;
}

static void testOwnAttacks() {
  printf("attacks on your network: deauth against your access points (broadcast / targeted), spoofed from them\n");
  const uint8_t APM[6] = {0x02, 0x00, 0x5E, 0x10, 0x20, 0x30};     // your access point's MAC (made up)
  const uint8_t F1[6] = {0x06, 0x00, 0x5E, 0x10, 0x20, 0x30};      // ... its 2.4 GHz BSSID (the family)
  OwnNet* own = new OwnNet();
  own->start(1795867385, "unifi");
  own->addSsid("Fake-Home", "WPA2/WPA3", false, "2.4/5", false);
  own->addAp("Hall AP", APM);
  own->addChannel(6);
  own->done();
  BOpt home;
  home.ssid = "Fake-Home";
  home.rsnIe = rsn({2, 8}, 0x0080);
  Bytes hb = beacon(F1, home);
  BOpt resp = home;
  resp.sub = ST_PROBE_RESP;
  Bytes pr = beacon(F1, resp);
  pr[22] = (uint8_t)(100 << 4); pr[23] = (uint8_t)(100 >> 4);     // its probe response: sequence 100

  Ap aps[16];
  Station st[8];
  Config c;
  c.holdS = 60;
  c.learnS = 0;
  c.watchOwn = true;
  c.deauthThreshold = 30;
  // off (the default): nothing of it, the flood detector as before
  CHECK(!Config().ownAttacks && Config().ownDeauthThreshold == 10);
  Db off;
  off.init(aps, 16, st, 8, c);
  off.started(1);
  off.setOwn(own);
  off.onFrame(meta(1000, 6, -50, (uint16_t)hb.size()), hb.data(), hb.size(), 2, 0);
  Bytes de = deauth(ST_DEAUTH, BC, F1, F1, 7);
  for (int i = 0; i < 12; i++) off.onFrame(meta(2000 + i * 10, 6, -50, 26), de.data(), de.size(), 3, 0);
  CHECK(off.alertCount() == 0 && off.alertsOf(A_OWN_DEAUTH) == 0);

  c.ownAttacks = true;
  Db db;
  db.init(aps, 16, st, 8, c);
  db.started(1);
  db.setOwn(own);
  db.onFrame(meta(1000, 6, -50, (uint16_t)hb.size()), hb.data(), hb.size(), 2, 1795867385);
  CHECK(db.findAp(F1) && db.findAp(F1)->own);
  // broadcast deauth against your access point: 9 nothing, the 10th "own_deauth" (crit), below the flood threshold
  for (int i = 0; i < 9; i++) db.onFrame(meta(2000 + i * 10, 6, -50, 26), de.data(), de.size(), 3, 1795867390);
  CHECK(db.alertCount() == 0);
  db.onFrame(meta(2100, 6, -50, 26), de.data(), de.size(), 3, 1795867390);
  CHECK(db.alertCount() == 1 && db.alert(0)->kind == A_OWN_DEAUTH && db.alert(0)->count == 10);
  CHECK(memcmp(db.alert(0)->mac, F1, 6) == 0 && isBroadcast(db.alert(0)->target) && db.alert(0)->why == 0);
  CHECK(strcmp(alertName(A_OWN_DEAUTH), "own_deauth") == 0 && strcmp(alertLevel(A_OWN_DEAUTH), "crit") == 0);
  char t[220];
  alertText(*db.alert(0), t, sizeof t);
  CHECK(strstr(t, "Deauthentication attack on your network \"Fake-Home\": 10 frames in 10 s against your access point "
                  "06:00:5E:10:20:30, broadcast to every station (channel 6)") != nullptr);
  // spoofing not suspected: the frames came on its channel and no sequence is known from it yet
  CHECK(db.alertsOf(A_SPOOF_DEAUTH) == 0);
  // targeted: disassociation of one station, from a station's side too (a1 = your AP, a2 = the station)
  Db tg;
  tg.init(aps, 16, st, 8, c);
  tg.setOwn(own);
  tg.onFrame(meta(1000, 6, -50, (uint16_t)hb.size()), hb.data(), hb.size(), 2, 0);
  Bytes di = deauth(ST_DISASSOC, STA1, F1, F1, 8);
  for (int i = 0; i < 10; i++) tg.onFrame(meta(3000 + i, 6, -50, 26), di.data(), di.size(), 4, 0);
  CHECK(tg.alertCount() == 1 && tg.alert(0)->kind == A_OWN_DEAUTH && memcmp(tg.alert(0)->target, STA1, 6) == 0 && tg.alert(0)->why == 1);
  alertText(*tg.alert(0), t, sizeof t);
  CHECK(strstr(t, "Disassociation attack on your network") && strstr(t, "targeted at station A4:5E:60:01:02:03"));
  Db fromSta;
  fromSta.init(aps, 16, st, 8, c);
  fromSta.setOwn(own);
  Bytes up = deauth(ST_DEAUTH, F1, STA2, F1, 3);
  for (int i = 0; i < 10; i++) fromSta.onFrame(meta(3000 + i, 6, -50, 26), up.data(), up.size(), 4, 0);
  CHECK(fromSta.alertCount() == 1 && memcmp(fromSta.alert(0)->target, STA2, 6) == 0);
  // somebody else's network: none of it
  Db other;
  other.init(aps, 16, st, 8, c);
  other.setOwn(own);
  Bytes od = deauth(ST_DEAUTH, BC, AP1, AP1, 7);
  for (int i = 0; i < 20; i++) other.onFrame(meta(3000 + i, 6, -50, 26), od.data(), od.size(), 4, 0);
  CHECK(other.alertsOf(A_OWN_DEAUTH) == 0 && other.alertsOf(A_SPOOF_DEAUTH) == 0);
  // without ZIGMon's description nothing is "yours"
  Db none;
  none.init(aps, 16, st, 8, c);
  for (int i = 0; i < 20; i++) none.onFrame(meta(3000 + i, 6, -50, 26), de.data(), de.size(), 4, 0);
  CHECK(none.alertsOf(A_OWN_DEAUTH) == 0);

  // spoofed: claiming your access point (it beacons on 6) but heard on channel 1 - 3 of them in 10 s
  Db sp;
  sp.init(aps, 16, st, 8, c);
  sp.setOwn(own);
  sp.onFrame(meta(1000, 6, -50, (uint16_t)hb.size()), hb.data(), hb.size(), 2, 0);
  Bytes s1 = deauthSeq(ST_DEAUTH, STA1, F1, F1, 7);
  sp.onFrame(meta(4000, 1, -40, 26), s1.data(), s1.size(), 5, 0);
  sp.onFrame(meta(4010, 1, -40, 26), s1.data(), s1.size(), 5, 0);
  CHECK(sp.alertsOf(A_SPOOF_DEAUTH) == 0);
  sp.onFrame(meta(4020, 1, -40, 26), s1.data(), s1.size(), 5, 0);
  CHECK(sp.alertsOf(A_SPOOF_DEAUTH) == 1 && sp.alert(0)->kind == A_SPOOF_DEAUTH && sp.alert(0)->why == 2 && sp.alert(0)->expectCh == 6);
  alertText(*sp.alert(0), t, sizeof t);
  CHECK(strstr(t, "Spoofed deauthentication: 3 frames in 10 s claim to come from your access point 06:00:5E:10:20:30 \"Fake-Home\" "
                  "(heard on channel 1, it beacons on 6)") != nullptr);
  // 3 or 2 channels away: adjacent-channel reception, not evidence
  Db near;
  near.init(aps, 16, st, 8, c);
  near.setOwn(own);
  near.onFrame(meta(1000, 6, -50, (uint16_t)hb.size()), hb.data(), hb.size(), 2, 0);
  for (int i = 0; i < 5; i++) near.onFrame(meta(4000 + i, 3, -60, 26), s1.data(), s1.size(), 5, 0);
  CHECK(near.alertsOf(A_SPOOF_DEAUTH) == 0);
  // on its own channel, sequence numbers far from its probe response's: spoofed; close to it (its own): not
  Db sq;
  sq.init(aps, 16, st, 8, c);
  sq.setOwn(own);
  sq.onFrame(meta(1000, 6, -50, (uint16_t)hb.size()), hb.data(), hb.size(), 2, 0);
  sq.onFrame(meta(1500, 6, -50, (uint16_t)pr.size()), pr.data(), pr.size(), 2, 0);
  CHECK(sq.findAp(F1)->seq == 100 && sq.findAp(F1)->seqMs == 1500);
  for (int i = 0; i < 5; i++) {
    Bytes ok = deauthSeq(ST_DEAUTH, STA1, F1, F1, (uint16_t)(101 + i));
    sq.onFrame(meta(1600 + i, 6, -50, 26), ok.data(), ok.size(), 3, 0);
  }
  CHECK(sq.alertsOf(A_SPOOF_DEAUTH) == 0);
  for (int i = 0; i < 3; i++) {
    Bytes bad = deauthSeq(ST_DEAUTH, STA1, F1, F1, (uint16_t)(2100 + i * 7));
    sq.onFrame(meta(1700 + i, 6, -50, 26), bad.data(), bad.size(), 3, 0);
  }
  CHECK(sq.alertsOf(A_SPOOF_DEAUTH) == 1 && sq.alert(0)->why == 4);
  alertText(*sq.alert(0), t, sizeof t);
  CHECK(strstr(t, "(sequence numbers not its own)") != nullptr);
  // a probe response 5 s old or more says nothing of the counter now
  Db old;
  old.init(aps, 16, st, 8, c);
  old.setOwn(own);
  old.onFrame(meta(1000, 6, -50, (uint16_t)pr.size()), pr.data(), pr.size(), 2, 0);
  for (int i = 0; i < 4; i++) {
    Bytes bad = deauthSeq(ST_DEAUTH, STA1, F1, F1, 2100);
    old.onFrame(meta(7000 + i, 6, -50, 26), bad.data(), bad.size(), 8, 0);
  }
  CHECK(old.alertsOf(A_SPOOF_DEAUTH) == 0);
  // both go to ZIGMon (crit), held per address like the floods
  Alert out;
  CHECK(sp.takeOutgoing(10, &out) && out.kind == A_SPOOF_DEAUTH);
  for (int i = 0; i < 5; i++) sp.onFrame(meta(5000 + i, 1, -40, 26), s1.data(), s1.size(), 6, 0);
  CHECK(sp.alertsOf(A_SPOOF_DEAUTH) == 1);
  delete own;
}

// one second of a channel for the Jam detector
static JamSlice slice(uint32_t ms, uint32_t beacons, int noise, uint32_t frames, uint8_t ownAps = 0, uint32_t ownBeacons = 0) {
  JamSlice s;
  memset(&s, 0, sizeof s);
  s.listenMs = ms;
  s.beacons = beacons;
  s.noiseSum = noise * (int32_t)frames;
  s.noiseN = frames;
  s.ownAps = ownAps;
  s.ownBeacons = ownBeacons;
  return s;
}

static void testJamming() {
  printf("possible jamming on 2.4 GHz: baselines, broadband vs a microwave oven, bursts, hysteresis, the EFR32, off\n");
  JamConfig jc;
  CHECK(!jc.on && jc.minS == 30 && jc.clearS == 60 && jc.noiseRiseDb == 10 && jc.beaconDropPct == 80);
  jc.on = true;
  Jam j;
  j.configure(jc);
  uint32_t now = 1;
  // the neighbourhood: 13 channels, beacons on every one (more on 1 / 6 / 11), noise -95
  auto normal = [&](uint8_t c) { return slice(1000, c == 1 || c == 6 || c == 11 ? 30 : 8, -95, 40); };
  auto second = [&](std::function<JamSlice(uint8_t)> f) {
    for (uint8_t c = 1; c <= 13; c++) j.observe(c, f(c), now);
    uint8_t e = j.step(now);
    now++;
    return e;
  };
  int starts = 0, overs = 0;
  for (int i = 0; i < 120; i++) {
    uint8_t e = second(normal);
    starts += e == JAM_START;
  }
  CHECK(starts == 0 && !j.active() && j.learned(1) && j.beaconBase(6) > 29 && j.beaconBase(6) < 31 && j.noiseBase(3) < -94);
  // a microwave oven: channels 8-13 loud and their beacons gone, for minutes - not broadband, never said
  for (int i = 0; i < 300; i++) {
    uint8_t e = second([&](uint8_t c) { return c >= 8 ? slice(1000, 0, -70, 5) : normal(c); });
    starts += e == JAM_START;
  }
  CHECK(starts == 0 && !j.active() && j.mask() == 0x3F00);
  // the whole band for 25 s (a burst shorter than minS): forgotten
  for (int i = 0; i < 25; i++) starts += second([&](uint8_t) { return slice(1000, 0, -70, 5); }) == JAM_START;
  for (int i = 0; i < 20; i++) starts += second(normal) == JAM_START;
  CHECK(starts == 0 && !j.active());
  // ... and for 45 s: said once, at 30 s, the channels and the evidence with it
  uint32_t began = now;
  uint32_t saidAt = 0;
  for (int i = 0; i < 45; i++) {
    uint8_t e = second([&](uint8_t) { return slice(1000, 0, -70, 5); });
    if (e == JAM_START) { starts++; saidAt = now - 1; }
  }
  CHECK(starts == 1 && j.active() && saidAt == began + 29 && j.since() == began);
  CHECK(j.incidentMask() == 0x3FFE && (j.why() & J_BEACONS) && (j.why() & J_NOISE) && j.rise() >= 24 && j.rise() <= 26);
  // the baselines did not learn the jammed air
  CHECK(j.beaconBase(6) > 29 && j.noiseBase(3) < -94);
  // a clean second in the middle does not end it; 60 clean seconds do
  for (int i = 0; i < 59; i++) overs += second(normal) == JAM_OVER;
  CHECK(overs == 0 && j.active());
  // (the verdicts count for the window: the last bad ones fade after 10 s, then 60 clean seconds)
  for (int i = 0; i < 20; i++) overs += second(normal) == JAM_OVER;
  CHECK(overs == 1 && !j.active() && j.lastedS() >= 43 && j.lastedS() <= 45);

  // your access points' beacons missing on 1 / 6 / 11 and every beacon gone elsewhere: J_OWN too
  Jam o;
  o.configure(jc);
  now = 1;
  for (int i = 0; i < 60; i++) {
    for (uint8_t c = 1; c <= 13; c++) o.observe(c, c == 6 ? slice(1000, 30, -95, 40, 1, 10) : normal(c), now);
    o.step(now++);
  }
  bool said = false;
  for (int i = 0; i < 40; i++) {
    for (uint8_t c = 1; c <= 13; c++) o.observe(c, slice(1000, 0, 0, 0, c == 6 ? 1 : 0, 0), now);
    said = said || o.step(now++) == JAM_START;
  }
  CHECK(said && (o.why() & J_OWN) && (o.why() & J_BEACONS) && !(o.why() & J_NOISE));
  // one access point of yours restarting (its channel only): not broadband, never said
  Jam r;
  r.configure(jc);
  now = 1;
  int rs = 0;
  for (int i = 0; i < 200; i++) {
    for (uint8_t c = 1; c <= 13; c++)
      r.observe(c, c == 6 ? (i < 60 ? slice(1000, 30, -95, 40, 1, 10) : slice(1000, 20, -95, 30, 1, 0)) : normal(c), now);
    rs += r.step(now++) == JAM_START;
  }
  CHECK(rs == 0);

  // the EFR32 alone: its quiet floor 20 dB up for 40 s
  Jam e;
  e.configure(jc);
  now = 1;
  for (int i = 0; i < 30; i++) { e.observeEfr(-100, now); e.step(now++); }
  CHECK(e.efrSeen() && !e.active());
  e.observeEfr(-110, now);                        // "not measured": ignored
  said = false;
  for (int i = 0; i < 40; i++) { e.observeEfr(-80, now); said = said || e.step(now++) == JAM_START; }
  CHECK(said && e.why() == J_EFR && e.rise() == 20 && e.incidentMask() == 0);
  char t[220];
  Alert a;
  memset(&a, 0, sizeof a);
  a.kind = A_JAMMING; a.count = 30; a.why = J_BEACONS | J_NOISE | J_EFR; a.rise = 22; a.chMask = (1u << 1) | (1u << 6) | (1u << 11);
  alertText(a, t, sizeof t);
  CHECK(strcmp(t, "Possible jamming on 2.4 GHz for 30 s: beacons lost, noise floor up, the EFR32 sees the whole band raised (+22 dB) "
                  "on channels 1, 6, 11") == 0);
  a.kind = A_JAMMING_OVER; a.count = 95;
  alertText(a, t, sizeof t);
  CHECK(strcmp(t, "2.4 GHz jamming over after 95 s (channels 1, 6, 11)") == 0);
  CHECK(strcmp(alertLevel(A_JAMMING), "crit") == 0 && strcmp(alertLevel(A_JAMMING_OVER), "warn") == 0);
  CHECK(strcmp(alertName(A_JAMMING), "jamming") == 0 && strcmp(alertName(A_JAMMING_OVER), "jamming_over") == 0);

  // one fixed channel: its own verdict is all there is
  JamConfig one = jc;
  one.oneChannel = true;
  Jam f;
  f.configure(one);
  now = 1;
  for (int i = 0; i < 60; i++) { f.observe(6, slice(1000, 30, -95, 40), now); f.step(now++); }
  said = false;
  for (int i = 0; i < 31; i++) { f.observe(6, slice(1000, 0, 0, 0), now); said = said || f.step(now++) == JAM_START; }
  CHECK(said);

  // off: nothing learned, nothing said
  Jam z;
  z.configure(JamConfig());
  now = 1;
  int zs = 0;
  for (int i = 0; i < 100; i++) {
    for (uint8_t c = 1; c <= 13; c++) z.observe(c, i < 50 ? normal(c) : slice(1000, 0, -60, 2), now);
    zs += z.step(now++) != JAM_NONE;
  }
  CHECK(zs == 0 && !z.learned(1) && !z.active());

  // through the Db: beacons heard frame by frame, the air going quiet on every channel; switched on, nothing before
  Ap aps[16];
  Station st[4];
  Db db;
  Config c;
  db.init(aps, 16, st, 4, c);
  JamConfig dj = jc;
  dj.minS = 20;
  db.setJam(dj);
  Bytes bcn[13];
  for (int k = 0; k < 13; k++) {
    uint8_t bs[6] = {0x02, 0x00, 0x5E, 0x00, 0x01, (uint8_t)k};
    BOpt o2;
    o2.ssid = "Fake-Neighbour";
    o2.ch = (uint8_t)(k + 1);
    bcn[k] = beacon(bs, o2);
  }
  uint32_t ms = 0, jammedAt = 0;
  for (uint32_t sec = 1; sec <= 120; sec++) {
    for (uint8_t ch = 1; ch <= 13; ch++) {
      db.onListen(ch, 1000000);
      if (sec <= 70)
        for (int k = 0; k < 10; k++, ms += 7)
          db.onFrame(meta(ms, ch, -60, (uint16_t)bcn[ch - 1].size()), bcn[ch - 1].data(), bcn[ch - 1].size(), sec, 0);
    }
    db.tick(sec, 1795867000 + sec);
    if (!jammedAt && db.alertsOf(A_JAMMING)) jammedAt = sec;
  }
  CHECK(db.alertsOf(A_JAMMING) == 1 && jammedAt >= 90 && jammedAt <= 92 && db.jam().active());
  const Alert* ja = db.alert(0);
  CHECK(ja->kind == A_JAMMING && ja->chMask == 0x3FFE && (ja->why & J_BEACONS) && ja->at == 1795867000 + jammedAt);
  alertText(*ja, t, sizeof t);
  CHECK(strstr(t, "Possible jamming on 2.4 GHz for 20 s: beacons lost on channels 1, 2, 3") == t);
  CHECK(db.takeOutgoing(200, &a) && a.kind == A_JAMMING);
  // the same Db with the detector off: not a word (and clear() forgets it)
  Db quiet;
  quiet.init(aps, 16, st, 4, c);
  for (uint32_t sec = 1; sec <= 120; sec++) {
    for (uint8_t ch = 1; ch <= 13; ch++) {
      quiet.onListen(ch, 1000000);
      if (sec <= 70)
        for (int k = 0; k < 10; k++, ms += 7)
          quiet.onFrame(meta(ms, ch, -60, (uint16_t)bcn[ch - 1].size()), bcn[ch - 1].data(), bcn[ch - 1].size(), sec, 0);
    }
    quiet.tick(sec);
  }
  CHECK(quiet.alertCount() == 0 && !quiet.jam().active());
  db.clear();
  CHECK(!db.jam().active() && !db.jam().learned(1));
  printf("  (memory: sizeof Db %u, Ap %u, Alert %u, Jam %u, Channel %u bytes)\n", (unsigned)sizeof(Db), (unsigned)sizeof(Ap),
         (unsigned)sizeof(Alert), (unsigned)sizeof(Jam), (unsigned)sizeof(Channel));
}

int main() {
  testWifiMode();
  testHeaders();
  testBeacons();
  testAddresses();
  testAirtime();
  testTables();
  testHopper();
  testDetectors();
  testOwnNet();
  testOwnAttacks();
  testJamming();
  testPresence();
  testQueue();
  testPcap();
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
