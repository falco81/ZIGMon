// ZIGMon ESP32 Gateway - the rules of a firmware update (see core_otalogic.h). Portable.
#include "core_otalogic.h"

#include <string.h>

namespace gw {
namespace ota {

// ---- versions ----------------------------------------------------------------------------------

bool parseVersion(const char* s, Version* out) {
  if (!s) return false;
  Version v = {{0, 0, 0}};
  for (int i = 0; i < 3; i++) {
    size_t n = 0;
    uint32_t x = 0;
    while (s[n] >= '0' && s[n] <= '9') {
      if (++n > 5) return false;
      x = x * 10 + (uint32_t)(s[n - 1] - '0');
    }
    if (n == 0) return false;
    v.part[i] = x;
    s += n;
    if (i < 2) {
      if (*s != '.') return false;
      s++;
    }
  }
  if (*s) return false;
  if (out) *out = v;
  return true;
}

int compare(const Version& a, const Version& b) {
  for (int i = 0; i < 3; i++)
    if (a.part[i] != b.part[i]) return a.part[i] < b.part[i] ? -1 : 1;
  return 0;
}

bool isDowngrade(const char* next, const char* running) {
  Version a, b;
  return parseVersion(next, &a) && parseVersion(running, &b) && compare(a, b) < 0;
}

// ---- the marker ---------------------------------------------------------------------------------

static const char PREFIX[] = "ZGWFW1|";
static const size_t PREFIX_LEN = 7;

static bool fieldChar(uint8_t c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '.' || c == '|'; }

static bool allDigits(const char* s, size_t n, size_t maxN, uint32_t* out) {
  if (n == 0 || n > maxN) return false;
  uint64_t v = 0;
  for (size_t i = 0; i < n; i++) {
    if (s[i] < '0' || s[i] > '9') return false;
    v = v * 10 + (uint64_t)(s[i] - '0');
  }
  if (v > 0xFFFFFFFFull) return false;
  *out = (uint32_t)v;
  return true;
}

// (Ethernet) a board id: [a-z][a-z0-9-]{2,15}
static bool boardOk(const char* s, size_t n) {
  if (n < 3 || n > 16 || !(s[0] >= 'a' && s[0] <= 'z')) return false;
  for (size_t i = 0; i < n; i++)
    if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-')) return false;
  return true;
}
static bool boardChar(uint8_t c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; }

bool parseMarker(const char* s, size_t n, Marker* out) {
  if (!s || n < PREFIX_LEN || n > MARKER_MAX + 17 || memcmp(s, PREFIX, PREFIX_LEN) != 0 || s[n - 1] != '|') return false;
  const char* f[5];
  size_t fl[5];
  size_t k = 0;
  const char* p = s + PREFIX_LEN;
  const char* end = s + n;
  while (p < end) {
    const char* bar = (const char*)memchr(p, '|', (size_t)(end - p));
    if (!bar || k == 5) return false;
    f[k] = p;
    fl[k] = (size_t)(bar - p);
    k++;
    p = bar + 1;
  }
  if (k != 4 && k != 5) return false;
  if (k == 5 && !boardOk(f[4], fl[4])) return false;
  Marker m;
  memset(&m, 0, sizeof m);
  if (fl[0] >= sizeof m.version) return false;
  memcpy(m.version, f[0], fl[0]);
  if (!parseVersion(m.version, nullptr)) return false;
  if (fl[1] < 3 || fl[1] > 11) return false;
  for (size_t i = 0; i < fl[1]; i++) {
    char c = f[1][i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z'))) return false;
  }
  memcpy(m.chip, f[1], fl[1]);
  if (!allDigits(f[2], fl[2], 3, &m.protocol) || !allDigits(f[3], fl[3], 10, &m.build)) return false;
  if (k == 5) memcpy(m.board, f[4], fl[4]);
  if (out) *out = m;
  return true;
}

void MarkerScanner::reset() {
  len_ = 0;
  pipes_ = 0;
  found_ = false;
  tail_ = false;
  tl_ = 0;
  pos_ = 0;
  start_ = 0;
  memset(&m_, 0, sizeof m_);
}

// The partial match broke at byte c (at pos_): 'Z' may start a new one (no other overlap is
// possible: 'Z' is in the prefix only at its start, and never in a field).
void MarkerScanner::restart(uint8_t c) {
  len_ = 0;
  pipes_ = 0;
  if (c == 'Z') {
    buf_[len_++] = 'Z';
    start_ = pos_;
  }
}

void MarkerScanner::feed(const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n && (!found_ || tail_); i++, pos_++) {
    uint8_t c = p[i];
    if (tail_) {
      // (Ethernet) after the five fields: a board id and '|', or none
      if (c == '|' && boardOk(tb_, tl_)) {
        memcpy(m_.board, tb_, tl_);
        m_.board[tl_] = 0;
        tail_ = false;
      } else if (boardChar(c) && tl_ < 16) {
        tb_[tl_++] = (char)c;
      } else {
        tail_ = false;   // no board field: the generic board
      }
      continue;
    }
    if (len_ == 0) {
      if (c != 'Z') {
        // Fast path: jump to the next 'Z' of this chunk.
        const void* z = memchr(p + i, 'Z', n - i);
        if (!z) { pos_ += (uint32_t)(n - i); return; }
        size_t skip = (size_t)((const uint8_t*)z - (p + i));
        i += skip;
        pos_ += (uint32_t)skip;
      }
      buf_[len_++] = 'Z';
      start_ = pos_;
      continue;
    }
    if (len_ < PREFIX_LEN) {
      if (c == (uint8_t)PREFIX[len_]) buf_[len_++] = (char)c;
      else restart(c);
      continue;
    }
    if (!fieldChar(c) || len_ >= MARKER_MAX) {
      restart(c);
      continue;
    }
    buf_[len_++] = (char)c;
    if (c == '|' && ++pipes_ == 4) {
      Marker m;
      if (parseMarker(buf_, len_, &m)) {
        m_ = m;
        found_ = true;
        tail_ = true;   // the board field may follow
        tl_ = 0;
      } else {
        len_ = 0;
        pipes_ = 0;
      }
    }
  }
}

// ---- the image -----------------------------------------------------------------------------------

struct ChipId {
  const char* name;
  int id;
  const char* wrong;   // what imageProblem() says about an image for it
};
static const ChipId kChips[] = {
    {"esp32", 0, "the image is for the classic ESP32, not for this gateway's chip"},
    {"esp32s2", 2, "the image is for the ESP32-S2, not for this gateway's chip"},
    {"esp32c3", 5, "the image is for the ESP32-C3, not for this gateway's chip"},
    {"esp32s3", 9, "the image is for the ESP32-S3, not for this gateway's chip"},
    {"esp32c2", 12, "the image is for the ESP32-C2, not for this gateway's chip"},
    {"esp32c6", 13, "the image is for the ESP32-C6, not for this gateway's chip"},
    {"esp32c5", 23, "the image is for the ESP32-C5, not for this gateway's chip"}};

int chipId(const char* chip) {
  for (const auto& c : kChips)
    if (chip && strcmp(c.name, chip) == 0) return c.id;
  return -1;
}

const char* chipOfId(int id) {
  for (const auto& c : kChips)
    if (c.id == id) return c.name;
  return nullptr;
}

// (Pi) the Raspberry Pi build: the program itself, a 64-bit ELF for this processor
#if defined(__aarch64__)
static const int kLinuxMachine = 183;   // EM_AARCH64
#elif defined(__x86_64__)
static const int kLinuxMachine = 62;    // EM_X86_64 (the host tests)
#else
static const int kLinuxMachine = 0;
#endif
const char* linuxImageProblem(const uint8_t* head, size_t n, int machine) {
  if (!head || n < 64 || memcmp(head, "\x7f" "ELF", 4) != 0)
    return "not a Raspberry Pi package: use the zigmon-gw program of a release (ZigmonGateway-<version>-linux-rpi-zero2w.bin)";
  if (head[4] != 2 || head[5] != 1) return "not a 64-bit little-endian program: the Raspberry Pi build is 64-bit (arm64)";
  if ((head[16] | (head[17] << 8)) != 2 && (head[16] | (head[17] << 8)) != 3) return "not a program (an ELF object or library)";
  int m = head[18] | (head[19] << 8);
  if (machine && m != machine) return m == 183 ? "the program is for arm64 (a Raspberry Pi), not this computer" : "the program is for another processor, not arm64";
  return nullptr;
}

// (Pico) the Raspberry Pi Pico 2 W's update: gzip (the program compressed, arduino-pico's OTA bootloader inflates it
// over the flash at the next start) whose header comment (FLG.FCOMMENT) carries the ZGWFW1 marker in plain text
const char* picoImageProblem(const uint8_t* head, size_t n) {
  if (!head || n < 18 || head[0] != 0x1f || head[1] != 0x8b)
    return "not a Pico 2 W update: use ZigmonGateway-<version>-rp2350-pico2w.bin of a release (the .uf2 is for the "
           "RP2350 drive, not for an update)";
  if (head[2] != 8) return "not a deflate stream (gzip method 8)";
  uint8_t flg = head[3];
  if (!(flg & 0x10)) return "the update carries no marker in its gzip header (not built by tools/esp32_fw_dist.py)";
  if (flg & 0xE0) return "the gzip header has reserved flags set";
  size_t at = 10;
  if (flg & 0x04) {   // FEXTRA
    if (at + 2 > n) return "the gzip header is cut short";
    at += 2 + (size_t)(head[at] | (head[at + 1] << 8));
  }
  if (flg & 0x08) {   // FNAME
    while (at < n && head[at]) at++;
    at++;
  }
  if (at + 7 > n || memcmp(head + at, "ZGWFW1|", 7) != 0) return "the gzip header's comment is not a ZGWFW1 marker";
  return nullptr;
}

const char* imageProblem(const uint8_t* head, size_t n, const char* chip) {
  if (chip && strcmp(chip, "linux") == 0) return linuxImageProblem(head, n, kLinuxMachine);
  if (chip && strcmp(chip, "rp2350") == 0) return picoImageProblem(head, n);
  if (n < IMAGE_HEAD_MIN || !head || head[0] != 0xE9)
    return "not an ESP32 app image (no 0xE9 magic): use ZigmonGateway.ino.bin from Export Compiled Binary";
  int id = head[12] | (head[13] << 8);
  int want = chipId(chip);
  if (want < 0 || id != want) {
    for (const auto& c : kChips)
      if (c.id == id) return c.wrong;
    return "the image is for a chip this gateway does not know";
  }
  // An app image's first segment starts with esp_app_desc_t (magic 0xABCD5432) right after
  // the 24-byte image header and the 8-byte segment header. A bootloader - and the S3's or C3's
  // merged .bin, which starts with the bootloader at 0x0 - has none.
  static const uint8_t kDesc[4] = {0x32, 0x54, 0xCD, 0xAB};
  if (memcmp(head + APP_DESC_AT, kDesc, 4) != 0)
    return "a bootloader or a merged .bin, not the app: use ZigmonGateway.ino.bin from Export Compiled Binary";
  return nullptr;
}

// ---- the upload ------------------------------------------------------------------------------------

Upload::Check Upload::check(uint32_t offset, size_t len) const {
  if (!active_) return Check::NotActive;
  if (offset != got_) return Check::WrongOffset;
  if (len == 0) return Check::Empty;
  if (len > max_) return Check::TooBig;
  if ((uint64_t)got_ + len > size_) return Check::Overflow;
  return Check::Ok;
}

uint8_t Upload::progress() const {
  if (!active_ || !size_) return 0;
  uint64_t p = (uint64_t)got_ * 100 / size_;
  return (uint8_t)(p > 99 ? 99 : p);
}

void RateBucket::reset(uint32_t nowMs) {
  milli_ = burst_ * 60000ull;
  last_ = nowMs;
}

void RateBucket::refill(uint32_t nowMs) {
  uint32_t dt = nowMs - last_;   // wraps fine
  last_ = nowMs;
  uint64_t cap = burst_ * 60000ull;
  uint64_t add = (uint64_t)dt * rate_;
  milli_ = (cap - milli_ < add) ? cap : milli_ + add;
}

bool RateBucket::take(uint32_t nowMs, uint32_t n, uint32_t* retryS) {
  refill(nowMs);
  uint64_t need = (uint64_t)n * 60000ull;
  if (milli_ >= need) {
    milli_ -= need;
    return true;
  }
  if (retryS) {
    // ms until enough tokens: (need - have) / rate (tokens x 60000 per ms = rate)
    uint64_t ms = rate_ ? (need - milli_ + rate_ - 1) / rate_ : 60000;
    uint32_t s = (uint32_t)((ms + 999) / 1000);
    *retryS = s < 1 ? 1 : s;
  }
  return false;
}

// ---- pending verify ---------------------------------------------------------------------------

VerifyTimer::Action VerifyTimer::tick(uint32_t nowS, bool netUp) {
  if (!pending_) return Action::None;
  if (confirm_) {
    pending_ = false;
    return Action::MarkValid;
  }
  if (netUp) {
    if (!upSince_) upSince_ = nowS;
    if (nowS - upSince_ >= GW_OTA_SETTLE_S) {
      pending_ = false;
      return Action::MarkValid;
    }
  } else {
    upSince_ = 0;   // it must stay up for the whole settle time
  }
  if (nowS - start_ >= GW_OTA_VERIFY_S) {
    pending_ = false;
    return Action::Revert;
  }
  return Action::None;
}

uint32_t VerifyTimer::left(uint32_t nowS) const {
  if (!pending_) return 0;
  uint32_t el = nowS - start_;
  return el >= GW_OTA_VERIFY_S ? 0 : GW_OTA_VERIFY_S - el;
}

// ---- the boot decision ------------------------------------------------------------------------------

BootDecision decideBoot(const BootInput& in) {
  BootDecision d = {BootVerdict::Normal, 0, false};
  bool haveTry = in.tryLabel && in.tryLabel[0];
  bool onTry = haveTry && in.running && strcmp(in.running, in.tryLabel) == 0;
  if (haveTry && !onTry) {
    // We switched to tryLabel, but this is another image: the bootloader went back (ESP-IDF's
    // rollback after an unconfirmed start), or the switched-to image never started.
    d.updateFailed = true;
  }
  if (in.bootloaderRollback) {
    // ESP-IDF counts the starts itself: a second unconfirmed one never gets here.
    if (in.bootloaderPending) {
      d.verdict = BootVerdict::Pending;
      d.boots = (uint8_t)(in.bootsBefore + 1);
    }
    return d;
  }
  if (!onTry) return d;
  d.boots = (uint8_t)(in.bootsBefore + 1);
  d.verdict = d.boots > MAX_UNCONFIRMED_BOOTS ? BootVerdict::Revert : BootVerdict::Pending;
  return d;
}

}  // namespace ota
}  // namespace gw
