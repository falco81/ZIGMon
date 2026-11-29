// ZIGMon ESP32 Gateway - the flash partitions in words (1.1.1), portable and unit-tested natively:
// type and subtype names, what each partition is for, the size of the app image in a slot (from
// its header and segment headers, a few small reads), an app slot's state, the flash mode's name.
// core_storage.cpp reads the partition table, NVS and the OTA data and builds the JSON.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace part {

// The partition table's numbers (esp_partition.h).
static const uint8_t TYPE_APP = 0x00, TYPE_DATA = 0x01;
static const uint8_t SUB_FACTORY = 0x00, SUB_OTA_0 = 0x10, SUB_OTA_15 = 0x1f, SUB_TEST = 0x20;
static const uint8_t SUB_OTADATA = 0x00, SUB_PHY = 0x01, SUB_NVS = 0x02, SUB_COREDUMP = 0x03,
                     SUB_NVS_KEYS = 0x04, SUB_EFUSE = 0x05, SUB_UNDEFINED = 0x06, SUB_ESPHTTPD = 0x80,
                     SUB_FAT = 0x81, SUB_SPIFFS = 0x82, SUB_LITTLEFS = 0x83;

// "app", "data", or "0x40" for a custom type.
void typeName(uint8_t type, char* out, size_t cap);
// "ota_0", "factory", "nvs", "fat", ... or "0x99".
void subtypeName(uint8_t type, uint8_t sub, char* out, size_t cap);

enum class Kind : uint8_t { App, Nvs, OtaData, Coredump, Phy, NvsKeys, Fs, Other };
Kind kind(uint8_t type, uint8_t sub);
const char* kindName(Kind k);          // "app", "nvs", "otadata", "coredump", "phy", "nvs_keys", "fs", "other"
const char* fsName(uint8_t sub);       // "FAT", "SPIFFS", "LittleFS"; nullptr for no file system

// The length of the app image at the start of a partition: the 24-byte header, each segment
// (8-byte header + data), the checksum byte padded to 16, and the SHA-256 when appended. 0 when
// there is no image (no magic 0xE9, an impossible segment count, a segment past the partition).
typedef bool (*ReadFn)(void* ctx, uint32_t offset, void* buf, size_t n);
uint32_t imageSize(ReadFn read, void* ctx, uint32_t partSize);

// An app slot's state, user-facing words: "empty" (no image), "pending_verify" (on trial),
// "invalid" (failed or rolled back), "new" (written, not booted yet), "valid".
// idfState: esp_ota_get_state_partition's value, or -1 when it has none (no OTA data for it).
// gwValid / gwPending: what the gateway's own rollback (core_ota) knows.
const char* appState(bool image, bool running, bool gwPending, bool gwValid, long idfState);

// FlashMode_t (Arduino's Esp.h): "QIO", "QOUT", "DIO", "DOUT", "FAST_READ", "SLOW_READ", "" unknown.
const char* flashModeName(uint8_t mode);

// part of whole in percent, rounded, 0-100 (0 when whole is 0).
uint8_t percent(uint64_t part, uint64_t whole);

// ---- (1.3.0) the flash as the bootloader set it up --------------------------------------------------
// The first 4 bytes of the bootloader's image header (at 0x0 on the S3/C3, 0x1000 on the ESP32): the
// mode (byte 2: 0 QIO .. 5 SLOW_READ) and in byte 3 the size (high nibble: 0 = 1 MB .. 7 = 128 MB) and
// the clock (low nibble: 0 40 MHz, 1 26 MHz, 2 20 MHz, 0xF 80 MHz). That is what runs - not what an
// image of ours was built for (its own header says that, the bootloader may be another's).
struct FlashHeader {
  bool ok;            // the magic 0xE9 and known values
  uint8_t mode;       // FlashMode_t numbering (flashModeName)
  uint32_t speedHz;
  uint32_t sizeBytes;
};
FlashHeader flashHeader(const uint8_t h[4]);

// ---- (1.3.0) what an app slot holds --------------------------------------------------------------------
// Whether the first len bytes hold our firmware's marker ("ZGWFW1|"): read in chunks, so a marker across
// two reads is found too. False for another firmware (SLZB OS in the other slot), or nothing.
bool hasMarker(ReadFn read, void* ctx, uint32_t len);

// ---- (1.3.0) downloads ---------------------------------------------------------------------------------
// A download's file name, [A-Za-z0-9._-] only:
//   ours:     ZigmonGateway-<version>-<board>-<label>.bin   e.g. ZigmonGateway-1.3.0-slzb-06mg26u-app0.bin
//   another:  other-firmware-<label>.bin                    e.g. other-firmware-app1.bin
//   a partition: <hostname>-<label>.bin; the whole flash: <hostname>-flash-<yyyymmdd>[-nonvs].bin
//   (unixTime 0: the clock is not set, no date)
void imageFileName(bool ours, const char* version, const char* board, const char* label, char* out, size_t cap);
void partFileName(const char* hostname, const char* label, char* out, size_t cap);
void flashFileName(const char* hostname, uint32_t unixTime, bool withoutNvs, char* out, size_t cap);

// A stream of [0, total) in chunks of at most `chunk` bytes, the ranges in `zero` (an NVS partition, for
// a backup without secrets) sent as zeros instead of read. Portable: the HTTPS handler reads the flash
// for each step that is not zero.
struct Range {
  uint32_t off, len;
};
class Streamer {
 public:
  Streamer(uint32_t total, uint32_t chunk, const Range* zero, size_t nZero)
      : total_(total), chunk_(chunk ? chunk : 4096), zero_(zero), nZero_(nZero), at_(0) {}
  // The next step: its offset and length, and whether it is zeros. False once everything was sent.
  bool next(uint32_t* off, uint32_t* len, bool* zero);
  uint32_t sent() const { return at_; }

 private:
  uint32_t total_, chunk_;
  const Range* zero_;
  size_t nZero_;
  uint32_t at_;
};

// ---- (1.3.0) a core dump's summary in words -------------------------------------------------------------
// The Xtensa exception causes (EXCCAUSE) the IDF's panic handler names; "" for an unknown one.
const char* excCauseName(uint32_t cause);
// "0x42001234:0x3fc91230 0x42005678:..." like the IDF's own "Backtrace:" line, from the PCs (the
// stack pointers are not in the summary: the addresses alone, space separated, "0x" each).
void backtraceText(const uint32_t* pcs, size_t n, bool corrupted, char* out, size_t cap);

}  // namespace part
}  // namespace gw
