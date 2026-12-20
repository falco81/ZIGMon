// ZIGMon ESP32 Gateway - Ethernet over a W5500 (see core_eth.h).
#include "core_json.h"
#include "core_eth.h"

#if GW_WITH_ETH
#  include <ETH.h>
#endif

#include "core_cli.h"
#include "core_board_hw.h"
#include "core_config.h"
#include "core_ethlogic.h"
#include "core_log.h"
#include "core_net.h"
#include "core_netcfg.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"
#include "led_logic.h"

namespace gw {
namespace eth {

static uint32_t g_upSince = 0;   // (1.3.0) monoS() Ethernet got its address
static uint32_t g_drops = 0;


namespace {

bool g_started = false;
char g_err[96] = "";
#if GW_WITH_ETH
bool g_wasLink = false, g_wasUp = false;
uint32_t g_dnsAt = 0;

IPAddress toIp(const uint8_t b[4]) { return IPAddress(b[0], b[1], b[2], b[3]); }
#endif

void ipStr(const uint8_t b[4], char out[16]) { snprintf(out, 16, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]); }

void putIp(JsonObject o, const char* key, const uint8_t b[4]) {
  char t[16];
  if (netcfg::isZeroIp(b)) t[0] = 0;
  else ipStr(b, t);
  o[key] = t;
}

const char* opt(JsonObjectConst in, const char* key, size_t maxLen, const char* def, bool* bad) {
  JsonVariantConst v = in[key];
  if (v.isNull()) return def;
  const char* s = v.as<const char*>();
  if (!s || strlen(s) > maxLen) {
    *bad = true;
    return def;
  }
  return s;
}

#if GW_WITH_ETH
spi_host_device_t spiHost() {
#  if defined(CONFIG_IDF_TARGET_ESP32C3) || defined(CONFIG_IDF_TARGET_ESP32C5) || defined(CONFIG_IDF_TARGET_ESP32C6)
  return SPI2_HOST;   // the C3 / C5 / C6 have one general-purpose SPI (the W5500 then shares it)
#  else
  return SPI3_HOST;   // SPI2 (FSPI) stays the Arduino SPI's (the CC1101 of rf433)
#  endif
}

void applyAddr() {
  const Config& c = config::net().eth;
  if (!c.dhcp) {
    IPAddress d1 = c.dnsManual ? toIp(c.dns1) : toIp(c.gw);
    IPAddress d2 = c.dnsManual && !netcfg::isZeroIp(c.dns2) ? toIp(c.dns2) : IPAddress((uint32_t)0);
    ETH.config(toIp(c.ip), toIp(c.gw), toIp(c.mask), d1, d2);
  } else {
    ETH.config();   // DHCP
  }
}

// Manual DNS with DHCP: set after every lease, and checked again every 30 s (as for Wi-Fi).
void assertDns(bool log) {
  const Config& c = config::net().eth;
  if (!c.dnsManual || !c.dhcp || !ETH.hasIP()) return;
  IPAddress want = toIp(c.dns1);
  if (ETH.dnsIP(0) == want && (netcfg::isZeroIp(c.dns2) || ETH.dnsIP(1) == toIp(c.dns2))) return;
  ETH.dnsIP(0, want);
  if (!netcfg::isZeroIp(c.dns2)) ETH.dnsIP(1, toIp(c.dns2));
  if (log) LOGI("eth", "DNS %s (manual)", want.toString().c_str());
}

void start() {
  const board::Settings& s = board::settings();
  const char* why = board::ethPinsProblem(board::current(), s.eth, true, (uint8_t)led::buildTarget());
  if (why) {
    snprintf(g_err, sizeof g_err, "the W5500's pins: %s (section board, `board eth ...`)", why);
    LOGW("eth", "not started: %s", g_err);
    return;
  }
  LOGI("eth", "starting the W5500 (SCK %d, MISO %d, MOSI %d, CS %d, INT %d, RST %d)", s.eth.sck, s.eth.miso, s.eth.mosi,
       s.eth.cs, s.eth.irq, s.eth.rst);
  if (!ETH.begin(ETH_PHY_W5500, 1, s.eth.cs, s.eth.irq, s.eth.rst, spiHost(), s.eth.sck, s.eth.miso, s.eth.mosi,
                 board::current().ethMhz)) {
    snprintf(g_err, sizeof g_err, "%s", "the W5500 did not answer (its pins, or no W5500 on them)");
    LOGE("eth", "%s", g_err);
    return;
  }
  g_started = true;
  g_err[0] = 0;
  ETH.setHostname(config::net().hostname);
  applyAddr();
}

void stopEth() {
  if (!g_started) return;
  ETH.end();
  g_started = false;
  g_wasLink = g_wasUp = false;
  LOGI("eth", "stopped (priority %s)", priorityName(config::net().eth.priority));
}
#endif

}  // namespace

bool available() { return GW_WITH_ETH; }
bool started() { return g_started; }
const char* lastError() { return g_err; }

#if GW_WITH_ETH
bool linkUp() { return g_started && ETH.connected(); }
uint16_t linkMbps() { return linkUp() ? (uint16_t)ETH.linkSpeed() : 0; }
bool up() { return g_started && ETH.connected() && ETH.hasIP() && (uint32_t)ETH.localIP() != 0; }
IPAddress localIP() { return up() ? ETH.localIP() : IPAddress((uint32_t)0); }
IPAddress gatewayIP() { return up() ? ETH.gatewayIP() : IPAddress((uint32_t)0); }
IPAddress dnsIP(uint8_t n) { return up() ? ETH.dnsIP(n) : IPAddress((uint32_t)0); }
void setDefault() {
  if (up()) ETH.setDefault();
}

void begin() {
  const Config& c = config::net().eth;
  if (!usesEth(c.priority)) {
    LOGI("eth", "off (network priority: Wi-Fi only)");
    return;
  }
  start();
}

void reconfigure() {
  const Config& c = config::net().eth;
  if (!usesEth(c.priority)) { stopEth(); return; }
  if (!g_started) { start(); return; }
  ETH.setHostname(config::net().hostname);
  applyAddr();
}

void loop() {
  if (!g_started) return;
  bool link = ETH.connected();
  if (link != g_wasLink) {
    if (link) LOGI("eth", "link up, %u Mbit/s %s duplex", (unsigned)ETH.linkSpeed(), ETH.fullDuplex() ? "full" : "half");
    else LOGW("eth", "link down (cable?)");
    if (!link) g_drops++;
    g_wasLink = link;
  }
  bool now = up();
  if (now && !g_wasUp) g_upSince = monoS();
  if (now && !g_wasUp) {
    LOGI("eth", "IP %s, router %s (%s)", ETH.localIP().toString().c_str(), ETH.gatewayIP().toString().c_str(),
         config::net().eth.dhcp ? "DHCP" : "static");
    ETH.setDefault();
    assertDns(true);
    g_dnsAt = millis();
  }
  g_wasUp = now;
  if (now && millis() - g_dnsAt > 30000) {
    g_dnsAt = millis();
    assertDns(false);
  }
}
#else
bool linkUp() { return false; }
uint16_t linkMbps() { return 0; }
bool up() { return false; }
IPAddress localIP() { return IPAddress((uint32_t)0); }
IPAddress gatewayIP() { return IPAddress((uint32_t)0); }
IPAddress dnsIP(uint8_t) { return IPAddress((uint32_t)0); }
void setDefault() {}
void begin() {
  if (usesEth(config::net().eth.priority)) {
    snprintf(g_err, sizeof g_err, "%s", "this build has no Ethernet (Arduino core 3.x with the W5500 driver is needed)");
    LOGW("eth", "%s", g_err);
  }
}
void reconfigure() {}
void loop() {}
#endif

String ip() { return up() ? localIP().toString() : String(""); }

uint32_t upForS() { return up() && g_upSince ? monoS() - g_upSince : 0; }
uint32_t dropsSinceBoot() { return g_drops; }

void statusJson(JsonObject o) {
  o["started"] = g_started;
  o["link"] = linkUp();
  o["connected"] = up();
#if GW_WITH_ETH
  if (g_started) o["mac"] = ETH.macAddress();
  if (linkUp()) {
    o["speed"] = (uint32_t)ETH.linkSpeed();
    o["full_duplex"] = ETH.fullDuplex();
  }
  if (up()) {
    o["ip"] = ETH.localIP().toString();
    o["mask"] = ETH.subnetMask().toString();
    o["gw"] = ETH.gatewayIP().toString();
    o["dns1"] = ETH.dnsIP(0).toString();
    o["dns2"] = (uint32_t)ETH.dnsIP(1) ? ETH.dnsIP(1).toString() : String("");
  }
#endif
  if (g_err[0]) o["error"] = g_err;
}

void settingsGet(JsonObject o) {
  const Config& c = config::net().eth;
  o["priority"] = priorityName(c.priority);
  o["mode"] = c.dhcp ? "dhcp" : "static";
  putIp(o, "ip", c.ip);
  putIp(o, "mask", c.mask);
  putIp(o, "gw", c.gw);
  o["dns_mode"] = c.dnsManual ? "manual" : "auto";
  putIp(o, "dns1", c.dns1);
  putIp(o, "dns2", c.dns2);
}

void netJson(JsonObject o) {
  o["available"] = available();
  o["board"] = board::current().ethernet;   // the board has a W5500 of its own
  const board::Settings& b = board::settings();
  o["pins_set"] = b.eth.cs >= 0 && b.eth.sck >= 0 && b.eth.miso >= 0 && b.eth.mosi >= 0;
  settingsGet(o["settings"].to<JsonObject>());
  statusJson(o["status"].to<JsonObject>());
  JsonArray pr = o["priorities"].to<JsonArray>();
  for (uint8_t i = 0; i < N_PRIORITIES; i++) pr.add(priorityName(i));
  // (1.3.0) a hint, never a change: a board made for Ethernet (the SLZB) on eth_first whose cable has held for an
  // hour without a drop may as well switch Wi-Fi off (eth_only: the BLE scan gets the radio to itself)
  o["up_for"] = upForS();
  o["drops"] = dropsSinceBoot();
  o["eth_only_hint"] = board::current().ethernet && config::net().eth.priority == P_ETH_FIRST && upForS() >= 3600 && !dropsSinceBoot();
}

int settingsSet(JsonObjectConst in, const char* source, String& err) {
  NetConfig& cur = config::net();
  const Config& c = cur.eth;
  char ip[16], mask[16], gwS[16], d1[16], d2[16];
  ipStr(c.ip, ip);
  ipStr(c.mask, mask);
  ipStr(c.gw, gwS);
  ipStr(c.dns1, d1);
  ipStr(c.dns2, d2);
  bool bad = false;
  const char* prio = opt(in, "priority", 12, priorityName(c.priority), &bad);
  netcfg::AddrInput ai;
  ai.mode = opt(in, "mode", 8, c.dhcp ? "dhcp" : "static", &bad);
  ai.ip = opt(in, "ip", 15, ip, &bad);
  ai.mask = opt(in, "mask", 15, mask, &bad);
  ai.gw = opt(in, "gw", 15, gwS, &bad);
  ai.dnsMode = opt(in, "dns_mode", 8, c.dnsManual ? "manual" : "auto", &bad);
  ai.dns1 = opt(in, "dns1", 15, d1, &bad);
  ai.dns2 = opt(in, "dns2", 15, d2, &bad);
  if (bad) { err = "a field has the wrong type or is too long"; return 400; }
  Config next;
  const char* e = validate(prio, ai, next);
  if (e) { err = e; return 400; }
  if (usesEth(next.priority) && !available()) {
    err = "priority: this build has no Ethernet";
    return 400;
  }
  if (net::pending()) {
    err = String("a network change is being tried: wait ") + net::pendingLeft() + " s";
    return 409;
  }
  if (same(next, c)) return 0;
  NetConfig n = cur;
  n.eth = next;
  if (!net::safeApply(n, source, err)) return 409;
  LOGI("eth", "settings changed (%s): %s, %s", source, priorityName(next.priority), next.dhcp ? "DHCP" : "static");
  return 0;
}

void command(int argc, char** argv) {
  const char* sub = argc >= 2 ? argv[1] : "";
  if (argc >= 2 && strcmp(sub, "pins") == 0) {
    // `eth pins ...` = `board eth ...`
    char* a[8];
    int n = 0;
    a[n++] = (char*)"board";
    a[n++] = (char*)"eth";
    for (int i = 2; i < argc && n < 8; i++) a[n++] = argv[i];
    board::command(n, a);
    return;
  }
  Guard g;
  if (argc == 1) {
    const Config& c = config::net().eth;
    cli::out().printf("priority  %s%s\n", priorityName(c.priority), available() ? "" : "  (this build has no Ethernet)");
    if (!g_started) {
      cli::out().printf("ethernet  not running%s%s\n", g_err[0] ? ": " : "", g_err);
    } else if (up()) {
      cli::out().printf("ethernet  IP %s  mask %s  router %s  DNS %s  (%s)\n", localIP().toString().c_str(),
#if GW_WITH_ETH
                    ETH.subnetMask().toString().c_str(),
#else
                    "",
#endif
                    gatewayIP().toString().c_str(), dnsIP(0).toString().c_str(), c.dhcp ? "DHCP" : "static");
    } else {
      cli::out().printf("ethernet  %s\n", linkUp() ? "link up, waiting for an address" : "no link (cable?)");
    }
    cli::out().printf("active    %s\n", net::activeName());
    return;
  }
  JsonDocument d(jsonAlloc());   // (1.3.0, RAM) PSRAM
  if (strcmp(sub, "priority") == 0 && argc == 3) d["priority"] = argv[2];
  else if (strcmp(sub, "dhcp") == 0 && argc == 2) d["mode"] = "dhcp";
  else if (strcmp(sub, "static") == 0 && argc >= 5 && argc <= 7) {
    d["mode"] = "static";
    d["ip"] = argv[2];
    d["mask"] = argv[3];
    d["gw"] = argv[4];
    if (argc >= 6) {
      d["dns_mode"] = "manual";
      d["dns1"] = argv[5];
      d["dns2"] = argc == 7 ? argv[6] : "";
    }
  } else if (strcmp(sub, "dns") == 0 && argc >= 3 && argc <= 4) {
    if (strcmp(argv[2], "auto") == 0) d["dns_mode"] = "auto";
    else {
      d["dns_mode"] = "manual";
      d["dns1"] = argv[2];
      d["dns2"] = argc == 4 ? argv[3] : "";
    }
  } else {
    cli::out().println("eth | eth priority wifi|eth_first|eth_only | eth dhcp | eth static <ip> <mask> <gw> [dns1] [dns2] |");
    cli::out().println("  eth dns auto|<dns1> [dns2] | eth pins <sck> <miso> <mosi> <cs> [int] [rst]");
    return;
  }
  String err;
  int st = settingsSet(d.as<JsonObjectConst>(), "CLI", err);
  if (st) cli::out().println(err);
  else if (net::pending())
    cli::out().printf("trying it: back to the previous settings in %lu s unless the gateway has an address\n",
                  (unsigned long)netcfg::SafeApply::TIMEOUT_S);
  else cli::out().println("saved");
}

}  // namespace eth
}  // namespace gw
