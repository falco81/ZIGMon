// ZIGMon ESP32 Gateway - the web UI's API (/api/*): session cookie + CSRF header.
//
// Unauthenticated: GET /api/session, POST /api/setup (first run only), POST /api/login, (1.15.5) POST /api/sso.
// Those POSTs still need an X-Gw-Csrf header (any value): a custom header can't be sent
// cross-site without a CORS preflight, which this server never grants. Everything else needs
// a live session, and every POST the session's own CSRF token.
#include "api.h"
#include "core_ble.h"

#include <WiFi.h>

#include "core_silent.h"
#include "core_announce.h"
#include "core_auth.h"
#include "core_board_hw.h"
#include "core_eth.h"
#include "core_cert.h"
#include "core_cli.h"
#include "core_config.h"
#include "core_bootcrumb.h"
#include "core_coredump.h"
#include "core_datafs.h"
#include "core_download.h"
#include "core_events.h"
#include "core_jobs.h"
#include "core_health.h"
#include "core_json.h"
#include "core_known.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_net.h"
#include "core_nettest.h"
#include "core_pairing.h"
#include "core_registry.h"
#include "core_settings.h"
#include "core_sdcard.h"
#include "core_sdfm.h"
#include "core_signal.h"
#include "core_storage.h"
#include "core_sys.h"
#include "core_util.h"
#include "core_worker.h"
#include "core_wifimode.h"
#include "core_blescan.h"
#include "gw_config.h"
#if GW_IS_LINUX
#  include "linux_platform.h"
#endif

#include "esp_chip_info.h"

namespace gw {
namespace api {

namespace {

struct Ctx {
  httpd_req_t* req;
  const char* route;     // without "/api"
  bool post;
  JsonObjectConst in;    // parsed body (POST)
  https::Response* r;
  int slot;              // session slot
};

void ok(https::Response& r, JsonDocument& d) {
  if (d["ok"].isNull()) d["ok"] = true;
  if (d.overflowed()) {
    // (1.3.0, RAM) a document that ran out of memory is cut short: say so instead of answering half of it
    LOGW("api", "out of memory while building an answer (internal RAM %u KB free)", (unsigned)(mem::costBefore() / 1024));
    https::error(r, 503, "the gateway ran out of memory building the answer: see System > Memory");
    return;
  }
  serializeJson(d, r.body);
}

void okEmpty(https::Response& r) { r.body = "{\"ok\":true}"; }

// ---- session ----------------------------------------------------------------------------------

void sessionInfo(Ctx& c) {
  JsonDocument d(jsonAlloc());
  d["v"] = 1;
  d["password_set"] = auth::passwordSet();
  d["setup_open"] = auth::firstRunOpen();
  d["setup_left"] = auth::firstRunLeft();
  d["logged_in"] = c.slot >= 0;
  if (c.slot >= 0) d["csrf"] = auth::csrf(c.slot);
  d["lockout"] = auth::lockoutLeft();
  d["name"] = config::net().name;
  d["fw"] = GW_FW_VERSION;
  d["chip"] = chipModel();          // (1.7.0) the page's chip-specific help (pins, LEDs)
  d["board"] = board::key();
  settings::formatJson(d["fmt"].to<JsonObject>());
  ok(*c.r, d);
}

void setup(Ctx& c) {
  if (auth::passwordSet()) { https::error(*c.r, 409, "a password is already set: log in"); return; }
  if (!auth::firstRunOpen()) {
    https::error(*c.r, 403, "the first-run window is closed: run `webinit` on the serial console");
    return;
  }
  String err;
  if (!auth::setPassword(jstr(c.in, "password", 128), err)) { https::error(*c.r, 400, err.c_str()); return; }
  char tok[33], csrf[33];
  auth::newSession(tok, csrf);
  c.r->cookie = auth::cookieFor(tok);
  JsonDocument d(jsonAlloc());
  d["csrf"] = csrf;
  ok(*c.r, d);
  secureZero(tok, sizeof tok);
}

void login(Ctx& c) {
  char tok[33], csrf[33];
  uint32_t wait = 0;
  auth::Login res = auth::login(jstr(c.in, "password", 128), tok, csrf, &wait);
  switch (res) {
    case auth::Login::Ok: {
      c.r->cookie = auth::cookieFor(tok);
      JsonDocument d(jsonAlloc());
      d["csrf"] = csrf;
      ok(*c.r, d);
      break;
    }
    case auth::Login::NoPassword:
      https::error(*c.r, 409, "no password is set yet");
      break;
    case auth::Login::Locked:
    case auth::Login::Bad: {
      JsonDocument d(jsonAlloc());
      d["ok"] = false;
      d["error"] = res == auth::Login::Locked ? "too many attempts: wait" : "wrong password";
      d["wait"] = wait;
      c.r->status = res == auth::Login::Locked ? 429 : 401;
      serializeJson(d, c.r->body);
      break;
    }
  }
  secureZero(tok, sizeof tok);
}

// (1.15.5, PROTOCOL.md 27) POST /api/sso {"token"}: the one-time sign-in ZIGMon asked for (POST /zigmon/v1/sso)
// becomes the same session a password login makes; a wrong, used or expired one counts as a wrong password.
void sso(Ctx& c) {
  char tok[33], csrf[33];
  uint32_t wait = 0;
  auth::Sso res = auth::ssoLogin(jstr(c.in, "token", 64), tok, csrf, &wait);
  switch (res) {
    case auth::Sso::Ok: {
      c.r->cookie = auth::cookieFor(tok);
      JsonDocument d(jsonAlloc());
      d["csrf"] = csrf;
      ok(*c.r, d);
      break;
    }
    case auth::Sso::NotPaired:
      https::error(*c.r, 409, "not paired with ZIGMon: log in with the password");
      break;
    case auth::Sso::NoPassword:
      https::error(*c.r, 409, "no password is set yet");
      break;
    case auth::Sso::Locked:
    case auth::Sso::Bad: {
      JsonDocument d(jsonAlloc());
      d["ok"] = false;
      d["error"] = res == auth::Sso::Locked ? "too many attempts: wait" : "the sign-in from ZIGMon expired or was already used";
      d["wait"] = wait;
      c.r->status = res == auth::Sso::Locked ? 429 : 401;
      serializeJson(d, c.r->body);
      break;
    }
  }
  secureZero(tok, sizeof tok);
}

// ---- overview -----------------------------------------------------------------------------------

void addWifi(JsonObject w) {
  NetConfig& n = config::net();
  w["configured"] = n.ssid[0] != 0;
  w["ssid"] = n.ssid;
  w["connected"] = net::wifiConnected();
  w["ip"] = net::wifiConnected() ? WiFi.localIP().toString() : String("");
  w["off"] = net::wifiOff();   // (Ethernet) the radio is off (priority eth_only)
  w["mode"] = wifimode::name(net::wifiMode());          // (1.3.0) off | client | sniffer
  w["radio"] = wifimode::radioName(net::radioState());
  w["rssi"] = net::rssi();
  w["hostname"] = n.hostname;
  w["dhcp"] = n.dhcp;
}

// (1.1.0) A module's card: on/off (PROTOCOL.md 11.1) and its one-line overview.
void moduleOverview(Module* m, JsonObject o) {
  o["enabled"] = m->enabled();
  bool want = registry::wantEnabled(m);
  if (want != m->enabled()) o["pending"] = want ? "on" : "off";   // waits for the reboot
  JsonObject ov = o["overview"].to<JsonObject>();
  if (m->enabled()) {
    m->overview(ov);
  } else {
    ov["text"] = want ? "Switching on (restarting)" : "Switched off";
    ov["level"] = "off";
  }
}

// (1.5.4, radio_clash.h) another radio submodule that is on and cannot run with this one: the page greys its switch
// ("clash"), and when both are on (from before the rule) says this one waits ("waits")
static void clashJson(Module* m, JsonObject o) {
  Module* c = registry::clashWith(m);
  if (!c) return;
  o["clash"] = c->id();
  o["clash_name"] = c->name();
  o["waits"] = m->enabled() && registry::yields(m);
}

void overview(Ctx& c) {
  JsonDocument d(jsonAlloc());
  d["identify"] = signal::identifyAvailable();      // (1.7.3) the Identify toggle at its top
  d["identify_left"] = signal::identifyLeftS();
  JsonObject g = d["gateway"].to<JsonObject>();
  g["name"] = config::net().name;
  g["id"] = gatewayId();
  g["fw"] = GW_FW_VERSION;
  g["model"] = chipModel();
  g["uptime"] = (uint32_t)(millis() / 1000);
  g["heap"] = (uint32_t)ESP.getFreeHeap();
  g["psram"] = havePsram();
  g["board"] = board::key();            // (Ethernet)
  g["board_name"] = board::current().name;
#if GW_IS_LINUX
  gwLinuxHostJson(g["host"].to<JsonObject>());   // (Pi) the Pi's model, RAM, temperature, SD card
#endif
  d["safe_mode"] = health::safeMode();          // (1.3) the banner on every page
  if (health::safeMode()) d["safe_reason"] = health::safeReason();
  addWifi(d["wifi"].to<JsonObject>());
  // (Ethernet) the network as a whole, and Ethernet's own card
  JsonObject nt = d["net"].to<JsonObject>();
  nt["connected"] = net::connected();
  nt["active"] = net::activeName();
  nt["ip"] = net::ip();
  nt["priority"] = eth::priorityName(config::net().eth.priority);
  JsonObject e = d["eth"].to<JsonObject>();
  e["available"] = eth::available();
  e["board"] = board::current().ethernet;
  e["enabled"] = eth::usesEth(config::net().eth.priority);
  e["dhcp"] = config::net().eth.dhcp;
  eth::statusJson(e["status"].to<JsonObject>());
  JsonObject t = d["time"].to<JsonObject>();
  t["set"] = clockSet();
  t["now"] = nowUnix();
  JsonObject z = d["zigmon"].to<JsonObject>();
  z["paired"] = config::paired();
  z["name"] = config::zigmonName();
  JsonArray mods = d["modules"].to<JsonArray>();
  for (size_t i = 0; i < registry::count(); i++) {
    Module* m = registry::at(i);
    JsonObject o = mods.add<JsonObject>();
    o["id"] = m->id();
    o["name"] = m->name();
    o["version"] = m->version();
    o["icon"] = m->icon();
    if (m->parent()) o["parent"] = m->parent();   // (1.5.0) a submodule: drawn under its parent
    clashJson(m, o);
    moduleOverview(m, o);
  }
  jobs::recent(d["jobs"].to<JsonArray>(), 6);
  ok(*c.r, d);
}

// ---- Wi-Fi -------------------------------------------------------------------------------------------

void ipStr(JsonObject o, const char* k, const uint8_t b[4]) {
  char s[16];
  snprintf(s, sizeof s, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
  o[k] = s;
}

void wifiGet(Ctx& c) {
  JsonDocument d(jsonAlloc());
  JsonObject w = d.to<JsonObject>();
  addWifi(w);
  NetConfig& n = config::net();
  char m[16];
  w["password"] = maskSecret(n.pass, m, sizeof m);
  JsonObject s = w["static"].to<JsonObject>();
  ipStr(s, "ip", n.ip);
  ipStr(s, "mask", n.mask);
  ipStr(s, "gw", n.gw);
  ipStr(s, "dns", n.dns);
  net::pendingJson(w["pending"].to<JsonObject>());
  settings::wifiModeJson(w["wifi_mode"].to<JsonObject>());   // (1.3.0)
  w["ble_full"] = blescan::fullDuty();
  ok(*c.r, d);
}

// A 202-style answer for a change that is being tried (safe apply): the UI counts down.
void okPending(https::Response& r) {
  JsonDocument d(jsonAlloc());
  net::pendingJson(d["pending"].to<JsonObject>());
  ok(r, d);
}

void wifiSet(Ctx& c) {
  String err;
  // (1.3.0) {"mode": "off" | "client" | "sniffer"} on its own: the Wi-Fi mode
  JsonVariantConst mv = c.in["mode"];
  int st = !mv.isNull() && c.in.size() == 1 ? settings::wifiModeSet(mv.as<const char*>(), "web UI", err)
                                            : settings::wifiSet(c.in, "web UI", err);
  if (st) { https::error(*c.r, st, err.c_str()); return; }
  okPending(*c.r);
}

// ---- (1.0.2) network, time, tests ----------------------------------------------------------------

void netGet(Ctx& c) {
  JsonDocument d(jsonAlloc());
  settings::netGet(d.to<JsonObject>());
  nettest::get(d["test"].to<JsonObject>());
  ok(*c.r, d);
}

void netSet(Ctx& c) {
  String err;
  int st = settings::netSet(c.in, "web UI", err);
  if (st) { https::error(*c.r, st, err.c_str()); return; }
  okPending(*c.r);
}

void netTest(Ctx& c) {
  if (c.post) {
    String err;
    if (!nettest::start(jstr(c.in, "kind", 8), jstr(c.in, "host", 63), jstr(c.in, "port", 5), jstr(c.in, "url", 200),
                        "web UI", err)) {
      https::error(*c.r, 409, err.c_str());
      return;
    }
    c.r->status = 202;
  }
  JsonDocument d(jsonAlloc());
  nettest::get(d.to<JsonObject>());
  ok(*c.r, d);
}

void timeGet(Ctx& c) {
  JsonDocument d(jsonAlloc());
  settings::timeGet(d.to<JsonObject>());
  ok(*c.r, d);
}

void timeSet(Ctx& c) {
  String err;
  int st = settings::timeSet(c.in, "web UI", err);
  if (st) { https::error(*c.r, st, err.c_str()); return; }
  timeGet(c);
}

void wifiScan(Ctx& c) {
  JsonDocument d(jsonAlloc());
  if (c.post) {
    d["running"] = net::scanStart();
  } else {
    JsonArray arr = d["networks"].to<JsonArray>();
    d["running"] = !net::scanGet(arr);
  }
  ok(*c.r, d);
}

// ---- ZIGMon ---------------------------------------------------------------------------------------

void zigmonGet(Ctx& c) {
  JsonDocument d(jsonAlloc());
  d["paired"] = config::paired();
  d["zigmon"] = config::zigmonName();
  d["fingerprint"] = cert::fingerprint();
  d["fingerprint_pretty"] = cert::fingerprintPretty();
  d["id"] = gatewayId();
  d["ip"] = net::ip();
  d["hostname"] = config::net().hostname;
  JsonObject p = d["pairing"].to<JsonObject>();
  p["active"] = pairing::active();
  if (pairing::active()) {
    p["code"] = pairing::code();
    p["expires_in"] = pairing::expiresIn();
  }
  p["locked_for"] = pairing::lockedFor();
  announce::json(d["announce"].to<JsonObject>());   // (PROTOCOL.md 15) opt-in: tell ZIGMon when the address changes
  ok(*c.r, d);
}

// (PROTOCOL.md 15) POST /zigmon/announce {"on":bool,"url":"https://..."}: the opt-in and ZIGMon's address.
void zigmonAnnounce(Ctx& c) {
  JsonVariantConst on = c.in["on"];
  if (!on.is<bool>()) { https::error(*c.r, 400, "on is true or false"); return; }
  const char* url = c.in["url"] | "";
  String err;
  if (!announce::set(on.as<bool>(), url, err)) { https::error(*c.r, 400, err.c_str()); return; }
  zigmonGet(c);
}

void zigmonPair(Ctx& c) {
  String err;
  if (!pairing::start(err)) { https::error(*c.r, 429, err.c_str()); return; }
  zigmonGet(c);
}

// ---- system ---------------------------------------------------------------------------------------

struct LogCtx { JsonArray arr; };
void addLine(const char* line, void* ctx) { ((LogCtx*)ctx)->arr.add(line); }

void silentOut(JsonObject o);   // (1.6.4) below

void systemGet(Ctx& c) {
  JsonDocument d(jsonAlloc());
  d["fw"] = GW_FW_VERSION;
  d["sd_slot"] = GW_WITH_SDCARD != 0;   // (sdcard 1.1.0) the System page's microSD card section
  d["model"] = chipModel();
  esp_chip_info_t ci;
  esp_chip_info(&ci);
  d["cores"] = ci.cores;
  d["revision"] = ci.revision;
  d["flash"] = (uint32_t)ESP.getFlashChipSize();
  d["psram"] = (uint32_t)ESP.getPsramSize();
  d["heap"] = (uint32_t)ESP.getFreeHeap();
  d["heap_min"] = (uint32_t)ESP.getMinFreeHeap();
  d["uptime"] = (uint32_t)(millis() / 1000);
  d["last_reset"] = health::lastReset();   // (1.3.0)
#if GW_IS_LINUX
  gwLinuxHostJson(d["host"].to<JsonObject>());   // (Pi)
#endif
  d["hostname"] = config::net().hostname;
  d["name"] = config::net().name;
  d["id"] = gatewayId();
  d["fingerprint"] = cert::fingerprint();
  d["fingerprint_pretty"] = cert::fingerprintPretty();
  d["time_set"] = clockSet();
  d["now"] = nowUnix();
  d["log_level"] = log::levelName(log::level());
  d["silent"] = silent::on();   // (1.6.3) silent mode: every LED dark
  silentOut(d["silent_set"].to<JsonObject>());   // (1.6.4) its settings, and which LEDs this board has
  d["identify"] = signal::identifyAvailable();
  d["identify_left"] = signal::identifyLeftS();   // (1.7.3) its overview's button shows it running
  d["sdk"] = ESP.getSdkVersion();
  board::infoJson(d["board"].to<JsonObject>());   // (Ethernet) the board profile, its pins and settings
  board::unavailableJson(d["unavailable"].to<JsonArray>());   // (Pico) the modules this board cannot run, and why
  JsonObject m = d["mem"].to<JsonObject>();
  mem::toJson(m);
  m["psram_expected"] = board::psramUsable();   // what the board has (0: it depends)
  m["worker"] = worker::mode();
  storage::toJson(d["storage"].to<JsonObject>());   // (1.1.1) the flash and its partitions
  coredump::toJson(d["coredump"].to<JsonObject>());   // (1.3.0) the last crash, when the partition holds one
  bootcrumb::toJson(d["boot"].to<JsonObject>());      // (Pico) where the last start stopped, rescue mode
  cli::webStatus(d["console"].to<JsonObject>());      // (PROTOCOL.md 11.12) the web console: ready, or why not
  d["local"] = net::formatLocal(nowUnix());
  LogCtx lc{d["log"].to<JsonArray>()};
  log::tail(addLine, &lc, 80);
  ok(*c.r, d);
}

// (1.3.0) POST /api/system/datafs {"enabled":bool,"confirm":"erase"} | {"clear_log":true}: the data partition.
void systemDatafs(Ctx& c) {
  String err;
  if (c.in["clear_log"].is<bool>() && c.in["clear_log"].as<bool>()) {
    datafs::logClear();
  } else {
    JsonVariantConst en = c.in["enabled"];
    if (!en.is<bool>()) { https::error(*c.r, 400, "enabled: true or false"); return; }
    int st = datafs::setEnabled(en.as<bool>(), c.in["confirm"] | "", "the web UI", err);
    if (st) { https::error(*c.r, st, err.c_str()); return; }
  }
  JsonDocument d(jsonAlloc());
  datafs::toJson(d["data"].to<JsonObject>());
  ok(*c.r, d);
}

// (1.3.0) POST /api/system/coredump/clear
void systemCoredumpClear(Ctx& c) {
  String err;
  int st = coredump::erase(err);
  if (st) { https::error(*c.r, st, err.c_str()); return; }
  JsonDocument d(jsonAlloc());
  coredump::toJson(d["coredump"].to<JsonObject>());
  ok(*c.r, d);
}

// (1.3.0) POST /api/dl: a download's one-time link (core_download.h)
void dlOffer(Ctx& c) {
  String err;
  JsonDocument d(jsonAlloc());
  int st = download::offer(c.slot, c.in, d.to<JsonObject>(), err);
  if (st) { https::error(*c.r, st, err.c_str()); return; }
  ok(*c.r, d);
}

void systemPassword(Ctx& c) {
  Recheck rc = auth::recheck(jstr(c.in, "current", 128));
  if (rc != Recheck::Ok) {
    https::error(*c.r, rc == Recheck::Locked ? 429 : 403,
                 rc == Recheck::Locked ? "too many wrong passwords: wait a while" : "the current password is wrong");
    return;
  }
  String err;
  if (!auth::setPassword(jstr(c.in, "new", 128), err)) { https::error(*c.r, 400, err.c_str()); return; }
  // setPassword() logged every session out; give this browser a fresh one.
  char tok[33], csrf[33];
  auth::newSession(tok, csrf);
  c.r->cookie = auth::cookieFor(tok);
  JsonDocument d(jsonAlloc());
  d["csrf"] = csrf;
  ok(*c.r, d);
  secureZero(tok, sizeof tok);
}

void systemNames(Ctx& c) {
  bool okH, okN;
  const char* host = jstr(c.in, "hostname", 32, &okH);
  const char* name = jstr(c.in, "name", 40, &okN);
  if (!okH || (*host && !isHostLabel(host))) {
    https::error(*c.r, 400, "hostname: a-z, 0-9 and -, up to 32 characters");
    return;
  }
  if (!okN || !isCleanText(name, 40)) { https::error(*c.r, 400, "name: up to 40 printable characters"); return; }
  if (net::pending()) { https::error(*c.r, 409, "a network change is being tried: wait"); return; }
  NetConfig& n = config::net();
  bool hostChanged = *host && strcmp(host, n.hostname) != 0;
  if (*host) copyStr(n.hostname, sizeof n.hostname, host);
  if (*name) copyStr(n.name, sizeof n.name, name);
  config::saveNet();
  if (hostChanged) defer(Deferred::MdnsRestart, 500);
  okEmpty(*c.r);
}

void systemTime(Ctx& c) {
  uint32_t t = c.in["unix"] | 0u;
  if (t < GW_CLOCK_VALID_FROM) { https::error(*c.r, 400, "unix: a current Unix time"); return; }
  setClock(t, "the web UI");
  okEmpty(*c.r);
}

// (1.5.1) GET /api/log?since=N: the log lines written since line N (every line has a number, counting since the start),
// at most 300 - for the web UI's own longer history, kept in the browser. {"lines":[...],"first":F,"next":X}
void logSince(Ctx& c) {
  uint32_t from = 0;
  char q[40], v[12];
  if (httpd_req_get_url_query_str(c.req, q, sizeof q) == ESP_OK && httpd_query_key_value(q, "since", v, sizeof v) == ESP_OK)
    from = (uint32_t)strtoul(v, nullptr, 10);
  JsonDocument d(jsonAlloc());
  LogCtx lc{d["lines"].to<JsonArray>()};
  size_t first = 0;
  size_t next = log::since(addLine, &lc, from, 300, &first);
  d["first"] = (uint32_t)first;
  d["next"] = (uint32_t)next;
  ok(*c.r, d);
}

void systemLog(Ctx& c) {
  log::Level l;
  if (!log::parseLevel(jstr(c.in, "level", 8), &l)) { https::error(*c.r, 400, "level: error|warn|info|debug"); return; }
  log::setLevel(l);
  config::setLogLevel(l);
  okEmpty(*c.r);
}

// (1.6.4) Silent mode with which LEDs this board has (`leds`): the LEDs page draws only those. `rj45_on`: the jack's
// LEDs as the board settings have them (on or off when not silent).
void silentOut(JsonObject o) {
  silent::toJson(o);
  const board::Profile& bp = board::current();
  JsonObject l = o["leds"].to<JsonObject>();
  l["status"] = true;   // the led module's RGB LED or second LED (a pin can be set on any board)
  l["link"] = board::linkPin() >= 0;
  l["rj45"] = bp.rj45Led >= 0;
  if (bp.fixedLeds && *bp.fixedLeds) l["fixed"] = bp.fixedLeds;   // (1.7.0) wired to the supply: no GPIO darkens them
  board::ledPolarityJson(l["polarity"].to<JsonArray>());               // (1.7.2) lit at LOW or HIGH, each
  JsonDocument b(jsonAlloc());
  board::settingsGet(b.to<JsonObject>());
  o["rj45_on"] = b["rj45_leds"] | true;
}

// GET /api/system/silent: the record above. POST {mode, from, to, keep_status, keep_link, keep_rj45, keep_brief}, or
// (1.7.2) POST {led, lit_at}: the polarity of one of the board's LEDs
void systemSilent(Ctx& c, bool post) {
  if (post && !c.in["led"].isNull()) {
    // (1.7.2) {"led": "led1"|"led2"|"rj45", "lit_at": "low"|"high"}: one LED's polarity, applied at once
    String err;
    if (board::ledPolaritySet(jstr(c.in, "led", 8), jstr(c.in, "lit_at", 8), "web UI", err)) {
      https::error(*c.r, 400, err.c_str());
      return;
    }
  } else if (post) {
    String err;
    if (silent::setJson(c.in, "web UI", err)) { https::error(*c.r, 400, err.c_str()); return; }
  }
  JsonDocument d(jsonAlloc());
  silentOut(d.to<JsonObject>());
  ok(*c.r, d);
}

// (1.15.8) GET /api/system/ble: the Bluetooth TX power - the one set, the steps, whether BLE is here and started.
// POST {"tx_dbm": n}: one of the steps, kept and applied at once (on the BLE task)
void systemBle(Ctx& c, bool post) {
  if (post) {
    JsonVariantConst v = c.in["tx_dbm"];
    String err;
    if (!v.is<int>() || !ble::setTxPower(v.as<int>(), "web UI", err)) {
      https::error(*c.r, 400, err.length() ? err.c_str() : "tx_dbm: -12, -9, -6, -3, 0, 3, 6 or 9");
      return;
    }
  }
  JsonDocument d(jsonAlloc());
  d["available"] = ble::available();
  d["up"] = ble::up();
  d["tx_dbm"] = ble::txPower();
  d["max"] = ble::TX_MAX;
  JsonArray st = d["steps"].to<JsonArray>();
  for (int8_t s : ble::TX_STEPS) st.add(s);
  ok(*c.r, d);
}

// POST /api/system/identify {"seconds": 1-240}: blink its LEDs (default 10 s); (1.7.3) 0 stops it.
void systemIdentify(Ctx& c) {
  uint32_t s = 10;
  JsonVariantConst v = c.in["seconds"];
  if (!v.isNull()) {
    if (!v.is<int>() || v.as<int>() < 0 || v.as<int>() > (int)signal::IDENTIFY_MAX_S) { https::error(*c.r, 400, "seconds: 0 (stop) to 240"); return; }
    s = (uint32_t)v.as<int>();
  }
  String err;
  if (!signal::identify(s, "web UI", err)) { https::error(*c.r, 409, err.c_str()); return; }
  okEmpty(*c.r);
}

void systemReboot(Ctx& c) {
#if GW_IS_LINUX
  gwLinuxNextRestart(LinuxRestart::Reboot);   // (Pi) the whole Raspberry Pi
#endif
  defer(Deferred::Reboot, 800);
  okEmpty(*c.r);
}
#if GW_IS_LINUX
// (Pi) POST /api/system/restart-service: only the gateway's program (back in a few seconds); /api/system/shutdown:
// the Pi powers off safely (then it can be unplugged without harming the SD card)
void systemRestartService(Ctx& c) {
  gwLinuxNextRestart(LinuxRestart::Service);
  defer(Deferred::Reboot, 800);
  okEmpty(*c.r);
}
void systemShutdown(Ctx& c) {
  if (!gwLinuxCanReboot()) { https::error(*c.r, 409, "this service may not power the Pi off (ZGW_REBOOT_SYSTEM)"); return; }
  LOGW("sys", "shutting down: the Pi can be unplugged once its green LED stays dark");
  gwLinuxNextRestart(LinuxRestart::PowerOff);
  defer(Deferred::Reboot, 800);
  okEmpty(*c.r);
}

// (Pi) GET /api/system/ssh: SSH and the Pi's own users (through the root helper). POST {action, args, password}: one
// change, the admin password again; the helper checks everything once more (zigmon-gw-helper.py ssh_verb). A password
// travels only in the request to the helper (a 0600 file it deletes at once) and on to chpasswd's stdin, never logged.
void systemSsh(Ctx& c) {
  static const char* const kActions[] = {"ssh-enable", "sshd-config", "root-password", "user-add", "user-del", "user-sudo",
                                         "user-password", "key-add", "key-del",
                                         "root-key-add", "root-key-del"};   // (1.15.6, helper 4) root's own SSH keys
  const char* verb = "ssh-status";
  if (c.post) {
    const char* a = jstr(c.in, "action", 24);
    verb = nullptr;
    for (const char* k : kActions) if (!strcmp(a, k)) verb = k;
    if (!verb) { https::error(*c.r, 400, "action: not one of the SSH and user changes"); return; }
    Recheck rc = auth::recheck(jstr(c.in, "password", 128));
    if (rc == Recheck::Locked) { https::error(*c.r, 429, "too many wrong passwords: wait a while"); return; }
    if (rc != Recheck::Ok) { https::error(*c.r, 403, "the admin password is wrong"); return; }
  }
  JsonDocument args(jsonAlloc()), data(jsonAlloc());
  if (c.post && c.in["args"].is<JsonObjectConst>()) args.set(c.in["args"]);
  else args.to<JsonObject>();
  char why[160];
  if (!gwLinuxHelper(verb, args.as<JsonObjectConst>(), nullptr, why, sizeof why, 30, &data)) {
    https::error(*c.r, 400, why);
    return;
  }
  if (c.post) LOGI("ssh", "%s (web UI)", verb);   // never the arguments
  JsonDocument d(jsonAlloc());
  d.set(data);
  ok(*c.r, d);
}
#endif

#if GW_IS_LINUX
// (Pi, helper 3) GET /api/system/helper: the root helper and the system files (its units, the first start reader, the
// BlueZ policy) - the ones in this program against the ones put in. POST: put them in now (the helper checks the
// program's signature itself; nothing in the request names a file).
void systemHelper(Ctx& c) {
  if (c.post) {
    char why[300];
    bool done = gwLinuxSystemSyncNow(why, sizeof why);
    LOGI("system", "system files checked (web UI): %s", done ? "in place" : why);
  }
  JsonDocument d(jsonAlloc());
  gwLinuxSystemJson(d.to<JsonObject>());
  ok(*c.r, d);
}
#endif

// (Ethernet) POST /api/system/board {radio, rj45_leds, link_led, eth_*}: the board's hardware.
void systemBoard(Ctx& c) {
  String err;
  int st = board::settingsSet(c.in, "web UI", err);
  if (st) { https::error(*c.r, st, err.c_str()); return; }
  JsonDocument d(jsonAlloc());
  board::infoJson(d["board"].to<JsonObject>());
  ok(*c.r, d);
}

void systemFactoryReset(Ctx& c) {
  // Typed confirmation, checked here too (not only in the browser).
  if (strcmp(jstr(c.in, "confirm", 32), "FACTORY RESET") != 0) {
    https::error(*c.r, 400, "type FACTORY RESET to confirm");
    return;
  }
  Recheck rc = auth::recheck(jstr(c.in, "password", 128));
  if (rc != Recheck::Ok) {
    https::error(*c.r, rc == Recheck::Locked ? 429 : 403, rc == Recheck::Locked ? "too many wrong passwords: wait a while" : "the password is wrong");
    return;
  }
#if GW_IS_LINUX
  bool forget = c.in["forget_wifi"] | false;   // (Pi) Raspberry Pi OS's Wi-Fi stays unless asked
  gwLinuxForgetWifi(forget);
  LOGW("sys", "factory reset requested from the web UI%s", forget ? " (the Wi-Fi profiles too)" : "");
#else
  LOGW("sys", "factory reset requested from the web UI");
#endif
  defer(Deferred::FactoryReset, 1000);
  okEmpty(*c.r);
}

// ---- modules -------------------------------------------------------------------------------------

void modulesList(Ctx& c) {
  JsonDocument d(jsonAlloc());
  JsonArray arr = d["modules"].to<JsonArray>();
  for (size_t i = 0; i < registry::count(); i++) {
    Module* m = registry::at(i);
    JsonObject o = arr.add<JsonObject>();
    o["id"] = m->id();
    o["name"] = m->name();
    o["version"] = m->version();
    o["icon"] = m->icon();
    if (m->parent()) o["parent"] = m->parent();   // (1.5.0) a submodule: drawn under its parent
    clashJson(m, o);
    moduleOverview(m, o);
  }
  board::unavailableJson(d["unavailable"].to<JsonArray>());   // (Pico) the modules this board cannot run, and why
  ok(*c.r, d);
}

void moduleGet(Ctx& c, Module* m) {
  JsonDocument d(jsonAlloc());
  JsonObject mo = d["module"].to<JsonObject>();
  mo["id"] = m->id();
  mo["name"] = m->name();
  mo["version"] = m->version();
  mo["icon"] = m->icon();
  mo["enabled"] = m->enabled();
  if (m->parent()) {   // (1.5.0) a submodule: its parent, and whether it is on (else this one cannot be)
    Module* p = registry::find(m->parent());
    mo["parent"] = m->parent();
    mo["parent_name"] = p ? p->name() : m->parent();
    mo["parent_on"] = p && p->enabled();
  }
  clashJson(m, mo);
  if (m->description()) mo["description"] = m->description();
  bool want = registry::wantEnabled(m);
  if (want != m->enabled()) mo["pending"] = want ? "on" : "off";
  registry::schemaOf(m, d["schema"].to<JsonObject>());
  registry::settingsOf(m, d["settings"].to<JsonObject>());
  m->itemsGet(d["items"].to<JsonArray>());   // the configured items, also while it is off
  JsonArray ents = d["entities"].to<JsonArray>();
  JsonObject sts = d["states"].to<JsonObject>();
  JsonObject disc = d["discover"].to<JsonObject>();
  if (m->enabled()) {
    m->describe(ents);
    m->state(sts);
    m->discoverGet(disc);
  }
  // (PROTOCOL.md 11.11) a row whose MAC ZIGMon already has by another route says so
  known::annotateAll(d["items"].as<JsonArray>());
  known::annotateAll(disc["results"].as<JsonArray>());
  ok(*c.r, d);
}

// (1.1.0) {"ok":true,"enabled":bool,"reboot":bool}
void switchAnswer(Ctx& c, Module* m, bool reboot) {
  JsonDocument d(jsonAlloc());
  d["enabled"] = registry::wantEnabled(m);
  d["reboot"] = reboot;
  ok(*c.r, d);
}

// /api/m/<id>[/settings|/enabled|/items[/<item>[/delete]]|/discover|/x/<call>]
void moduleRoute(Ctx& c) {
  const char* rest = c.route + 3;  // after "/m/"
  char id[16];
  size_t n = 0;
  while (rest[n] && rest[n] != '/' && n < sizeof id - 1) { id[n] = rest[n]; n++; }
  id[n] = 0;
  Module* m = registry::find(id);
  if (!m) { https::error(*c.r, 404, "unknown module"); return; }
  const char* sub = rest + n;  // "" or "/..."
  String err;
  if (!*sub && !c.post) { moduleGet(c, m); return; }
  if (strcmp(sub, "/settings") == 0 && c.post) {
    bool reboot = false;
    int st = registry::applySettings(m, c.in, "web UI", &reboot, err);
    if (st) https::error(*c.r, st, err.c_str());
    else switchAnswer(c, m, reboot);
    return;
  }
  if (strcmp(sub, "/enabled") == 0 && c.post) {
    JsonVariantConst en = c.in["enabled"];
    if (!en.is<bool>()) { https::error(*c.r, 400, "enabled: true or false"); return; }
    bool reboot = false;
    int st = registry::setEnabled(m, en.as<bool>(), "web UI", &reboot, err);
    if (st) https::error(*c.r, st, err.c_str());
    else switchAnswer(c, m, reboot);
    return;
  }
  // the configured items can be edited while it is off; a module with its own switch answers for itself
  bool offOk = strncmp(sub, "/items", 6) == 0 || m->ownsSwitch();
  if (!m->enabled() && !offOk) { https::error(*c.r, 409, "the module is switched off"); return; }
  if (strcmp(sub, "/discover") == 0) {
    if (c.post) {
      if (!m->discoverStart(err)) { https::error(*c.r, 409, err.c_str()); return; }
    }
    JsonDocument d(jsonAlloc());
    m->discoverGet(d.to<JsonObject>());
    known::annotateAll(d["results"].as<JsonArray>());   // (PROTOCOL.md 11.11)
    ok(*c.r, d);
    return;
  }
  if (strncmp(sub, "/x/", 3) == 0 && isSlug(sub + 3, 24)) {
    JsonDocument d(jsonAlloc());
    JsonObject out = d.to<JsonObject>();
    int st = m->webCall(sub + 3, c.post, c.in, out, err);
    if (st >= 400) { https::error(*c.r, st, err.length() ? err.c_str() : "failed"); return; }
    c.r->status = st;
    ok(*c.r, d);
    return;
  }
  if (strcmp(sub, "/items") == 0 && c.post) {
    String saved;
    if (!m->itemSave(nullptr, c.in, saved, err)) { https::error(*c.r, 400, err.c_str()); return; }
    JsonDocument d(jsonAlloc());
    d["id"] = saved;
    ok(*c.r, d);
    return;
  }
  if (strncmp(sub, "/items/", 7) == 0 && c.post) {
    char item[32];
    const char* p = sub + 7;
    size_t k = 0;
    while (p[k] && p[k] != '/' && k < sizeof item - 1) { item[k] = p[k]; k++; }
    item[k] = 0;
    const char* tail = p + k;
    if (strcmp(tail, "/delete") == 0) {
      if (!m->itemDelete(item, err)) https::error(*c.r, 404, err.c_str());
      else okEmpty(*c.r);
      return;
    }
    if (!*tail) {
      String saved;
      if (!m->itemSave(item, c.in, saved, err)) { https::error(*c.r, 400, err.c_str()); return; }
      JsonDocument d(jsonAlloc());
      d["id"] = saved;
      ok(*c.r, d);
      return;
    }
  }
  https::error(*c.r, 404, "not found");
}

void stateGet(Ctx& c) {
  JsonDocument d(jsonAlloc());
  d["seq"] = events::seq();
  registry::stateAll(d["entities"].to<JsonObject>());
  jobs::recent(d["jobs"].to<JsonArray>(), 8);
  ok(*c.r, d);
}

// (1.0.3) POST /api/fw/chunk?offset=N: the raw bytes of a firmware upload. The session and the
// CSRF token are checked before the body is read.
esp_err_t fwChunkWeb(httpd_req_t* req, https::Response& r, bool backupFile = false, bool sdFile = false) {
  char cookie[512], tok[33], csrfHdr[40];
  https::header(req, "Cookie", cookie, sizeof cookie);
  auth::tokenFromCookie(cookie, tok);
  bool haveCsrf = https::header(req, "X-Gw-Csrf", csrfHdr, sizeof csrfHdr);
  bool ok;
  {
    Guard g;
    int slot = auth::session(tok);
    ok = slot >= 0 && auth::csrfOk(slot, haveCsrf ? csrfHdr : "");
    if (slot < 0) https::error(r, 401, "log in first");
    else if (!ok) https::error(r, 403, "bad CSRF token: reload the page");
  }
  secureZero(tok, sizeof tok);
  if (!ok) return https::send(req, r);
  uint8_t* raw = nullptr;
  size_t n = 0;
  int st = https::readBodyRaw(req, GW_OTA_CHUNK, &raw, &n);
  if (st) https::error(r, st, st == 413 ? "a chunk is at most 16 KB" : st == 503 ? "no memory for the chunk" : "could not read the body");
  else if (sdFile) sdfm::upload(req, raw, n, "the web UI", r);   // (sdcard 1.1.0) a piece of a file for the microSD card
  else if (backupFile) backupChunk(req, raw, n, r);   // (1.3) a backup file being restored
  else fwChunk(req, ota::By::Web, raw, n, r);
  if (backupFile && raw) secureZero(raw, n);
  bigFree(raw);
  return https::send(req, r);
}

}  // namespace

esp_err_t web(httpd_req_t* req) {
  https::Response r;
  char route[96];
  routeOf(req->uri + 4, route, sizeof route);  // strip "/api"
  const bool post = req->method == HTTP_POST;
  if (post && strcmp(route, "/fw/chunk") == 0) return fwChunkWeb(req, r);
  if (post && strcmp(route, "/backup/chunk") == 0) return fwChunkWeb(req, r, true);   // (1.3)
  if (post && strcmp(route, "/sdcard/upload") == 0) return fwChunkWeb(req, r, false, true);   // (sdcard 1.1.0)
  if (!post && strncmp(route, "/dl/", 4) == 0) return download::serve(req);   // (1.3.0) its own session check
  bool firmware = false;   // (1.0.3) /api/fw*: answered outside the lock
  bool backupLater = false;   // (1.3) /api/backup/*: likewise
  bool consoleLater = false;  // (PROTOCOL.md 11.12) /api/console: the line runs after the lock is released
  bool sdLater = false;       // (sdcard 1.1.0) /api/sdcard*: the card's file manager, after the lock is released
  ConsoleRun con;

  String body;
  int st = https::readBody(req, body);
  if (st) {
    https::error(r, st, st == 413 ? "body too large (max 8 KB)" : "could not read the body");
    return https::send(req, r);
  }
  JsonDocument in(jsonAlloc());
  if (post) {
    String err;
    if (body.length() == 0) body = "{}";
    if (!parseJsonObject(in, body.c_str(), body.length(), err)) {
      https::error(r, 400, err.c_str());
      return https::send(req, r);
    }
  }
  // Wipe the raw body early: it may hold a password.
  for (unsigned i = 0; i < body.length(); i++) body.setCharAt(i, 0);

  char cookie[512], tok[33], csrfHdr[40];
  https::header(req, "Cookie", cookie, sizeof cookie);
  auth::tokenFromCookie(cookie, tok);
  bool haveCsrf = https::header(req, "X-Gw-Csrf", csrfHdr, sizeof csrfHdr);

  {
    Guard g;
    Ctx c{req, route, post, in.as<JsonObjectConst>(), &r, auth::session(tok)};

    if (strcmp(route, "/session") == 0 && !post) { sessionInfo(c); goto done; }
    if (post && (strcmp(route, "/setup") == 0 || strcmp(route, "/login") == 0 || strcmp(route, "/sso") == 0)) {
      if (!haveCsrf) { https::error(r, 403, "missing X-Gw-Csrf header"); goto done; }
      if (strcmp(route, "/setup") == 0) setup(c);
      else if (strcmp(route, "/login") == 0) login(c);
      else sso(c);   // (1.15.5)
      goto done;
    }
    if (c.slot < 0) {
      https::error(r, 401, auth::passwordSet() ? "log in first" : "set the admin password first");
      goto done;
    }
    if (post && !auth::csrfOk(c.slot, haveCsrf ? csrfHdr : "")) {
      https::error(r, 403, "bad CSRF token: reload the page");
      goto done;
    }

    if (strcmp(route, "/logout") == 0 && post) {
      auth::logout(c.slot);
      r.cookie = auth::cookieClear();
      okEmpty(r);
    } else if (strcmp(route, "/overview") == 0 && !post) overview(c);
    else if (strcmp(route, "/state") == 0 && !post) stateGet(c);
    else if (strcmp(route, "/command") == 0 && post) command(c.in, r);
    else if (strcmp(route, "/wifi") == 0) { if (post) wifiSet(c); else wifiGet(c); }
    else if (strcmp(route, "/wifi/scan") == 0) wifiScan(c);
    else if (strcmp(route, "/net") == 0) { if (post) netSet(c); else netGet(c); }
    else if (strcmp(route, "/net/test") == 0) netTest(c);
    else if (strcmp(route, "/time") == 0) { if (post) timeSet(c); else timeGet(c); }
    else if (strcmp(route, "/zigmon") == 0 && !post) zigmonGet(c);
    else if (strcmp(route, "/zigmon/pair") == 0 && post) zigmonPair(c);
    else if (strcmp(route, "/zigmon/cancel") == 0 && post) { pairing::cancel(); zigmonGet(c); }
    else if (strcmp(route, "/zigmon/unpair") == 0 && post) { pairing::unpair("web UI"); zigmonGet(c); }
    else if (strcmp(route, "/zigmon/announce") == 0 && post) zigmonAnnounce(c);                     // (PROTOCOL.md 15)
    else if (strcmp(route, "/zigmon/announce/now") == 0 && post) { announce::kick(); zigmonGet(c); }
    else if (strcmp(route, "/system") == 0 && !post) systemGet(c);
    else if (strcmp(route, "/system/password") == 0 && post) systemPassword(c);
    else if (strcmp(route, "/system/names") == 0 && post) systemNames(c);
    else if (strcmp(route, "/system/time") == 0 && post) systemTime(c);
    else if (strcmp(route, "/system/log") == 0 && post) systemLog(c);
    else if (strcmp(route, "/log") == 0 && !post) logSince(c);                                   // (1.5.1)
    else if (strcmp(route, "/system/identify") == 0 && post) systemIdentify(c);
    else if (strcmp(route, "/system/silent") == 0) systemSilent(c, post);                         // (1.6.4)
    else if (strcmp(route, "/system/ble") == 0) systemBle(c, post);                               // (1.15.8)
    else if (strcmp(route, "/system/reboot") == 0 && post) systemReboot(c);
#if GW_IS_LINUX
    else if (strcmp(route, "/system/restart-service") == 0 && post) systemRestartService(c);
    else if (strcmp(route, "/system/shutdown") == 0 && post) systemShutdown(c);
    else if (strcmp(route, "/system/ssh") == 0) systemSsh(c);   // (Pi)
    else if (strcmp(route, "/system/helper") == 0) systemHelper(c);   // (Pi, helper 3)
#endif
    else if (strcmp(route, "/system/board") == 0 && post) systemBoard(c);
    else if (strcmp(route, "/system/factory-reset") == 0 && post) systemFactoryReset(c);
    else if (strcmp(route, "/system/datafs") == 0 && post) systemDatafs(c);           // (1.3.0)
    else if (strcmp(route, "/system/coredump/clear") == 0 && post) systemCoredumpClear(c);
    else if (strcmp(route, "/dl") == 0 && post) dlOffer(c);
    else if (strncmp(route, "/sdcard", 7) == 0 && (route[7] == 0 || route[7] == '/')) sdLater = true;   // (sdcard 1.1.0)
    else if (strcmp(route, "/modules") == 0 && !post) modulesList(c);
    else if (strncmp(route, "/m/", 3) == 0) moduleRoute(c);
    else if (strncmp(route, "/fw", 3) == 0 && (route[3] == 0 || route[3] == '/')) firmware = true;
    else if (strcmp(route, "/console") == 0) {   // (PROTOCOL.md 11.12) the web console
      if (post) consoleLater = consolePrepare(c.in, c.slot >= 0, true, con, r);
      else consoleGet(r);
    }
    else if (extraWeb(route, post, c.in, r, &backupLater)) {}   // (1.3) Wi-Fi networks, health, backup
    else https::error(r, 404, "not found");
  }
  if (consoleLater) consoleRun(con, r);
  if (sdLater && !sdfm::route(route + 7, post, in.as<JsonObjectConst>(), "the web UI", r)) https::error(r, 404, "not found");
  if (backupLater) backupRoute(route + 7, post, in.as<JsonObjectConst>(), "the web UI", r);
  if (firmware && !fwRoute(route + 3, post, in.as<JsonObjectConst>(), ota::By::Web, "the web UI", r))
    https::error(r, 404, "not found");
done:
  secureZero(tok, sizeof tok);
  return https::send(req, r);
}

}  // namespace api
}  // namespace gw
