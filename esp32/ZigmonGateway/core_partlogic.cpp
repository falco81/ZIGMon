// ZIGMon ESP32 Gateway - the flash partitions in words (see core_partlogic.h).
#include "core_partlogic.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace part {

void typeName(uint8_t type, char* out, size_t cap) {
  if (!cap) return;
  if (type == TYPE_APP) snprintf(out, cap, "app");
  else if (type == TYPE_DATA) snprintf(out, cap, "data");
  else snprintf(out, cap, "0x%02x", type);
}

void subtypeName(uint8_t type, uint8_t sub, char* out, size_t cap) {
  if (!cap) return;
  const char* n = nullptr;
  if (type == TYPE_APP) {
    if (sub == SUB_FACTORY) n = "factory";
    else if (sub == SUB_TEST) n = "test";
    else if (sub >= SUB_OTA_0 && sub <= SUB_OTA_15) {
      snprintf(out, cap, "ota_%u", (unsigned)(sub - SUB_OTA_0));
      return;
    }
  } else if (type == TYPE_DATA) {
    switch (sub) {
      case SUB_OTADATA: n = "ota"; break;
      case SUB_PHY: n = "phy"; break;
      case SUB_NVS: n = "nvs"; break;
      case SUB_COREDUMP: n = "coredump"; break;
      case SUB_NVS_KEYS: n = "nvs_keys"; break;
      case SUB_EFUSE: n = "efuse"; break;
      case SUB_UNDEFINED: n = "undefined"; break;
      case SUB_ESPHTTPD: n = "esphttpd"; break;
      case SUB_FAT: n = "fat"; break;
      case SUB_SPIFFS: n = "spiffs"; break;
      case SUB_LITTLEFS: n = "littlefs"; break;
      default: break;
    }
  }
  if (n) snprintf(out, cap, "%s", n);
  else snprintf(out, cap, "0x%02x", sub);
}

Kind kind(uint8_t type, uint8_t sub) {
  if (type == TYPE_APP) return Kind::App;
  if (type != TYPE_DATA) return Kind::Other;
  switch (sub) {
    case SUB_NVS: return Kind::Nvs;
    case SUB_OTADATA: return Kind::OtaData;
    case SUB_COREDUMP: return Kind::Coredump;
    case SUB_PHY: return Kind::Phy;
    case SUB_NVS_KEYS: return Kind::NvsKeys;
    case SUB_FAT: case SUB_SPIFFS: case SUB_LITTLEFS: return Kind::Fs;
    default: return Kind::Other;
  }
}

const char* kindName(Kind k) {
  switch (k) {
    case Kind::App: return "app";
    case Kind::Nvs: return "nvs";
    case Kind::OtaData: return "otadata";
    case Kind::Coredump: return "coredump";
    case Kind::Phy: return "phy";
    case Kind::NvsKeys: return "nvs_keys";
    case Kind::Fs: return "fs";
    default: return "other";
  }
}

const char* fsName(uint8_t sub) {
  if (sub == SUB_FAT) return "FAT";
  if (sub == SUB_SPIFFS) return "SPIFFS";
  if (sub == SUB_LITTLEFS) return "LittleFS";
  return nullptr;
}

uint32_t imageSize(ReadFn read, void* ctx, uint32_t partSize) {
  uint8_t h[24];
  if (!read || partSize < sizeof h || !read(ctx, 0, h, sizeof h)) return 0;
  if (h[0] != 0xE9) return 0;
  const unsigned segs = h[1];
  if (segs == 0 || segs > 16) return 0;            // ESP_IMAGE_MAX_SEGMENTS
  uint64_t at = sizeof h;
  for (unsigned k = 0; k < segs; k++) {
    uint8_t s[8];
    if (at + sizeof s > partSize || !read(ctx, (uint32_t)at, s, sizeof s)) return 0;
    const uint32_t len = (uint32_t)s[4] | (uint32_t)s[5] << 8 | (uint32_t)s[6] << 16 | (uint32_t)s[7] << 24;
    at += sizeof s + (uint64_t)len;
    if (at > partSize) return 0;
  }
  uint64_t total = (at + 1 + 15) & ~(uint64_t)15;   // the checksum byte, padded to 16
  if (h[23] == 1) total += 32;                       // hash_appended: the SHA-256
  return total > partSize ? 0 : (uint32_t)total;
}

const char* appState(bool image, bool running, bool gwPending, bool gwValid, long idfState) {
  if (!image) return "empty";
  if (running && gwPending) return "pending_verify";
  if (idfState == 3 || idfState == 4) return "invalid";        // ESP_OTA_IMG_INVALID, _ABORTED
  if (!running && !gwValid) return "invalid";
  if (idfState == 1) return "pending_verify";                  // ESP_OTA_IMG_PENDING_VERIFY
  if (idfState == 0 && !running) return "new";                 // ESP_OTA_IMG_NEW
  return "valid";
}

const char* flashModeName(uint8_t mode) {
  static const char* const N[] = {"QIO", "QOUT", "DIO", "DOUT", "FAST_READ", "SLOW_READ"};
  return mode < sizeof N / sizeof N[0] ? N[mode] : "";
}

uint8_t percent(uint64_t part, uint64_t whole) {
  if (!whole) return 0;
  if (part >= whole) return 100;
  return (uint8_t)((part * 100 + whole / 2) / whole);
}

}  // namespace part
}  // namespace gw
