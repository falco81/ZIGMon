// ZIGMon ESP32 Gateway - network, time and format settings: the portable checks (no Arduino
// dependency; unit-tested natively in esp32/tests). The firmware keeps every clock in UTC epoch
// seconds; the time zone and the formats only change how a time is shown.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace netcfg {

// ---- addresses ------------------------------------------------------------------------------
bool isZeroIp(const uint8_t ip[4]);
// Prefix length of a contiguous netmask (255.255.255.0 -> 24), or -1.
int maskPrefix(const uint8_t mask[4]);
// A netmask usable for a host: contiguous, /8 to /30.
bool parseMask(const char* s, uint8_t out[4]);
// A unicast host address: not 0.x, 127.x, 169.254.x (link-local), multicast or broadcast.
bool isHostAddr(const uint8_t ip[4]);
// A DNS server address (as isHostAddr).
bool parseDns(const char* s, uint8_t out[4]);
// Static addressing. nullptr when ip/mask/gw fit together, else the reason (user-facing).
const char* checkStatic(const uint8_t ip[4], const uint8_t mask[4], const uint8_t gw[4]);

// ---- names ----------------------------------------------------------------------------------
// A DNS name (labels of [A-Za-z0-9-], 1-63 each, no leading/trailing '-', 1-63 bytes in all;
// a trailing dot is not allowed) or a dotted IPv4 address.
bool isHostName(const char* s);
// TCP port 1-65535.
bool parsePort(const char* s, uint16_t* out);
// https://host[:port][/path...] -> host (into hostOut) and port (443 by default). At most
// 200 bytes, printable ASCII without spaces, quotes or backslashes.
bool parseHttpsUrl(const char* url, char* hostOut, size_t hostCap, uint16_t* port);

// ---- NTP ------------------------------------------------------------------------------------
static const size_t NTP_SERVERS = 3;
static const size_t NTP_NAME_MAX = 63;
static const uint16_t NTP_MIN_INTERVAL_MIN = 5;
static const uint16_t NTP_MAX_INTERVAL_MIN = 1440;
static const uint16_t NTP_DEFAULT_INTERVAL_MIN = 60;
extern const char* const NTP_DEFAULTS[NTP_SERVERS];
// Up to 3 names, "" = unused; at least one, each isHostName(), no duplicates. nullptr if OK.
const char* checkNtpList(const char* const servers[], size_t n);
bool validNtpInterval(uint32_t minutes);

// ---- time zone ------------------------------------------------------------------------------
static const size_t TZ_MAX = 63;
extern const char* const TZ_DEFAULT;          // Europe/Prague
// POSIX TZ ("CET-1CEST,M3.5.0,M10.5.0/3", "<+03>-3", "UTC0"): nullptr if it parses, else why.
const char* checkPosixTz(const char* tz);
struct TzPreset {
  const char* name;   // IANA name the UI shows
  const char* tz;     // POSIX string the ESP uses
};
const TzPreset* tzPresets(size_t* n);
// The preset's name for this POSIX string, or nullptr (a custom zone).
const char* tzPresetName(const char* tz);
// The POSIX string of the preset with this IANA name (case-insensitive), or nullptr.
const char* tzPresetByName(const char* name);

// ---- formats --------------------------------------------------------------------------------
enum DateOrder : uint8_t { DMY = 0, MDY = 1, YMD = 2 };
bool parseDateOrder(const char* s, uint8_t* out);   // "dmy" | "mdy" | "ymd"
const char* dateOrderName(uint8_t order);           // the same, "dmy" for anything else
// "28.11.2026" (DMY), "11/28/2026" (MDY), "2026-11-28" (YMD). Returns the length.
size_t formatDate(int year, int month, int day, uint8_t order, char* out, size_t cap);
// "14:03:05" or "2:03:05 PM". Returns the length.
size_t formatTime(int hour, int minute, int second, bool h12, char* out, size_t cap);
// Seconds since 1970 of a civil date-time taken as UTC (for the local offset: local - UTC).
int64_t civilToEpoch(int year, int month, int day, int hour, int minute, int second);

// ---- Wi-Fi radio ----------------------------------------------------------------------------
// TX power in quarter dBm, as the driver's wifi_power_t; 0 = the driver's default (maximum).
const int8_t* txPowerSteps(size_t* n);       // 78 (19.5 dBm) down to 8 (2 dBm)
bool validTxPower(int quarterDbm);           // 0 or one of the steps
// "auto" -> 0, "19.5" / "19,5" / "17" -> quarter dBm of a step. False for anything else.
bool parseTxPowerDbm(const char* s, int* quarterDbm);

// ---- whole sections: one validate function each ------------------------------------------
// The web UI, the CLI and (1.0.3) ZIGMon's remote configuration all go through these, so a
// setting is checked the same way wherever it comes from. Each returns nullptr when the input
// is valid (and fills out), else a user-facing reason; out is untouched on error.

// Addressing and DNS. Strings are as typed ("" = empty); mode "dhcp" | "static",
// dnsMode "auto" | "manual". With DHCP, ip/mask/gw are ignored (kept as given if they parse).
// Manual DNS works with DHCP too (it overrides the DHCP-provided servers).
struct AddrInput {
  const char* mode;
  const char* ip;
  const char* mask;
  const char* gw;
  const char* dnsMode;
  const char* dns1;
  const char* dns2;   // optional
};
struct AddrSettings {
  bool dhcp;
  uint8_t ip[4], mask[4], gw[4];
  bool dnsManual;
  uint8_t dns1[4], dns2[4];   // dns2 0.0.0.0 = none
};
const char* validateAddr(const AddrInput& in, AddrSettings& out);
bool sameAddr(const AddrSettings& a, const AddrSettings& b);

// Hostname (an RFC 1123 label), the TX power ("auto" or dBm), power save, the :80 redirect.
struct RadioInput {
  const char* hostname;
  const char* txPower;       // "auto" | "19.5" | ...
  bool powerSave;
  bool httpRedirect;
};
struct RadioSettings {
  char hostname[33];
  int8_t txPower;            // quarter dBm, 0 = the driver's default
  bool powerSave;
  bool httpRedirect;
};
const char* validateRadio(const RadioInput& in, RadioSettings& out);

// NTP, the time zone and the display formats.
struct TimeInput {
  const char* ntp[NTP_SERVERS];   // "" = unused
  uint32_t ntpMin;
  const char* tz;                 // POSIX string, or a preset's IANA name ("Europe/Prague")
  const char* dateOrder;          // "dmy" | "mdy" | "ymd"
  bool h12;
};
struct TimeSettings {
  char ntp[NTP_SERVERS][64];
  uint16_t ntpMin;
  char tz[64];
  uint8_t dateOrder;
  bool h12;
};
const char* validateTime(const TimeInput& in, TimeSettings& out);

// ---- safe apply ---------------------------------------------------------------------------
// A network change (Wi-Fi, address, DNS, TX power) is tried first and kept only if the gateway
// is connected again within the timeout; otherwise the previous settings come back. The
// firmware calls poll() from loop(); nothing is saved to NVS before Commit.
class SafeApply {
 public:
  enum Action : uint8_t { None, Commit, Revert };
  static const uint32_t TIMEOUT_S = 60;
  static const uint32_t GRACE_S = 4;   // a link that is still up right after the change does not count

  void start(uint32_t nowS, uint32_t timeoutS = TIMEOUT_S);
  // connected: the station has an IP address. Returns what to do now (once).
  Action poll(uint32_t nowS, bool connected);
  void cancel() { active_ = false; }
  bool active() const { return active_; }
  uint32_t left(uint32_t nowS) const;
  // The last outcome, for the UI: 0 none yet, 1 kept, 2 reverted.
  uint8_t outcome() const { return outcome_; }

 private:
  bool active_ = false;
  uint32_t start_ = 0, timeout_ = TIMEOUT_S;
  uint8_t outcome_ = 0;
};

// ---- TLS diagnostics ------------------------------------------------------------------------
static const int MBEDTLS_ALLOC_FAILED = -0x7F00;    // MBEDTLS_ERR_SSL_ALLOC_FAILED
// Short name of an mbedTLS error code (negative), "" if not a known one.
const char* mbedtlsErrName(int code);
// The X.509 verify flags in words ("expired, not trusted"); "" for 0. Returns out.
const char* x509FlagsText(uint32_t flags, char* out, size_t cap);
// Did this TLS failure come from a lack of memory? (mbedTLS -0x7F00, ESP_ERR_NO_MEM, or the
// esp-tls name ESP_ERR_MBEDTLS_SSL_SETUP_FAILED, which mbedtls_ssl_setup() fails with.)
bool tlsOutOfMemory(int mbedtlsCode, const char* espErrName);

}  // namespace netcfg
}  // namespace gw
