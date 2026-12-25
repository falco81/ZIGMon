// ZIGMon ESP32 Gateway - firmware updates (1.0.3, PROTOCOL.md 10): the OTA writer shared by the
// signed ZIGMon API (/zigmon/v1/firmware/*) and the web UI's upload (/api/fw/*), the rollback
// (pending verify, then confirmed or reverted), the versions ZIGMon offers and the install
// request the web UI makes. The rules themselves are portable (core_otalogic.h).
//
// The writer: esp_ota_begin / write / end into the inactive OTA partition, a streaming SHA-256
// (mbedTLS) checked against the one announced, the image header and the marker checked as the
// bytes stream past. Only then is the boot partition set, and the gateway reboots.
//
// Rollback: with CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE the bootloader boots the new image in
// ESP_OTA_IMG_PENDING_VERIFY and the IDF calls confirm or revert it. Arduino's own prebuilt
// bootloader may not have it; then an NVS flag (namespace "zgw_ota") does the same job:
// the partition switched to and its unconfirmed starts, reverted with esp_ota_set_boot_partition.
//
// Threading: the HTTPS task calls the writer (one request at a time), the CLI and loop() the
// rest. Every function takes the gateway lock itself, but chunk(), finish() and rollback() do
// their flash work outside it: call them WITHOUT holding the lock.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

namespace gw {
namespace ota {

enum class By : uint8_t { Zigmon, Web, GitHub };   // GitHub: core_ghupdate.h (1.1.0)

void begin();     // from setup(), right after config::begin(): the boot decision, the revert
void loop();      // from loop(): confirm or revert a pending image, drop a stalled update

const char* markerText();      // the running image's ZGWFW1 marker
uint32_t buildUnix();          // ... and its build time

// Each returns 0 or the HTTP status to answer, with err (and the extras named) set.
struct BeginArgs {
  uint32_t size;
  const char* sha256;      // 64 hex
  const char* version;     // x.y.z
  bool downgrade;
  const char* chip;        // optional ("" or nullptr)
  const char* url = nullptr;   // (1.12.0) By::GitHub: where the image is, for the updater (an updater board)
};
int beginUpdate(By by, const BeginArgs& a, String& err, bool* downgradeRequired);
// (1.12.0, PROTOCOL.md 24.7) A board with one app slot and an updater (the WROOM-32): beginUpdate() checked the update,
// wrote the updater's ticket and restarts into the updater (in about 1.5 s) - nothing more is sent to the app. True
// then; *token (33 bytes) gets a web upload's token for the updater ("" otherwise).
bool handedOff(char* token = nullptr);
bool updaterLayout();          // this flash has the updater (a factory app) and one app slot
// The raw bytes at offset. On 409 for a wrong offset *expect is set (else UINT32_MAX); on
// 429 *retryS; on success *received.
int chunk(By by, uint32_t offset, const uint8_t* data, size_t len, String& err, uint32_t* received,
          uint32_t* expect, uint32_t* retryS);
int finish(By by, String& err);      // 0: answer {"ok":true,"rebooting":true}; reboots ~1 s later
void abort(const char* who);
int rollback(const char* who, String& err);
int markValid(const char* who, String& err);   // the web UI's "Keep this version", the CLI
void zigmonContact();                // a signed ZIGMon request: confirms a pending image

// The versions ZIGMon offers (POST /firmware/offer) and the web UI's install request.
// (1.3.3) answer: ZIGMon's "request_answer" to the install request (core_reqanswer.h), kept for the request it names.
int setOffer(JsonArrayConst versions, String& err, size_t* kept, JsonObjectConst answer = JsonObjectConst());
int requestInstall(const char* version, String& err);
int requestAgain(String& err);       // (1.3.3) the request standing, asked once more (a later "at")
void cancelRequest();

bool busy();                         // receiving, verifying or rebooting
bool pendingVerify();
// (1.1.1) What an app partition holds, for the System page's Storage card (core_storage.cpp):
// the running one is this firmware; another one what core_ota recorded for it (or, flashed by
// USB, the ESP-IDF's version text). image: it holds an image (not the one being written now).
struct Slot {
  char version[18];
  bool image;
  bool valid;      // bootable as far as core_ota knows (the running one: true)
  bool pending;    // the running one is on trial (pending verify)
};
void slot(const char* label, Slot* out);

// (1.3.0) What the other app slot holds: our firmware (its image carries the ZGWFW1 marker) or another
// one - SLZB OS stays there when our image is flashed with SLZB OS's own web page, and our first update
// overwrites it. Checked once, some 20 s after the start (a few MB read), and after each update.
struct OtherSlot {
  bool checked;     // the check ran
  bool image;       // there is an image
  bool ours;        // ... and it is ours
  uint32_t imageLen;
  char label[17];
  char version[33]; // the IDF's version text of another firmware ("vb01dda1"), ours as recorded
};
void otherSlot(OtherSlot* out);
// Boots the other firmware once it is not ours: the boot partition set to it, a restart (no trial: the
// other firmware does not confirm itself to us). 0 or the HTTP status.
int bootOther(const char* who, String& err);

// GET /zigmon/v1/firmware and GET /api/fw (PROTOCOL.md 10.2, 10.4.4).
void status(JsonObject o);
void printStatus(Print& p);          // the CLI's `fw`

}  // namespace ota
}  // namespace gw
