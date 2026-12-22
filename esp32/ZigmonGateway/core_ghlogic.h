// ZIGMon ESP32 Gateway - updates from GitHub (1.1.0, PROTOCOL.md 12): the portable rules,
// unit-tested natively. core_ghupdate.cpp does the network, the task and the settings around them.
//
// What is fetched, from the source URL (default: esp32/dist/ of the ZIGMon repository on main,
// through raw.githubusercontent.com), is what tools/build-firmware.sh writes and
// tools/make-release.sh signs:
//   firmware.json       {"product":"ZIGMon Gateway","name":"ZigmonGateway","version":"1.1.0",
//                        "proto":1,"builds":[{"chip":"esp32s3","file":"...bin","size":N,
//                        "sha256":"<hex>","build":N,...}],...}
//   firmware.json.sig   its Ed25519 signature (64 raw bytes) by the release key, which is
//                       compiled in (RELEASE_KEY: deploy/release-keys/zigmon-release-1.pub)
// Nothing in firmware.json is believed before its signature checks; the image then has to be
// exactly the size and SHA-256 it names, for this chip, carrying the marker of that version.
// (Ethernet) Every build names its board ("board":"generic" or "slzb-06mg26u"; missing, or the old
// object of Arduino IDE words, means generic). "builds" holds one build per chip, the generic one,
// as every reader has always taken it; the other boards' builds are in "board_builds", which older
// readers skip. A gateway picks the one build of its chip AND board: never the other board's image.
#pragma once

#include "efr_modes.h"   // (radio modes) efr::ThirdParty, a plain struct

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace gh {

// The release public key (Ed25519, 32 bytes) - the one ZIGMon's packages are signed with.
extern const uint8_t RELEASE_KEY[32];

static const char* const DEFAULT_URL = "https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/dist/";
static const size_t URL_MAX = 160;              // the source URL, bytes
static const size_t MANIFEST_MAX = 16384;       // firmware.json, bytes
static const size_t SIG_LEN = 64;

// nullptr when url is a source URL this takes (https://, a host without user info, no spaces,
// quotes or control characters, ending in '/', at most URL_MAX bytes), else why.
const char* urlProblem(const char* url);
// base + file into out (file: [A-Za-z0-9._-], 1-80 characters, not starting with '.').
bool joinUrl(const char* base, const char* file, char* out, size_t cap);
// The host of an https:// URL into out ("" when there is none).
void urlHost(const char* url, char* out, size_t cap);
// (1.3.1) the radio images' own source (the EFR32 page's "Images from GitHub"): "" follows the gateway's own source
// (gwUrl), else radioUrl. Whatever it is, firmware.json from it must be signed by the release key, its images exactly as pinned.
const char* radioSource(const char* gwUrl, const char* radioUrl);
// (1.3.1) a radio source as asked: "" or "default" -> "" (the gateway's source), else checked as urlProblem: nullptr and
// the value to keep in out, or why (out "").
const char* radioUrlAsked(const char* in, char* out, size_t cap);

struct Build {
  char chip[12];
  char board[17];       // (Ethernet) "generic" when the manifest names none
  char file[81];
  uint32_t size;
  char sha256[65];      // lower-case hex
  uint32_t build;
};
struct Manifest {
  char version[18];
  uint32_t proto;
  Build build;          // the one for the chip asked for
  bool hasBuild;        // false: the manifest has no build for this chip
  uint8_t builds;       // how many it lists
};

// Parses a (signed) firmware.json and picks the build for `chip`. False with why (user-facing)
// when it is not a ZIGMon Gateway manifest, a field is missing or malformed, or a build is
// listed twice for one chip. A manifest without a build for this chip parses (hasBuild false).
bool parseManifest(const char* json, size_t n, const char* chip, Manifest* out, char* why, size_t cap);
// (Ethernet) The same for this chip and board (a board id, core_board.h; "" = generic): the builds of
// "builds" and "board_builds" both count, and two for one chip and board are refused.
bool parseManifest(const char* json, size_t n, const char* chip, const char* board, Manifest* out, char* why,
                   size_t cap);

// What the newest version means for the running one.
enum class Offer : uint8_t { Newer, Same, Older, Invalid };
Offer offerOf(const char* latest, const char* running);
const char* offerName(Offer o);   // "newer", "same", "older", "invalid"

// Whether an install may go on: nullptr, or why not. downgradeRequired is set when an older
// version was asked for without confirming the downgrade. maxSize: the OTA partition's size.
const char* installProblem(const Manifest& m, const char* chip, const char* running, bool downgradeOk,
                           uint32_t maxSize, bool* downgradeRequired);
// (Ethernet) ... and the build must be for this board.
const char* installProblem(const Manifest& m, const char* chip, const char* board, const char* running,
                           bool downgradeOk, uint32_t maxSize, bool* downgradeRequired);

// ---- (1.3.0) the second radio's firmware (PROTOCOL.md 12.3) -------------------------------------------
// firmware.json lists the EFR32's ZIGMon radio images in "radio_builds" (every reader before 1.3.0 skips it):
//   {"target":"efr32mg26","board":"slzb-06mg26u","product":"ZIGMon radio","file":"zigmon-radio-1.0.0.gbl",
//    "version":"1.0.0","size":N,"sha256":"<hex>","sources_sha256":"<hex>"}
// A gateway picks the one of its radio's target AND its board; two for one target and board are refused.
struct RadioBuild {
  char target[17];
  char board[17];
  char file[81];
  char version[18];
  uint32_t size;
  char sha256[65];
};
struct RadioManifest {
  char version[18];     // the gateway firmware's version of the manifest (not the radio's)
  RadioBuild build;     // the one for the target and board asked for
  bool hasBuild;
  uint8_t builds;       // how many radio builds it lists
};
static const uint32_t RADIO_MAX = 1024 * 1024;   // a radio image, bytes (a ZIGMon radio .gbl is about 82 KB)
// Parses a (signed) firmware.json for its radio build of target and board. False with why when it is not a
// ZIGMon Gateway manifest or a radio build is malformed or listed twice; none for them parses (hasBuild false).
bool parseRadioManifest(const char* json, size_t n, const char* target, const char* board, RadioManifest* out,
                        char* why, size_t cap);
// Whether a radio install may go on: nullptr, or why not. running: the radio's ZIGMon radio version ("" when it runs
// another firmware: anything is an upgrade then). downgradeRequired as for the gateway's own.
const char* radioInstallProblem(const RadioManifest& m, const char* target, const char* board, const char* running,
                                bool downgradeOk, bool* downgradeRequired);

// ---- (radio modes, PROTOCOL.md 14.8) the third-party radio images ----------------------------------------
// firmware.json's "radio_third_party" (a key of its own: every reader before skips it, and radio_builds keeps one build
// per target and board, as 1.3.0 requires):
//   {"mode":"zigbee_ncp","kind":"zigbee_ncp","target":"efr32mg26","board":"slzb-06mg26u","product":"EmberZNet NCP",
//    "version":"8.0.3.0","file":"...gbl","size":N,"sha256":"<hex>","source":"darkxst/silabs-firmware-builder ...",
//    "license":"...","third_party":true}
// The images are shipped beside firmware.json (fetched from the same source); an entry may name its own https "url" instead.
// "kind" (optional) must be the mode's: zigbee_ncp, zigbee_router, openthread_rcp (thread_rcp).
// (variants) an entry may name "variant" (ZIGMon's own build of the mode, "64children": 1-23 of a-z 0-9 _ -, starting with
// a letter or digit; "" or none: the standard build) and "variant_label" (its name in words, "64 children"). Several
// entries per mode, at most one per mode and variant (two for the same pair are refused).
// The entries of target and board into out (at most max, the rest left out); their count, or -1 with why. An entry for
// another target or board is skipped; more than 32 entries in all are refused.
int parseRadioThirdParty(const char* json, size_t n, const char* target, const char* board, efr::ThirdParty* out, int max,
                         char* why, size_t cap);
// (1.8.0) firmware.json's "radio_ti" (a key of its own: gateways before 1.8.0 skip it): the TI CC2652P's Z-Stack images,
// entries as radio_third_party's with "mode" coordinator or router, "kind" zstack_coordinator / zstack_router, "target"
// "cc2652p", "board" "slzb-06u" and a .bin (a whole-flash binary) as "file".
int parseRadioTi(const char* json, size_t n, const char* target, const char* board, efr::ThirdParty* out, int max,
                 char* why, size_t cap);
// (variants) whether v names a variant as firmware.json may: "" (the standard build) or 1-23 of a-z 0-9 _ -, the first
// a letter or digit.
bool variantOk(const char* v);


// ---- (1.3.0) why an HTTPS GET failed, and whether to try once more -------------------------------------
// esp_http_client gives -1 as the status when no status line was read (esp_http_client_fetch_headers failed: the server
// closed the connection, the TLS read failed, or it timed out); "HTTP -1" told nothing. What core_ghupdate.cpp collects
// from the client at a failure, turned into a sentence here (unit-tested), and the retry rule.
enum class GetStage : uint8_t { Connect, Headers, Status, Body };
static const int HTTP_EAGAIN = 0x7007;              // ESP_ERR_HTTP_EAGAIN: fetch_headers gives -0x7007 on a timeout
struct GetFailure {
  GetStage stage = GetStage::Connect;
  int ret = 0;                    // Connect: esp_http_client_open's esp_err_t; Headers: fetch_headers' return
  const char* retName = nullptr;  // esp_err_to_name(ret) (Connect)
  const char* lastName = nullptr; // esp_err_to_name of esp_http_client_get_and_clear_last_tls_error (nullptr: ESP_OK)
  int tlsCode = 0;                // the mbedTLS code it captured (esp-tls stores it positive: 0x7F00; either sign)
  int tlsFlags = 0;               // certificate verification flags
  int sockErrno = 0;              // esp_http_client_get_errno
  int status = 0;                 // Status: the HTTP status
  bool oom = false;               // no memory for the TLS session (netcfg::tlsOutOfMemory)
  uint32_t intFree = 0, intLargest = 0;   // internal RAM at the failure, bytes (0: not known)
};
// The user-facing reason (no file name: the caller prefixes it). host: the URL's host. timeoutS: the client's timeout.
void getFailureText(const GetFailure& f, const char* host, unsigned timeoutS, char* out, size_t cap);
static const int GET_ATTEMPTS = 3;      // at most: the first, once after an out-of-memory, once after a broken connection
static const uint32_t GET_RETRY_MS = 1500;
static const uint32_t GET_OOM_RETRY_MS = 400;   // after the web server's TLS sessions were dropped
// How long to wait before trying f's GET again with a fresh client (0: do not). tries: the attempts made so far
// (1 after the first), oomRetried: an out-of-memory retry was made already. Out of memory: once (the caller drops the
// web server's sessions first, *dropSessions); a connection that broke, timed out or closed without an answer, and
// HTTP 5xx: once. Never for a certificate that is not accepted or another HTTP answer (404 stays 404).
uint32_t getRetryMs(const GetFailure& f, int tries, bool oomRetried, bool* dropSessions);

}  // namespace gh
}  // namespace gw
