// ZIGMon ESP32 Gateway - (1.8.0) the TI CC2652P's UART: the ROM bootloader, Z-Stack MT, images. See ti_proto.h. Portable.
#include "ti_proto.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace ti {

const char* statusName(uint8_t st) {
  switch (st) {
    case 0x40: return "success";
    case 0x41: return "unknown command";
    case 0x42: return "invalid command";
    case 0x43: return "invalid address";
    case 0x44: return "flash failed";
    default: return "unknown status";
  }
}

size_t packet(uint8_t cmd, const uint8_t* args, size_t n, uint8_t* out, size_t cap) {
  if (n > 252 || cap < n + 3) return 0;
  uint8_t sum = cmd;
  for (size_t i = 0; i < n; i++) sum = (uint8_t)(sum + args[i]);
  out[0] = (uint8_t)(n + 3);
  out[1] = sum;
  out[2] = cmd;
  if (n) memcpy(out + 3, args, n);
  return n + 3;
}

namespace {
void be32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}
void say(char* why, size_t cap, const char* what) {
  if (why && cap) snprintf(why, cap, "%s", what);
}
}  // namespace

size_t cmdPlain(uint8_t cmd, uint8_t* out, size_t cap) { return packet(cmd, nullptr, 0, out, cap); }

size_t cmdAddrSize(uint8_t cmd, uint32_t addr, uint32_t size, uint8_t* out, size_t cap) {
  uint8_t a[8];
  be32(a, addr);
  be32(a + 4, size);
  return packet(cmd, a, 8, out, cap);
}

size_t cmdAddr(uint8_t cmd, uint32_t addr, uint8_t* out, size_t cap) {
  uint8_t a[4];
  be32(a, addr);
  return packet(cmd, a, 4, out, cap);
}

size_t cmdCrc32(uint32_t addr, uint32_t size, uint8_t* out, size_t cap) {
  uint8_t a[12];
  be32(a, addr);
  be32(a + 4, size);
  be32(a + 8, 0);
  return packet(CMD_CRC32, a, 12, out, cap);
}

size_t cmdMemRead32(uint32_t addr, uint8_t* out, size_t cap) {
  uint8_t a[6];
  be32(a, addr);
  a[4] = 1;   // access width: 32 bits
  a[5] = 1;   // one word
  return packet(CMD_MEMORY_READ, a, 6, out, cap);
}

size_t cmdSendData(const uint8_t* data, size_t n, uint8_t* out, size_t cap) {
  if (n == 0 || n > 252) return 0;
  return packet(CMD_SEND_DATA, data, n, out, cap);
}

int ackIn(const uint8_t* rx, size_t n, size_t* used) {
  for (size_t i = 0; i + 1 < n; i++) {
    if (rx[i] != 0x00) continue;
    if (rx[i + 1] == ACK || rx[i + 1] == NACK) {
      if (used) *used = i + 2;
      return rx[i + 1] == ACK ? 1 : 0;
    }
  }
  return -1;
}

int answerIn(const uint8_t* rx, size_t n, uint8_t* out, size_t cap, size_t* outN, size_t* used) {
  // the ROM may send a 0x00 before the packet: skip leading zeros (a packet's size is at least 3)
  size_t i = 0;
  while (i < n && rx[i] == 0x00) i++;
  if (i + 2 > n) return 0;
  uint8_t size = rx[i];
  if (size < 3) return -1;
  if (i + size > n) return 0;
  size_t dn = size - 2;
  uint8_t sum = 0;
  for (size_t k = 0; k < dn; k++) sum = (uint8_t)(sum + rx[i + 2 + k]);
  if (sum != rx[i + 1] || dn > cap) return -1;
  memcpy(out, rx + i + 2, dn);
  if (outN) *outN = dn;
  if (used) *used = i + size;
  return 1;
}

uint32_t chipId(const uint8_t* a) { return ((uint32_t)a[2] << 8) | a[3]; }
uint32_t le32(const uint8_t* a) { return (uint32_t)a[0] | ((uint32_t)a[1] << 8) | ((uint32_t)a[2] << 16) | ((uint32_t)a[3] << 24); }

bool chipFrom(const uint8_t icepick[4], const uint8_t userId[4], const uint8_t flashSectors[4], Chip* c) {
  memset(c, 0, sizeof *c);
  c->waferId = ((((uint32_t)(icepick[3] & 0x0F) << 16) + ((uint32_t)icepick[2] << 8) + (icepick[1] & 0xF0)) >> 4);
  c->pg = (icepick[3] & 0xF0) >> 4;
  c->protocols = userId[1] >> 4;
  c->package = userId[2] & 0x03;
  c->pageBytes = (c->waferId == 0xBB41 || c->waferId == 0xBB77 || c->waferId == 0xBB7A) ? 8192 : 4096;
  c->flashBytes = (uint32_t)flashSectors[0] * c->pageBytes;
  if (c->waferId == 0xBB41) {
    snprintf(c->name, sizeof c->name, "CC26x2/CC13x2 (PG%u)", (unsigned)c->pg);
    return true;
  }
  if (c->waferId == 0xBB77 || c->waferId == 0xBB7A) {
    snprintf(c->name, sizeof c->name, "CC26x2R7/CC13x2x7 (PG%u)", (unsigned)c->pg);
    return true;
  }
  if (c->waferId == 0xB99A || c->waferId == 0xB9BE) {
    snprintf(c->name, sizeof c->name, "CC26x0/CC13x0 (PG%u)", (unsigned)c->pg);
    return true;
  }
  snprintf(c->name, sizeof c->name, "unknown (wafer 0x%05X)", (unsigned)c->waferId);
  return false;
}

// ---- CRC-32 (zlib) ---------------------------------------------------------------------------------------------------------
uint32_t crc32Update(uint32_t crc, const uint8_t* p, size_t n) {
  crc = ~crc;
  for (size_t i = 0; i < n; i++) {
    crc ^= p[i];
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}
uint32_t crc32(const uint8_t* p, size_t n) { return crc32Update(0, p, n); }

const char* imageCheck(const uint8_t* img, size_t n, uint32_t flashBytes, ImageInfo* info, char* why, size_t cap) {
  ImageInfo x = {};
  const char* bad = nullptr;
  if (!flashBytes) flashBytes = CC2652_FLASH;
  x.size = (uint32_t)n;
  if (!img || n < 64) bad = "not an image (too short)";
  else if (n > flashBytes) bad = "larger than the radio's flash";
  else if (n % 4) bad = "its size is not a multiple of 4";
  if (!bad) {
    x.stack = le32(img);
    x.resetVector = le32(img + 4);
    if ((x.stack & 0xFFF00000u) != 0x20000000u) bad = "not a CC26xx program (its stack pointer is not in RAM)";
    else if (!(x.resetVector & 1) || (x.resetVector & ~1u) >= flashBytes) bad = "not a CC26xx program (its reset vector)";
  }
  if (!bad) {
    x.hasCcfg = n == flashBytes;
    if (x.hasCcfg) {
      uint32_t bl = le32(img + flashBytes - CCFG_LEN + CCFG_BL_CONFIG);
      x.bootloader = (bl >> 24) == 0xC5;
      x.backdoor = (bl & 0xFF) == 0xC5;
      x.backdoorDio = (uint8_t)((bl >> 8) & 0xFF);
      x.backdoorHigh = (bl >> 16) & 1;
      if (!x.bootloader) bad = "its CCFG disables the bootloader: the radio could never be installed again";
      else if (!x.backdoor) bad = "its CCFG disables the bootloader's backdoor line: the radio could never be installed again";
    } else if (n > flashBytes - 8192) {
      bad = "it reaches the CCFG's page but is not the whole flash";
    }
  }
  if (!bad) {
    x.crc = crc32(img, n);
    x.fingerprint = crc32(img, n < FINGERPRINT_LEN ? n : FINGERPRINT_LEN);
  }
  if (info) *info = x;
  if (bad) say(why, cap, bad);
  return bad;
}

// ---- Intel hex ---------------------------------------------------------------------------------------------------------------
namespace {
int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}
}  // namespace

bool hexToBin(const char* hex, size_t n, uint8_t* out, uint32_t flashBytes, uint32_t* top, char* why, size_t cap) {
  memset(out, 0xFF, flashBytes);
  uint32_t base = 0, hi = 0;
  size_t i = 0;
  unsigned line = 0;
  bool ended = false;
  while (i < n && !ended) {
    while (i < n && (hex[i] == '\r' || hex[i] == '\n' || hex[i] == ' ')) i++;
    if (i >= n) break;
    line++;
    if (hex[i] != ':') { if (why) snprintf(why, cap, "line %u: not Intel hex", line); return false; }
    i++;
    uint8_t rec[262];
    size_t rn = 0;
    while (i + 1 < n && hex[i] != '\r' && hex[i] != '\n') {
      int a = hexv(hex[i]), b = hexv(hex[i + 1]);
      if (a < 0 || b < 0 || rn >= sizeof rec) { if (why) snprintf(why, cap, "line %u: bad hex", line); return false; }
      rec[rn++] = (uint8_t)(a << 4 | b);
      i += 2;
    }
    if (rn < 5 || rn != (size_t)rec[0] + 5u) { if (why) snprintf(why, cap, "line %u: bad length", line); return false; }
    uint8_t sum = 0;
    for (size_t k = 0; k < rn; k++) sum = (uint8_t)(sum + rec[k]);
    if (sum) { if (why) snprintf(why, cap, "line %u: bad checksum", line); return false; }
    uint8_t len = rec[0], type = rec[3];
    uint32_t addr = ((uint32_t)rec[1] << 8) | rec[2];
    if (type == 0) {
      uint32_t at = base + addr;
      // (64-bit: an extended address of 0xFFFF with a record near 0xFFFF wrapped the 32-bit sum past the check, and the
      // bytes went just before the buffer)
      if ((uint64_t)at + len > flashBytes) { if (why) snprintf(why, cap, "line %u: outside the flash", line); return false; }
      memcpy(out + at, rec + 4, len);
      if (at + len > hi) hi = at + len;
    } else if (type == 1) {
      ended = true;
    } else if (type == 2 && len == 2) {
      base = (((uint32_t)rec[4] << 8) | rec[5]) << 4;
    } else if (type == 4 && len == 2) {
      base = (((uint32_t)rec[4] << 8) | rec[5]) << 16;
    } else if (type == 3 || type == 5) {
      // start addresses: not needed
    } else {
      if (why) snprintf(why, cap, "line %u: record type %u", line, (unsigned)type);
      return false;
    }
  }
  if (!hi) { say(why, cap, "no data"); return false; }
  if (top) *top = hi;
  return true;
}

// ---- MT ------------------------------------------------------------------------------------------------------------------------
size_t mtFrame(uint8_t cmd0, uint8_t cmd1, const uint8_t* data, size_t n, uint8_t* out, size_t cap) {
  if (n > 250 || cap < n + 5) return 0;
  out[0] = MT_SOF;
  out[1] = (uint8_t)n;
  out[2] = cmd0;
  out[3] = cmd1;
  if (n) memcpy(out + 4, data, n);
  uint8_t fcs = 0;
  for (size_t i = 1; i < n + 4; i++) fcs ^= out[i];
  out[n + 4] = fcs;
  return n + 5;
}

bool mtNext(const uint8_t* rx, size_t n, size_t* from, MtFrame* f) {
  size_t i = from ? *from : 0;
  for (; i < n; i++) {
    if (rx[i] != MT_SOF) continue;
    if (i + 5 > n) break;
    uint8_t len = rx[i + 1];
    if (len > 250) continue;
    if (i + 5u + len > n) break;
    uint8_t fcs = 0;
    for (size_t k = i + 1; k < i + 4u + len; k++) fcs ^= rx[k];
    if (fcs != rx[i + 4 + len]) continue;
    f->len = len;
    f->cmd0 = rx[i + 2];
    f->cmd1 = rx[i + 3];
    memcpy(f->data, rx + i + 4, len);
    if (from) *from = i + 5 + len;
    return true;
  }
  if (from) *from = i;
  return false;
}

bool mtPingAnswer(const MtFrame& f, uint16_t* caps) {
  if (f.cmd0 != 0x61 || f.cmd1 != 0x01 || f.len != 2) return false;
  if (caps) *caps = (uint16_t)(f.data[0] | (f.data[1] << 8));
  return true;
}

bool mtVersion(const MtFrame& f, ZnpVersion* v) {
  if (f.cmd0 != 0x61 || f.cmd1 != 0x02 || f.len < 5) return false;
  memset(v, 0, sizeof *v);
  v->transport = f.data[0];
  v->product = f.data[1];
  v->major = f.data[2];
  v->minor = f.data[3];
  v->maint = f.data[4];
  if (f.len >= 9) v->revision = le32(f.data + 5);
  return true;
}

void znpVersionText(const ZnpVersion& v, char* out, size_t cap) {
  const char* stack = v.product == 1 ? "Z-Stack 3.0.x" : v.product == 2 ? "Z-Stack 3.x.0" : v.product == 0 ? "Z-Stack 1.2" : "Z-Stack";
  if (v.revision) snprintf(out, cap, "%s %lu", stack, (unsigned long)v.revision);
  else snprintf(out, cap, "%s %u.%u.%u", stack, (unsigned)v.major, (unsigned)v.minor, (unsigned)v.maint);
}

// ---- modes -------------------------------------------------------------------------------------------------------------------
const char* modeId(int m) {
  switch (m) {
    case MODE_COORDINATOR: return "coordinator";
    case MODE_ROUTER: return "router";
    case MODE_THREAD_RCP: return "thread_rcp";
    case MODE_ZIGMON: return "zigmon";
    default: return "off";
  }
}

int modeFromId(const char* id) {
  if (!id) return -1;
  for (int m = 0; m < MODE_COUNT; m++)
    if (strcmp(id, modeId(m)) == 0) return m;
  return -1;
}

const char* modeLabel(int m) {
  switch (m) {
    case MODE_COORDINATOR: return "Zigbee coordinator (Z-Stack ZNP)";
    case MODE_ROUTER: return "Zigbee router (Z-Stack)";
    case MODE_THREAD_RCP: return "Thread RCP (OpenThread)";
    case MODE_ZIGMON: return "ZIGMon radio";
    default: return "Off (held in reset)";
  }
}

const char* foundName(int f) {
  switch (f) {
    case FOUND_ZNP: return "znp";
    case FOUND_SILENT: return "silent";
    case FOUND_EMPTY: return "empty";
    case FOUND_RCP: return "rcp";
    case FOUND_ZIGMON: return "zigmon";
    case FOUND_ROUTER_CLI: return "router_cli";
    default: return "nothing";
  }
}

const char* efrModeId(int m) {
  switch (m) {
    case MODE_COORDINATOR: return "zigbee_ncp";
    case MODE_ROUTER: return "zigbee_router";
    case MODE_THREAD_RCP: return "thread_rcp";
    case MODE_ZIGMON: return "zigmon";
    default: return "";
  }
}

int modeFromEfrId(const char* id) {
  if (!id || !*id) return -1;
  for (int m = MODE_COORDINATOR; m < MODE_COUNT; m++)
    if (!strcmp(id, efrModeId(m))) return m;
  int m = modeFromId(id);
  return m > MODE_OFF && m < MODE_COUNT ? m : -1;
}

const char* modeProduct(int m) {
  switch (m) {
    case MODE_COORDINATOR: return "Z-Stack coordinator";
    case MODE_ROUTER: return "Z-Stack router";
    case MODE_THREAD_RCP: return "OpenThread RCP";
    case MODE_ZIGMON: return "ZIGMon radio";
    default: return "";
  }
}

const char* efrModeState(int coreState, int modeState) {
  if (coreState == 0) return "off";
  if (coreState == 1 || coreState == 5) return "starting";
  switch (modeState) {
    case MS_RUNNING: return "running";
    case MS_ASSUMED: return "assumed";
    case MS_NEEDS_IMAGE:
    case MS_EMPTY: return "needs_image";
    case MS_NO_ANSWER: return "no_answer";
    default: return "off";
  }
}

const char* modeStateName(int s) {
  switch (s) {
    case MS_RUNNING: return "running";
    case MS_ASSUMED: return "assumed";
    case MS_NEEDS_IMAGE: return "needs_image";
    case MS_EMPTY: return "empty";
    case MS_NO_ANSWER: return "no_answer";
    default: return "off";
  }
}

Decision decide(int mode, int found, bool knownRouter) {
  Decision d = {MS_OFF, false, false, false};
  if (mode == MODE_OFF) return d;
  if (found == FOUND_NOTHING) { d.state = MS_NO_ANSWER; return d; }
  if (found == FOUND_EMPTY) { d.state = MS_EMPTY; return d; }
  if (mode == MODE_COORDINATOR) {
    if (found == FOUND_ZNP) { d.state = MS_RUNNING; d.run = true; d.bridge = true; return d; }
    d.state = MS_NEEDS_IMAGE;           // a router, an RCP (or something silent) runs: the coordinator image is to be installed
    return d;
  }
  if (mode == MODE_ZIGMON) {
    if (found == FOUND_ZIGMON) { d.state = MS_RUNNING; d.run = true; d.handOver = true; return d; }
    d.state = MS_NEEDS_IMAGE;
    return d;
  }
  if (mode == MODE_THREAD_RCP) {
    if (found == FOUND_RCP) { d.state = MS_RUNNING; d.run = true; d.bridge = true; return d; }
    d.state = MS_NEEDS_IMAGE;
    return d;
  }
  // the router: ZIGMon's build answers on its console (the client talks to it); another router says nothing
  if (found == FOUND_ROUTER_CLI) { d.state = MS_RUNNING; d.run = true; d.handOver = true; return d; }
  if (found == FOUND_ZNP || found == FOUND_RCP || found == FOUND_ZIGMON) { d.state = MS_NEEDS_IMAGE; return d; }   // another answers
  // (1.10.1) a router whose console is silent: the client gets the UART all the same - the page is the EFR32 router's
  // (its console and raw listen for a look at the line, the neighbourhood from ZIGMon's map), its console asked again
  d.state = knownRouter ? MS_RUNNING : MS_ASSUMED;
  d.run = true;
  d.handOver = true;
  return d;
}

}  // namespace ti
}  // namespace gw
