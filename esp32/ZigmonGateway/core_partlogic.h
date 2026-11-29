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

}  // namespace part
}  // namespace gw
