// ZIGMon ESP32 Gateway - network, time and format settings: the portable checks.
#include "core_netcfg.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "core_util.h"

namespace gw {
namespace netcfg {

// ---- addresses ------------------------------------------------------------------------------

bool isZeroIp(const uint8_t ip[4]) { return !ip[0] && !ip[1] && !ip[2] && !ip[3]; }

static uint32_t u32(const uint8_t b[4]) {
  return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
}

int maskPrefix(const uint8_t mask[4]) {
  uint32_t m = u32(mask);
  int n = 0;
  while (n < 32 && (m & (0x80000000u >> n))) n++;
  // Everything after the first 0 bit must be 0 too.
  uint32_t want = n == 0 ? 0 : (0xFFFFFFFFu << (32 - n));
  return m == want ? n : -1;
}

bool parseMask(const char* s, uint8_t out[4]) {
  uint8_t m[4];
  if (!parseIPv4(s, m)) return false;
  int p = maskPrefix(m);
  if (p < 8 || p > 30) return false;
  memcpy(out, m, 4);
  return true;
}

bool isHostAddr(const uint8_t ip[4]) {
  if (ip[0] == 0 || ip[0] == 127 || ip[0] >= 224) return false;
  if (ip[0] == 169 && ip[1] == 254) return false;
  return true;
}

bool parseDns(const char* s, uint8_t out[4]) {
  uint8_t b[4];
  if (!parseIPv4(s, b) || !isHostAddr(b)) return false;
  memcpy(out, b, 4);
  return true;
}

const char* checkStatic(const uint8_t ip[4], const uint8_t mask[4], const uint8_t gw[4]) {
  int p = maskPrefix(mask);
  if (p < 8 || p > 30) return "mask: a netmask such as 255.255.255.0 (/8 to /30)";
  if (!isHostAddr(ip)) return "IP address: a unicast address such as 192.168.1.50";
  if (!isHostAddr(gw)) return "gateway: a unicast address such as 192.168.1.1";
  uint32_t m = u32(mask), a = u32(ip), g = u32(gw);
  if ((a & ~m) == 0 || (a & ~m) == ~m) return "IP address: that is the network's or the broadcast address";
  if ((a & m) != (g & m)) return "gateway: not in the same subnet as the IP address and mask";
  if ((g & ~m) == 0 || (g & ~m) == ~m) return "gateway: that is the network's or the broadcast address";
  if (a == g) return "gateway: must differ from the gateway's own IP address";
  return nullptr;
}

// ---- names ----------------------------------------------------------------------------------

static bool alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

bool isHostName(const char* s) {
  if (!s || !*s) return false;
  size_t n = strlen(s);
  if (n > 63) return false;
  uint8_t ip[4];
  if (parseIPv4(s, ip)) return true;
  // A name of digits and dots that is not an address ("1.2.3") is a typo, not a host.
  bool allNum = true;
  for (const char* p = s; *p; p++)
    if (!((*p >= '0' && *p <= '9') || *p == '.')) allNum = false;
  if (allNum) return false;
  size_t label = 0;
  char prev = '.';
  for (const char* p = s;; p++) {
    char c = *p;
    if (c == '.' || c == 0) {
      if (label == 0 || prev == '-') return false;
      if (c == 0) break;
      label = 0;
    } else if (alnum(c) || c == '-') {
      if (label == 0 && c == '-') return false;
      if (++label > 63) return false;
    } else {
      return false;
    }
    prev = c;
  }
  return true;
}

bool parsePort(const char* s, uint16_t* out) {
  uint32_t v;
  if (!parseU32(s, &v) || v < 1 || v > 65535 || strlen(s) > 5) return false;
  *out = (uint16_t)v;
  return true;
}

bool parseHttpsUrl(const char* url, char* hostOut, size_t hostCap, uint16_t* port) {
  if (!url || hostCap < 2) return false;
  size_t n = strlen(url);
  if (n > 200 || n < 9) return false;
  for (size_t i = 0; i < n; i++) {
    uint8_t c = (uint8_t)url[i];
    if (c <= 0x20 || c >= 0x7F || c == '"' || c == '\\' || c == '<' || c == '>') return false;
  }
  if (strncmp(url, "https://", 8) != 0) return false;
  const char* h = url + 8;
  size_t hl = 0;
  while (h[hl] && h[hl] != '/' && h[hl] != ':' && h[hl] != '?' && h[hl] != '#') hl++;
  if (hl == 0 || hl >= hostCap) return false;
  memcpy(hostOut, h, hl);
  hostOut[hl] = 0;
  if (!isHostName(hostOut)) return false;
  *port = 443;
  const char* p = h + hl;
  if (*p == ':') {
    char ps[8];
    size_t pl = 0;
    p++;
    while (p[pl] >= '0' && p[pl] <= '9' && pl < 6) pl++;
    if (pl == 0 || pl > 5) return false;
    memcpy(ps, p, pl);
    ps[pl] = 0;
    if (!parsePort(ps, port)) return false;
    p += pl;
  }
  return *p == 0 || *p == '/' || *p == '?';
}

// ---- NTP ------------------------------------------------------------------------------------

const char* const NTP_DEFAULTS[NTP_SERVERS] = {"pool.ntp.org", "time.cloudflare.com", "time.google.com"};

const char* checkNtpList(const char* const servers[], size_t n) {
  if (n > NTP_SERVERS) return "NTP: at most 3 servers";
  size_t used = 0;
  for (size_t i = 0; i < n; i++) {
    const char* s = servers[i] ? servers[i] : "";
    if (!*s) continue;
    if (!isHostName(s)) return "NTP: each server is a host name or an IPv4 address (up to 63 characters)";
    for (size_t j = 0; j < i; j++)
      if (servers[j] && strcasecmp(servers[j], s) == 0) return "NTP: the same server twice";
    used++;
  }
  if (!used) return "NTP: at least one server";
  return nullptr;
}

bool validNtpInterval(uint32_t m) { return m >= NTP_MIN_INTERVAL_MIN && m <= NTP_MAX_INTERVAL_MIN; }

// ---- time zone ------------------------------------------------------------------------------

const char* const TZ_DEFAULT = "CET-1CEST,M3.5.0,M10.5.0/3";

static const TzPreset kZones[] = {
    {"UTC", "UTC0"},
    {"Europe/London", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Europe/Lisbon", "WET0WEST,M3.5.0/1,M10.5.0"},
    {"Europe/Prague", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Berlin", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Paris", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Bratislava", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Warsaw", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Helsinki", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Europe/Kyiv", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Europe/Athens", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Europe/Istanbul", "<+03>-3"},
    {"Europe/Moscow", "MSK-3"},
    {"Africa/Lagos", "WAT-1"},
    {"Africa/Johannesburg", "SAST-2"},
    {"Africa/Nairobi", "EAT-3"},
    {"Asia/Jerusalem", "IST-2IDT,M3.4.4/26,M10.5.0"},
    {"Asia/Dubai", "<+04>-4"},
    {"Asia/Kolkata", "IST-5:30"},
    {"Asia/Bangkok", "<+07>-7"},
    {"Asia/Singapore", "<+08>-8"},
    {"Asia/Shanghai", "CST-8"},
    {"Asia/Tokyo", "JST-9"},
    {"Asia/Seoul", "KST-9"},
    {"Australia/Perth", "AWST-8"},
    {"Australia/Adelaide", "ACST-9:30ACDT,M10.1.0,M4.1.0/3"},
    {"Australia/Brisbane", "AEST-10"},
    {"Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Pacific/Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
    {"Pacific/Honolulu", "HST10"},
    {"America/Anchorage", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"America/Los_Angeles", "PST8PDT,M3.2.0,M11.1.0"},
    {"America/Denver", "MST7MDT,M3.2.0,M11.1.0"},
    {"America/Phoenix", "MST7"},
    {"America/Chicago", "CST6CDT,M3.2.0,M11.1.0"},
    {"America/Mexico_City", "CST6"},
    {"America/New_York", "EST5EDT,M3.2.0,M11.1.0"},
    {"America/Halifax", "AST4ADT,M3.2.0,M11.1.0"},
    {"America/St_Johns", "NST3:30NDT,M3.2.0,M11.1.0"},
    {"America/Sao_Paulo", "<-03>3"},
    {"America/Buenos_Aires", "<-03>3"},
};

const TzPreset* tzPresets(size_t* n) {
  *n = sizeof kZones / sizeof kZones[0];
  return kZones;
}

const char* tzPresetName(const char* tz) {
  if (!tz) return nullptr;
  // Europe/Prague before the other CET cities: it is the default and the first match wins.
  for (const auto& z : kZones)
    if (strcmp(z.tz, tz) == 0) return z.name;
  return nullptr;
}

const char* tzPresetByName(const char* name) {
  if (!name) return nullptr;
  for (const auto& z : kZones)
    if (strcasecmp(z.name, name) == 0) return z.tz;
  return nullptr;
}

static bool digit(char c) { return c >= '0' && c <= '9'; }

// Reads 1..maxDigits digits into *v. False if none.
static bool num(const char*& p, int maxDigits, int* v) {
  int n = 0, x = 0;
  while (digit(*p) && n < maxDigits) { x = x * 10 + (*p - '0'); p++; n++; }
  if (!n || digit(*p)) return false;
  *v = x;
  return true;
}

static bool tzName(const char*& p) {
  if (*p == '<') {
    p++;
    int n = 0;
    while (alnum(*p) || *p == '+' || *p == '-') { p++; n++; }
    if (*p != '>' || n < 3) return false;
    p++;
    return true;
  }
  int n = 0;
  while ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')) { p++; n++; }
  return n >= 3;
}

// [+-]hh[:mm[:ss]] with hh <= maxH.
static bool tzTime(const char*& p, int maxH) {
  if (*p == '+' || *p == '-') p++;
  int h, m;
  if (!num(p, 3, &h) || h > maxH) return false;
  for (int part = 0; part < 2 && *p == ':'; part++) {
    p++;
    if (!digit(p[0]) || !digit(p[1]) || digit(p[2])) return false;
    m = (p[0] - '0') * 10 + (p[1] - '0');
    if (m > 59) return false;
    p += 2;
  }
  return true;
}

// Jn | n | Mm.w.d, then [/time]
static bool tzRule(const char*& p) {
  int v, w, d;
  if (*p == 'J') {
    p++;
    if (!num(p, 3, &v) || v < 1 || v > 365) return false;
  } else if (*p == 'M') {
    p++;
    if (!num(p, 2, &v) || v < 1 || v > 12 || *p != '.') return false;
    p++;
    if (!num(p, 1, &w) || w < 1 || w > 5 || *p != '.') return false;
    p++;
    if (!num(p, 1, &d) || d > 6) return false;
  } else {
    if (!num(p, 3, &v) || v > 365) return false;
  }
  if (*p == '/') {
    p++;
    if (!tzTime(p, 167)) return false;
  }
  return true;
}

const char* checkPosixTz(const char* tz) {
  if (!tz || !*tz) return "time zone: empty";
  if (strlen(tz) > TZ_MAX) return "time zone: at most 63 characters";
  const char* p = tz;
  if (!tzName(p)) return "time zone: the zone's name is 3+ letters, or quoted like <+03>";
  if (!tzTime(p, 24)) return "time zone: after the name comes the offset WEST of UTC, e.g. CET-1 or IST-5:30";
  if (!*p) return nullptr;
  if (!tzName(p)) return "time zone: the summer-time name is 3+ letters, or quoted like <+04>";
  if (*p && *p != ',') {
    if (!tzTime(p, 24)) return "time zone: the summer-time offset, e.g. CEST-2";
  }
  if (!*p) return nullptr;
  if (*p != ',') return "time zone: unexpected text after the summer-time name";
  p++;
  if (!tzRule(p) || *p != ',') return "time zone: the start rule, e.g. ,M3.5.0 (last Sunday of March)";
  p++;
  if (!tzRule(p)) return "time zone: the end rule, e.g. ,M10.5.0/3 (last Sunday of October, 03:00)";
  if (*p) return "time zone: unexpected text at the end";
  return nullptr;
}

// ---- formats --------------------------------------------------------------------------------

bool parseDateOrder(const char* s, uint8_t* out) {
  if (!s) return false;
  if (strcasecmp(s, "dmy") == 0) { *out = DMY; return true; }
  if (strcasecmp(s, "mdy") == 0) { *out = MDY; return true; }
  if (strcasecmp(s, "ymd") == 0) { *out = YMD; return true; }
  return false;
}

const char* dateOrderName(uint8_t o) { return o == MDY ? "mdy" : o == YMD ? "ymd" : "dmy"; }

size_t formatDate(int y, int m, int d, uint8_t order, char* out, size_t cap) {
  int n;
  if (order == MDY) n = snprintf(out, cap, "%02d/%02d/%04d", m, d, y);
  else if (order == YMD) n = snprintf(out, cap, "%04d-%02d-%02d", y, m, d);
  else n = snprintf(out, cap, "%d.%d.%04d", d, m, y);
  return n < 0 ? 0 : (size_t)n;
}

size_t formatTime(int h, int mi, int s, bool h12, char* out, size_t cap) {
  int n;
  if (h12) {
    int hh = h % 12;
    if (hh == 0) hh = 12;
    n = snprintf(out, cap, "%d:%02d:%02d %s", hh, mi, s, h < 12 ? "AM" : "PM");
  } else {
    n = snprintf(out, cap, "%02d:%02d:%02d", h, mi, s);
  }
  return n < 0 ? 0 : (size_t)n;
}

int64_t civilToEpoch(int y, int m, int d, int h, int mi, int s) {
  // Howard Hinnant's days_from_civil.
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const int64_t yoe = y - era * 400;
  const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const int64_t days = era * 146097 + doe - 719468;
  return days * 86400 + h * 3600 + mi * 60 + s;
}

// ---- Wi-Fi radio ----------------------------------------------------------------------------

static const int8_t kTx[] = {78, 76, 74, 68, 60, 52, 44, 34, 28, 20, 8};

const int8_t* txPowerSteps(size_t* n) {
  *n = sizeof kTx;
  return kTx;
}

bool validTxPower(int q) {
  if (q == 0) return true;
  for (int8_t v : kTx)
    if (v == q) return true;
  return false;
}

bool parseTxPowerDbm(const char* s, int* q) {
  if (!s) return false;
  if (strcasecmp(s, "auto") == 0 || strcasecmp(s, "max") == 0) { *q = 0; return true; }
  int whole = 0, frac = 0, nd = 0, nf = 0;
  const char* p = s;
  while (digit(*p) && nd < 3) { whole = whole * 10 + (*p - '0'); p++; nd++; }
  if (!nd) return false;
  if (*p == '.' || *p == ',') {
    p++;
    while (digit(*p) && nf < 2) { frac = frac * 10 + (*p - '0'); p++; nf++; }
    if (!nf) return false;
    if (nf == 1) frac *= 10;
  }
  if (*p) return false;
  // quarter dBm, exact steps only (x.0, x.25, x.5, x.75)
  int hundredths = whole * 100 + frac;
  if (hundredths % 25) return false;
  int v = hundredths / 25;
  if (!validTxPower(v) || v == 0) return false;
  *q = v;
  return true;
}

// ---- whole sections ---------------------------------------------------------------------------

static bool isEmpty(const char* s) { return !s || !*s; }

const char* validateAddr(const AddrInput& in, AddrSettings& out) {
  AddrSettings a;
  memset(&a, 0, sizeof a);
  if (!in.mode || (strcmp(in.mode, "dhcp") != 0 && strcmp(in.mode, "static") != 0))
    return "address: dhcp or static";
  a.dhcp = in.mode[0] == 'd';
  if (!a.dhcp) {
    if (!parseIPv4(in.ip ? in.ip : "", a.ip)) return "IP address: an IPv4 address such as 192.168.1.50";
    if (!parseMask(in.mask ? in.mask : "", a.mask)) return "mask: a netmask such as 255.255.255.0 (/8 to /30)";
    if (!parseIPv4(in.gw ? in.gw : "", a.gw)) return "gateway: an IPv4 address such as 192.168.1.1";
    const char* e = checkStatic(a.ip, a.mask, a.gw);
    if (e) return e;
  } else {
    // Kept for the next switch to static, when they are valid; never an error with DHCP.
    if (!isEmpty(in.ip) && !parseIPv4(in.ip, a.ip)) memset(a.ip, 0, 4);
    if (!isEmpty(in.mask) && !parseIPv4(in.mask, a.mask)) memset(a.mask, 0, 4);
    if (!isEmpty(in.gw) && !parseIPv4(in.gw, a.gw)) memset(a.gw, 0, 4);
  }
  if (!in.dnsMode || (strcmp(in.dnsMode, "auto") != 0 && strcmp(in.dnsMode, "manual") != 0))
    return "DNS: auto or manual";
  a.dnsManual = in.dnsMode[0] == 'm';
  if (a.dnsManual) {
    if (!parseDns(in.dns1 ? in.dns1 : "", a.dns1)) return "DNS 1: an IPv4 address such as 1.1.1.1";
    if (!isEmpty(in.dns2) && strcmp(in.dns2, "0.0.0.0") != 0) {
      if (!parseDns(in.dns2, a.dns2)) return "DNS 2: an IPv4 address, or empty";
      if (memcmp(a.dns1, a.dns2, 4) == 0) memset(a.dns2, 0, 4);
    }
  }
  out = a;
  return nullptr;
}

bool sameAddr(const AddrSettings& a, const AddrSettings& b) {
  if (a.dhcp != b.dhcp || a.dnsManual != b.dnsManual) return false;
  if (!a.dhcp && (memcmp(a.ip, b.ip, 4) || memcmp(a.mask, b.mask, 4) || memcmp(a.gw, b.gw, 4))) return false;
  if (a.dnsManual && (memcmp(a.dns1, b.dns1, 4) || memcmp(a.dns2, b.dns2, 4))) return false;
  return true;
}

const char* validateRadio(const RadioInput& in, RadioSettings& out) {
  RadioSettings r;
  memset(&r, 0, sizeof r);
  if (!in.hostname || !isHostLabel(in.hostname)) return "hostname: a-z, 0-9 and -, up to 32 characters";
  copyStr(r.hostname, sizeof r.hostname, in.hostname);
  int q = 0;
  if (!parseTxPowerDbm(in.txPower ? in.txPower : "auto", &q)) return "TX power: auto, or 2 to 19.5 dBm in the listed steps";
  r.txPower = (int8_t)q;
  r.powerSave = in.powerSave;
  r.httpRedirect = in.httpRedirect;
  out = r;
  return nullptr;
}

const char* validateTime(const TimeInput& in, TimeSettings& out) {
  TimeSettings t;
  memset(&t, 0, sizeof t);
  const char* e = checkNtpList(in.ntp, NTP_SERVERS);
  if (e) return e;
  // Compact: the used servers first, in their order.
  size_t k = 0;
  for (size_t i = 0; i < NTP_SERVERS; i++)
    if (!isEmpty(in.ntp[i])) copyStr(t.ntp[k++], sizeof t.ntp[0], in.ntp[i]);
  if (!validNtpInterval(in.ntpMin)) return "NTP interval: 5 to 1440 minutes";
  t.ntpMin = (uint16_t)in.ntpMin;
  const char* tz = in.tz;
  const char* preset = tzPresetByName(tz);
  if (preset) tz = preset;
  e = checkPosixTz(tz);
  if (e) return e;
  copyStr(t.tz, sizeof t.tz, tz);
  if (!parseDateOrder(in.dateOrder, &t.dateOrder)) return "date format: dmy, mdy or ymd";
  t.h12 = in.h12;
  out = t;
  return nullptr;
}

// ---- safe apply -------------------------------------------------------------------------------

void SafeApply::start(uint32_t nowS, uint32_t timeoutS) {
  active_ = true;
  start_ = nowS;
  timeout_ = timeoutS < GRACE_S + 1 ? GRACE_S + 1 : timeoutS;
}

SafeApply::Action SafeApply::poll(uint32_t nowS, bool connected) {
  if (!active_) return None;
  uint32_t el = nowS - start_;
  if (connected && el >= GRACE_S) {
    active_ = false;
    outcome_ = 1;
    return Commit;
  }
  if (el >= timeout_) {
    active_ = false;
    outcome_ = 2;
    return Revert;
  }
  return None;
}

uint32_t SafeApply::left(uint32_t nowS) const {
  if (!active_) return 0;
  uint32_t el = nowS - start_;
  return el >= timeout_ ? 0 : timeout_ - el;
}

// ---- TLS diagnostics ------------------------------------------------------------------------

const char* mbedtlsErrName(int code) {
  switch (code) {
    case -0x7F00: return "SSL_ALLOC_FAILED (out of memory)";
    case -0x2700: return "X509_CERT_VERIFY_FAILED";
    case -0x7780: return "SSL_FATAL_ALERT_MESSAGE";
    case -0x7280: return "SSL_CONN_EOF";
    case -0x7200: return "SSL_INVALID_RECORD";
    case -0x6C00: return "SSL_INTERNAL_ERROR";
    case -0x7100: return "SSL_BAD_INPUT_DATA";
    case -0x6800: return "SSL_TIMEOUT";
    case -0x6880: return "SSL_WANT_WRITE";
    case -0x6900: return "SSL_WANT_READ";
    case -0x7080: return "SSL_FEATURE_UNAVAILABLE";
    case -0x7000: return "SSL_HANDSHAKE_FAILURE";
    case -0x6E00: return "SSL_BAD_PROTOCOL_VERSION";
    case -0x004C: return "NET_RECV_FAILED";
    case -0x004E: return "NET_SEND_FAILED";
    case -0x0050: return "NET_CONN_RESET";
    case -0x0052: return "NET_UNKNOWN_HOST";
    case -0x0044: return "NET_CONNECT_FAILED";
    case -0x2180: return "X509_INVALID_FORMAT";
    case -0x3B00: return "PK_KEY_INVALID_FORMAT";
    case -0x0034: return "ENTROPY_SOURCE_FAILED";
    default: return "";
  }
}

const char* x509FlagsText(uint32_t flags, char* out, size_t cap) {
  static const struct { uint32_t bit; const char* text; } kBits[] = {
      {0x01, "expired"},          {0x02, "revoked"},           {0x04, "name mismatch"},
      {0x08, "not trusted"},      {0x10, "CRL not trusted"},   {0x20, "CRL expired"},
      {0x40, "missing"},          {0x80, "skipped"},           {0x100, "other"},
      {0x200, "not yet valid"},   {0x400, "CRL future"},       {0x800, "key usage"},
      {0x1000, "ext key usage"},  {0x2000, "NS cert type"},    {0x4000, "bad MD"},
      {0x8000, "bad PK"},         {0x10000, "bad key"},        {0x20000, "CRL bad MD"},
  };
  if (!cap) return out;
  out[0] = 0;
  size_t len = 0;
  for (const auto& b : kBits) {
    if (!(flags & b.bit)) continue;
    int n = snprintf(out + len, cap - len, "%s%s", len ? ", " : "", b.text);
    if (n < 0 || (size_t)n >= cap - len) break;
    len += (size_t)n;
  }
  return out;
}

bool tlsOutOfMemory(int code, const char* name) {
  if (code == MBEDTLS_ALLOC_FAILED || code == -MBEDTLS_ALLOC_FAILED) return true;   // esp-tls keeps it positive
  if (!name) return false;
  return strstr(name, "SSL_SETUP_FAILED") || strstr(name, "NO_MEM") || strstr(name, "ALLOC");
}

}  // namespace netcfg
}  // namespace gw
