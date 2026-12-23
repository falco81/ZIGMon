// Native tests of the EFR32's radio modes (PROTOCOL.md 14.8): the modes and their state machine, the detection of an
// EmberZNet NCP (ASH), an OpenThread RCP (Spinel/HDLC), a router's console and ZIGMon radio, the switch's checks and the
// verified install (a coordinator that does not answer gets the one before back), the third-party image pins of the
// signed firmware.json, and the TCP serial bridge: the ring, the allow-list, who is let in, no byte lost under load,
// backpressure both ways, XON/XOFF, a handover. Run by run.sh.
//
//   test_efr32modes --classify    reads hex lines (what an EFR32 answered) from stdin and prints what the detection makes
//                                 of each: test/mockefr32.py --selftest drives it with its NCP, RCP and router personalities.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/core_ghlogic.h"
#include "../ZigmonGateway/efr_boot.h"
#include "../ZigmonGateway/efr_bridge.h"
#include "../ZigmonGateway/efr_modes.h"
#include "../ZigmonGateway/efr_router.h"
#include "../ZigmonGateway/efr_update.h"
#include "vendor/mini_sha.h"

using namespace gw;

static int g_fail = 0, g_pass = 0;
#define CHECK(c)                                                         \
  do {                                                                   \
    if (c) g_pass++;                                                     \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } \
  } while (0)

// ---- helpers ------------------------------------------------------------------------------------------------------------------
static uint16_t ccitt(const std::vector<uint8_t>& d) {
  uint16_t c = 0xFFFF;
  for (uint8_t b : d) {
    c ^= (uint16_t)(b << 8);
    for (int i = 0; i < 8; i++) c = (uint16_t)((c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1);
  }
  return c;
}
static uint16_t x25(const std::vector<uint8_t>& d) {
  uint16_t c = 0xFFFF;
  for (uint8_t b : d) {
    c ^= b;
    for (int i = 0; i < 8; i++) c = (uint16_t)((c & 1) ? (c >> 1) ^ 0x8408 : c >> 1);
  }
  return (uint16_t)~c;
}
// an ASH frame as an NCP sends it: the body, its CRC, byte stuffing, the flag
static std::vector<uint8_t> ash(std::vector<uint8_t> body) {
  uint16_t c = ccitt(body);
  body.push_back((uint8_t)(c >> 8));
  body.push_back((uint8_t)c);
  std::vector<uint8_t> o;
  for (uint8_t b : body) {
    if (b == 0x7E || b == 0x7D || b == 0x11 || b == 0x13 || b == 0x18 || b == 0x1A) { o.push_back(0x7D); o.push_back(b ^ 0x20); }
    else o.push_back(b);
  }
  o.push_back(0x7E);
  return o;
}
// an HDLC-lite frame as an OpenThread RCP sends it
static std::vector<uint8_t> hdlc(std::vector<uint8_t> body) {
  uint16_t c = x25(body);
  body.push_back((uint8_t)c);
  body.push_back((uint8_t)(c >> 8));
  std::vector<uint8_t> o = {0x7E};
  for (uint8_t b : body) {
    if (b == 0x7E || b == 0x7D || b == 0x11 || b == 0x13 || b == 0xF8) { o.push_back(0x7D); o.push_back(b ^ 0x20); }
    else o.push_back(b);
  }
  o.push_back(0x7E);
  return o;
}
static std::vector<uint8_t> bytes(const char* s) { return std::vector<uint8_t>(s, s + strlen(s)); }

static std::vector<uint8_t> makeGbl(size_t imageLen, uint32_t appType, const char* product, uint32_t appVersion = 0x00010000) {
  std::vector<uint8_t> g;
  auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) g.push_back((uint8_t)(v >> (8 * i))); };
  u32(0x03A617EB); u32(8); u32(0x03000000); u32(0);
  u32(0xF40A0AF4); u32(28); u32(appType); u32(appVersion); u32(0);
  char pid[16] = {0};
  strncpy(pid, product, 16);
  g.insert(g.end(), pid, pid + 16);
  u32(0xFE0101FE); u32((uint32_t)(4 + imageLen)); u32(0x08006000);
  for (size_t i = 0; i < imageLen; i++) g.push_back((uint8_t)(i * 31 + 3));
  u32(0xFC0404FC); u32(4);
  u32(efr::crc32(g.data(), g.size()));
  return g;
}
static void sha(const std::vector<uint8_t>& d, uint8_t out[32]) {
  mini::Sha256 h;
  h.init();
  h.update(d.data(), d.size());
  h.final(out);
}
static std::string hex(const uint8_t* p, size_t n) {
  std::string s;
  char b[3];
  for (size_t i = 0; i < n; i++) { snprintf(b, sizeof b, "%02x", p[i]); s += b; }
  return s;
}

// ---- the modes ------------------------------------------------------------------------------------------------------------------
static void testModes() {
  printf("radio modes: ids, speeds, ports, what each must answer\n");
  CHECK(efr::modeFromId("zigmon") == efr::MODE_ZIGMON && efr::modeFromId("zigbee_ncp") == efr::MODE_ZIGBEE_NCP &&
        efr::modeFromId("zigbee_router") == efr::MODE_ZIGBEE_ROUTER && efr::modeFromId("thread_rcp") == efr::MODE_THREAD_RCP);
  CHECK(efr::modeFromId("matter") == -1 && efr::modeFromId("") == -1 && efr::modeFromId(nullptr) == -1);
  const efr::ModeInfo& ncp = efr::modeInfo(efr::MODE_ZIGBEE_NCP);
  CHECK(ncp.baud == 115200 && ncp.swFlow && ncp.bridge && ncp.defaultPort == 6638 && ncp.expect == efr::FW_EZSP && ncp.thirdParty);
  const efr::ModeInfo& rcp = efr::modeInfo(efr::MODE_THREAD_RCP);
  CHECK(rcp.baud == 460800 && !rcp.swFlow && rcp.bridge && rcp.defaultPort == 6639 && rcp.expect == efr::FW_SPINEL);
  const efr::ModeInfo& rt = efr::modeInfo(efr::MODE_ZIGBEE_ROUTER);
  CHECK(!rt.bridge && rt.defaultPort == 0 && rt.expect == efr::FW_UNKNOWN && rt.gblKind == efr::GBL_ZIGBEE);
  CHECK(!efr::modeInfo(efr::MODE_ZIGMON).thirdParty && efr::modeInfo(efr::MODE_ZIGMON).expect == efr::FW_ZIGMON);
  CHECK(&efr::modeInfo(99) == &efr::modeInfo(efr::MODE_ZIGMON));
}

// ---- detection ---------------------------------------------------------------------------------------------------------------------
static void testDetect() {
  printf("detection: an NCP's RSTACK, an RCP's Spinel, a router's console, the bootloader\n");
  // the NCP answers our ASH reset: CANCEL noise, then RSTACK (0xC1, ASH version 2, reset code 0x0B power-on)
  std::vector<uint8_t> rx = {0x1A, 0x11};
  auto rs = ash({0xC1, 0x02, 0x0B});
  rx.insert(rx.end(), rs.begin(), rs.end());
  uint8_t av = 0;
  CHECK(efr::classify115k(rx.data(), rx.size()) == efr::FW_EZSP);
  CHECK(efr::ashResetCode(rx.data(), rx.size(), &av) == 0x0B && av == 2);
  auto bad = rx;
  bad[bad.size() - 2] ^= 1;   // a wrong CRC: not an NCP
  CHECK(efr::ashResetCode(bad.data(), bad.size(), &av) == -1 && efr::classify115k(bad.data(), bad.size()) != efr::FW_EZSP);

  // the gateway's Spinel request: an HDLC frame with a good FCS, CMD_PROP_VALUE_GET(PROP_NCP_VERSION)
  uint8_t req[16], body[16];
  size_t m = efr::spinelVersionRequest(1, req, sizeof req);
  size_t at = 0;
  size_t k = efr::hdlcFrame(req, m, &at, body, sizeof body);
  CHECK(m >= 7 && req[0] == 0x7E && req[m - 1] == 0x7E && k == 3 && body[0] == 0x81 && body[1] == 2 && body[2] == 2);
  CHECK(efr::looksHdlc(req, m));
  // the RCP's boot notice (TID 0, VALUE_IS, LAST_STATUS, RESET_POWER_ON 0x70), then its answer with the version
  std::vector<uint8_t> r2 = hdlc({0x80, 0x06, 0x00, 0x70});
  std::vector<uint8_t> ver = {0x81, 0x06, 0x02};
  const char* vs = "SL-OPENTHREAD/2.4.4.0_GitHub-7074a43e4; EFR32; Jan  1 2025";
  ver.insert(ver.end(), vs, vs + strlen(vs));
  ver.push_back(0);
  auto vf = hdlc(ver);
  r2.insert(r2.end(), vf.begin(), vf.end());
  char v[64];
  bool reset = false;
  CHECK(efr::spinelVersion(r2.data(), r2.size(), v, sizeof v, &reset) && std::string(v) == vs);
  CHECK(efr::looksHdlc(r2.data(), r2.size()) && efr::classify115k(r2.data(), r2.size()) == efr::FW_SPINEL);
  auto boot = hdlc({0x80, 0x06, 0x00, 0x72});
  CHECK(efr::spinelVersion(boot.data(), boot.size(), v, sizeof v, &reset) && reset && !v[0]);
  auto escaped = hdlc({0x81, 0x06, 0x02, 'a', 0x7E, 0x11, 'b', 0});   // escapes inside: still read
  CHECK(efr::spinelVersion(escaped.data(), escaped.size(), v, sizeof v, &reset) && std::string(v) == "a~?b");   // 0x7E is a tilde
  auto broken = vf;
  broken[5] ^= 0x40;
  CHECK(!efr::spinelVersion(broken.data(), broken.size(), v, sizeof v, &reset));
  // an ASH frame is no Spinel answer, a Spinel frame no RSTACK
  CHECK(!efr::spinelVersion(rx.data(), rx.size(), v, sizeof v, &reset) && efr::ashResetCode(r2.data(), r2.size(), &av) == -1);

  // a router's console (text and a prompt), not the bootloader's menu, not binary
  auto cli = bytes("\r\nzigbee_router> ");
  CHECK(efr::looksCli(cli.data(), cli.size()));
  auto menu = bytes("\r\nGecko Bootloader v2.05.03\r\n1. upload gbl\r\n2. run\r\n3. ebl info\r\nBL > ");
  CHECK(!efr::looksCli(menu.data(), menu.size()) && efr::classify115k(menu.data(), menu.size()) == efr::FW_BOOTLOADER);
  CHECK(!efr::looksCli(rx.data(), rx.size()) && !efr::looksCli(r2.data(), r2.size()));
  auto noeol = bytes("abcdef");
  CHECK(!efr::looksCli(noeol.data(), noeol.size()));
}

// ---- the state machine ----------------------------------------------------------------------------------------------------------------
static void testDecide() {
  printf("the mode against what runs: running, needs its image, the router assumed\n");
  using namespace efr;
  Decision d = decide(MODE_ZIGBEE_NCP, FW_EZSP, false);
  CHECK(d.state == MS_RUNNING && d.run && d.bridge && d.uart);
  d = decide(MODE_ZIGBEE_NCP, FW_ZIGMON, false);
  CHECK(d.state == MS_NEEDS_IMAGE && !d.run && !d.bridge);   // ours in the coordinator mode: held in reset
  d = decide(MODE_ZIGBEE_NCP, FW_SPINEL, false);
  CHECK(d.state == MS_NEEDS_IMAGE && !d.run);
  d = decide(MODE_ZIGBEE_NCP, FW_NONE, false);
  CHECK(d.state == MS_NO_ANSWER && !d.run);
  d = decide(MODE_THREAD_RCP, FW_SPINEL, false);
  CHECK(d.state == MS_RUNNING && d.bridge && d.run);
  d = decide(MODE_THREAD_RCP, FW_EZSP, false);
  CHECK(d.state == MS_NEEDS_IMAGE && !d.bridge);
  d = decide(MODE_ZIGMON, FW_ZIGMON, false);
  CHECK(d.state == MS_RUNNING && d.run && !d.bridge && d.uart);
  d = decide(MODE_ZIGMON, FW_EZSP, false);
  CHECK(d.state == MS_NEEDS_IMAGE && !d.run);   // as before: another firmware held in reset
  for (int m = 0; m < MODE_COUNT; m++) {
    d = decide(m, FW_BOOTLOADER, false);
    CHECK(d.state == MS_BOOTLOADER && !d.bridge);
  }
  // the router: its console seen = running; silence = assumed (it must run: a router of a network)
  d = decide(MODE_ZIGBEE_ROUTER, FW_OTHER, true);
  CHECK(d.state == MS_RUNNING && d.run && !d.bridge && !d.uart);
  d = decide(MODE_ZIGBEE_ROUTER, FW_NONE, false);
  CHECK(d.state == MS_ASSUMED && d.run);
  d = decide(MODE_ZIGBEE_ROUTER, FW_EZSP, false);
  CHECK(d.state == MS_NEEDS_IMAGE && !d.run);   // an NCP answered: not the router
  d = decide(MODE_ZIGBEE_ROUTER, FW_ZIGMON, false);
  CHECK(d.state == MS_NEEDS_IMAGE);
  CHECK(std::string(modeStateName(MS_ASSUMED)) == "assumed" && std::string(modeStateName(MS_NEEDS_IMAGE)) == "needs_image");
}

// ---- switching ---------------------------------------------------------------------------------------------------------------------------
static void testSwitch() {
  printf("switching: the image's kind against the mode, the warning when the coordinator stops\n");
  using namespace efr;
  CHECK(imageForMode(MODE_ZIGMON, GBL_ZIGMON, false) == nullptr);
  CHECK(imageForMode(MODE_ZIGMON, GBL_ZIGBEE, true) != nullptr);
  CHECK(imageForMode(MODE_ZIGBEE_NCP, GBL_ZIGBEE, false) == nullptr && imageForMode(MODE_ZIGBEE_ROUTER, GBL_ZIGBEE, false) == nullptr);
  CHECK(imageForMode(MODE_ZIGBEE_NCP, GBL_ZIGMON, true) != nullptr);
  CHECK(imageForMode(MODE_ZIGBEE_NCP, GBL_THREAD, true) != nullptr && imageForMode(MODE_THREAD_RCP, GBL_ZIGBEE, true) != nullptr);
  CHECK(imageForMode(MODE_THREAD_RCP, GBL_THREAD, false) == nullptr);
  CHECK(imageForMode(MODE_ZIGBEE_NCP, GBL_OTHER, false) != nullptr && imageForMode(MODE_ZIGBEE_NCP, GBL_OTHER, true) == nullptr);
  CHECK(imageForMode(MODE_ZIGMON, GBL_OTHER, true) != nullptr && imageForMode(7, GBL_ZIGBEE, true) != nullptr);
  CHECK(imageForMode(MODE_THREAD_RCP, GBL_BLUETOOTH, true) != nullptr);
  CHECK(strstr(leaveWarning(MODE_ZIGBEE_NCP, MODE_ZIGMON), "stops the Zigbee network") != nullptr);
  CHECK(strstr(leaveWarning(MODE_ZIGBEE_NCP, MODE_THREAD_RCP), "back it up") != nullptr);
  CHECK(!*leaveWarning(MODE_ZIGBEE_NCP, MODE_ZIGBEE_NCP) && !*leaveWarning(MODE_ZIGMON, MODE_ZIGBEE_NCP));
  CHECK(*leaveWarning(MODE_THREAD_RCP, MODE_ZIGMON) && *leaveWarning(MODE_ZIGBEE_ROUTER, MODE_ZIGMON));
}

// ---- the install, verified by detection ---------------------------------------------------------------------------------------------------
struct ModeFlasher : efr::Flasher {
  std::vector<uint8_t> app;
  bool coordinatorWorks = true;   // the NCP / RCP image starts and answers
  int foreignBoots = 0, flashes = 0;
  std::vector<std::string> phases;
  Tx flash(const uint8_t* d, size_t n, char* msg, size_t cap) override {
    flashes++;
    app.assign(d, d + n);
    snprintf(msg, cap, "%u KB written", (unsigned)(n / 1024));
    return TX_DONE;
  }
  bool bootOurs(uint32_t, uint8_t ver[3]) override {
    efr::GblInfo gi;
    if (efr::gblCheck(app.data(), app.size(), &gi) || gi.kind != efr::GBL_ZIGMON) return false;
    ver[0] = (uint8_t)(gi.appVersion >> 16);
    ver[1] = (uint8_t)(gi.appVersion >> 8);
    ver[2] = (uint8_t)gi.appVersion;
    return true;
  }
  bool bootForeign(uint8_t expect, uint32_t) override {
    foreignBoots++;
    efr::GblInfo gi;
    if (efr::gblCheck(app.data(), app.size(), &gi)) return false;
    if (expect == efr::FW_EZSP) return coordinatorWorks && gi.kind == efr::GBL_ZIGBEE;
    if (expect == efr::FW_SPINEL) return coordinatorWorks && gi.kind == efr::GBL_THREAD;
    return false;
  }
  void phase(const char* w) override { phases.push_back(w); }
};

static void testVerifiedInstall() {
  printf("a switch's install: the coordinator / RCP must answer, else ZIGMon radio goes back\n");
  auto ours = makeGbl(3000, 4, "ZIGMon radio", 0x00010001);
  auto ncp = makeGbl(9000, 1, "");
  auto rcp = makeGbl(7000, 2, "");
  efr::Image b, in, ir;
  CHECK(efr::describe(ours.data(), ours.size(), "builtin", &b) == nullptr && b.expect == efr::FW_UNKNOWN);
  CHECK(efr::describe(ncp.data(), ncp.size(), "github", &in) == nullptr && in.kind == efr::GBL_ZIGBEE);
  CHECK(efr::describe(rcp.data(), rcp.size(), "upload", &ir) == nullptr && ir.kind == efr::GBL_THREAD);
  in.expect = efr::modeInfo(efr::MODE_ZIGBEE_NCP).expect;
  ir.expect = efr::modeInfo(efr::MODE_THREAD_RCP).expect;
  {  // the coordinator comes up: done, it answers
    ModeFlasher f;
    f.app = ours;
    efr::Outcome o = efr::installSafe(f, in, &b, 6000);
    CHECK(o.ok && !o.restored && o.wrote && f.foreignBoots == 1 && f.flashes == 1 && strstr(o.msg, "EZSP/ASH) answers"));
    CHECK(f.phases.size() == 2 && f.phases[1] == "checking");
  }
  {  // it does not answer as an NCP: ZIGMon radio (the one before) is written back and answers
    ModeFlasher f;
    f.app = ours;
    f.coordinatorWorks = false;
    efr::Outcome o = efr::installSafe(f, in, &b, 6000);
    CHECK(!o.ok && o.restored && f.flashes == 2 && std::string(o.running) == "1.0.1");
    CHECK(strstr(o.msg, "did not answer within 6 s") && strstr(o.msg, "installed again"));
  }
  {  // the RCP likewise
    ModeFlasher f;
    f.app = ours;
    efr::Outcome o = efr::installSafe(f, ir, &b, 6000);
    CHECK(o.ok && f.foreignBoots == 1 && strstr(o.msg, "Spinel"));
  }
  {  // an image of before (no expect: "Restore Zigbee"): taken on trust as before, no detection
    ModeFlasher f;
    f.app = ours;
    efr::Image plain;
    efr::describe(ncp.data(), ncp.size(), "upload", &plain);
    efr::Outcome o = efr::installSafe(f, plain, &b, 6000);
    CHECK(o.ok && f.foreignBoots == 0 && f.flashes == 1);
  }
}

// ---- the third-party pins -------------------------------------------------------------------------------------------------------------------
static std::string manifest(const std::string& tp) {
  return std::string("{\"product\":\"ZIGMon Gateway\",\"name\":\"ZigmonGateway\",\"version\":\"1.3.0\",\"proto\":1,\"builds\":[],"
                     "\"radio_builds\":[{\"target\":\"efr32mg26\",\"board\":\"slzb-06mg26u\",\"product\":\"ZIGMon radio\","
                     "\"file\":\"zigmon-radio-1.0.1.gbl\",\"version\":\"1.0.1\",\"size\":84368,\"sha256\":\"") +
         std::string(64, 'a') + "\"}],\"radio_third_party\":" + tp + "}";
}
// url "": none (the shipped images: fetched beside firmware.json); kind nullptr: none named
static std::string entry(const char* mode, const char* board, const std::string& sha, uint32_t size, const char* url = nullptr,
                         const char* kind = nullptr) {
  char b[900], u[260] = {0}, k[40] = {0};
  if (!url) url = "https://github.com/darkxst/silabs-firmware-builder/releases/download/x/a.gbl";
  if (*url) snprintf(u, sizeof u, "\"url\":\"%s\",", url);
  if (kind) snprintf(k, sizeof k, "\"kind\":\"%s\",", kind);
  snprintf(b, sizeof b,
           "{\"mode\":\"%s\",%s\"target\":\"efr32mg26\",\"board\":\"%s\",\"product\":\"EmberZNet NCP\",\"version\":\"8.0.2.0\","
           "\"file\":\"slzb06Mg26_zigbee_ncp_8.0.2.0_sw_flow_115200.gbl\",%s\"size\":%u,\"sha256\":\"%s\","
           "\"source\":\"darkxst/silabs-firmware-builder\",\"license\":\"Silicon Labs MSLA\",\"third_party\":true,\"notes\":\"x\"}",
           mode, k, board, u, (unsigned)size, sha.c_str());
  return b;
}
static std::vector<uint8_t> readFile(const std::string& path) {
  std::vector<uint8_t> d;
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return d;
  uint8_t b[65536];
  size_t k;
  while ((k = fread(b, 1, sizeof b, f)) > 0) d.insert(d.end(), b, b + k);
  fclose(f);
  return d;
}

static void testThirdParty() {
  printf("third-party images: pinned in the signed firmware.json, checked by size, SHA-256, target and kind\n");
  auto ncp = makeGbl(12000, 1, "");
  uint8_t dig[32];
  sha(ncp, dig);
  std::string h = hex(dig, 32);
  std::string m = manifest("[" + entry("zigbee_ncp", "slzb-06mg26u", h, (uint32_t)ncp.size()) + "," +
                           entry("zigbee_ncp", "slzb-07", h, 5000) + "," + entry("thread_rcp", "slzb-06mg26u", h, 70000) + "]");
  efr::ThirdParty t[4];
  char why[160] = {0};
  int n = gh::parseRadioThirdParty(m.c_str(), m.size(), "efr32mg26", "slzb-06mg26u", t, 4, why, sizeof why);
  CHECK(n == 2 && std::string(t[0].mode) == "zigbee_ncp" && std::string(t[1].mode) == "thread_rcp" && t[0].size == ncp.size());
  CHECK(std::string(t[0].source) == "darkxst/silabs-firmware-builder" && std::string(t[0].license) == "Silicon Labs MSLA");
  // the parser of 1.3.0 reads the same manifest, its radio build untouched (the third-party list is a key of its own)
  gh::RadioManifest rm;
  CHECK(gh::parseRadioManifest(m.c_str(), m.size(), "efr32mg26", "slzb-06mg26u", &rm, why, sizeof why) && rm.hasBuild &&
        std::string(rm.build.version) == "1.0.1" && rm.builds == 1);
  // the checks of the image against its pin
  CHECK(efr::checkThirdParty(t[0], "efr32mg26", "slzb-06mg26u", ncp.data(), ncp.size(), dig) == nullptr);
  auto other = ncp;
  other[100] ^= 1;
  uint8_t d2[32];
  sha(other, d2);
  CHECK(strstr(efr::checkThirdParty(t[0], "efr32mg26", "slzb-06mg26u", other.data(), other.size(), d2), "SHA-256"));
  CHECK(strstr(efr::checkThirdParty(t[0], "efr32mg26", "slzb-06mg26u", ncp.data(), ncp.size() - 1, dig), "size"));
  CHECK(strstr(efr::checkThirdParty(t[0], "efr32mg21", "slzb-06mg26u", ncp.data(), ncp.size(), dig), "radio chip"));
  CHECK(strstr(efr::checkThirdParty(t[0], "efr32mg26", "slzb-07", ncp.data(), ncp.size(), dig), "board"));
  // a pinned Thread image that carries a Zigbee application: refused, whatever its SHA-256
  efr::ThirdParty wrong = t[0];
  snprintf(wrong.mode, sizeof wrong.mode, "thread_rcp");
  CHECK(efr::checkThirdParty(wrong, "efr32mg26", "slzb-06mg26u", ncp.data(), ncp.size(), dig) != nullptr);
  // a ZIGMon radio image is never a third-party mode's
  auto ours = makeGbl(3000, 4, "ZIGMon radio");
  uint8_t d3[32];
  sha(ours, d3);
  efr::ThirdParty po = t[0];
  po.size = (uint32_t)ours.size();
  snprintf(po.sha256, sizeof po.sha256, "%s", hex(d3, 32).c_str());
  CHECK(efr::checkThirdParty(po, "efr32mg26", "slzb-06mg26u", ours.data(), ours.size(), d3) != nullptr);
  // refusals of the manifest
  std::string dup = manifest("[" + entry("zigbee_ncp", "slzb-06mg26u", h, 9000) + "," + entry("zigbee_ncp", "slzb-06mg26u", h, 9000) + "]");
  CHECK(gh::parseRadioThirdParty(dup.c_str(), dup.size(), "efr32mg26", "slzb-06mg26u", t, 4, why, sizeof why) == -1 && strstr(why, "two"));
  std::string zm = manifest("[" + entry("zigmon", "slzb-06mg26u", h, 9000) + "]");
  CHECK(gh::parseRadioThirdParty(zm.c_str(), zm.size(), "efr32mg26", "slzb-06mg26u", t, 4, why, sizeof why) == -1);
  std::string http = manifest("[" + entry("zigbee_ncp", "slzb-06mg26u", h, 9000, "http://example.org/a.gbl") + "]");
  CHECK(gh::parseRadioThirdParty(http.c_str(), http.size(), "efr32mg26", "slzb-06mg26u", t, 4, why, sizeof why) == -1);
  std::string shortsha = manifest("[" + entry("zigbee_ncp", "slzb-06mg26u", "abc", 9000) + "]");
  CHECK(gh::parseRadioThirdParty(shortsha.c_str(), shortsha.size(), "efr32mg26", "slzb-06mg26u", t, 4, why, sizeof why) == -1);
  // (shipped) no url: fetched beside firmware.json; a named kind must be the mode's
  std::string shipped = manifest("[" + entry("zigbee_ncp", "slzb-06mg26u", h, 9000, "", "zigbee_ncp") + "," +
                                 entry("thread_rcp", "slzb-06mg26u", h, 9000, "", "openthread_rcp") + "]");
  CHECK(gh::parseRadioThirdParty(shipped.c_str(), shipped.size(), "efr32mg26", "slzb-06mg26u", t, 4, why, sizeof why) == 2 &&
        !t[0].url[0] && std::string(t[0].kind) == "zigbee_ncp" && std::string(t[1].kind) == "openthread_rcp");
  std::string wk = manifest("[" + entry("zigbee_ncp", "slzb-06mg26u", h, 9000, "", "openthread_rcp") + "]");
  CHECK(gh::parseRadioThirdParty(wk.c_str(), wk.size(), "efr32mg26", "slzb-06mg26u", t, 4, why, sizeof why) == -1 && strstr(why, "kind"));
  efr::ThirdParty kk = t[0];
  snprintf(kk.mode, sizeof kk.mode, "zigbee_ncp");
  snprintf(kk.kind, sizeof kk.kind, "zigbee_router");
  kk.size = (uint32_t)ncp.size();
  snprintf(kk.sha256, sizeof kk.sha256, "%s", h.c_str());
  CHECK(efr::checkThirdParty(kk, "efr32mg26", "slzb-06mg26u", ncp.data(), ncp.size(), dig) != nullptr);
  snprintf(kk.kind, sizeof kk.kind, "zigbee_ncp");
  CHECK(efr::checkThirdParty(kk, "efr32mg26", "slzb-06mg26u", ncp.data(), ncp.size(), dig) == nullptr);
  CHECK(std::string(efr::thirdPartyKind(efr::MODE_THREAD_RCP)) == "openthread_rcp" && !*efr::thirdPartyKind(efr::MODE_ZIGMON));
  std::string none = manifest("[]");
  CHECK(gh::parseRadioThirdParty(none.c_str(), none.size(), "efr32mg26", "slzb-06mg26u", t, 4, why, sizeof why) == 0);
  // the repository's own pins (efr32/third_party_images.json, merged into firmware.json): what parses, parses
  FILE* f = fopen(ESP_TESTS_DIR "/../../efr32/third_party_images.json", "rb");
  CHECK(f != nullptr);
  if (f) {
    std::string s(65536, 0);
    s.resize(fread(&s[0], 1, s.size(), f));
    fclose(f);
    // as firmware.json carries it: {"product":"ZIGMon Gateway", "radio_third_party": <its images>}
    size_t a = s.find("\"images\"");
    CHECK(a != std::string::npos);
    if (a != std::string::npos) {
      size_t lb = s.find('[', a);
      int depth = 0;
      size_t e = lb;
      for (; e < s.size(); e++) {
        if (s[e] == '[') depth++;
        if (s[e] == ']' && --depth == 0) break;
      }
      std::string wrapped = "{\"product\":\"ZIGMon Gateway\",\"radio_third_party\":" + s.substr(lb, e - lb + 1) + "}";
      int k = gh::parseRadioThirdParty(wrapped.c_str(), wrapped.size(), "efr32mg26", "slzb-06mg26u", t, 4, why, sizeof why);
      CHECK(k == 3);
      printf("  efr32/third_party_images.json: %d pinned image(s) for the SLZB-06Mg26U%s%s\n", k, k < 0 ? ": " : "", k < 0 ? why : "");
      // (shipped) each one in esp32/dist is exactly its pin and passes the gateway's own checks for its mode
      for (int i = 0; i < k; i++) {
        auto img = readFile(std::string(ESP_TESTS_DIR "/../dist/") + t[i].file);
        uint8_t dg[32];
        sha(img, dg);
        const char* bad = img.empty() ? "missing" : efr::checkThirdParty(t[i], "efr32mg26", "slzb-06mg26u", img.data(), img.size(), dg);
        CHECK(bad == nullptr && !t[i].url[0]);
        efr::GblInfo gi;
        CHECK(!img.empty() && efr::gblCheck(img.data(), img.size(), &gi) == nullptr &&
              efr::imageForMode(efr::modeFromId(t[i].mode), gi.kind, false) == nullptr);
        printf("  esp32/dist/%s: %s %s, %s%s\n", t[i].file, t[i].product, t[i].version, bad ? "REFUSED: " : "taken for ", bad ? bad : t[i].mode);
        if (!img.empty()) {   // a changed byte, a cut file: refused
          img[img.size() / 2] ^= 0x40;
          sha(img, dg);
          CHECK(efr::checkThirdParty(t[i], "efr32mg26", "slzb-06mg26u", img.data(), img.size(), dg) != nullptr);
          img.pop_back();
          sha(img, dg);
          CHECK(efr::checkThirdParty(t[i], "efr32mg26", "slzb-06mg26u", img.data(), img.size(), dg) != nullptr);
        }
      }
    }
  }
}

// (variants) an entry of a variant: entry() with "variant" (and "variant_label") put in after its mode
static std::string variantEntry(const char* mode, const char* variant, const char* label, const std::string& sha, uint32_t size) {
  std::string e = entry(mode, "slzb-06mg26u", sha, size, "");
  std::string at = std::string("{\"mode\":\"") + mode + "\",";
  std::string add = at + "\"variant\":\"" + variant + "\"," + (label ? std::string("\"variant_label\":\"") + label + "\"," : std::string(""));
  return add + e.substr(at.size());
}

static void testThirdPartyVariants() {
  printf("third-party images: several pins per mode, one per variant\n");
  std::string h(64, 'b');
  efr::ThirdParty t[efr::MAX_THIRD_PARTY];
  char why[160] = {0};
  // the standard router and ZIGMon's 64-children build of it: both kept, each with its variant
  std::string two = manifest("[" + entry("zigbee_router", "slzb-06mg26u", h, 9000, "") + "," +
                             variantEntry("zigbee_router", "64children", "64 children", h, 9100) + "]");
  int n = gh::parseRadioThirdParty(two.c_str(), two.size(), "efr32mg26", "slzb-06mg26u", t, efr::MAX_THIRD_PARTY, why, sizeof why);
  CHECK(n == 2);
  if (n == 2) {
    CHECK(!t[0].variant[0] && !t[0].label[0] && std::string(t[1].variant) == "64children" && std::string(t[1].label) == "64 children");
    CHECK(t[1].size == 9100 && std::string(t[1].mode) == "zigbee_router");
  }
  // a variant without a label: named by itself
  std::string nolabel = manifest("[" + variantEntry("zigbee_router", "64children", nullptr, h, 9100) + "]");
  CHECK(gh::parseRadioThirdParty(nolabel.c_str(), nolabel.size(), "efr32mg26", "slzb-06mg26u", t, efr::MAX_THIRD_PARTY, why, sizeof why) == 1 &&
        std::string(t[0].label) == "64children");
  // the same mode and variant twice: refused (the standard build twice too)
  std::string dupv = manifest("[" + variantEntry("zigbee_router", "64children", "64 children", h, 9100) + "," +
                              variantEntry("zigbee_router", "64children", "64 children", h, 9200) + "]");
  CHECK(gh::parseRadioThirdParty(dupv.c_str(), dupv.size(), "efr32mg26", "slzb-06mg26u", t, efr::MAX_THIRD_PARTY, why, sizeof why) == -1 &&
        strstr(why, "two") && strstr(why, "64children"));
  std::string dups = manifest("[" + variantEntry("zigbee_router", "", nullptr, h, 9100) + "," + entry("zigbee_router", "slzb-06mg26u", h, 9000, "") + "]");
  CHECK(gh::parseRadioThirdParty(dups.c_str(), dups.size(), "efr32mg26", "slzb-06mg26u", t, efr::MAX_THIRD_PARTY, why, sizeof why) == -1 &&
        strstr(why, "two"));
  // a variant of another mode is a pin of its own
  std::string other = manifest("[" + variantEntry("zigbee_router", "64children", nullptr, h, 9100) + "," +
                               variantEntry("zigbee_ncp", "64children", nullptr, h, 9100) + "]");
  CHECK(gh::parseRadioThirdParty(other.c_str(), other.size(), "efr32mg26", "slzb-06mg26u", t, efr::MAX_THIRD_PARTY, why, sizeof why) == 2);
  // names a variant may not have: refused, the whole list
  for (const char* bad : {"64Children", "64 children", "-x", "_x", "a/b", "x\\u0041", "abcdefghijklmnopqrstuvwx"}) {
    std::string m = manifest("[" + entry("zigbee_ncp", "slzb-06mg26u", h, 9000, "") + "," + variantEntry("zigbee_router", bad, nullptr, h, 9100) + "]");
    CHECK(gh::parseRadioThirdParty(m.c_str(), m.size(), "efr32mg26", "slzb-06mg26u", t, efr::MAX_THIRD_PARTY, why, sizeof why) == -1);
  }
  std::string badlabel = manifest("[" + variantEntry("zigbee_router", "64children", "<b>", h, 9100) + "]");
  CHECK(gh::parseRadioThirdParty(badlabel.c_str(), badlabel.size(), "efr32mg26", "slzb-06mg26u", t, efr::MAX_THIRD_PARTY, why, sizeof why) == -1);
  std::string longlabel = manifest("[" + variantEntry("zigbee_router", "64children", "a label far longer than thirty-one", h, 9100) + "]");
  CHECK(gh::parseRadioThirdParty(longlabel.c_str(), longlabel.size(), "efr32mg26", "slzb-06mg26u", t, efr::MAX_THIRD_PARTY, why, sizeof why) == -1);
  CHECK(gh::variantOk("") && gh::variantOk("64children") && gh::variantOk("a-b_2") && !gh::variantOk(nullptr) && !gh::variantOk("A"));
  // caps: at most max kept per board (out never overrun), more than 32 entries in all refused
  std::string many = "[";
  char v[16];
  for (int i = 0; i < 12; i++) {
    snprintf(v, sizeof v, "v%d", i);
    many += (i ? "," : "") + variantEntry("zigbee_router", v, nullptr, h, 9000);
  }
  many += "]";
  std::string mm = manifest(many);
  efr::ThirdParty small[3];
  CHECK(gh::parseRadioThirdParty(mm.c_str(), mm.size(), "efr32mg26", "slzb-06mg26u", small, 3, why, sizeof why) == 3 &&
        std::string(small[2].variant) == "v2");
  std::string lots = "[";
  for (int i = 0; i < 33; i++) {
    snprintf(v, sizeof v, "v%d", i);
    lots += (i ? "," : "") + variantEntry("zigbee_router", v, nullptr, h, 9000);
  }
  lots += "]";
  std::string ml = manifest(lots);
  CHECK(gh::parseRadioThirdParty(ml.c_str(), ml.size(), "efr32mg26", "slzb-06mg26u", t, efr::MAX_THIRD_PARTY, why, sizeof why) == -1 &&
        strstr(why, "too many"));
  // the release's own firmware.json (esp32/dist): its pins parse, the 64-children router among them, each one shipped as pinned
  auto fj = readFile(ESP_TESTS_DIR "/../dist/firmware.json");
  CHECK(!fj.empty());
  if (!fj.empty()) {
    int k = gh::parseRadioThirdParty((const char*)fj.data(), fj.size(), "efr32mg26", "slzb-06mg26u", t, efr::MAX_THIRD_PARTY, why, sizeof why);
    printf("  esp32/dist/firmware.json: %d pinned image(s) for the SLZB-06Mg26U%s%s\n", k, k < 0 ? ": " : "", k < 0 ? why : "");
    bool router = false, router64 = false;
    for (int i = 0; i < k; i++) {
      if (!strcmp(t[i].mode, "zigbee_router") && !t[i].variant[0]) router = true;
      if (!strcmp(t[i].mode, "zigbee_router") && !strcmp(t[i].variant, "64children")) {
        router64 = true;
        CHECK(std::string(t[i].label) == "64 children" && std::string(t[i].product) == "EmberZNet router");
      }
      auto img = readFile(std::string(ESP_TESTS_DIR "/../dist/") + t[i].file);
      uint8_t dg[32];
      sha(img, dg);
      CHECK(!img.empty() && efr::checkThirdParty(t[i], "efr32mg26", "slzb-06mg26u", img.data(), img.size(), dg) == nullptr);
    }
    CHECK(k == 4 && router && router64);
  }
}

// ---- the bridge ---------------------------------------------------------------------------------------------------------------------------
static void testRingAllow() {
  printf("the bridge: the ring, the allow-list, who is let in\n");
  uint8_t buf[10];
  efr::ByteRing r;
  r.init(buf, sizeof buf);
  const uint8_t a[] = {1, 2, 3, 4, 5, 6, 7};
  CHECK(r.push(a, 7) == 7 && r.size() == 7 && r.space() == 3);
  const uint8_t* p;
  CHECK(r.peek(&p) == 7 && p[0] == 1);
  r.drop(5);
  CHECK(r.push(a, 7) == 7 && r.size() == 9);   // wraps
  size_t k = r.peek(&p);
  CHECK(k == 5 && p[0] == 6 && p[1] == 7 && p[2] == 1);
  r.drop(k);
  k = r.peek(&p);
  CHECK(k == 4 && p[0] == 4 && p[3] == 7);
  CHECK(r.push(a, 7) == 6 && r.size() == 10 && r.space() == 0);   // full: what does not fit is not taken
  r.clear();
  CHECK(r.size() == 0 && r.peek(&p) == 0);

  efr::AllowList al;
  CHECK(efr::parseAllow("", &al) == nullptr && al.n == 0);
  CHECK(efr::parseAllow(nullptr, &al) == nullptr && al.n == 0);
  CHECK(efr::parseAllow("192.168.1.20, 10.0.0.0/24 172.16.5.9/32;", &al) == nullptr && al.n == 3);
  uint32_t ip;
  CHECK(efr::parseIp4("192.168.1.20", 12, &ip) && ip == 0xC0A80114u);
  CHECK(efr::allowed(al, 0xC0A80114u) && !efr::allowed(al, 0xC0A80115u));
  CHECK(efr::parseIp4("10.0.0.77", 9, &ip) && efr::allowed(al, ip) && efr::parseIp4("10.0.1.1", 8, &ip) && !efr::allowed(al, ip));
  char t[128];
  efr::allowText(al, t, sizeof t);
  CHECK(std::string(t) == "192.168.1.20, 10.0.0.0/24, 172.16.5.9");
  CHECK(efr::parseAllow("10.0.0.5/24", &al) == nullptr && al.net[0] == 0x0A000000u);   // the network, not the host
  CHECK(efr::parseAllow("0.0.0.0/0", &al) != nullptr);          // everybody: refused
  CHECK(efr::parseAllow("10.0.0.0/4", &al) != nullptr);
  CHECK(efr::parseAllow("192.168.1", &al) != nullptr && efr::parseAllow("192.168.1.256", &al) != nullptr);
  CHECK(efr::parseAllow("192.168.01.2", &al) != nullptr && efr::parseAllow("zigbee2mqtt.local", &al) != nullptr);
  CHECK(efr::parseAllow("fe80::1", &al) != nullptr && efr::parseAllow("255.255.255.255", &al) != nullptr);
  CHECK(efr::parseAllow("1.1.1.1 1.1.1.2 1.1.1.3 1.1.1.4 1.1.1.5 1.1.1.6 1.1.1.7 1.1.1.8", &al) == nullptr && al.n == 8);
  CHECK(efr::parseAllow("1.1.1.1 1.1.1.2 1.1.1.3 1.1.1.4 1.1.1.5 1.1.1.6 1.1.1.7 1.1.1.8 1.1.1.9", &al) != nullptr);

  efr::AllowList none = {}, one;
  efr::parseAllow("192.168.1.20", &one);
  using namespace efr;
  CHECK(admit(none, false, true, true, false, 0xC0A80114u) == ADMIT_REFUSE_EMPTY);   // secure by default: nobody
  CHECK(admit(one, false, true, true, false, 0xC0A80114u) == ADMIT_NEW);
  CHECK(admit(one, false, true, true, true, 0xC0A80114u) == ADMIT_HANDOVER);
  CHECK(admit(one, false, true, true, false, 0xC0A80115u) == ADMIT_REFUSE_LIST);
  CHECK(admit(one, true, false, true, false, 0xC0A80114u) == ADMIT_REFUSE_IFACE);    // over Wi-Fi, Ethernet only
  CHECK(admit(one, true, true, true, false, 0xC0A80114u) == ADMIT_NEW);
  CHECK(admit(one, false, true, false, false, 0xC0A80114u) == ADMIT_REFUSE_OFF);
  CHECK(strstr(admitName(ADMIT_REFUSE_EMPTY), "empty") != nullptr);
}

// The EFR32 and the client, simulated: the UART at its speed (bytes per pass), the client reading and sending at random.
struct FakeIo : efr::BridgeIo {
  std::vector<uint8_t> fromRadio;      // what the EFR32 will send
  size_t radioAt = 0, perPass = 64;
  std::vector<uint8_t> atClient;       // what the client received
  std::vector<uint8_t> fromClient;     // what the client will send
  size_t clientAt = 0;
  std::vector<uint8_t> atRadio;        // what the EFR32 received
  size_t txRoom = 256;                 // the UART's free transmit buffer
  int clientTakes = 1 << 20;           // the client's TCP buffer this pass (0: full)
  bool gone = false;
  int tcpReads = 0;
  size_t uartRead(uint8_t* p, size_t cap) override {
    size_t k = fromRadio.size() - radioAt;
    if (k > perPass) k = perPass;
    if (k > cap) k = cap;
    if (k) memcpy(p, fromRadio.data() + radioAt, k);
    radioAt += k;
    return k;
  }
  size_t uartTxFree() override { return txRoom; }
  size_t uartWrite(const uint8_t* p, size_t n) override {
    if (n > txRoom) n = txRoom;
    atRadio.insert(atRadio.end(), p, p + n);
    return n;
  }
  int tcpRead(uint8_t* p, size_t cap) override {
    tcpReads++;
    if (gone) return -1;
    size_t k = fromClient.size() - clientAt;
    if (k > cap) k = cap;
    if (k) memcpy(p, fromClient.data() + clientAt, k);
    clientAt += k;
    return (int)k;
  }
  int tcpWrite(const uint8_t* p, size_t n) override {
    if (gone) return -1;
    size_t k = n < (size_t)clientTakes ? n : (size_t)clientTakes;
    atClient.insert(atClient.end(), p, p + k);
    return (int)k;
  }
};

static void testPump() {
  printf("the bridge's pump: no byte lost under load, backpressure both ways, XON/XOFF, a handover\n");
  std::vector<uint8_t> ring(64 * 1024);
  {  // 300 KB from the EFR32 to a client that stalls at random (up to 40 passes), 100 KB the other way into a slow UART
    efr::Bridge br;
    br.begin(ring.data(), ring.size(), false);
    FakeIo io;
    srand(7);
    for (int i = 0; i < 300000; i++) io.fromRadio.push_back((uint8_t)(rand() % 256 == 0x13 ? 0x14 : rand()));
    for (int i = 0; i < 100000; i++) io.fromClient.push_back((uint8_t)rand());
    br.attach(0xC0A80114u, 1, false);
    int stall = 0;
    uint32_t now = 0;
    for (int pass = 0; pass < 200000 && (io.atClient.size() < io.fromRadio.size() || io.atRadio.size() < io.fromClient.size()); pass++) {
      if (stall > 0) { stall--; io.clientTakes = 0; }
      else if (rand() % 50 == 0) { stall = rand() % 40; io.clientTakes = 0; }
      else io.clientTakes = rand() % 3000;
      io.txRoom = (size_t)(rand() % 3 ? rand() % 200 : 0);
      CHECK(br.step(io, now += 1));
    }
    CHECK(io.atClient == io.fromRadio && io.atRadio == io.fromClient);
    CHECK(br.stats().overflow == 0 && br.stats().toClient == 300000 && br.stats().toRadio == 100000 && br.stats().ringPeak > 0);
    // (radio modes) the panel's last activity: when bytes last went each way, the step's clock
    CHECK(br.stats().lastToClientMs > 0 && br.stats().lastToClientMs <= now && br.stats().lastToRadioMs > 0 && br.stats().lastToRadioMs <= now);
  }
  {  // (radio modes) the client's port is kept while it is connected
    efr::Bridge br;
    br.begin(ring.data(), ring.size(), false);
    br.attach(0xC0000210u, 5, false, 51234);
    CHECK(br.stats().clientPort == 51234 && br.stats().lastToClientMs == 0 && br.stats().lastToRadioMs == 0);
    br.detach();
    CHECK(br.stats().clientPort == 0 && br.stats().clientIp == 0);
  }
  {  // backpressure towards the client: the UART full, nothing is read from the socket (TCP's window holds the client)
    efr::Bridge br;
    br.begin(ring.data(), ring.size(), false);
    FakeIo io;
    io.fromClient.assign(5000, 0x55);
    io.txRoom = 0;
    br.attach(1, 1, false);
    for (int i = 0; i < 50; i++) br.step(io, (uint32_t)i);
    CHECK(io.tcpReads == 0 && io.atRadio.empty() && io.clientAt == 0);
    io.txRoom = 100;
    br.step(io, 60);
    CHECK(io.atRadio.size() > 0 && io.atRadio.size() <= 1600 && io.clientAt == io.atRadio.size());
  }
  {  // a client that stops reading for long: the ring fills, what does not fit is dropped and counted (never silently)
    std::vector<uint8_t> small(4096);
    efr::Bridge br;
    br.begin(small.data(), small.size(), false);
    FakeIo io;
    io.fromRadio.assign(10000, 0x42);
    io.clientTakes = 0;
    br.attach(1, 1, false);
    for (int i = 0; i < 400; i++) br.step(io, (uint32_t)i);
    CHECK(br.ringUsed() == 4096 && br.stats().overflow == 10000 - 4096 && br.stats().ringPeak == 4096);
    io.clientTakes = 1 << 20;
    br.step(io, 500);
    CHECK(io.atClient.size() == 4096 && br.ringUsed() == 0);
  }
  {  // XON/XOFF of the NCP: nothing to the radio after XOFF, on after XON; a lost XON frees it after 1 s
    efr::Bridge br;
    br.begin(ring.data(), ring.size(), true);
    FakeIo io;
    br.attach(1, 1, false);
    io.fromRadio = {0x7E, 0x13};
    io.fromClient.assign(300, 0x21);
    br.step(io, 1000);
    CHECK(br.xoff() && io.atRadio.empty() && br.stats().xoffs == 1);
    CHECK(io.atClient.size() == 2 && io.atClient[1] == 0x13);   // passed on as on a serial line
    br.step(io, 1500);
    CHECK(io.atRadio.empty());
    io.fromRadio.push_back(0x11);   // XON
    br.step(io, 1600);
    CHECK(!br.xoff() && !io.atRadio.empty());
    size_t had = io.atRadio.size();
    io.fromRadio.push_back(0x13);
    io.fromClient.assign(io.fromClient.size() + 300, 0x22);
    br.step(io, 2000);
    CHECK(br.xoff() && io.atRadio.size() == had);
    br.step(io, 3001);              // no XON for a second: on again, counted
    CHECK(!br.xoff() && br.stats().xoffTimeouts == 1 && io.atRadio.size() > had);
    efr::Bridge plain;               // without software flow control (the RCP) 0x13 is data
    plain.begin(ring.data(), ring.size(), false);
    FakeIo io2;
    plain.attach(1, 1, false);
    io2.fromRadio = {0x13};
    io2.fromClient = {1, 2, 3};
    plain.step(io2, 10);
    CHECK(!plain.xoff() && io2.atRadio.size() == 3);
  }
  {  // a handover: the bytes for the client before are never handed to the new one; nobody there: dropped, counted
    efr::Bridge br;
    br.begin(ring.data(), ring.size(), false);
    FakeIo io;
    io.fromRadio.assign(100, 0x01);
    br.step(io, 1);
    CHECK(br.stats().noClient == 100 && br.ringUsed() == 0);
    br.attach(0x0A000001u, 5, false);
    io.fromRadio.assign(io.fromRadio.size() + 500, 0x02);
    io.clientTakes = 0;
    br.step(io, 2);
    CHECK(br.ringUsed() == 500);
    br.attach(0x0A000002u, 9, true);   // Zigbee2MQTT restarted: the new connection takes over
    CHECK(br.ringUsed() == 0 && br.stats().handovers == 1 && br.stats().flushed == 500 && br.stats().clientIp == 0x0A000002u &&
          br.stats().clientSince == 9 && br.stats().accepted == 2);
    io.fromRadio.assign(io.fromRadio.size() + 7, 0x03);
    io.clientTakes = 1 << 20;
    io.atClient.clear();
    br.step(io, 3);
    CHECK(io.atClient.size() == 7 && io.atClient[0] == 0x03);
    io.gone = true;                    // the client closed: detached, counted
    io.fromRadio.push_back(4);
    CHECK(!br.step(io, 4) && !br.connected() && br.stats().disconnects == 1 && br.stats().clientIp == 0);
    br.refused(0x0B000001u, efr::ADMIT_REFUSE_LIST);
    CHECK(br.stats().refused == 1 && br.stats().lastRefused == efr::ADMIT_REFUSE_LIST);
    br.attach(0x0A000001u, 10, false);
    io.gone = false;
    io.fromRadio.assign(io.fromRadio.size() + 10, 5);
    io.clientTakes = 0;
    br.step(io, 5);
    br.flush();                        // "Reset radio": the bytes of before go, the client stays
    CHECK(br.ringUsed() == 0 && br.connected());
  }
}


// ---- (radio modes) the Zigbee router image's console: samples written from the SDK's printf formats (core-cli.c
// sli_zigbee_af_cli_info_command, stack-diagnostics.c printChildTable / printNeighborTable, counters-cli.c, sl_cli.c) ----------
static const char* RT_INFO =
    "MFG String: SMLIGHT\r\n"
    "AppBuilder MFG Code: 0x1002\r\n"
    "node [(>)8C65A3FFFE0A1B2C] chan [15] pwr [3]\r\n"
    "panID [0x1A62] nodeID [0x4F21] xpan [0x(>)DD11223344556677]\r\n"
    "parentID [0x0000] parentRssi [-48]\r\n"
    "stack ver. [8.0.3.0 GA build 413]\r\n"
    "nodeType [0x02]\r\n"
    "Security level [05]\r\n"
    "network state [02] Buffer bytes: 3818 / 4096\r\n"
    "Ep cnt: 1\r\n"
    "ep 1 [endpoint enabled, device enabled] nwk [0] profile [0x0104] devId [0x0100] ver [0x01]\r\n"
    "    in (server) cluster: 0x0000 (Basic)\r\n"
    "    in (server) cluster: 0x0003 (Identify)\r\n"
    "Nwk cnt: 1\r\n"
    "nwk 0 [Primary (pro)]\r\n"
    "  nodeType [0x02]\r\n"
    "  securityProfile [0x05]\r\n"
    "> ";
static const char* RT_CHILDREN =
    "\r\n#  type    id     eui64               timeout         remaining         framecounter\r\n"
    "0: Sleepy  0x7A31 (>)00124B0012345678 4 min         3 min 0x00000010 \r\n"
    "1: RxOn    0x9C02 (>)A4C1380011223344 10 sec         7 sec 0xFFFFFFFF \r\n"
    "\r\n2 of 32 entries used.\r\n> ";
static const char* RT_NEIGHBORS =
    "\r\n#  id     lqi  in  out  age  framecounter eui\r\n"
    "0: 0x0000 255  1   1   3    0x00001234  (>)8C65A3FFFE000001\r\n"
    "1: 0xB1C4 212  3   5   7    0xFFFFFFFF  (>)00158D0001020304\r\n"
    "\r\n2 of 26 entries used.\r\n> ";
static const char* RT_COUNTERS =
    "0) Mac Rx Bcast: 1203\r\n1) Mac Tx Bcast: 77\r\n2) Mac Rx Ucast: 9914\r\n3) Mac Tx Ucast Success: 9871\r\n"
    "17) APS Decrypt Failure: 0\r\n> ";

static void testRouterConsole() {
  printf("the Zigbee router image's console\n");
  char t[efr::RT_ANSWER_MAX];
  // the old probe: an empty line - the CLI (no echo) runs nothing and says nothing; the new probe asks "version"
  CHECK(std::string(efr::RT_PROBE).find("version") != std::string::npos);
  const char* ver = "stack ver. [8.0.3.0 GA build 413]\r\n> ";
  char stack[40];
  CHECK(efr::routerAnswer((const uint8_t*)ver, strlen(ver), stack, sizeof stack) && std::string(stack) == "8.0.3.0 GA build 413");
  CHECK(!efr::routerAnswer((const uint8_t*)"", 0, stack, sizeof stack));
  const char* nf = "No command found\n> ";
  CHECK(efr::routerAnswer((const uint8_t*)nf, strlen(nf), stack, sizeof stack) && !stack[0]);
  const char* menu = "\r\nGecko Bootloader v2.05.03\r\n1. upload gbl\r\n2. run\r\n3. ebl info\r\nBL > ";
  CHECK(!efr::routerAnswer((const uint8_t*)menu, strlen(menu), stack, sizeof stack));
  // the prompt ends an answer; "(>)" of an EUI64 never does
  CHECK(efr::answerDone("abc\r\n> ", 7) && efr::answerDone("> ", 2) && efr::answerDone("x\nzigbee_router> ", 17));
  CHECK(!efr::answerDone("node [(>) ", 10) && !efr::answerDone("abc", 3));
  // text: printable ASCII and line ends only, bounded
  const uint8_t raw[] = {'o', 'k', 0x00, 0x1B, '\r', '\n', 0xC0, 'x'};
  CHECK(efr::cliText(raw, sizeof raw, t, sizeof t) == 4 && std::string(t) == "ok\nx");
  char small[4];
  CHECK(efr::cliText((const uint8_t*)"abcdef", 6, small, sizeof small) == 3 && std::string(small) == "abc");
  // info
  efr::RtInfo in;
  efr::cliText((const uint8_t*)RT_INFO, strlen(RT_INFO), t, sizeof t);
  CHECK(efr::parseRouterInfo(t, &in) && in.have);
  CHECK(std::string(in.eui) == "8C65A3FFFE0A1B2C" && in.channel == 15 && in.power == 3);
  CHECK(in.panId == 0x1A62 && in.nodeId == 0x4F21 && std::string(in.xpan) == "DD11223344556677");
  CHECK(in.haveParent && in.parentId == 0 && in.parentRssi == -48);
  CHECK(std::string(in.stack) == "8.0.3.0 GA build 413" && in.nodeType == 2 && in.netState == 2 && std::string(in.mfg) == "SMLIGHT");
  CHECK(std::string(efr::netStateName(in.netState)) == "joined" && std::string(efr::netStateName(0)) == "no_network");
  // not joined: the stack prints 0xFFFE / channel of the last network; state 00
  const char* none = "node [(>)8C65A3FFFE0A1B2C] chan [11] pwr [3]\r\npanID [0x0000] nodeID [0xFFFE] xpan [0x(>)0000000000000000]\r\n"
                     "network state [00] Buffer bytes: 4096 / 4096\r\n> ";
  CHECK(efr::parseRouterInfo(none, &in) && in.netState == 0 && in.nodeId == 0xFFFE && in.nodeType == -1 && !in.stack[0]);
  // (1.10.0) the CC2652P router: no RSSI kept for its parent ("-"): unknown, never 0
  const char* tir = "node [(>)00124B0000000F01] chan [25] pwr [9]\r\npanID [0x1A62] nodeID [0x4F21] xpan [0x(>)DD11223344556677]\r\n"
                    "parentID [0x0000] parentRssi [-]\r\nstack ver. [Z-Stack 3.x.0 20250403 + ZIGMon CLI]\r\nnodeType [0x02]\r\nnetwork state [02]\r\n> ";
  CHECK(efr::parseRouterInfo(tir, &in) && in.haveParent && in.parentId == 0 && in.parentRssi == efr::RT_RSSI_UNKNOWN &&
        std::string(in.stack) == "Z-Stack 3.x.0 20250403 + ZIGMon CLI" && in.channel == 25 && in.power == 9 && in.netState == 2);
  CHECK(!efr::parseRouterInfo("garbage\n> ", &in) && !in.have);
  // (1.10.2) a router build whose printf left its format in ("0x4X", "[2X]", "chan []"): no value, never "joined" or 0x0004
  const char* broken = "MFG String: Texas Instruments\r\nnode [(>)00124B0000000F01] chan [] pwr [0]\r\n"
                       "panID [0x4X] nodeID [0x4X] xpan [0x(>)bph!F]\r\nstack ver. [Z-Stack 3.x.0 20250403 + ZIGMon CLI]\r\n"
                       "nodeType [0x02]\r\nnetwork state [2X]\r\n> ";
  CHECK(efr::parseRouterInfo(broken, &in) && in.netState == -1 && in.channel == -1);
  CHECK(in.panId == 0 && in.nodeId == 0 && std::string(efr::netStateName(in.netState)) != "joined");
  // (1.10.4) "zigmon mem": the heap and the stack of ZIGMon's TI router build; nonsense and an older build's answer: nothing
  {
    efr::RtMem m;
    CHECK(efr::parseRouterMem("zigmon mem\r\nzt mem heap 16384 4096 2048 stack 2048 1700 ram 80 flash 352\r\n> ", &m) && m.have &&
          m.heapTotal == 16384 && m.heapFree == 4096 && m.heapLargest == 2048 && m.stackSize == 2048 && m.stackUsed == 1700 &&
          m.ramKb == 80 && m.flashKb == 352);
    CHECK(!efr::parseRouterMem("No command found\r\n> ", &m) && !m.have);
    CHECK(!efr::parseRouterMem("zt mem heap 100 200 50 stack 10 5", &m));   // more free than there is
    CHECK(!efr::parseRouterMem("zt mem heap 4X 2X", &m));
  }
  // tables
  efr::RtChild ch[efr::RT_CHILD_MAX];
  int used = 0, size = 0;
  efr::cliText((const uint8_t*)RT_CHILDREN, strlen(RT_CHILDREN), t, sizeof t);
  int n = efr::parseChildren(t, ch, efr::RT_CHILD_MAX, &used, &size);
  CHECK(n == 2 && used == 2 && size == 32);
  CHECK(ch[0].index == 0 && std::string(ch[0].type) == "Sleepy" && ch[0].id == 0x7A31 && std::string(ch[0].eui) == "00124B0012345678");
  CHECK(std::string(ch[1].type) == "RxOn" && ch[1].id == 0x9C02);
  CHECK(efr::parseChildren("\r\n#  type    id     eui64\r\n\r\n0 of 32 entries used.\r\n> ", ch, 4, &used, &size) == 0 && used == 0 && size == 32);
  CHECK(efr::parseChildren("No command found\n> ", ch, 4, &used, &size) == -1);
  // bounded: more lines than room are counted, not written past
  std::string many = "#  type    id     eui64\n";
  for (int i = 0; i < 70; i++) {
    char l[96];
    snprintf(l, sizeof l, "%d: Sleepy  0x%04X (>)00124B00123456%02X 4 min         3 min 0x00000010 \n", i, 0x1000 + i, i);
    many += l;
  }
  many += "70 of 64 entries used.\n> ";
  CHECK(efr::parseChildren(many.c_str(), ch, efr::RT_CHILD_MAX, &used, &size) == efr::RT_CHILD_MAX && ch[63].id == 0x1000 + 63);
  efr::RtNeighbor nb[efr::RT_NEIGHBOR_MAX];
  efr::cliText((const uint8_t*)RT_NEIGHBORS, strlen(RT_NEIGHBORS), t, sizeof t);
  n = efr::parseNeighbors(t, nb, efr::RT_NEIGHBOR_MAX, &used, &size);
  CHECK(n == 2 && used == 2 && size == 26);
  CHECK(nb[0].id == 0 && nb[0].lqi == 255 && nb[0].inCost == 1 && nb[0].outCost == 1 && nb[0].age == 3 && std::string(nb[0].eui) == "8C65A3FFFE000001");
  CHECK(nb[1].id == 0xB1C4 && nb[1].lqi == 212 && nb[1].outCost == 5 && std::string(nb[1].eui) == "00158D0001020304");
  // RECORD_LQI_RSSI builds print two more numbers before the frame counter: still read
  const char* rssi = "#  id     lqi  in  out  age  lastRssi lastLqi framecounter eui\n0: 0x0000 250  1   1   3    -40      250     0x00000001  (>)8C65A3FFFE000001\n1 of 26 entries used.\n> ";
  CHECK(efr::parseNeighbors(rssi, nb, 4, &used, &size) == 1 && nb[0].lqi == 250 && nb[0].age == 3);
  // (1.10.0) the CC2652P router's child table as cc26xx/router-cli.patch prints it (nothing after the EUI64)
  {
    efr::RtChild tc[4];
    int tu = 0, ts = 0;
    const char* tch = "\r\n#  type    id     eui64\r\n0: Sleepy  0x1A2B (>)A4C1380000000C01\r\n1: RxOn    0x3C4D (>)A4C1380000000C02\r\n"
                      "\r\n2 of 50 entries used.\r\n> ";
    CHECK(efr::parseChildren(tch, tc, 4, &tu, &ts) == 2 && tu == 2 && ts == 50 && std::string(tc[0].type) == "Sleepy" && tc[0].id == 0x1A2B &&
          std::string(tc[1].type) == "RxOn" && std::string(tc[1].eui) == "A4C1380000000C02");
    char tv[40];
    const char* tver = "stack ver. [Z-Stack 3.x.0 20250403 + ZIGMon CLI]\r\n> ";
    CHECK(efr::routerAnswer((const uint8_t*)tver, strlen(tver), tv, sizeof tv) && std::string(tv) == "Z-Stack 3.x.0 20250403 + ZIGMon CLI");
  }
  // (1.10.0) the CC2652P router's table: no age kept ("-"), its costs from the link's LQI - read, the age unknown
  const char* tin = "#  id     lqi  in  out  age  framecounter eui\n0: 0x0000 208  1   1   -    0x00000000  (>)00124B0000000A01\n"
                    "1: 0x5E6F 84   3   3   -    0x00000000  (>)00124B0000000B01\n2 of 50 entries used.\n> ";
  CHECK(efr::parseNeighbors(tin, nb, 4, &used, &size) == 2 && used == 2 && size == 50 && nb[0].lqi == 208 && nb[0].inCost == 1 &&
        nb[0].age == efr::RT_AGE_UNKNOWN && nb[1].id == 0x5E6F && nb[1].outCost == 3 && std::string(nb[1].eui) == "00124B0000000B01");
  efr::RtCounter cn[efr::RT_COUNTER_MAX];
  efr::cliText((const uint8_t*)RT_COUNTERS, strlen(RT_COUNTERS), t, sizeof t);
  n = efr::parseCounters(t, cn, efr::RT_COUNTER_MAX);
  CHECK(n == 5 && std::string(cn[0].name) == "Mac Rx Bcast" && cn[0].value == 1203 && std::string(cn[4].name) == "APS Decrypt Failure" && cn[4].value == 0);
  CHECK(efr::parseCounters(t, cn, 2) == 2);
  // the console box: one line of printable ASCII; key material never to the log
  CHECK(efr::consoleLineProblem("info") == nullptr && efr::consoleLineProblem("") && efr::consoleLineProblem("   "));
  CHECK(efr::consoleLineProblem("info\nnetwork leave") && efr::consoleLineProblem("\x1b[A"));
  CHECK(efr::consoleLineProblem(std::string(121, 'a').c_str()) && !efr::consoleLineProblem(std::string(120, 'a').c_str()));
  {   // (diagnostics) the raw UART listen: hex and text, bounded
    char hx[1024], as[300];
    const uint8_t raw[] = {'>', ' ', '\r', '\n', 0x00, 0xF0, 'A'};
    CHECK(efr::rawDump(raw, sizeof raw, hx, sizeof hx, as, sizeof as) == 7);
    CHECK(!strcmp(hx, "3E 20 0D 0A 00 F0 41") && !strcmp(as, "> .\n..A"));
    CHECK(efr::rawDump(nullptr, 0, hx, sizeof hx, as, sizeof as) == 0 && !hx[0] && !as[0]);
    std::vector<uint8_t> big(1000, 0x55);
    CHECK(efr::rawDump(big.data(), big.size(), hx, sizeof hx, as, sizeof as) == efr::RT_RAW_MAX && strlen(hx) == efr::RT_RAW_MAX * 3 - 1);
    CHECK(efr::rawDump(raw, sizeof raw, hx, 9, as, sizeof as) == 2 && !strcmp(hx, "3E 20") && !strcmp(as, "> "));   // cut to the cap
  }
  {   // (1.3.1) the raw listen's line levels: pull-down and pull-up reads, what a silent line means
    CHECK(efr::lineLevel(true, true) == efr::LINE_HIGH && efr::lineLevel(false, false) == efr::LINE_LOW);
    CHECK(efr::lineLevel(false, true) == efr::LINE_FLOAT && efr::lineLevel(true, false) == efr::LINE_FLOAT);
    CHECK(!strcmp(efr::lineLevelName(efr::LINE_HIGH), "driven high") && !strcmp(efr::lineLevelName(efr::LINE_FLOAT), "floating"));
    CHECK(!strcmp(efr::lineLevelName(efr::LINE_NONE), "no pin"));
    CHECK(efr::silentLineHint(5, efr::LINE_FLOAT, 1) == nullptr);   // bytes heard: nothing to explain
    CHECK(strstr(efr::silentLineHint(0, efr::LINE_HIGH, 0), "held in reset"));
    CHECK(strstr(efr::silentLineHint(0, efr::LINE_HIGH, 1), "idle level"));
    CHECK(strstr(efr::silentLineHint(0, efr::LINE_FLOAT, 1), "floats"));
    CHECK(strstr(efr::silentLineHint(0, efr::LINE_LOW, -1), "held low"));
  }
  CHECK(efr::sensitiveCommand("keys print") && efr::sensitiveCommand("Security") && !efr::sensitiveCommand("info"));
}

// ---- --classify: what the detection makes of bytes an EFR32 (the Python mock's personalities) answered -------------------------------------
static int classify() {
  uint8_t req[16];
  size_t m = efr::spinelVersionRequest(1, req, sizeof req);
  printf("SPINEL_REQ ");
  for (size_t i = 0; i < m; i++) printf("%02x", req[i]);
  printf("\nASH_RST ");
  for (uint8_t b : efr::ASH_RST) printf("%02x", b);
  printf("\nROUTER_PROBE ");
  for (const char* q = efr::RT_PROBE; *q; q++) printf("%02x", (uint8_t)*q);
  printf("\n");
  fflush(stdout);
  char line[16384];
  while (fgets(line, sizeof line, stdin)) {
    std::vector<uint8_t> d;
    for (char* p = line; p[0] && p[1] && p[0] != '\n'; p += 2) {
      char b[3] = {p[0], p[1], 0};
      d.push_back((uint8_t)strtoul(b, nullptr, 16));
    }
    char ver[64];
    bool reset = false;
    uint8_t av = 0;
    bool sp = efr::spinelVersion(d.data(), d.size(), ver, sizeof ver, &reset);
    char stack[40];
    bool rt = efr::routerAnswer(d.data(), d.size(), stack, sizeof stack);
    printf("fw=%s ash_reset=%d spinel=%d cli=%d router=%d version=%s\n", efr::firmwareName(efr::classify115k(d.data(), d.size())),
           efr::ashResetCode(d.data(), d.size(), &av), sp ? 1 : 0, efr::looksCli(d.data(), d.size()) ? 1 : 0, rt ? 1 : 0,
           sp ? ver : rt ? stack : "");
    fflush(stdout);
  }
  return 0;
}

// (1.3.2) the record of the image a switch installed: its forms, and which build of the mode it is when the variant was not
// recorded (the page marked the standard router Installed while the 64-children build ran)
static efr::ThirdParty pinOf(const char* mode, const char* variant, const char* label, const char* file, char shaCh) {
  efr::ThirdParty t;
  memset(&t, 0, sizeof t);
  snprintf(t.mode, sizeof t.mode, "%s", mode);
  snprintf(t.product, sizeof t.product, "%s", "EmberZNet router");
  snprintf(t.version, sizeof t.version, "%s", "8.0.3.0");
  snprintf(t.file, sizeof t.file, "%s", file);
  memset(t.sha256, shaCh, 64);
  snprintf(t.variant, sizeof t.variant, "%s", variant);
  snprintf(t.label, sizeof t.label, "%s", label);
  return t;
}

static void testImageRecord() {
  printf("the recorded image: its forms, its variant by SHA-256 or file name\n");
  efr::ThirdParty pins[3] = {pinOf("zigbee_router", "", "", "slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl", 'a'),
                             pinOf("zigbee_router", "64children", "64 children", "slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl", 'b'),
                             pinOf("zigbee_ncp", "", "", "slzb06Mg26_zigbee_ncp_8.0.3.0_sw_flow_115200.gbl", 'c')};
  std::string shaA(64, 'a'), shaB(64, 'b');
  efr::ImageRecord r;
  char out[efr::IMAGE_RECORD_MAX];
  bool known = true;
  // round trip with the SHA-256 (the longest fields fit)
  efr::makeImageRecord(&r, efr::MODE_ZIGBEE_ROUTER, "EmberZNet router", "8.0.3.0", "slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl",
                       "64children", "64 children", shaB.c_str());
  efr::formatImageRecord(r, out, sizeof out);
  efr::ImageRecord back;
  CHECK(efr::parseImageRecord(out, &back) && std::string(back.variant) == "64children" && std::string(back.label) == "64 children" &&
        std::string(back.sha256) == shaB && std::string(back.version) == "8.0.3.0");
  std::string big = "zigbee_router|" + std::string(60, 'P') + "|" + std::string(60, '1') + "|" + std::string(120, 'f') + "|abcdefghijklmnopqrstuvw|" +
                    std::string(40, 'L') + "|" + shaB;
  CHECK(efr::parseImageRecord(big.c_str(), &back));
  efr::formatImageRecord(back, out, sizeof out);
  CHECK(strlen(out) < efr::IMAGE_RECORD_MAX && std::string(out).find(shaB) != std::string::npos);
  // a bad SHA-256, a bad variant: not kept
  efr::makeImageRecord(&r, efr::MODE_ZIGBEE_ROUTER, "x", "", "", "64 Children", "", "zz");
  CHECK(!r.variant[0] && !r.sha256[0] && !r.label[0]);
  CHECK(!efr::parseImageRecord("", &r) && !efr::parseImageRecord("nomode|a|b|c", &r) && !efr::parseImageRecord("zigbee_router|a", &r));

  // the user's radio: a record without a variant, its file the 64-children pin's -> 64 children (and its SHA-256 filled in)
  CHECK(efr::parseImageRecord("zigbee_router|EmberZNet router||slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl||", &r));
  CHECK(efr::resolveImageRecord(&r, pins, 3, &known) && known);
  CHECK(std::string(r.variant) == "64children" && std::string(r.label) == "64 children" && std::string(r.version) == "8.0.3.0" &&
        std::string(r.sha256) == shaB);
  // a record from before variants (four fields), the same file: the same
  CHECK(efr::parseImageRecord("zigbee_router|EmberZNet router||slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl", &r));
  CHECK(efr::resolveImageRecord(&r, pins, 3, &known) && known && std::string(r.variant) == "64children");
  // the file renamed by a browser ("(1)"): the variant named in it still matches the pin's
  CHECK(efr::parseImageRecord("zigbee_router|EmberZNet router||slzb06Mg26_zigbee_router_64children_8.0.3.0_115200 (1).gbl||", &r));
  CHECK(efr::resolveImageRecord(&r, pins, 3, &known) && std::string(r.variant) == "64children");
  // by the SHA-256, preferred over the file's name and over a variant recorded wrongly
  std::string rec = "zigbee_router|EmberZNet router|8.0.3.0|slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl|||" + shaB;
  CHECK(efr::parseImageRecord(rec.c_str(), &r) && efr::resolveImageRecord(&r, pins, 3, &known) && std::string(r.variant) == "64children");
  rec = "zigbee_router|EmberZNet router|8.0.3.0||64children|64 children|" + shaA;
  CHECK(efr::parseImageRecord(rec.c_str(), &r) && efr::resolveImageRecord(&r, pins, 3, &known) && !r.variant[0] && !r.label[0] && known);
  // a SHA-256 no pin has: not matched by the file then (an upload of another build), the variant as recorded
  rec = "zigbee_router|EmberZNet router||slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl|||" + std::string(64, 'e');
  CHECK(efr::parseImageRecord(rec.c_str(), &r) && !efr::resolveImageRecord(&r, pins, 3, &known) && !r.variant[0] && known);
  // the standard build's file: standard, known
  CHECK(efr::parseImageRecord("zigbee_router|EmberZNet router||slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl||", &r));
  efr::resolveImageRecord(&r, pins, 3, &known);
  CHECK(!r.variant[0] && known && std::string(r.sha256) == shaA);
  // a recorded variant stays (no SHA-256 to say otherwise)
  CHECK(efr::parseImageRecord("zigbee_router|EmberZNet router|||64children|64 children", &r));
  CHECK(!efr::resolveImageRecord(&r, pins, 3, &known) && known && std::string(r.variant) == "64children");
  // a record that names nothing (product only, no variant): the build is not known
  CHECK(efr::parseImageRecord("zigbee_router|EmberZNet router||||", &r));
  efr::resolveImageRecord(&r, pins, 3, &known);
  CHECK(!known && !r.variant[0]);
  // another mode's pin never matches (only the builder's name of a variant in the file)
  CHECK(efr::parseImageRecord("zigbee_ncp|EmberZNet NCP||slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl||", &r));
  efr::resolveImageRecord(&r, pins, 3, &known);
  CHECK(!r.sha256[0]);
  // no pins known yet (not looked at): the builder's name of a variant in the file
  CHECK(efr::parseImageRecord("zigbee_router|EmberZNet router||slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl||", &r));
  CHECK(efr::resolveImageRecord(&r, nullptr, 0, &known) && known && std::string(r.variant) == "64children");
  CHECK(efr::parseImageRecord("zigbee_router|EmberZNet router||slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl||", &r));
  CHECK(!efr::resolveImageRecord(&r, nullptr, 0, &known) && !r.variant[0]);
  CHECK(efr::parseImageRecord("zigbee_ncp|EmberZNet NCP||slzb06Mg26_zigbee_ncp_8.0.3.0_sw_flow_115200.gbl||", &r));
  CHECK(!efr::resolveImageRecord(&r, nullptr, 0, &known) && !r.variant[0]);
}

// (1.3.2) the UART layout per board and image: the SLZB-06Mg26U's swapped community images opened RX 17 / TX 18
static void testUartLayout() {
  printf("the UART layout per board and image\n");
  efr::BoardUart b;
  CHECK(efr::boardUart("slzb-06mg26u", &b) && b.toEspRx == 0x06 && b.fromEspTx == 0x05 && b.toEspCts == 0x10 && b.fromEspRts == 0x11);
  CHECK(!efr::boardUart("generic", &b) && !efr::boardUart(nullptr, &b));
  // every third-party mode (and so every build of it: the 64-children router too) on the 26U: swapped, no RTS/CTS driven
  for (int m : {(int)efr::MODE_ZIGBEE_NCP, (int)efr::MODE_ZIGBEE_ROUTER, (int)efr::MODE_THREAD_RCP}) {
    efr::UartLayout l = efr::uartLayout(m, "slzb-06mg26u", false, 17, 18, 14, 15);
    CHECK(l.swapped && l.rx == 17 && l.tx == 18 && l.rts == -1 && l.cts == -1);
  }
  // the bootloader (installs) and ZIGMon radio: the board's own, on every board
  for (const char* bd : {"slzb-06mg26u", "generic", "generic-s3"}) {
    efr::UartLayout l = efr::uartLayout(efr::MODE_ZIGBEE_ROUTER, bd, true, 17, 18, 14, 15);
    CHECK(!l.swapped && l.tx == 17 && l.rx == 18 && l.rts == 14 && l.cts == 15);
    l = efr::uartLayout(efr::MODE_ZIGMON, bd, false, 17, 18, 14, 15);
    CHECK(!l.swapped && l.tx == 17 && l.rx == 18 && l.rts == 14 && l.cts == 15);
  }
  // another board: unchanged for every mode
  for (int m = 0; m < efr::MODE_COUNT; m++) {
    efr::UartLayout l = efr::uartLayout(m, "generic", false, 5, 6, 7, 8);
    CHECK(!l.swapped && l.tx == 5 && l.rx == 6 && l.rts == 7 && l.cts == 8);
  }
  // the order of a reset: the pins change only while RESET is held, released last
  uint8_t st[8];
  size_t n = efr::resetSteps(true, st, sizeof st);
  int hold = -1, lay = -1, rel = -1;
  for (size_t i = 0; i < n; i++) {
    if (st[i] == efr::RS_HOLD) hold = (int)i;
    if (st[i] == efr::RS_LAYOUT) lay = (int)i;
    if (st[i] == efr::RS_RELEASE) rel = (int)i;
  }
  CHECK(n == 5 && hold >= 0 && lay > hold && rel > lay && rel == (int)n - 1);
  n = efr::resetSteps(false, st, sizeof st);
  CHECK(n == 4 && st[n - 1] == efr::RS_RELEASE);
  for (size_t i = 0; i < n; i++) CHECK(st[i] != efr::RS_LAYOUT);
  CHECK(efr::resetSteps(true, st, 2) == 2);
  // in words for the page
  char w[160];
  efr::UartLayout l = efr::uartLayout(efr::MODE_ZIGBEE_ROUTER, "slzb-06mg26u", false, 17, 18, 14, 15);
  CHECK(efr::layoutWords(l, efr::MODE_ZIGBEE_ROUTER, "slzb-06mg26u", w, sizeof w) > 0 &&
        !strcmp(w, "image TX PA05 -> ESP GPIO 17, image RX PA06 <- ESP GPIO 18 (swapped for this board)"));
  l = efr::uartLayout(efr::MODE_ZIGMON, "slzb-06mg26u", false, 17, 18, 14, 15);
  CHECK(efr::layoutWords(l, efr::MODE_ZIGMON, "slzb-06mg26u", w, sizeof w) == 0 && !w[0]);
}

// (1.3.2, diagnostics) the ESP32's other lines watched during the raw listen, and the image's pins against ZIGMon radio's
static void testLineWatch() {
  printf("the raw listen's other lines, the image's pins\n");
  char out[600];
  efr::LineWatch w[efr::WATCH_COUNT] = {{17, efr::LINE_FLOAT, efr::LINE_FLOAT, 0, false, 0},
                                        {14, efr::LINE_FLOAT, efr::LINE_FLOAT, 0, false, 0},
                                        {15, efr::LINE_FLOAT, efr::LINE_FLOAT, 0, false, 0}};
  CHECK(std::string(efr::watchRoleKey(efr::WATCH_ESP_TX)) == "esp_tx" && std::string(efr::watchRoleKey(efr::WATCH_ESP_CTS)) == "esp_cts");
  // nothing anywhere: no hint of the lines (the RX line's own hint says it)
  CHECK(efr::lineWatchHint(w, 3, 0, 115200, out, sizeof out) == 0 && !out[0]);
  // the user's radio: nothing on our RX, bytes on GPIO 17 (the ESP's TX): TX and RX swapped
  w[0].edges = 900; w[0].tried = true; w[0].bytes = 37; w[0].after = efr::LINE_HIGH;
  CHECK(efr::watchActive(w[0]) && !efr::watchActive(w[1]));
  CHECK(efr::lineWatchHint(w, 3, 0, 115200, out, sizeof out) > 0 && strstr(out, "Bytes on GPIO 17 (the ESP's TX line)") &&
        strstr(out, "PA05") && strstr(out, "swapped layout"));
  // on the RTS line instead
  w[0] = {17, efr::LINE_FLOAT, efr::LINE_FLOAT, 0, false, 0};
  w[1].edges = 400; w[1].tried = true; w[1].bytes = 12;
  CHECK(efr::lineWatchHint(w, 3, 0, 115200, out, sizeof out) > 0 && strstr(out, "GPIO 14 (the ESP's RTS line)") && strstr(out, "RTS, not to its RX"));
  // a line that changed but decoded nothing at the baud
  w[1] = {14, efr::LINE_FLOAT, efr::LINE_FLOAT, 0, false, 0};
  w[2].edges = 50; w[2].tried = true;
  CHECK(efr::lineWatchHint(w, 3, 0, 115200, out, sizeof out) > 0 && strstr(out, "GPIO 15") && strstr(out, "changed 50 times") && strstr(out, "115200 baud"));
  // the ESP's TX driven by the EFR32 while released: an output of the image
  w[2] = {15, efr::LINE_FLOAT, efr::LINE_FLOAT, 0, false, 0};
  w[0].after = efr::LINE_HIGH; w[0].before = efr::LINE_HIGH;
  CHECK(efr::lineWatchHint(w, 3, 0, 115200, out, sizeof out) > 0 && strstr(out, "GPIO 17") && strstr(out, "driven high by the EFR32"));
  // bytes heard on our RX: a driven line is no news
  CHECK(efr::lineWatchHint(w, 3, 120, 115200, out, sizeof out) == 0);
  // no pin: skipped; a small buffer: cut, terminated
  w[0].gpio = -1;
  CHECK(efr::lineWatchHint(w, 3, 0, 115200, out, sizeof out) == 0);
  w[0] = {17, efr::LINE_FLOAT, efr::LINE_HIGH, 900, true, 37};
  char small[20];
  CHECK(efr::lineWatchHint(w, 3, 0, 115200, small, sizeof small) == sizeof small - 1 && strlen(small) == sizeof small - 1);

  // the image's pins (the builder's manifests for the SLZB-06Mg26: TX PA05, RX PA06) against ZIGMon radio's
  uint8_t ir = 0, it = 0;
  CHECK(efr::imagePins(efr::MODE_ZIGBEE_ROUTER, "slzb-06mg26u", &ir, &it) && ir == 0x06 && it == 0x05);
  CHECK(!efr::imagePins(efr::MODE_ZIGMON, "slzb-06mg26u", &ir, &it) && !efr::imagePins(efr::MODE_ZIGBEE_NCP, "generic-s3", &ir, &it));
  CHECK(efr::pinsHint(0x06, 0x05, 0x06, 0x05, out, sizeof out) == 0 && !out[0]);            // they fit
  CHECK(efr::pinsHint(0x05, 0x06, 0x06, 0x05, out, sizeof out) > 0 && strstr(out, "swapped") && strstr(out, "TX PA05") &&
        strstr(out, "EFR32's PA06") && strstr(out, "the other way round"));                  // the 26U: swapped, compensated
  CHECK(efr::pinsHint(0x06, 0x07, 0x06, 0x05, out, sizeof out) > 0 &&
        strstr(out, "The image sends on PA05, but this board's ESP32 listens on the EFR32's PA07") && strstr(out, "does not fit"));
  CHECK(efr::pinsHint(0x08, 0x05, 0x06, 0x05, out, sizeof out) > 0 && strstr(out, "listens on PA06") && strstr(out, "PA08"));
  CHECK(efr::pinsHint(0xFF, 0xFF, 0x06, 0x05, out, sizeof out) == 0);                      // ZIGMon radio's not known
}

// (1.3.6) what the bridge says of the traffic without changing a byte: ASH and HDLC frames counted, its log, the minutes
static void testBridgeLook() {
  printf("the bridge's look: ASH frames by kind, HDLC frames, its log, bytes per minute\n");
  {
    efr::FrameScan f;
    f.begin(true);
    // RSTACK, DATA (with a stuffed 0x7E inside), ACK, NAK, ERROR, a cancelled frame, XON/XOFF and flags alone between
    const uint8_t w[] = {0xC1, 0x02, 0x0B, 0x0A, 0x7E, 0x7E, 0x25, 0x7D, 0x5E, 0x42, 0x7E, 0x81, 0x60, 0x59, 0x7E,
                         0x11, 0xA1, 0x13, 0x85, 0x7E, 0xC2, 0x02, 0x51, 0x7E, 0x12, 0x34, 0x1A, 0x7E, 0xC0, 0x38, 0x7E};
    f.feed(w, sizeof w);
    const efr::FrameTally& t = f.tally();
    CHECK(t.frames == 6 && t.rstack == 1 && t.data == 1 && t.ack == 1 && t.nak == 1 && t.error == 1 && t.rst == 1 && t.cancelled == 1);
    efr::FrameScan g;
    g.begin(false);                       // Spinel/HDLC: frames only, 0x11/0x13 are data
    const uint8_t sp[] = {0x80, 0x02, 0x13, 0x7E, 0x81, 0x06, 0x11, 0x7E};
    g.feed(sp, sizeof sp);
    CHECK(g.tally().frames == 2 && g.tally().data == 0);
  }
  {
    std::vector<uint8_t> ring(4096);
    efr::Bridge br;
    br.begin(ring.data(), ring.size(), true);
    FakeIo io;
    const uint32_t T = 1796220000;        // a minute's start + 0
    br.now(T);
    br.refused(0xC0A80109u, efr::ADMIT_REFUSE_LIST);
    br.attach(0xC0A80114u, T, false);
    const uint8_t fr[] = {0xC1, 0x02, 0x0B, 0x0A, 0x7E};
    io.fromRadio.assign(fr, fr + sizeof fr);
    io.fromClient = {0x1A, 0xC0, 0x38, 0xBC, 0x7E};
    for (int i = 0; i < 10; i++) CHECK(br.step(io, 1000 + i));
    CHECK(br.framesFromRadio().rstack == 1 && br.framesToRadio().rst == 1);
    br.now(T + 125);                      // two minutes on
    io.fromRadio.insert(io.fromRadio.end(), 100, 0x42);
    for (int i = 0; i < 10; i++) CHECK(br.step(io, 2000 + i));
    CHECK(br.minuteAgo(0).toClient == 100 && br.minuteAgo(1).toClient == 0 && br.minuteAgo(2).toClient == 5 && br.minuteAgo(2).toRadio == 5);
    CHECK(br.minuteAgo(60).toClient == 0);
    br.flush();
    io.gone = true;
    CHECK(!br.step(io, 3000));
    CHECK(br.logCount() == 4);
    CHECK(br.logAt(0).kind == efr::EV_REFUSED && br.logAt(0).ip == 0xC0A80109u && br.logAt(0).a == efr::ADMIT_REFUSE_LIST);
    CHECK(br.logAt(1).kind == efr::EV_CONNECT && br.logAt(2).kind == efr::EV_RESET);
    CHECK(br.logAt(3).kind == efr::EV_LEAVE && br.logAt(3).a == 105 && br.logAt(3).b == 5 && br.logAt(3).atS == T + 125);
    CHECK(!strcmp(efr::bridgeEventName(efr::EV_LEAVE), "leave"));
    for (int i = 0; i < 40; i++) br.refused(1, efr::ADMIT_REFUSE_LIST);
    CHECK(br.logCount() == efr::Bridge::LOG_N && br.logAt(efr::Bridge::LOG_N - 1).kind == efr::EV_REFUSED);
  }
}

// (1.8.0) firmware.json's "radio_ti": the SLZB-06U's Z-Stack images - read for its board; the EFR32's readers skip the key;
// a mode or kind not of the TI radio refused; and the bridge counts Z-Stack MT frames by type
static std::string tiEntry(const char* mode, const char* board, const char* kind, const char* file) {
  char b[700];
  snprintf(b, sizeof b,
           "{\"mode\":\"%s\",\"kind\":\"%s\",\"target\":\"cc2652p\",\"board\":\"%s\",\"product\":\"Z-Stack %s\","
           "\"version\":\"20250321\",\"file\":\"%s\",\"size\":360448,\"sha256\":\"%s\",\"source\":\"Koenkk/Z-Stack-firmware\","
           "\"license\":\"TI Z-Stack; MIT\"%s}",
           mode, kind, board, mode, file, std::string(64, 'b').c_str(), strcmp(mode, "router") ? "" : ",\"variant\":\"\"");
  return b;
}
static void testTi() {
  printf("radio_ti: the TI radio's pinned images, and Z-Stack MT frames at the bridge\n");
  std::string list = "[" + tiEntry("coordinator", "slzb-06u", "zstack_coordinator", "CC1352P2_CC2652P_launchpad_coordinator_20250321.bin") + "," +
                     tiEntry("router", "slzb-06u", "zstack_router", "CC1352P2_CC2652P_launchpad_router_20250403.bin") + "," +
                     tiEntry("router", "slzb-06", "zstack_router", "other.bin") + "]";
  std::string m = manifest("[]");
  m.insert(m.size() - 1, ",\"radio_ti\":" + list);
  efr::ThirdParty t[4];
  char why[160] = {0};
  int n = gh::parseRadioTi(m.c_str(), m.size(), "cc2652p", "slzb-06u", t, 4, why, sizeof why);
  if (n != 2) printf("  radio_ti: %d %s\n", n, why);
  CHECK(n == 2 && !strcmp(t[0].mode, "coordinator") && !strcmp(t[1].mode, "router") && t[1].size == 360448);
  // the EFR32's readers (and every gateway before 1.8.0) skip the key: their lists and builds as before
  CHECK(gh::parseRadioThirdParty(m.c_str(), m.size(), "efr32mg26", "slzb-06mg26u", t, 4, why, sizeof why) == 0);
  gh::RadioManifest rm;
  CHECK(gh::parseRadioManifest(m.c_str(), m.size(), "efr32mg26", "slzb-06mg26u", &rm, why, sizeof why) && rm.hasBuild);
  // nothing for the EFR32's board here
  CHECK(gh::parseRadioTi(m.c_str(), m.size(), "cc2652p", "slzb-06mg26u", t, 4, why, sizeof why) == 0);
  // an EFR32 mode, or a kind that is not its mode's: refused
  std::string bad = manifest("[]");
  bad.insert(bad.size() - 1, ",\"radio_ti\":[" + tiEntry("zigbee_ncp", "slzb-06u", "zigbee_ncp", "a.bin") + "]");
  CHECK(gh::parseRadioTi(bad.c_str(), bad.size(), "cc2652p", "slzb-06u", t, 4, why, sizeof why) == -1);
  std::string kind = manifest("[]");
  kind.insert(kind.size() - 1, ",\"radio_ti\":[" + tiEntry("router", "slzb-06u", "zstack_coordinator", "a.bin") + "]");
  CHECK(gh::parseRadioTi(kind.c_str(), kind.size(), "cc2652p", "slzb-06u", t, 4, why, sizeof why) == -1 && strstr(why, "kind"));
  // (Thread) SMLIGHT's RCP: pinned with its URL (not shipped), a .hex
  std::string rcp = manifest("[]");
  std::string re = tiEntry("thread_rcp", "slzb-06u", "openthread_rcp", "ot-rcp-SLZB-06-20250325.hex");
  re.insert(re.size() - 1, ",\"url\":\"https://updates.smlight.tech/firmware/smhub/radio/essential/cc26x/ot-rcp-SLZB-06-20250325.hex\"");
  rcp.insert(rcp.size() - 1, ",\"radio_ti\":[" + re + "]");
  CHECK(gh::parseRadioTi(rcp.c_str(), rcp.size(), "cc2652p", "slzb-06u", t, 4, why, sizeof why) == 1 && !strcmp(t[0].mode, "thread_rcp") &&
        !strncmp(t[0].url, "https://updates.smlight.tech/", 29));
  std::string http = rcp;
  http.replace(http.find("https://updates"), 8, "http://");
  CHECK(gh::parseRadioTi(http.c_str(), http.size(), "cc2652p", "slzb-06u", t, 4, why, sizeof why) == -1);
  // (1.9.0) ZIGMon radio for the CC2652P: mode zigmon, kind zigmon_radio
  std::string zr = manifest("[]");
  zr.insert(zr.size() - 1, ",\"radio_ti\":[" + tiEntry("zigmon", "slzb-06u", "zigmon_radio", "zigmon-radio-cc2652p-1.1.4.bin") + "]");
  CHECK(gh::parseRadioTi(zr.c_str(), zr.size(), "cc2652p", "slzb-06u", t, 4, why, sizeof why) == 1 && !strcmp(t[0].mode, "zigmon"));
  std::string zk = manifest("[]");
  zk.insert(zk.size() - 1, ",\"radio_ti\":[" + tiEntry("zigmon", "slzb-06u", "zstack_router", "z.bin") + "]");
  CHECK(gh::parseRadioTi(zk.c_str(), zk.size(), "cc2652p", "slzb-06u", t, 4, why, sizeof why) == -1);
  // MT frames: an SRSP, an AREQ, an SREQ, one with a bad FCS, noise between
  efr::FrameScan f;
  f.begin(efr::FR_ZNP);
  const uint8_t w[] = {0x00, 0xFE, 0x02, 0x61, 0x01, 0x59, 0x06, 0x3D,          // SRSP SYS_PING (FCS 0x02^0x61^0x01^0x59^0x06)
                       0xFE, 0x01, 0x45, 0xC0, 0x09, 0x8D,                      // AREQ ZDO_STATE_CHANGE_IND
                       0x55, 0xFE, 0x00, 0x21, 0x01, 0x20,                      // SREQ SYS_PING
                       0xFE, 0x00, 0x21, 0x02, 0x00};                           // a bad FCS
  f.feed(w, sizeof w);
  const efr::FrameTally& x = f.tally();
  CHECK(x.frames == 4 && x.ack == 1 && x.data == 1 && x.other == 1 && x.error == 1);
}

int main(int argc, char** argv) {
  if (argc > 1 && !strcmp(argv[1], "--classify")) return classify();
  testTi();
  testModes();
  testDetect();
  testDecide();
  testSwitch();
  testVerifiedInstall();
  testThirdParty();
  testThirdPartyVariants();
  testImageRecord();
  testLineWatch();
  testUartLayout();
  testRingAllow();
  testPump();
  testBridgeLook();
  testRouterConsole();
  printf("\nEFR32 radio modes: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
