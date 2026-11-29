// ZIGMon ESP32 Gateway - the serial CLI.
#include "core_cli.h"

#include <ArduinoJson.h>
#include <WiFi.h>

#include "core_auth.h"
#include "core_board_hw.h"
#include "core_eth.h"
#include "core_cert.h"
#include "core_cliline.h"
#include "core_config.h"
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
  Serial.print(promptText());
  g_promptShown = true;
}

// After a log line from another task: put the prompt and the typed text back.
static void afterLog() {
  if (!g_promptShown) return;
  g_ed.redraw(promptText());
}

void askSecret(const char* p, SecretFn fn, void* ctx) {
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
    {"status", "status", "firmware, uptime, Wi-Fi, time, pairing, modules"},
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
    {"identify", "identify [s]", "blink the status LED white/cyan for s seconds (1-120, default 10)"},
    {"fw", "fw | fw rollback | fw boot-other | fw mark-valid | fw github [on|off|url <u>|check|install [downgrade]]",
     "firmware: the running and the other partition, an update in progress; boot the other one; "
     "confirm a new firmware on trial (else it goes back after 120 s); updates from GitHub (off by default)"},
    {"datafs", "datafs | datafs on erase | datafs off",
     "the data partition (1.3.0, off by default): the persistent log, events kept for ZIGMon; switching it on ERASES it"},
    {"coredump", "coredump | coredump clear", "the core dump of the last crash: task, cause, backtrace"},
    {"reboot", "reboot", "restart the gateway"},
    {"factory-reset", "factory-reset", "erase everything (asked twice: factory-reset, then factory-reset YES)"},
};

static void printUptime(Print& p, uint32_t s) {
  p.printf("%lud %02lu:%02lu:%02lu", (unsigned long)(s / 86400), (unsigned long)(s / 3600 % 24),
           (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
}

// A module's help, and its switch (1.1.0).
static void moduleHelp(Module* m) {
  if (m->enabled()) m->cliHelp(Serial);
  else Serial.printf("%s is switched off\n", m->name());
  String sw = String(m->id()) + (m->cliOwnsOnOff() ? " enable|disable" : " on|off");
  Serial.printf("%-42s switch the module on or off\n", sw.c_str());
}

static void cmdHelp(int argc, char** argv) {
  if (argc >= 2) {
    for (const auto& c : kCmds)
      if (strcmp(c.name, argv[1]) == 0) {
        Serial.printf("  %s\n      %s\n", c.usage, c.help);
        return;
      }
    Module* m = registry::find(argv[1]);
    if (m) { moduleHelp(m); return; }
    Serial.printf("no such command: %s\n", argv[1]);
    return;
  }
  Serial.println("Commands (help <cmd> for details):");
  for (const auto& c : kCmds) Serial.printf("  %-14s %s\n", c.name, c.help);
  for (size_t i = 0; i < registry::count(); i++) {
    Module* m = registry::at(i);
    Serial.printf("  %-14s %s module%s (help %s)\n", m->id(), m->name(), m->enabled() ? "" : ", off", m->id());
  }
}

static void cmdStatus() {
  NetConfig& n = config::net();
  Serial.printf("ZIGMon Gateway %s  (%s, board %s, id %s, %s)\n", GW_FW_VERSION, chipModel(), board::key(),
                gatewayId(), havePsram() ? "PSRAM" : "no PSRAM");
  Serial.print("  uptime    ");
  printUptime(Serial, millis() / 1000);
  mem::Stats ms = mem::stats();
  Serial.printf("   internal RAM %lu KB free (largest %lu KB)%s\n", (unsigned long)(ms.intFree / 1024),
                (unsigned long)(ms.intLargest / 1024), mem::warning()[0] ? "  [low: see `mem`]" : "");
  if (eth::started() || eth::usesEth(n.eth.priority))
    Serial.printf("  ethernet  %s  (priority %s)\n",
                  eth::up() ? (String("IP ") + eth::ip()).c_str() : eth::linkUp() ? "link up, no address yet" :
                  eth::started() ? "no link" : "not running (eth)", eth::priorityName(n.eth.priority));
  if (!n.ssid[0]) Serial.println("  wifi      not configured (wifi set <ssid> <password>)");
  else if (net::wifiOff()) Serial.printf("  wifi      \"%s\"  radio off (Wi-Fi mode off; back: wifi mode client)\n", n.ssid);
  else if (net::radioState() == wifimode::R_SNIFF_HOP) Serial.printf("  wifi      \"%s\"  the sniffer has the radio (wifi mode client: back)\n", n.ssid);
  else if (net::wifiConnected())
    Serial.printf("  wifi      \"%s\"  IP %s  RSSI %d dBm  %s\n", n.ssid, net::ip().c_str(), net::rssi(),
                  n.dhcp ? "DHCP" : "static");
  else Serial.printf("  wifi      \"%s\"  not connected\n", n.ssid);
  Serial.printf("  web UI    https://%s.local/  (password %s)\n", n.hostname,
                auth::passwordSet() ? "set" : "NOT SET: run `password`");
  uint32_t t = nowUnix();
  if (clockSet()) {
    time_t tt = (time_t)t;
    struct tm tm;
    gmtime_r(&tt, &tm);
    Serial.printf("  time      %s local, %04d-%02d-%02d %02d:%02d:%02d UTC (%lu)\n", net::formatLocal(t).c_str(),
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, (unsigned long)t);
  } else {
    Serial.println("  time      not set (NTP, ZIGMon or `time <unix>` will set it)");
  }
  if (config::paired()) Serial.printf("  ZIGMon    paired with \"%s\"\n", config::zigmonName());
  else Serial.println("  ZIGMon    not paired (pair)");
  Serial.print("  modules  ");
  for (size_t i = 0; i < registry::count(); i++)
    Serial.printf(" %s %s%s", registry::at(i)->id(), registry::at(i)->version(), registry::at(i)->enabled() ? "" : " (off)");
  Serial.println();
}

static void safe(const NetConfig& next, const char* what) {
  String err;
  if (!net::safeApply(next, "CLI", err)) { Serial.println(err); return; }
  if (net::pending()) Serial.printf("%s; trying it: back to the previous settings in %lu s unless connected\n", what,
                                    (unsigned long)netcfg::SafeApply::TIMEOUT_S);
  else Serial.printf("%s; saved, connecting\n", what);
}

static void cmdWifi(int argc, char** argv) {
  NetConfig& n = config::net();
  const char* sub = argc >= 2 ? argv[1] : "";
  if (strcmp(sub, "scan") == 0) {
    Serial.println("scanning...");
    JsonDocument d(jsonAlloc());
    JsonArray arr = d.to<JsonArray>();
    net::scanBlocking(arr);
    if (arr.size() == 0) Serial.println("  no networks found");
    for (JsonObject o : arr)
      Serial.printf("  %4d dBm  ch %2d  %s  %s\n", (int)(o["rssi"] | 0), (int)(o["ch"] | 0),
                    (o["secure"] | false) ? "WPA " : "open", (const char*)(o["ssid"] | ""));
    return;
  }
  if (strcmp(sub, "mode") == 0) {
    // (1.3.0) the Wi-Fi mode (core_wifimode.h). `wifi mode client` is always the way back from Off.
    Guard g;
    if (argc == 2) {
      JsonDocument d(jsonAlloc());
      settings::wifiModeJson(d.to<JsonObject>());
      Serial.printf("  mode %s, radio %s\n", (const char*)(d["mode"] | ""), (const char*)(d["radio"] | ""));
      if (!(d["off_ok"] | false)) Serial.printf("  off: %s\n", (const char*)(d["off_why"] | ""));
      if (!(d["sniffer_ok"] | false)) Serial.printf("  sniffer: %s\n", (const char*)(d["sniffer_why"] | ""));
      return;
    }
    String err;
    int st = settings::wifiModeSet(argv[2], "CLI", err);
    if (st) Serial.printf("refused: %s\n", err.c_str());
    else Serial.printf("Wi-Fi mode %s%s\n", argv[2], net::pending() ? " (tried: kept once the gateway has an address)" : "");
    return;
  }
  Guard g;
  NetConfig next = n;
  if (strcmp(sub, "set") == 0 && (argc == 3 || argc == 4)) {
    const char* ssid = argv[2];
    const char* pass = argc == 4 ? argv[3] : "";
    if (!*ssid || strlen(ssid) > 32) { Serial.println("SSID: 1 to 32 bytes"); return; }
    size_t pl = strlen(pass);
    if (pl > 63 || (pl && pl < 8)) { Serial.println("a WPA password has 8 to 63 characters"); return; }
    copyStr(next.ssid, sizeof next.ssid, ssid);
    copyStr(next.pass, sizeof next.pass, pass);
    secureZero(argv[argc - 1], strlen(argv[argc - 1]));
    char what[80];
    snprintf(what, sizeof what, "Wi-Fi \"%s\" (password %s)", next.ssid, pl ? "set" : "none");
    safe(next, what);
  } else if (strcmp(sub, "forget") == 0) {
    if (net::pending()) { Serial.println("a network change is being tried: wait"); return; }
    n.ssid[0] = 0;
    secureZero(n.pass, sizeof n.pass);
    config::saveNet();
    net::apply();
    Serial.println("Wi-Fi forgotten");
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
    if (e) { Serial.println(e); return; }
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
    Serial.println("usage: wifi scan | set <ssid> [password] | forget | static <ip> <mask> <gw> [dns] | dhcp");
  }
}

static void cmdHostname(int argc, char** argv) {
  NetConfig& n = config::net();
  if (argc < 2) { Serial.printf("%s.local\n", n.hostname); return; }
  if (net::pending()) { Serial.println("a network change is being tried: wait"); return; }
  if (!isHostLabel(argv[1])) { Serial.println("a-z, 0-9 and -, up to 32 characters"); return; }
  bool nameWasHost = strcmp(n.name, n.hostname) == 0;
  copyStr(n.hostname, sizeof n.hostname, argv[1]);
  if (nameWasHost) copyStr(n.name, sizeof n.name, argv[1]);
  config::saveNet();
  net::restartMdns();
  WiFi.setHostname(n.hostname);  // DHCP hostname: from the next connection
  Serial.printf("hostname %s (https://%s.local/)\n", n.hostname, n.hostname);
}

// ---- (1.0.2) net, mem ------------------------------------------------------------------------

static void netShow() {
  JsonDocument d(jsonAlloc());
  settings::netGet(d["n"].to<JsonObject>());
  settings::timeGet(d["t"].to<JsonObject>());
  JsonObject st = d["n"]["status"], s = d["n"]["settings"], t = d["t"]["settings"], p = d["n"]["pending"];
  if (st["connected"] | false)
    Serial.printf("  now       IP %s  mask %s  router %s\n            DNS %s %s  RSSI %d dBm  ch %d  BSSID %s\n",
                  (const char*)(st["ip"] | ""), (const char*)(st["mask"] | ""), (const char*)(st["gw"] | ""),
                  (const char*)(st["dns1"] | ""), (const char*)(st["dns2"] | ""), (int)(st["rssi"] | 0),
                  (int)(st["channel"] | 0), (const char*)(st["bssid"] | ""));
  else Serial.println("  now       not connected");
  if (p["active"] | false) Serial.printf("  PENDING   a change is being tried: reverted in %u s unless connected\n", (unsigned)(p["left"] | 0));
  Serial.printf("  address   %s", (const char*)(s["mode"] | ""));
  if (strcmp(s["mode"] | "", "static") == 0)
    Serial.printf(" %s / %s, router %s", (const char*)(s["ip"] | ""), (const char*)(s["mask"] | ""), (const char*)(s["gw"] | ""));
  Serial.printf("\n  DNS       %s", (const char*)(s["dns_mode"] | ""));
  if (strcmp(s["dns_mode"] | "", "manual") == 0) Serial.printf(" %s %s", (const char*)(s["dns1"] | ""), (const char*)(s["dns2"] | ""));
  Serial.printf("\n  hostname  %s.local   TX power %s   power save %s%s   redirect :80 %s\n", (const char*)(s["hostname"] | ""),
                (const char*)(s["tx_power"] | ""), (s["power_save"] | true) ? "on" : "off",
                (d["n"]["sleep_forced"] | false) ? " (on while BLE runs)" : "", (s["http_redirect"] | true) ? "on" : "off");
  Serial.printf("  NTP       %s %s %s, every %u min; last sync %s\n", (const char*)(t["ntp"][0] | ""),
                (const char*)(t["ntp"][1] | ""), (const char*)(t["ntp"][2] | ""), (unsigned)(t["ntp_interval"] | 0),
                (d["t"]["last_sync"] | 0u) ? net::formatLocal(d["t"]["last_sync"] | 0u).c_str() : "none since boot");
  Serial.printf("  zone      %s %s%s%s\n  format    %s, %s   now %s\n", (const char*)(t["tz"] | ""),
                *(t["tz_name"] | "") ? "(" : "", (const char*)(t["tz_name"] | ""), *(t["tz_name"] | "") ? ")" : "",
                (t["h12"] | false) ? "12 h" : "24 h", (const char*)(t["date"] | ""), (const char*)(d["t"]["local"] | ""));
}

static void netApply(JsonDocument& in, bool time) {
  String err;
  int st = time ? settings::timeSet(in.as<JsonObjectConst>(), "CLI", err) : settings::netSet(in.as<JsonObjectConst>(), "CLI", err);
  if (st) { Serial.println(err); return; }
  if (!time && net::pending())
    Serial.printf("trying it: back to the previous settings in %lu s unless connected\n", (unsigned long)net::pendingLeft());
  else Serial.println("saved");
}

static void netTestStart(const char* kind, const char* host, const char* port, const char* url) {
  String err;
  if (!nettest::start(kind, host, port, url, "CLI", err)) { Serial.println(err); return; }
  Serial.println("running... (the result follows)");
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
    else if (strcmp(k, "last") == 0) nettest::print(Serial);
    else Serial.println("usage: net test dns <host> | tcp <host> <port> | https <url> | ntp | last");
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
      if (!parseU32(argv[3], &m)) { Serial.println("minutes: 5 to 1440"); return; }
      in["ntp_interval"] = m;
    } else {
      JsonArray a = in["ntp"].to<JsonArray>();
      for (int i = 2; i < argc && i < 5; i++) a.add(argv[i]);
      if (argc > 5) { Serial.println("at most 3 servers"); return; }
    }
    netApply(in, true);
  } else if (strcmp(sub, "tz") == 0 && argc >= 3) {
    if (strcmp(argv[2], "list") == 0) {
      size_t n = 0;
      const netcfg::TzPreset* z = netcfg::tzPresets(&n);
      for (size_t i = 0; i < n; i++) Serial.printf("  %-22s %s\n", z[i].name, z[i].tz);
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
    Serial.println("usage: net | net dns auto|<dns1> [dns2] | net ntp <s1> [s2] [s3] | net ntp interval <min> | net ntp sync");
    Serial.println("       net tz <POSIX>|<Area/City>|list | net fmt 24h|12h [dmy|mdy|ymd] | net txpower auto|<dBm>");
    Serial.println("       net powersave on|off | net redirect on|off");
    Serial.println("       net test dns <host> | net test tcp <host> <port> | net test https <url> | net test ntp | net ping [ip]");
  }
}

static void cmdMem() {
  Serial.println("Memory:");
  mem::print(Serial);
}

static void cmdTime(int argc, char** argv) {
  if (argc >= 2) {
    uint32_t t;
    if (!parseU32(argv[1], &t) || t < GW_CLOCK_VALID_FROM) { Serial.println("usage: time <unix seconds, UTC>"); return; }
    setClock(t, "the CLI");
  }
  if (!clockSet()) { Serial.println("not set"); return; }
  time_t tt = (time_t)nowUnix();
  struct tm tm;
  gmtime_r(&tt, &tm);
  Serial.printf("%lu  %04d-%02d-%02d %02d:%02d:%02d UTC  =  %s %s\n", (unsigned long)tt, tm.tm_year + 1900,
                tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, net::formatLocal((uint32_t)tt).c_str(),
                config::timeCfg().tz);
}

static void cmdModules() {
  JsonDocument d(jsonAlloc());
  registry::describe(d.to<JsonObject>());
  for (JsonObject m : d["modules"].as<JsonArray>()) {
    Serial.printf("%s %s - %s%s\n", (const char*)(m["id"] | ""), (const char*)(m["version"] | ""),
                  (const char*)(m["name"] | ""), (m["enabled"] | true) ? "" : "  [off]");
    JsonArray ents = m["entities"].as<JsonArray>();
    if (ents.size() == 0) Serial.println((m["enabled"] | true) ? "  (no entities)" : "  (switched off: `<id> on`)");
    for (JsonObject e : ents) {
      Serial.printf("  %-28s %-8s %s  [", (const char*)(e["id"] | ""), (const char*)(e["type"] | ""),
                    (const char*)(e["name"] | ""));
      bool first = true;
      JsonArray acts = e["actions"].as<JsonArray>();   // a named array: no temporary to dangle
      for (JsonVariant a : acts) {
        Serial.printf(first ? "%s" : " %s", a.as<const char*>());
        first = false;
      }
      Serial.println("]");
    }
  }
}

static void logLine(const char* line, void*) { Serial.println(line); }

static void cmdLog(int argc, char** argv) {
  if (argc >= 2) {
    log::Level l;
    if (!log::parseLevel(argv[1], &l)) { Serial.println("usage: log [error|warn|info|debug]"); return; }
    log::setLevel(l);
    config::setLogLevel(l);
  }
  Serial.printf("log level %s; recent lines:\n", log::levelName(log::level()));
  log::tail(logLine, nullptr, 30);
}

// (1.0.3) fw | fw rollback | fw mark-valid (PROTOCOL.md 10)
static void cmdFw(int argc, char** argv) {
  String err;
  if (argc == 1) {
    ota::printStatus(Serial);
  } else if (argc == 2 && strcmp(argv[1], "rollback") == 0) {
    if (ota::rollback("the CLI", err)) Serial.println(err);
    else Serial.println("rebooting into the other partition (it is on trial: confirmed or reverted)");
  } else if (argc == 2 && strcmp(argv[1], "boot-other") == 0) {   // (1.3.0)
    if (ota::bootOther("the CLI", err)) Serial.println(err);
    else Serial.println("restarting into the other firmware");
  } else if (argc == 2 && strcmp(argv[1], "mark-valid") == 0) {
    if (ota::markValid("the CLI", err)) Serial.println(err);
    else Serial.printf("firmware %s confirmed: it stays\n", GW_FW_VERSION);
  } else if (argc >= 2 && strcmp(argv[1], "github") == 0) {
    ghupdate::cliCommand(argc, argv);   // (1.1.0) updates from GitHub
  } else {
    Serial.println("usage: fw | fw rollback | fw mark-valid | fw github ...");
  }
}

static void cmdPair() {
  String err;
  if (!pairing::start(err)) { Serial.println(err); return; }
  Serial.println();
  Serial.printf("  Pairing code:  %s   (valid 10 minutes, single use)\n", pairing::code());
  Serial.printf("  Fingerprint:   %s\n", cert::fingerprintPretty().c_str());
  Serial.printf("  Address:       %s  or  %s.local\n", net::ip().c_str(), config::net().hostname);
  Serial.println("  In ZIGMon: Settings > Devices > ESP32 gateways > Add.");
  Serial.println();
}

static void cmdFactoryReset(int argc, char** argv) {
  uint32_t now = monoS();
  if (argc >= 2 && strcmp(argv[1], "YES") == 0) {
    if (g_factoryArmed && now - g_factoryArmed <= GW_FACTORY_CONFIRM_S) {
      Serial.println("Erasing everything and rebooting...");
      Serial.flush();
      config::factoryReset();
      return;
    }
    Serial.println("type `factory-reset` first, then `factory-reset YES` within 30 s");
    return;
  }
  g_factoryArmed = now;
  Serial.println("This erases Wi-Fi, the admin password, the ZIGMon pairing, every module's");
  Serial.println("settings (all locks and keys) and the certificate. To confirm, type within 30 s:");
  Serial.println("  factory-reset YES");
}

static void run(char* line) {
  char* argv[GW_CLI_MAX_ARGS];
  int argc = tokenize(line, argv, GW_CLI_MAX_ARGS);
  if (argc == -1) { Serial.println("unterminated quote"); return; }
  if (argc == -2) { Serial.println("too many arguments"); return; }
  if (argc == 0) return;
  const char* c = argv[0];
  if (strcmp(c, "help") == 0 || strcmp(c, "?") == 0) { Guard g; cmdHelp(argc, argv); }
  else if (strcmp(c, "status") == 0) { Guard g; cmdStatus(); }
  else if (strcmp(c, "wifi") == 0) cmdWifi(argc, argv);
  else if (strcmp(c, "hostname") == 0) { Guard g; cmdHostname(argc, argv); }
  else if (strcmp(c, "net") == 0) cmdNet(argc, argv);
  else if (strcmp(c, "eth") == 0) eth::command(argc, argv);
  else if (strcmp(c, "board") == 0) board::command(argc, argv);
  else if (strcmp(c, "mem") == 0) cmdMem();
  else if (strcmp(c, "password") == 0) {
    g_mode = Mode::Password1;
    g_ed.setPasswordMode(true);
    Serial.println("Set the web UI's admin password (8-64 characters). Ctrl-C cancels.");
  } else if (strcmp(c, "webinit") == 0) {
    Guard g;
    if (auth::passwordSet())
      Serial.println("a password is set; `password` changes it. The first-run page is only for a new gateway.");
    else {
      auth::openFirstRun();
      Serial.printf("open https://%s.local/ (or https://%s/) within 10 minutes\n", config::net().hostname,
                    net::ip().c_str());
    }
  } else if (strcmp(c, "fingerprint") == 0) {
    Serial.printf("SHA-256 %s\n        %s\n", cert::fingerprint(), cert::fingerprintPretty().c_str());
  } else if (strcmp(c, "pair") == 0) { Guard g; cmdPair(); }
  else if (strcmp(c, "unpair") == 0) {
    Guard g;
    if (!config::paired()) Serial.println("not paired");
    else { pairing::unpair("CLI"); Serial.println("ZIGMon forgotten"); }
  } else if (strcmp(c, "time") == 0) { Guard g; cmdTime(argc, argv); }
  else if (strcmp(c, "modules") == 0) { Guard g; cmdModules(); }
  else if (strcmp(c, "log") == 0) cmdLog(argc, argv);
  else if (strcmp(c, "identify") == 0) {
    uint32_t s = 10;
    if (argc > 2 || (argc == 2 && (!parseU32(argv[1], &s) || s < 1 || s > 120))) {
      Serial.println("usage: identify [seconds 1-120]");
    } else {
      Guard g;
      String err;
      if (signal::identify(s, "CLI", err)) Serial.printf("blinking for %lu s\n", (unsigned long)s);
      else Serial.println(err);
    }
  } else if (strcmp(c, "fw") == 0) {
    cmdFw(argc, argv);
  } else if (strcmp(c, "datafs") == 0) {    // (1.3.0)
    Guard g;
    String err;
    if (argc == 3 && strcmp(argv[1], "on") == 0) {
      if (datafs::setEnabled(true, argv[2], "the CLI", err)) Serial.println(err);
      else Serial.printf("formatting %s: its contents are erased\n", datafs::label());
    } else if (argc == 2 && strcmp(argv[1], "off") == 0) {
      datafs::setEnabled(false, nullptr, "the CLI", err);
      Serial.println("not used any more");
    } else if (argc == 1) {
      JsonDocument d(jsonAlloc());   // (1.3.0, RAM) PSRAM
      datafs::toJson(d.to<JsonObject>());
      serializeJsonPretty(d, Serial);
      Serial.println();
    } else {
      Serial.println("datafs | datafs on erase | datafs off");
    }
  } else if (strcmp(c, "coredump") == 0) {  // (1.3.0)
    String err;
    if (argc == 2 && strcmp(argv[1], "clear") == 0) {
      if (coredump::erase(err)) Serial.println(err);
      else Serial.println("cleared");
    } else {
      JsonDocument d(jsonAlloc());   // (1.3.0, RAM) PSRAM
      coredump::toJson(d.to<JsonObject>());
      serializeJsonPretty(d, Serial);
      Serial.println();
    }
  } else if (strcmp(c, "reboot") == 0) { Serial.println("rebooting"); Serial.flush(); delay(100); ESP.restart(); }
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
        if (registry::setEnabled(m, on, "CLI", &reboot, err)) Serial.println(err);
        else if (reboot) Serial.printf("%s switched %s: restarting to apply it\n", m->id(), on ? "on" : "off");
        else Serial.printf("%s is %s\n", m->id(), on ? "on" : "off");
      } else if (!m->enabled() && !m->ownsSwitch() && argc >= 2) {
        Serial.printf("%s is switched off: `%s %s` switches it on\n", m->id(), m->id(), m->cliOwnsOnOff() ? "enable" : "on");
      } else if (argc < 2 || !m->cliCommand(Serial, argc, argv)) {
        moduleHelp(m);
      }
    } else {
      Serial.printf("unknown command: %s (help lists them)\n", c);
    }
  }
}

static void onPasswordLine(const char* pw) {
  if (g_mode == Mode::Password1) {
    String err;
    if (strlen(pw) < GW_PASSWORD_MIN || strlen(pw) > GW_PASSWORD_MAX) {
      Serial.println("8 to 64 characters, please. Cancelled.");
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
    Serial.println("they differ; nothing changed");
  } else {
    Serial.println("deriving the key (PBKDF2, 10000 rounds)...");
    String err;
    Guard g;
    if (auth::setPassword(g_pw1, err)) Serial.println("admin password set; all web sessions logged out");
    else Serial.println(err);
  }
  secureZero(g_pw1, sizeof g_pw1);
}

void begin() {
  g_ed.setOutput(out, nullptr);
  size_t n = 0;
  const SecretRule* r = registry::secretRules(&n);
  g_ed.setRules(r, n);
  log::setPrintedHook(afterLog);
  Serial.println();
  Serial.println("ZIGMon Gateway CLI - type `help`.");
  prompt();
}

void loop() {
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
      Serial.println("^C cancelled");
      prompt();
      continue;
    }
    if (!g_ed.feed((uint8_t)ch)) continue;
    g_promptShown = false;
    if (g_ed.overflowed()) {
      Serial.printf("line too long (max %d characters)\n", GW_CLI_LINE_MAX);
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
    Serial.print("\r");
    nettest::print(Serial);
    prompt();
  }
}

}  // namespace cli
}  // namespace gw
