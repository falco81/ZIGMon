// ZIGMon ESP32 Gateway - updates straight from GitHub (1.1.0, PROTOCOL.md 12). Off by default.
//
// "Check GitHub" fetches firmware.json and firmware.json.sig from the source URL (default: the
// ZIGMon repository's esp32/dist/ through raw.githubusercontent.com), verifies the signature
// with the release key compiled in (core_ghlogic.h, core_ed25519.h) and says the newest version.
// "Install" does the same afresh, then streams the image for this chip into the other OTA
// partition through core_ota's writer (By::GitHub): its size, the SHA-256 the signed manifest
// names, the image header and the marker are checked as for any update, a downgrade only when
// confirmed, and the rollback trial follows the restart. Anything wrong: the partial image is
// discarded and the running firmware is not touched.
//
// The work runs on a task of its own (internal-RAM stack: it writes the flash), created for the
// job and gone after it; one job at a time, one TLS connection at a time (the core's certificate
// bundle, redirects not followed). The setting (on/off, the URL) is in NVS namespace "zgw_gh",
// and is reachable from the web UI, the CLI (`fw github ...`) and ZIGMon's remote configuration
// (core section "updates").
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "core_https.h"
#include "gw_config.h"
#if GW_WITH_GECKO
#  include "efr_modes.h"
#endif

namespace gw {
namespace ghupdate {

void begin();                 // from setup(), after config::begin(): reads the setting

bool enabled();
// The section "updates" of GET /config: {"github": bool, "github_url": "..."}.
void settingsGet(JsonObject o);
void sourceUrl(char* out, size_t cap);   // (Pi, helper 3) the source URL (setting or default)
// Applies {"github"?, "github_url"?} ("" or "default": the default URL). 0 or 400 with err.
int settingsSet(JsonObjectConst vals, const char* who, String& err);

// Starts a job. 0 (started: follow status()), or 409 with err (off, busy, the clock not set).
int startCheck(const char* who, String& err);
int startInstall(bool downgrade, const char* who, String& err);
bool busy();
// (1.3.0) the board's second radio (core_radiofw.h): its build of radio_builds in the same signed firmware.json, from
// the same source, under the same switch. Checked: the signature, the target and board, the image's size and SHA-256
// while it streams into PSRAM, a ZIGMon radio .gbl of that version; then core_efr32's install (and its safety net).
// 0, or 409/400 with err. Without an EFR32: 409.
int startRadio(bool install, bool downgrade, const char* who, String& err);
void radioStatus(JsonObject o);   // {"enabled","url","state","target","board","running","latest":{...}|null,"error"?,...}
// (radio modes, PROTOCOL.md 14.8) the third-party images pinned in the same signed firmware.json ("radio_third_party"):
// mode -1 just looks; a third-party mode fetches its image from the same source, beside firmware.json (or from its own
// pinned URL when it has one; redirects followed), checks the size and
// the SHA-256 as it streams, the GBL and the kind, then switches the radio to it (core_efr32's switchMode). Under the same
// switch "Updates from GitHub". 0, or 409/400 with err.
// (variants) variant: the pin of that mode and variant ("" or nullptr: the standard build); never another variant's.
int startRadioMode(int mode, const char* variant, const char* who, String& err);
// {"enabled","state","mode"?,"variant"?,"progress"?,"known","checked_at","images":[{...,"variant","variant_label"?}],"error"?}
void radioModeStatus(JsonObject o);
#if GW_WITH_GECKO
// (1.3.2) the pins of the signed firmware.json as last looked at (none before a check): into out (at most max); their count.
int radioModePins(efr::ThirdParty* out, int max);
#endif

// (1.8.0) the TI radio's Z-Stack images pinned in the same signed firmware.json ("radio_ti"): mode -1 just looks; a mode
// (ti::Mode) fetches its pinned image (and variant: "" the standard build), checks the size and the SHA-256 as it streams
// and installs it (core_ti's install). 0, or 409/400 with err.
int startRadioTi(int mode, const char* variant, const char* who, String& err);
// {"enabled","state","mode"?,"variant"?,"progress"?,"known","checked_at","images":[...],"error"?}
void radioTiStatus(JsonObject o);

// GET /api/fw/github.
void status(JsonObject o);
void printStatus(Print& p);

// The web UI's /api/fw/github[/check|/install|/settings] (sub: what follows /fw/github), from
// api::fwRoute, without the gateway lock. False: not one of these (404).
bool webRoute(const char* sub, bool post, JsonObjectConst in, https::Response& r);
// The CLI's `fw github ...` (argv[0] is "fw", argv[1] "github").
void cliCommand(int argc, char** argv);

}  // namespace ghupdate
}  // namespace gw
