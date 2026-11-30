// Native tests of updates from GitHub (1.1.0): Ed25519 verification against OpenSSL signatures
// (and RFC 8032), SHA-512, firmware.json parsing, the source URL, versions and the chip check.
// Run by esp32/tests/run.sh.
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "../ZigmonGateway/core_ed25519.h"
#include "../ZigmonGateway/core_ghlogic.h"
#include "vectors_ed25519.h"

using namespace gw;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)
#define CHECK_STR(a, b)                                                                   \
  do {                                                                                    \
    std::string _a = (a) ? (a) : "(null)", _b = (b);                                      \
    if (_a == _b) g_pass++;                                                               \
    else { g_fail++; printf("  FAIL %s:%d: %s\n    got  %s\n    want %s\n", __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); } \
  } while (0)

static void testSha512() {
  printf("SHA-512\n");
  uint8_t out[64];
  for (const EdVec& v : VEC) {
    ed25519::Sha512 s;
    ed25519::sha512Begin(&s);
    ed25519::sha512Update(&s, (const uint8_t*)v.msg, v.len);
    ed25519::sha512Finish(&s, out);
    CHECK(memcmp(out, v.sha512, 64) == 0);
    // in pieces of odd sizes: the same
    ed25519::sha512Begin(&s);
    for (size_t i = 0; i < v.len;) {
      size_t k = (i % 7) + 1;
      if (k > v.len - i) k = v.len - i;
      ed25519::sha512Update(&s, (const uint8_t*)v.msg + i, k);
      i += k;
    }
    ed25519::sha512Finish(&s, out);
    CHECK(memcmp(out, v.sha512, 64) == 0);
  }
  ed25519::Sha512 s;
  ed25519::sha512Begin(&s);
  ed25519::sha512Finish(&s, out);
  CHECK(memcmp(out, SHA512_EMPTY, 64) == 0);
}

static void testEd25519() {
  printf("Ed25519: OpenSSL's signatures, tampered messages and signatures, RFC 8032\n");
  CHECK(ed25519::verify(RFC1_SIG, RFC1_PUB, nullptr, 0));
  for (const EdVec& v : VEC) {
    const uint8_t* m = (const uint8_t*)v.msg;
    CHECK(ed25519::verify(v.sig, VEC_PUB, m, v.len));
    // the wrong key: the release key did not sign these
    CHECK(!ed25519::verify(v.sig, gh::RELEASE_KEY, m, v.len));
    // a message one bit off, one byte shorter, one byte longer
    std::string t(v.msg, v.len);
    t[v.len / 2] ^= 0x01;
    CHECK(!ed25519::verify(v.sig, VEC_PUB, (const uint8_t*)t.data(), t.size()));
    CHECK(!ed25519::verify(v.sig, VEC_PUB, m, v.len - 1));
    std::string longer(v.msg, v.len);
    longer += ' ';
    CHECK(!ed25519::verify(v.sig, VEC_PUB, (const uint8_t*)longer.data(), longer.size()));
    // each half of the signature tampered with
    for (int at : {0, 17, 31, 32, 50, 63}) {
      uint8_t sig[64];
      memcpy(sig, v.sig, 64);
      sig[at] ^= 0x40;
      CHECK(!ed25519::verify(sig, VEC_PUB, m, v.len));
    }
    // s + L (the same point, a non-canonical scalar): refused, as OpenSSL and RFC 8032 do
    {
      static const uint8_t L[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7,
                                    0xa2, 0xde, 0xf9, 0xde, 0x14, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10};
      uint8_t sig[64];
      memcpy(sig, v.sig, 64);
      unsigned carry = 0;
      for (int i = 0; i < 32; i++) {
        unsigned x = sig[32 + i] + L[i] + carry;
        sig[32 + i] = (uint8_t)x;
        carry = x >> 8;
      }
      CHECK(!ed25519::verify(sig, VEC_PUB, m, v.len));
    }
    // a public key that is not a point
    uint8_t bad[32];
    memset(bad, 0xff, 32);
    CHECK(!ed25519::verify(v.sig, bad, m, v.len));
  }
}

static void testUrl() {
  printf("the source URL\n");
  CHECK(gh::urlProblem(gh::DEFAULT_URL) == nullptr);
  CHECK(gh::urlProblem("https://example.org/fw/") == nullptr);
  CHECK(gh::urlProblem("http://example.org/fw/") != nullptr);
  CHECK(gh::urlProblem("https://example.org/fw") != nullptr);           // not a folder
  CHECK(gh::urlProblem("https://user:pw@example.org/fw/") != nullptr);
  CHECK(gh::urlProblem("https:///fw/") != nullptr);
  CHECK(gh::urlProblem("https://example.org") != nullptr);
  CHECK(gh::urlProblem("https://exa mple.org/fw/") != nullptr);
  CHECK(gh::urlProblem("https://example.org/fw/?x=/") != nullptr);
  CHECK(gh::urlProblem("") != nullptr && gh::urlProblem(nullptr) != nullptr);
  std::string longUrl = "https://example.org/" + std::string(150, 'a') + "/";
  CHECK(gh::urlProblem(longUrl.c_str()) != nullptr);
  char out[200];
  CHECK(gh::joinUrl(gh::DEFAULT_URL, "firmware.json", out, sizeof out));
  CHECK_STR(out, "https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/dist/firmware.json");
  CHECK(!gh::joinUrl(gh::DEFAULT_URL, "../x.bin", out, sizeof out));
  CHECK(!gh::joinUrl(gh::DEFAULT_URL, ".hidden", out, sizeof out));
  CHECK(!gh::joinUrl(gh::DEFAULT_URL, "a/b.bin", out, sizeof out));
  CHECK(!gh::joinUrl(gh::DEFAULT_URL, "firmware.json", out, 20));      // does not fit: nothing
  CHECK_STR(out, "");
  gh::urlHost(gh::DEFAULT_URL, out, sizeof out);
  CHECK_STR(out, "raw.githubusercontent.com");
  gh::urlHost("https://h.example:8443/x/", out, sizeof out);
  CHECK_STR(out, "h.example");
  // (1.3.1) the radio images' own source: "" / "default" follows the gateway's, else checked as the gateway's is
  char r[gh::URL_MAX + 1];
  CHECK(gh::radioUrlAsked("https://fork.example/zigmon/dist/", r, sizeof r) == nullptr);
  CHECK_STR(r, "https://fork.example/zigmon/dist/");
  CHECK_STR(gh::radioSource(gh::DEFAULT_URL, r), "https://fork.example/zigmon/dist/");      // used for the radio's check
  CHECK(gh::radioUrlAsked("default", r, sizeof r) == nullptr);
  CHECK_STR(r, "");
  CHECK(gh::radioUrlAsked("", r, sizeof r) == nullptr);
  CHECK_STR(r, "");
  CHECK_STR(gh::radioSource("https://gw.example/dist/", r), "https://gw.example/dist/");    // none: the gateway's source
  CHECK_STR(gh::radioSource("https://gw.example/dist/", nullptr), "https://gw.example/dist/");
  CHECK(gh::radioUrlAsked("http://fork.example/dist/", r, sizeof r) != nullptr);             // https only
  CHECK_STR(r, "");
  CHECK(gh::radioUrlAsked("https://fork.example/dist", r, sizeof r) != nullptr);             // a folder: ends in /
  CHECK(gh::radioUrlAsked("https://u:p@fork.example/dist/", r, sizeof r) != nullptr);
  CHECK(gh::radioUrlAsked(longUrl.c_str(), r, sizeof r) != nullptr);
  CHECK_STR(gh::radioSource("https://gw.example/dist/", "http://bad.example/"), "https://gw.example/dist/");  // never a bad one
}

static const char* M_OK =
    "{\"product\":\"ZIGMon Gateway\",\"name\":\"ZigmonGateway\",\"version\":\"1.2.0\",\"proto\":1,"
    "\"builds\":[{\"file\":\"ZigmonGateway-1.2.0-esp32.bin\",\"size\":1800000,\"chip\":\"esp32\","
    "\"sha256\":\"00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\",\"build\":1795900000},"
    "{\"file\":\"ZigmonGateway-1.2.0-esp32s3.bin\",\"size\":1963168,\"chip\":\"esp32s3\","
    "\"sha256\":\"CFBF91711F194E952C057D35F4A047D78DDE39345A023F1698350F240425193C\",\"build\":1795905915,"
    "\"fqbn\":\"esp32:esp32:esp32s3:FlashSize=16M\",\"board\":{\"psram\":\"OPI PSRAM\",\"x\":[1,2.5,-3e2,true,null]}}],"
    "\"source\":{\"file\":\"ZigmonGateway-1.2.0.zip\",\"size\":5,\"sha256\":\"ab\"},"
    "\"built_with\":{\"core\":\"esp32:esp32@3.3.13\",\"libs\":{\"a\\\"b\":\"1\\u00e9\"}},\"sources_sha256\":\"x\"}";

static void testManifest() {
  printf("firmware.json\n");
  gh::Manifest m;
  char why[96] = {0};
  CHECK(gh::parseManifest(M_OK, strlen(M_OK), "esp32s3", &m, why, sizeof why));
  CHECK_STR(m.version, "1.2.0");
  CHECK(m.proto == 1 && m.builds == 2 && m.hasBuild);
  CHECK_STR(m.build.chip, "esp32s3");
  CHECK_STR(m.build.file, "ZigmonGateway-1.2.0-esp32s3.bin");
  CHECK(m.build.size == 1963168 && m.build.build == 1795905915);
  CHECK_STR(m.build.sha256, "cfbf91711f194e952c057d35f4a047d78dde39345a023f1698350f240425193c");   // lower-cased
  CHECK(gh::parseManifest(M_OK, strlen(M_OK), "esp32c3", &m, why, sizeof why) && !m.hasBuild);
  // the real one, as tools/build-firmware.sh writes it
  CHECK(gh::parseManifest(VEC[0].msg, VEC[0].len, "esp32s3", &m, why, sizeof why));
  CHECK(m.hasBuild && m.build.size > 100000);

  auto bad = [&](const std::string& s, const char* want) {
    char w[96] = {0};
    gh::Manifest x;
    bool ok = gh::parseManifest(s.data(), s.size(), "esp32s3", &x, w, sizeof w);
    CHECK(!ok);
    if (!ok && want && !strstr(w, want)) {
      g_fail++;
      printf("  FAIL: %s\n    said %s, want ...%s...\n", s.substr(0, 60).c_str(), w, want);
    }
  };
  std::string ok = M_OK;
  auto rep = [&](const char* a, const char* b) {
    std::string s = ok;
    size_t at = s.find(a);
    if (at == std::string::npos) { g_fail++; printf("  FAIL: no %s in the manifest\n", a); return s; }
    return s.replace(at, strlen(a), b);
  };
  bad(rep("ZIGMon Gateway", "ZIGMon Notifier"), "not of the ZIGMon Gateway");
  bad(rep("\"version\":\"1.2.0\"", "\"version\":\"1.2\""), "version");
  bad(rep("\"size\":1963168", "\"size\":-1"), "whole number");
  bad(rep("\"size\":1963168", "\"size\":1.5"), "whole number");
  bad(rep("\"size\":1963168", "\"size\":99999999999"), "whole number");
  bad(rep("\"size\":1963168", "\"size\":\"1963168\""), "whole number");
  bad(rep("CFBF91711F", "ZZBF91711F"), "sha256");
  bad(rep("ZigmonGateway-1.2.0-esp32s3.bin", "../evil.bin"), "file name");
  bad(rep("\"chip\":\"esp32\"", "\"chip\":\"esp32s3\""), "two builds");
  bad(rep(",\"chip\":\"esp32s3\"", ""), "lacks");
  bad(ok.substr(0, ok.size() - 1), "does not read");
  bad(ok + "x", "more after");
  bad("[]", "not a JSON object");
  bad("", "empty");
  bad(std::string(20000, ' '), "too big");
  bad(rep("\"proto\":1", "\"proto\":01"), nullptr);
  bad(std::string(40, '[') + std::string(40, ']'), nullptr);
  // nesting deeper than the reader goes, inside a value it skips
  bad(rep("\"sources_sha256\":\"x\"", ("\"deep\":" + std::string(30, '[') + std::string(30, ']')).c_str()), "does not read");
  bad(rep("\"builds\":[", "\"builds\":{"), "not a list");

  // (1.3.0) radio_builds: the gateway firmware's reader (as 1.1.0-1.2.0 have it) skips them; the radio reader picks
  // the one of its target and board
  const char* RB = "\"radio_builds\":[{\"target\":\"efr32mg26\",\"board\":\"slzb-06mg26u\",\"product\":\"ZIGMon radio\","
                   "\"file\":\"zigmon-radio-1.0.1.gbl\",\"version\":\"1.0.1\",\"size\":81924,\"sha256\":\""
                   "87B505BF5E63F392DD414FFC1447390A45438D3A3EAEF62097B7DCA9F0998EFD\",\"sources_sha256\":\"ab\","
                   "\"extra\":{\"x\":[1,2]}},{\"target\":\"efr32mg21\",\"board\":\"slzb-07\",\"file\":\"r.gbl\","
                   "\"version\":\"2.0.0\",\"size\":5000,\"sha256\":\""
                   "0000000000000000000000000000000000000000000000000000000000000000\"}],";
  std::string withRadio = ok;
  withRadio.insert(withRadio.find("\"builds\":["), RB);
  CHECK(gh::parseManifest(withRadio.data(), withRadio.size(), "esp32s3", &m, why, sizeof why) && m.builds == 2 && m.hasBuild);
  gh::RadioManifest rm;
  CHECK(gh::parseRadioManifest(withRadio.data(), withRadio.size(), "efr32mg26", "slzb-06mg26u", &rm, why, sizeof why));
  CHECK(rm.hasBuild && rm.builds == 2 && rm.build.size == 81924);
  CHECK_STR(rm.build.version, "1.0.1");
  CHECK_STR(rm.build.file, "zigmon-radio-1.0.1.gbl");
  CHECK_STR(rm.build.sha256, "87b505bf5e63f392dd414ffc1447390a45438d3a3eaef62097b7dca9f0998efd");
  CHECK(gh::parseRadioManifest(withRadio.data(), withRadio.size(), "efr32mg26", "generic", &rm, why, sizeof why) && !rm.hasBuild);
  CHECK(gh::parseRadioManifest(ok.data(), ok.size(), "efr32mg26", "slzb-06mg26u", &rm, why, sizeof why) && !rm.hasBuild && !rm.builds);
  auto radioBad = [&](const std::string& s, const char* want) {
    char w[96] = {0};
    gh::RadioManifest x;
    bool okp = gh::parseRadioManifest(s.data(), s.size(), "efr32mg26", "slzb-06mg26u", &x, w, sizeof w);
    CHECK(!okp && strstr(w, want));
    if (okp || !strstr(w, want)) printf("    said %s, want ...%s...\n", w, want);
  };
  auto repR = [&](const char* a, const char* b) {
    std::string s = withRadio;
    size_t at = s.find(a);
    return at == std::string::npos ? s : s.replace(at, strlen(a), b);
  };
  radioBad(repR("\"target\":\"efr32mg21\",\"board\":\"slzb-07\"", "\"target\":\"efr32mg26\",\"board\":\"slzb-06mg26u\""), "two radio builds");
  radioBad(repR("zigmon-radio-1.0.1.gbl", "../x.gbl"), "file name");
  radioBad(repR("\"version\":\"1.0.1\"", "\"version\":\"1.0\""), "version");
  radioBad(repR("\"size\":81924", "\"size\":99999999"), "lacks");
  radioBad(repR("\"size\":5000", "\"size\":\"5000\""), "whole number");
  radioBad(repR("ZIGMon Gateway", "ZIGMon Notifier"), "not of the ZIGMon Gateway");
  bad(rep("\"name\":\"ZigmonGateway\"", "\"name\":\"Zigmon\\u0000Gateway\""), "not of the ZIGMon Gateway");
}

static void testVersions() {
  printf("versions, the chip, the install rules\n");
  CHECK(gh::offerOf("1.2.0", "1.1.0") == gh::Offer::Newer);
  CHECK(gh::offerOf("1.10.0", "1.9.9") == gh::Offer::Newer);    // numbers, not text
  CHECK(gh::offerOf("1.1.0", "1.1.0") == gh::Offer::Same);
  CHECK(gh::offerOf("1.0.3", "1.1.0") == gh::Offer::Older);
  CHECK(gh::offerOf("1.1", "1.1.0") == gh::Offer::Invalid);
  CHECK_STR(gh::offerName(gh::Offer::Newer), "newer");
  gh::Manifest m;
  char why[96];
  CHECK(gh::parseManifest(M_OK, strlen(M_OK), "esp32s3", &m, why, sizeof why));
  bool down = false;
  CHECK(gh::installProblem(m, "esp32s3", "1.1.0", false, 3145728, &down) == nullptr && !down);
  CHECK(gh::installProblem(m, "esp32s3", "1.2.0", true, 3145728, &down) != nullptr);          // the same: no
  CHECK(gh::installProblem(m, "esp32s3", "1.3.0", false, 3145728, &down) != nullptr && down);  // older: confirm
  CHECK(gh::installProblem(m, "esp32s3", "1.3.0", true, 3145728, &down) == nullptr && !down);
  CHECK(gh::installProblem(m, "esp32s3", "1.1.0", false, 1900000, &down) != nullptr);          // does not fit
  // (5.62) the sketch's partitions.csv has 6 MB slots; a gateway still on the old layout has 3 MB ones and
  // keeps them over the air: an image bigger than ITS slot is refused, one that fits the 6 MB slot taken
  {
    gh::Manifest b = m;
    b.build.size = 3145728 + 1;
    CHECK_STR(gh::installProblem(b, "esp32s3", "1.1.0", false, 3145728, &down), "the image does not fit the app partition");
    CHECK(gh::installProblem(b, "esp32s3", "1.1.0", false, 6291456, &down) == nullptr);
    b.build.size = 6291456 + 1;
    CHECK(gh::installProblem(b, "esp32s3", "1.1.0", false, 6291456, &down) != nullptr);
  }
  CHECK(gh::installProblem(m, "esp32c3", "1.1.0", false, 3145728, &down) != nullptr);          // another chip
  CHECK(gh::parseManifest(M_OK, strlen(M_OK), "esp32c3", &m, why, sizeof why));
  CHECK(gh::installProblem(m, "esp32c3", "1.1.0", false, 3145728, &down) != nullptr);          // no build for it
}

// (1.3.0) An SLZB-06Mg26U said "firmware.json.sig: HTTP -1": the status esp_http_client keeps when no status line was
// read. The reason is now what the client captured, and a broken connection is tried once more with a fresh client.
static void testGetFailure() {
  printf("HTTPS GET failures: the reason, the retry rule\n");
  char t[160];
  const char* H = "raw.githubusercontent.com";
  gh::GetFailure f;
  // fetch_headers failed, the server closed the connection (esp-tls: ESP_ERR_ESP_TLS_TCP_CLOSED_FIN)
  f.stage = gh::GetStage::Headers;
  f.ret = -1;
  f.status = -1;
  f.lastName = "ESP_ERR_ESP_TLS_TCP_CLOSED_FIN";
  gh::getFailureText(f, H, 20, t, sizeof t);
  CHECK_STR(t, "no answer from raw.githubusercontent.com: it closed the connection");
  CHECK(strstr(t, "HTTP -1") == nullptr);
  // the TLS read failed: mbedTLS code (esp-tls keeps it positive) and errno, with RAM
  f.lastName = "ESP_ERR_MBEDTLS_SSL_READ_FAILED";
  f.tlsCode = 0x50;
  f.sockErrno = ECONNRESET;
  f.intFree = 120 * 1024;
  f.intLargest = 40 * 1024 + 5;
  gh::getFailureText(f, H, 20, t, sizeof t);
  char want[200];
  snprintf(want, sizeof want, "no answer from raw.githubusercontent.com: TLS read failed ("
           "mbedTLS -0x0050: connection reset; errno %d); RAM free 120 KB, block 40 KB", ECONNRESET);
  CHECK_STR(t, want);
  CHECK(strlen(t) < 170 && strlen(t) + strlen("install: firmware.json.sig: ") < 200);   // fits the status's error
  // out of memory while reading (the sign does not matter)
  f = gh::GetFailure();
  f.stage = gh::GetStage::Headers;
  f.ret = -1;
  f.tlsCode = -0x7F00;
  gh::getFailureText(f, H, 20, t, sizeof t);
  CHECK_STR(t, "no answer from raw.githubusercontent.com: TLS read failed (mbedTLS -0x7F00: out of memory)");
  // a timeout
  f = gh::GetFailure();
  f.stage = gh::GetStage::Headers;
  f.ret = -gh::HTTP_EAGAIN;
  gh::getFailureText(f, H, 20, t, sizeof t);
  CHECK_STR(t, "no answer from raw.githubusercontent.com: nothing within 20 s");
  // nothing captured at all
  f = gh::GetFailure();
  f.stage = gh::GetStage::Headers;
  f.ret = -1;
  gh::getFailureText(f, H, 20, t, sizeof t);
  CHECK_STR(t, "no answer from raw.githubusercontent.com: the read failed (ESP_FAIL, no cause given)");
  // the connection
  f = gh::GetFailure();
  f.stage = gh::GetStage::Connect;
  f.ret = 0x7002;
  f.retName = "ESP_ERR_HTTP_CONNECT";
  f.lastName = "ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME";
  gh::getFailureText(f, H, 20, t, sizeof t);
  CHECK_STR(t, "no connection to raw.githubusercontent.com (ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME)");
  f.lastName = nullptr;
  gh::getFailureText(f, H, 20, t, sizeof t);
  CHECK_STR(t, "no connection to raw.githubusercontent.com (ESP_ERR_HTTP_CONNECT)");
  f.oom = true;
  gh::getFailureText(f, H, 20, t, sizeof t);
  CHECK_STR(t, "no memory for the TLS session (mbedTLS -0x7F00): see `mem`");
  // HTTP answers as before
  f = gh::GetFailure();
  f.stage = gh::GetStage::Status;
  f.status = 404;
  gh::getFailureText(f, H, 20, t, sizeof t);
  CHECK_STR(t, "HTTP 404 (not found)");
  f.status = 302;
  gh::getFailureText(f, H, 20, t, sizeof t);
  CHECK_STR(t, "HTTP 302 (a redirect: not followed)");
  // body
  f = gh::GetFailure();
  f.stage = gh::GetStage::Body;
  f.lastName = "ESP_ERR_HTTP_INCOMPLETE_DATA";
  gh::getFailureText(f, H, 20, t, sizeof t);
  CHECK_STR(t, "the connection to raw.githubusercontent.com broke during the answer (ESP_ERR_HTTP_INCOMPLETE_DATA)");
  // bounded
  char small[24];
  gh::getFailureText(f, H, 20, small, sizeof small);
  CHECK(strlen(small) == sizeof small - 1);

  printf("  the retry rule\n");
  bool drop = true;
  gh::GetFailure h;
  h.stage = gh::GetStage::Headers;
  h.ret = -1;
  CHECK(gh::getRetryMs(h, 1, false, &drop) == gh::GET_RETRY_MS && !drop);   // the second GET that said -1: once more
  CHECK(gh::getRetryMs(h, 2, false, &drop) == 0);                            // not twice
  gh::GetFailure c;
  c.stage = gh::GetStage::Connect;
  CHECK(gh::getRetryMs(c, 1, false, &drop) == gh::GET_RETRY_MS);
  c.tlsFlags = 8;                                                            // a refused certificate: never
  CHECK(gh::getRetryMs(c, 1, false, &drop) == 0);
  gh::GetFailure o;
  o.oom = true;
  CHECK(gh::getRetryMs(o, 1, false, &drop) == gh::GET_OOM_RETRY_MS && drop);  // drop the web sessions, once
  CHECK(gh::getRetryMs(o, 2, true, &drop) == 0 && !drop);
  CHECK(gh::getRetryMs(h, 2, true, &drop) == gh::GET_RETRY_MS);              // then a broken one still gets its retry
  CHECK(gh::getRetryMs(h, 3, true, &drop) == 0);                             // at most three tries
  gh::GetFailure s;
  s.stage = gh::GetStage::Status;
  s.status = 404;
  CHECK(gh::getRetryMs(s, 1, false, &drop) == 0);
  s.status = 503;
  CHECK(gh::getRetryMs(s, 1, false, &drop) == gh::GET_RETRY_MS);
  gh::GetFailure b;
  b.stage = gh::GetStage::Body;
  CHECK(gh::getRetryMs(b, 1, false, &drop) == gh::GET_RETRY_MS);
}

int main() {
  testSha512();
  testEd25519();
  testUrl();
  testManifest();
  testVersions();
  testGetFailure();
  printf("\n%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
