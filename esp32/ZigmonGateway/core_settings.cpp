// ZIGMon ESP32 Gateway - settings sections as JSON (see core_settings.h).
#include "core_settings.h"
#include "gw_config.h"
#if GW_IS_LINUX
#include <string>
#include <thread>

#include "linux_platform.h"
#endif

#include "core_config.h"
#include "core_eth.h"
#include "core_https.h"
#include "core_json.h"
#include "core_log.h"
#include "core_memdiag.h"
#include "core_net.h"
#include "core_netcfg.h"
#include "core_sys.h"
#include "core_util.h"
#include "core_wifimode.h"
#include "gw_config.h"

namespace gw {
namespace settings {

namespace {

void ipStr(const uint8_t b[4], char out[16]) { snprintf(out, 16, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]); }

// "" for 0.0.0.0 (copied into the document: t is not a literal)
void putIp(JsonObject o, const char* key, const uint8_t b[4]) {
  char t[16];
  if (netcfg::isZeroIp(b)) t[0] = 0;
  else ipStr(b, t);
  o[key] = t;
}

// A string field: def when missing; *bad when present but not a string or too long.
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

bool optBool(JsonObjectConst in, const char* key, bool def, bool* bad) {
  JsonVariantConst v = in[key];
  if (v.isNull()) return def;
  if (!v.is<bool>()) {
    *bad = true;
    return def;
  }
  return v.as<bool>();
}

void txStr(int8_t q, char out[8]) {
  if (!q) snprintf(out, 8, "auto");
  else if (q % 4 == 0) snprintf(out, 8, "%d", q / 4);
  else snprintf(out, 8, "%d.%02d", q / 4, (q % 4) * 25);
}

}  // namespace

// ---- network ------------------------------------------------------------------------------------

void netGet(JsonObject o) {
  NetConfig& n = config::net();
  JsonObject s = o["settings"].to<JsonObject>();
  s["mode"] = n.dhcp ? "dhcp" : "static";
  putIp(s, "ip", n.ip);
  putIp(s, "mask", n.mask);
  putIp(s, "gw", n.gw);
  s["dns_mode"] = n.dnsManual ? "manual" : "auto";
  putIp(s, "dns1", n.dns);
  putIp(s, "dns2", n.dns2);
  s["hostname"] = n.hostname;
  char tx[8];
  txStr(n.txPower, tx);
  s["tx_power"] = tx;
  s["power_save"] = n.powerSave;
  s["http_redirect"] = n.httpRedirect;
  net::statusJson(o["status"].to<JsonObject>());
  net::pendingJson(o["pending"].to<JsonObject>());
  JsonArray steps = o["tx_steps"].to<JsonArray>();
  size_t k = 0;
  const int8_t* st = netcfg::txPowerSteps(&k);
  for (size_t i = 0; i < k; i++) {
    txStr(st[i], tx);
    steps.add(tx);
  }
  o["sleep_forced"] = net::sleepForced();
  o["redirect_running"] = https::redirectRunning();
  eth::netJson(o["eth"].to<JsonObject>());   // (Ethernet) additive
}

int netSet(JsonObjectConst in, const char* source, String& err) {
  // (Ethernet) {"eth":{priority, mode, ip, ...}}: Ethernet's own section, on its own
  JsonVariantConst ev = in["eth"];
  if (!ev.isNull()) {
    if (!ev.is<JsonObjectConst>() || in.size() != 1) { err = "eth: an object, sent on its own"; return 400; }
    return eth::settingsSet(ev.as<JsonObjectConst>(), source, err);
  }
  NetConfig& cur = config::net();
  char ip[16], mask[16], gwS[16], d1[16], d2[16], tx[8];
  ipStr(cur.ip, ip);
  ipStr(cur.mask, mask);
  ipStr(cur.gw, gwS);
  ipStr(cur.dns, d1);
  ipStr(cur.dns2, d2);
  txStr(cur.txPower, tx);
  bool bad = false;
  netcfg::AddrInput ai;
  ai.mode = opt(in, "mode", 8, cur.dhcp ? "dhcp" : "static", &bad);
  ai.ip = opt(in, "ip", 15, ip, &bad);
  ai.mask = opt(in, "mask", 15, mask, &bad);
  ai.gw = opt(in, "gw", 15, gwS, &bad);
  ai.dnsMode = opt(in, "dns_mode", 8, cur.dnsManual ? "manual" : "auto", &bad);
  ai.dns1 = opt(in, "dns1", 15, d1, &bad);
  ai.dns2 = opt(in, "dns2", 15, d2, &bad);
  // tx_power: "auto", "19.5" or a number of dBm
  char txIn[16];   // "%g" of a float: up to 13 characters
  JsonVariantConst tv = in["tx_power"];
  if (tv.is<float>() && !tv.is<const char*>()) snprintf(txIn, sizeof txIn, "%g", tv.as<float>());
  else copyStr(txIn, sizeof txIn, opt(in, "tx_power", 8, tx, &bad));
  netcfg::RadioInput ri;
  ri.hostname = opt(in, "hostname", 32, cur.hostname, &bad);
  ri.txPower = txIn;
  ri.powerSave = optBool(in, "power_save", cur.powerSave, &bad);
  ri.httpRedirect = optBool(in, "http_redirect", cur.httpRedirect, &bad);
  if (bad) { err = "a field has the wrong type or is too long"; return 400; }

  netcfg::AddrSettings now, next;
  netcfg::RadioSettings radio;
  const char* e = netcfg::validateAddr(ai, next);
  if (!e) e = netcfg::validateRadio(ri, radio);
  if (e) { err = e; return 400; }
  if (net::pending()) {
    err = String("a network change is being tried: wait ") + net::pendingLeft() + " s";
    return 409;
  }
  now.dhcp = cur.dhcp;
  memcpy(now.ip, cur.ip, 4);
  memcpy(now.mask, cur.mask, 4);
  memcpy(now.gw, cur.gw, 4);
  now.dnsManual = cur.dnsManual;
  memcpy(now.dns1, cur.dns, 4);
  memcpy(now.dns2, cur.dns2, 4);

  NetConfig n = cur;
  n.dhcp = next.dhcp;
  memcpy(n.ip, next.ip, 4);
  memcpy(n.mask, next.mask, 4);
  memcpy(n.gw, next.gw, 4);
  n.dnsManual = next.dnsManual;
  memcpy(n.dns, next.dns1, 4);
  memcpy(n.dns2, next.dns2, 4);
  bool hostChanged = strcmp(radio.hostname, cur.hostname) != 0;
#if GW_IS_LINUX
  if (hostChanged && radio.hostname[0]) {   // (Pi) the same name for Raspberry Pi OS (SSH, avahi), through the root helper
    std::string h = radio.hostname;
    std::thread([h] {
      JsonDocument a(jsonAlloc());
      a["name"] = h.c_str();
      char why[160];
      if (gwLinuxHelper("hostname", a.as<JsonObjectConst>(), nullptr, why, sizeof why)) LOGI("net", "Raspberry Pi OS's host name: %s", h.c_str());
      else LOGW("net", "Raspberry Pi OS's host name stays as it was: %s", why);
    }).detach();
  }
#endif
  if (hostChanged && strcmp(cur.name, cur.hostname) == 0) copyStr(n.name, sizeof n.name, radio.hostname);
  copyStr(n.hostname, sizeof n.hostname, radio.hostname);
  n.txPower = radio.txPower;
  n.powerSave = radio.powerSave;
  n.httpRedirect = radio.httpRedirect;

  bool netChange = !netcfg::sameAddr(now, next) || n.txPower != cur.txPower;
  if (netChange) {
    // Hostname, power save and the redirect ride along; all of it is saved once connected.
    if (!net::safeApply(n, source, err)) return 409;   // the deferred apply also does the redirect
    return 0;
  }
  bool redirectChanged = n.httpRedirect != cur.httpRedirect;
  cur = n;
  if (!config::saveNet()) { err = "could not save"; return 500; }
  net::applyRadio();
  if (hostChanged) defer(Deferred::MdnsRestart, 500);
  if (redirectChanged) https::applyRedirect();   // the :80 server, not the one answering this
  LOGI("net", "settings changed (%s)", source);
  return 0;
}

// ---- time ---------------------------------------------------------------------------------------

void timeGet(JsonObject o) {
  TimeConfig& t = config::timeCfg();
  JsonObject s = o["settings"].to<JsonObject>();
  JsonArray ntp = s["ntp"].to<JsonArray>();
  for (size_t i = 0; i < 3; i++) ntp.add(t.ntp[i]);
  s["ntp_interval"] = t.ntpMin;
  s["tz"] = t.tz;
  const char* pn = netcfg::tzPresetName(t.tz);
  s["tz_name"] = pn ? pn : "";
  s["date"] = netcfg::dateOrderName(t.dateOrder);
  s["h12"] = t.h12;
  uint32_t now = nowUnix();
  o["now"] = now;
  o["set"] = clockSet();
  o["local"] = net::formatLocal(now);
  o["tz_off"] = clockSet() ? net::localOffset(now) : 0;
  o["last_sync"] = net::lastSync();
  o["syncs"] = net::syncCount();
#if GW_IS_LINUX
  // (Pi) Raspberry Pi OS keeps the clock (systemd-timesyncd) and has its own zone: shown, and set with the gateway's
  {
    JsonObject sy = o["system"].to<JsonObject>();
    int rc = 0;
    std::string v = gwLinuxRun({"timedatectl", "show", "-p", "Timezone", "-p", "NTPSynchronized", "-p", "NTP"}, &rc, 5);
    auto val = [&](const char* k) -> std::string {
      size_t p = v.find(std::string(k) + "=");
      if (p == std::string::npos) return "";
      size_t e = v.find('\n', p);
      return v.substr(p + strlen(k) + 1, e == std::string::npos ? std::string::npos : e - p - strlen(k) - 1);
    };
    sy["timezone"] = val("Timezone").c_str();
    sy["ntp_service"] = "systemd-timesyncd";
    sy["ntp_on"] = val("NTP") == "yes";
    sy["synced"] = val("NTPSynchronized") == "yes";
    std::string srv = gwLinuxRun({"timedatectl", "show-timesync", "-p", "ServerName", "--value"}, &rc, 5);
    while (!srv.empty() && (srv.back() == '\n' || srv.back() == ' ')) srv.pop_back();
    sy["server"] = srv.c_str();
  }
#endif
  JsonArray z = o["zones"].to<JsonArray>();
  size_t n = 0;
  const netcfg::TzPreset* p = netcfg::tzPresets(&n);
  for (size_t i = 0; i < n; i++) {
    JsonArray e = z.add<JsonArray>();
    e.add(p[i].name);
    e.add(p[i].tz);
  }
}

int timeSet(JsonObjectConst in, const char* source, String& err) {
  TimeConfig& cur = config::timeCfg();
  bool bad = false;
  netcfg::TimeInput ti;
  JsonVariantConst nv = in["ntp"];
  for (size_t i = 0; i < 3; i++) ti.ntp[i] = cur.ntp[i];
  if (!nv.isNull()) {
    if (!nv.is<JsonArrayConst>() || nv.size() > 3) { err = "ntp: up to 3 server names"; return 400; }
    for (size_t i = 0; i < 3; i++) {
      const char* s = i < nv.size() ? nv[i].as<const char*>() : "";
      if (!s || strlen(s) > netcfg::NTP_NAME_MAX) { err = "ntp: each a name of up to 63 characters"; return 400; }
      ti.ntp[i] = s;
    }
  }
  JsonVariantConst iv = in["ntp_interval"];
  ti.ntpMin = cur.ntpMin;
  if (!iv.isNull()) {
    if (!iv.is<int>() || iv.as<int>() < 0) { err = "ntp_interval: minutes"; return 400; }
    ti.ntpMin = (uint32_t)iv.as<int>();
  }
  ti.tz = opt(in, "tz", netcfg::TZ_MAX, cur.tz, &bad);
  ti.dateOrder = opt(in, "date", 4, netcfg::dateOrderName(cur.dateOrder), &bad);
  ti.h12 = optBool(in, "h12", cur.h12, &bad);
  if (bad) { err = "a field has the wrong type or is too long"; return 400; }
  netcfg::TimeSettings next;
  const char* e = netcfg::validateTime(ti, next);
  if (e) { err = e; return 400; }
  bool ntpChanged = memcmp(next.ntp, cur.ntp, sizeof cur.ntp) != 0 || next.ntpMin != cur.ntpMin;
#if GW_IS_LINUX
  bool tzChanged = strcmp(next.tz, cur.tz) != 0;   // (1.15.0) the system's zone only when it changed
#endif
  cur = next;
  if (!config::saveTime()) { err = "could not save"; return 500; }
  net::applyTime();   // zone and formats at once; SNTP restarted (asks now)
  LOGI("time", "settings changed (%s): %s%s", source, cur.tz, ntpChanged ? ", NTP servers/interval" : "");
#if GW_IS_LINUX
  // (Pi) the same zone for Raspberry Pi OS, through the root helper (timedatectl), in the background
  const char* zn = netcfg::tzPresetName(cur.tz);
  if (tzChanged && zn && *zn) {
    std::string zone = zn;
    std::thread([zone] {
      JsonDocument a(jsonAlloc());
      a["zone"] = zone.c_str();
      char why[160];
      if (gwLinuxHelper("timezone", a.as<JsonObjectConst>(), nullptr, why, sizeof why))
        LOGI("time", "Raspberry Pi OS's time zone: %s", zone.c_str());
      else
        LOGW("time", "Raspberry Pi OS's time zone stays as it was: %s", why);
    }).detach();
  }
#endif
  return 0;
}

void formatJson(JsonObject o) {
  TimeConfig& t = config::timeCfg();
  o["date"] = netcfg::dateOrderName(t.dateOrder);
  o["h12"] = t.h12;
  o["tz_off"] = clockSet() ? net::localOffset(nowUnix()) : 0;
}

// ---- Wi-Fi --------------------------------------------------------------------------------------

int wifiSet(JsonObjectConst in, const char* source, String& err) {
  bool okS, okP;
  const char* ssid = jstr(in, "ssid", 32, &okS);
  const char* pass = jstr(in, "password", 63, &okP);
  if (!okS || !*ssid) { err = "SSID: 1 to 32 bytes"; return 400; }
  if (!okP) { err = "password: at most 63 characters"; return 400; }
  size_t pl = strlen(pass);
  if (pl && pl < 8) { err = "a WPA password has at least 8 characters"; return 400; }
  NetConfig& cur = config::net();
  NetConfig n = cur;
  bool sameNet = strcmp(cur.ssid, ssid) == 0;
  // An empty password keeps the stored one for the same network ("unchanged").
  bool keep = pl == 0 && sameNet && !(in["open"] | false);
  copyStr(n.ssid, sizeof n.ssid, ssid);
  if (!keep) copyStr(n.pass, sizeof n.pass, pass);
  // (1.0.1 clients) the address may still come with it; the Network page sends it separately.
  if (!in["dhcp"].isNull()) {
    if (in["dhcp"] | true) {
      n.dhcp = true;
    } else {
      netcfg::AddrInput ai{"static", jstr(in, "ip", 15), jstr(in, "mask", 15), jstr(in, "gw", 15),
                           *jstr(in, "dns", 15) ? "manual" : "auto", jstr(in, "dns", 15), ""};
      netcfg::AddrSettings a;
      const char* e = netcfg::validateAddr(ai, a);
      if (e) { err = e; return 400; }
      n.dhcp = false;
      memcpy(n.ip, a.ip, 4);
      memcpy(n.mask, a.mask, 4);
      memcpy(n.gw, a.gw, 4);
      n.dnsManual = a.dnsManual;
      memcpy(n.dns, a.dns1, 4);
    }
  }
  if (!net::safeApply(n, source, err)) return 409;
  secureZero(&n, sizeof n);
  LOGI("wifi", "settings changed (%s)", source);
  return 0;
}

// ---- (1.3.0) the Wi-Fi mode ---------------------------------------------------------------------

namespace {
uint32_t snifferNeed() {
  return mem::costOf(memwatch::C_SNIFFER) + (net::wifiOff() ? mem::costOf(memwatch::C_WIFI) : 0);
}
// RAM_SHORT with the numbers
String ramWhy() {
  char b[220];
  memwatch::shortText(b, sizeof b, memwatch::costName(memwatch::C_SNIFFER), mem::costBefore(), snifferNeed());
  return String(b);
}

wifimode::Facts facts() {
  NetConfig& c = config::net();
  wifimode::Facts f;
  f.ethAvailable = eth::available() && eth::started();
  f.ethUp = eth::up();
  f.wifiConfigured = c.ssid[0] != 0;
  f.wifiConnected = net::wifiConnected();
  f.priority = c.eth.priority;
  // (1.3.0, RAM) the sniffer's internal RAM, and the radio's when it is off now (eth_only, parked)
  f.ramShortBy = c.sniffer ? 0 : memwatch::shortBy(mem::costBefore(), snifferNeed());
  return f;
}
}  // namespace

void wifiModeJson(JsonObject o) {
  uint8_t r = net::radioState();
  o["mode"] = wifimode::name(net::wifiMode());
  o["radio"] = wifimode::radioName(r);
  wifimode::Facts f = facts();
  uint8_t p;
  bool sn;
  const char* why = wifimode::plan(wifimode::M_OFF, f, &p, &sn);
  o["off_ok"] = why == nullptr;
  o["off_why"] = why ? why : "";
  why = wifimode::plan(wifimode::M_SNIFFER, f, &p, &sn);
  o["sniffer_ok"] = why == nullptr;
  if (why == wifimode::RAM_SHORT) o["sniffer_why"] = ramWhy();
  else o["sniffer_why"] = why ? why : "";
  o["sniffer_kind"] = why ? "" : f.ethUp && eth::usesEth(f.priority) ? "hop" : "same";
  o["eth_up"] = f.ethUp;
  o["eth_available"] = f.ethAvailable;
}

int wifiModeSet(const char* mode, const char* source, String& err) {
  uint8_t want;
  if (!mode || !wifimode::parse(mode, &want)) { err = "mode: off, client or sniffer"; return 400; }
  NetConfig& cur = config::net();
  if (wifimode::modeOf(cur.eth.priority, cur.sniffer) == want) return 0;
  uint8_t prio;
  bool sniffer;
  const char* why = wifimode::plan(want, facts(), &prio, &sniffer);
  if (why == wifimode::RAM_SHORT) { err = ramWhy(); LOGW("wifi", "sniffer refused: %s", err.c_str()); return 409; }
  if (why) { err = why; return 409; }
  if (net::pending()) {
    err = String("a network change is being tried: wait ") + net::pendingLeft() + " s";
    return 409;
  }
  if (prio != cur.eth.priority) {
    // the priority changes (Off is eth_only): tried first, back after 60 s unless the gateway has an address
    NetConfig n = cur;
    n.eth.priority = prio;
    n.sniffer = sniffer;
    if (!net::safeApply(n, source, err)) return 409;
    secureZero(&n, sizeof n);
  } else {
    // the sniffer on or off with the same priority: the network stays as it is (core_wifimode.h)
    cur.sniffer = sniffer;
    if (!config::saveNet()) { err = "could not save"; return 500; }
  }
  LOGI("wifi", "Wi-Fi mode %s (%s)", wifimode::name(want), source);
  return 0;
}

}  // namespace settings
}  // namespace gw
