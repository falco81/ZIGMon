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
// The entries of target and board into out (at most max; one per mode, two for one mode are refused); their count, or -1
// with why. An entry for another target or board is skipped.
int parseRadioThirdParty(const char* json, size_t n, const char* target, const char* board, efr::ThirdParty* out, int max,
                         char* why, size_t cap);

}  // namespace gh
}  // namespace gw
