// ZIGMon ESP32 Gateway - (1.3.0) the firmware of the board's second radio (the EFR32's ZIGMon radio .gbl), updated
// the same ways as the gateway's own firmware (PROTOCOL.md 14.7): sent by ZIGMon (/zigmon/v1/radio-firmware*, an
// offer of versions, an install request from the web UI), fetched from GitHub (core_ghupdate, radio_builds of the
// signed firmware.json), uploaded on the EFR32 radio page, or the one built into this firmware. Every install goes
// through core_efr32's XMODEM path with its refusals and efr::installSafe's check-and-restore (efr_update.h).
//
// Built only where the board has an EFR32 (GW_WITH_GECKO). Locks: a mutex of its own (never the gateway lock while it
// waits for the EFR32); the image being received is a bigAlloc buffer (PSRAM: a ZIGMon radio .gbl is ~82 KB).
#pragma once

#include "core_board.h"

#if GW_RADIO_FW

#include <Arduino.h>
#include <ArduinoJson.h>

#include "core_https.h"

namespace gw {
namespace radiofw {

#if GW_RADIO_TI
static const char* const TARGET = "cc2652p";      // (1.10.0) the SLZB-06U's radio chip, in the offers
#else
static const char* const TARGET = "efr32mg26";    // the radio chip of radio_builds and of the offers
#endif
bool available();   // (1.10.0) the board has the radio
static const uint32_t MAX_SIZE = 1024 * 1024;     // a radio image, bytes
static const uint32_t CHUNK = 16384;              // POST /zigmon/v1/radio-firmware/chunk: at most this, raw

void loop();   // from the main loop: an abandoned upload, an old install request

// GET /zigmon/v1/radio-firmware (and the web UI's fw): what runs, what is built in, the offer, the request, the
// update going on, the last outcome, (web UI) GitHub's radio build.
void status(JsonObject o, bool withGithub);

// ZIGMon's signed API: sub is what follows /zigmon/v1/radio-firmware ("", "/begin", "/finish", "/abort", "/offer").
// False: not one of these (404).
bool zigmonRoute(const char* sub, bool post, JsonObjectConst in, https::Response& r);
// POST /zigmon/v1/radio-firmware/chunk?offset=N (the raw bytes).
void zigmonChunk(uint32_t offset, const uint8_t* data, size_t len, https::Response& r);

// The EFR32 radio page's calls "fw", "fw_request", "fw_request_cancel", "fw_github", "fw_github_check",
// "fw_github_install" (from mod_efr32radio's webCall).
int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err);

}  // namespace radiofw
}  // namespace gw

#endif  // GW_RADIO_FW
