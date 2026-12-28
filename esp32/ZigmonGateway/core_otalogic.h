// ZIGMon ESP32 Gateway - the rules of a firmware update (PROTOCOL.md 10.1, 10.2, 10.4), portable
// and unit-tested natively: the marker and its scanner, versions, the image header check, the
// upload's offsets, the 1 MB/min rate limit, the pending-verify timer and the boot decision of
// the rollback. core_ota.cpp does the flash (esp_ota_*), the SHA-256 and NVS around them.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "gw_config.h"

namespace gw {
namespace ota {

// ---- versions ----------------------------------------------------------------------------------
struct Version {
  uint32_t part[3];
};
// "x.y.z": digits only, each part 1-5 of them.
bool parseVersion(const char* s, Version* out);
int compare(const Version& a, const Version& b);   // <0, 0, >0
// next < running (both must parse; false otherwise).
bool isDowngrade(const char* next, const char* running);

// ---- the marker ---------------------------------------------------------------------------------
static const size_t MARKER_MAX = 63;     // the longest marker the scanner takes
struct Marker {
  char version[18];
  char chip[12];
  uint32_t protocol;
  uint32_t build;
  char board[17];      // (Ethernet) the sixth field, "" when there is none (= the generic board)
};
// A whole marker ("ZGWFW1|1.0.3|esp32s3|1|1764400000|", n bytes, no NUL needed); (Ethernet) also
// with a sixth field, a board id ([a-z][a-z0-9-]{2,15}: "...|1764400000|slzb-06mg26u|").
bool parseMarker(const char* s, size_t n, Marker* out);

// Finds the first well-formed marker in a stream fed in pieces of any size: a marker split
// across two chunks is found (the scanner keeps the partial match, at most MARKER_MAX bytes).
class MarkerScanner {
 public:
  MarkerScanner() { reset(); }
  void reset();
  void feed(const uint8_t* p, size_t n);
  bool found() const { return found_; }
  // (Ethernet) the board field after the five is read too: complete() once it is known (a board id
  // up to the next '|', or none: any other byte right after the fifth '|', a NUL in rodata).
  bool complete() const { return found_ && !tail_; }
  const Marker& marker() const { return m_; }
  uint32_t offset() const { return start_; }   // where the marker starts in the stream

 private:
  void restart(uint8_t c);
  char buf_[MARKER_MAX + 1];
  size_t len_;
  uint8_t pipes_;
  bool found_;
  bool tail_;
  char tb_[17];
  size_t tl_;
  Marker m_;
  uint32_t pos_, start_;
};

// ---- the image -----------------------------------------------------------------------------------
static const size_t APP_DESC_AT = 32;     // esp_image_header_t (24) + the first segment's header (8)
static const size_t IMAGE_HEAD_MIN = 36;  // ... + esp_app_desc_t's magic word: the first chunk holds at least this
// The image header's chip id: esp32 0, esp32s2 2, esp32c3 5, esp32s3 9, esp32c2 12, esp32c6 13, esp32c5 23;
// -1 for a name it does not know.
int chipId(const char* chip);
const char* chipOfId(int id);            // "chip id N" style names are not made: nullptr if unknown
// nullptr when the first n bytes start an app image for `chip`, else why (user-facing): the
// magic 0xE9, the header's chip id, and the app description's magic at byte 32.
const char* imageProblem(const uint8_t* head, size_t n, const char* chip);
// (Pi) the same for the Raspberry Pi build ("linux"): a 64-bit ELF program for `machine` (183 arm64; 0 = any)
const char* linuxImageProblem(const uint8_t* head, size_t n, int machine);
// (Pico) the same for the Raspberry Pi Pico 2 W ("rp2350"): a gzip whose header comment is the ZGWFW1 marker
const char* picoImageProblem(const uint8_t* head, size_t n);

// ---- the upload ------------------------------------------------------------------------------------
// Chunks come in order (POST /firmware/chunk?offset=N): this keeps the count.
class Upload {
 public:
  enum class Check : uint8_t { Ok, NotActive, WrongOffset, Empty, TooBig, Overflow };
  Upload() { clear(); }
  void clear() { size_ = 0; got_ = 0; max_ = 0; active_ = false; }
  void begin(uint32_t size, uint32_t chunkMax) { size_ = size; got_ = 0; max_ = chunkMax; active_ = true; }
  bool active() const { return active_; }
  Check check(uint32_t offset, size_t len) const;
  void accepted(size_t len) { got_ += (uint32_t)len; }
  uint32_t received() const { return got_; }
  uint32_t size() const { return size_; }
  bool complete() const { return active_ && got_ == size_; }
  // 0-99 while receiving (100 only once verified: the caller says so)
  uint8_t progress() const;

 private:
  uint32_t size_, got_, max_;
  bool active_;
};

// A token bucket: `burst` bytes at once, refilled at `perMinute` bytes a minute.
class RateBucket {
 public:
  RateBucket(uint32_t burst, uint32_t perMinute) : burst_(burst), rate_(perMinute) { reset(0); }
  void reset(uint32_t nowMs);
  // Takes n bytes and returns true; or false (nothing taken) with the seconds to wait (>= 1).
  bool take(uint32_t nowMs, uint32_t n, uint32_t* retryS);

 private:
  void refill(uint32_t nowMs);
  uint64_t burst_, rate_;
  uint64_t milli_;          // tokens x 60000 (bytes * ms per minute), so no rounding is lost
  uint32_t last_;
};

// ---- pending verify (10.2, 10.4.9) ---------------------------------------------------------------
// A new image confirms itself once the network (Wi-Fi + the HTTPS server) has been up for
// GW_OTA_SETTLE_S, or at once on a signed ZIGMon request or a confirm from the web UI / CLI;
// without either within GW_OTA_VERIFY_S of the boot it is reverted.
class VerifyTimer {
 public:
  enum class Action : uint8_t { None, MarkValid, Revert };
  VerifyTimer() : pending_(false), confirm_(false), start_(0), upSince_(0) {}
  void begin(bool pending, uint32_t nowS) { pending_ = pending; confirm_ = false; start_ = nowS; upSince_ = 0; }
  bool pending() const { return pending_; }
  void confirm() { if (pending_) confirm_ = true; }     // a signed ZIGMon request, the web UI, the CLI
  // Called often (from loop()). Returns the action once; after it pending() is false.
  Action tick(uint32_t nowS, bool netUp);
  uint32_t left(uint32_t nowS) const;                 // seconds until the revert

 private:
  bool pending_, confirm_;
  uint32_t start_, upSince_;
};

// ---- the boot decision (10.2 rollback, the NVS fallback) ------------------------------------------
// What NVS says about the last update: the partition it switched to (tryLabel, "" = none) and
// how many times that image has started unconfirmed (bootsBefore).
struct BootInput {
  const char* running;        // the running partition's label
  const char* tryLabel;       // NVS: the partition an update or rollback switched to, "" = none
  uint8_t bootsBefore;        // NVS: unconfirmed starts of it so far
  bool bootloaderRollback;    // CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE: ESP-IDF does the revert
  bool bootloaderPending;     // ... and says the running image is ESP_OTA_IMG_PENDING_VERIFY
};
enum class BootVerdict : uint8_t { Normal, Pending, Revert };
struct BootDecision {
  BootVerdict verdict;
  uint8_t boots;              // to store back while pending
  bool updateFailed;          // the switch did not stick: the other image never started or was reverted
};
static const uint8_t MAX_UNCONFIRMED_BOOTS = 1;   // the second unconfirmed start goes back
BootDecision decideBoot(const BootInput& in);

}  // namespace ota
}  // namespace gw
