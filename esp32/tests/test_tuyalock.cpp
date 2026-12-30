// Native unit tests of the Tuya BLE lock protocol (tuyalock_proto) and AES-CBC (core_aesccm).
// Run with esp32/tests/run.sh. The byte vectors (vectors_tuya.h) were made with the Python implementation of the
// Tuya lock kit, which follows ha_tuya_ble; the keys, uuid and device id in them are made up.
#include <stdio.h>
#include <string.h>

#include "../ZigmonGateway/core_aesccm.h"
#include "../ZigmonGateway/tuyalock_proto.h"
#include "../ZigmonGateway/tuyalock_cloudlogic.h"
#include "vectors_tuya.h"

using namespace gw;
using namespace gw::tuyalock;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                  \
  do {                                                                               \
    if (cond) g_pass++;                                                              \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); }     \
  } while (0)

static const char* LK = "0123456789abcdef";
static const char* UUID = "tuyafake1234abcd";
static const char* DID = "bf0000fake0000test00x";

// The IVs the vectors were made with: 0..15 for the first request, 16..31 for the second, and so on alternately.
static int g_ivTurn = 0;
static void fixedIv(void* out, size_t n) {
  uint8_t* p = (uint8_t*)out;
  for (size_t i = 0; i < n; i++) p[i] = (uint8_t)(i + (g_ivTurn % 2) * 16);
  g_ivTurn++;
}

static bool samePackets(const Packets& p, const uint8_t* want, size_t wantLen) {
  size_t pos = 0;
  for (size_t i = 0; i < p.n; i++) {
    if (pos + p.len[i] > wantLen || memcmp(p.pk[i], want + pos, p.len[i]) != 0) return false;
    pos += p.len[i];
  }
  return pos == wantLen;
}

static void testPrimitives() {
  printf("md5, crc16, varint, AES-CBC\n");
  uint8_t h[16];
  md5("abc", 3, h);
  CHECK(memcmp(h, kMd5Abc, 16) == 0);
  md5("", 0, h);
  CHECK(memcmp(h, kMd5Empty, 16) == 0);
  uint8_t b[100];
  for (int i = 0; i < 100; i++) b[i] = (uint8_t)i;
  md5(b, 100, h);
  CHECK(memcmp(h, kMd5Long, 16) == 0);
  CHECK(crc16((const uint8_t*)"123456789", 9) == 0x4B37);   // CRC-16/MODBUS check value
  uint8_t v[5];
  size_t vl = putVarint(300, v);
  CHECK(vl == 2 && v[0] == 0xAC && v[1] == 0x02);
  size_t pos = 0;
  uint32_t got = 0;
  CHECK(getVarint(v, vl, &pos, &got) && got == 300 && pos == 2);
  // FIPS-197 appendix C.1 and a CBC round trip
  uint8_t key[16], pt[16], ct[16];
  for (int i = 0; i < 16; i++) { key[i] = (uint8_t)i; pt[i] = (uint8_t)(i * 0x11); }
  const uint8_t want[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30, 0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
  aes::Key128 k;
  aes::expand(key, &k);
  aes::encryptBlock(k, pt, ct);
  CHECK(memcmp(ct, want, 16) == 0);
  uint8_t back[16];
  aes::decryptBlock(k, ct, back);
  CHECK(memcmp(back, pt, 16) == 0);
  uint8_t big[48], enc[48], dec[48], iv[16];
  for (int i = 0; i < 48; i++) big[i] = (uint8_t)(i * 7);
  for (int i = 0; i < 16; i++) iv[i] = (uint8_t)(0xA0 + i);
  CHECK(aes::cbcEncrypt(key, iv, big, 48, enc));
  CHECK(aes::cbcDecrypt(key, iv, enc, 48, dec));
  CHECK(memcmp(dec, big, 48) == 0);
  CHECK(!aes::cbcEncrypt(key, iv, big, 47, enc));
}

// Plays the lock: the vectors' answers, cut into notifications.
static Got feedAll(Session& s, const uint8_t* pkts, const size_t* lens, size_t n, Packets* reply) {
  LocalTime now;
  memset(&now, 0, sizeof now);
  Got g;
  memset(&g, 0, sizeof g);
  size_t pos = 0;
  for (size_t i = 0; i < n; i++) {
    g = s.feed(pkts + pos, lens[i], now, reply);
    pos += lens[i];
    if (i + 1 < n) CHECK(g.kind == Got::NONE);
  }
  return g;
}

static void testSession() {
  printf("a connection: device info, pairing, a datapoint, the lock's report\n");
  Session s;
  CHECK(!s.begin(UUID, "12345", DID, 3, fixedIv));              // local_key too short
  CHECK(!s.begin(UUID, LK, "bf000000000000000000000000000000x", 3, fixedIv));   // more than 44 bytes in all
  g_ivTurn = 0;
  CHECK(s.begin(UUID, LK, DID, 3, fixedIv));
  Packets p;
  uint32_t seq = 0;
  CHECK(s.info(&p, &seq) && seq == 1);
  CHECK(p.n == 2 && p.len[0] == 20 && p.len[1] == 17);
  CHECK(samePackets(p, kInfoMsgPkts, sizeof kInfoMsgPkts));
  CHECK(!s.haveSession());
  CHECK(!s.pair(&p, &seq));   // no session key before the device info's answer

  // the answer: device 1.2, protocol 3.1, bound, srand 11..66
  const size_t ansLens[] = {20, 20, 20, 20, 8};
  Packets reply;
  Got g = feedAll(s, kInfoAnsPkts, ansLens, 5, &reply);
  CHECK(g.kind == Got::ANSWER && g.code == DEVICE_INFO && g.respTo == 1 && g.result == 0);
  CHECK(s.haveSession() && s.protocol() == 3);
  CHECK(s.deviceInfo().devMajor == 1 && s.deviceInfo().devMinor == 2 && s.deviceInfo().bound);
  CHECK(reply.n == 0);

  // the pairing request, with the session key (the vector's IV 16..31)
  g_ivTurn = 1;
  CHECK(s.pair(&p, &seq) && seq == 2);
  CHECK(p.n == 5 && samePackets(p, kPairPkts, sizeof kPairPkts));

  // DP 71 = true (ble_unlock_check), IV 0..15
  g_ivTurn = 0;
  Dp d = makeDp(71, DT_BOOL, 1);
  CHECK(s.setDps(&d, 1, &p, &seq) && seq == 3);
  CHECK(samePackets(p, kDpsPkts, sizeof kDpsPkts));

  // the lock reports battery 95 % (DP 8) and lock_motor_state true (DP 47), signed: it gets an acknowledgement
  const size_t repLens[] = {20, 20, 14};
  g_ivTurn = 0;
  g = feedAll(s, kReportPkts, repLens, 3, &reply);
  CHECK(g.kind == Got::REPORT && g.nDps == 2);
  CHECK(g.dps[0].id == 8 && g.dps[0].type == DT_VALUE && g.dps[0].num() == 95);
  CHECK(g.dps[1].id == 47 && g.dps[1].type == DT_BOOL && g.dps[1].num() == 1);
  CHECK(reply.n > 0);
  // ... the acknowledgement decrypts to RECEIVE_SIGN_DP, in answer to #7, dp_seq 0102, flags 0, state 0
  {
    Keys k;
    loginKey(LK, &k);
    const uint8_t srand[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    sessionKey(LK, srand, &k);
    CHECK(memcmp(k.session, kSession, 16) == 0 && memcmp(k.login, kLogin, 16) == 0);
    Reassembler r;
    int done = 0;
    for (size_t i = 0; i < reply.n; i++) done = r.feed(reply.pk[i], reply.len[i]);
    CHECK(done == 1);
    Frame f;
    CHECK(openMessage(k, r.message(), r.length(), &f) && f.crcOk);
    CHECK(f.code == RECEIVE_SIGN_DP && f.respTo == 7 && f.len == 4);
    CHECK(f.data[0] == 1 && f.data[1] == 2 && f.data[2] == 0 && f.data[3] == 0);
  }

  // a wrong local_key: the answer does not open
  Session bad;
  CHECK(bad.begin(UUID, "zzzzzz6789abcdef", DID, 3, fixedIv));
  Packets q;
  CHECK(bad.info(&q, &seq));
  g = feedAll(bad, kInfoAnsPkts, ansLens, 5, &reply);
  CHECK(g.kind == Got::BAD && !bad.haveSession());

  // a fragment out of order is dropped
  Session s2;
  CHECK(s2.begin(UUID, LK, DID, 3, fixedIv));
  LocalTime now;
  memset(&now, 0, sizeof now);
  CHECK(s2.feed(kInfoAnsPkts + 20, 20, now, &reply).kind == Got::BAD);
  s.end();
}

static void testFrames() {
  printf("frames: what is never sent, protocol 4, the time\n");
  Keys k;
  loginKey(LK, &k);
  uint8_t iv[16] = {0}, out[MAX_MSG];
  CHECK(buildMessage(k, 1, 0, UNBIND, nullptr, 0, iv, out, sizeof out) == 0);
  CHECK(buildMessage(k, 1, 0, DEVICE_RESET, nullptr, 0, iv, out, sizeof out) == 0);
  CHECK(buildMessage(k, 1, 0, 0x000C, nullptr, 0, iv, out, sizeof out) == 0);   // OTA start
  CHECK(buildMessage(k, 1, 0, DPS, nullptr, 0, iv, out, sizeof out) == 0);      // no session key yet
  CHECK(!frameAllowed(UNBIND) && !frameAllowed(DEVICE_RESET) && frameAllowed(PAIR));
  Dp d = makeDp(71, DT_BOOL, 1);
  uint8_t b[32];
  size_t l = encodeDpsV3(&d, 1, b, sizeof b);
  CHECK(l == sizeof kDp71 && memcmp(b, kDp71, l) == 0);
  l = encodeDpsV4(&d, 1, 5, b, sizeof b);
  CHECK(l == sizeof kDp71v4 && memcmp(b, kDp71v4, l) == 0);
  uint8_t t[24];
  size_t tl = time1Answer(1700000000123ULL, 100, t, sizeof t);
  CHECK(tl == 15 && memcmp(t, "1700000000123", 13) == 0 && t[13] == 0x00 && t[14] == 0x64);
  tl = time2Answer(26, 12, 16, 9, 30, 5, 3, -50, t, sizeof t);
  CHECK(tl == 9 && t[0] == 26 && t[6] == 3 && t[7] == 0xFF && t[8] == 0xCE);
  CHECK(makeDp(8, DT_VALUE, -3).num() == -3 && makeDp(9, DT_ENUM, 2).num() == 2);
}

static void testAdvAndMapping() {
  printf("advertisement, what opens a lock\n");
  Adv a = readAdv(kAdvSvc, sizeof kAdvSvc, kAdvMfr, sizeof kAdvMfr);
  CHECK(a.tuya && a.bound && a.proto == 3 && strcmp(a.uuid, UUID) == 0);
  {
    uint8_t pl[64];
    size_t n = 0;
    const uint8_t flags[] = {0x02, 0x01, 0x06};
    memcpy(pl, flags, 3);
    n = 3;
    pl[n++] = (uint8_t)(1 + 2 + sizeof kAdvSvc);
    pl[n++] = 0x16;
    pl[n++] = 0x01;
    pl[n++] = 0xA2;
    memcpy(pl + n, kAdvSvc, sizeof kAdvSvc);
    n += sizeof kAdvSvc;
    pl[n++] = (uint8_t)(1 + 2 + sizeof kAdvMfr);
    pl[n++] = 0xFF;
    pl[n++] = 0xD0;
    pl[n++] = 0x07;
    memcpy(pl + n, kAdvMfr, sizeof kAdvMfr);
    n += sizeof kAdvMfr;
    Adv b = readAdvPayload(pl, n);
    CHECK(b.tuya && strcmp(b.uuid, UUID) == 0 && b.proto == 3);
    CHECK(!readAdvPayload(flags, 3).tuya);
    pl[3] = 60;   // a length past the end
    CHECK(!readAdvPayload(pl, n).tuya);
  }
  {   // (1.5.7) the product id flagged as raw bytes (1): the same key, the uuid read
    uint8_t svc1[sizeof kAdvSvc];
    memcpy(svc1, kAdvSvc, sizeof svc1);
    svc1[0] = 1;
    Adv c = readAdv(svc1, sizeof svc1, kAdvMfr, sizeof kAdvMfr);
    CHECK(c.tuya && strcmp(c.uuid, UUID) == 0);
    svc1[0] = 2;
    CHECK(!readAdv(svc1, sizeof svc1, kAdvMfr, sizeof kAdvMfr).uuid[0]);
  }
  Adv none = readAdv(kAdvSvc, sizeof kAdvSvc, kAdvMfr, 6);
  CHECK(!none.tuya);

  CHECK(presetFrom("unlock_check") == P_UNLOCK_CHECK && presetFrom("automatic_lock") == P_AUTO_LOCK &&
        presetFrom("auto") == P_AUTO && presetFrom("nope") == -1);
  Mapping u = presetMapping(P_UNLOCK_CHECK);
  CHECK(u.unlockDp == 71 && u.unlockType == DT_RAW && u.lockDp == 0 && u.batteryDp == 8);
  Mapping m = presetMapping(P_AUTO_LOCK);
  CHECK(m.unlockDp == 33 && m.lockDp == 33 && m.unlockVal == 1 && m.lockVal == 0 && m.stateDp == 47);
  CHECK(stateFrom(m, makeDp(47, DT_BOOL, 1)) == 0);   // lock_motor_state true: unlocked (reversed)
  CHECK(stateFrom(m, makeDp(47, DT_BOOL, 0)) == 1);
  CHECK(stateFrom(m, makeDp(8, DT_VALUE, 1)) == -1);
  CHECK(stateFrom(u, makeDp(47, DT_BOOL, 1)) == -1);
  CHECK(batteryFrom(u, makeDp(8, DT_VALUE, 95)) == 95);
  CHECK(batteryFrom(u, makeDp(8, DT_VALUE, 300)) == -1);
  CHECK(batteryFrom(u, makeDp(8, DT_ENUM, 0)) == 10);
  {   // (1.16.2) a sudden 0 % held back until said again; a gentle fall and a first reading taken at once
    int held = -1;
    CHECK(batteryAccept(-1, 0, &held) == 0);        // nothing known: taken
    held = -1;
    CHECK(batteryAccept(100, 0, &held) == 100 && held == 0);   // held back
    CHECK(batteryAccept(100, 100, &held) == 100 && held == -1);  // the real level next: the 0 forgotten
    CHECK(batteryAccept(100, 0, &held) == 100);
    CHECK(batteryAccept(100, 2, &held) == 2 && held == -1);    // said twice (within 5): taken
    CHECK(batteryAccept(30, 25, &held) == 25);      // an ordinary fall
    CHECK(batteryAccept(15, 4, &held) == 4);        // already low: taken
    CHECK(batteryAccept(100, -1, &held) == 100);    // nothing said
  }
  const uint8_t ids1[] = {8, 21, 47};
  const uint8_t ids2[] = {8, 21};
  CHECK(decideAuto(ids1, 3) == P_AUTO_LOCK && decideAuto(ids2, 2) == P_UNLOCK_CHECK);
  Dp ds[3] = {makeDp(8, DT_VALUE, 95), makeDp(47, DT_BOOL, 1), makeDp(12, DT_RAW, 0)};
  char txt[64];
  dpsText(ds, 3, txt, sizeof txt);
  CHECK(strcmp(txt, "8=95 47=1 12=(1 B)") == 0);
  dpsText(ds, 3, txt, 10);
  CHECK(strlen(txt) < 10);
  CHECK(validUuid(UUID) && !validUuid("a b c d") && !validUuid("abc"));
  CHECK(validLocalKey(LK) && !validLocalKey("short") && validDevId(DID) && !validDevId(""));
}

// (1.4.1) The imports: the cloud request signature (vectors from Python's hmac, made as Tuya's documented
// algorithm and tinytuya sign it), the data centres, the device records from the cloud or a key file.
static void testCloud() {
  const char* ID = "fakeaccessid0000";
  const char* SEC = "fakeaccesssecret00000000000000ab";
  char sig[65];
  cloudSign(ID, SEC, nullptr, "1700000000123", "GET", "", "/v1.0/token?grant_type=1", sig);
  CHECK(strcmp(sig, "544F341F3E1F4E0AB808D7C07B7A632FA9DE8A6D98256F10CD992E0926F57414") == 0);
  cloudSign(ID, SEC, "", "1700000000123", "GET", nullptr, "/v1.0/token?grant_type=1", sig);
  CHECK(strcmp(sig, "544F341F3E1F4E0AB808D7C07B7A632FA9DE8A6D98256F10CD992E0926F57414") == 0);
  cloudSign(ID, SEC, "faketoken123", "1700000000456", "GET", "", "/v1.0/iot-01/associated-users/devices?size=50", sig);
  CHECK(strcmp(sig, "F198384F8970A5695F6B5B904B101C679941EF6CA5BD94052B69F04FB605D81B") == 0);
  cloudSign(ID, SEC, "faketoken123", "1700000000789", "POST", "{\"a\":1}", "/v1.0/x", sig);
  CHECK(strcmp(sig, "39827B831CBDCDDD7F2E8CCA3823370536554B346E0437706FBA1F4F9193296E") == 0);
  CHECK(strlen(sig) == 64);

  CHECK(strcmp(cloudHost("eu"), "openapi.tuyaeu.com") == 0);
  CHECK(strcmp(cloudHost("we"), "openapi-weaz.tuyaeu.com") == 0);
  CHECK(strcmp(cloudHost("us"), "openapi.tuyaus.com") == 0);
  CHECK(cloudHost("xx") == nullptr && cloudHost("") == nullptr && cloudHost(nullptr) == nullptr);
  CHECK(cloudHost("eu.evil.com") == nullptr);
  CHECK(validAccessId("fakeaccessid0000") && !validAccessId("short") && !validAccessId("has space00000"));
  CHECK(!validAccessId("abc/../evil0000") && !validAccessId(nullptr));
  CHECK(validAccessSecret(SEC) && !validAccessSecret("tooshort0000") && !validAccessSecret("x\nyyyyyyyyyyyyyyyyy"));

  char path[128];
  CHECK(devicesPath(nullptr, path, sizeof path) && strcmp(path, "/v1.0/iot-01/associated-users/devices?size=20") == 0);
  CHECK(devicesPath("ABC123_x-y", path, sizeof path) &&
        strcmp(path, "/v1.0/iot-01/associated-users/devices?last_row_key=ABC123_x-y&size=20") == 0);
  CHECK(!devicesPath("a&size=1", path, sizeof path));   // a row key can't add to the query
  CHECK(!devicesPath(nullptr, path, 10));

  CHECK(isLockCategory("ms") && isLockCategory("jtmspro") && isLockCategory("gyms"));
  CHECK(!isLockCategory("cz") && !isLockCategory("") && !isLockCategory(nullptr) && !isLockCategory("msx"));

  CloudDevice d;
  CHECK(cloudDevice("Šuplík", DID, LK, UUID, "ms", &d));
  CHECK(strcmp(d.name, "Šuplík") == 0 && strcmp(d.id, DID) == 0 && strcmp(d.key, LK) == 0);
  CHECK(strcmp(d.uuid, UUID) == 0 && strcmp(d.category, "ms") == 0 && d.lock);
  CHECK(cloudDevice("", "bf00000000001234", "", nullptr, "cz", &d));
  CHECK(strcmp(d.name, "Tuya 1234") == 0 && !d.key[0] && !d.uuid[0] && !d.lock);
  CHECK(cloudDevice("bad\x01name", DID, "short", "a b", "MS", &d));   // bad bits dropped, the device kept
  CHECK(strcmp(d.name, "Tuya t00x") == 0 && !d.key[0] && !d.uuid[0] && !d.category[0]);
  CHECK(cloudDevice("A name that is far too long to fit into forty bytes, really", DID, LK, UUID, "ms", &d));
  CHECK(strcmp(d.name, "Tuya t00x") == 0);
  CHECK(!cloudDevice("x", "", LK, UUID, "ms", &d));
  CHECK(!cloudDevice("x", "id with space", LK, UUID, "ms", &d));
  CHECK(!cloudDevice("x", nullptr, LK, UUID, "ms", &d));
  CHECK(!cloudDevice("x", "0123456789012345678901234567890123", LK, UUID, "ms", &d));

  // (1.5.7) the lock's Bluetooth address, as the cloud and key files write it
  char mac[18];
  CHECK(normMac("DC234F0A1B2C", mac) && strcmp(mac, "dc:23:4f:0a:1b:2c") == 0);
  CHECK(normMac("dc:23:4f:0a:1b:2c", mac) && strcmp(mac, "dc:23:4f:0a:1b:2c") == 0);
  CHECK(normMac("DC-23-4F-0A-1B-2C", mac) && strcmp(mac, "dc:23:4f:0a:1b:2c") == 0);
  CHECK(!normMac("", mac) && !mac[0]);
  CHECK(!normMac(nullptr, mac));
  CHECK(!normMac("DC234F0A1B", mac));          // five bytes
  CHECK(!normMac("DC234F0A1B2C3D", mac));      // seven
  CHECK(!normMac("DC234F0A1B2", mac));         // an odd digit
  CHECK(!normMac("dc:23:4f:0a:1b:zz", mac));
  CHECK(!normMac(":dc234f0a1b2c", mac));
  CHECK(!normMac("000000000000", mac) && !normMac("ffffffffffff", mac));
  CHECK(cloudDevice("Skrin", DID, LK, UUID, "ms", &d, "DC234F0A1B2C") && strcmp(d.mac, "dc:23:4f:0a:1b:2c") == 0);
  CHECK(cloudDevice("Skrin", DID, LK, UUID, "ms", &d, "nonsense") && !d.mac[0] && d.lock);   // dropped, kept
  CHECK(cloudDevice("Skrin", DID, LK, UUID, "ms", &d) && !d.mac[0]);
}

// (1.5.8) an advertisement in words, for the debug log
static void testDescribe() {
  char out[160];
  // flags, a name, manufacturer data of company 0x004C, a service list with 0x180F
  const uint8_t a[] = {0x02, 0x01, 0x06, 0x05, 0x09, 'L', 'o', 'c', 'k', 0x04, 0xFF, 0x4C, 0x00, 0x01, 0x03, 0x03, 0x0F, 0x18};
  describeAdv(a, sizeof a, out, sizeof out);
  CHECK(strstr(out, "name 'Lock'") != nullptr);
  CHECK(strstr(out, "mfr 004C") != nullptr);
  CHECK(strstr(out, "svc 180F") != nullptr);
  CHECK(strstr(out, "tuya?") == nullptr);
  CHECK(strstr(out, "raw 020106") != nullptr);
  // Tuya's company id, or its 0xFD50 service data: marked
  const uint8_t t1[] = {0x05, 0xFF, 0xD0, 0x07, 0x00, 0x03};
  describeAdv(t1, sizeof t1, out, sizeof out);
  CHECK(strncmp(out, "tuya? ", 6) == 0 && strstr(out, "mfr 07D0") != nullptr);
  const uint8_t t2[] = {0x05, 0x16, 0x50, 0xFD, 0x41, 0x00};
  describeAdv(t2, sizeof t2, out, sizeof out);
  CHECK(strncmp(out, "tuya? ", 6) == 0 && strstr(out, "svcdata FD50") != nullptr);
  // a broken length, a tiny buffer, nothing: no overrun, always terminated
  const uint8_t bad[] = {0x1F, 0x09, 'x'};
  describeAdv(bad, sizeof bad, out, sizeof out);
  CHECK(strstr(out, "raw 1f0978") != nullptr);
  char small[8];
  memset(small, 'Z', sizeof small);
  describeAdv(a, sizeof a, small, sizeof small);
  CHECK(strlen(small) < sizeof small);
  describeAdv(nullptr, 0, out, sizeof out);
  CHECK(strcmp(out, "raw ") == 0);
  // a name with odd bytes: printable only
  const uint8_t nm[] = {0x04, 0x09, 'a', 0x01, 'b'};
  describeAdv(nm, sizeof nm, out, sizeof out);
  CHECK(strstr(out, "name 'a.b'") != nullptr);
}

static size_t unhex(const char* h, uint8_t* out) {
  size_t n = 0;
  for (; h[0] && h[1]; h += 2) {
    unsigned v;
    sscanf(h, "%2x", &v);
    out[n++] = (uint8_t)v;
  }
  return n;
}

// (1.5.8) protocol 4 advertisements (FD50) and what DP 71 carries; vectors made with Python's cryptography from the
// layout ha_tuya_ble (timlaing) documents - every value made up
static void testV4AndUnlock71() {
  uint8_t ad[64];
  size_t n = unhex("0201060f1650fd49040008616263646566676817ffd00700000000d5c6d92dfa57c2ffcfb48f0d89c43b7b", ad);
  Adv a = readAdvPayload(ad, n);
  CHECK(a.tuya && a.proto == 4 && a.bound && a.secV2 && !a.secV2On);
  CHECK(strcmp(a.uuid, "tuyaab12cd34ef56") == 0);
  // the identity in the scan response only: still Tuya, protocol 4, no uuid
  uint8_t only[24];
  memcpy(only, ad, 3 + 16);
  Adv b = readAdvPayload(only, 19);
  CHECK(b.tuya && b.proto == 4 && b.uuid[0] == 0);
  // a beacon (bit 0 clear), another version, a wrong length, a compressed identity: not decoded
  uint8_t x[64];
  memcpy(x, ad, n); x[7] = 0x48;
  CHECK(!readAdvPayload(x, n).tuya);
  memcpy(x, ad, n); x[7] = 0x59;
  CHECK(!readAdvPayload(x, n).tuya);
  memcpy(x, ad, n); x[10] = 9;
  CHECK(!readAdvPayload(x, n).tuya);
  memcpy(x, ad, n); x[26] = 0x01;
  CHECK(readAdvPayload(x, n).tuya && readAdvPayload(x, n).uuid[0] == 0);
  // Security V2 switched on
  memcpy(x, ad, n); x[8] = 0x0C;
  CHECK(readAdvPayload(x, n).secV2On);

  // the cloud's check
  uint8_t ck[19];
  CHECK(decodeUnlockCheck("AAH//zEyMzQ1Njc4Ad6tvu8AAA==", ck));
  CHECK(ck[0] == 0 && ck[1] == 1 && memcmp(ck + 4, "12345678", 8) == 0 && ck[13] == 0xDE && ck[16] == 0xEF);
  CHECK(!decodeUnlockCheck("AAH//zEyMzQ1Njc4Ad6tvu8AAA=", ck));
  CHECK(!decodeUnlockCheck("AAH//zEyMzQ1Njc4Ad6tvu8AAAA=", ck));
  CHECK(!decodeUnlockCheck("AAD//zEyMzQ1Njc4Ad6tvu8AAA==", ck));   // member id 0
  CHECK(!decodeUnlockCheck("AAH//zEyMzQ1Njc4AN6tvu8AAA==", ck));   // no 01 flag
  CHECK(!decodeUnlockCheck("AAH//zEyMzQ1NmE4Ad6tvu8AAA==", ck));   // a letter in the code
  CHECK(!decodeUnlockCheck(nullptr, ck) && !decodeUnlockCheck("", ck));
  CHECK(decodeUnlockCheck("AAH//zEyMzQ1Njc4Ad6tvu8AAA==", ck));
  uint8_t out[19];
  // auto: timed with a check, empty without
  CHECK(buildUnlock71(U71_AUTO, nullptr, false, 1800000000u, out) == 0);
  CHECK(buildUnlock71(U71_AUTO, ck, true, 0x6B49D200u, out) == 19);
  const uint8_t want[19] = {0xFF, 0xFF, 0x00, 0x01, '1', '2', '3', '4', '5', '6', '7', '8', 0x01, 0x6B, 0x49, 0xD2, 0x00, 0x00, 0x01};
  CHECK(memcmp(out, want, 19) == 0);
  CHECK(buildUnlock71(U71_STORED, ck, true, 0, out) == 19 && out[13] == 0xDE && out[16] == 0xEF && out[18] == 1);
  CHECK(buildUnlock71(U71_TIME, ck, true, 1000, out) == -1);       // no clock
  CHECK(buildUnlock71(U71_TIME, nullptr, false, 1800000000u, out) == -1);
  CHECK(buildUnlock71(U71_STORED, nullptr, false, 0, out) == -1);
  CHECK(buildUnlock71(U71_EMPTY, ck, true, 1800000000u, out) == 0);
  CHECK(buildUnlock71(U71_BOOL, nullptr, false, 0, out) == 1 && out[0] == 1);
  CHECK(unlock71From("stored") == U71_STORED && unlock71From("x") < 0 && strcmp(unlock71Name(U71_TIME), "time") == 0);
  // an empty RAW datapoint encodes as id, type, zero length
  Dp e;
  memset(&e, 0, sizeof e);
  e.id = 71; e.type = DT_RAW; e.len = 0;
  uint8_t enc[8];
  CHECK(encodeDpsV3(&e, 1, enc, sizeof enc) == 3 && enc[0] == 71 && enc[1] == DT_RAW && enc[2] == 0);
  // a cloud device keeps a check only when it is one
  CloudDevice cd;
  CHECK(cloudDevice("Drawer", "bf0123456789abcd", "0123456789abcdef", "tuyaab12cd34ef56", "jtmspro", &cd, nullptr,
                    "AAH//zEyMzQ1Njc4Ad6tvu8AAA==") && strcmp(cd.check, "AAH//zEyMzQ1Njc4Ad6tvu8AAA==") == 0);
  CHECK(cloudDevice("Drawer", "bf0123456789abcd", "0123456789abcdef", "tuyaab12cd34ef56", "jtmspro", &cd, nullptr,
                    "not a check") && cd.check[0] == 0);
  // the device info request: protocol 4 carries the capacity, marker 4; the app's carries 00 f3, marker 2
  Session s;
  CHECK(s.begin("tuyaab12cd34ef56", "0123456789abcdef", "bf0123456789abcd", 4, [](void* o, size_t k) { memset(o, 7, k); }));
  Packets p;
  uint32_t seq;
  CHECK(s.info(&p, &seq) && p.n >= 1);
  size_t h = 2;   // varint 0, varint length (< 128)
  CHECK((p.pk[0][h] >> 4) == 4);
  CHECK(s.info(&p, &seq, true) && (p.pk[0][h] >> 4) == 2);
  s.end();
  CHECK(s.begin("tuyaab12cd34ef56", "0123456789abcdef", "bf0123456789abcd", 3, [](void* o, size_t k) { memset(o, 7, k); }));
  CHECK(s.info(&p, &seq) && (p.pk[0][h] >> 4) == 3);
  s.end();

  // (1.6.1) as a real protocol-4 lock with Security V2 took it: the write is 0, the sn and the datapoint - 28 bytes for
  // DP 71's timed check (1.6.0 put a sixth header byte in, and the lock beeped twice and did not answer)
  Dp u71;
  memset(&u71, 0, sizeof u71);
  u71.id = 71; u71.type = DT_RAW; u71.len = 19;
  memcpy(u71.val, want, 19);
  uint8_t w[64];
  size_t wl = encodeDpsV4(&u71, 1, 0x01020304u, w, sizeof w);
  CHECK(wl == 28 && w[0] == 0 && w[1] == 1 && w[4] == 4 && w[5] == 71 && w[6] == DT_RAW && w[7] == 0 && w[8] == 19 &&
        memcmp(w + 9, want, 19) == 0);
  // a report: version, sn, type, mode (7 bytes), then DP 8 (value, 4 bytes) = 100; the ack echoes the 7 and a 0
  Frame rf;
  memset(&rf, 0, sizeof rf);
  rf.code = RECEIVE_DP_V4;
  const uint8_t rep[] = {0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00, 8, DT_VALUE, 0x00, 0x04, 0x00, 0x00, 0x00, 100};
  memcpy(rf.data, rep, sizeof rep);
  rf.len = sizeof rep;
  Dp got[4];
  uint8_t ack[8];
  size_t al = 99;
  CHECK(readReport(rf, got, 4, ack, &al) == 1 && got[0].id == 8 && got[0].num() == 100);
  CHECK(al == 8 && memcmp(ack, rep, 7) == 0 && ack[7] == 0);
  rf.data[5] = 0x80;                                // type bit 7: no ack wanted
  CHECK(readReport(rf, got, 4, ack, &al) == 1 && al == 0);
}

// (1.5.9) Security V2: keys from the whole local_key and the sec_key, flags 14/15 (vectors: Python's hashlib)
static void testSecurityV2() {
  CHECK(validSecKey("SECKEYfake012345") && !validSecKey("short") && !validSecKey("SECKEY fake01234") && !validSecKey(nullptr));
  Keys k;
  CHECK(loginKeyV2("0123456789abcdef", "SECKEYfake012345", &k) && k.v2 && !k.haveSession);
  uint8_t want[16];
  unhex("992fc3a7ec2203224de78031de32b98c", want);
  CHECK(memcmp(k.login, want, 16) == 0);
  const uint8_t sr[6] = {1, 2, 3, 4, 5, 6};
  sessionKeyV2("0123456789abcdef", "SECKEYfake012345", sr, &k);
  unhex("05f958495ac47fc1f2c9f47fe9aaff82", want);
  CHECK(k.haveSession && memcmp(k.session, want, 16) == 0);
  CHECK(!loginKeyV2("0123456789abcdef", "bad", &k));
  // frames: flag 14 for device info, 15 after; and they open again
  uint8_t iv[16], msg[64];
  memset(iv, 3, sizeof iv);
  CHECK(loginKeyV2("0123456789abcdef", "SECKEYfake012345", &k));
  size_t n = buildMessage(k, 1, 0, DEVICE_INFO, nullptr, 0, iv, msg, sizeof msg);
  CHECK(n && msg[0] == 14);
  Frame f;
  CHECK(openMessage(k, msg, n, &f) && f.code == DEVICE_INFO && f.flag == 14 && f.crcOk);
  sessionKeyV2("0123456789abcdef", "SECKEYfake012345", sr, &k);
  n = buildMessage(k, 2, 0, DEVICE_STATUS, nullptr, 0, iv, msg, sizeof msg);
  CHECK(n && msg[0] == 15 && openMessage(k, msg, n, &f) && f.code == DEVICE_STATUS);
  // the classic login is unchanged
  Keys c;
  CHECK(loginKey("0123456789abcdef", &c) && !c.v2);
  n = buildMessage(c, 1, 0, DEVICE_INFO, nullptr, 0, iv, msg, sizeof msg);
  CHECK(n && msg[0] == 4);
  // a session given a sec_key logs in with flag 14; a bad one is refused
  Session s;
  auto rnd = [](void* o, size_t m) { memset(o, 7, m); };
  CHECK(s.begin("tuyaab12cd34ef56", "0123456789abcdef", "bf0123456789abcd", 4, rnd, "SECKEYfake012345"));
  Packets p;
  uint32_t seq;
  CHECK(s.info(&p, &seq) && p.pk[0][3] == 14);
  s.end();
  CHECK(!s.begin("tuyaab12cd34ef56", "0123456789abcdef", "bf0123456789abcd", 4, rnd, "bad"));
  CHECK(s.begin("tuyaab12cd34ef56", "0123456789abcdef", "bf0123456789abcd", 4, rnd, ""));
  CHECK(s.info(&p, &seq) && p.pk[0][3] == 4);
  s.end();
}

int main() {
  testPrimitives();
  testFrames();
  testSession();
  testAdvAndMapping();
  testCloud();
  testDescribe();
  testV4AndUnlock71();
  testSecurityV2();
  printf("\nTuya locks: %d checks passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
