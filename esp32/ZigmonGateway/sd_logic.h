// ZIGMon ESP32 Gateway - (audio 1.3.0, deck 1.4.0, screen 1.5.0) the microSD card's portable logic: WAV headers
// written and read, MP3 files recognised, the names a file on the card may have, where a recording goes, the card's
// cache of the deck and the screens (its file headers, which tile pictures stay in PSRAM), a CRC-32 and the IMU's
// pick-up / shake detector. No hardware, no Arduino: core_sdcard.cpp does the card, mod_audio.cpp, mod_deck.cpp and
// mod_screen.cpp use it. Unit-tested in esp32/tests/test_sdcard.cpp.
//
// The card is FAT32 only: the Arduino core's FatFs is built without exFAT (FF_FS_EXFAT 0), so an exFAT card (every
// SDXC card over 32 GB as sold) does not mount until the gateway formats it (FAT32, the whole card).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace gw {
namespace sdlogic {

// ---- WAV (RIFF, PCM) ---------------------------------------------------------------------------------------------
constexpr size_t WAV_HEAD = 44;

inline void le16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline void le32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
inline uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

// The 44-byte header of a PCM WAV whose data is `dataLen` bytes (0 while it is written: patched at its end).
inline void wavHeader(uint8_t out[WAV_HEAD], uint32_t rate, uint16_t channels, uint16_t bits, uint32_t dataLen) {
  uint16_t align = (uint16_t)(channels * (bits / 8));
  memcpy(out, "RIFF", 4);
  le32(out + 4, 36 + dataLen);
  memcpy(out + 8, "WAVEfmt ", 8);
  le32(out + 16, 16);
  le16(out + 20, 1);   // PCM
  le16(out + 22, channels);
  le32(out + 24, rate);
  le32(out + 28, rate * align);
  le16(out + 32, align);
  le16(out + 34, bits);
  memcpy(out + 36, "data", 4);
  le32(out + 40, dataLen);
}

struct WavInfo {
  uint32_t rate = 0;
  uint16_t channels = 0, bits = 0, align = 0;
  uint32_t dataAt = 0;    // where the samples start in the file
  uint32_t dataLen = 0;   // their bytes (cut to what the file holds)
};

// The first `n` bytes of a file (512 are plenty for the usual headers) of `fileLen` bytes: PCM 8 or 16 bit, mono or
// stereo, 8 000 - 48 000 Hz (WAVE_FORMAT_EXTENSIBLE with the PCM sub-format too). nullptr when it plays, else why.
inline const char* wavParse(const uint8_t* b, size_t n, uint32_t fileLen, WavInfo* w) {
  *w = WavInfo{};
  if (n < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return "not a WAV file (RIFF / WAVE)";
  size_t at = 12;
  bool haveFmt = false;
  while (at + 8 <= n) {
    uint32_t len = rd32(b + at + 4);
    const uint8_t* c = b + at + 8;
    if (!memcmp(b + at, "fmt ", 4)) {
      if (len < 16 || at + 8 + 16 > n) return "a broken fmt chunk";
      uint16_t fmt = rd16(c);
      if (fmt == 0xFFFE && len >= 40 && at + 8 + 26 <= n) fmt = rd16(c + 24);   // EXTENSIBLE: its sub-format
      if (fmt != 1) return "not PCM (compressed WAV is not played)";
      w->channels = rd16(c + 2);
      w->rate = rd32(c + 4);
      w->align = rd16(c + 12);
      w->bits = rd16(c + 14);
      haveFmt = true;
    } else if (!memcmp(b + at, "data", 4)) {
      if (!haveFmt) return "the data comes before its format";
      w->dataAt = (uint32_t)(at + 8);
      uint32_t room = fileLen > w->dataAt ? fileLen - w->dataAt : 0;
      w->dataLen = len > room ? room : len;   // a recording cut off (0 or too long a length): what is there
      if (len == 0 || len == 0xFFFFFFFFu) w->dataLen = room;
      break;
    }
    at += 8 + (size_t)len + (len & 1);
  }
  if (!haveFmt) return "no fmt chunk";
  if (!w->dataAt) return "no data chunk in the first bytes";
  if (w->channels < 1 || w->channels > 2) return "1 or 2 channels only";
  if (w->bits != 8 && w->bits != 16) return "8 or 16 bit only";
  if (w->rate < 8000 || w->rate > 48000) return "8 000 - 48 000 Hz only";
  if (w->align != w->channels * (w->bits / 8)) return "a broken block align";
  w->dataLen -= w->dataLen % w->align;
  return nullptr;
}

inline uint32_t wavMs(const WavInfo& w) {
  if (!w.rate || !w.align) return 0;
  return (uint32_t)((uint64_t)(w.dataLen / w.align) * 1000u / w.rate);
}

// `frames` frames of the file's samples (8-bit unsigned or 16-bit signed, 1 or 2 channels) -> mono s16.
inline size_t toMono(const uint8_t* in, size_t frames, const WavInfo& w, int16_t* out) {
  for (size_t i = 0; i < frames; i++) {
    const uint8_t* p = in + i * w.align;
    int32_t a, b;
    if (w.bits == 16) {
      a = (int16_t)rd16(p);
      b = w.channels == 2 ? (int16_t)rd16(p + 2) : a;
    } else {
      a = ((int32_t)p[0] - 128) * 256;
      b = w.channels == 2 ? ((int32_t)p[1] - 128) * 256 : a;
    }
    out[i] = (int16_t)((a + b) / 2);
  }
  return frames;
}

// ---- MP3 -------------------------------------------------------------------------------------------------------------
// The bytes of an ID3v2 tag at the start (0 when none): the frames start after it.
inline uint32_t id3Skip(const uint8_t* b, size_t n) {
  if (n < 10 || memcmp(b, "ID3", 3)) return 0;
  if ((b[6] | b[7] | b[8] | b[9]) & 0x80) return 0;
  uint32_t sz = ((uint32_t)b[6] << 21) | ((uint32_t)b[7] << 14) | ((uint32_t)b[8] << 7) | b[9];
  return 10 + sz + ((b[5] & 0x10) ? 10 : 0);
}
// An MPEG audio frame header's bitrate (kbit/s) and rate, for a duration estimate (Layer III only); false when not one.
inline bool mp3Frame(const uint8_t* h, uint32_t* kbps, uint32_t* rate) {
  if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) return false;
  int ver = (h[1] >> 3) & 3;   // 3 = MPEG1, 2 = MPEG2, 0 = MPEG2.5
  int layer = (h[1] >> 1) & 3;
  int bi = h[2] >> 4, ri = (h[2] >> 2) & 3;
  if (ver == 1 || layer != 1 || bi == 0 || bi == 15 || ri == 3) return false;
  static const uint16_t br1[15] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
  static const uint16_t br2[15] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
  static const uint32_t rates[3] = {44100, 48000, 32000};
  *kbps = ver == 3 ? br1[bi] : br2[bi];
  *rate = rates[ri] >> (ver == 3 ? 0 : ver == 2 ? 1 : 2);
  return true;
}

// ---- the names on the card ---------------------------------------------------------------------------------------------
// Two folders hold the audio: /sounds (sounds put there from the web page or a PC) and /rec (the recordings).
constexpr size_t NAME_LEN = 64;    // a file's name, its NUL included
constexpr size_t PATH_LEN = 80;    // "/sounds/" + a name
enum Kind : uint8_t { K_NONE = 0, K_WAV = 1, K_MP3 = 2 };

inline bool endsWith(const char* s, const char* suf) {
  size_t a = strlen(s), b = strlen(suf);
  if (b > a) return false;
  for (size_t i = 0; i < b; i++) {
    char c = s[a - b + i];
    if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    if (c != suf[i]) return false;
  }
  return true;
}
inline Kind kindOf(const char* name) {
  if (endsWith(name, ".wav") || endsWith(name, ".wave")) return K_WAV;
  if (endsWith(name, ".mp3")) return K_MP3;
  return K_NONE;
}

// A file name as the card keeps it: letters, digits, space, - _ . ( ) + only, 1-63 characters, not starting with a
// dot or a space, no "..", ending .wav, .wave or .mp3. The name is never a path: '/' and '\\' are refused.
inline bool validName(const char* n) {
  if (!n) return false;
  size_t l = strlen(n);
  if (l < 5 || l >= NAME_LEN) return false;
  if (n[0] == '.' || n[0] == ' ' || n[l - 1] == ' ' || n[l - 1] == '.') return false;
  if (strstr(n, "..")) return false;
  for (size_t i = 0; i < l; i++) {
    char c = n[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' ||
              c == '_' || c == '.' || c == '(' || c == ')' || c == '+';
    if (!ok) return false;
  }
  return kindOf(n) != K_NONE;
}

enum Dir : uint8_t { D_SOUNDS = 0, D_REC = 1, D_BAD = 255 };
inline const char* dirPath(Dir d) { return d == D_REC ? "/rec" : "/sounds"; }

// "/sounds/<name>" or "/rec/<name>" (the leading '/' optional, "sd:" in front taken off) into out; false (out
// empty) for anything else - another folder, "..", a sub-folder, a name validName() refuses.
inline bool cleanPath(const char* in, char* out, size_t cap, Dir* dir = nullptr) {
  if (cap) out[0] = 0;
  if (!in || cap < PATH_LEN) return false;
  if (!strncmp(in, "sd:", 3)) in += 3;
  if (*in == '/') in++;
  Dir d;
  const char* name;
  if (!strncmp(in, "sounds/", 7)) { d = D_SOUNDS; name = in + 7; }
  else if (!strncmp(in, "rec/", 4)) { d = D_REC; name = in + 4; }
  else return false;
  if (!validName(name)) return false;
  size_t n = (size_t)snprintf(out, cap, "%s/%s", dirPath(d), name);
  if (n >= cap) { out[0] = 0; return false; }
  if (dir) *dir = d;
  return true;
}

// ---- where a recording goes ----------------------------------------------------------------------------------------
enum RecTo : uint8_t { RT_ZIGMON = 0, RT_SD = 1, RT_BOTH = 2 };
inline const char* recToName(RecTo r) { return r == RT_SD ? "sd" : r == RT_BOTH ? "both" : "zigmon"; }
inline int recToOf(const char* s) {
  if (!s) return -1;
  if (!strcmp(s, "zigmon")) return RT_ZIGMON;
  if (!strcmp(s, "sd")) return RT_SD;
  if (!strcmp(s, "both")) return RT_BOTH;
  return -1;
}
// What a recording does: to ZIGMon (its chunks uploaded) and/or onto the card. Live listening always goes to ZIGMon
// (a card cannot listen); a recording the web page starts on the gateway itself goes onto the card only.
struct RecPlan {
  bool upload;
  bool card;
};
inline RecPlan recPlan(RecTo to, bool live, bool local, bool cardMounted) {
  if (local) return {false, cardMounted};
  RecPlan p{to != RT_SD || live, (to != RT_ZIGMON) && cardMounted};
  if (!p.upload && !p.card) p.upload = true;   // "microSD" without a card: to ZIGMon as before
  return p;
}
// The recording's file name from the clock (UTC) or, before the clock is set, the uptime: "rec-20261230-171502.wav".
inline void recName(char* out, size_t cap, int64_t unixUtc, uint32_t uptimeS) {
  if (unixUtc > 1600000000) {
    int64_t z = unixUtc / 86400 + 719468;   // civil from days (H. Hinnant)
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint32_t mp = (5 * doy + 2) / 153;
    uint32_t d = doy - (153 * mp + 2) / 5 + 1;
    uint32_t m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    uint32_t s = (uint32_t)(unixUtc % 86400);
    snprintf(out, cap, "rec-%04d%02u%02u-%02u%02u%02u.wav", (int)y, (unsigned)m, (unsigned)d, (unsigned)(s / 3600),
             (unsigned)(s / 60 % 60), (unsigned)(s % 60));
  } else {
    snprintf(out, cap, "rec-up%lu.wav", (unsigned long)uptimeS);
  }
}
// Room kept free on the card: a recording stops when less is left (and says the card is full).
constexpr uint64_t CARD_RESERVE = 1u << 20;
inline bool cardFull(uint64_t freeBytes, uint32_t wantBytes) { return freeBytes < CARD_RESERVE + wantBytes; }

// Formatting erases the card: only after the word FORMAT was typed (exactly, upper case).
inline bool formatConfirmed(const char* typed) { return typed && !strcmp(typed, "FORMAT"); }

// ---- (sdcard 1.1.0) the System page's file manager: any path on the card ----------------------------------------------
// A path "/a/b/c.txt": '/' first, components joined by one '/', each 1..FM_NAME-1 bytes (UTF-8 kept as it is), not "."
// or "..", no control character and none of \ : * ? " < > | (FAT refuses them), not ending with a space or a dot (FAT
// drops those, so two names would be one); FM_PATH bytes at most with its NUL. "/" is the card's root.
constexpr size_t FM_PATH = 200;
constexpr size_t FM_NAME = 100;

inline bool fmName(const char* n, size_t len) {
  if (!n || len == 0 || len >= FM_NAME) return false;
  if (len == 1 && n[0] == '.') return false;
  if (len == 2 && n[0] == '.' && n[1] == '.') return false;
  if (n[len - 1] == ' ' || n[len - 1] == '.') return false;
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)n[i];
    if (c < 0x20 || c == 0x7F || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
        c == '|' || c == '/')
      return false;
  }
  return true;
}
inline bool fmName(const char* n) { return n && fmName(n, strlen(n)); }

// The path made canonical into out ("a//b/" -> "/a/b", "sd:" in front taken off); false (out empty) when a component is
// refused, it is too long, or it is the root and allowRoot is false.
inline bool fmClean(const char* in, char* out, size_t cap, bool allowRoot = true) {
  if (cap) out[0] = 0;
  if (!in || cap < 2) return false;
  if (!strncmp(in, "sd:", 3)) in += 3;
  size_t o = 0;
  const char* p = in;
  while (*p) {
    while (*p == '/') p++;
    if (!*p) break;
    const char* e = p;
    while (*e && *e != '/') e++;
    size_t len = (size_t)(e - p);
    if (!fmName(p, len) || o + 1 + len + 1 > cap || o + 1 + len + 1 > FM_PATH) { out[0] = 0; return false; }
    out[o++] = '/';
    memcpy(out + o, p, len);
    o += len;
    p = e;
  }
  if (!o) {
    if (!allowRoot) return false;
    out[o++] = '/';
  }
  out[o] = 0;
  return true;
}
inline bool fmIsRoot(const char* p) { return p && p[0] == '/' && !p[1]; }
// The last component ("" for the root)
inline const char* fmBase(const char* p) {
  const char* s = strrchr(p, '/');
  return s ? s + 1 : p;
}
// The folder a (clean) path is in: "/a/b" -> "/a", "/a" -> "/"
inline void fmParent(const char* p, char* out, size_t cap) {
  const char* s = strrchr(p, '/');
  size_t n = s ? (size_t)(s - p) : 0;
  if (!n) { snprintf(out, cap, "/"); return; }
  if (n >= cap) n = cap - 1;
  memcpy(out, p, n);
  out[n] = 0;
}
// dir (clean) + name (one component) -> out; false when the name is refused or it does not fit
inline bool fmJoin(const char* dir, const char* name, char* out, size_t cap) {
  if (!fmName(name)) return false;
  int n = snprintf(out, cap, "%s/%s", fmIsRoot(dir) ? "" : dir, name);
  if (n < 0 || (size_t)n >= cap || (size_t)n >= FM_PATH) { out[0] = 0; return false; }
  return true;
}
// b is a or inside it ("/a" and "/a/x": a folder cannot be moved into itself); "/ab" is not inside "/a". FAT's names
// ignore case, so "/A/x" is inside "/a" too (else a rename would hang the folder under itself).
inline bool fmInside(const char* a, const char* b) {
  size_t n = strlen(a);
  if (fmIsRoot(a)) return true;
  for (size_t i = 0; i < n; i++) {
    unsigned char x = (unsigned char)a[i], y = (unsigned char)b[i];
    if (!y) return false;
    if (x >= 'A' && x <= 'Z') x = (unsigned char)(x + 32);
    if (y >= 'A' && y <= 'Z') y = (unsigned char)(y + 32);
    if (x != y) return false;
  }
  return b[n] == 0 || b[n] == '/';
}
// A query value as the browser sends it (encodeURIComponent: %XX, and '+' as a space from a form) into out; false for
// a broken escape, a NUL in it, or one that does not fit
inline bool fmUrlDecode(const char* in, size_t n, char* out, size_t cap) {
  size_t o = 0;
  auto hex = [](char c) -> int {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
  };
  for (size_t i = 0; i < n; i++) {
    char c = in[i];
    if (c == '%') {
      if (i + 2 >= n) return false;
      int a = hex(in[i + 1]), b = hex(in[i + 2]);
      if (a < 0 || b < 0) return false;
      c = (char)(a * 16 + b);
      i += 2;
      if (!c) return false;
    } else if (c == '+') {
      c = ' ';
    }
    if (o + 1 >= cap) return false;
    out[o++] = c;
  }
  if (!cap) return false;
  out[o] = 0;
  return true;
}
// A file opened for writing whose folder is not there (the file manager deleted /rec or /sounds, which are made only
// when the card mounts): the folder to make before trying again - true with it in dirOut; false for a read, or a file
// at the card's root.
inline bool openNeedsDir(const char* path, const char* mode, char* dirOut, size_t cap) {
  if (cap) dirOut[0] = 0;
  if (!path || !mode || (mode[0] != 'w' && mode[0] != 'a') || path[0] != '/' || cap < 2) return false;
  fmParent(path, dirOut, cap);
  if (fmIsRoot(dirOut)) { dirOut[0] = 0; return false; }
  return true;
}
// An upload's file while it comes: "<path>.part" (renamed to its name when the last piece came)
constexpr char FM_PART[] = ".part";

// ---- (sdcard 1.1.0) the card's first sector: its partitions ---------------------------------------------------------
struct Part {
  uint8_t type;      // the MBR's type byte (0x0C FAT32 LBA ...)
  bool boot;         // 0x80
  uint32_t lba;      // its first sector
  uint32_t sectors;  // its length in sectors
};
enum MbrKind : uint8_t { MBR_NONE = 0, MBR_TABLE = 1, MBR_SUPERFLOPPY = 2, MBR_GPT = 3 };
inline const char* mbrKindName(MbrKind k) {
  return k == MBR_TABLE ? "mbr" : k == MBR_SUPERFLOPPY ? "superfloppy" : k == MBR_GPT ? "gpt" : "none";
}
// The FAT volume boot sector FatFs recognises (check_fs): a jump, then "FAT32   " at 82 or "FAT" at 54
inline bool fatVbr(const uint8_t* s) {
  if (s[510] != 0x55 || s[511] != 0xAA) return false;
  if (s[0] != 0xEB && s[0] != 0xE9 && s[0] != 0xE8) return false;
  return !memcmp(s + 82, "FAT32   ", 8) || !memcmp(s + 54, "FAT", 3);
}
// What sector 0 holds: a partition table (its used entries into out, n of them), a FAT volume without one (a
// "superfloppy": the whole card is the volume, out[0] covers it when total is known), a GPT's protective entry, or
// nothing usable. An exFAT / NTFS boot sector at 0 is MBR_NONE (it is not FAT: why says so elsewhere).
inline MbrKind parseMbr(const uint8_t* s, uint64_t totalSectors, Part out[4], int* n) {
  *n = 0;
  if (s[510] != 0x55 || s[511] != 0xAA) return MBR_NONE;
  if (fatVbr(s)) {
    uint32_t tot = rd16(s + 19) ? rd16(s + 19) : rd32(s + 32);
    out[0] = Part{(uint8_t)(!memcmp(s + 82, "FAT32   ", 8) ? 0x0C : 0x06), false, 0, tot ? tot : (uint32_t)totalSectors};
    *n = 1;
    return MBR_SUPERFLOPPY;
  }
  if (!memcmp(s + 3, "EXFAT   ", 8) || !memcmp(s + 3, "NTFS    ", 8)) return MBR_NONE;
  bool gpt = false;
  for (int i = 0; i < 4; i++) {
    const uint8_t* e = s + 446 + 16 * i;
    if (e[0] != 0x00 && e[0] != 0x80) return *n ? MBR_TABLE : MBR_NONE;   // not a partition table
    uint8_t t = e[4];
    uint32_t lba = rd32(e + 8), len = rd32(e + 12);
    if (!t || !len) continue;
    if (t == 0xEE) gpt = true;
    out[(*n)++] = Part{t, e[0] == 0x80, lba, len};
  }
  if (gpt) return MBR_GPT;
  return *n ? MBR_TABLE : MBR_NONE;
}
inline const char* partTypeName(uint8_t t) {
  switch (t) {
    case 0x01: return "FAT12";
    case 0x04: case 0x06: case 0x0E: return "FAT16";
    case 0x0B: case 0x0C: return "FAT32";
    case 0x07: return "exFAT / NTFS";
    case 0x05: case 0x0F: return "extended";
    case 0x82: return "Linux swap";
    case 0x83: return "Linux";
    case 0xEE: return "GPT";
    case 0xEF: return "EFI";
    default: return "other";
  }
}

// ---- (sdcard 1.1.0) the format's progress ------------------------------------------------------------------------------
// f_mkfs blocks for its whole run: the card's task runs it and counts the sectors it writes (a disk-write hook), so the
// page polls a percentage. FatFs (R0.15) writes, for FAT32: the boot sectors, then the FAT zeroed (its sectors, one
// FAT), then the root folder's cluster, then the partition table. The FAT's size follows from the card's size as
// f_mkfs reckons it (the cluster size by FatFs' table for FAT32: 1 sector per 64 MB step up to 64 sectors).
inline uint32_t mkfsCluster(uint64_t sectors) {
  uint32_t n = (uint32_t)(sectors / 0x20000), pau = 1;
  static const uint16_t cst32[] = {1, 2, 4, 8, 16, 32, 0};
  for (int i = 0; cst32[i] && cst32[i] <= n; i++) pau <<= 1;
  return pau;
}
inline uint32_t mkfsFatSectors(uint64_t sectors) {
  if (sectors < 8) return 1;
  uint32_t pau = mkfsCluster(sectors);
  uint64_t clst = sectors / pau;
  return (uint32_t)((clst * 4 + 8 + 511) / 512);
}
enum FmtPhase : uint8_t { FP_IDLE = 0, FP_UNMOUNT, FP_START, FP_FAT, FP_ROOT, FP_REMOUNT, FP_DONE, FP_FAILED };
inline const char* fmtPhaseName(FmtPhase p) {
  switch (p) {
    case FP_UNMOUNT: return "unmount";
    case FP_START: return "start";
    case FP_FAT: return "fat";
    case FP_ROOT: return "root";
    case FP_REMOUNT: return "remount";
    case FP_DONE: return "done";
    case FP_FAILED: return "failed";
    default: return "idle";
  }
}
inline const char* fmtPhaseWords(FmtPhase p) {
  switch (p) {
    case FP_UNMOUNT: return "Unmounting the card";
    case FP_START: return "Starting the card";
    case FP_FAT: return "Writing the file allocation table";
    case FP_ROOT: return "Writing the root folder";
    case FP_REMOUNT: return "Mounting the new file system";
    case FP_DONE: return "Done";
    case FP_FAILED: return "Failed";
    default: return "";
  }
}
struct FmtProgress {
  FmtPhase phase = FP_IDLE;
  uint32_t written = 0;     // sectors f_mkfs wrote so far
  uint32_t fat = 0;         // the FAT's sectors it will write (mkfsFatSectors)
  uint32_t root = 0;        // the root folder's cluster (sectors)
  uint32_t t0 = 0, t1 = 0;  // ms: begun, ended
  void begin(uint32_t now) { *this = FmtProgress{}; phase = FP_UNMOUNT; t0 = now; }
  void to(FmtPhase p) { phase = p; }
  void card(uint64_t sectors) {
    fat = mkfsFatSectors(sectors);
    root = mkfsCluster(sectors);
    phase = FP_FAT;
  }
  // count sectors written by f_mkfs: past the FAT, the root folder
  void wrote(uint32_t count) {
    written += count;
    if (phase == FP_FAT && fat && written >= fat + 2) phase = FP_ROOT;   // + the boot sector and FSInfo before it
  }
  void end(bool ok, uint32_t now) { phase = ok ? FP_DONE : FP_FAILED; t1 = now; }
  bool running() const { return phase != FP_IDLE && phase != FP_DONE && phase != FP_FAILED; }
  // 0..100: unmount 2, start 5, the FAT 6..90 by the sectors written, the root 93, remount 97, done 100
  int pct() const {
    switch (phase) {
      case FP_UNMOUNT: return 2;
      case FP_START: return 5;
      case FP_FAT: {
        if (!fat) return 6;
        uint64_t w = written > fat ? fat : written;
        return 6 + (int)(w * 84 / fat);
      }
      case FP_ROOT: return 93;
      case FP_REMOUNT: return 97;
      case FP_DONE: return 100;
      default: return 0;
    }
  }
  uint32_t elapsed(uint32_t now) const { return t0 ? (t1 ? t1 : now) - t0 : 0; }
};

// ---- CRC-32 (IEEE, as zlib) ------------------------------------------------------------------------------------------
inline uint32_t crc32(const void* data, size_t n, uint32_t crc = 0) {
  const uint8_t* p = (const uint8_t*)data;
  crc = ~crc;
  for (size_t i = 0; i < n; i++) {
    crc ^= p[i];
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

// ---- the cache on the card: the deck's layout and pictures, ZIGMon's screens -------------------------------------------
// /zigmon/deck.bin: a BlobHead and the deck's layout (core2::Deck) as the gateway keeps it; /zigmon/screens.bin: a
// BlobHead and the screens (pscr::Layout). /zigmon/deck/p<page>-<tile>.pic: a PicHead and the picture's RGB565 rows.
// Each is written once (a new layout, a new picture), to a ".tmp" first and renamed over the old one: a power cut
// leaves the old file or the new one, never half of one; a file whose CRC or size is wrong is not used.
constexpr uint32_t BLOB_MAGIC = 0x4C42475Au;   // "ZGBL"
constexpr uint32_t PIC_MAGIC = 0x4950475Au;    // "ZGPI"
constexpr uint16_t CACHE_VER = 1;

struct BlobHead {
  uint32_t magic;
  uint16_t ver;
  uint16_t kind;     // 1 the deck, 2 the screens
  uint32_t size;     // the bytes after the head (must be sizeof the struct the build keeps)
  uint32_t rev;      // ZIGMon's revision of it
  uint32_t crc;      // of the bytes after the head
  uint32_t zero;
};
static_assert(sizeof(BlobHead) == 24, "BlobHead's size is the file's");

inline BlobHead blobHead(uint16_t kind, uint32_t rev, const void* body, uint32_t size) {
  BlobHead h{BLOB_MAGIC, CACHE_VER, kind, size, rev, crc32(body, size), 0};
  return h;
}
// The head as read: usable for a body of `want` bytes of this kind (the body's CRC checked once it is read)?
inline bool blobHeadOk(const BlobHead& h, uint16_t kind, uint32_t want) {
  return h.magic == BLOB_MAGIC && h.ver == CACHE_VER && h.kind == kind && h.size == want;
}
inline bool blobBodyOk(const BlobHead& h, const void* body) { return crc32(body, h.size) == h.crc; }

constexpr size_t SHA_LEN = 65;   // ZIGMon's SHA-256 of a tile's key (hex), its NUL included
struct PicHead {
  uint32_t magic;
  uint16_t ver;
  uint8_t page, tile;
  uint16_t w, h;
  uint32_t rev;      // the layout's revision it was drawn for
  uint32_t img;      // ZIGMon's number of the picture
  uint32_t crc;      // of the pixels
  char id[48];       // the tile's id
  char sha[SHA_LEN];
  uint8_t pad[3];
};
static_assert(sizeof(PicHead) == 140, "PicHead's size is the file's");

inline bool validSha(const char* s) {
  if (!s) return false;
  size_t n = strlen(s);
  if (n < 8 || n >= SHA_LEN) return false;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}
inline void picPath(char* out, size_t cap, int page, int tile) {
  snprintf(out, cap, "/zigmon/deck/p%d-%d.pic", page, tile);
}
// A picture file's head: for this layout (rev), this place and the tile there now (id), a sane size and body length?
inline bool picHeadOk(const PicHead& h, uint32_t rev, int page, int tile, const char* id, uint32_t fileLen, int maxSide) {
  if (h.magic != PIC_MAGIC || h.ver != CACHE_VER || h.rev != rev || h.page != page || h.tile != tile) return false;
  if (h.w < 1 || h.h < 1 || h.w > maxSide || h.h > maxSide) return false;
  if (memchr(h.id, 0, sizeof h.id) == nullptr || memchr(h.sha, 0, sizeof h.sha) == nullptr) return false;
  if (!id || strcmp(h.id, id)) return false;
  return fileLen == sizeof(PicHead) + (uint32_t)h.w * h.h * 2;
}

// Which page's pictures leave PSRAM when a new one needs room: of the pages that hold some (bytes[p] > 0), the one
// furthest from the page shown (in either direction round the deck, as the buttons step), the later one on a tie;
// never the page shown nor `keep` (the page the new picture is for). -1 when none can go.
inline int evictPage(const uint32_t* bytes, int nPages, int shown, int keep) {
  int best = -1, bestD = -1;
  for (int p = 0; p < nPages; p++) {
    if (!bytes[p] || p == shown || p == keep) continue;
    int d = p > shown ? p - shown : shown - p;
    if (nPages - d < d) d = nPages - d;
    if (d >= bestD) { best = p; bestD = d; }
  }
  return best;
}
// The pages worth having in PSRAM next, after the shown one: its neighbours (the next first), then outwards.
inline int prefetchOrder(int shown, int nPages, int* out, int cap) {
  int n = 0;
  if (nPages <= 0 || shown < 0 || shown >= nPages) return 0;
  for (int d = 1; d <= nPages / 2 && n < cap; d++) {
    int a = (shown + d) % nPages, b = (shown - d + nPages) % nPages;
    out[n++] = a;
    if (b != a && n < cap) out[n++] = b;
  }
  return n;
}

// ---- (screen 1.5.0) the IMU: a pick-up or a shake wakes the display ---------------------------------------------------
// Fed the accelerometer (mg) about 10 times a second while the display is dark. The first samples settle a resting
// baseline; then a jolt (|a - baseline| over JOLT_MG twice in a row: a shake, a tap on the desk is one sample) or a
// tilt that stays (the gravity's direction turned over 20 degrees for 3 samples: picked up) is a motion. Every sample is checked for
// sanity (a reading of 0, 0, 0 or far past 4 g is no reading: the sensor answers wrong or not at all).
class Motion {
 public:
  static constexpr int SETTLE = 5;          // samples before it judges
  static constexpr int32_t JOLT_MG = 400;   // a shake
  static constexpr int32_t TILT_COS_Q10 = 962;   // cos(20 degrees) * 1024: picked up and turned
  void reset() { n_ = 0; joltRun_ = 0; tiltRun_ = 0; bx_ = by_ = bz_ = 0; bad_ = 0; }
  // true once: a motion now
  bool feed(int32_t x, int32_t y, int32_t z) {
    int64_t m2 = (int64_t)x * x + (int64_t)y * y + (int64_t)z * z;
    if (m2 < 200LL * 200 || m2 > 6000LL * 6000) {   // no sensible reading
      if (bad_ < 255) bad_++;
      return false;
    }
    bad_ = 0;
    if (n_ < SETTLE) {   // the baseline: the mean of the first samples
      bx_ += x; by_ += y; bz_ += z;
      if (++n_ == SETTLE) { bx_ /= SETTLE; by_ /= SETTLE; bz_ /= SETTLE; }
      return false;
    }
    int32_t dx = x - bx_, dy = y - by_, dz = z - bz_;
    int64_t d2 = (int64_t)dx * dx + (int64_t)dy * dy + (int64_t)dz * dz;
    joltRun_ = d2 > (int64_t)JOLT_MG * JOLT_MG ? joltRun_ + 1 : 0;
    // the angle between the baseline and now: dot / (|b| |a|)
    int64_t dot = (int64_t)x * bx_ + (int64_t)y * by_ + (int64_t)z * bz_;
    int64_t b2 = (int64_t)bx_ * bx_ + (int64_t)by_ * by_ + (int64_t)bz_ * bz_;
    bool tilted = false;
    if (b2 > 0) {
      // dot / sqrt(b2 * m2) < cos  <=>  dot < 0 or dot^2 * 1024^2 < cos^2 * b2 * m2
      double lhs = (double)dot, rhs = (double)TILT_COS_Q10 / 1024.0;
      tilted = lhs < 0 || lhs * lhs < rhs * rhs * (double)b2 * (double)m2;
    }
    tiltRun_ = tilted ? tiltRun_ + 1 : 0;
    if (joltRun_ >= 2 || tiltRun_ >= 3) {
      reset();
      return true;
    }
    // a slow drift (the desk, the temperature) follows into the baseline
    if (!tilted && joltRun_ == 0) {
      bx_ += (x - bx_) / 16;
      by_ += (y - by_) / 16;
      bz_ += (z - bz_) / 16;
    }
    return false;
  }
  bool settled() const { return n_ >= SETTLE; }
  uint8_t badRun() const { return bad_; }

 private:
  int n_ = 0, joltRun_ = 0, tiltRun_ = 0;
  int32_t bx_ = 0, by_ = 0, bz_ = 0;
  uint8_t bad_ = 0;
};

// The IMUs a Core2 has had at 0x68: an MPU6886 (WHO_AM_I 0x75 = 0x19) or a BMI270 (CHIP_ID 0x00 = 0x24).
enum Imu : uint8_t { IMU_NONE = 0, IMU_MPU6886 = 1, IMU_BMI270 = 2 };
constexpr uint8_t IMU_ADDR = 0x68;
inline Imu imuFrom(int whoAmI75, int chipId00) {
  if (whoAmI75 == 0x19) return IMU_MPU6886;
  if (chipId00 == 0x24) return IMU_BMI270;
  return IMU_NONE;
}
inline const char* imuName(Imu i) { return i == IMU_MPU6886 ? "MPU6886" : i == IMU_BMI270 ? "BMI270" : "none"; }
// The 6 bytes of acceleration as each chip gives them, in mg: the MPU6886 big-endian at +-8 g (4096 LSB/g), the
// BMI270 little-endian at +-4 g (8192 LSB/g).
inline void imuAccel(Imu i, const uint8_t b[6], int32_t* x, int32_t* y, int32_t* z) {
  int16_t r[3];
  for (int k = 0; k < 3; k++)
    r[k] = i == IMU_MPU6886 ? (int16_t)((b[2 * k] << 8) | b[2 * k + 1]) : (int16_t)(b[2 * k] | (b[2 * k + 1] << 8));
  int32_t div = i == IMU_MPU6886 ? 4096 : 8192;
  *x = (int32_t)r[0] * 1000 / div;
  *y = (int32_t)r[1] * 1000 / div;
  *z = (int32_t)r[2] * 1000 / div;
}

}  // namespace sdlogic
}  // namespace gw
