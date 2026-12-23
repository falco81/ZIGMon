// ZIGMon ESP32 Gateway - (1.8.0) the TI ROM bootloader over a byte link. See ti_bsl.h. Portable.
#include "ti_bsl.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace ti {

void Bsl::fail(const char* what, const char* why) { snprintf(err_, sizeof err_, "%s: %s", what, why); }

bool Bsl::send(const uint8_t* pkt, size_t n, uint32_t ackMs, const char* what) {
  rxN_ = 0;
  l_.write(pkt, n);
  uint32_t waited = 0;
  while (waited <= ackMs) {
    size_t got = l_.read(rx_ + rxN_, sizeof rx_ - rxN_, 20);
    waited += 20;
    if (!got) continue;
    rxN_ += got;
    size_t used = 0;
    int a = ackIn(rx_, rxN_, &used);
    if (a < 0) {
      if (rxN_ >= sizeof rx_) rxN_ = 0;   // noise: start over
      continue;
    }
    memmove(rx_, rx_ + used, rxN_ - used);   // what came after the ACK (an answer packet) is kept
    rxN_ -= used;
    if (a == 1) return true;
    fail(what, "the bootloader said NACK");
    return false;
  }
  fail(what, "no answer");
  return false;
}

bool Bsl::answer(uint8_t* out, size_t cap, size_t* outN, uint32_t ms, const char* what) {
  uint32_t waited = 0;
  for (;;) {
    size_t used = 0;
    int r = answerIn(rx_, rxN_, out, cap, outN, &used);
    if (r == 1) {
      memmove(rx_, rx_ + used, rxN_ - used);
      rxN_ -= used;
      const uint8_t ack[2] = {0x00, ACK};
      l_.write(ack, 2);
      return true;
    }
    if (r < 0) {
      const uint8_t nack[2] = {0x00, NACK};
      l_.write(nack, 2);
      fail(what, "a garbled answer");
      rxN_ = 0;
      return false;
    }
    if (waited > ms) break;
    size_t got = l_.read(rx_ + rxN_, sizeof rx_ - rxN_, 20);
    waited += 20;
    rxN_ += got;
  }
  fail(what, "no answer");
  return false;
}

bool Bsl::status(const char* what) {
  uint8_t pkt[8], st[4];
  size_t n = cmdPlain(CMD_GET_STATUS, pkt, sizeof pkt), sn = 0;
  if (!send(pkt, n, 1000, what) || !answer(st, sizeof st, &sn, 1000, what)) return false;
  if (sn < 1) { fail(what, "an empty status"); return false; }
  if (st[0] != STATUS_SUCCESS) { fail(what, statusName(st[0])); return false; }
  return true;
}

bool Bsl::sync() {
  for (int i = 0; i < 4; i++) {
    l_.drain();
    rxN_ = 0;
    const uint8_t s[2] = {0x55, 0x55};
    if (send(s, 2, 400, "sync")) {
      err_[0] = 0;
      return true;
    }
    // a sync sent while the ROM is mid-autobaud may be taken as a command: a few spare bytes set it straight
    const uint8_t z[2] = {0x00, 0x00};
    l_.write(z, 2);
    retries_++;
  }
  fail("sync", "the bootloader does not answer");
  return false;
}

bool Bsl::ping() {
  uint8_t pkt[8];
  size_t n = cmdPlain(CMD_PING, pkt, sizeof pkt);
  return send(pkt, n, 1000, "ping") && status("ping");
}

bool Bsl::readWord(uint32_t addr, uint8_t out[4]) {
  uint8_t pkt[16];
  size_t n = cmdMemRead32(addr, pkt, sizeof pkt), an = 0;
  uint8_t a[8];
  if (!send(pkt, n, 1000, "read") || !answer(a, sizeof a, &an, 1000, "read")) return false;
  if (an < 4) { fail("read", "a short answer"); return false; }
  memcpy(out, a, 4);
  return status("read");
}

bool Bsl::chip(Chip* c) {
  uint8_t pkt[8], id[8];
  size_t n = cmdPlain(CMD_GET_CHIP_ID, pkt, sizeof pkt), an = 0;
  if (!send(pkt, n, 1000, "chip id") || !answer(id, sizeof id, &an, 1000, "chip id") || !status("chip id")) return false;
  uint8_t ice[4], user[4], fs[4];
  if (!readWord(ADDR_ICEPICK, ice) || !readWord(ADDR_USER_ID, user) || !readWord(ADDR_FLASH_SIZE, fs)) return false;
  chipFrom(ice, user, fs, c);
  return true;
}

bool Bsl::ieee(uint8_t out[8]) {
  uint8_t lo[4], hi[4];
  if (!readWord(ADDR_IEEE, lo) || !readWord(ADDR_IEEE + 4, hi)) return false;
  for (int i = 0; i < 4; i++) {
    out[i] = hi[3 - i];
    out[4 + i] = lo[3 - i];
  }
  return true;
}

bool Bsl::crc(uint32_t addr, uint32_t size, uint32_t* out) {
  uint8_t pkt[20], a[8];
  size_t n = cmdCrc32(addr, size, pkt, sizeof pkt), an = 0;
  // the ROM reads the whole range before it answers: about 1 s for 352 KB
  if (!send(pkt, n, 5000, "crc") || !answer(a, sizeof a, &an, 5000, "crc")) return false;
  if (an < 4) { fail("crc", "a short answer"); return false; }
  // (1.9.0) the ROM answers the CRC most significant byte first (cc2538-bsl decodes it so); read the other way, a
  // good install read as a bad one ("CRC-32 is 523437cb, not cb373452") and no fingerprint matched a known image
  *out = ((uint32_t)a[0] << 24) | ((uint32_t)a[1] << 16) | ((uint32_t)a[2] << 8) | a[3];
  return status("crc");
}

bool Bsl::bankErase() {
  uint8_t pkt[8];
  size_t n = cmdPlain(CMD_BANK_ERASE, pkt, sizeof pkt);
  return send(pkt, n, 15000, "erase") && status("erase");
}

bool Bsl::sectorErase(uint32_t addr) {
  uint8_t pkt[12];
  size_t n = cmdAddr(CMD_SECTOR_ERASE, addr, pkt, sizeof pkt);
  return send(pkt, n, 5000, "sector erase") && status("sector erase");
}

bool Bsl::download(uint32_t addr, uint32_t size) {
  uint8_t pkt[16];
  size_t n = cmdAddrSize(CMD_DOWNLOAD, addr, size, pkt, sizeof pkt);
  return send(pkt, n, 2000, "download") && status("download");
}

bool Bsl::sendData(const uint8_t* p, size_t n) {
  uint8_t pkt[SEND_CHUNK + 8];
  size_t k = cmdSendData(p, n, pkt, sizeof pkt);
  return k && send(pkt, k, 10000, "write") && status("write");
}

bool Bsl::install(const uint8_t* img, size_t n, uint32_t flashBytes, Progress progress, void* ctx, char* why, size_t cap) {
  ImageInfo info;
  if (imageCheck(img, n, flashBytes, &info, why, cap)) return false;
  auto out = [&](const char* w) {
    if (why && cap) snprintf(why, cap, "%s", w);
    return false;
  };
  // A whole-flash image (with its CCFG): the bank erased. A shorter one: its own pages only (the CCFG kept).
  if (info.hasCcfg) {
    if (!bankErase()) return out(err_);
  } else {
    for (uint32_t a = 0; a < n; a += 8192)
      if (!sectorErase(a)) return out(err_);
  }
  // Written in rising order: the CCFG (the last bytes) last. Cut short before it, the flash has no valid image and
  // the ROM runs its bootloader by itself - another install always gets in.
  // (1.10.2) the progress counts the bytes really written: a router fills half the flash, the rest is blank and
  // skipped in no time, so counting the flash itself stopped the bar at ~53 % and then jumped to the end
  uint32_t data = 0, written = 0;
  for (uint32_t o = 0; o < n; o += SEND_CHUNK) {
    size_t len = n - o < SEND_CHUNK ? n - o : SEND_CHUNK;
    for (size_t i = 0; i < len; i++)
      if (img[o + i] != 0xFF) { data += (uint32_t)len; break; }
  }
  if (!data) data = 1;
  uint32_t off = 0;
  bool started = false;
  while (off < n) {
    size_t len = n - off < SEND_CHUNK ? n - off : SEND_CHUNK;
    bool blank = true;
    for (size_t i = 0; i < len; i++)
      if (img[off + i] != 0xFF) { blank = false; break; }
    if (blank) {
      started = false;   // the next data needs its address again
    } else {
      if (!started) {
        uint32_t left = (uint32_t)(n - off);
        if (!download(off, left)) return out(err_);
        started = true;
      }
      if (!sendData(img + off, len)) return out(err_);
      written += (uint32_t)len;
      if (progress && !progress(ctx, written, data)) return out("stopped");
    }
    off += (uint32_t)len;
  }
  uint32_t got = 0;
  if (!crc(0, (uint32_t)n, &got)) return out(err_);
  if (got != info.crc) {
    char w[96];
    snprintf(w, sizeof w, "written, but its CRC-32 is %08lx, not the image's %08lx", (unsigned long)got, (unsigned long)info.crc);
    return out(w);
  }
  return true;
}

bool Bsl::reset() {
  uint8_t pkt[8];
  size_t n = cmdPlain(CMD_RESET, pkt, sizeof pkt);
  return send(pkt, n, 1000, "reset");
}

}  // namespace ti
}  // namespace gw
