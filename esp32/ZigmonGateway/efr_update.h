// ZIGMon ESP32 Gateway - (1.3.0) updating the EFR32's radio firmware safely (PROTOCOL.md 14.7). Portable:
// unit-tested natively against the simulated Gecko bootloader and a mock EFR32 (esp32/tests/test_efr32.cpp).
//
// The EFR32 has no second bank: the Gecko bootloader writes a .gbl straight over the application. So the
// safety net is on the ESP32's side, as the gateway firmware's own rollback is for its image:
//   - the image that ran before the update (the last good one, kept in PSRAM / the data partition, else the
//     ZIGMon radio built into this gateway firmware) is at hand before anything is written;
//   - after a ZIGMon radio image is written, the EFR32 restarts and must answer a PING within VERIFY_MS with the
//     version written; if it does not (or the transfer broke after it began), the image before it is written
//     back and checked the same way, and the outcome says so ("restored");
//   - a foreign image (SMLIGHT's Zigbee firmware for "Restore Zigbee") is not pinged: it is confirmed by typing
//     before it is sent, and what runs afterwards is detected as at every start.
// The bootloader itself is never written (efr::gblCheck refuses such a file before any of this).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "core_ghlogic.h"
#include "efr_boot.h"

namespace gw {
namespace efr {

// "1.0.0" of a ZIGMon radio application version (major << 16 | minor << 8 | patch, efr32/src/app_props.c)
void versionText(uint32_t v, char* out, size_t cap);
// The same of the three bytes INFO / BOOT carry
void versionText3(const uint8_t ver[3], char* out, size_t cap);
// -1, 0, 1 as x.y.z compare ("" or unreadable sorts lowest)
int versionCmp(const char* a, const char* b);

struct Image {
  const uint8_t* data;
  size_t n;
  uint8_t kind;          // GblKind
  char version[12];      // "1.0.0" for ZIGMon radio, "" for another firmware
  const char* source;    // "builtin", "upload", "github", "zigmon", "kept" (a static string)
  uint8_t expect;        // (radio modes, PROTOCOL.md 14.8) another firmware: what detection must find after it (Firmware;
                         // FW_UNKNOWN, the default: nothing checked, as before)
};
// Fills out from the file (efr::gblCheck): nullptr, or why it is refused.
const char* describe(const uint8_t* d, size_t n, const char* source, Image* out);

// What the device does (core_efr32.cpp: the UART, the BOOT and RESET lines) - or the test.
class Flasher {
 public:
  enum Tx : uint8_t {
    TX_NOT_STARTED = 0,   // the bootloader did not answer: nothing was written
    TX_DONE,              // sent; the bootloader said "complete" (or nothing)
    TX_BROKEN,            // the transfer broke, or the bootloader aborted, after the upload began
  };
  virtual ~Flasher() {}
  virtual Tx flash(const uint8_t* d, size_t n, char* msg, size_t cap) = 0;
  // Restarts into the application; true when ZIGMon radio answers a PING within ms (its version into ver).
  virtual bool bootOurs(uint32_t ms, uint8_t ver[3]) = 0;
  // Where it is: "writing", "checking", "restoring" (for the status page).
  virtual void phase(const char* what) { (void)what; }
  // (radio modes) Restarts into the application; true when the firmware detected within ms is `expect` (efr::Firmware:
  // an EmberZNet NCP answering ASH, an RCP answering Spinel). The default (a flasher of before) takes it on trust.
  virtual bool bootForeign(uint8_t expect, uint32_t ms) { (void)expect; (void)ms; return true; }
};

struct Outcome {
  bool ok;               // the image runs (ZIGMon radio: answered with its version; another: written)
  bool restored;         // it did not, and the image before it was written back and answers
  bool lost;             // neither answers: install a firmware again (the built-in one) - the bootloader still runs
  bool wrote;            // anything was written
  char running[12];      // the ZIGMon radio version answering now, "" for none
  char msg[200];
};

static const uint32_t VERIFY_MS = 6000;   // after an install: ZIGMon radio answers within this, or it is undone

// Installs next; fallback is what goes back when next does not come up (nullptr: nothing to go back to).
Outcome installSafe(Flasher& f, const Image& next, const Image* fallback, uint32_t verifyMs = VERIFY_MS);

// The image to go back to: the one running before the update. running is the ZIGMon radio version answering now
// ("" for another firmware or none). kept: the last good image this gateway installed (or nullptr); builtin: the
// one in this firmware. The kept one when it is what runs, else the built-in one when that is, else the kept one
// (the newest known good), else the built-in one.
const Image* pickFallback(const char* running, const Image* kept, const Image* builtin);

// ---- (1.3.0) from GitHub: the checks the gateway makes before anything goes to the EFR32 (PROTOCOL.md 12.3) ----
// firmware.json signed by key (the release key; Ed25519 over its exact bytes), then its radio build for target and
// board. nullptr (m filled) or why.
const char* checkSignedRadio(const char* man, size_t manLen, const uint8_t* sig, size_t sigLen, const uint8_t key[32],
                             const char* target, const char* board, gh::RadioManifest* m, char* why, size_t cap);
// The image fetched: exactly the size and SHA-256 (sha: computed while it streamed) the signed manifest names, and a
// ZIGMon radio .gbl of the version it names that efr::gblCheck takes. nullptr or why.
const char* checkRadioImage(const gh::RadioBuild& b, const uint8_t* d, size_t n, const uint8_t sha[32]);

}  // namespace efr
}  // namespace gw
