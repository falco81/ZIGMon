// ZIGMon ESP32 Gateway - the Gecko bootloader, XMODEM, firmware detection, .gbl checks (see efr_boot.h).
#include "efr_boot.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace gw {
namespace efr {

// ---- the bootloader's text ----------------------------------------------------------------------------
void parseBanner(const char* t, Banner* b) {
  memset(b, 0, sizeof *b);
  if (!t) return;
  const char* g = strstr(t, "Gecko Bootloader");
  if (g) {
    b->gecko = true;
    const char* v = g + strlen("Gecko Bootloader");
    while (*v == ' ' || *v == 'v' || *v == 'V') v++;
    size_t k = 0;
    while (k + 1 < sizeof b->version && (isdigit((unsigned char)v[k]) || v[k] == '.')) {
      b->version[k] = v[k];
      k++;
    }
    b->version[k] = 0;
  }
  b->menu = strstr(t, "upload gbl") != nullptr || strstr(t, "upload ebl") != nullptr;
  b->prompt = strstr(t, "BL >") != nullptr;
}

UploadResult parseUploadResult(const char* t, uint32_t* code) {
  if (code) *code = 0;
  if (!t) return UP_NONE;
  if (strstr(t, "upload complete")) return UP_COMPLETE;
  const char* a = strstr(t, "upload aborted");
  if (!a) return UP_NONE;
  if (code) {
    // "... aborted\r\nError 0x0F" or similar: the first 0x... within the next line or two
    const char* x = a + strlen("upload aborted");
    for (int k = 0; k < 48 && x[k]; k++)
      if (x[k] == '0' && (x[k + 1] == 'x' || x[k + 1] == 'X')) { *code = (uint32_t)strtoul(x + k + 2, nullptr, 16); break; }
  }
  return UP_ABORTED;
}

// ---- XMODEM ---------------------------------------------------------------------------------------------------
uint16_t Xmodem::crc(const uint8_t* p, size_t n) {
  uint16_t c = 0;
  for (size_t i = 0; i < n; i++) {
    c ^= (uint16_t)(p[i] << 8);
    for (int b = 0; b < 8; b++) c = (uint16_t)((c & 0x8000u) ? ((unsigned)c << 1) ^ 0x1021u : (unsigned)c << 1);
  }
  return c;
}

void Xmodem::begin(const uint8_t* data, size_t len, uint32_t now) {
  data_ = data;
  len_ = len;
  block_ = 0;
  at_ = now;
  retries_ = cans_ = 0;
  totalRetries_ = 0;
  st_ = len ? WAIT_C : FAILED;
  err_ = len ? "" : "nothing to send";
}

size_t Xmodem::sentBytes() const {
  if (st_ == DONE || st_ == EOT_SENT) return len_;
  size_t b = (size_t)block_ * BLOCK;
  return b > len_ ? len_ : b;
}

size_t Xmodem::packet(uint8_t* out) {
  uint8_t n = (uint8_t)(block_ + 1);   // block numbers start at 1 and wrap at 256
  out[0] = SOH;
  out[1] = n;
  out[2] = (uint8_t)(255 - n);
  size_t off = (size_t)block_ * BLOCK, take = len_ - off < BLOCK ? len_ - off : BLOCK;
  memcpy(out + 3, data_ + off, take);
  memset(out + 3 + take, 0xFF, BLOCK - take);   // the last block padded (the GBL parser stops at END)
  uint16_t c = crc(out + 3, BLOCK);
  out[3 + BLOCK] = (uint8_t)(c >> 8);
  out[4 + BLOCK] = (uint8_t)c;
  return PACKET;
}

size_t Xmodem::fail(const char* why) {
  st_ = FAILED;
  err_ = why;
  return 0;
}

size_t Xmodem::onByte(uint8_t b, uint32_t now, uint8_t* out) {
  if (b == CAN) {
    if (++cans_ >= 2) return fail("the receiver cancelled");
    return 0;
  }
  cans_ = 0;
  switch (st_) {
    case WAIT_C:
      if (b == CRC_C) {
        st_ = SENDING;
        at_ = now;
        retries_ = 0;
        return packet(out);
      }
      if (b == NAK) return fail("the receiver wants checksum XMODEM, not XMODEM-CRC");
      return 0;   // the bootloader's text ("begin upload") before the first 'C'
    case SENDING:
      if (b == ACK) {
        block_++;
        retries_ = 0;
        at_ = now;
        if ((size_t)block_ * BLOCK >= len_) {
          st_ = EOT_SENT;
          out[0] = EOT;
          return 1;
        }
        return packet(out);
      }
      if (b == NAK) {
        totalRetries_++;
        if (++retries_ > MAX_RETRIES) return fail("too many NAKs");
        at_ = now;
        return packet(out);
      }
      return 0;   // a late 'C', noise: wait for the answer or the timeout
    case EOT_SENT:
      if (b == ACK) {
        st_ = DONE;
        return 0;
      }
      if (b == NAK) {
        totalRetries_++;
        if (++retries_ > MAX_RETRIES) return fail("EOT not acknowledged");
        at_ = now;
        out[0] = EOT;
        return 1;
      }
      return 0;
    default:
      return 0;
  }
}

size_t Xmodem::tick(uint32_t now, uint8_t* out) {
  if (st_ == WAIT_C) {
    if (now - at_ > START_TIMEOUT_MS) return fail("the bootloader did not start the transfer");
    return 0;
  }
  if (st_ != SENDING && st_ != EOT_SENT) return 0;
  if (now - at_ < ACK_TIMEOUT_MS) return 0;
  totalRetries_++;
  if (++retries_ > MAX_RETRIES) return fail(st_ == SENDING ? "no answer to a block" : "no answer to EOT");
  at_ = now;
  if (st_ == EOT_SENT) {
    out[0] = EOT;
    return 1;
  }
  return packet(out);
}

// ---- detection ----------------------------------------------------------------------------------------------------
const char* firmwareName(int f) {
  switch (f) {
    case FW_NONE: return "none";
    case FW_ZIGMON: return "zigmon";
    case FW_EZSP: return "ezsp";
    case FW_SPINEL: return "spinel";
    case FW_BOOTLOADER: return "bootloader";
    case FW_OTHER: return "other";
    default: return "unknown";
  }
}

const char* firmwareLabel(int f) {
  switch (f) {
    case FW_NONE: return "nothing answers";
    case FW_ZIGMON: return "ZIGMon radio";
    case FW_EZSP: return "Zigbee NCP (EmberZNet, EZSP/ASH)";
    case FW_SPINEL: return "a radio co-processor (Spinel/HDLC: OpenThread or multiprotocol RCP)";
    case FW_BOOTLOADER: return "the Gecko bootloader (no application runs)";
    case FW_OTHER: return "an unknown firmware";
    default: return "not checked yet";
  }
}

static uint16_t crcCcitt(const uint8_t* p, size_t n) {
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    c ^= (uint16_t)(p[i] << 8);
    for (int b = 0; b < 8; b++) c = (uint16_t)((c & 0x8000u) ? ((unsigned)c << 1) ^ 0x1021u : (unsigned)c << 1);
  }
  return c;
}

static uint16_t crcX25(const uint8_t* p, size_t n) {
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    c ^= p[i];
    for (int b = 0; b < 8; b++) c = (uint16_t)((c & 1) ? (c >> 1) ^ 0x8408u : c >> 1);
  }
  return (uint16_t)~c;
}

bool looksAsh(const uint8_t* rx, size_t n) {
  // frames end with 0x7E; 0x1A (CANCEL) and 0x11/0x13 (XON/XOFF) may sit between them; 0x7D escapes
  uint8_t f[160];
  size_t k = 0;
  bool esc = false;
  for (size_t i = 0; i < n; i++) {
    uint8_t b = rx[i];
    if (b == 0x7E) {
      if (k >= 3 && (f[0] == 0xC1 || f[0] == 0xC2)) {
        uint16_t c = crcCcitt(f, k - 2);
        if (f[k - 2] == (uint8_t)(c >> 8) && f[k - 1] == (uint8_t)c) return true;
      }
      k = 0;
      esc = false;
      continue;
    }
    if (b == 0x1A) { k = 0; esc = false; continue; }   // CANCEL: what came before is dropped
    if (b == 0x11 || b == 0x13) continue;
    if (b == 0x7D) { esc = true; continue; }
    if (esc) { b ^= 0x20; esc = false; }
    if (k < sizeof f) f[k++] = b;
    else k = 0;
  }
  return false;
}

bool looksHdlc(const uint8_t* rx, size_t n) {
  uint8_t f[300];
  size_t k = 0;
  bool esc = false, open = false;
  for (size_t i = 0; i < n; i++) {
    uint8_t b = rx[i];
    if (b == 0x7E) {
      if (open && k >= 3) {
        uint16_t c = crcX25(f, k - 2);
        if (f[k - 2] == (uint8_t)c && f[k - 1] == (uint8_t)(c >> 8)) return true;
      }
      open = true;
      k = 0;
      esc = false;
      continue;
    }
    if (!open) continue;
    if (b == 0x7D) { esc = true; continue; }
    if (esc) { b ^= 0x20; esc = false; }
    if (k < sizeof f) f[k++] = b;
    else open = false;
  }
  return false;
}

Firmware classify115k(const uint8_t* rx, size_t n) {
  if (!n) return FW_NONE;
  // the bootloader's menu, as text somewhere in it
  char t[512];
  size_t m = n < sizeof t - 1 ? n : sizeof t - 1;
  for (size_t i = 0; i < m; i++) t[i] = rx[i] ? (char)rx[i] : ' ';
  t[m] = 0;
  Banner b;
  parseBanner(t, &b);
  if (b.gecko || (b.menu && b.prompt)) return FW_BOOTLOADER;
  if (looksAsh(rx, n)) return FW_EZSP;
  if (looksHdlc(rx, n)) return FW_SPINEL;
  return FW_OTHER;
}

// ---- .gbl files ------------------------------------------------------------------------------------------------------
uint32_t crc32(const uint8_t* p, size_t n, uint32_t crc) {
  crc = ~crc;
  for (size_t i = 0; i < n; i++) {
    crc ^= p[i];
    for (int b = 0; b < 8; b++) crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
  }
  return ~crc;
}

const char* gblKindName(int k) {
  switch (k) {
    case GBL_ZIGMON: return "zigmon";
    case GBL_ZIGBEE: return "zigbee";
    case GBL_THREAD: return "thread";
    case GBL_BLUETOOTH: return "bluetooth";
    default: return "other";
  }
}

static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

const char* gblCheck(const uint8_t* d, size_t n, GblInfo* o) {
  static const uint32_t T_HEADER = 0x03A617EB, T_BOOTLOADER = 0xF50909F5, T_APPLICATION = 0xF40A0AF4,
                        T_PROG = 0xFE0101FE, T_PROG_LZ4 = 0xFD0505FD, T_PROG_LZMA = 0xFD0707FD, T_ERASEPROG = 0xFD0303FD,
                        T_SE = 0x5EA617EB, T_END = 0xFC0404FC, T_ENC_DATA = 0xF90707F9, T_ENC_INIT = 0xFA0606FA;
  memset(o, 0, sizeof *o);
  o->size = (uint32_t)n;
  o->start = 0xFFFFFFFFu;
  size_t at = 0;
  bool first = true;
  uint32_t crc = 0;
  for (;;) {
    if (at + 8 > n) return "not a .gbl: it ends before its END tag";
    uint32_t id = rd32(d + at), len = rd32(d + at + 4);
    if (len > n - at - 8) return "not a .gbl: a tag runs past the end of the file";
    const uint8_t* body = d + at + 8;
    if (first) {
      if (id != T_HEADER || len < 8) return "not a .gbl (no GBL header)";
      if ((rd32(body) & 0xFF000000u) != 0x03000000u) return "a GBL of another major version";
      uint32_t type = rd32(body + 4);
      o->encrypted = (type & 1) != 0;
      o->signedImage = (type & 0x100) != 0;
      first = false;
    }
    if (id == T_END) {
      if (len != 4) return "not a .gbl: a bad END tag";
      crc = crc32(d, at + 8);
      if (crc != rd32(body)) return "the .gbl is damaged: its CRC does not match";
      break;
    }
    if (id == T_APPLICATION && len >= 28) {
      o->haveApp = true;
      o->appType = rd32(body);
      o->appVersion = rd32(body + 4);
      for (int i = 0; i < 16; i++) {
        char c = (char)body[12 + i];
        o->product[i] = c >= 32 && c < 127 ? c : (c ? '?' : 0);
      }
      o->product[16] = 0;
    } else if (id == T_PROG || id == T_ERASEPROG || id == T_PROG_LZ4 || id == T_PROG_LZMA) {
      if (len < 4) return "not a .gbl: a bad PROG tag";
      uint32_t a = rd32(body);
      if (a < o->start) o->start = a;
      o->progBytes += len - 4;
    } else if (id == T_BOOTLOADER) {
      o->bootloaderUpgrade = true;
    } else if (id == T_SE) {
      o->seUpgrade = true;
    } else if (id == T_ENC_DATA || id == T_ENC_INIT) {
      o->encrypted = true;
    }
    at += 8 + len;
  }
  if (o->haveApp && strncmp(o->product, "ZIGMon radio", 12) == 0) o->kind = GBL_ZIGMON;
  else if (o->haveApp && (o->appType & 1)) o->kind = GBL_ZIGBEE;
  else if (o->haveApp && (o->appType & 2)) o->kind = GBL_THREAD;
  else if (o->haveApp && (o->appType & 0x28)) o->kind = GBL_BLUETOOTH;
  else o->kind = GBL_OTHER;
  if (o->bootloaderUpgrade) return "it carries a bootloader upgrade: refused (this gateway never touches the EFR32's bootloader)";
  if (o->seUpgrade) return "it carries a Secure Engine upgrade: refused";
  if (!o->encrypted && o->start != 0xFFFFFFFFu && o->start < APP_START)
    return "it writes below the application area (into the bootloader): refused";
  if (!o->encrypted && !o->progBytes) return "it holds no application";
  return nullptr;
}

}  // namespace efr
}  // namespace gw
