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
  if (h[0] == 0x7F && h[1] == 'E' && h[2] == 'L' && h[3] == 'F') {   // (Pi) a program: its section headers end it
    uint8_t e[64];
    if (partSize < sizeof e || !read(ctx, 0, e, sizeof e) || e[4] != 2) return 0;
    uint64_t shoff = 0;
    for (int i = 7; i >= 0; i--) shoff = shoff << 8 | e[0x28 + i];
    uint64_t total = shoff + (uint64_t)(e[0x3A] | e[0x3B] << 8) * (uint64_t)(e[0x3C] | e[0x3D] << 8);
    return total > partSize ? 0 : (uint32_t)total;
  }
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

// ---- (1.3.0) ----------------------------------------------------------------------------------------

FlashHeader flashHeader(const uint8_t h[4]) {
  FlashHeader f{false, 0xFF, 0, 0};
  if (h[0] != 0xE9 || h[2] > 5) return f;
  const uint8_t sz = h[3] >> 4, sp = h[3] & 0x0F;
  if (sz > 7) return f;
  uint32_t hz = 0;
  switch (sp) {
    case 0x0: hz = 40000000u; break;
    case 0x1: hz = 26000000u; break;
    case 0x2: hz = 20000000u; break;
    case 0xF: hz = 80000000u; break;
    default: return f;
  }
  f.ok = true;
  f.mode = h[2];
  f.speedHz = hz;
  f.sizeBytes = (1024u * 1024u) << sz;
  return f;
}

bool hasMarker(ReadFn read, void* ctx, uint32_t len) {
  static const char kM[] = "ZGWFW1|";
  const size_t m = sizeof kM - 1;
  uint8_t buf[1024 + 8];
  size_t keep = 0;   // the last m-1 bytes of the previous chunk, at the start of buf
  for (uint32_t off = 0; off < len;) {
    uint32_t n = len - off < 1024 ? len - off : 1024;
    if (!read(ctx, off, buf + keep, n)) return false;
    size_t have = keep + n;
    for (size_t i = 0; i + m <= have; i++)
      if (buf[i] == 'Z' && memcmp(buf + i, kM, m) == 0) return true;
    keep = have >= m - 1 ? m - 1 : have;
    memmove(buf, buf + have - keep, keep);
    off += n;
  }
  return false;
}

namespace {
void cleanName(char* s) {
  for (; *s; s++) {
    char c = *s;
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
    if (!ok) *s = '-';
  }
}
}  // namespace

void imageFileName(bool ours, const char* version, const char* board, const char* label, char* out, size_t cap) {
  if (!cap) return;
  if (ours) snprintf(out, cap, "ZigmonGateway-%s-%s-%s.bin", version && *version ? version : "unknown",
                     board && *board ? board : "generic", label && *label ? label : "app");
  else snprintf(out, cap, "other-firmware-%s.bin", label && *label ? label : "app");
  cleanName(out);
}

void partFileName(const char* hostname, const char* label, char* out, size_t cap) {
  if (!cap) return;
  snprintf(out, cap, "%s-%s.bin", hostname && *hostname ? hostname : "gateway", label && *label ? label : "part");
  cleanName(out);
}

void flashFileName(const char* hostname, uint32_t t, bool withoutNvs, char* out, size_t cap) {
  if (!cap) return;
  // the civil date of t (UTC), Howard Hinnant's civil_from_days
  int64_t z = (int64_t)(t / 86400u) + 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t y = (int64_t)yoe + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;
  const unsigned mo = mp < 10 ? mp + 3 : mp - 9;
  const long yr = (long)(y + (mo <= 2 ? 1 : 0));
  if (t == 0) snprintf(out, cap, "%s-flash%s.bin", hostname && *hostname ? hostname : "gateway", withoutNvs ? "-nonvs" : "");
  else snprintf(out, cap, "%s-flash-%04ld%02u%02u%s.bin", hostname && *hostname ? hostname : "gateway", yr, mo, d,
                withoutNvs ? "-nonvs" : "");
  cleanName(out);
}

bool Streamer::next(uint32_t* off, uint32_t* len, bool* zero) {
  if (at_ >= total_) return false;
  uint32_t end = at_ + chunk_ > total_ ? total_ : at_ + chunk_;
  bool z = false;
  for (size_t i = 0; i < nZero_; i++) {
    const uint32_t a = zero_[i].off, b = zero_[i].off + zero_[i].len;
    if (at_ >= a && at_ < b) {          // inside a zero range: zeros up to its end
      z = true;
      if (end > b) end = b;
    } else if (a > at_ && a < end) {    // a zero range starts within this chunk: stop before it
      end = a;
    }
  }
  *off = at_;
  *len = end - at_;
  *zero = z;
  at_ = end;
  return true;
}

const char* excCauseName(uint32_t c) {
  switch (c) {
    case 0: return "IllegalInstruction";
    case 1: return "Syscall";
    case 2: return "InstructionFetchError";
    case 3: return "LoadStoreError";
    case 4: return "Level1Interrupt";
    case 5: return "Alloca";
    case 6: return "IntegerDivideByZero";
    case 8: return "Privileged";
    case 9: return "LoadStoreAlignment";
    case 12: return "InstrPIFDataError";
    case 13: return "LoadStorePIFDataError";
    case 14: return "InstrPIFAddrError";
    case 15: return "LoadStorePIFAddrError";
    case 16: return "InstTLBMiss";
    case 17: return "InstTLBMultiHit";
    case 18: return "InstFetchPrivilege";
    case 20: return "InstFetchProhibited";
    case 24: return "LoadStoreTLBMiss";
    case 25: return "LoadStoreTLBMultiHit";
    case 26: return "LoadStorePrivilege";
    case 28: return "LoadProhibited";
    case 29: return "StoreProhibited";
    case 32: case 33: case 34: case 35: case 36: case 37: case 38: case 39: return "Coprocessor disabled";
    default: return "";
  }
}

void backtraceText(const uint32_t* pcs, size_t n, bool corrupted, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  size_t len = 0;
  for (size_t i = 0; i < n && len + 12 < cap; i++) {
    int k = snprintf(out + len, cap - len, "%s0x%08lx", i ? " " : "", (unsigned long)pcs[i]);
    if (k < 0) break;
    len += (size_t)k;
  }
  if (corrupted && len + 14 < cap) snprintf(out + len, cap - len, "%s|<-CORRUPTED", len ? " " : "");
}

}  // namespace part
}  // namespace gw
