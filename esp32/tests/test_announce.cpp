// Native unit tests of "Tell ZIGMon when my address changes" (PROTOCOL.md 15, core_announce_logic.h): when a
// notice goes out (on boot, on a new address, settled, rate-limited, backing off, giving up, kicked), the notice's
// body and signature against the vector in PROTOCOL.md 15 (ZIGMon checks the same one), ZIGMon's signed
// answer, ZIGMon's URL, the HTTP answer. Run with esp32/tests/run.sh.
#include <stdio.h>
#include <string.h>

#include <string>

#include "../ZigmonGateway/core_announce_logic.h"

using namespace gw::announce;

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

static uint32_t ip(const char* s) {
  uint32_t v = 0;
  CHECK(parseIp(s, &v));
  return v;
}

static void testWatch() {
  IpWatch w;
  const uint32_t A = ip("192.168.1.40"), B = ip("192.168.1.41"), C = ip("10.0.0.7");
  uint32_t t = 100;
  CHECK(!w.due(t));                       // no address yet
  w.feed(0, t);
  CHECK(!w.due(t));
  // on boot: the first address, once it has settled for SETTLE_S
  w.feed(A, t);
  CHECK(!w.due(t) && !w.due(t + IpWatch::SETTLE_S - 1));
  t += IpWatch::SETTLE_S;
  CHECK(w.due(t));
  w.started(t);
  CHECK(w.inFlight() && !w.due(t + 1000));   // one at a time
  w.done(true, t + 1);
  CHECK(!w.inFlight() && w.told() == A && !w.due(t + 2) && !w.due(t + 5000));
  // the same address fed again: nothing
  w.feed(A, t + 10);
  CHECK(!w.due(t + 100));
  // a new address (DHCP renewal with another lease, Wi-Fi to Ethernet): told after it settled, but not within
  // MIN_GAP_S of the last notice
  w.feed(B, t + 20);
  CHECK(!w.due(t + 24) && !w.due(t + 59));
  CHECK(w.nextIn(t + 30) == IpWatch::MIN_GAP_S - 30);
  CHECK(w.due(t + IpWatch::MIN_GAP_S));
  t += IpWatch::MIN_GAP_S;
  w.started(t);
  // a failure: 60 s, then 120, 240, 480, 600, 600 ...
  w.done(false, t);
  CHECK(w.tries() == 1 && !w.due(t + 59) && w.due(t + 60));
  uint32_t waits[] = {120, 240, 480, 600, 600, 600};
  for (int i = 0; i < 6; i++) {
    t += 1000;
    CHECK(w.due(t));
    w.started(t);
    w.done(false, t);
    CHECK(!w.due(t + waits[i] - 1) && w.due(t + waits[i]));
  }
  t += 1000;
  CHECK(w.due(t));
  w.started(t);
  w.done(false, t);                       // the 8th failure: gives up for this address
  CHECK(w.gaveUp() && !w.due(t + 100000) && w.nextIn(t) == 0);
  // kick ("Send now"): tried again soon - KICK_GAP_S after the kick
  w.kick(t + 1);
  CHECK(!w.gaveUp() && !w.due(t + IpWatch::KICK_GAP_S) && w.due(t + 1 + IpWatch::KICK_GAP_S));
  w.started(t + 20);
  w.done(true, t + 20);
  CHECK(w.told() == B);
  // the address goes away (cable pulled) and another comes: told; a lost address is never announced
  w.feed(0, t + 100);
  CHECK(!w.due(t + 1000));
  w.feed(C, t + 200);
  CHECK(w.due(t + 205));
  // flapping: an address that does not stay SETTLE_S is not announced
  IpWatch f;
  f.feed(A, 10);
  f.feed(B, 12);
  f.feed(A, 14);
  CHECK(!f.due(16) && f.due(19));
  // kick with nothing told: as on boot
  IpWatch k;
  k.feed(A, 10);
  k.kick(11);
  CHECK(!k.due(12) && k.due(15));
}

static void testIp() {
  char b[16];
  ipText(ip("192.168.1.41"), b);
  CHECK_STR(b, "192.168.1.41");
  uint32_t v;
  CHECK(parseIp("0.0.0.0", &v) && v == 0);
  CHECK(!parseIp("256.1.1.1", &v) && !parseIp("1.2.3", &v) && !parseIp("1.2.3.4.5", &v) && !parseIp("a.b.c.d", &v) &&
        !parseIp("", &v) && !parseIp("1.2.3.4 ", &v) && !parseIp("1..2.3", &v) && !parseIp("0001.2.3.4", &v));
  // the first byte is the lowest, as an IPAddress's uint32_t on the ESP32
  CHECK(ip("1.2.3.4") == 0x04030201u);
}

static void testUrl() {
  Url u;
  const char* err = "";
  CHECK(parseUrl("https://192.168.1.10", &u, &err) && u.tls && u.port == 443);
  CHECK_STR(u.host, "192.168.1.10");
  CHECK_STR(u.path, "/index.php?api=esp-announce");
  CHECK(parseUrl("https://zigmon.lan:8443/", &u, &err) && u.port == 8443);
  CHECK_STR(u.path, "/index.php?api=esp-announce");
  CHECK(parseUrl("zigmon.lan", &u, &err) && u.tls && u.port == 443);
  CHECK(parseUrl("http://10.0.0.2:8080/zigmon/index.php", &u, &err) && !u.tls && u.port == 8080);
  CHECK_STR(u.path, "/zigmon/index.php?api=esp-announce");
  CHECK(parseUrl("https://h/zigmon/index.php/", &u, &err));
  CHECK_STR(u.path, "/zigmon/index.php?api=esp-announce");
  CHECK(parseUrl("https://h/custom/path?api=esp-announce", &u, &err));
  CHECK_STR(u.path, "/custom/path?api=esp-announce");
  CHECK(parseUrl("http://h", &u, &err) && u.port == 80);
  const char* bad[] = {"", "ftp://x", "https://", "https://:443", "https://a b", "https://h:0", "https://h:70000",
                       "https://h/a b", "https://h/\"x", "https://-h", "https://h.", "https://h?x=1", "https://h:12x"};
  for (const char* b : bad) {
    err = "";
    bool ok = parseUrl(b, &u, &err);
    CHECK(!ok && *err);
    if (ok) printf("    taken: %s\n", b);
  }
  std::string longu = "https://h/" + std::string(200, 'a');
  CHECK(!parseUrl(longu.c_str(), &u, &err));
}

static void testBodyAndSig() {
  char body[320];
  size_t n = buildBody(body, sizeof body, "a1b2c3d4e5f6", ip("192.168.1.41"), 443, "zigmon-gw-d4e5f6", "wifi", "1.3.0",
                       "9f3a01c2", "changed");
  CHECK_STR(std::string(body, n),
            "{\"v\":1,\"id\":\"a1b2c3d4e5f6\",\"ip\":\"192.168.1.41\",\"port\":443,\"hostname\":\"zigmon-gw-d4e5f6\","
            "\"net\":\"wifi\",\"fw\":\"1.3.0\",\"boot\":\"9f3a01c2\",\"why\":\"changed\"}");
  // PROTOCOL.md 15's vector: device key 000102...1f, ts 1764340000, nonce 00112233...ff
  uint8_t key[32];
  for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
  char sig[65];
  sign(key, "a1b2c3d4e5f6", "1764340000", "00112233445566778899aabbccddeeff", body, n, sig);
  CHECK_STR(sig, "a1b50f7c399962499fcbffcbb2c941f85733c0c79816788dc68be2e5d9b58219");
  // another nonce, another ts, another body: another signature
  char sig2[65];
  sign(key, "a1b2c3d4e5f6", "1764340001", "00112233445566778899aabbccddeeff", body, n, sig2);
  CHECK(strcmp(sig, sig2) != 0);
  sign(key, "a1b2c3d4e5f6", "1764340000", "00112233445566778899aabbccddeeff", body, n - 1, sig2);
  CHECK(strcmp(sig, sig2) != 0);
  // a value that is not plain is refused, never escaped; no address, no notice; too small a buffer
  CHECK(buildBody(body, sizeof body, "a1b2c3d4e5f6", ip("1.2.3.4"), 443, "x\"y", "wifi", "1.3.0", "b", "boot") == 0);
  CHECK(buildBody(body, sizeof body, "a1b2c3d4e5f6", ip("1.2.3.4"), 443, "h", "wifi", "1.3.0", "b\\", "boot") == 0);
  CHECK(buildBody(body, sizeof body, "a1b2c3d4e5f6", ip("1.2.3.4"), 443, "h\n", "wifi", "1.3.0", "b", "boot") == 0);
  CHECK(buildBody(body, sizeof body, "a1b2c3d4e5f6", 0, 443, "h", "wifi", "1.3.0", "b", "boot") == 0);
  CHECK(buildBody(body, 40, "a1b2c3d4e5f6", ip("1.2.3.4"), 443, "h", "wifi", "1.3.0", "b", "boot") == 0);
}

static void testAnswer() {
  uint8_t key[32];
  for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
  const char* nonce = "00112233445566778899aabbccddeeff";
  char r[16];
  std::string good = "{\"ok\": true, \"result\": \"checking\", \"sig\": \"307be0deda1510b4e2711329096c65a66385f8f7281d3169801688052ca7ebf3\"}";
  CHECK(answerOk(key, nonce, good.c_str(), good.size(), r));
  CHECK_STR(r, "checking");
  // the result changed, the nonce another, the key another, no sig: refused
  std::string same = good;
  same.replace(same.find("checking"), 8, "same\",\"x\":\"");
  CHECK(!answerOk(key, nonce, same.c_str(), same.size(), r));
  CHECK(!answerOk(key, "ffffffffffffffffffffffffffffffff", good.c_str(), good.size(), r));
  uint8_t other[32] = {0};
  CHECK(!answerOk(other, nonce, good.c_str(), good.size(), r));
  std::string nosig = "{\"ok\":true,\"result\":\"checking\"}";
  CHECK(!answerOk(key, nonce, nosig.c_str(), nosig.size(), r));
  CHECK(!answerOk(key, nonce, good.c_str(), 40, r));   // cut short
}

static void testHttp() {
  int st = 0;
  size_t at = 0;
  const char* a = "HTTP/1.0 202 Accepted\r\nContent-Type: application/json\r\n\r\n{\"ok\":true}";
  CHECK(parseHttp(a, strlen(a), &st, &at) && st == 202 && strcmp(a + at, "{\"ok\":true}") == 0);
  const char* b = "HTTP/1.1 404 Not Found\r\n\r\n";
  CHECK(parseHttp(b, strlen(b), &st, &at) && st == 404 && at == strlen(b));
  CHECK(!parseHttp("HTTP/1.0 20", 11, &st, &at));
  const char* c = "HTTP/1.0 200 OK\r\nX: y\r\n";   // the headers not ended yet
  CHECK(!parseHttp(c, strlen(c), &st, &at));
  const char* d = "SSH-2.0-OpenSSH\r\n\r\n";
  CHECK(!parseHttp(d, strlen(d), &st, &at));
}

int main() {
  testWatch();
  testIp();
  testUrl();
  testBodyAndSig();
  testAnswer();
  testHttp();
  printf("\nannounce: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
