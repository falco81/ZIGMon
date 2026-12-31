// ZIGMon ESP32 Gateway - the serial CLI.
#include "core_cli.h"

#include <ArduinoJson.h>
#include <WiFi.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "core_auth.h"
#include "core_board_hw.h"
#include "core_bootcrumb.h"
#include "core_eth.h"
#include "core_cert.h"
#include "core_cliline.h"
#include "core_config.h"
#include "core_console.h"
#include "core_coredump.h"
#include "core_datafs.h"
#include "core_ghupdate.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_net.h"
#include "core_netcfg.h"
#include "core_nettest.h"
#include "core_ota.h"
#include "core_pairing.h"
#include "core_registry.h"
#include "core_settings.h"
#include "core_wifimode.h"
#include "core_signal.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"
#if GW_IS_LINUX
#  include "linux_platform.h"
#endif

namespace gw {
namespace cli {

static LineEditor g_ed;
static const char* PROMPT = "zgw> ";

enum class Mode : uint8_t { Normal, Password1, Password2, Secret };
static Mode g_mode = Mode::Normal;
static char g_pw1[GW_PASSWORD_MAX + 2];
static uint32_t g_factoryArmed = 0;  // monoS() when `factory-reset` was typed
static bool g_promptShown = false;
static char g_secretPrompt[48];
static SecretFn g_secretFn = nullptr;
static void* g_secretCtx = nullptr;
static bool g_waitTest = false;      // a `net test` result is to be printed when it is in
static uint32_t g_testSeq = 0;
// (web console, PROTOCOL.md 11.12) Where a command's output goes: the serial port, or - while a line from the web
// console runs (webStep, in this same loop task) - that command's capture.
static Print* g_out = &Serial;
static Print& O() { return *g_out; }
Print& out() { return *g_out; }
static bool g_web = false;         // run() is running a web console line
static bool g_webWait = false;     // ... and it started a network test: its answer waits for the result
static uint32_t g_webSeq = 0;

static void out(const char* s, size_t n, void*) { Serial.write((const uint8_t*)s, n); }

static const char* promptText() {
  switch (g_mode) {
    case Mode::Password1: return "New admin password: ";
    case Mode::Password2: return "Repeat it: ";
    case Mode::Secret: return g_secretPrompt;
    default: return PROMPT;
  }
}

static void prompt() {
  O().print(promptText());
  g_promptShown = true;
}

// After a log line from another task: put the prompt and the typed text back.
static void afterLog() {
  if (!g_promptShown) return;
  g_ed.redraw(promptText());
}

static bool g_webAsked = false;    // ... and it asked for a secret typed (refused: no one types over the web)

void askSecret(const char* p, SecretFn fn, void* ctx) {
  // (web console) a line from the web never takes the serial prompt over: what the serial console is doing (maybe
  // typing a password) stays as it was, and the web is told the command is interactive
  if (g_web) {
    g_webAsked = true;
    return;
  }
  copyStr(g_secretPrompt, sizeof g_secretPrompt, p);
  g_secretFn = fn;
  g_secretCtx = ctx;
  g_mode = Mode::Secret;
  g_ed.setPasswordMode(true);
}

struct Cmd {
  const char* name;
  const char* usage;
  const char* help;
};

static const Cmd kCmds[] = {
    {"help", "help [cmd]", "every command, one line each"},
    {"status", "status [json]", "firmware, uptime, Wi-Fi, time, pairing, modules (json: one line, for ZIGMon's USB set-up)"},
    {"name", "name [\"<name>\"]", "the name shown in ZIGMon (1-40 characters)"},
    {"wifi", "wifi scan | set <ssid> [password] | forget | static <ip> <mask> <gw> [dns] | dhcp | mode [off|client|sniffer]",
     "Wi-Fi: quote an SSID with spaces, e.g. wifi set \"My Home\" secret"},
    {"hostname", "hostname <name>", "mDNS name (<name>.local); default zigmon-gw-xxxxxx"},
    {"net", "net | net dns auto|<dns1> [dns2] | net ntp <s1> [s2] [s3] | net ntp interval <min> | net ntp sync | "
            "net tz <POSIX>|<Area/City>|list | net fmt 24h|12h [dmy|mdy|ymd] | net txpower auto|<dBm> | "
            "net powersave on|off | net redirect on|off | net test dns <host> | net test tcp <host> <port> | "
            "net test https <url> | net test ntp | net ping [ip]",
     "network and time settings, and network tests (see `net` for the current values)"},
    {"eth", "eth | eth priority wifi|eth_first|eth_only | eth dhcp | eth static <ip> <mask> <gw> [dns1] [dns2] | "
            "eth dns auto|<dns1> [dns2] | eth pins <sck> <miso> <mosi> <cs> [int] [rst]",
     "Ethernet (W5500): its state, the network priority, its address and DNS (tried first, as for Wi-Fi)"},
    {"board", "board | board radio reset|run | board rj45 on|off | board link <gpio|-1> | board eth <pins...>",
     "the board profile and its hardware: the radio chip, the RJ45 and link LEDs, the W5500's pins"},
    {"mem", "mem", "internal RAM and PSRAM: free, largest block, lowest since boot; task stacks"},
    {"password", "password", "set the web UI's admin password (asked twice, never echoed)"},
    {"webinit", "webinit", "re-open the first-run password page for 10 minutes"},
    {"fingerprint", "fingerprint", "the HTTPS certificate's SHA-256 (compare it in ZIGMon)"},
    {"pair", "pair", "show a 6-digit pairing code for ZIGMon (10 minutes, single use)"},
    {"unpair", "unpair", "forget ZIGMon"},
    {"time", "time [unix]", "show the clock (UTC and local), or set it (Unix seconds, UTC)"},
    {"modules", "modules", "each module, on or off, its version and its entities (<module> on|off switches one)"},
    {"log", "log [error|warn|info|debug]", "show or set the log level; prints the recent log"},
    {"identify", "identify [s] | identify off", "blink its LEDs fast for s seconds (1-240, default 10), silent mode or not"},
    {"fw", "fw | fw rollback | fw boot-other | fw mark-valid | fw github [on|off|url <u>|check|install [downgrade]]",
     "firmware: the running and the other partition, an update in progress; boot the other one; "
     "confirm a new firmware on trial (else it goes back after 120 s); updates from GitHub (off by default)"},
    {"datafs", "datafs | datafs on erase | datafs off",
     "the data partition (1.3.0, off by default): the persistent log, events kept for ZIGMon; switching it on ERASES it"},
    {"coredump", "coredump | coredump clear", "the core dump of the last crash: task, cause, backtrace"},
    {"boot", "boot | boot normal", "where the last start stopped (a hang or a crash), rescue mode; `boot normal` leaves it"},
    {"reboot", "reboot", "restart the gateway"},
    {"factory-reset", "factory-reset", "erase everything (asked twice: factory-reset, then factory-reset YES)"},
};

static void printUptime(Print& p, uint32_t s) {
  p.printf("%lud %02lu:%02lu:%02lu", (unsigned long)(s / 86400), (unsigned long)(s / 3600 % 24),
           (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
}

// A module's help, and its switch (1.1.0).
static void moduleHelp(Module* m) {
  if (m->enabled()) m->cliHelp(O());
  else O().printf("%s is switched off\n", m->name());
  String sw = String(m->id()) + (m->cliOwnsOnOff() ? " enable|disable" : " on|off");
  O().printf("%-42s switch the module on or off\n", sw.c_str());
}

static void cmdHelp(int argc, char** argv) {
  if (argc >= 2) {
    for (const auto& c : kCmds)
      if (strcmp(c.name, argv[1]) == 0) {
        O().printf("  %s\n      %s\n", c.usage, c.help);
        return;
      }
    Module* m = registry::find(argv[1]);
    if (m) { moduleHelp(m); return; }
    O().printf("no such command: %s\n", argv[1]);
    return;
  }
  O().println("Commands (help <cmd> for details):");
  for (const auto& c : kCmds) O().printf("  %-14s %s\n", c.name, c.help);
  for (size_t i = 0; i < registry::count(); i++) {
    Module* m = registry::at(i);
    O().printf("  %-14s %s module%s (help %s)\n", m->id(), m->name(), m->enabled() ? "" : ", off", m->id());
  }
}

static void cmdStatus() {
  NetConfig& n = config::net();
  O().printf("ZIGMon Gateway %s  (%s, board %s, id %s, %s)\n", GW_FW_VERSION, chipModel(), board::key(),
                gatewayId(), havePsram() ? "PSRAM" : "no PSRAM");
  O().print("  uptime    ");
  printUptime(O(), millis() / 1000);
  mem::Stats ms = mem::stats();
  O().printf("   internal RAM %lu KB free (largest %lu KB)%s\n", (unsigned long)(ms.intFree / 1024),
                (unsigned long)(ms.intLargest / 1024), mem::warning()[0] ? "  [low: see `mem`]" : "");
  if (eth::started() || eth::usesEth(n.eth.priority))
    O().printf("  ethernet  %s  (priority %s)\n",
                  eth::up() ? (String("IP ") + eth::ip()).c_str() : eth::linkUp() ? "link up, no address yet" :
                  eth::started() ? "no link" : "not running (eth)", eth::priorityName(n.eth.priority));
  if (!n.ssid[0]) O().println("  wifi      not configured (wifi set <ssid> <password>)");
  else if (net::wifiOff()) O().printf("  wifi      \"%s\"  radio off (Wi-Fi mode off; back: wifi mode client)\n", n.ssid);
  else if (net::radioState() == wifimode::R_SNIFF_HOP) O().printf("  wifi      \"%s\"  the sniffer has the radio (wifi mode client: back)\n", n.ssid);
  else if (net::wifiConnected())
    O().printf("  wifi      \"%s\"  IP %s  RSSI %d dBm  %s\n", n.ssid, net::ip().c_str(), net::rssi(),
                  n.dhcp ? "DHCP" : "static");
  else O().printf("  wifi      \"%s\"  not connected\n", n.ssid);
  O().printf("  web UI    https://%s.local/  (password %s)\n", n.hostname,
                auth::passwordSet() ? "set" : "NOT SET: run `password`");
  uint32_t t = nowUnix();
  if (clockSet()) {
    time_t tt = (time_t)t;
    struct tm tm;
    gmtime_r(&tt, &tm);
    O().printf("  time      %s local, %04d-%02d-%02d %02d:%02d:%02d UTC (%lu)\n", net::formatLocal(t).c_str(),
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, (unsigned long)t);
  } else {
    O().println("  time      not set (NTP, ZIGMon or `time <unix>` will set it)");
  }
  if (config::paired()) O().printf("  ZIGMon    paired with \"%s\"\n", config::zigmonName());
  else O().println("  ZIGMon    not paired (pair)");
  if (bootcrumb::summary()[0]) O().printf("  boot      %s\n", bootcrumb::summary());
  O().print("  modules  ");
  for (size_t i = 0; i < registry::count(); i++)
    O().printf(" %s %s%s", registry::at(i)->id(), registry::at(i)->version(), registry::at(i)->enabled() ? "" : " (off)");
  O().println();
}

// (1.7.3) The same, as one line of JSON for ZIGMon's USB set-up (`status json`): never a password or a key.
static void ip4(JsonObject o, const char* k, const uint8_t* a) {
  char b[16];
  snprintf(b, sizeof b, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
  o[k] = b;
}
static void cmdStatusJson() {
  NetConfig& n = config::net();
  JsonDocument d(jsonAlloc());
  d["fw"] = GW_FW_VERSION;
  d["chip"] = chipModel();
  d["board"] = board::key();
  d["id"] = gatewayId();
  d["name"] = n.name;
  d["hostname"] = n.hostname;
  d["uptime"] = (uint32_t)(millis() / 1000);
  d["ip"] = net::ip();
  d["password"] = auth::passwordSet();
  d["paired"] = config::paired();
  if (config::paired()) d["zigmon"] = config::zigmonName();
  d["pending"] = net::pending();
  d["fingerprint"] = cert::fingerprint();
  if (bootcrumb::summary()[0]) bootcrumb::toJson(d["boot"].to<JsonObject>());   // (Pico) a start that stopped, rescue mode
  JsonObject w = d["wifi"].to<JsonObject>();
  w["ssid"] = n.ssid;
  w["connected"] = net::wifiConnected();
  w["off"] = net::wifiOff();
  if (net::wifiConnected()) w["rssi"] = net::rssi();
  w["dhcp"] = n.dhcp;
  ip4(w, "ip", n.ip);
  ip4(w, "mask", n.mask);
  ip4(w, "gw", n.gw);
  w["dns_manual"] = n.dnsManual;
  ip4(w, "dns1", n.dns);
  JsonObject e = d["eth"].to<JsonObject>();
  e["used"] = eth::started() || eth::usesEth(n.eth.priority);
  e["up"] = eth::up();
  e["link"] = eth::linkUp();
  e["address"] = eth::ip();
  e["priority"] = eth::priorityName(n.eth.priority);
  e["dhcp"] = n.eth.dhcp;
  ip4(e, "ip", n.eth.ip);
  ip4(e, "mask", n.eth.mask);
  ip4(e, "gw", n.eth.gw);
  e["dns_manual"] = n.eth.dnsManual;
  ip4(e, "dns1", n.eth.dns1);
  O().print("STATUS-JSON ");
  serializeJson(d, O());
  O().println();
}

// (1.7.3) The name shown in ZIGMon, as on System > Names.
static void cmdName(int argc, char** argv) {
  NetConfig& n = config::net();
  if (argc == 1) { O().printf("name \"%s\"\n", n.name); return; }
  if (argc != 2 || !argv[1][0] || !isCleanText(argv[1], 40)) {
    O().println("name: 1 to 40 printable characters, in quotes when it has spaces");
    return;
  }
  // saveNet() writes the whole network record: during a trial it would make the settings being tried the saved ones, and
  // a revert (RAM back to the previous ones, "NVS still holds these") would then leave them for the next start
  if (net::pending()) { O().println("a network change is being tried: wait"); return; }
  copyStr(n.name, sizeof n.name, argv[1]);
  config::saveNet();
  LOGI("sys", "name set to \"%s\" on the serial console", n.name);
  O().printf("name \"%s\"\n", n.name);
}

static void safe(const NetConfig& next, const char* what) {
  String err;
  if (!net::safeApply(next, "CLI", err)) { O().println(err); return; }
  if (net::pending()) O().printf("%s; trying it: back to the previous settings in %lu s unless connected\n", what,
                                    (unsigned long)netcfg::SafeApply::TIMEOUT_S);
  else O().printf("%s; saved, connecting\n", what);
}

static void cmdWifi(int argc, char** argv) {
  NetConfig& n = config::net();
  const char* sub = argc >= 2 ? argv[1] : "";
  if (strcmp(sub, "scan") == 0) {
    O().println("scanning...");
    JsonDocument d(jsonAlloc());
    JsonArray arr = d.to<JsonArray>();
    net::scanBlocking(arr);
    if (arr.size() == 0) O().println("  no networks found");
    for (JsonObject o : arr)
      O().printf("  %4d dBm  ch %2d  %s  %s\n", (int)(o["rssi"] | 0), (int)(o["ch"] | 0),
                    (o["secure"] | false) ? "WPA " : "open", (const char*)(o["ssid"] | ""));
    return;
  }
  if (strcmp(sub, "mode") == 0) {
    // (1.3.0) the Wi-Fi mode (core_wifimode.h). `wifi mode client` is always the way back from Off.
    Guard g;
    if (argc == 2) {
      JsonDocument d(jsonAlloc());
      settings::wifiModeJson(d.to<JsonObject>());
      O().printf("  mode %s, radio %s\n", (const char*)(d["mode"] | ""), (const char*)(d["radio"] | ""));
      if (!(d["off_ok"] | false)) O().printf("  off: %s\n", (const char*)(d["off_why"] | ""));
      if (!(d["sniffer_ok"] | false)) O().printf("  sniffer: %s\n", (const char*)(d["sniffer_why"] | ""));
      return;
    }
    String err;
    int st = settings::wifiModeSet(argv[2], "CLI", err);
    if (st) O().printf("refused: %s\n", err.c_str());
    else O().printf("Wi-Fi mode %s%s\n", argv[2], net::pending() ? " (tried: kept once the gateway has an address)" : "");
    return;
  }
  Guard g;
  NetConfig next = n;
  if (strcmp(sub, "set") == 0 && (argc == 3 || argc == 4)) {
    const char* ssid = argv[2];
    const char* pass = argc == 4 ? argv[3] : "";
    if (!*ssid || strlen(ssid) > 32) { O().println("SSID: 1 to 32 bytes"); return; }
    size_t pl = strlen(pass);
    if (pl > 63 || (pl && pl < 8)) { O().println("a WPA password has 8 to 63 characters"); return; }
    copyStr(next.ssid, sizeof next.ssid, ssid);
    copyStr(next.pass, sizeof next.pass, pass);
    secureZero(argv[argc - 1], strlen(argv[argc - 1]));
    char what[80];
    snprintf(what, sizeof what, "Wi-Fi \"%s\" (password %s)", next.ssid, pl ? "set" : "none");
    safe(next, what);
  } else if (strcmp(sub, "forget") == 0) {
    if (net::pending()) { O().println("a network change is being tried: wait"); return; }
    n.ssid[0] = 0;
    secureZero(n.pass, sizeof n.pass);
    config::saveNet();
    net::apply();
    O().println("Wi-Fi forgotten");
  } else if (strcmp(sub, "static") == 0 && (argc == 5 || argc == 6)) {
    netcfg::AddrInput ai{"static", argv[2], argv[3], argv[4], argc == 6 ? "manual" : (n.dnsManual ? "manual" : "auto"),
                         argc == 6 ? argv[5] : "", ""};
    char d1[16], d2[16];
    if (argc == 5 && n.dnsManual) {
      snprintf(d1, sizeof d1, "%u.%u.%u.%u", n.dns[0], n.dns[1], n.dns[2], n.dns[3]);
      snprintf(d2, sizeof d2, "%u.%u.%u.%u", n.dns2[0], n.dns2[1], n.dns2[2], n.dns2[3]);
      ai.dns1 = d1;
      ai.dns2 = d2;
    }
    netcfg::AddrSettings a;
    const char* e = netcfg::validateAddr(ai, a);
    if (e) { O().println(e); return; }
    next.dhcp = false;
    memcpy(next.ip, a.ip, 4);
    memcpy(next.mask, a.mask, 4);
    memcpy(next.gw, a.gw, 4);
    next.dnsManual = a.dnsManual;
    memcpy(next.dns, a.dns1, 4);
    memcpy(next.dns2, a.dns2, 4);
    safe(next, "static IP");
  } else if (strcmp(sub, "dhcp") == 0) {
    next.dhcp = true;
    safe(next, "DHCP");
  } else {
    O().println("usage: wifi scan | set <ssid> [password] | forget | static <ip> <mask> <gw> [dns] | dhcp");
  }
}

static void cmdHostname(int argc, char** argv) {
  NetConfig& n = config::net();
  if (argc < 2) { O().printf("%s.local\n", n.hostname); return; }
  if (net::pending()) { O().println("a network change is being tried: wait"); return; }
  if (!isHostLabel(argv[1])) { O().println("a-z, 0-9 and -, up to 32 characters"); return; }
  bool nameWasHost = strcmp(n.name, n.hostname) == 0;
  copyStr(n.hostname, sizeof n.hostname, argv[1]);
  if (nameWasHost) copyStr(n.name, sizeof n.name, argv[1]);
  config::saveNet();
  net::restartMdns();
  WiFi.setHostname(n.hostname);  // DHCP hostname: from the next connection
  O().printf("hostname %s (https://%s.local/)\n", n.hostname, n.hostname);
}

// ---- (1.0.2) net, mem ------------------------------------------------------------------------

static void netShow() {
  JsonDocument d(jsonAlloc());
  settings::netGet(d["n"].to<JsonObject>());
  settings::timeGet(d["t"].to<JsonObject>());
  JsonObject st = d["n"]["status"], s = d["n"]["settings"], t = d["t"]["settings"], p = d["n"]["pending"];
  if (st["connected"] | false)
    O().printf("  now       IP %s  mask %s  router %s\n            DNS %s %s  RSSI %d dBm  ch %d  BSSID %s\n",
                  (const char*)(st["ip"] | ""), (const char*)(st["mask"] | ""), (const char*)(st["gw"] | ""),
                  (const char*)(st["dns1"] | ""), (const char*)(st["dns2"] | ""), (int)(st["rssi"] | 0),
                  (int)(st["channel"] | 0), (const char*)(st["bssid"] | ""));
  else O().println("  now       not connected");
  if (p["active"] | false) O().printf("  PENDING   a change is being tried: reverted in %u s unless connected\n", (unsigned)(p["left"] | 0));
  O().printf("  address   %s", (const char*)(s["mode"] | ""));
  if (strcmp(s["mode"] | "", "static") == 0)
    O().printf(" %s / %s, router %s", (const char*)(s["ip"] | ""), (const char*)(s["mask"] | ""), (const char*)(s["gw"] | ""));
  O().printf("\n  DNS       %s", (const char*)(s["dns_mode"] | ""));
  if (strcmp(s["dns_mode"] | "", "manual") == 0) O().printf(" %s %s", (const char*)(s["dns1"] | ""), (const char*)(s["dns2"] | ""));
  O().printf("\n  hostname  %s.local   TX power %s   power save %s%s   redirect :80 %s\n", (const char*)(s["hostname"] | ""),
                (const char*)(s["tx_power"] | ""), (s["power_save"] | true) ? "on" : "off",
                (d["n"]["sleep_forced"] | false) ? " (on while BLE runs)" : "", (s["http_redirect"] | true) ? "on" : "off");
  O().printf("  NTP       %s %s %s, every %u min; last sync %s\n", (const char*)(t["ntp"][0] | ""),
                (const char*)(t["ntp"][1] | ""), (const char*)(t["ntp"][2] | ""), (unsigned)(t["ntp_interval"] | 0),
                (d["t"]["last_sync"] | 0u) ? net::formatLocal(d["t"]["last_sync"] | 0u).c_str() : "none since boot");
  O().printf("  zone      %s %s%s%s\n  format    %s, %s   now %s\n", (const char*)(t["tz"] | ""),
                *(t["tz_name"] | "") ? "(" : "", (const char*)(t["tz_name"] | ""), *(t["tz_name"] | "") ? ")" : "",
                (t["h12"] | false) ? "12 h" : "24 h", (const char*)(t["date"] | ""), (const char*)(d["t"]["local"] | ""));
}

static void netApply(JsonDocument& in, bool time) {
  String err;
  int st = time ? settings::timeSet(in.as<JsonObjectConst>(), "CLI", err) : settings::netSet(in.as<JsonObjectConst>(), "CLI", err);
  if (st) { O().println(err); return; }
  if (!time && net::pending())
    O().printf("trying it: back to the previous settings in %lu s unless connected\n", (unsigned long)net::pendingLeft());
  else O().println("saved");
}

static void netTestStart(const char* kind, const char* host, const char* port, const char* url) {
  String err;
  if (!nettest::start(kind, host, port, url, "CLI", err)) { O().println(err); return; }
  O().println("running... (the result follows)");
  if (g_web) {   // the web console's answer waits for it (within its time limit)
    g_webWait = true;
    g_webSeq = nettest::seq();
    return;
  }
  g_testSeq = nettest::seq();
  g_waitTest = true;
}

static void cmdNet(int argc, char** argv) {
  const char* sub = argc >= 2 ? argv[1] : "";
  JsonDocument in(jsonAlloc());
  if (!*sub) { Guard g; netShow(); return; }
  if (strcmp(sub, "test") == 0 && argc >= 3) {
    const char* k = argv[2];
    if (strcmp(k, "dns") == 0) netTestStart("dns", argc >= 4 ? argv[3] : "", "", "");
    else if (strcmp(k, "tcp") == 0 && argc == 5) netTestStart("tcp", argv[3], argv[4], "");
    else if (strcmp(k, "https") == 0) netTestStart("https", "", "", argc >= 4 ? argv[3] : "");
    else if (strcmp(k, "ntp") == 0) netTestStart("ntp", "", "", "");
    else if (strcmp(k, "last") == 0) nettest::print(O());
    else O().println("usage: net test dns <host> | tcp <host> <port> | https <url> | ntp | last");
    return;
  }
  if (strcmp(sub, "ping") == 0) { netTestStart("ping", argc >= 3 ? argv[2] : "", "", ""); return; }
  Guard g;
  if (strcmp(sub, "dns") == 0 && argc >= 3) {
    if (strcmp(argv[2], "auto") == 0) in["dns_mode"] = "auto";
    else {
      in["dns_mode"] = "manual";
      in["dns1"] = argv[2];
      in["dns2"] = argc >= 4 ? argv[3] : "";
    }
    netApply(in, false);
  } else if (strcmp(sub, "ntp") == 0 && argc >= 3) {
    if (strcmp(argv[2], "sync") == 0) { netTestStart("ntp", "", "", ""); return; }
    if (strcmp(argv[2], "interval") == 0 && argc == 4) {
      uint32_t m;
      if (!parseU32(argv[3], &m)) { O().println("minutes: 5 to 1440"); return; }
      in["ntp_interval"] = m;
    } else {
      JsonArray a = in["ntp"].to<JsonArray>();
      for (int i = 2; i < argc && i < 5; i++) a.add(argv[i]);
      if (argc > 5) { O().println("at most 3 servers"); return; }
    }
    netApply(in, true);
  } else if (strcmp(sub, "tz") == 0 && argc >= 3) {
    if (strcmp(argv[2], "list") == 0) {
      size_t n = 0;
      const netcfg::TzPreset* z = netcfg::tzPresets(&n);
      for (size_t i = 0; i < n; i++) O().printf("  %-22s %s\n", z[i].name, z[i].tz);
      return;
    }
    in["tz"] = argv[2];
    netApply(in, true);
  } else if (strcmp(sub, "fmt") == 0 && argc >= 3) {
    for (int i = 2; i < argc; i++) {
      if (strcmp(argv[i], "12h") == 0) in["h12"] = true;
      else if (strcmp(argv[i], "24h") == 0) in["h12"] = false;
      else in["date"] = argv[i];
    }
    netApply(in, true);
  } else if (strcmp(sub, "txpower") == 0 && argc == 3) {
    in["tx_power"] = argv[2];
    netApply(in, false);
  } else if ((strcmp(sub, "powersave") == 0 || strcmp(sub, "redirect") == 0) && argc == 3 &&
             (strcmp(argv[2], "on") == 0 || strcmp(argv[2], "off") == 0)) {
    in[sub[0] == 'p' ? "power_save" : "http_redirect"] = strcmp(argv[2], "on") == 0;
    netApply(in, false);
  } else {
    O().println("usage: net | net dns auto|<dns1> [dns2] | net ntp <s1> [s2] [s3] | net ntp interval <min> | net ntp sync");
    O().println("       net tz <POSIX>|<Area/City>|list | net fmt 24h|12h [dmy|mdy|ymd] | net txpower auto|<dBm>");
    O().println("       net powersave on|off | net redirect on|off");
    O().println("       net test dns <host> | net test tcp <host> <port> | net test https <url> | net test ntp | net ping [ip]");
  }
}

static void cmdMem() {
  O().println("Memory:");
  mem::print(O());
}

static void cmdTime(int argc, char** argv) {
  if (argc >= 2) {
    uint32_t t;
    if (!parseU32(argv[1], &t) || t < GW_CLOCK_VALID_FROM) { O().println("usage: time <unix seconds, UTC>"); return; }
    setClock(t, "the CLI");
  }
  if (!clockSet()) { O().println("not set"); return; }
  time_t tt = (time_t)nowUnix();
  struct tm tm;
  gmtime_r(&tt, &tm);
  O().printf("%lu  %04d-%02d-%02d %02d:%02d:%02d UTC  =  %s %s\n", (unsigned long)tt, tm.tm_year + 1900,
                tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, net::formatLocal((uint32_t)tt).c_str(),
                config::timeCfg().tz);
}

static void cmdModules() {
  JsonDocument d(jsonAlloc());
  registry::describe(d.to<JsonObject>());
  for (JsonObject m : d["modules"].as<JsonArray>()) {
    O().printf("%s %s - %s%s\n", (const char*)(m["id"] | ""), (const char*)(m["version"] | ""),
                  (const char*)(m["name"] | ""), (m["enabled"] | true) ? "" : "  [off]");
    JsonArray ents = m["entities"].as<JsonArray>();
    if (ents.size() == 0) O().println((m["enabled"] | true) ? "  (no entities)" : "  (switched off: `<id> on`)");
    for (JsonObject e : ents) {
      O().printf("  %-28s %-8s %s  [", (const char*)(e["id"] | ""), (const char*)(e["type"] | ""),
                    (const char*)(e["name"] | ""));
      bool first = true;
      JsonArray acts = e["actions"].as<JsonArray>();   // a named array: no temporary to dangle
      for (JsonVariant a : acts) {
        O().printf(first ? "%s" : " %s", a.as<const char*>());
        first = false;
      }
      O().println("]");
    }
    // (PROTOCOL.md 5.4) its items switched off on the gateway: not described, only named here
    JsonArray off = m["off"].as<JsonArray>();
    for (JsonVariant x : off) O().printf("  %-28s switched off (not described to ZIGMon)\n", x.as<const char*>());
  }
}

static void logLine(const char* line, void*) { O().println(line); }

static void cmdLog(int argc, char** argv) {
  if (argc >= 2) {
    log::Level l;
    if (!log::parseLevel(argv[1], &l)) { O().println("usage: log [error|warn|info|debug]"); return; }
    log::setLevel(l);
    config::setLogLevel(l);
  }
  O().printf("log level %s; recent lines:\n", log::levelName(log::level()));
  log::tail(logLine, nullptr, 30);
}

// (1.0.3) fw | fw rollback | fw mark-valid (PROTOCOL.md 10)
static void cmdFw(int argc, char** argv) {
  String err;
  if (argc == 1) {
    ota::printStatus(O());
  } else if (argc == 2 && strcmp(argv[1], "rollback") == 0) {
    if (ota::rollback("the CLI", err)) O().println(err);
    else O().println("rebooting into the other partition (it is on trial: confirmed or reverted)");
  } else if (argc == 2 && strcmp(argv[1], "boot-other") == 0) {   // (1.3.0)
    if (ota::bootOther("the CLI", err)) O().println(err);
    else O().println("restarting into the other firmware");
  } else if (argc == 2 && strcmp(argv[1], "mark-valid") == 0) {
    if (ota::markValid("the CLI", err)) O().println(err);
    else O().printf("firmware %s confirmed: it stays\n", GW_FW_VERSION);
  } else if (argc >= 2 && strcmp(argv[1], "github") == 0) {
    ghupdate::cliCommand(argc, argv);   // (1.1.0) updates from GitHub
  } else {
    O().println("usage: fw | fw rollback | fw mark-valid | fw github ...");
  }
}

static void cmdPair() {
  String err;
  if (!pairing::start(err)) { O().println(err); return; }
  O().println();
  O().printf("  Pairing code:  %s   (valid 10 minutes, single use)\n", pairing::code());
  O().printf("  Fingerprint:   %s\n", cert::fingerprintPretty().c_str());
  O().printf("  Address:       %s  or  %s.local\n", net::ip().c_str(), config::net().hostname);
  O().println("  In ZIGMon: Settings > Devices > ESP32 gateways > Add.");
  O().println();
}

static void cmdFactoryReset(int argc, char** argv) {
  if (g_web) {
    // the web console asked for the typed confirmation and the admin password (api_console.cpp): erased after
    // the answer has gone out
    O().println("Erasing everything and rebooting...");
    LOGW("sys", "factory reset requested from the web console");
    defer(Deferred::FactoryReset, 1500);
    return;
  }
  uint32_t now = monoS();
  if (argc >= 2 && strcmp(argv[1], "YES") == 0) {
    if (g_factoryArmed && now - g_factoryArmed <= GW_FACTORY_CONFIRM_S) {
      O().println("Erasing everything and rebooting...");
      O().flush();
      config::factoryReset();
      return;
    }
    O().println("type `factory-reset` first, then `factory-reset YES` within 30 s");
    return;
  }
  g_factoryArmed = now;
  O().println("This erases Wi-Fi, the admin password, the ZIGMon pairing, every module's");
  O().println("settings (all locks and keys) and the certificate. To confirm, type within 30 s:");
  O().println("  factory-reset YES");
}

static void run(char* line) {
  char* argv[GW_CLI_MAX_ARGS];
  int argc = tokenize(line, argv, GW_CLI_MAX_ARGS);
  if (argc == -1) { O().println("unterminated quote"); return; }
  if (argc == -2) { O().println("too many arguments"); return; }
  if (argc == 0) return;
  const char* c = argv[0];
  if (strcmp(c, "help") == 0 || strcmp(c, "?") == 0) { Guard g; cmdHelp(argc, argv); }
  else if (strcmp(c, "status") == 0 && argc == 2 && strcmp(argv[1], "json") == 0) { Guard g; cmdStatusJson(); }
  else if (strcmp(c, "status") == 0) { Guard g; cmdStatus(); }
  else if (strcmp(c, "name") == 0) { Guard g; cmdName(argc, argv); }
  else if (strcmp(c, "wifi") == 0) cmdWifi(argc, argv);
  else if (strcmp(c, "hostname") == 0) { Guard g; cmdHostname(argc, argv); }
  else if (strcmp(c, "net") == 0) cmdNet(argc, argv);
  else if (strcmp(c, "eth") == 0) eth::command(argc, argv);
  else if (strcmp(c, "board") == 0) board::command(argc, argv);
#if GW_IS_LINUX
  else if (strcmp(c, "mem") == 0) gwLinuxMemText(O());   // (Pi) Linux's memory, not the ESP's heaps
#else
  else if (strcmp(c, "mem") == 0) cmdMem();
#endif
  else if (g_web && (strcmp(c, "password") == 0 || strcmp(c, "webinit") == 0)) {
    // never over the web (core_console.cpp refuses them before they get here)
    O().println(console::classify(argc, argv).refuse);
  } else if (strcmp(c, "password") == 0) {
    g_mode = Mode::Password1;
    g_ed.setPasswordMode(true);
    O().println("Set the web UI's admin password (8-64 characters). Ctrl-C cancels.");
  } else if (strcmp(c, "webinit") == 0) {
    Guard g;
    if (auth::passwordSet())
      O().println("a password is set; `password` changes it. The first-run page is only for a new gateway.");
    else {
      auth::openFirstRun();
      O().printf("open https://%s.local/ (or https://%s/) within 10 minutes\n", config::net().hostname,
                    net::ip().c_str());
    }
  } else if (strcmp(c, "fingerprint") == 0) {
    O().printf("SHA-256 %s\n        %s\n", cert::fingerprint(), cert::fingerprintPretty().c_str());
  } else if (strcmp(c, "pair") == 0) { Guard g; cmdPair(); }
  else if (strcmp(c, "unpair") == 0) {
    Guard g;
    if (!config::paired()) O().println("not paired");
    else { pairing::unpair("CLI"); O().println("ZIGMon forgotten"); }
  } else if (strcmp(c, "time") == 0) { Guard g; cmdTime(argc, argv); }
  else if (strcmp(c, "modules") == 0) { Guard g; cmdModules(); }
  else if (strcmp(c, "log") == 0) cmdLog(argc, argv);
  else if (strcmp(c, "identify") == 0) {
    uint32_t s = 10;
    const bool off = argc == 2 && (strcmp(argv[1], "off") == 0 || strcmp(argv[1], "0") == 0);   // (1.7.3)
    if (!off && (argc > 2 || (argc == 2 && (!parseU32(argv[1], &s) || s < 1 || s > signal::IDENTIFY_MAX_S)))) {
      O().println("usage: identify [seconds 1-240] | identify off");
    } else {
      Guard g;
      String err;
      if (off) { signal::identify(0, "CLI", err); O().println("identify stopped"); }
      else if (signal::identify(s, "CLI", err)) O().printf("blinking for %lu s (identify off stops it)\n", (unsigned long)s);
      else O().println(err);
    }
  } else if (strcmp(c, "fw") == 0) {
    cmdFw(argc, argv);
  } else if (strcmp(c, "datafs") == 0) {    // (1.3.0)
    Guard g;
    String err;
    if (argc == 3 && strcmp(argv[1], "on") == 0) {
      if (datafs::setEnabled(true, argv[2], "the CLI", err)) O().println(err);
      else O().printf("formatting %s: its contents are erased\n", datafs::label());
    } else if (argc == 2 && strcmp(argv[1], "off") == 0) {
      datafs::setEnabled(false, nullptr, "the CLI", err);
      O().println("not used any more");
    } else if (argc == 1) {
      JsonDocument d(jsonAlloc());   // (1.3.0, RAM) PSRAM
      datafs::toJson(d.to<JsonObject>());
      serializeJsonPretty(d, O());
      O().println();
    } else {
      O().println("datafs | datafs on erase | datafs off");
    }
  } else if (strcmp(c, "boot") == 0) {
    bootcrumb::command(argc, argv, O());
  } else if (strcmp(c, "coredump") == 0) {  // (1.3.0)
    String err;
    if (argc == 2 && strcmp(argv[1], "clear") == 0) {
      if (coredump::erase(err)) O().println(err);
      else O().println("cleared");
    } else {
      JsonDocument d(jsonAlloc());   // (1.3.0, RAM) PSRAM
      coredump::toJson(d.to<JsonObject>());
      serializeJsonPretty(d, O());
      O().println();
    }
  } else if (strcmp(c, "reboot") == 0) {
#if GW_IS_LINUX
    gwLinuxNextRestart(LinuxRestart::Reboot);   // (Pi) the whole Raspberry Pi
#endif
    if (g_web) {   // the web console's answer goes out first
      O().println("rebooting: the gateway is back in 10-20 s");
      defer(Deferred::Reboot, 1500);
    } else {
      O().println("rebooting");
      O().flush();
      delay(100);
      ESP.restart();
    }
  }
  else if (strcmp(c, "factory-reset") == 0) cmdFactoryReset(argc, argv);
  else {
    Module* m = registry::find(c);
    if (m) {
      Guard g;
      // (1.1.0) the module switch, PROTOCOL.md 11.1: "<id> on|off" (or enable|disable)
      const char* w = argc >= 2 ? argv[1] : "";
      bool sw = strcmp(w, "enable") == 0 || strcmp(w, "disable") == 0 ||
                (!m->cliOwnsOnOff() && (strcmp(w, "on") == 0 || strcmp(w, "off") == 0));
      if (sw && argc == 2) {
        bool on = strcmp(w, "on") == 0 || strcmp(w, "enable") == 0;
        bool reboot = false;
        String err;
        if (registry::setEnabled(m, on, "CLI", &reboot, err)) O().println(err);
        else if (reboot) O().printf("%s switched %s: restarting to apply it\n", m->id(), on ? "on" : "off");
        else O().printf("%s is %s\n", m->id(), on ? "on" : "off");
      } else if (!m->enabled() && !m->ownsSwitch() && argc >= 2) {
        O().printf("%s is switched off: `%s %s` switches it on\n", m->id(), m->id(), m->cliOwnsOnOff() ? "enable" : "on");
      } else if (argc < 2 || !m->cliCommand(O(), argc, argv)) {
        moduleHelp(m);
      }
    } else {
      O().printf("unknown command: %s (help lists them)\n", c);
    }
  }
}

static void onPasswordLine(const char* pw) {
  if (g_mode == Mode::Password1) {
    String err;
    if (strlen(pw) < GW_PASSWORD_MIN || strlen(pw) > GW_PASSWORD_MAX) {
      O().println("8 to 64 characters, please. Cancelled.");
      g_mode = Mode::Normal;
      g_ed.setPasswordMode(false);
      return;
    }
    copyStr(g_pw1, sizeof g_pw1, pw);
    g_mode = Mode::Password2;
    return;
  }
  bool same = ctStrEqual(pw, strlen(pw), g_pw1, strlen(g_pw1));
  g_mode = Mode::Normal;
  g_ed.setPasswordMode(false);
  if (!same) {
    O().println("they differ; nothing changed");
  } else {
    O().println("deriving the key (PBKDF2, 10000 rounds)...");
    String err;
    Guard g;
    if (auth::setPassword(g_pw1, err)) O().println("admin password set; all web sessions logged out");
    else O().println(err);
  }
  secureZero(g_pw1, sizeof g_pw1);
}

// ---- (web console, PROTOCOL.md 11.12) one line from the web UI, run here in the loop task -------------------------
// Nothing of it exists while the console is not used: the HTTPS task allocates a job per command (PSRAM, the
// hand-off in core_console.cpp), this task runs it like a typed line - so it never runs alongside a serial command -
// and the job is freed right after. A serial prompt that waits for typed input (`password`, a module's askSecret)
// does not hold a web line back: the line runs between the typed characters and leaves the prompt as it was (1.3.2
// held it back, so a prompt left open on the serial port made every web command fail after 10 s).
namespace {

// The capture's Print: what a web console command prints. Dropped once the answer went out.
class CapPrint : public Print {
 public:
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* b, size_t n) override {
    console::print((const char*)b, n);
    return n;
  }
};
CapPrint g_capPrint;

// Why the last web console command did not run (never the line), for the answer and the System page.
char g_lastFail[200];
uint32_t g_lastFailAt = 0;   // monoS(), 0: none since the start
TaskHandle_t g_loopTask = nullptr;

// Called from loop(): runs a queued web console line, or finishes one that waits for a network test.
void webStep() {
  if (!console::pending()) return;   // the console unused: one pointer read per loop, nothing else
  uint32_t tag = 0;
  bool ab = false;
  if (console::Job* w = console::waiting(&tag, &ab)) {
    if (!ab && nettest::seq() == tag) return;   // the test is still running
    if (!ab) {
      g_out = &g_capPrint;
      nettest::print(O());
      g_out = &Serial;
    }
    console::finish(w, false);
    return;
  }
  char line[GW_CLI_LINE_MAX + 1];
  console::Job* j = console::take(line, sizeof line);
  if (!j) return;   // running (it is this task's: never here) or done
  g_web = true;
  g_webWait = false;
  g_webAsked = false;
  g_out = &g_capPrint;
  run(line);
  bool asked = g_webAsked;
  if (asked) O().println("this command asks for a secret typed on the serial console: it cannot run over the web");
  g_out = &Serial;
  g_web = false;
  g_webAsked = false;
  secureZero(line, sizeof line);
  bool wait = g_webWait;
  g_webWait = false;
  if (wait) console::waitFor(j, g_webSeq, asked);
  else console::finish(j, asked);
}

// The loop task's scheduler state, when it did not take a line: blocked (a lock, a delay, a driver), or ready but
// given no CPU time (a task of higher priority on its core), or running (a long computation).
const char* loopTaskState() {
  if (!g_loopTask) return nullptr;
  switch (eTaskGetState(g_loopTask)) {
    case eRunning: return "it was running";
    case eReady: return "it was ready but got no CPU time: a task of higher priority on its core kept it out";
    case eBlocked: return "it was blocked (waiting for a lock, a delay or a driver)";
    case eSuspended: return "it was suspended";
    default: return nullptr;
  }
}

}  // namespace

int webRun(const char* line, uint32_t limitMs, WebOut& o) {
  console::Why why;
  o.error = nullptr;
  int st = console::submit(line, limitMs, o.cap, &o.timedOut, &o.asked, &why);
  if (st != 503) return st;
  console::failText(why, limitMs, why.fail == console::Fail::LoopLate ? loopTaskState() : nullptr, g_lastFail,
                    sizeof g_lastFail);
  g_lastFailAt = monoS();
  o.error = g_lastFail;
  return st;
}

void webStatus(JsonObject o) {
  bool prompt = g_mode != Mode::Normal;   // a byte read from the HTTPS task: a moment's staleness is harmless
  o["state"] = console::pending() ? "running" : prompt ? "serial_prompt" : "ready";
  o["serial_prompt"] = prompt;
  if (g_lastFailAt) {
    o["last_error"] = (const char*)g_lastFail;
    o["last_error_ago_s"] = monoS() - g_lastFailAt;
  }
}

void commandsJson(JsonArray a) {
  for (const auto& c : kCmds) a.add(c.name);
  for (size_t i = 0; i < registry::count(); i++) a.add(registry::at(i)->id());
}

void begin() {
  g_loopTask = xTaskGetCurrentTaskHandle();   // (web console) setup() runs in the loop task
  g_ed.setOutput(out, nullptr);
  size_t n = 0;
  const SecretRule* r = registry::secretRules(&n);
  g_ed.setRules(r, n);
  log::setPrintedHook(afterLog);
  O().println();
  O().println("ZIGMon Gateway CLI - type `help`.");
  prompt();
}

void loop() {
  webStep();   // (web console) a line from the web UI, between the serial port's lines
  int budget = 128;  // bytes per loop() call, so a paste can't starve the rest
  while (Serial.available() > 0 && budget-- > 0) {
    int ch = Serial.read();
    if (ch < 0) break;
    if (g_mode != Mode::Normal && (ch == 0x03)) {  // Ctrl-C cancels the password prompt
      g_mode = Mode::Normal;
      g_ed.setPasswordMode(false);
      g_ed.wipe();
      secureZero(g_pw1, sizeof g_pw1);
      g_secretFn = nullptr;
      O().println("^C cancelled");
      prompt();
      continue;
    }
    if (!g_ed.feed((uint8_t)ch)) continue;
    g_promptShown = false;
    if (g_ed.overflowed()) {
      O().printf("line too long (max %d characters)\n", GW_CLI_LINE_MAX);
      g_ed.wipe();
      prompt();
      continue;
    }
    char line[GW_CLI_LINE_MAX + 1];
    memcpy(line, g_ed.line(), g_ed.length() + 1);
    if (g_mode == Mode::Secret) {
      SecretFn fn = g_secretFn;
      void* ctx = g_secretCtx;
      g_mode = Mode::Normal;
      g_ed.setPasswordMode(false);
      g_secretFn = nullptr;
      if (fn) {
        Guard g;
        fn(line, ctx);
      }
    } else if (g_mode != Mode::Normal) {
      onPasswordLine(line);
      g_ed.wipe();
    } else {
      run(line);
    }
    secureZero(line, sizeof line);
    // Anything typed after a secret-bearing command must not linger in the editor.
    g_ed.wipe();
    prompt();
  }
  if (g_factoryArmed && monoS() - g_factoryArmed > GW_FACTORY_CONFIRM_S) g_factoryArmed = 0;
  if (g_waitTest && nettest::seq() != g_testSeq) {
    g_waitTest = false;
    O().print("\r");
    nettest::print(O());
    prompt();
  }
}

}  // namespace cli
}  // namespace gw
