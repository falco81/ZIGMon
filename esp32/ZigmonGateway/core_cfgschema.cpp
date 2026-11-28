// ZIGMon ESP32 Gateway - remote configuration's fields (see core_cfgschema.h). Portable.
#include "core_cfgschema.h"

#include <stdio.h>
#include <string.h>

#include "core_netcfg.h"
#include "core_util.h"

namespace gw {
namespace cfg {

const char* typeName(Type t) {
  switch (t) {
    case Type::Text: return "text";
    case Type::Number: return "number";
    case Type::Bool: return "bool";
    case Type::Select: return "select";
    case Type::Ip: return "ip";
    case Type::Secret: return "secret";
    case Type::List: return "list";
  }
  return "text";
}

bool fromModuleType(const char* t, Type* out) {
  static const struct {
    const char* name;
    Type type;
  } kMap[] = {{"text", Type::Text}, {"slug", Type::Text}, {"number", Type::Number}, {"bool", Type::Bool},
              {"select", Type::Select}, {"secret", Type::Secret}, {"password", Type::Secret},
              {"ip", Type::Ip}, {"list", Type::List}};
  if (!t) return false;
  for (const auto& m : kMap)
    if (strcmp(m.name, t) == 0) {
      if (out) *out = m.type;
      return true;
    }
  return false;
}

static bool printable(const char* s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    uint8_t c = (uint8_t)s[i];
    if (c < 0x20 || c == 0x7F) return false;
  }
  return true;
}

bool check(const Field& f, const Value& v, const char* const* opts, size_t nOpts, char* why, size_t cap) {
  auto say = [&](const char* m) {
    copyStr(why, cap, m);
    return false;
  };
  switch (f.type) {
    case Type::Bool:
      return v.kind == Value::Bool ? true : say("true or false");
    case Type::Number: {
      int64_t x;
      if (v.kind == Value::Int) x = v.i;
      else if (v.kind == Value::Float && v.f == (double)(int64_t)v.f) x = (int64_t)v.f;
      else return say("a whole number");
      if (f.hasRange && (x < f.min || x > f.max)) {
        snprintf(why, cap, "%ld to %ld", (long)f.min, (long)f.max);
        return false;
      }
      return true;
    }
    case Type::List:
      if (v.kind != Value::Array || !v.allStrings) return say("a list of names");
      if (f.maxItems && v.n > f.maxItems) {
        snprintf(why, cap, "at most %u", (unsigned)f.maxItems);
        return false;
      }
      if (f.maxLen && v.longest > f.maxLen) {
        snprintf(why, cap, "each at most %u characters", (unsigned)f.maxLen);
        return false;
      }
      return true;
    default:
      break;
  }
  if (v.kind != Value::Str || !v.s) return say("text");
  if (f.type == Type::Select) {
    if (opts) {
      for (size_t i = 0; i < nOpts; i++)
        if (opts[i] && strcmp(opts[i], v.s) == 0) return true;
    } else if (f.options) {
      for (const Option* o = f.options; o->value; o++)
        if (strcmp(o->value, v.s) == 0) return true;
    }
    return say("not one of the choices");
  }
  if (f.type == Type::Ip) {
    uint8_t ip[4];
    if (v.n == 0 || parseIPv4(v.s, ip)) return true;
    return say("an IPv4 address such as 192.168.1.50, or empty");
  }
  // Text, Secret
  if (f.maxLen && v.n > f.maxLen) {
    snprintf(why, cap, "at most %u characters", (unsigned)f.maxLen);
    return false;
  }
  if (!printable(v.s, v.n)) return say("no control characters");
  return true;
}

// ---- the core sections ------------------------------------------------------------------------

#define TXT(k, l, len, h) {k, l, Type::Text, nullptr, 0, 0, false, len, 0, nullptr, h}
#define SEC(k, l, len, h) {k, l, Type::Secret, nullptr, 0, 0, false, len, 0, nullptr, h}
#define IP(k, l, h) {k, l, Type::Ip, nullptr, 0, 0, false, 15, 0, nullptr, h}
#define SEL(k, l, o, h) {k, l, Type::Select, o, 0, 0, false, 0, 0, nullptr, h}
#define BOOL(k, l, h) {k, l, Type::Bool, nullptr, 0, 0, false, 0, 0, nullptr, h}
#define NUM(k, l, mn, mx, u, h) {k, l, Type::Number, nullptr, mn, mx, true, 0, 0, u, h}
#define LIST(k, l, items, len, h) {k, l, Type::List, nullptr, 0, 0, false, len, items, nullptr, h}

static const Option kModes[] = {{"dhcp", "DHCP"}, {"static", "Static"}, {nullptr, nullptr}};
static const Option kDns[] = {{"auto", "Automatic"}, {"manual", "Manual"}, {nullptr, nullptr}};
static const Option kDate[] = {{"dmy", "28.11.2026"}, {"mdy", "11/28/2026"}, {"ymd", "2026-11-28"}, {nullptr, nullptr}};
static const Option kLevels[] = {{"error", "error"}, {"warn", "warn"}, {"info", "info"}, {"debug", "debug"}, {nullptr, nullptr}};

static const Field kWifi[] = {
    TXT("ssid", "Network (SSID)", 32, "The Wi-Fi network to join, 1-32 bytes."),
    SEC("password", "Wi-Fi password", 63,
        "8-63 characters. Empty keeps the stored one. Tried first: back to the old network after 60 s unless connected."),
};
static const Field kNet[] = {
    SEL("mode", "Address", kModes, "DHCP, or a static address (then IP, mask and gateway)."),
    IP("ip", "IP address", "With a static address."),
    IP("mask", "Subnet mask", "With a static address, e.g. 255.255.255.0."),
    IP("gw", "Gateway (router)", "With a static address."),
    SEL("dns_mode", "DNS", kDns, "Automatic (from DHCP, or the router), or the servers below."),
    IP("dns1", "DNS server", "With manual DNS."),
    IP("dns2", "Second DNS server", "With manual DNS; empty: none."),
    SEL("tx_power", "Wi-Fi TX power (dBm)", nullptr, "Lower it when the gateway is close to the router."),
    BOOL("power_save", "Wi-Fi power save", "Modem sleep. Forced on while BLE runs (coexistence needs it)."),
    BOOL("http_redirect", "Redirect http:// to https://", "Off: nothing listens on port 80."),
};
static const Field kTime[] = {
    LIST("ntp", "NTP servers", 3, 63, "Up to 3 host names or IPv4 addresses."),
    NUM("ntp_interval", "NTP interval", 5, 1440, "min", "How often the clock is synchronised."),
    TXT("tz", "Time zone", 63, "A POSIX TZ string (CET-1CEST,M3.5.0,M10.5.0/3), or a name such as Europe/Prague."),
    SEL("date", "Date format", kDate, nullptr),
    BOOL("h12", "12-hour clock", nullptr),
};
// (1.1.0) updates straight from GitHub (core_ghupdate.h, PROTOCOL.md 12)
static const Field kUpdates[] = {
    BOOL("github", "Updates from GitHub",
         "The gateway may check and install new firmware from GitHub itself (signed by the ZIGMon release key). Off by default."),
    TXT("github_url", "GitHub source", 160,
        "The https:// folder that holds firmware.json, ending in /. Empty: the ZIGMon repository's esp32/dist/."),
};
static const Field kSystem[] = {
    TXT("name", "Name shown in ZIGMon", 40, nullptr),
    TXT("hostname", "Hostname (mDNS)", 32, "a-z, 0-9 and -: <hostname>.local"),
    SEL("log_level", "Log level", kLevels, nullptr),
};

const Section* coreSections(size_t* n) {
  static Section s[5];
  s[0] = {"wifi", "Wi-Fi", kWifi, sizeof kWifi / sizeof kWifi[0]};
  s[1] = {"net", "Network", kNet, sizeof kNet / sizeof kNet[0]};
  s[2] = {"time", "Time", kTime, sizeof kTime / sizeof kTime[0]};
  s[3] = {"system", "System", kSystem, sizeof kSystem / sizeof kSystem[0]};
  s[4] = {"updates", "Updates", kUpdates, sizeof kUpdates / sizeof kUpdates[0]};
  *n = 5;
  return s;
}

const Section* coreSection(const char* id) {
  size_t n;
  const Section* s = coreSections(&n);
  for (size_t i = 0; i < n; i++)
    if (id && strcmp(s[i].id, id) == 0) return &s[i];
  return nullptr;
}

const Field* findField(const Section& s, const char* key) {
  for (size_t i = 0; i < s.count; i++)
    if (key && strcmp(s.fields[i].key, key) == 0) return &s.fields[i];
  return nullptr;
}

// ---- errors back to fields ------------------------------------------------------------------------

struct Prefix {
  const char* section;
  const char* prefix;
  const char* key;
};
// The wording of core_netcfg.cpp and core_settings.cpp; the longer prefix first.
static const Prefix kPrefixes[] = {
    {"net", "address:", "mode"},       {"net", "IP address", "ip"},       {"net", "mask", "mask"},
    {"net", "gateway", "gw"},          {"net", "DNS 1", "dns1"},          {"net", "DNS 2", "dns2"},
    {"net", "DNS", "dns_mode"},        {"net", "TX power", "tx_power"},   {"net", "a field", nullptr},
    {"time", "NTP interval", "ntp_interval"}, {"time", "ntp_interval", "ntp_interval"},
    {"time", "NTP", "ntp"},            {"time", "ntp", "ntp"},            {"time", "time zone", "tz"},
    {"time", "date format", "date"},
    {"wifi", "SSID", "ssid"},          {"wifi", "a WPA password", "password"}, {"wifi", "password", "password"},
    {"system", "hostname", "hostname"}, {"system", "name", "name"},   {"system", "level", "log_level"},
};

static bool startsWith(const char* s, const char* p) { return strncmp(s, p, strlen(p)) == 0; }

const char* errorKey(const char* sectionId, const char* err, const char* const* keys, size_t nKeys) {
  if (!err || !sectionId) return nullptr;
  for (const auto& p : kPrefixes)
    if (strcmp(p.section, sectionId) == 0 && startsWith(err, p.prefix)) return p.key;
  // A module's own wording: "<key>: ..." or "<key> 5: ..." - the longest key that matches.
  const char* best = nullptr;
  size_t bestLen = 0;
  for (size_t i = 0; i < nKeys; i++) {
    const char* k = keys[i];
    size_t n = k ? strlen(k) : 0;
    if (!n || n <= bestLen || strncmp(err, k, n) != 0) continue;
    char next = err[n];
    if (next == ':' || next == ' ' || next == 0) {
      best = k;
      bestLen = n;
    }
  }
  return best;
}

void secretHint(const char* secret, char out[5]) {
  size_t n = secret ? strlen(secret) : 0;
  if (n < 6) {
    out[0] = 0;
    return;
  }
  out[0] = '.';
  out[1] = '.';
  out[2] = secret[n - 2];
  out[3] = secret[n - 1];
  out[4] = 0;
}

void hintFromMask(const char* masked, bool* set, char out[5]) {
  out[0] = 0;
  *set = masked && *masked && strcmp(masked, "not set") != 0;
  const char* p = masked ? strstr(masked, "(..") : nullptr;
  if (p && p[3] && p[4] && p[5] == ')') {
    out[0] = '.';
    out[1] = '.';
    out[2] = p[3];
    out[3] = p[4];
    out[4] = 0;
  }
}

}  // namespace cfg
}  // namespace gw
