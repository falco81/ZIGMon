// Native unit tests for the portable parts of the ZIGMon ESP32 Gateway firmware.
// Run with esp32/tests/run.sh. Asserts the vectors of esp32/PROTOCOL.md section 7.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "../ZigmonGateway/core_authlogic.h"
#include "../ZigmonGateway/core_cliline.h"
#include "../ZigmonGateway/core_crypto.h"
#include "../ZigmonGateway/core_eventring.h"
#include "../ZigmonGateway/core_netcfg.h"
#include "../ZigmonGateway/core_proto.h"
#include "../ZigmonGateway/core_util.h"
#include "../ZigmonGateway/led_logic.h"
#include "../ZigmonGateway/yeelock_codes.h"
#include "../ZigmonGateway/yeelock_proto.h"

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
  uint8_t n9[] = {0x09, 0x01};
  CHECK(yeelock::isTimeRequest(n9, 2));
  CHECK(!yeelock::isTimeRequest(n9 + 1, 1));
}

// ---- Yeelock notifications and the cloud request ---------------------------------------------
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
};
static void collectFn(const Event& e, void* ctx) {
  Collected* c = (Collected*)ctx;
  c->seqs.push_back(e.seq);
  c->states.push_back(e.state);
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
  CHECK(identifySecondsOk(1) && identifySecondsOk(120) && !identifySecondsOk(0) && !identifySecondsOk(121));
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
  id.start(100, 0);                                          // clamped to 1..120
  CHECK(id.active(100 + 999) && !id.active(100 + 1000));
  id.start(100, 500);
  CHECK(id.remainingS(100) == 120);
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
  led2WriteNew(2, false, false);                             // active high, dark: OUTPUT, LOW
  CHECK(g_pins.size() == 2 && g_pins[0].what == 'm' && g_pins[0].pin == 2 && g_pins[0].val == OUTPUT_ && g_pins[1].what == 'w' && g_pins[1].val == 0);
  led2WriteNew(2, false, false);                             // unchanged: not written
  CHECK(g_pins.size() == 2);
  led2WriteNew(2, false, true);                              // lit: HIGH
  CHECK(g_pins.size() == 3 && g_pins[2].val == 1);
  led2WriteNew(2, true, true);                               // active low now: released, then lit = LOW
  CHECK(g_pins.size() == 7 && g_pins[3].what == 'w' && g_pins[3].val == 0 && g_pins[4].what == 'm' && g_pins[4].val == INPUT_);
  CHECK(g_pins[5].what == 'm' && g_pins[5].val == OUTPUT_ && g_pins[6].what == 'w' && g_pins[6].pin == 2 && g_pins[6].val == 0);
  led2WriteNew(2, true, false);                              // active low, dark: HIGH
  CHECK(g_pins.size() == 8 && g_pins[7].val == 1);
  led2WriteNew(21, true, false);                             // another pin: the old one dark (HIGH) and an input
  CHECK(g_pins[8].pin == 2 && g_pins[8].val == 1 && g_pins[9].pin == 2 && g_pins[9].what == 'm' && g_pins[9].val == INPUT_);
  CHECK(g_pins[10].pin == 21 && g_pins[10].val == OUTPUT_ && g_pins[11].pin == 21 && g_pins[11].val == 1);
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
}

int main() {
  testRequestSig();
  testResponseSig();
  testPairing();
  testYeelock();
  testYeelockCodes();
  testPbkdf2();
  testReplayRing();
  testEventRing();
  testCli();
  testAuth();
  testUtil();
  testNetcfg();
  testLed();
  printf("\n%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
