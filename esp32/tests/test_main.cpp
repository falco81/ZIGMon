// Native unit tests for the portable parts of the ZIGMon ESP32 Gateway firmware.
// Run with esp32/tests/run.sh. Asserts the vectors of esp32/PROTOCOL.md section 7.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>

#include <initializer_list>
#include <utility>

#include "../ZigmonGateway/silent_logic.h"
#include "../ZigmonGateway/button_logic.h"
#include "../ZigmonGateway/core_authlogic.h"
#include "../ZigmonGateway/core_localevents.h"
#include "../ZigmonGateway/core_cfgschema.h"
#include "../ZigmonGateway/core_cliline.h"
#include "../ZigmonGateway/core_crypto.h"
#include "../ZigmonGateway/core_eventring.h"
#include "../ZigmonGateway/core_marker.h"
#include "../ZigmonGateway/core_netcfg.h"
#include "../ZigmonGateway/core_otalogic.h"
#include "../ZigmonGateway/core_proto.h"
#include "../ZigmonGateway/core_util.h"
#include "../ZigmonGateway/ble_power.h"
#include "../ZigmonGateway/led_logic.h"
#include "../ZigmonGateway/lock_item.h"
#include "../ZigmonGateway/yeelock_codes.h"
#include "../ZigmonGateway/yeelock_fast.h"
#include "../ZigmonGateway/yeelock_proto.h"
#include "../ZigmonGateway/core_zbnames_eui.h"
#include "../ZigmonGateway/radio_clash.h"

using namespace gw;

static int g_fail = 0, g_pass = 0;

#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

#define CHECK_STR(a, b)                                                                   \
  do {                                                                                    \
    std::string _a = (a), _b = (b);                                                       \
    if (_a == _b) g_pass++;                                                               \
    else { g_fail++; printf("  FAIL %s:%d: %s\n    got  %s\n    want %s\n", __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); } \
  } while (0)

static std::string hex(const uint8_t* p, size_t n) {
  char buf[256];
  toHex(p, n, buf);
  return buf;
}

// ---- section 7: request signature -----------------------------------------------------------
static void testRequestSig() {
  printf("request signature (PROTOCOL.md 7)\n");
  uint8_t key[32];
  for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
  const char* body = "{\"action\":\"unlock\",\"entity\":\"yeelock.front\"}";
  char bh[65];
  proto::bodyHash(body, strlen(body), bh);
  CHECK_STR(bh, "718db82c79edadd8a8b3967f1c4d93a9075fc9f46fb21626c56bacd21c1b6ca4");
  char sig[65];
  proto::requestSig(key, "POST", "/zigmon/v1/command", "1764340000",
                    "00112233445566778899aabbccddeeff", body, strlen(body), sig);
  CHECK_STR(sig, "9477fb4d74063d5884e02f074529b34194f46ebaa6559387c286c87c182ca83b");

  proto::bodyHash(nullptr, 0, bh);  // empty body hashes ""
  CHECK_STR(bh, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

  // Full verification path.
  proto::ReplayRing ring;
  uint32_t ts = 0;
  const uint32_t now = 1764340010;
  proto::Verdict v = proto::verifyRequest(key, ring, now, "POST", "/zigmon/v1/command",
                                          "1764340000", "00112233445566778899aabbccddeeff", sig,
                                          body, strlen(body), &ts);
  CHECK(v == proto::Verdict::Ok);
  CHECK(ts == 1764340000u);
  // Same request again: replay.
  v = proto::verifyRequest(key, ring, now, "POST", "/zigmon/v1/command", "1764340000",
                           "00112233445566778899aabbccddeeff", sig, body, strlen(body), &ts);
  CHECK(v == proto::Verdict::Replay);
  // Uppercase signature is accepted (hex is case-insensitive on the wire).
  {
    proto::ReplayRing r2;
    std::string up = sig;
    for (auto& c : up) c = (char)toupper(c);
    v = proto::verifyRequest(key, r2, now, "POST", "/zigmon/v1/command", "1764340000",
                             "00112233445566778899aabbccddeeff", up.c_str(), body, strlen(body), &ts);
    CHECK(v == proto::Verdict::Ok);
  }
  // Tampered body, path, method, ts.
  {
    proto::ReplayRing r3;
    const char* bad = "{\"action\":\"open\",\"entity\":\"yeelock.front\"}";
    CHECK(proto::verifyRequest(key, r3, now, "POST", "/zigmon/v1/command", "1764340000",
                               "00112233445566778899aabbccddeeff", sig, bad, strlen(bad), &ts) ==
          proto::Verdict::BadSig);
    CHECK(proto::verifyRequest(key, r3, now, "POST", "/zigmon/v1/command?x=1", "1764340000",
                               "00112233445566778899aabbccddeeff", sig, body, strlen(body), &ts) ==
          proto::Verdict::BadSig);
    CHECK(proto::verifyRequest(key, r3, now, "GET", "/zigmon/v1/command", "1764340000",
                               "00112233445566778899aabbccddeeff", sig, body, strlen(body), &ts) ==
          proto::Verdict::BadSig);
    CHECK(proto::verifyRequest(key, r3, now, "POST", "/zigmon/v1/command", "1764340001",
                               "00112233445566778899aabbccddeeff", sig, body, strlen(body), &ts) ==
          proto::Verdict::BadSig);
    // A bad signature must not burn the nonce: the genuine request still passes afterwards.
    CHECK(proto::verifyRequest(key, r3, now, "POST", "/zigmon/v1/command", "1764340000",
                               "00112233445566778899aabbccddeeff", sig, body, strlen(body), &ts) ==
          proto::Verdict::Ok);
  }
  // Skew: clock set, 121 s away -> refused; 120 s -> fine (sig checked after skew).
  {
    proto::ReplayRing r4;
    CHECK(proto::verifyRequest(key, r4, 1764340000 + 121, "POST", "/zigmon/v1/command", "1764340000",
                               "00112233445566778899aabbccddeeff", sig, body, strlen(body), &ts) ==
          proto::Verdict::Skew);
    CHECK(proto::verifyRequest(key, r4, 1764340000 - 121, "POST", "/zigmon/v1/command", "1764340000",
                               "00112233445566778899aabbccddeeff", sig, body, strlen(body), &ts) ==
          proto::Verdict::Skew);
    CHECK(proto::verifyRequest(key, r4, 1764340000 + 120, "POST", "/zigmon/v1/command", "1764340000",
                               "00112233445566778899aabbccddeeff", sig, body, strlen(body), &ts) ==
          proto::Verdict::Ok);
  }
  // Clock not set: any ts is taken (after the signature checks).
  {
    proto::ReplayRing r5;
    CHECK(proto::verifyRequest(key, r5, 1000, "POST", "/zigmon/v1/command", "1764340000",
                               "00112233445566778899aabbccddeeff", sig, body, strlen(body), &ts) ==
          proto::Verdict::Ok);
  }
  // Malformed headers.
  {
    proto::ReplayRing r6;
    CHECK(proto::verifyRequest(key, r6, now, "POST", "/p", nullptr, "00112233445566778899aabbccddeeff",
                               sig, "", 0, &ts) == proto::Verdict::BadHeaders);
    CHECK(proto::verifyRequest(key, r6, now, "POST", "/p", "17643x0000", "00112233445566778899aabbccddeeff",
                               sig, "", 0, &ts) == proto::Verdict::BadHeaders);
    CHECK(proto::verifyRequest(key, r6, now, "POST", "/p", "1764340000", "0011", sig, "", 0, &ts) ==
          proto::Verdict::BadHeaders);
    CHECK(proto::verifyRequest(key, r6, now, "POST", "/p", "1764340000", "00112233445566778899aabbccddeefg",
                               sig, "", 0, &ts) == proto::Verdict::BadHeaders);
    CHECK(proto::verifyRequest(key, r6, now, "POST", "/p", "1764340000", "00112233445566778899aabbccddeeff",
                               "abc", "", 0, &ts) == proto::Verdict::BadHeaders);
  }
}

static void testResponseSig() {
  printf("response signature\n");
  uint8_t key[32];
  for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
  const char* body = "{\"ok\":true,\"job\":\"j1\"}";
  char sig[65];
  proto::responseSig(key, "00112233445566778899aabbccddeeff", 202, body, strlen(body), sig);
  // Computed independently with Python's hmac/hashlib.
  CHECK_STR(sig, "6824610d10be8ab28a3c1b7e651f4deeba285b2471073559e2db578e0f141325");
}

// ---- section 7: pairing proof ---------------------------------------------------------------
static void testPairing() {
  printf("pairing proof (PROTOCOL.md 7) and the pairing gate\n");
  std::string fp, nonce;
  for (int i = 0; i < 32; i++) fp += "ab";
  for (int i = 0; i < 16; i++) nonce += "0f";
  char proof[65];
  proto::pairProof("482913", fp.c_str(), nonce.c_str(), proof);
  CHECK_STR(proof, "268cac3700bba1a1cc76025483c59235fd45de76a55bad403a3d66a597bdd59a");

  PairGate g;
  CHECK(g.attempt(proof, fp.c_str(), nonce.c_str(), 100) == PairGate::NO_CODE);
  CHECK(g.start(100, 482913));
  CHECK_STR(g.code(), "482913");
  CHECK(g.active(100));
  CHECK(g.expiresIn(100) == 600);
  CHECK(g.attempt(proof, fp.c_str(), nonce.c_str(), 101) == PairGate::OK);
  // Single use.
  CHECK(g.attempt(proof, fp.c_str(), nonce.c_str(), 102) == PairGate::NO_CODE);
  // Code with leading zeros keeps 6 digits.
  CHECK(g.start(200, 42));
  CHECK_STR(g.code(), "000042");
  // Expiry: after 600 s the code is refused (and spent).
  CHECK(g.start(300, 482913));
  CHECK(g.attempt(proof, fp.c_str(), nonce.c_str(), 900) == PairGate::EXPIRED);
  CHECK(!g.active(900));
  // A wrong proof spends the code too.
  CHECK(g.start(1000, 482913));
  std::string bad(64, '0');
  CHECK(g.attempt(bad.c_str(), fp.c_str(), nonce.c_str(), 1001) == PairGate::BAD_PROOF);
  CHECK(g.attempt(proof, fp.c_str(), nonce.c_str(), 1002) == PairGate::NO_CODE);
  // Five wrong proofs lock pairing for 15 minutes.
  PairGate h;
  for (int i = 0; i < 5; i++) {
    CHECK(h.start(2000 + i, 482913));
    CHECK(h.attempt(bad.c_str(), fp.c_str(), nonce.c_str(), 2000 + i) == PairGate::BAD_PROOF);
  }
  CHECK(!h.start(2010, 482913));
  CHECK(h.lockedFor(2010) > 800);
  CHECK(h.attempt(proof, fp.c_str(), nonce.c_str(), 2010) == PairGate::LOCKED);
  CHECK(h.start(2004 + 900, 482913));
  CHECK(h.attempt(proof, fp.c_str(), nonce.c_str(), 2004 + 901) == PairGate::OK);
}

// ---- section 7: Yeelock packets -------------------------------------------------------------
static void testYeelock() {
  printf("Yeelock packets (PROTOCOL.md 7)\n");
  uint8_t key[32];
  size_t kl = yeelock::parseSignKey("00112233445566778899aabbccddeeff", key);
  CHECK(kl == 16);
  uint8_t p[20];
  yeelock::buildTimePacket(p, 0x5c84ff2f, key, kl);
  CHECK_STR(hex(p, 20), "08405c84ff2f55748c652e3c83fc10a7cddc7c9f");
  yeelock::buildActionPacket(p, 0x5c84ff2f, yeelock::MODE_UNLOCK, key, kl);
  CHECK_STR(hex(p, 20), "01505c84ff2f01674720aeda9918f538e1471bca");
  // The other modes, computed independently with Python.
  yeelock::buildActionPacket(p, 0x5c84ff2f, yeelock::MODE_OPEN, key, kl);
  CHECK_STR(hex(p, 20), "01505c84ff2f0079fe2c69af14b432f22845a8e0");
  yeelock::buildActionPacket(p, 0x5c84ff2f, yeelock::MODE_LOCK, key, kl);
  CHECK_STR(hex(p, 20), "01505c84ff2f026a65780114a9a0d3e21204a637");

  // Key parsing: case, separators, bounds.
  uint8_t k2[32];
  CHECK(yeelock::parseSignKey("00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF", k2) == 16);
  CHECK(memcmp(k2, key, 16) == 0);
  CHECK(yeelock::parseSignKey("0011223344556677", k2) == 8);       // 8 bytes: minimum
  CHECK(yeelock::parseSignKey("00112233445566", k2) == 0);         // 7 bytes
  CHECK(yeelock::parseSignKey("001122334455667", k2) == 0);        // odd
  CHECK(yeelock::parseSignKey("zz112233445566778899", k2) == 0);   // not hex
  CHECK(yeelock::parseSignKey(std::string(64, 'a').c_str(), k2) == 32);
  CHECK(yeelock::parseSignKey(std::string(66, 'a').c_str(), k2) == 0);
  CHECK(yeelock::parseSignKey("", k2) == 0);
  CHECK(yeelock::isValidSn("TEST0001"));
  CHECK(!yeelock::isValidSn("EL_TEST"));
  CHECK(!yeelock::isValidSn("abc"));
  // (1.3.5, PROTOCOL.md 21) an EUI64 in any of its forms, one way
  {
    char k[17];
    CHECK(zbnames::normEui("0x00158d0001a2b3c4", k) && strcmp(k, "00158D0001A2B3C4") == 0);
    CHECK(zbnames::normEui("00:15:8D:00:01:A2:B3:C4", k) && strcmp(k, "00158D0001A2B3C4") == 0);
    CHECK(zbnames::normEui("403802FFFEE21A7A", k) && strcmp(k, "403802FFFEE21A7A") == 0);
    CHECK(!zbnames::normEui("0x00158d0001a2b3", k));
    CHECK(!zbnames::normEui("0x00158d0001a2b3c4ff", k));
    CHECK(!zbnames::normEui("0x00158d0001a2b3zz", k));
    CHECK(!zbnames::normEui(nullptr, k));
    // (1.5.4) the Zigbee monitor's pairing: by IEEE, by the short address (only a unique one), the type
    zbnames::Entry e[3] = {};
    const char* eu[3] = {"00158D0001A2B3C4", "403802FFFEE21A7A", "00124B0000000001"};
    uint16_t nw[3] = {0x1234, 0x0000, 0x1234};
    for (int i = 0; i < 3; i++) {
      strcpy(e[i].eui, eu[i]);
      e[i].ieee = zbnames::euiValue(e[i].eui);
      e[i].nwk = nw[i];
    }
    e[1].type = zbnames::typeOf("coordinator");
    CHECK(e[0].ieee == 0x00158D0001A2B3C4ull && e[1].ieee == 0x403802FFFEE21A7Aull);
    CHECK(zbnames::findIeee(e, 3, 0x403802FFFEE21A7Aull) == &e[1] && !zbnames::findIeee(e, 3, 0) && !zbnames::findIeee(e, 3, 7));
    CHECK(zbnames::findNwk(e, 3, 0x0000) == &e[1] && !zbnames::findNwk(e, 3, 0x1234));   // two have 0x1234: neither
    e[2].nwk = zbnames::NO_NWK;
    CHECK(zbnames::findNwk(e, 3, 0x1234) == &e[0] && !zbnames::findNwk(e, 3, zbnames::NO_NWK) && !zbnames::findNwk(e, 3, 0xFFFC));
    CHECK(e[1].type == zbnames::T_COORDINATOR && zbnames::typeOf("router") == zbnames::T_ROUTER &&
          zbnames::typeOf("end") == zbnames::T_END && zbnames::typeOf("x") == zbnames::T_UNKNOWN && zbnames::typeOf(nullptr) == 0);
    CHECK(strcmp(zbnames::typeName(zbnames::T_END), "end device") == 0 && !*zbnames::typeName(0));
  }
  // (1.10.0) what ZIGMon's network map has around a coordinator: its children (end devices whose parent it is), its router
  // neighbours, and nothing of the rest; a device's own parent; bounded lists
  {
    zbnames::Entry e[6] = {};
    const char* eu[6] = {"00124B0000000A01", "00124B0000000B01", "A4C1380000000C01", "A4C1380000000C02", "A4C1380000000D01", "00124B0000000B02"};
    uint8_t ty[6] = {zbnames::T_COORDINATOR, zbnames::T_ROUTER, zbnames::T_END, zbnames::T_END, zbnames::T_END, zbnames::T_ROUTER};
    for (int i = 0; i < 6; i++) {
      strcpy(e[i].eui, eu[i]);
      e[i].ieee = zbnames::euiValue(e[i].eui);
      e[i].type = ty[i];
      e[i].lqi = -1;
    }
    const uint64_t co = e[0].ieee, r1 = e[1].ieee;
    e[1].parent = co; e[1].lqi = 200; e[1].rel = zbnames::REL_NEIGHBOUR;   // a router reaching the coordinator best
    e[2].parent = co; e[2].lqi = 120; e[2].rel = zbnames::REL_CHILD;       // two end devices: one the coordinator's child,
    e[3].parent = r1; e[3].lqi = 90; e[3].rel = zbnames::REL_CHILD;        // ... one the router's
    e[4].parent = co; e[4].rel = zbnames::relOf("child");                  // no LQI sent
    e[5].parent = r1; e[5].lqi = 60; e[5].rel = zbnames::relOf("neighbour");
    zbnames::Around a;
    zbnames::around(e, 6, co, &a);
    CHECK(a.nChild == 2 && a.child[0] == 2 && a.child[1] == 4 && a.nNeigh == 1 && a.neigh[0] == 1 && a.parent == -1);
    zbnames::around(e, 6, r1, &a);
    CHECK(a.nChild == 1 && a.child[0] == 3 && a.nNeigh == 1 && a.neigh[0] == 5 && a.parent == 0 && a.parentLqi == 200);
    zbnames::around(e, 6, 0, &a);
    CHECK(a.nChild == 0 && a.nNeigh == 0 && a.parent == -1);
    CHECK(zbnames::relOf("neighbor") == zbnames::REL_NEIGHBOUR && zbnames::relOf("x") == zbnames::REL_NONE && zbnames::relOf(nullptr) == 0);
    // bounded: 70 end devices under one parent, 64 listed
    static zbnames::Entry many[71];
    memset(many, 0, sizeof many);
    many[0].ieee = 1;
    for (int i = 1; i < 71; i++) { many[i].ieee = 100 + i; many[i].parent = 1; many[i].type = zbnames::T_END; }
    zbnames::around(many, 71, 1, &a);
    CHECK(a.nChild == 64 && a.nNeigh == 0);
  }
  // (1.5.4) radio submodules that cannot run together
  {
    static const char* on[4];
    static size_t nOn;
    auto isOn = [](const char* id) {
      for (size_t i = 0; i < nOn; i++)
        if (!strcmp(on[i], id)) return true;
      return false;
    };
    nOn = 0;
    CHECK(!radioclash::with("blelr", isOn) && !radioclash::with("zbmon", isOn) && !radioclash::yields("blelr", isOn));
    on[nOn++] = "zbmon";
    on[nOn++] = "rfguard";
    CHECK(radioclash::with("blelr", isOn) && !strcmp(radioclash::with("blelr", isOn), "zbmon"));
    CHECK(!radioclash::with("gpower", isOn) && !radioclash::with("rfguard", isOn) && !radioclash::with("rangetest", isOn));
    on[nOn++] = "blelr";   // both on (from before the rule): Bluetooth long range gives way, the monitor does not
    CHECK(radioclash::yields("blelr", isOn) && !radioclash::yields("zbmon", isOn) && !strcmp(radioclash::with("zbmon", isOn), "blelr"));
    nOn = 0;
    on[nOn++] = "gpower";
    CHECK(!strcmp(radioclash::with("blelr", isOn), "gpower") && !radioclash::with(nullptr, isOn) && !radioclash::with("blelr", nullptr));
  }
  // (1.3.5) a lock not reached keeps the address it is known at; reached, the one it was reached at
  CHECK(strcmp(yeelock::keptAddr(false, "", "aa:bb:cc:dd:ee:ff"), "aa:bb:cc:dd:ee:ff") == 0);
  CHECK(strcmp(yeelock::keptAddr(true, "11:22:33:44:55:66", "aa:bb:cc:dd:ee:ff"), "11:22:33:44:55:66") == 0);
  CHECK(strcmp(yeelock::keptAddr(true, "", "aa:bb:cc:dd:ee:ff"), "aa:bb:cc:dd:ee:ff") == 0);
  CHECK(strcmp(yeelock::keptAddr(false, "", nullptr), "") == 0);
  // (1.3.5) found by its name, or - the scan response lost - by its known address
  CHECK(yeelock::scanIsLock("EL_B2mUwlqT", "aa:bb:cc:dd:ee:ff", "B2mUwlqT", nullptr));
  CHECK(yeelock::scanIsLock("EL_b2muwlqt", "", "B2mUwlqT", ""));
  CHECK(yeelock::scanIsLock("", "AA:BB:CC:DD:EE:FF", "B2mUwlqT", "aa:bb:cc:dd:ee:ff"));
  CHECK(!yeelock::scanIsLock("", "aa:bb:cc:dd:ee:00", "B2mUwlqT", "aa:bb:cc:dd:ee:ff"));
  CHECK(!yeelock::scanIsLock("", "aa:bb:cc:dd:ee:ff", "B2mUwlqT", ""));
  CHECK(!yeelock::scanIsLock("EL_OTHER123", "aa:bb:cc:dd:ee:00", "B2mUwlqT", "aa:bb:cc:dd:ee:ff"));
  CHECK(!yeelock::scanIsLock("EL_B2mUwlqT", "aa:bb:cc:dd:ee:ff", "", "aa:bb:cc:dd:ee:ff"));
  uint8_t n9[] = {0x09, 0x01};
  CHECK(yeelock::isTimeRequest(n9, 2));
  CHECK(!yeelock::isTimeRequest(n9 + 1, 1));
}

// ---- Yeelock notifications and the cloud request ---------------------------------------------
// (lock switch) a lock's own on/off switch: which entity event a save gives; a Yeelock key file's record
static void testLockItem() {
  using lockitem::savedEvent;
  CHECK(savedEvent(false, false, false) && strcmp(savedEvent(false, false, false), "added") == 0);
  CHECK(savedEvent(false, false, true) == nullptr);   // added switched off: ZIGMon never hears of it
  CHECK(strcmp(savedEvent(true, false, false), "state") == 0);
  CHECK(strcmp(savedEvent(true, false, true), "removed") == 0);
  CHECK(strcmp(savedEvent(true, true, false), "added") == 0);
  CHECK(savedEvent(true, true, true) == nullptr);      // edited while off: nothing to tell
  char nm[41], sn[21], why[64];
  uint8_t key[yeelock::KEY_MAX], kl = 9;
  CHECK(lockitem::yeelockKey("Front drawer", "EL_FAKE0001", "00112233445566778899aabbccddeeff", nm, sizeof nm, sn, sizeof sn,
                             key, &kl, why, sizeof why));
  CHECK_STR(nm, "Front drawer");
  CHECK_STR(sn, "FAKE0001");
  CHECK(kl == 16 && key[0] == 0x00 && key[15] == 0xff);
  CHECK(lockitem::yeelockKey(nullptr, "FAKE0002", "00:11:22:33:44:55:66:77", nm, sizeof nm, sn, sizeof sn, key, &kl, why, sizeof why));
  CHECK(nm[0] == 0 && kl == 8);
  CHECK(!lockitem::yeelockKey("x", "EL_", "0011223344556677", nm, sizeof nm, sn, sizeof sn, key, &kl, why, sizeof why));
  CHECK(strstr(why, "serial number") != nullptr && kl == 0);
  CHECK(!lockitem::yeelockKey("x", "FAKE 0003", "0011223344556677", nm, sizeof nm, sn, sizeof sn, key, &kl, why, sizeof why));
  CHECK(!lockitem::yeelockKey("x", "FAKE0003", "00112233445566", nm, sizeof nm, sn, sizeof sn, key, &kl, why, sizeof why));
  CHECK(strstr(why, "sign key") != nullptr && strstr(why, "001122") == nullptr);   // never the key in the reason
  CHECK(!lockitem::yeelockKey("x", "FAKE0003", "zz112233445566778899", nm, sizeof nm, sn, sizeof sn, key, &kl, why, sizeof why));
  CHECK(!lockitem::yeelockKey("x", "FAKE0003", "", nm, sizeof nm, sn, sizeof sn, key, &kl, why, sizeof why));
  CHECK(!lockitem::yeelockKey("a\x01b", "FAKE0003", "0011223344556677", nm, sizeof nm, sn, sizeof sn, key, &kl, why, sizeof why));
  CHECK(!lockitem::yeelockKey(std::string(41, 'n').c_str(), "FAKE0003", "0011223344556677", nm, sizeof nm, sn, sizeof sn, key, &kl,
                              why, sizeof why));
  CHECK(!lockitem::yeelockKey("x", "FAKE0003", std::string(101, 'a').c_str(), nm, sizeof nm, sn, sizeof sn, key, &kl, why, sizeof why));
}

static void testYeelockCodes() {
  printf("Yeelock notification decoder and cloud form encoding\n");
  using yeelock::Notif;
  const uint8_t n09[] = {0x09}, n02[] = {0x02, 0x00}, n03[] = {0x03}, n04[] = {0x04}, n05[] = {0x05, 0x01},
                nFF[] = {0xFF, 0x00}, n2540[] = {0x25, 0x40}, n2541[] = {0x25, 0x41}, nX[] = {0x77};
  CHECK(yeelock::decodeNotif(n09, 1) == Notif::TimeRequest);
  CHECK(yeelock::decodeNotif(n02, 2) == Notif::UnlockStart);
  CHECK(yeelock::decodeNotif(n03, 1) == Notif::UnlockDone);
  CHECK(yeelock::decodeNotif(n04, 1) == Notif::LockStart);
  CHECK(yeelock::decodeNotif(n05, 2) == Notif::LockDone);
  CHECK(yeelock::decodeNotif(nFF, 2) == Notif::SignInvalid);
  CHECK(yeelock::decodeNotif(n2540, 2) == Notif::InvalidOpcode);
  CHECK(yeelock::decodeNotif(n2541, 2) == Notif::Unknown);
  CHECK(yeelock::decodeNotif(n2540, 1) == Notif::Unknown);   // 0x25 alone
  CHECK(yeelock::decodeNotif(nX, 1) == Notif::Unknown);
  CHECK(yeelock::decodeNotif(nX, 0) == Notif::None);
  CHECK_STR(yeelock::notifName(Notif::SignInvalid), "TX_SIGN_INVALID");

  // unlock: UNLOCK_START, UNLOCK_CMP -> done, unlocked
  {
    yeelock::Outcome o;
    CHECK(!o.feed(Notif::TimeRequest, 1));
    CHECK(!o.feed(Notif::UnlockStart, 1));
    CHECK(o.feed(Notif::UnlockDone, 1));
    CHECK(o.ok() && o.unlocked && !o.locked);
    CHECK_STR(o.message(1), "unlocked");
  }
  // open (temp unlock): ends with LOCK_CMP, so "locked"
  {
    yeelock::Outcome o;
    CHECK(!o.feed(Notif::UnlockStart, 0));
    CHECK(!o.feed(Notif::UnlockDone, 0));
    CHECK(!o.feed(Notif::LockStart, 0));
    CHECK(o.feed(Notif::LockDone, 0));
    CHECK(o.ok() && o.unlocked && o.locked);
    CHECK_STR(o.message(0), "opened, locked again");
  }
  // lock
  {
    yeelock::Outcome o;
    CHECK(!o.feed(Notif::LockStart, 2));
    CHECK(o.feed(Notif::LockDone, 2));
    CHECK_STR(o.message(2), "locked");
  }
  // wrong key: finished at once, not ok, clear message
  {
    yeelock::Outcome o;
    CHECK(o.feed(Notif::SignInvalid, 1));
    CHECK(!o.ok());
    CHECK(std::string(o.message(1)).find("wrong sign key") == 0);
  }
  {
    yeelock::Outcome o;
    CHECK(o.feed(Notif::InvalidOpcode, 2));
    CHECK(!o.ok());
  }
  // time check (mode 3): any answer ends it
  {
    yeelock::Outcome o;
    CHECK(o.feed(Notif::Unknown, 3));
    CHECK(o.ok());
    CHECK_STR(o.message(3), "reachable, key OK");
  }
  // nothing at all
  {
    yeelock::Outcome o;
    CHECK(!o.ok());
    CHECK_STR(o.message(1), "no answer from the lock");
  }

  // Form encoding (fake values only).
  char buf[400];
  CHECK(yeelock::formEncode("a b&c=d+e/f%~\xc4\x8d", buf, sizeof buf) != (size_t)-1);
  CHECK_STR(buf, "a+b%26c%3Dd%2Be%2Ff%25%7E%C4%8D");
  CHECK(yeelock::formEncode("abc", buf, 4) == 3);
  CHECK(yeelock::formEncode("abcd", buf, 4) == (size_t)-1);
  size_t n = yeelock::buildTokenBody("420", "123456789", "p@ss w&rd", buf, sizeof buf);
  CHECK(n != (size_t)-1 && n == strlen(buf));
  CHECK_STR(buf,
            "grant_type=password&client_id=yeeloc&client_secret=adb03414981961952ccf40a1b4031d12"
            "&username=123456789&password=p%40ss+w%26rd&zone=420");
  char small[60];
  CHECK(yeelock::buildTokenBody("420", "123456789", "secret", small, sizeof small) == (size_t)-1);
  bool wiped = true;
  for (char c : small) wiped = wiped && c == 0;
  CHECK(wiped);
  CHECK(yeelock::validZone("420") && yeelock::validZone("1") && !yeelock::validZone("+420") &&
        !yeelock::validZone("") && !yeelock::validZone("12345"));
  CHECK(yeelock::validUsername("123456789") && yeelock::validUsername("someone@example.com") &&
        !yeelock::validUsername("12 3") && !yeelock::validUsername("123"));
}

// ---- PBKDF2 ---------------------------------------------------------------------------------
static void testPbkdf2() {
  printf("PBKDF2-HMAC-SHA256\n");
  uint8_t dk[64];
  crypto::pbkdf2Sha256((const uint8_t*)"passwd", 6, (const uint8_t*)"salt", 4, 1, dk, 64);
  // RFC 7914 section 11.
  CHECK_STR(hex(dk, 64),
            "55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc49ca9cccf179b645991664b39d77ef317c71b845b1e30bd509112041d3a19783");
  crypto::pbkdf2Sha256((const uint8_t*)"password", 8, (const uint8_t*)"salt", 4, 4096, dk, 32);
  CHECK_STR(hex(dk, 32), "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");
  // The firmware's parameters: 10000 rounds, 16-byte salt.
  uint8_t salt[16];
  for (int i = 0; i < 16; i++) salt[i] = (uint8_t)i;
  crypto::pbkdf2Sha256((const uint8_t*)"correct horse", 13, salt, 16, GW_PBKDF2_ROUNDS, dk, 32);
  CHECK_STR(hex(dk, 32), "e515070e0353a7db013961984b87babb9edccff4aadff4d081a0cfffc316e8bf");
}

// ---- replay ring ----------------------------------------------------------------------------
static void testReplayRing() {
  printf("replay ring\n");
  proto::ReplayRing r;
  uint8_t n[16] = {0};
  uint32_t t0 = 1764340000;
  CHECK(r.checkAndAdd(n, t0));
  CHECK(!r.checkAndAdd(n, t0));          // same nonce
  CHECK(!r.checkAndAdd(n, t0 + 299));    // still within 300 s of the first
  n[0] = 1;
  CHECK(r.checkAndAdd(n, t0 + 1));
  // Fill the ring with fresh nonces (64 total), all young.
  for (int i = 2; i < GW_REPLAY_RING; i++) {
    n[0] = (uint8_t)i;
    CHECK(r.checkAndAdd(n, t0 + 2));
  }
  CHECK(r.floor() == 0);
  // 65th: evicts the oldest (ts t0) and raises the floor to t0.
  n[0] = 200;
  CHECK(r.checkAndAdd(n, t0 + 3));
  CHECK(r.floor() == t0);
  // The evicted nonce (n=0 at t0) is refused by the floor even though it left the ring.
  n[0] = 0;
  CHECK(!r.checkAndAdd(n, t0));
  // Anything at or below the floor is refused.
  n[0] = 201;
  CHECK(!r.checkAndAdd(n, t0));
  // Entries expire: 301 s later the slots are reused without raising the floor.
  proto::ReplayRing r2;
  for (int i = 0; i < GW_REPLAY_RING; i++) {
    n[0] = (uint8_t)i;
    CHECK(r2.checkAndAdd(n, t0));
  }
  n[0] = 250;
  CHECK(r2.checkAndAdd(n, t0 + 301));
  CHECK(r2.floor() == 0);
  // Old nonce at a new ts: its slot expired, so it is accepted (the skew check guards it).
  n[0] = 0;
  CHECK(r2.checkAndAdd(n, t0 + 302));
}

// ---- event ring -----------------------------------------------------------------------------
struct Collected {
  std::vector<uint32_t> seqs;
  std::vector<std::string> states;
  std::vector<std::string> whats;
};
static void collectFn(const Event& e, void* ctx) {
  Collected* c = (Collected*)ctx;
  c->seqs.push_back(e.seq);
  c->states.push_back(e.state);
  c->whats.push_back(e.what);
}

static void testEventRing() {
  printf("event ring\n");
  EventRing r;
  CHECK(r.begin(4));
  bool gap = true;
  Collected c;
  CHECK(r.collect(0, 50, collectFn, &c, &gap) == 0);
  CHECK(!gap);
  CHECK(r.push("yeelock.a", "state", "", "{\"v\":1}", 0) == 1);
  CHECK(r.push("yeelock.a", "result", "j1", "{\"v\":2}", 0) == 2);
  CHECK(r.seq() == 2);
  CHECK(r.hasAfter(1));
  CHECK(!r.hasAfter(2));
  c = Collected();
  CHECK(r.collect(0, 50, collectFn, &c, &gap) == 2);
  CHECK(!gap);
  CHECK(c.seqs.size() == 2 && c.seqs[0] == 1 && c.seqs[1] == 2);
  CHECK_STR(c.states[1], "{\"v\":2}");
  c = Collected();
  CHECK(r.collect(1, 50, collectFn, &c, &gap) == 1 && c.seqs[0] == 2);
  {
    // (1.3.7) every event name the gateway emits is kept whole: the radio page's requests were cut to "radio_mode_requ"
    EventRing w;
    CHECK(w.begin(4));
    const char* names[] = {"radio_mode_request", "radio_fw_request", "wifi_own_wanted", "localrule_fired", "gpio_received"};
    for (const char* n : names) {
      w.push("gateway", n, "", "{}", 0);
      Collected one;
      bool g2 = false;
      w.collect(w.seq() - 1, 1, collectFn, &one, &g2);
      CHECK(one.whats.size() == 1);
      if (one.whats.size() == 1) CHECK_STR(one.whats[0].c_str(), n);
    }
  }
  // Overflow: capacity 4, push 3 more (seq 3..5): seq 1 is gone.
  r.push("x", "state", "", "{}", 0);
  r.push("x", "state", "", "{}", 0);
  r.push("x", "state", "", "{}", 0);
  CHECK(r.oldestSeq() == 2);
  c = Collected();
  CHECK(r.collect(1, 50, collectFn, &c, &gap) == 4);
  CHECK(!gap);  // after=1 still continuous (2 is the oldest)
  c = Collected();
  CHECK(r.collect(0, 50, collectFn, &c, &gap) == 4);
  CHECK(gap);   // seq 1 was lost
  CHECK(c.seqs.front() == 2 && c.seqs.back() == 5);
  // A seq from the future (another boot): gap, and everything we have.
  c = Collected();
  CHECK(r.collect(99, 50, collectFn, &c, &gap) == 4);
  CHECK(gap);
  // Limit.
  c = Collected();
  CHECK(r.collect(1, 2, collectFn, &c, &gap) == 2 && c.seqs[1] == 3);
  // Oversized state is dropped whole, never cut into invalid JSON.
  std::string big(GW_EVENT_STATE_MAX + 10, 'x');
  r.push("x", "state", "", big.c_str(), 0);
  c = Collected();
  r.collect(5, 50, collectFn, &c, &gap);
  CHECK(c.states.size() == 1 && c.states[0].empty());
}

// ---- CLI tokenizer and line editor ------------------------------------------------------------
static std::vector<std::string> tok(const char* s, int* rc = nullptr) {
  char buf[300];
  strcpy(buf, s);
  char* argv[GW_CLI_MAX_ARGS];
  int n = cli::tokenize(buf, argv, GW_CLI_MAX_ARGS);
  if (rc) *rc = n;
  std::vector<std::string> v;
  for (int i = 0; i < n; i++) v.push_back(argv[i]);
  return v;
}

static std::string g_echo;
static void echoFn(const char* s, size_t n, void*) { g_echo.append(s, n); }

static void testCli() {
  printf("CLI tokenizer and line editor\n");
  auto v = tok("wifi set \"My Home Net\" 'pa ss\"word'");
  CHECK(v.size() == 4);
  if (v.size() == 4) {
    CHECK_STR(v[2], "My Home Net");
    CHECK_STR(v[3], "pa ss\"word");
  }
  v = tok("   status   ");
  CHECK(v.size() == 1 && v[0] == "status");
  v = tok("a\\ b \"c\\\"d\" e\"f g\"h");
  CHECK(v.size() == 3);
  if (v.size() == 3) {
    CHECK_STR(v[0], "a b");
    CHECK_STR(v[1], "c\"d");
    CHECK_STR(v[2], "ef gh");
  }
  v = tok("x \"\" y");
  CHECK(v.size() == 3 && v[1].empty());
  int rc;
  tok("wifi set \"unterminated", &rc);
  CHECK(rc == -1);
  tok("1 2 3 4 5 6 7 8 9 10 11 12 13", &rc);
  CHECK(rc == -2);
  v = tok("");
  CHECK(v.empty());
  v = tok("yeelock add \"Front drawer\" TEST0001 00112233445566778899aabbccddeeff");
  CHECK(v.size() == 5 && v[2] == "Front drawer");

  // Secret masking rules.
  static const cli::SecretRule rules[] = {{"wifi", "set", 3}, {"yeelock", "add", 4}};
  const char* l1 = "wifi set \"My Net\" secret";
  CHECK(cli::secretFrom(l1, strlen(l1), rules, 2) == strlen("wifi set \"My Net\" "));
  const char* l2 = "wifi set \"My Net\" ";
  CHECK(cli::secretFrom(l2, strlen(l2), rules, 2) == strlen(l2));
  const char* l3 = "wifi set \"My Ne";
  CHECK(cli::secretFrom(l3, strlen(l3), rules, 2) == (size_t)-1);
  const char* l3b = "wifi set \"My ";   // the space is inside the quoted SSID
  CHECK(cli::secretFrom(l3b, strlen(l3b), rules, 2) == (size_t)-1);
  const char* l3c = "wifi set My\\ ";
  CHECK(cli::secretFrom(l3c, strlen(l3c), rules, 2) == (size_t)-1);
  const char* l4 = "wifi scan";
  CHECK(cli::secretFrom(l4, strlen(l4), rules, 2) == (size_t)-1);

  // Editor: typing with backspace, CRLF, escape sequences, masking.
  cli::LineEditor ed;
  ed.setOutput(echoFn, nullptr);
  ed.setRules(rules, 2);
  g_echo.clear();
  const char* typed = "stt\x7f" "atus\x1b[A\x1bOB\r\n";
  int lines = 0;
  for (const char* p = typed; *p; p++) lines += ed.feed((uint8_t)*p) ? 1 : 0;
  CHECK(lines == 1);
  CHECK_STR(ed.line(), "status");
  bool done;
  // Feeding the LF of CRLF must not produce an empty second line.
  CHECK(!ed.feed('x'));
  ed.reset();

  g_echo.clear();
  const char* wifi = "wifi set Home pw12\x08" "3\r";
  done = false;
  for (const char* p = wifi; *p; p++) done = ed.feed((uint8_t)*p) || done;
  CHECK(done);
  CHECK_STR(ed.line(), "wifi set Home pw13");
  CHECK(g_echo.find("pw") == std::string::npos);   // never echoed
  CHECK(g_echo.find("wifi set Home ") == 0);
  CHECK(g_echo.find("****") != std::string::npos);

  // Redraw (after a log line) masks exactly like the live echo.
  for (const char* p = "wifi set \"My Net\" abc"; *p; p++) ed.feed((uint8_t)*p);
  g_echo.clear();
  ed.redraw("> ");
  CHECK_STR(g_echo, "> wifi set \"My Net\" ***");
  ed.reset();

  // Password mode echoes '*' only.
  g_echo.clear();
  ed.setPasswordMode(true);
  for (const char* p = "hunter22\n"; *p; p++) ed.feed((uint8_t)*p);
  CHECK_STR(ed.line(), "hunter22");
  CHECK(g_echo.find("hunter") == std::string::npos);
  ed.setPasswordMode(false);

  // UTF-8: backspace drops the whole character.
  g_echo.clear();
  for (const char* p = "k\xc5\xaf\x7f" "o\r"; *p; p++) ed.feed((uint8_t)*p);
  CHECK_STR(ed.line(), "ko");

  // Ctrl-C drops the line; overflow is flagged.
  for (const char* p = "junk\x03ok\r"; *p; p++) ed.feed((uint8_t)*p);
  CHECK_STR(ed.line(), "ok");
  for (int i = 0; i < GW_CLI_LINE_MAX + 20; i++) ed.feed('a');
  ed.feed('\r');
  CHECK(ed.overflowed());
  CHECK(ed.length() == GW_CLI_LINE_MAX);
}

// ---- sessions and the login throttle --------------------------------------------------------------
static void testAuth() {
  printf("sessions, CSRF, login throttle\n");
  SessionTable t;
  char tok1[33], csrf1[33];
  t.create(10, tok1, csrf1);
  CHECK(strlen(tok1) == 32 && isHex(tok1, 32, true));
  int s = t.find(tok1, 11);
  CHECK(s >= 0);
  CHECK(t.csrfOk(s, csrf1));
  CHECK(!t.csrfOk(s, tok1));
  CHECK(!t.csrfOk(s, ""));
  CHECK(t.find("0123456789abcdef0123456789abcdef", 11) < 0);
  CHECK(t.find(tok1, 10 + GW_SESSION_TTL_S) < 0);   // 12 h later: gone
  // Four slots; a fifth evicts the oldest.
  char tk[5][33], cs[33];
  for (int i = 0; i < 5; i++) t.create(100 + i, tk[i], cs);
  CHECK(t.find(tk[0], 200) < 0);
  for (int i = 1; i < 5; i++) CHECK(t.find(tk[i], 200) >= 0);
  CHECK(t.count(200) == 4);
  t.remove(t.find(tk[1], 200));
  CHECK(t.find(tk[1], 200) < 0);

  LoginThrottle l;
  for (int i = 0; i < 4; i++) { l.failed(1000); CHECK(l.waitLeft(1000) == 0); }
  l.failed(1000);
  CHECK(l.waitLeft(1000) == 60);
  CHECK(l.waitLeft(1060) == 0);
  l.failed(1060);
  CHECK(l.waitLeft(1060) == 120);
  uint32_t now = 1200;
  for (int i = 0; i < 10; i++) { l.failed(now); now += l.waitLeft(now); }
  CHECK(l.waitLeft(now - 1) <= 3600);
  l.failed(now);
  CHECK(l.waitLeft(now) == 3600);
  l.succeeded();
  CHECK(l.waitLeft(now) == 0 && l.fails() == 0);

  // The password asked again by a logged-in session: throttled as a login, a wrong one counted (it was neither)
  struct Pw { static bool check(const char* p) { return p && strcmp(p, "right-one") == 0; } };
  LoginThrottle rt;
  uint32_t w = 99;
  CHECK(recheckPassword(rt, 5000, Pw::check, "right-one", &w) == Recheck::Ok && w == 0 && rt.fails() == 0);
  for (int i = 0; i < 4; i++) CHECK(recheckPassword(rt, 5000, Pw::check, "guess", &w) == Recheck::Bad && w == 0);
  CHECK(recheckPassword(rt, 5000, Pw::check, "guess", &w) == Recheck::Bad && w == 60);   // the fifth locks
  CHECK(rt.waitLeft(5000) == 60);
  // locked: even the right password waits (no guesses during the lock), and the login sees the same lock
  CHECK(recheckPassword(rt, 5010, Pw::check, "right-one", &w) == Recheck::Locked && w == 50);
  CHECK(recheckPassword(rt, 5060, Pw::check, "right-one", &w) == Recheck::Ok && rt.fails() == 5);
  CHECK(recheckPassword(rt, 5060, Pw::check, nullptr, &w) == Recheck::Bad && w == 120);
}

// ---- (1.15.5, PROTOCOL.md 27) single sign-on from ZIGMon: the one-time tokens ---------------------------
static void testSso() {
  printf("single sign-on: one-time tokens\n");
  // base64url (RFC 4648 section 10's vectors, in the URL alphabet, no padding)
  char b[64];
  CHECK(base64url((const uint8_t*)"", 0, b) == 0 && b[0] == 0);
  base64url((const uint8_t*)"f", 1, b); CHECK_STR(b, "Zg");
  base64url((const uint8_t*)"fo", 2, b); CHECK_STR(b, "Zm8");
  base64url((const uint8_t*)"foo", 3, b); CHECK_STR(b, "Zm9v");
  base64url((const uint8_t*)"foobar", 6, b); CHECK_STR(b, "Zm9vYmFy");
  const uint8_t hi[3] = {0xfb, 0xff, 0xbf};
  base64url(hi, 3, b); CHECK_STR(b, "-_-_");   // the URL alphabet: never + / =
  uint8_t r32[32];
  for (int i = 0; i < 32; i++) r32[i] = (uint8_t)(i * 37 + 5);
  CHECK(base64url(r32, 32, b) == SsoTokens::TOKEN_LEN && ssoTokenShape(b));
  CHECK(!ssoTokenShape("") && !ssoTokenShape(nullptr) && !ssoTokenShape("abc"));
  std::string t43(43, 'A');
  CHECK(ssoTokenShape(t43.c_str()));
  CHECK(!ssoTokenShape((t43 + "A").c_str()));
  t43[5] = '+';
  CHECK(!ssoTokenShape(t43.c_str()));

  SsoTokens s;
  char t1[44], t2[44];
  for (int i = 0; i < 32; i++) r32[i] = (uint8_t)i;
  s.issue(100, r32, t1);
  CHECK(strlen(t1) == 43 && ssoTokenShape(t1));
  CHECK(s.count(100) == 1);
  // single use
  CHECK(s.consume(t1, 105));
  CHECK(!s.consume(t1, 105));
  CHECK(s.count(105) == 0);
  // expiry: valid GW_SSO_TTL_S (30 s), not a second more
  r32[0] = 1;
  s.issue(200, r32, t2);
  CHECK(!s.consume(t2, 200 + GW_SSO_TTL_S));
  CHECK(s.count(200 + GW_SSO_TTL_S) == 0);
  r32[0] = 2;
  s.issue(300, r32, t2);
  CHECK(s.consume(t2, 300 + GW_SSO_TTL_S - 1));
  // nothing else opens it: another token, a prefix, the token with more after it, empty, null
  r32[0] = 3;
  s.issue(400, r32, t2);
  std::string other(t2);
  other[0] = other[0] == 'A' ? 'B' : 'A';
  CHECK(!s.consume(other.c_str(), 401));
  CHECK(!s.consume(std::string(t2, 42).c_str(), 401));
  CHECK(!s.consume((std::string(t2) + "x").c_str(), 401));
  CHECK(!s.consume("", 401) && !s.consume(nullptr, 401));
  CHECK(s.consume(t2, 401));   // the failures above did not spend it
  // a wiped (free) slot is all zeros: an all-zero "token" of the right length does not match it
  CHECK(!s.consume(std::string(43, '\0').c_str(), 402));
  // at most GW_SSO_MAX outstanding: a new one evicts the oldest
  char many[GW_SSO_MAX + 1][44];
  for (int i = 0; i <= GW_SSO_MAX; i++) {
    r32[0] = (uint8_t)(10 + i);
    s.issue(500, r32, many[i]);   // the same second: the order they were issued in decides
  }
  CHECK(s.count(500) == GW_SSO_MAX);
  CHECK(!s.consume(many[0], 501));
  for (int i = 1; i <= GW_SSO_MAX; i++) CHECK(s.consume(many[i], 501));
  // clear() (unpairing, a new password) drops them all
  s.issue(600, r32, t1);
  s.clear();
  CHECK(!s.consume(t1, 600) && s.count(600) == 0);
  // the constant-time compare it uses: the whole expected length is walked, a length mismatch is a mismatch
  CHECK(ctStrEqual(t1, 43, t1, 43));
  CHECK(!ctStrEqual(t1, 42, t1, 43));
  CHECK(!ctStrEqual("", 0, t1, 43));
}

// ---- utilities --------------------------------------------------------------------------------------
static void testUtil() {
  printf("utilities\n");
  CHECK(ctEqual("abc", "abc", 3));
  CHECK(!ctEqual("abc", "abd", 3));
  CHECK(ctStrEqual("secret", 6, "secret", 6));
  CHECK(!ctStrEqual("secre", 5, "secret", 6));
  CHECK(!ctStrEqual("secrets", 7, "secret", 6));
  char m[16];
  CHECK_STR(maskSecret("", m, sizeof m), "not set");
  CHECK_STR(maskSecret("hunter22", m, sizeof m), "set (..22)");
  CHECK_STR(maskSecret("abc", m, sizeof m), "set");
  uint8_t ip[4];
  CHECK(parseIPv4("192.168.1.50", ip) && ip[0] == 192 && ip[3] == 50);
  CHECK(!parseIPv4("192.168.1", ip));
  CHECK(!parseIPv4("192.168.1.256", ip));
  CHECK(!parseIPv4("1.2.3.4.5", ip));
  CHECK(!parseIPv4("1..3.4", ip));
  CHECK(isSlug("front_drawer-2", 24));
  CHECK(!isSlug("Front", 24));
  CHECK(!isSlug("-x", 24));
  CHECK(isHostLabel("zigmon-gw-a1b2c3"));
  CHECK(!isHostLabel("zigmon-"));
  CHECK(!isHostLabel("zig.mon"));
  CHECK(isCleanText("Front drawer \xc5\xa1upl\xc3\xadk", 40));
  CHECK(!isCleanText("a\nb", 40));
  uint32_t u;
  CHECK(parseU32("4294967295", &u) && u == 4294967295u);
  CHECK(!parseU32("4294967296", &u));
  CHECK(!parseU32("-1", &u));
  uint32_t lo = 0, hi = 0;
  for (int i = 0; i < 2000; i++) {
    uint32_t r = crypto::randomBelow(10);
    if (r < 5) lo++; else hi++;
    CHECK(r < 10);
  }
  CHECK(lo > 800 && hi > 800);
  char rh[33];
  crypto::randomHex(rh, 16);
  CHECK(strlen(rh) == 32 && isHex(rh, 32, true));
}

// ---- network, time and format settings (core_netcfg.h) -------------------------------------------
static void testNetcfg() {
  using namespace gw::netcfg;
  printf("network settings: addresses, DNS, NTP, time zones, formats, TX power, TLS errors\n");
  uint8_t m[4], ip[4], gwy[4];
  CHECK(parseMask("255.255.255.0", m) && maskPrefix(m) == 24);
  CHECK(parseMask("255.255.252.0", m) && maskPrefix(m) == 22);
  CHECK(parseMask("255.0.0.0", m));
  CHECK(!parseMask("255.255.0.255", m));      // not contiguous
  CHECK(!parseMask("255.255.255.255", m));    // /32: no room for a host
  CHECK(!parseMask("0.0.0.0", m));
  CHECK(!parseMask("255.255.255.254", m));    // /31
  CHECK(!parseMask("nonsense", m));
  uint8_t mm[4] = {255, 0, 255, 0};
  CHECK(maskPrefix(mm) == -1);
  uint8_t d[4];
  CHECK(parseDns("1.1.1.1", d) && d[0] == 1);
  CHECK(parseDns("192.168.1.1", d));
  CHECK(!parseDns("0.0.0.0", d));
  CHECK(!parseDns("127.0.0.1", d));
  CHECK(!parseDns("224.0.0.251", d));
  CHECK(!parseDns("169.254.1.1", d));
  CHECK(!parseDns("8.8.8", d));
  parseIPv4("192.168.1.50", ip);
  parseIPv4("255.255.255.0", m);
  parseIPv4("192.168.1.1", gwy);
  CHECK(checkStatic(ip, m, gwy) == nullptr);
  parseIPv4("192.168.2.1", gwy);
  CHECK(checkStatic(ip, m, gwy) != nullptr);          // another subnet
  parseIPv4("192.168.1.255", ip);
  parseIPv4("192.168.1.1", gwy);
  CHECK(checkStatic(ip, m, gwy) != nullptr);          // broadcast
  parseIPv4("192.168.1.0", ip);
  CHECK(checkStatic(ip, m, gwy) != nullptr);          // network
  parseIPv4("192.168.1.1", ip);
  CHECK(checkStatic(ip, m, gwy) != nullptr);          // the same as the gateway
  parseIPv4("10.0.0.7", ip);
  parseIPv4("255.0.0.0", m);
  parseIPv4("10.200.0.1", gwy);
  CHECK(checkStatic(ip, m, gwy) == nullptr);
  uint8_t zero[4] = {0, 0, 0, 0};
  CHECK(isZeroIp(zero) && !isZeroIp(ip));

  CHECK(isHostName("api.yeeloc.com"));
  CHECK(isHostName("pool.ntp.org"));
  CHECK(isHostName("ntp1"));
  CHECK(isHostName("192.168.1.1"));
  CHECK(isHostName("a-b.c-d.example"));
  CHECK(!isHostName(""));
  CHECK(!isHostName("-bad.example"));
  CHECK(!isHostName("bad-.example"));
  CHECK(!isHostName("two..dots"));
  CHECK(!isHostName("trailing.dot."));
  CHECK(!isHostName("space here"));
  CHECK(!isHostName("under_score.com"));
  CHECK(!isHostName("1.2.3"));
  CHECK(!isHostName("1.2.3.999"));
  std::string longName(64, 'a');
  CHECK(!isHostName(longName.c_str()));
  uint16_t port = 0;
  CHECK(parsePort("443", &port) && port == 443);
  CHECK(parsePort("65535", &port) && port == 65535);
  CHECK(!parsePort("0", &port));
  CHECK(!parsePort("65536", &port));
  CHECK(!parsePort("80a", &port));
  char host[64];
  CHECK(parseHttpsUrl("https://api.yeeloc.com/", host, sizeof host, &port) && std::string(host) == "api.yeeloc.com" && port == 443);
  CHECK(parseHttpsUrl("https://example.com", host, sizeof host, &port) && port == 443);
  CHECK(parseHttpsUrl("https://example.com:8443/a/b?c=d", host, sizeof host, &port) && port == 8443);
  CHECK(parseHttpsUrl("https://10.0.0.1/x", host, sizeof host, &port) && std::string(host) == "10.0.0.1");
  CHECK(!parseHttpsUrl("http://example.com/", host, sizeof host, &port));
  CHECK(!parseHttpsUrl("https://", host, sizeof host, &port));
  CHECK(!parseHttpsUrl("https://exa mple.com/", host, sizeof host, &port));
  CHECK(!parseHttpsUrl("https://example.com:0/", host, sizeof host, &port));
  CHECK(!parseHttpsUrl("https://example.com:99999/", host, sizeof host, &port));
  CHECK(!parseHttpsUrl("https://example.com:/", host, sizeof host, &port));
  CHECK(!parseHttpsUrl("https://bad_host/", host, sizeof host, &port));
  CHECK(!parseHttpsUrl("https://example.com/\"x", host, sizeof host, &port));

  CHECK(checkNtpList(NTP_DEFAULTS, 3) == nullptr);
  const char* one[] = {"", "time.google.com", ""};
  CHECK(checkNtpList(one, 3) == nullptr);
  const char* none[] = {"", "", ""};
  CHECK(checkNtpList(none, 3) != nullptr);
  const char* dup[] = {"pool.ntp.org", "POOL.ntp.org", ""};
  CHECK(checkNtpList(dup, 3) != nullptr);
  const char* bad[] = {"pool.ntp.org", "not a host", ""};
  CHECK(checkNtpList(bad, 3) != nullptr);
  const char* four[] = {"a.b", "c.d", "e.f", "g.h"};
  CHECK(checkNtpList(four, 4) != nullptr);
  CHECK(validNtpInterval(5) && validNtpInterval(60) && validNtpInterval(1440));
  CHECK(!validNtpInterval(4) && !validNtpInterval(1441) && !validNtpInterval(0));

  CHECK(checkPosixTz(TZ_DEFAULT) == nullptr);
  CHECK_STR(TZ_DEFAULT, "CET-1CEST,M3.5.0,M10.5.0/3");
  CHECK(checkPosixTz("UTC0") == nullptr);
  CHECK(checkPosixTz("<+03>-3") == nullptr);
  CHECK(checkPosixTz("IST-5:30") == nullptr);
  CHECK(checkPosixTz("NST3:30NDT,M3.2.0,M11.1.0") == nullptr);
  CHECK(checkPosixTz("IST-2IDT,M3.4.4/26,M10.5.0") == nullptr);
  CHECK(checkPosixTz("EST5EDT") == nullptr);
  CHECK(checkPosixTz("XXX3YYY2,J60/2,300") == nullptr);
  CHECK(checkPosixTz("<-03>3<-02>,M10.1.0/0,M2.3.0/0") == nullptr);
  CHECK(checkPosixTz("") != nullptr);
  CHECK(checkPosixTz("Europe/Prague") != nullptr);     // an IANA name, not POSIX
  CHECK(checkPosixTz("CET") != nullptr);               // no offset
  CHECK(checkPosixTz("CE-1") != nullptr);              // name too short
  CHECK(checkPosixTz("CET-25") != nullptr);
  CHECK(checkPosixTz("CET-1CEST,M3.5.0") != nullptr);  // one rule only
  CHECK(checkPosixTz("CET-1CEST,M13.5.0,M10.5.0/3") != nullptr);
  CHECK(checkPosixTz("CET-1CEST,M3.6.0,M10.5.0/3") != nullptr);
  CHECK(checkPosixTz("CET-1CEST,M3.5.7,M10.5.0/3") != nullptr);
  CHECK(checkPosixTz("CET-1CEST,M3.5.0,M10.5.0/3 ") != nullptr);
  CHECK(checkPosixTz("CET-1:60") != nullptr);
  CHECK(checkPosixTz("<+0>-3") != nullptr);
  std::string longTz = "CET-1CEST,M3.5.0,M10.5.0/3" + std::string(40, 'x');
  CHECK(checkPosixTz(longTz.c_str()) != nullptr);
  size_t nz = 0;
  const TzPreset* zs = tzPresets(&nz);
  CHECK(nz >= 30);
  for (size_t i = 0; i < nz; i++) {
    if (checkPosixTz(zs[i].tz) != nullptr) { g_fail++; printf("  FAIL preset %s: %s\n", zs[i].name, zs[i].tz); }
    else g_pass++;
  }
  CHECK_STR(tzPresetName("CET-1CEST,M3.5.0,M10.5.0/3"), "Europe/Prague");
  CHECK(tzPresetName("XYZ-7") == nullptr);
  CHECK_STR(tzPresetByName("america/new_york"), "EST5EDT,M3.2.0,M11.1.0");
  CHECK(tzPresetByName("Mars/Olympus") == nullptr);

  uint8_t o = 9;
  CHECK(parseDateOrder("DMY", &o) && o == DMY);
  CHECK(parseDateOrder("mdy", &o) && o == MDY);
  CHECK(parseDateOrder("ymd", &o) && o == YMD);
  CHECK(!parseDateOrder("ydm", &o));
  CHECK_STR(dateOrderName(MDY), "mdy");
  CHECK_STR(dateOrderName(42), "dmy");
  char buf[32];
  formatDate(2026, 11, 8, DMY, buf, sizeof buf);
  CHECK_STR(buf, "8.11.2026");
  formatDate(2026, 11, 8, MDY, buf, sizeof buf);
  CHECK_STR(buf, "11/08/2026");
  formatDate(2026, 11, 8, YMD, buf, sizeof buf);
  CHECK_STR(buf, "2026-11-08");
  formatTime(14, 3, 5, false, buf, sizeof buf);
  CHECK_STR(buf, "14:03:05");
  formatTime(14, 3, 5, true, buf, sizeof buf);
  CHECK_STR(buf, "2:03:05 PM");
  formatTime(0, 0, 0, true, buf, sizeof buf);
  CHECK_STR(buf, "12:00:00 AM");
  formatTime(12, 30, 0, true, buf, sizeof buf);
  CHECK_STR(buf, "12:30:00 PM");
  CHECK(civilToEpoch(1970, 1, 1, 0, 0, 0) == 0);
  CHECK(civilToEpoch(2026, 11, 28, 12, 0, 0) == 1795867200LL);
  CHECK(civilToEpoch(2000, 2, 29, 0, 0, 0) == 951782400LL);

  size_t nt = 0;
  const int8_t* tx = txPowerSteps(&nt);
  CHECK(nt == 11 && tx[0] == 78 && tx[nt - 1] == 8);
  int q = -1;
  CHECK(parseTxPowerDbm("auto", &q) && q == 0);
  CHECK(parseTxPowerDbm("19.5", &q) && q == 78);
  CHECK(parseTxPowerDbm("19,5", &q) && q == 78);
  CHECK(parseTxPowerDbm("17", &q) && q == 68);
  CHECK(parseTxPowerDbm("8.5", &q) && q == 34);
  CHECK(!parseTxPowerDbm("20", &q));
  CHECK(!parseTxPowerDbm("19.4", &q));
  CHECK(!parseTxPowerDbm("-1", &q));
  CHECK(!parseTxPowerDbm("", &q));
  CHECK(validTxPower(0) && validTxPower(52) && !validTxPower(53));

  CHECK_STR(mbedtlsErrName(-0x7F00), "SSL_ALLOC_FAILED (out of memory)");
  CHECK_STR(mbedtlsErrName(-0x2700), "X509_CERT_VERIFY_FAILED");
  CHECK_STR(mbedtlsErrName(-0x1234), "");
  char fl[96];
  CHECK_STR(x509FlagsText(0, fl, sizeof fl), "");
  CHECK_STR(x509FlagsText(0x08, fl, sizeof fl), "not trusted");
  CHECK_STR(x509FlagsText(0x01 | 0x04 | 0x08, fl, sizeof fl), "expired, name mismatch, not trusted");
  CHECK_STR(x509FlagsText(0x200, fl, sizeof fl), "not yet valid");
  char tiny[8];
  x509FlagsText(0x01 | 0x08, tiny, sizeof tiny);
  CHECK_STR(tiny, "expired");
  CHECK(tlsOutOfMemory(-0x7F00, ""));
  CHECK(tlsOutOfMemory(0x7F00, ""));   // esp-tls captures the mbedTLS code positive (-ret)
  CHECK(tlsOutOfMemory(0, "ESP_ERR_MBEDTLS_SSL_SETUP_FAILED"));
  CHECK(tlsOutOfMemory(0, "ESP_ERR_NO_MEM"));
  CHECK(!tlsOutOfMemory(-0x2700, "ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED"));
  CHECK(!tlsOutOfMemory(0, nullptr));

  // whole sections
  AddrSettings as{};
  AddrInput ai{"static", "192.168.1.50", "255.255.255.0", "192.168.1.1", "manual", "1.1.1.1", "8.8.8.8"};
  CHECK(validateAddr(ai, as) == nullptr && !as.dhcp && as.dnsManual && as.dns2[0] == 8 && as.ip[3] == 50);
  ai.gw = "10.0.0.1";
  AddrSettings keep = as;
  CHECK(validateAddr(ai, as) != nullptr && memcmp(&as, &keep, sizeof as) == 0);   // untouched on error
  ai = AddrInput{"dhcp", "", "", "", "manual", "9.9.9.9", ""};
  CHECK(validateAddr(ai, as) == nullptr && as.dhcp && as.dnsManual && as.dns1[0] == 9 && isZeroIp(as.dns2));
  ai = AddrInput{"dhcp", "garbage", "", "", "auto", "", ""};
  CHECK(validateAddr(ai, as) == nullptr && as.dhcp && !as.dnsManual && isZeroIp(as.ip));
  ai = AddrInput{"dhcp", "", "", "", "manual", "", ""};
  CHECK(validateAddr(ai, as) != nullptr);                // manual DNS needs DNS 1
  ai = AddrInput{"dhcp", "", "", "", "manual", "1.1.1.1", "1.1.1"};
  CHECK(validateAddr(ai, as) != nullptr);
  ai = AddrInput{"auto", "", "", "", "auto", "", ""};
  CHECK(validateAddr(ai, as) != nullptr);
  ai = AddrInput{"static", "192.168.1.50", "255.255.255.0", "192.168.1.1", "auto", "", ""};
  CHECK(validateAddr(ai, as) == nullptr && !as.dnsManual);
  ai = AddrInput{"static", "192.168.1.50", "255.255.0.255", "192.168.1.1", "auto", "", ""};
  CHECK(validateAddr(ai, as) != nullptr);
  AddrSettings a1{}, a2{};
  AddrInput x1{"dhcp", "1.2.3.4", "", "", "auto", "", ""}, x2{"dhcp", "", "", "", "auto", "", ""};
  validateAddr(x1, a1);
  validateAddr(x2, a2);
  CHECK(sameAddr(a1, a2));                               // DHCP: the stored static fields don't matter
  x2.dnsMode = "manual"; x2.dns1 = "1.1.1.1";
  validateAddr(x2, a2);
  CHECK(!sameAddr(a1, a2));

  RadioSettings rs{};
  CHECK(validateRadio(RadioInput{"zigmon-gw-hall", "auto", true, true}, rs) == nullptr && rs.txPower == 0 &&
        std::string(rs.hostname) == "zigmon-gw-hall");
  CHECK(validateRadio(RadioInput{"zigmon-gw-hall", "15", false, false}, rs) == nullptr && rs.txPower == 60 && !rs.powerSave);
  CHECK(validateRadio(RadioInput{"Bad_Host", "auto", true, true}, rs) != nullptr);
  CHECK(validateRadio(RadioInput{"ok", "21", true, true}, rs) != nullptr);

  TimeSettings ts{};
  TimeInput ti{{"", "time.google.com", "192.168.1.1"}, 60, "Europe/Prague", "dmy", false};
  CHECK(validateTime(ti, ts) == nullptr);
  CHECK_STR(ts.ntp[0], "time.google.com");               // compacted
  CHECK_STR(ts.ntp[1], "192.168.1.1");                   // plain IPv4 servers are fine
  CHECK_STR(ts.ntp[2], "");
  CHECK_STR(ts.tz, "CET-1CEST,M3.5.0,M10.5.0/3");        // a preset name becomes its POSIX string
  ti.tz = "EST5EDT,M3.2.0,M11.1.0";
  ti.dateOrder = "mdy";
  ti.h12 = true;
  CHECK(validateTime(ti, ts) == nullptr && ts.dateOrder == MDY && ts.h12);
  ti.ntpMin = 2;
  CHECK(validateTime(ti, ts) != nullptr);
  ti.ntpMin = 60;
  ti.tz = "Europe/Nowhere";
  CHECK(validateTime(ti, ts) != nullptr);
  ti.tz = "UTC0";
  ti.dateOrder = "dym";
  CHECK(validateTime(ti, ts) != nullptr);
  ti.dateOrder = "ymd";
  ti.ntp[0] = "bad host"; 
  CHECK(validateTime(ti, ts) != nullptr);

  // safe apply: kept when connected after the grace time, reverted at the timeout
  SafeApply sa;
  CHECK(!sa.active() && sa.poll(10, true) == SafeApply::None);
  sa.start(100);
  CHECK(sa.active() && sa.left(100) == 60 && sa.left(130) == 30);
  CHECK(sa.poll(101, true) == SafeApply::None);          // the old link, still up
  CHECK(sa.poll(103, false) == SafeApply::None);
  CHECK(sa.poll(110, true) == SafeApply::Commit && !sa.active() && sa.outcome() == 1);
  CHECK(sa.poll(111, true) == SafeApply::None);
  sa.start(200);
  CHECK(sa.poll(259, false) == SafeApply::None);
  CHECK(sa.poll(260, false) == SafeApply::Revert && sa.outcome() == 2 && sa.left(260) == 0);
  sa.start(300, 1);
  CHECK(sa.left(300) == SafeApply::GRACE_S + 1);         // never shorter than the grace time
  sa.cancel();
  CHECK(!sa.active());
}

// ---- the Status LED (led_logic.h, led_write.h) ---------------------------------------------------
struct HwCall { char api; int pin, r, g, b; };   // api: 'r' rgbLedWrite, 'n' neopixelWrite
static std::vector<HwCall> g_hw;
void rgbLedWrite(uint8_t pin, uint8_t r, uint8_t g, uint8_t b) { g_hw.push_back({'r', pin, r, g, b}); }
void neopixelWrite(uint8_t pin, uint8_t r, uint8_t g, uint8_t b) { g_hw.push_back({'n', pin, r, g, b}); }
int ledDefaultPinNew();
int ledDefaultPinOld();
void ledOutNew(int pin, uint8_t r, uint8_t g, uint8_t b);
void ledOutOld(int pin, uint8_t r, uint8_t g, uint8_t b);
void ledOutForgetNew();
// (1.0.2) the second LED: pinMode / digitalWrite recorded
static const int INPUT_ = 0x01, OUTPUT_ = 0x03;   // as in Arduino.h
struct PinCall { char what; int pin, val; };      // what: 'm' pinMode, 'w' digitalWrite
static std::vector<PinCall> g_pins;
void pinMode(uint8_t pin, uint8_t mode) { g_pins.push_back({'m', pin, mode}); }
void digitalWrite(uint8_t pin, uint8_t val) { g_pins.push_back({'w', pin, val}); }
void led2WriteNew(int pin, bool low, bool lit);
void led2LevelNew(int pin, bool high);
void led2ReleaseNew();
void led2HoldNew(int pin);

static void testLed() {
  using namespace gw::led;
  printf("status LED: pins, brightness, colours\n");
  // the S3 (N16R8: octal PSRAM)
  CHECK(pinProblem(-1, T_ESP32S3, -1) == nullptr);
  CHECK(pinProblem(48, T_ESP32S3, -1) == nullptr);
  CHECK(pinProblem(38, T_ESP32S3, -1) == nullptr);
  CHECK(pinProblem(21, T_ESP32S3, -1) == nullptr);
  CHECK(pinProblem(1, T_ESP32S3, -1) == nullptr);
  for (int p : {35, 36, 37, 33, 34, 26, 30, 32}) CHECK(pinProblem(p, T_ESP32S3, -1) != nullptr);  // flash/PSRAM
  for (int p : {0, 3, 45, 46}) CHECK(pinProblem(p, T_ESP32S3, -1) != nullptr);                  // strapping
  for (int p : {19, 20, 43, 44, 22, 25, 49, -2, 200}) CHECK(pinProblem(p, T_ESP32S3, -1) != nullptr);
  // (1.7.0) the ESP32-C5: GPIO 0-28, flash/PSRAM 15-22, strapping 2, 3, 25-28, USB 13/14, UART0 11/12
  for (int p : {0, 1, 4, 5, 6, 8, 9, 10, 23, 24}) CHECK(pinProblem(p, T_ESP32C5, -1) == nullptr);
  for (int p : {15, 16, 19, 22}) CHECK(pinProblem(p, T_ESP32C5, -1) != nullptr);
  for (int p : {2, 3, 25, 26, 27, 28}) CHECK(pinProblem(p, T_ESP32C5, -1) != nullptr);
  for (int p : {11, 12, 13, 14, 29, 48}) CHECK(pinProblem(p, T_ESP32C5, -1) != nullptr);
  CHECK(pinProblem(27, T_ESP32C5, 27) == nullptr);                                            // the board's RGB LED
  CHECK(T_ESP32C5 == 4 && T_OTHER == 3);                                                      // backups keep the number
  CHECK(pinProblem(35, T_ESP32S3, 35) != nullptr);   // not even as the "board pin": the PSRAM wins
  CHECK(strstr(pinProblem(36, T_ESP32S3, -1), "PSRAM") != nullptr);
  CHECK(strstr(pinProblem(45, T_ESP32S3, -1), "strapping") != nullptr);
  // the classic ESP32
  CHECK(pinProblem(4, T_ESP32, -1) == nullptr && pinProblem(27, T_ESP32, -1) == nullptr);
  for (int p : {6, 11, 0, 2, 5, 12, 15, 1, 3, 34, 39, 40, 48, 20, 16}) CHECK(pinProblem(p, T_ESP32, -1) != nullptr);
  // the C3: GPIO 8 is a strapping pin, but the DevKitM-1's own LED is there
  CHECK(pinProblem(8, T_ESP32C3, -1) != nullptr);
  CHECK(pinProblem(8, T_ESP32C3, 8) == nullptr);
  CHECK(pinProblem(10, T_ESP32C3, 8) == nullptr);
  for (int p : {12, 17, 18, 19, 20, 21, 22, 48, 2, 9}) CHECK(pinProblem(p, T_ESP32C3, 8) != nullptr);

  CHECK(!brightnessOk(0) && brightnessOk(1) && brightnessOk(32) && brightnessOk(255) && !brightnessOk(256));
  CHECK(!brightnessOk(-1));
  CHECK(BRIGHT_DEFAULT == 32);
  CHECK(parseMode("off") == M_OFF && parseMode("status") == M_STATUS && parseMode("manual") == M_MANUAL);
  CHECK(parseMode("on") == -1 && parseMode(nullptr) == -1);
  CHECK_STR(modeName(M_MANUAL), "manual");
  CHECK(parseColour("off") == C_OFF && parseColour("orange") == C_ORANGE && parseColour("pink") == -1);
  for (int c = 0; c < N_COLOURS; c++) CHECK(parseColour(colourName(c)) == c);
  CHECK(colourRgb(C_RED, 255) == (Rgb{255, 0, 0}));
  CHECK(colourRgb(C_WHITE, 32) == (Rgb{32, 32, 32}));
  CHECK(colourRgb(C_GREEN, 1) == (Rgb{0, 1, 0}));          // never rounds a lit channel to 0
  CHECK(colourRgb(C_OFF, 255).dark() && colourRgb(C_RED, 0).dark());

  printf("status LED: identify\n");
  Identify id;
  CHECK(!id.active(0) && !id.ended(0));
  CHECK(identifySecondsOk(1) && identifySecondsOk(240) && !identifySecondsOk(0) && !identifySecondsOk(241));
  const uint32_t t0 = 0xFFFFF000u;                           // across the millis() wrap
  id.start(t0, 10);
  CHECK(id.active(t0) && id.remainingS(t0) == 10);
  CHECK(id.colour(t0) == (Rgb{255, 255, 255}));              // white first, full brightness
  CHECK(id.colour(t0 + 250) == (Rgb{0, 255, 255}));          // then cyan
  CHECK(id.colour(t0 + 500) == (Rgb{255, 255, 255}));
  CHECK(id.active(t0 + 9999) && id.remainingS(t0 + 9001) == 1);
  CHECK(!id.ended(t0 + 5000));
  CHECK(!id.active(t0 + 10000) && id.colour(t0 + 10000).dark());
  CHECK(id.ended(t0 + 10000));                               // told once ...
  CHECK(!id.ended(t0 + 10020));                              // ... not twice
  id.start(100, 0);                                          // clamped to 1..240 (1.7.3)
  CHECK(id.active(100 + 999) && !id.active(100 + 1000));
  id.start(100, 500);
  CHECK(id.remainingS(100) == 240);
  // identify wins over every mode, then the mode comes back
  View v;
  StatusIn in;
  in.wifiConnected = in.paired = true;
  in.zigmonAgoS = 5;
  v.mode = M_OFF;
  id.start(1000, 2);
  CHECK(render(v, id, in, 1000) == (Rgb{255, 255, 255}));
  CHECK(render(v, id, in, 3000).dark());
  v.mode = M_MANUAL; v.colour = C_BLUE; v.brightness = 100;
  id.start(5000, 1);
  CHECK(render(v, id, in, 5100) == (Rgb{255, 255, 255}));
  CHECK(render(v, id, in, 6000) == (Rgb{0, 0, 100}));

  printf("status LED: the status signals\n");
  CHECK(statusSignal(in) == S_PAIRED_OK);
  StatusIn q = in; q.zigmonAgoS = ZIGMON_RECENT_S + 1;
  CHECK(statusSignal(q) == S_PAIRED_QUIET);
  q = in; q.paired = false;               CHECK(statusSignal(q) == S_NOT_PAIRED);
  q = in; q.bleBusy = true;               CHECK(statusSignal(q) == S_BLE_BUSY);
  q = in; q.wifiConnected = false;        CHECK(statusSignal(q) == S_WIFI_CONNECTING);
  q.bleBusy = true;                       CHECK(statusSignal(q) == S_WIFI_CONNECTING);
  q = in; q.jobFailAgoMs = 100;           CHECK(statusSignal(q) == S_JOB_FAILED);
  q.jobFailAgoMs = JOB_FAIL_MS;           CHECK(statusSignal(q) == S_PAIRED_OK);    // a few seconds only
  q = in; q.pairingOpen = true; q.jobFailAgoMs = 0; CHECK(statusSignal(q) == S_PAIRING);
  q.httpsUp = false;                      CHECK(statusSignal(q) == S_HTTPS_DOWN);   // above everything
  StatusIn boot;                          // nothing yet: Wi-Fi connecting
  CHECK(statusSignal(boot) == S_WIFI_CONNECTING);
  // the colours, scaled by the brightness
  CHECK(signalRgb(S_HTTPS_DOWN, 0, 40) == (Rgb{40, 0, 0}) && signalRgb(S_HTTPS_DOWN, 777, 40) == (Rgb{40, 0, 0}));
  CHECK(signalRgb(S_WIFI_CONNECTING, 100, 40) == (Rgb{0, 0, 40}) && signalRgb(S_WIFI_CONNECTING, 600, 40).dark());
  CHECK(signalRgb(S_PAIRED_OK, 0, 90) == (Rgb{0, 30, 0}) && signalRgb(S_PAIRED_OK, 5000, 90) == (Rgb{0, 30, 0}));
  CHECK(signalRgb(S_PAIRED_OK, 0, 1) == (Rgb{0, 1, 0}));
  CHECK(signalRgb(S_BLE_BUSY, 50, 200) == (Rgb{200, 0, 200}) && signalRgb(S_BLE_BUSY, 300, 200).dark());
  Rgb amber = signalRgb(S_JOB_FAILED, 0, 255);
  CHECK(amber.r == 255 && amber.g > 0 && amber.g < 128 && amber.b == 0 && signalRgb(S_JOB_FAILED, 250, 255).dark());
  Rgb c0 = signalRgb(S_NOT_PAIRED, 0, 255), c1 = signalRgb(S_NOT_PAIRED, 1500, 255);
  CHECK(c0.r == 0 && c0.g == c0.b && c0.g > 0 && c1.g == 255 && c0.g < c1.g);   // slow cyan, breathing
  Rgb w0 = signalRgb(S_PAIRING, 0, 255), w1 = signalRgb(S_PAIRING, 600, 255);
  CHECK(w0.r == w0.g && w0.g == w0.b && w0.r > 0 && w1.r == 255 && w0.r < w1.r);  // white pulse
  Rgb g0 = signalRgb(S_PAIRED_QUIET, 0, 90), g1 = signalRgb(S_PAIRED_QUIET, 2000, 90);
  CHECK(g0.r == 0 && g0.b == 0 && g0.g < g1.g && g1.g <= 30);
  for (int s = 0; s < N_SIGNALS; s++)
    for (uint32_t t = 0; t < 5000; t += 37) {
      Rgb x = signalRgb((Signal)s, t, 32);
      CHECK(x.r <= 32 && x.g <= 32 && x.b <= 32);               // nothing brighter than asked
    }
  v.mode = M_STATUS; v.brightness = 40;
  Identify none;
  CHECK(render(v, none, q, 0) == (Rgb{40, 0, 0}));
  v.mode = M_OFF;
  CHECK(render(v, none, q, 0).dark());                         // off is off, whatever goes on

  printf("status LED: the save debounce\n");
  SaveDebounce d;
  CHECK(!d.pending() && !d.due(0));
  d.changed();
  CHECK(d.due(1000));                    // the first change is saved at once
  d.saved(1000);
  CHECK(!d.due(1001));
  uint32_t saves = 0, lastSave = 1000;
  // a slider dragged for 5 s, a change every 50 ms, the loop every 5 ms
  for (uint32_t t = 1005; t <= 9000; t += 5) {
    if (t <= 6000 && t % 50 == 0) d.changed();
    if (d.due(t)) {
      CHECK(t - lastSave >= SaveDebounce::GAP_MS);   // at most once every 2 s
      d.saved(t);
      lastSave = t;
      saves++;
    }
  }
  CHECK(saves == 3);                     // 3000, 5000, then 7000 for the last change at 6000
  CHECK(lastSave >= 6000 && !d.pending());   // always after the last change
  d.changed();
  CHECK(d.due(lastSave + 2000) && !d.due(lastSave + 1999));
  d.saved(0xFFFFFF00u);
  d.changed();
  CHECK(!d.due(0xFFFFFFF0u) && d.due(0x00000700u));            // across the millis() wrap

  printf("status LED: writing the LED (rgbLedWrite / neopixelWrite stubs)\n");
  g_hw.clear();
  CHECK(ledDefaultPinNew() == 48);       // the S3 without RGB_BUILTIN: GPIO 48
  CHECK(ledDefaultPinOld() == 8);        // RGB_BUILTIN = SOC_GPIO_PIN_COUNT + 8
  ledOutNew(48, 0, 0, 0);
  CHECK(g_hw.size() == 1 && g_hw[0].api == 'r' && g_hw[0].pin == 48 && !g_hw[0].r);
  ledOutNew(48, 0, 0, 0);                // the same again: not written
  CHECK(g_hw.size() == 1);
  ledOutNew(48, 0, 9, 0);
  CHECK(g_hw.size() == 2 && g_hw[1].g == 9);
  ledOutNew(38, 1, 2, 3);                // a new pin: the old one darkened first
  CHECK(g_hw.size() == 4 && g_hw[2].pin == 48 && !g_hw[2].g && g_hw[3].pin == 38 && g_hw[3].b == 3);
  ledOutForgetNew();
  ledOutNew(38, 1, 2, 3);                // forgotten: written again
  CHECK(g_hw.size() == 5);
  ledOutNew(-1, 255, 255, 255);          // no LED: the old pin dark, nothing else
  CHECK(g_hw.size() == 6 && g_hw[5].pin == 38 && !g_hw[5].r);
  ledOutNew(-1, 1, 1, 1);
  CHECK(g_hw.size() == 6);
  ledOutOld(8, 0, 0, 0);
  CHECK(g_hw.size() == 7 && g_hw[6].api == 'n' && g_hw[6].pin == 8);

  // ---- (1.0.2) the second LED: a plain GPIO ----
  printf("second LED: pins\n");
  CHECK(pin2Problem(-1, T_ESP32S3, 48) == nullptr);                 // none: the default
  CHECK(pin2Problem(2, T_ESP32S3, 48) == nullptr && pin2Problem(21, T_ESP32S3, 48) == nullptr);
  CHECK(pin2Problem(38, T_ESP32S3, 48) == nullptr);
  CHECK(pin2Problem(48, T_ESP32S3, 48) != nullptr);                 // the RGB LED's own pin
  CHECK(strstr(pin2Problem(48, T_ESP32S3, 48), "RGB") != nullptr);
  CHECK(pin2Problem(48, T_ESP32S3, 38) == nullptr);
  for (int p : {0, 3, 45, 46}) CHECK(strstr(pin2Problem(p, T_ESP32S3, 48), "strapping") != nullptr);
  for (int p : {33, 34, 35, 36, 37}) CHECK(pin2Problem(p, T_ESP32S3, 48) != nullptr);   // flash/PSRAM
  for (int p : {19, 20, 43, 44, 26, 32, 22, 49, -2}) CHECK(pin2Problem(p, T_ESP32S3, 48) != nullptr);
  CHECK(pin2Problem(8, T_ESP32C3, 8) != nullptr);                   // no board-pin exception for it
  CHECK(pin2Problem(2, T_ESP32, -1) != nullptr && pin2Problem(4, T_ESP32, -1) == nullptr);
  CHECK(parseMode2("off") == M2_OFF && parseMode2("on") == M2_ON && parseMode2("status") == M2_STATUS);
  CHECK(parseMode2("identify") == M2_IDENTIFY && parseMode2("manual") == -1 && parseMode2(nullptr) == -1);
  for (int m = 0; m < N_MODES2; m++) CHECK(parseMode2(mode2Name(m)) == m);

  printf("second LED: what it shows\n");
  StatusIn ok2;
  ok2.wifiConnected = ok2.paired = true;
  ok2.zigmonAgoS = 5;
  Identify noId;
  CHECK(!render2(M2_OFF, noId, ok2, 0) && render2(M2_ON, noId, ok2, 0) && render2(M2_ON, noId, ok2, 123457));
  CHECK(!render2(M2_IDENTIFY, noId, ok2, 0) && !render2(M2_IDENTIFY, noId, ok2, 5000));   // dark until identify
  CHECK(render2(M2_STATUS, noId, ok2, 0) && render2(M2_STATUS, noId, ok2, 77777));         // paired, talking: on
  // the patterns: count the lit time over a period and the edges
  auto litMs = [](Signal sg, uint32_t from, uint32_t len) { uint32_t n = 0; for (uint32_t t = from; t < from + len; t++) n += signalLit(sg, t); return n; };
  auto edges = [](Signal sg, uint32_t len) { int n = 0; bool l = signalLit(sg, 0); for (uint32_t t = 1; t < len; t++) { bool x = signalLit(sg, t); n += x != l; l = x; } return n; };
  CHECK(litMs(S_WIFI_CONNECTING, 0, 2000) == 1000 && edges(S_WIFI_CONNECTING, 4000) == 3);   // slow: 1 s on / 1 s off
  CHECK(litMs(S_HTTPS_DOWN, 0, 300) == 150 && edges(S_HTTPS_DOWN, 3000) >= 19);                // fast: an error
  CHECK(litMs(S_JOB_FAILED, 0, 3000) == 1500 && edges(S_JOB_FAILED, 3000) >= 19);
  CHECK(litMs(S_BLE_BUSY, 0, 600) == 60);                                                       // a flash: a job
  CHECK(litMs(S_PAIRING, 0, 1000) == 500 && edges(S_PAIRING, 4000) == 7);
  CHECK(litMs(S_NOT_PAIRED, 0, 3000) == 100);                                                   // a blip
  CHECK(litMs(S_PAIRED_QUIET, 0, 4000) == 3850 && litMs(S_PAIRED_OK, 0, 4000) == 4000);
  StatusIn wifi2;                                                                               // boot: connecting
  CHECK(render2(M2_STATUS, noId, wifi2, 100) && !render2(M2_STATUS, noId, wifi2, 1100));
  // identify blinks it in every mode but off, 250 ms on / 250 ms off
  Identify id2;
  id2.start(10000, 2);
  for (uint8_t m : {M2_ON, M2_STATUS, M2_IDENTIFY}) {
    CHECK(render2(m, id2, ok2, 10000) && render2(m, id2, ok2, 10249));
    CHECK(!render2(m, id2, ok2, 10250) && !render2(m, id2, ok2, 10499) && render2(m, id2, ok2, 10500));
  }
  CHECK(!render2(M2_OFF, id2, ok2, 10000) && !render2(M2_OFF, id2, ok2, 10600));   // off is off
  CHECK(!render2(M2_IDENTIFY, id2, ok2, 12000) && render2(M2_ON, id2, ok2, 12250));   // then back
  // the test blink: 3 s, 200 ms on / 200 ms off
  CHECK(testLit(0) && testLit(199) && !testLit(200) && testLit(400) && testLit(2800) && !testLit(TEST2_MS));

  printf("second LED: the pin finder\n");
  PinFinder f;
  CHECK(!f.active() && f.step(0) == -1 && f.at(0) == -1);
  const uint32_t f0 = 0xFFFFF000u;                           // across the millis() wrap
  CHECK(f.start(f0, T_ESP32S3, 48));
  CHECK(f.active() && f.count() > 10);
  for (int i = 0; i < f.count(); i++) {
    int p = f.pinAt(i);
    CHECK(pin2Problem(p, T_ESP32S3, 48) == nullptr && p != 48);    // only allowed pins, never the RGB one
    if (i) CHECK(p > f.pinAt(i - 1));
  }
  bool has2 = false, has21 = false, bad = false;
  for (int i = 0; i < f.count(); i++) {
    int p = f.pinAt(i);
    has2 |= p == 2; has21 |= p == 21;
    bad |= p == 0 || p == 3 || p == 19 || p == 20 || p == 43 || p == 44 || p == 45 || p == 46 || (p >= 26 && p <= 37);
  }
  CHECK(has2 && has21 && !bad);
  CHECK(f.step(f0) == 0 && f.step(f0 + 1999) == 0 && f.step(f0 + 2000) == 1);    // 2 s each
  CHECK(f.high(f0) && f.high(f0 + 249) && !f.high(f0 + 250) && f.high(f0 + 500) && !f.high(f0 + 1999));
  CHECK(f.leftMs(f0) == (uint32_t)f.count() * PinFinder::STEP_MS && f.leftMs(f0 + 2000) == (uint32_t)(f.count() - 1) * 2000);
  uint32_t fend = f0 + (uint32_t)f.count() * PinFinder::STEP_MS;
  CHECK(f.at(fend - 1) == f.count() - 1 && f.at(fend) == -1 && f.active());       // at() only looks
  CHECK(f.step(fend) == -1 && !f.active() && f.leftMs(fend) == 0);               // step() ends it
  CHECK(f.start(0, T_ESP32S3, 38));
  bool has48 = false;
  for (int i = 0; i < f.count(); i++) has48 |= f.pinAt(i) == 48;
  CHECK(has48);
  f.stop();
  CHECK(!f.active() && f.step(10) == -1);
  CHECK(f.start(0, T_ESP32C3, 8));
  for (int i = 0; i < f.count(); i++) CHECK(f.pinAt(i) != 8 && f.pinAt(i) != 9 && f.pinAt(i) != 2 && f.pinAt(i) < 18);

  printf("second LED: writing it (pinMode / digitalWrite stubs), active high and low\n");
  g_pins.clear();
  led2WriteNew(-1, false, true);                             // no pin: nothing at all
  CHECK(g_pins.empty());
  // (1.7.2) the level goes into the output register before the pin turns output (no flash): w, m OUTPUT, w
  led2WriteNew(2, false, false);                             // active high, dark: LOW, OUTPUT, LOW
  CHECK(g_pins.size() == 3 && g_pins[0].what == 'w' && g_pins[0].pin == 2 && g_pins[0].val == 0 && g_pins[1].what == 'm'
        && g_pins[1].val == OUTPUT_ && g_pins[2].what == 'w' && g_pins[2].val == 0);
  led2WriteNew(2, false, false);                             // unchanged: not written
  CHECK(g_pins.size() == 3);
  led2WriteNew(2, false, true);                              // lit: HIGH
  CHECK(g_pins.size() == 4 && g_pins[3].val == 1);
  led2WriteNew(2, true, true);                               // active low now: released, then lit = LOW first
  CHECK(g_pins.size() == 9 && g_pins[4].what == 'w' && g_pins[4].val == 0 && g_pins[5].what == 'm' && g_pins[5].val == INPUT_);
  CHECK(g_pins[6].what == 'w' && g_pins[6].val == 0 && g_pins[7].what == 'm' && g_pins[7].val == OUTPUT_ && g_pins[8].what == 'w'
        && g_pins[8].pin == 2 && g_pins[8].val == 0);
  led2WriteNew(2, true, false);                              // active low, dark: HIGH
  CHECK(g_pins.size() == 10 && g_pins[9].val == 1);
  led2WriteNew(21, true, false);                             // another pin: the old one dark (HIGH) and an input
  CHECK(g_pins[10].pin == 2 && g_pins[10].val == 1 && g_pins[11].pin == 2 && g_pins[11].what == 'm' && g_pins[11].val == INPUT_);
  CHECK(g_pins[12].pin == 21 && g_pins[12].what == 'w' && g_pins[12].val == 1 && g_pins[13].pin == 21 && g_pins[13].val == OUTPUT_
        && g_pins[14].pin == 21 && g_pins[14].val == 1);
  size_t n0 = g_pins.size();
  led2LevelNew(5, true);                                     // the finder: a level as such
  CHECK(g_pins.size() == n0 + 4 && g_pins[n0 + 1].val == INPUT_ && g_pins[n0 + 3].pin == 5 && g_pins[n0 + 3].val == 1);
  led2LevelNew(5, false);
  CHECK(g_pins.back().pin == 5 && g_pins.back().val == 0);
  led2ReleaseNew();                                          // let go: an input again
  CHECK(g_pins.back().pin == 5 && g_pins.back().what == 'm' && g_pins.back().val == INPUT_);
  n0 = g_pins.size();
  led2ReleaseNew();
  CHECK(g_pins.size() == n0);
  // (1.7.0) the board's own LED (the SLZB's GPIO 46: a strapping pin with a pull-down, active low)
  // is never let go as an input - that would light it - only driven dark
  led2HoldNew(46);
  led2WriteNew(46, true, true);
  n0 = g_pins.size();
  led2ReleaseNew();
  CHECK(g_pins.size() == n0 + 1 && g_pins.back().pin == 46 && g_pins.back().what == 'w' && g_pins.back().val == 1);
  led2WriteNew(46, true, false);
  n0 = g_pins.size();
  led2WriteNew(7, true, false);                              // moved to another pin: 46 stays an output, dark
  for (size_t i = n0; i < g_pins.size(); i++) CHECK(!(g_pins[i].pin == 46 && g_pins[i].what == 'm'));
  led2ReleaseNew();                                          // 7 is no board LED: an input again
  CHECK(g_pins.back().pin == 7 && g_pins.back().what == 'm' && g_pins.back().val == INPUT_);
  led2HoldNew(-1);
}

// ---- (1.0.3) firmware updates and remote configuration (PROTOCOL.md 10) -------------------------
static_assert(marker::unixOf("Jan  1 1970", "00:00:00") == 0, "the epoch");
static_assert(marker::unixOf("Nov 28 2026", "12:34:56") == 1795869296u, "__DATE__/__TIME__ to Unix");
static_assert(marker::unixOf("Feb 29 2000", "23:59:59") == 951868799u, "a leap day");
static_assert(marker::unixOf("Mar  1 2025", "00:00:00") == 1740787200u, "a space-padded day");

static void testMarker() {
  printf("firmware marker: built at compile time, parsed, found across chunks\n");
  constexpr marker::Text t = marker::make("1.0.3", "esp32s3", 1, 1764400000u);
  CHECK_STR(t.s, "ZGWFW1|1.0.3|esp32s3|1|1764400000|");
  constexpr marker::Text cur = marker::make(GW_FW_VERSION, GW_CHIP_NAME, GW_PROTOCOL_VERSION, GW_BUILD_UNIX);
  ota::Marker m;
  CHECK(ota::parseMarker(cur.s, strlen(cur.s), &m));
  CHECK_STR(m.version, GW_FW_VERSION);
  CHECK(m.protocol == GW_PROTOCOL_VERSION && m.build > 1700000000u);   // built after 2023
  CHECK(ota::parseMarker(t.s, strlen(t.s), &m));
  CHECK_STR(m.version, "1.0.3");
  CHECK_STR(m.chip, "esp32s3");
  CHECK(m.protocol == 1 && m.build == 1764400000u);
  const char* bad[] = {"ZGWFW1|1.0|esp32s3|1|1764400000|", "ZGWFW1|1.0.3|ESP32S3|1|1764400000|",
                       "ZGWFW1|1.0.3|esp32s3|1|17644000001|", "ZGWFW1|1.0.3|esp32s3|1|1764400000",
                       "ZGWFW1|1.0.3|es|1|1764400000|", "ZGWFW2|1.0.3|esp32s3|1|1764400000|",
                       "ZGWFW1|1.0.3|esp32s3|1|1764400000|x|", "ZGWFW1|1.0.3|esp32s3||1764400000|",
                       "ZGWFW1|123456.0.3|esp32s3|1|1764400000|", "ZGWFW1|1.0.3|esp32s3|1234|1764400000|",
                       "ZGWFW1|1.0.3|esp32s3|1|99999999999|"};
  for (const char* b : bad) CHECK(!ota::parseMarker(b, strlen(b), nullptr));

  // An image-like stream: noise, the scanner's own prefix literal (followed by a NUL, as in
  // rodata), a broken marker, then the real one - found wherever the chunks are cut.
  std::string img;
  for (int i = 0; i < 3000; i++) img += (char)((i * 37 + 11) & 0xFF);
  img += std::string("ZGWFW1|\0", 8);
  img += "ZZGWFW1|1.0|x|";                 // a 'Z' that starts nothing, then a bad marker
  img += "ZGWFW1|9.9.9|ESP32|1|1|";        // upper case: not a marker
  size_t at = img.size();
  img += "ZGWFW1|1.0.4|esp32s3|1|1764500000|";
  img += "ZGWFW1|2.0.0|esp32s3|1|1764600000|";   // a second one: the first counts
  for (int i = 0; i < 500; i++) img += (char)(i & 0xFF);
  const uint8_t* p = (const uint8_t*)img.data();
  {
    ota::MarkerScanner s;
    s.feed(p, img.size());
    CHECK(s.found());
    CHECK_STR(s.marker().version, "1.0.4");
    CHECK(s.offset() == at);
  }
  int okSplits = 0, splits = 0;
  for (size_t cut = at - 5; cut <= at + 40; cut++) {   // every cut through the marker
    ota::MarkerScanner s;
    s.feed(p, cut);
    s.feed(p + cut, img.size() - cut);
    splits++;
    okSplits += s.found() && strcmp(s.marker().version, "1.0.4") == 0 && s.offset() == at;
  }
  CHECK(okSplits == splits);
  {
    ota::MarkerScanner s;   // byte by byte
    for (size_t i = 0; i < img.size(); i++) s.feed(p + i, 1);
    CHECK(s.found() && s.offset() == at && s.marker().build == 1764500000u);
  }
  {
    ota::MarkerScanner s;   // 16 KB chunks of a 70 KB image whose marker straddles 16384
    std::vector<uint8_t> big(70000, 0xA5);
    const char* mk = "ZGWFW1|1.0.4|esp32s3|1|1764500000|";
    memcpy(&big[16384 - 17], mk, strlen(mk));
    for (size_t o = 0; o < big.size(); o += 16384) s.feed(&big[o], std::min<size_t>(16384, big.size() - o));
    CHECK(s.found() && s.offset() == 16384 - 17);
    ota::MarkerScanner first;
    first.feed(&big[0], 16384);
    CHECK(!first.found());   // the first chunk alone does not hold it all
  }
  {
    ota::MarkerScanner s;   // no marker at all
    std::vector<uint8_t> z(50000, 'Z');
    s.feed(z.data(), z.size());
    CHECK(!s.found());
  }
}

static void testVersions() {
  printf("firmware versions: compare, downgrade\n");
  ota::Version a, b;
  CHECK(ota::parseVersion("1.0.3", &a) && a.part[0] == 1 && a.part[1] == 0 && a.part[2] == 3);
  CHECK(ota::parseVersion("10.20.30", &b) && b.part[2] == 30);
  CHECK(ota::compare(a, b) < 0 && ota::compare(b, a) > 0 && ota::compare(a, a) == 0);
  const char* bad[] = {"", "1", "1.0", "1.0.3.4", "1.0.x", "v1.0.3", "1..3", "1.0.3 ", "123456.0.0", "-1.0.0"};
  for (const char* x : bad) CHECK(!ota::parseVersion(x, nullptr));
  CHECK(ota::isDowngrade("1.0.2", "1.0.3"));
  CHECK(ota::isDowngrade("0.9.99", "1.0.0"));
  CHECK(!ota::isDowngrade("1.0.10", "1.0.9"));   // numeric, not text
  CHECK(ota::isDowngrade("1.0.9", "1.0.10"));
  CHECK(!ota::isDowngrade("1.0.3", "1.0.3"));    // a reinstall
  CHECK(!ota::isDowngrade("2.0.0", "1.9.9"));
  CHECK(!ota::isDowngrade("junk", "1.0.3") && !ota::isDowngrade("1.0.3", "junk"));
}

// (Pico) the Raspberry Pi Pico 2 W's update: a gzip with the ZGWFW1 marker as its header comment
static void testPicoImage() {
  printf("Pico 2 W update image (gzip, marker in FCOMMENT)\n");
  const char mk[] = "ZGWFW1|1.15.3|rp2350|1|1764400000|rpi-pico2w|";
  uint8_t g[96] = {0x1f, 0x8b, 8, 0x10, 0, 0, 0, 0, 2, 0xff};
  memcpy(g + 10, mk, sizeof mk);   // with its NUL
  size_t n = 10 + sizeof mk + 8;
  CHECK(ota::picoImageProblem(g, n) == nullptr);
  CHECK(ota::imageProblem(g, n, "rp2350") == nullptr);
  CHECK(ota::imageProblem(g, n, "esp32s3") != nullptr);            // an ESP never takes it
  uint8_t e[40] = {0xE9, 4, 2, 0x4F};
  CHECK(strstr(ota::imageProblem(e, 40, "rp2350"), "Pico 2 W") != nullptr);   // nor the Pico an ESP image
  CHECK(strstr(ota::imageProblem((const uint8_t*)"UF2\nWQ]\x9e", 8, "rp2350"), "Pico 2 W") != nullptr);
  g[3] = 0;   // no comment: no marker
  CHECK(strstr(ota::picoImageProblem(g, n), "marker") != nullptr);
  g[3] = 0x18;   // FNAME then FCOMMENT: the name skipped
  uint8_t h2[96] = {0x1f, 0x8b, 8, 0x18, 0, 0, 0, 0, 2, 0xff, 'a', '.', 'b', 0};
  memcpy(h2 + 14, mk, sizeof mk);
  CHECK(ota::picoImageProblem(h2, 14 + sizeof mk + 8) == nullptr);
  h2[14] = 'X';
  CHECK(ota::picoImageProblem(h2, 14 + sizeof mk + 8) != nullptr);
  g[3] = 0x10;
  g[2] = 7;
  CHECK(ota::picoImageProblem(g, n) != nullptr);
  CHECK(ota::picoImageProblem(g, 10) != nullptr);
}

static void testImageAndUpload() {
  printf("firmware image header, chunk offsets, rate limit\n");
  uint8_t h[40] = {0xE9, 4, 2, 0x4F};
  h[12] = 9;   // esp32s3
  h[32] = 0x32, h[33] = 0x54, h[34] = 0xCD, h[35] = 0xAB;   // esp_app_desc_t's magic
  CHECK(ota::imageProblem(h, 40, "esp32s3") == nullptr);
  CHECK(ota::imageProblem(h, 36, "esp32s3") == nullptr);
  CHECK(ota::imageProblem(h, 35, "esp32s3") != nullptr);   // too short for the header
  CHECK(strstr(ota::imageProblem(h, 40, "esp32c3"), "ESP32-S3") != nullptr);
  h[12] = 5;
  CHECK(ota::imageProblem(h, 40, "esp32c3") == nullptr);
  CHECK(strstr(ota::imageProblem(h, 40, "esp32"), "ESP32-C3") != nullptr);
  h[12] = 0;
  CHECK(ota::imageProblem(h, 40, "esp32") == nullptr);
  h[12] = 23;   // (1.7.0) the ESP32-C5
  CHECK(ota::imageProblem(h, 40, "esp32c5") == nullptr);
  CHECK(strstr(ota::imageProblem(h, 40, "esp32s3"), "ESP32-C5") != nullptr);
  CHECK(ota::chipId("esp32c5") == 23 && strcmp(ota::chipOfId(23), "esp32c5") == 0);
  h[12] = 9;
  CHECK(strstr(ota::imageProblem(h, 40, "esp32c5"), "ESP32-S3") != nullptr);
  h[12] = 77;
  CHECK(ota::imageProblem(h, 40, "esp32") != nullptr);
  h[12] = 9;
  h[33] = 0;     // a bootloader image, or the S3's merged .bin (the bootloader at 0x0)
  CHECK(strstr(ota::imageProblem(h, 40, "esp32s3"), "merged") != nullptr);
  h[33] = 0x54;
  h[0] = 0x7F;   // an ELF; or the classic ESP32's merged .bin (0xFF up to the bootloader at 0x1000)
  CHECK(strstr(ota::imageProblem(h, 40, "esp32s3"), "0xE9") != nullptr);
  CHECK(ota::chipId("esp32s3") == 9 && ota::chipId("esp32c3") == 5 && ota::chipId("esp32") == 0 && ota::chipId("x") == -1);

  using C = ota::Upload::Check;
  ota::Upload u;
  CHECK(u.check(0, 10) == C::NotActive && u.progress() == 0);
  u.begin(40000, 16384);
  CHECK(u.check(0, 16384) == C::Ok);
  CHECK(u.check(0, 16385) == C::TooBig);
  CHECK(u.check(0, 0) == C::Empty);
  CHECK(u.check(5, 100) == C::WrongOffset);
  u.accepted(16384);
  CHECK(u.received() == 16384 && u.progress() == 40);
  CHECK(u.check(0, 16384) == C::WrongOffset);        // a resent chunk: the answer says expect 16384
  CHECK(u.check(32768, 100) == C::WrongOffset);      // a skipped one
  CHECK(u.check(16384, 16384) == C::Ok);
  u.accepted(16384);
  CHECK(u.check(32768, 16384) == C::Overflow);       // past the announced size
  CHECK(u.check(32768, 7232) == C::Ok);
  CHECK(!u.complete());
  u.accepted(7232);
  CHECK(u.complete() && u.progress() == 99);         // 100 only once verified
  u.clear();
  CHECK(!u.active() && !u.complete());

  ota::RateBucket rb(256 * 1024, 1024 * 1024);
  rb.reset(1000);
  uint32_t retry = 0;
  int took = 0;
  while (rb.take(1000, 16384, &retry)) took++;
  CHECK(took == 16);                                  // the 256 KB burst
  CHECK(retry == 1);                                  // 16 KB at 1 MB/min: under a second
  CHECK(!rb.take(1500, 16384, &retry));               // half a second: 8.7 KB back
  CHECK(rb.take(2000, 16384, &retry));                // a second: 17.4 KB back
  // Then exactly 1 MB a minute: 64 chunks in 60 s, never more.
  int n = 0;
  for (uint32_t t = 2000; t <= 62000; t += 100) n += rb.take(t, 16384, &retry);
  CHECK(n >= 63 && n <= 65);
  ota::RateBucket big(1000, 60000);                    // 1 KB/s
  big.reset(0);
  CHECK(big.take(0, 1000, &retry));
  CHECK(!big.take(0, 5000, &retry) && retry == 5);
  ota::RateBucket wrap(16384, 1024 * 1024);            // millis() wrapping past 2^32
  wrap.reset(0xFFFFFF00u);
  CHECK(wrap.take(0xFFFFFF00u, 16384, &retry));
  CHECK(!wrap.take(0x00000010u, 16384, &retry));      // 272 ms later
  CHECK(wrap.take(0x00000400u, 16384, &retry));       // 1.28 s later
}

static void testRollback() {
  printf("firmware rollback: the pending-verify timer and the boot decision\n");
  using A = ota::VerifyTimer::Action;
  ota::VerifyTimer v;
  CHECK(v.tick(100, true) == A::None && !v.pending());
  v.begin(true, 100);
  CHECK(v.pending() && v.left(100) == GW_OTA_VERIFY_S && v.left(150) == GW_OTA_VERIFY_S - 50);
  CHECK(v.tick(103, false) == A::None);
  CHECK(v.tick(105, true) == A::None);                       // up since 105
  CHECK(v.tick(105 + GW_OTA_SETTLE_S - 1, true) == A::None);
  CHECK(v.tick(105 + GW_OTA_SETTLE_S, true) == A::MarkValid);
  CHECK(!v.pending() && v.tick(200, true) == A::None);       // once
  // Wi-Fi flapping: the settle time starts again each time it drops.
  v.begin(true, 0);
  uint32_t t = 0;
  A got = A::None;
  for (; t < 200 && got == A::None; t++) got = v.tick(t, (t % 10) < 8);   // never 10 s in a row
  CHECK(got == A::Revert && t - 1 == GW_OTA_VERIFY_S);
  // Never up: back after 120 s.
  v.begin(true, 1000);
  CHECK(v.tick(1000 + GW_OTA_VERIFY_S - 1, false) == A::None);
  CHECK(v.tick(1000 + GW_OTA_VERIFY_S, false) == A::Revert);
  CHECK(!v.pending());
  // A signed ZIGMon request (or the web UI / CLI) confirms at once.
  v.begin(true, 50);
  v.confirm();
  CHECK(v.tick(51, false) == A::MarkValid);
  ota::VerifyTimer idle;
  idle.confirm();                                           // nothing pending: no effect
  CHECK(idle.tick(1, true) == A::None);

  using V = ota::BootVerdict;
  // NVS fallback (the bootloader has no rollback)
  ota::BootDecision d = ota::decideBoot({"app1", "", 0, false, false});
  CHECK(d.verdict == V::Normal && !d.updateFailed);
  d = ota::decideBoot({"app1", "app1", 0, false, false});    // the first start of the new image
  CHECK(d.verdict == V::Pending && d.boots == 1 && !d.updateFailed);
  d = ota::decideBoot({"app1", "app1", 1, false, false});    // it restarted before it was confirmed
  CHECK(d.verdict == V::Revert && d.boots == 2);
  d = ota::decideBoot({"app0", "app1", 0, false, false});    // the switch did not stick
  CHECK(d.verdict == V::Normal && d.updateFailed);
  // The bootloader's rollback (ESP-IDF counts the starts)
  d = ota::decideBoot({"app1", "app1", 0, true, true});
  CHECK(d.verdict == V::Pending && !d.updateFailed);
  d = ota::decideBoot({"app1", "app1", 3, true, true});      // never Revert here: the bootloader does it
  CHECK(d.verdict == V::Pending);
  d = ota::decideBoot({"app0", "app1", 0, true, false});     // the bootloader went back
  CHECK(d.verdict == V::Normal && d.updateFailed);
  d = ota::decideBoot({"app0", "", 0, true, false});
  CHECK(d.verdict == V::Normal && !d.updateFailed);
}

static void testSignedChunk() {
  printf("a signed 16 KB raw (binary) body: the chunk path's signature\n");
  uint8_t key[32];
  for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
  std::vector<uint8_t> chunk(GW_OTA_CHUNK);
  for (size_t i = 0; i < chunk.size(); i++) chunk[i] = (uint8_t)(i * 131 + (i >> 8));   // NULs included
  chunk[0] = 0xE9;
  chunk[100] = 0;
  const char* path = "/zigmon/v1/firmware/chunk?offset=16384";
  const char* nonce = "00112233445566778899aabbccddeeff";
  char sig[65];
  proto::requestSig(key, "POST", path, "1764340000", nonce, chunk.data(), chunk.size(), sig);
  proto::ReplayRing ring;
  uint32_t ts = 0;
  CHECK(proto::verifyRequest(key, ring, 1764340010, "POST", path, "1764340000", nonce, sig, chunk.data(), chunk.size(), &ts) ==
        proto::Verdict::Ok);
  // the hash covers every byte, NULs and all, up to the end
  chunk[chunk.size() - 1] ^= 1;
  proto::ReplayRing ring2;
  CHECK(proto::verifyRequest(key, ring2, 1764340010, "POST", path, "1764340000", nonce, sig, chunk.data(), chunk.size(), &ts) ==
        proto::Verdict::BadSig);
  chunk[chunk.size() - 1] ^= 1;
  char bh[65];
  proto::bodyHash(chunk.data(), chunk.size(), bh);
  crypto::Sha256 s;   // the streaming SHA-256 of the OTA writer agrees, cut anywhere
  s.begin();
  s.update(chunk.data(), 1000);
  s.update(chunk.data() + 1000, 0);
  s.update(chunk.data() + 1000, chunk.size() - 1000);
  uint8_t out[32];
  s.finish(out);
  CHECK_STR(hex(out, 32), bh);
}

static cfg::Value vStr(const char* s) { cfg::Value v{}; v.kind = cfg::Value::Str; v.s = s; v.n = strlen(s); return v; }
static cfg::Value vInt(int64_t i) { cfg::Value v{}; v.kind = cfg::Value::Int; v.i = i; return v; }
static cfg::Value vBool(bool b) { cfg::Value v{}; v.kind = cfg::Value::Bool; v.b = b; return v; }

static void testConfigFields() {
  printf("remote configuration: field checks, the core sections, errors back to fields\n");
  char why[80];
  size_t n;
  const cfg::Section* secs = cfg::coreSections(&n);
  CHECK(n == 7);
  CHECK_STR(secs[0].id, "wifi");
  CHECK_STR(secs[1].id, "net");
  CHECK_STR(secs[2].id, "time");
  CHECK_STR(secs[3].id, "system");
  // (1.6.4) silent mode: off / always / scheduled, its times, what stays lit
  CHECK(cfg::findField(secs[3], "silent_mode") && cfg::findField(secs[3], "silent_mode")->type == cfg::Type::Select);
  CHECK(cfg::findField(secs[3], "silent_from") && cfg::findField(secs[3], "silent_from")->maxLen == 5);
  CHECK(cfg::findField(secs[3], "silent_to") && cfg::findField(secs[3], "silent_to")->maxLen == 5);
  for (const char* k : {"silent_keep_status", "silent_keep_link", "silent_keep_rj45", "silent_keep_brief"})
    CHECK(cfg::findField(secs[3], k) && cfg::findField(secs[3], k)->type == cfg::Type::Bool);
  CHECK_STR(cfg::errorKey("system", "silent_mode: off, always or window", nullptr, 0), "silent_mode");
  CHECK_STR(cfg::errorKey("system", "silent_from: HH:MM, 00:00 to 23:59", nullptr, 0), "silent_from");
  CHECK_STR(cfg::errorKey("system", "silent_keep_rj45: true or false", nullptr, 0), "silent_keep_rj45");
  CHECK_STR(cfg::errorKey("system", "silent_silent: true or false", nullptr, 0), "silent_mode");
  {
    namespace sl = gw::silent;
    sl::Settings d;
    CHECK(d.mode == sl::M_OFF && d.keep == sl::K_BRIEF && sl::valid(d));   // off by default
    uint16_t m = 0;
    CHECK(sl::parseHm("22:00", &m) && m == 1320);
    CHECK(sl::parseHm("00:00", &m) && m == 0);
    CHECK(sl::parseHm("23:59", &m) && m == 1439);
    CHECK(!sl::parseHm("24:00", &m) && !sl::parseHm("7:00", &m) && !sl::parseHm("07:60", &m) && !sl::parseHm("0700", &m) &&
          !sl::parseHm(nullptr, &m) && !sl::parseHm("07:0a", &m));
    char hm[6];
    sl::formatHm(425, hm);
    CHECK_STR(hm, "07:05");
    uint8_t md = 9;
    CHECK(sl::parseMode("window", &md) && md == sl::M_WINDOW && !sl::parseMode("night", &md));
    // across midnight: 22:00-07:00
    CHECK(sl::inWindow(1320, 420, 1320) && sl::inWindow(1320, 420, 0) && sl::inWindow(1320, 420, 419));
    CHECK(!sl::inWindow(1320, 420, 420) && !sl::inWindow(1320, 420, 1319) && !sl::inWindow(1320, 420, 720));
    // the same day: 13:00-15:00; equal times: all day
    CHECK(sl::inWindow(780, 900, 780) && !sl::inWindow(780, 900, 900) && !sl::inWindow(780, 900, 100));
    CHECK(sl::inWindow(600, 600, 5) && sl::inWindow(600, 600, 1439));
    sl::Settings w;
    w.mode = sl::M_WINDOW;
    CHECK(sl::activeAt(w, true, 23 * 60) && !sl::activeAt(w, true, 12 * 60));
    CHECK(!sl::activeAt(w, false, 23 * 60));   // a window needs the clock: until then the LEDs as set
    sl::Settings a;
    a.mode = sl::M_ALWAYS;
    CHECK(sl::activeAt(a, false, 0) && !sl::activeAt(d, true, 23 * 60));
    // what stays lit: the RJ45 LEDs kept, the rest dark; nothing dark while not active
    a.keep = sl::K_RJ45 | sl::K_BRIEF;
    CHECK(sl::darkAt(a, true, sl::K_STATUS) && sl::darkAt(a, true, sl::K_LINK) && !sl::darkAt(a, true, sl::K_RJ45));
    CHECK(!sl::darkAt(a, false, sl::K_STATUS));
    sl::Settings bad;
    bad.mode = 3;
    CHECK(!sl::valid(bad));
    bad = d;
    bad.from = 1440;
    CHECK(!sl::valid(bad));
  }
  CHECK_STR(secs[4].id, "updates");   // (1.1.0) updates from GitHub
  CHECK(cfg::findField(secs[4], "github") && cfg::findField(secs[4], "github")->type == cfg::Type::Bool);
  CHECK(cfg::findField(secs[4], "github_url") && cfg::findField(secs[4], "github_url")->maxLen == 160);
  // (Ethernet) the network priority with Ethernet's own addressing, and the board's hardware
  CHECK_STR(secs[5].id, "eth");
  CHECK_STR(secs[6].id, "board");
  const char* ethKeys[] = {"priority", "mode", "ip", "mask", "gw", "dns_mode", "dns1", "dns2"};
  CHECK(secs[5].count == sizeof ethKeys / sizeof ethKeys[0]);
  for (const char* k : ethKeys) CHECK(cfg::findField(secs[5], k) != nullptr);
  CHECK(cfg::findField(secs[5], "priority")->type == cfg::Type::Select);
  const char* boardKeys[] = {"radio", "rj45_leds", "link_led", "eth_sck", "eth_miso", "eth_mosi", "eth_cs", "eth_int", "eth_rst"};
  CHECK(secs[6].count == sizeof boardKeys / sizeof boardKeys[0]);
  for (const char* k : boardKeys) CHECK(cfg::findField(secs[6], k) != nullptr);
  CHECK(cfg::findField(secs[6], "eth_cs")->type == cfg::Type::Number && cfg::findField(secs[6], "eth_cs")->min == -1 &&
        cfg::findField(secs[6], "eth_cs")->max == 48);
  // keys unique per section, every select with options (tx_power's come at run time)
  for (size_t s = 0; s < n; s++)
    for (size_t i = 0; i < secs[s].count; i++) {
      const cfg::Field& f = secs[s].fields[i];
      CHECK(f.key && *f.key && f.label && *f.label);
      for (size_t j = i + 1; j < secs[s].count; j++) CHECK(strcmp(f.key, secs[s].fields[j].key) != 0);
      if (f.type == cfg::Type::Select && strcmp(f.key, "tx_power") != 0) CHECK(f.options && f.options[0].value);
    }
  // the net section's keys are exactly what settings::netSet() reads (minus the hostname: system)
  const char* netKeys[] = {"mode", "ip", "mask", "gw", "dns_mode", "dns1", "dns2", "tx_power", "power_save", "http_redirect"};
  const cfg::Section* net = cfg::coreSection("net");
  CHECK(net && net->count == sizeof netKeys / sizeof netKeys[0]);
  for (const char* k : netKeys) CHECK(cfg::findField(*net, k) != nullptr);
  CHECK(cfg::findField(*net, "hostname") == nullptr && cfg::findField(*cfg::coreSection("system"), "hostname") != nullptr);
  CHECK(cfg::coreSection("led") == nullptr && cfg::coreSection(nullptr) == nullptr);
  const cfg::Section* wifi = cfg::coreSection("wifi");
  CHECK(cfg::findField(*wifi, "password")->type == cfg::Type::Secret);
  CHECK_STR(cfg::typeName(cfg::Type::Ip), "ip");
  CHECK_STR(cfg::typeName(cfg::Type::List), "list");

  const cfg::Field* mode = cfg::findField(*net, "mode");
  CHECK(cfg::check(*mode, vStr("static"), nullptr, 0, why, sizeof why));
  CHECK(!cfg::check(*mode, vStr("STATIC"), nullptr, 0, why, sizeof why));
  CHECK(!cfg::check(*mode, vInt(1), nullptr, 0, why, sizeof why) && strcmp(why, "text") == 0);
  const cfg::Field* ip = cfg::findField(*net, "ip");
  CHECK(cfg::check(*ip, vStr("192.168.1.50"), nullptr, 0, why, sizeof why));
  CHECK(cfg::check(*ip, vStr(""), nullptr, 0, why, sizeof why));       // none
  CHECK(!cfg::check(*ip, vStr("192.168.1"), nullptr, 0, why, sizeof why));
  CHECK(!cfg::check(*ip, vStr("256.1.1.1"), nullptr, 0, why, sizeof why));
  const cfg::Field* tx = cfg::findField(*net, "tx_power");
  const char* steps[] = {"auto", "19.5", "8.5"};
  CHECK(cfg::check(*tx, vStr("8.5"), steps, 3, why, sizeof why));
  CHECK(!cfg::check(*tx, vStr("20"), steps, 3, why, sizeof why));
  const cfg::Field* ps = cfg::findField(*net, "power_save");
  CHECK(cfg::check(*ps, vBool(false), nullptr, 0, why, sizeof why));
  CHECK(!cfg::check(*ps, vStr("true"), nullptr, 0, why, sizeof why) && strcmp(why, "true or false") == 0);
  const cfg::Section* tm = cfg::coreSection("time");
  const cfg::Field* iv = cfg::findField(*tm, "ntp_interval");
  CHECK(cfg::check(*iv, vInt(5), nullptr, 0, why, sizeof why) && cfg::check(*iv, vInt(1440), nullptr, 0, why, sizeof why));
  CHECK(!cfg::check(*iv, vInt(4), nullptr, 0, why, sizeof why) && strcmp(why, "5 to 1440") == 0);
  cfg::Value fl{};
  fl.kind = cfg::Value::Float;
  fl.f = 60.0;
  CHECK(cfg::check(*iv, fl, nullptr, 0, why, sizeof why));            // 60.0 is a whole number
  fl.f = 60.5;
  CHECK(!cfg::check(*iv, fl, nullptr, 0, why, sizeof why) && strcmp(why, "a whole number") == 0);
  const cfg::Field* ntp = cfg::findField(*tm, "ntp");
  cfg::Value list{};
  list.kind = cfg::Value::Array;
  list.n = 3;
  list.allStrings = true;
  list.longest = 20;
  CHECK(cfg::check(*ntp, list, nullptr, 0, why, sizeof why));
  list.n = 4;
  CHECK(!cfg::check(*ntp, list, nullptr, 0, why, sizeof why));
  list.n = 2;
  list.longest = 64;
  CHECK(!cfg::check(*ntp, list, nullptr, 0, why, sizeof why));
  list.longest = 3;
  list.allStrings = false;
  CHECK(!cfg::check(*ntp, list, nullptr, 0, why, sizeof why));
  const cfg::Field* name = cfg::findField(*cfg::coreSection("system"), "name");
  CHECK(cfg::check(*name, vStr("Hall gateway"), nullptr, 0, why, sizeof why));
  CHECK(!cfg::check(*name, vStr("01234567890123456789012345678901234567890"), nullptr, 0, why, sizeof why));
  CHECK(!cfg::check(*name, vStr("bad\nname"), nullptr, 0, why, sizeof why));
  const cfg::Field* pw = cfg::findField(*wifi, "password");
  CHECK(cfg::check(*pw, vStr(""), nullptr, 0, why, sizeof why));       // empty keeps the stored one

  cfg::Type ty;
  CHECK(cfg::fromModuleType("slug", &ty) && ty == cfg::Type::Text);
  CHECK(cfg::fromModuleType("password", &ty) && ty == cfg::Type::Secret);
  CHECK(cfg::fromModuleType("number", &ty) && ty == cfg::Type::Number);
  CHECK(!cfg::fromModuleType("colour", &ty) && !cfg::fromModuleType(nullptr, &ty));
  cfg::Field modSel = {"mode", "Mode", cfg::Type::Select, nullptr, 0, 0, false, 0, 0, nullptr, nullptr};
  const char* modeOpts[] = {"off", "status", "manual"};
  CHECK(cfg::check(modSel, vStr("manual"), modeOpts, 3, why, sizeof why));
  CHECK(!cfg::check(modSel, vStr("blink"), modeOpts, 3, why, sizeof why));

  // a section function's error back to its field
  const char* none[] = {nullptr};
  CHECK_STR(cfg::errorKey("net", "IP address: an IPv4 address such as 192.168.1.50", none, 0), "ip");
  CHECK_STR(cfg::errorKey("net", "gateway: not in the same subnet as the IP address and mask", none, 0), "gw");
  CHECK_STR(cfg::errorKey("net", "DNS 2: an IPv4 address, or empty", none, 0), "dns2");
  CHECK_STR(cfg::errorKey("net", "DNS: auto or manual", none, 0), "dns_mode");
  CHECK_STR(cfg::errorKey("net", "TX power: auto, or 2 to 19.5 dBm in the listed steps", none, 0), "tx_power");
  CHECK_STR(cfg::errorKey("time", "NTP interval: 5 to 1440 minutes", none, 0), "ntp_interval");
  CHECK_STR(cfg::errorKey("time", "NTP: the same server twice", none, 0), "ntp");
  CHECK_STR(cfg::errorKey("time", "time zone: empty", none, 0), "tz");
  CHECK_STR(cfg::errorKey("wifi", "a WPA password has at least 8 characters", none, 0), "password");
  // (Ethernet) Ethernet's errors are netcfg's wording, mapped the same way
  CHECK_STR(cfg::errorKey("eth", "priority: wifi, eth_first or eth_only", none, 0), "priority");
  CHECK_STR(cfg::errorKey("eth", "gateway: not in the same subnet as the IP address and mask", none, 0), "gw");
  CHECK_STR(cfg::errorKey("eth", "DNS 2: an IPv4 address, or empty", none, 0), "dns2");
  const char* bk[] = {"eth_cs", "eth_int"};
  CHECK_STR(cfg::errorKey("board", "eth_cs: GPIO 30: GPIO 26-32 belong to the SPI flash and PSRAM", bk, 2), "eth_cs");
  CHECK_STR(cfg::errorKey("system", "hostname: a-z, 0-9 and -, up to 32 characters", none, 0), "hostname");
  const char* ledKeys[] = {"pin", "pin2", "brightness"};
  CHECK_STR(cfg::errorKey("led", "pin2 35: refused (flash/PSRAM)", ledKeys, 3), "pin2");
  CHECK_STR(cfg::errorKey("led", "pin 3: strapping pin", ledKeys, 3), "pin");
  CHECK_STR(cfg::errorKey("led", "brightness: 1 to 255", ledKeys, 3), "brightness");
  CHECK(cfg::errorKey("led", "the second LED uses that GPIO", ledKeys, 3) == nullptr);
  CHECK(cfg::errorKey("net", "a network change is being tried", none, 0) == nullptr);

  char hint[5];
  cfg::secretHint("not-a-real-pass42", hint);
  CHECK_STR(hint, "..42");
  cfg::secretHint("short", hint);
  CHECK_STR(hint, "");
  cfg::secretHint(nullptr, hint);
  CHECK_STR(hint, "");
  bool set;
  cfg::hintFromMask("set (..3f)", &set, hint);
  CHECK(set && strcmp(hint, "..3f") == 0);
  cfg::hintFromMask("set", &set, hint);
  CHECK(set && hint[0] == 0);
  cfg::hintFromMask("not set", &set, hint);
  CHECK(!set && hint[0] == 0);
}

static uint32_t rndZero(uint32_t) { return 0; }
static uint32_t rndLast(uint32_t b) { return b - 1; }

static void testGeneratedPassword() {
  printf("a generated admin password\n");
  std::vector<std::string> seen;
  int bad = 0;
  for (int k = 0; k < 400; k++) {
    char pw[GEN_PASSWORD_LEN + 1];
    generatePassword(pw, crypto::randomBelow);
    bool ok = strlen(pw) == GEN_PASSWORD_LEN && pw[4] == '-' && pw[9] == '-' && pw[14] == '-';
    bool d = false, lo = false, up = false;
    for (size_t i = 0; i < GEN_PASSWORD_LEN; i++) {
      if (i % 5 == 4) continue;
      ok = ok && strchr(PASSWORD_ALPHABET, pw[i]) != nullptr;
      d = d || (pw[i] >= '0' && pw[i] <= '9');
      lo = lo || (pw[i] >= 'a' && pw[i] <= 'z');
      up = up || (pw[i] >= 'A' && pw[i] <= 'Z');
    }
    ok = ok && d && lo && up && strlen(pw) >= GW_PASSWORD_MIN && strlen(pw) <= GW_PASSWORD_MAX;
    bad += !ok;
    seen.push_back(pw);
  }
  CHECK(bad == 0);
  std::sort(seen.begin(), seen.end());
  CHECK(std::unique(seen.begin(), seen.end()) == seen.end());
  for (const char* c = "0O1lI5SBZo"; *c; c++) CHECK(strchr(PASSWORD_ALPHABET, *c) == nullptr);   // no look-alikes
  CHECK(strlen(PASSWORD_ALPHABET) == 52);
  // A broken random source still gives the three classes (forced in).
  for (auto fn : {rndZero, rndLast}) {
    char pw[GEN_PASSWORD_LEN + 1];
    generatePassword(pw, fn);
    bool d = false, lo = false, up = false;
    for (const char* c = pw; *c; c++) {
      d = d || (*c >= '0' && *c <= '9');
      lo = lo || (*c >= 'a' && *c <= 'z');
      up = up || (*c >= 'A' && *c <= 'Z');
    }
    CHECK(strlen(pw) == GEN_PASSWORD_LEN && d && lo && up);
  }
}

// ---- (1.1.0) a quick Yeelock command: steps, timings, the kept address and connection --------------
static void testYeelockFast() {
  printf("Yeelock: steps, timings, the address kept in NVS, the battery, the kept connection (1.1.0)\n");
  using namespace yeelock;
  CHECK_STR(stepName(STEP_CONNECTING), "connecting");
  CHECK_STR(stepName(STEP_SENDING), "sending");
  CHECK_STR(stepName(STEP_WAITING), "waiting");
  CHECK_STR(stepName(STEP_NONE), "");
  CHECK_STR(stepName(99), "");
  Timing t;
  memset(&t, 0, sizeof t);
  t.connectMs = 1240; t.sendMs = 35; t.answerMs = 610; t.totalMs = 1900;
  strcpy(t.answer, "UNLOCK_CMP");
  char s[120];
  timingText(t, s, sizeof s);
  CHECK_STR(s, "connect 1240 ms, send 35 ms, UNLOCK_CMP after 610 ms, total 1.9 s");
  // a kept connection, a scan, the battery after, no answer; a long total in whole seconds
  memset(&t, 0, sizeof t);
  t.reused = true; t.sendMs = 12; t.batteryMs = 180; t.totalMs = 4210;
  timingText(t, s, sizeof s);
  CHECK_STR(s, "kept connection, send 12 ms, no answer, battery 180 ms, total 4.2 s");
  memset(&t, 0, sizeof t);
  t.scanMs = 5003; t.connectMs = 900; t.discoverMs = 420; t.sendMs = 20; t.answerMs = 700; t.totalMs = 12345;
  strcpy(t.answer, "LOCK_CMP");
  timingText(t, s, sizeof s);
  CHECK_STR(s, "scan 5003 ms, connect 900 ms, discover 420 ms, send 20 ms, LOCK_CMP after 700 ms, total 12 s");
  char tiny[12];
  timingText(t, tiny, sizeof tiny);
  CHECK(strlen(tiny) == sizeof tiny - 1);   // cut, terminated
  // the address record
  uint8_t rec[ADDR_RECORD];
  CHECK(packAddr("E7:2A:11:00:9F:C4", 1, rec));
  CHECK(rec[0] == 0xE7 && rec[5] == 0xC4 && rec[6] == 1);
  char a[18];
  uint8_t ty = 9;
  CHECK(unpackAddr(rec, a, &ty) && ty == 1);
  CHECK_STR(a, "e7:2a:11:00:9f:c4");
  CHECK(packAddr(a, 0, rec) && unpackAddr(rec, a, &ty) && ty == 0);   // round trip
  CHECK(!packAddr("e7:2a:11:00:9f", 0, rec) && !packAddr("e7-2a-11-00-9f-c4", 0, rec) && !packAddr("e7:2a:11:00:9f:cg", 0, rec));
  CHECK(!packAddr(nullptr, 0, rec) && !packAddr("e7:2a:11:00:9f:c4", 7, rec));
  uint8_t none[ADDR_RECORD] = {0};
  CHECK(!unpackAddr(none, a, &ty));                                    // never stored
  uint8_t bad[ADDR_RECORD] = {1, 2, 3, 4, 5, 6, 0xFF};
  CHECK(!unpackAddr(bad, a, &ty));                                     // a broken type
  // the battery: never read, or older than an hour (millis() wrapping too)
  const uint32_t H = 3600000;
  CHECK(batteryDue(false, 0, 5000, H));
  CHECK(!batteryDue(true, 1000, 1000 + H - 1, H));
  CHECK(batteryDue(true, 1000, 1000 + H, H));
  CHECK(!batteryDue(true, 0xFFFFF000u, 0x00100000u, H));
  // the kept connection
  KeepWindow w;
  CHECK(!w.active() && !w.canReuse("front", 0) && !w.expired(0) && w.leftMs(0) == 0);
  w.open("front", 1000, 20000);
  CHECK(w.active() && w.canReuse("front", 1000) && w.canReuse("front", 20999));
  CHECK(!w.canReuse("cabinet", 2000));                                // another lock: never
  CHECK(w.leftMs(6000) == 15000 && !w.expired(20999));
  CHECK(w.expired(21000) && !w.canReuse("front", 21000) && w.leftMs(21000) == 0);
  w.close();
  CHECK(!w.active() && !w.expired(99999));
  w.open("front", 0xFFFFF000u, 20000);                                 // across the wrap
  CHECK(w.canReuse("front", 0x00000100u) && !w.expired(0x00000100u));
  CHECK(w.expired(0x00004000u));
  w.open("front", 5, 0);                                               // 0 s: nothing kept
  CHECK(!w.active() && !w.canReuse("front", 5));
}

// ---- (1.3.0) the board button's presses, local events ----------------------------------------------------

// Feeds a pattern: each pair (pressed, ms) holds that level that long, sampled every 10 ms; returns the presses.
static std::vector<uint8_t> presses(gw::button::Detector& d, std::initializer_list<std::pair<bool, uint32_t>> steps,
                                    uint32_t* now) {
  std::vector<uint8_t> out;
  for (auto& s : steps)
    for (uint32_t t = 0; t < s.second; t += 10) {
      uint8_t p = d.feed(*now, s.first);
      if (p) out.push_back(p);
      *now += 10;
    }
  return out;
}

static void testButton() {
  printf("the board button: single, double, triple, long, the hold zones, bounce\n");
  using namespace gw::button;
  uint32_t now = 1000;
  Detector d;
  auto r = presses(d, {{false, 100}, {true, 120}, {false, 600}}, &now);
  CHECK(r == std::vector<uint8_t>({P_SINGLE}));
  CHECK_STR(pressName(P_SINGLE), "press");
  r = presses(d, {{true, 100}, {false, 150}, {true, 100}, {false, 600}}, &now);
  CHECK(r == std::vector<uint8_t>({P_DOUBLE}));
  r = presses(d, {{true, 100}, {false, 150}, {true, 100}, {false, 150}, {true, 100}, {false, 600}}, &now);
  CHECK(r == std::vector<uint8_t>({P_TRIPLE}));
  CHECK_STR(pressName(P_TRIPLE), "triple_press");
  r = presses(d, {{true, 1500}, {false, 600}}, &now);
  CHECK(r == std::vector<uint8_t>({P_LONG}));
  // bounce (shorter than the debounce) is no press
  r = presses(d, {{true, 10}, {false, 20}, {true, 10}, {false, 600}}, &now);
  CHECK(r.empty());
  // a gap too long between two presses: two singles
  r = presses(d, {{true, 100}, {false, 600}, {true, 100}, {false, 600}}, &now);
  CHECK(r == std::vector<uint8_t>({P_SINGLE, P_SINGLE}));
  // the hold: the stages while held, the countdown, the result on release
  presses(d, {{true, 900}}, &now);
  CHECK(d.down() && d.stage(now) == S_LONG && d.countdown(now) == 0);
  presses(d, {{true, 9500}}, &now);
  CHECK(d.stage(now) == S_REBOOT && d.countdown(now) >= 9 && d.countdown(now) <= 10);
  r = presses(d, {{false, 100}}, &now);
  CHECK(r == std::vector<uint8_t>({P_HOLD_REBOOT}));
  presses(d, {{true, 20500}}, &now);
  CHECK(d.stage(now) == S_FACTORY && d.countdown(now) == 0);
  r = presses(d, {{false, 100}}, &now);
  CHECK(r == std::vector<uint8_t>({P_HOLD_FACTORY}));
  CHECK(!d.down() && d.stage(now) == S_NONE && d.heldMs(now) == 0);
  // millis() wrapping while held
  Detector w;
  uint32_t t = 0xFFFFFF00u;
  r = presses(w, {{true, 1000}, {false, 600}}, &t);
  CHECK(r == std::vector<uint8_t>({P_LONG}));
}

struct LeSeen {
  int n = 0;
  std::string entity, word;
  uint8_t kind = 0;
  int32_t value = 0;
};
static void leOne(const gw::localevents::Event& e, void* ctx) {
  LeSeen* s = (LeSeen*)ctx;
  s->n++;
  s->entity = e.entity;
  s->word = e.word;
  s->kind = e.kind;
  s->value = e.value;
}
static void leUnsub(const gw::localevents::Event&, void* ctx) { gw::localevents::unsubscribe(leUnsub, ctx); }

static void testLocalEvents() {
  printf("local events: subscribe, publish, unsubscribe\n");
  using namespace gw::localevents;
  LeSeen a, b;
  CHECK(subscribe(leOne, &a) && subscribe(leOne, &b) && !subscribe(leOne, &a) && !subscribe(nullptr, nullptr));
  CHECK(publish(gw::localevents::Event{"button.boot", K_PRESS, "double_press", 3, 1795900000}) == 2);
  CHECK(a.n == 1 && b.n == 1 && a.entity == "button.boot" && a.word == "double_press" && a.kind == K_PRESS && a.value == 3);
  unsubscribe(leOne, &b);
  publish(gw::localevents::Event{"blesense.hall_motion", K_BINARY, "on", 0, 0});
  CHECK(a.n == 2 && b.n == 1 && a.word == "on" && subscribers() == 1);
  CHECK(publish(gw::localevents::Event{nullptr, K_PRESS, "press", 0, 0}) == 0 && a.n == 2);   // no entity: nobody hears it
  int x = 0;
  CHECK(subscribe(leUnsub, &x) && subscribers() == 2);
  publish(gw::localevents::Event{"button.boot", K_PRESS, "press", 1, 0});   // a subscriber that leaves while it runs
  CHECK(subscribers() == 1 && a.n == 3);
  unsubscribe(leOne, &a);
  CHECK(subscribers() == 0);
  for (size_t i = 0; i < MAX_SUBSCRIBERS; i++) CHECK(subscribe(leOne, (void*)(uintptr_t)(i + 1)));
  CHECK(!subscribe(leOne, (void*)(uintptr_t)99));
  for (size_t i = 0; i < MAX_SUBSCRIBERS; i++) unsubscribe(leOne, (void*)(uintptr_t)(i + 1));
  CHECK_STR(kindName(K_PRESS), "press");
  CHECK_STR(kindName(K_DIMMER), "dimmer");
}

// (1.15.6) a JSON answer made valid UTF-8: a neighbour's Wi-Fi name in Latin-1 or cut mid-character made ZIGMon refuse it
// (1.15.8) the Bluetooth TX power: only the controller's steps, the strongest the default; the ESP_PWR_LVL index of each
static void testBleTxSteps() {
  CHECK(gw::ble::txStepOk(9) && gw::ble::txStepOk(-12) && gw::ble::txStepOk(0) && gw::ble::TX_MAX == 9);
  CHECK(!gw::ble::txStepOk(10) && !gw::ble::txStepOk(-13) && !gw::ble::txStepOk(1) && !gw::ble::txStepOk(127));
  int i = 0;
  for (int8_t s : gw::ble::TX_STEPS) { CHECK((s + 12) / 3 == i); i++; }   // ESP_PWR_LVL_N12 = 0 ... P9 = 7
}

static void testUtf8Repair() {
  auto fix = [](std::string x) { size_t n = gw::utf8Repair(&x[0], x.size()); return std::make_pair(x, n); };
  CHECK(fix("plain ascii").second == 0);
  CHECK(fix("\xc4\x8d\xc3\xa1st \xe2\x82\xac \xf0\x9f\x98\x80").second == 0);   // část € 😀 kept
  CHECK(fix("caf\xe9").first == "caf?" && fix("caf\xe9").second == 1);                       // Latin-1 é
  CHECK(fix("ab\xe2\x82").first == "ab??");                                              // € cut short at the end
  CHECK(fix("\xe2\x82x").first == "??x");                                                 // cut short mid-text
  CHECK(fix("\x80\xbf").first == "??");                                                   // stray continuations
  CHECK(fix("\xc0\xaf").first == "??");                                                   // overlong '/'
  CHECK(fix("\xe0\x80\xaf").first == "???");                                             // overlong, 3 bytes
  CHECK(fix("\xed\xa0\x80").first == "???");                                             // a UTF-16 surrogate
  CHECK(fix("\xf4\x90\x80\x80").first == "????");                                       // above U+10FFFF
  CHECK(fix("\xff\xfe").first == "??");
  CHECK(fix("{\"ssid\":\"Kav\xe1rna\"}").first == "{\"ssid\":\"Kav?rna\"}");
  std::string empty;
  CHECK(gw::utf8Repair(nullptr, 0) == 0 && empty.empty());
}

int main() {
  testUtf8Repair();
  testBleTxSteps();
  testButton();
  testLocalEvents();
  testRequestSig();
  testResponseSig();
  testPairing();
  testYeelock();
  testYeelockCodes();
  testLockItem();
  testPbkdf2();
  testReplayRing();
  testEventRing();
  testCli();
  testAuth();
  testSso();
  testUtil();
  testNetcfg();
  testLed();
  testMarker();
  testVersions();
  testImageAndUpload();
  testPicoImage();
  testRollback();
  testSignedChunk();
  testConfigFields();
  testGeneratedPassword();
  testYeelockFast();
  printf("\n%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
