// ZIGMon ESP32 Gateway - the TCP serial bridge's portable part (see efr_bridge.h).
#include "efr_bridge.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace efr {

// ---- the ring ---------------------------------------------------------------------------------------------------------------------
size_t ByteRing::push(const uint8_t* p, size_t n) {
  size_t k = n < space() ? n : space();
  for (size_t done = 0; done < k;) {
    size_t run = cap_ - head_;
    if (run > k - done) run = k - done;
    memcpy(buf_ + head_, p + done, run);
    head_ = (head_ + run) % cap_;
    done += run;
  }
  used_ += k;
  return k;
}

size_t ByteRing::peek(const uint8_t** p) const {
  if (!used_) { *p = nullptr; return 0; }
  *p = buf_ + tail_;
  size_t run = cap_ - tail_;
  return run < used_ ? run : used_;
}

void ByteRing::drop(size_t n) {
  if (n > used_) n = used_;
  tail_ = (tail_ + n) % (cap_ ? cap_ : 1);
  used_ -= n;
  if (!used_) head_ = tail_ = 0;
}

// ---- the allow-list -----------------------------------------------------------------------------------------------------------------
bool parseIp4(const char* s, size_t len, uint32_t* out) {
  uint32_t ip = 0;
  size_t i = 0;
  for (int part = 0; part < 4; part++) {
    if (i >= len || s[i] < '0' || s[i] > '9') return false;
    unsigned v = 0;
    int digits = 0;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
      v = v * 10 + (unsigned)(s[i] - '0');
      if (++digits > 3 || v > 255) return false;
      i++;
    }
    if (digits > 1 && s[i - digits] == '0') return false;   // no leading zeros (no octal surprises)
    ip = (ip << 8) | v;
    if (part < 3) {
      if (i >= len || s[i] != '.') return false;
      i++;
    }
  }
  if (i != len) return false;
  *out = ip;
  return true;
}

void ip4Text(uint32_t ip, char* out, size_t cap) {
  snprintf(out, cap, "%u.%u.%u.%u", (unsigned)(ip >> 24), (unsigned)((ip >> 16) & 255), (unsigned)((ip >> 8) & 255), (unsigned)(ip & 255));
}

static uint32_t maskOf(uint8_t bits) { return bits == 0 ? 0 : bits >= 32 ? 0xFFFFFFFFu : ~((1u << (32 - bits)) - 1); }

const char* parseAllow(const char* t, AllowList* out) {
  memset(out, 0, sizeof *out);
  if (!t) return nullptr;
  const char* p = t;
  while (*p) {
    while (*p == ',' || *p == ' ' || *p == ';' || *p == '\t') p++;
    if (!*p) break;
    const char* s = p;
    while (*p && *p != ',' && *p != ' ' && *p != ';' && *p != '\t') p++;
    size_t len = (size_t)(p - s);
    const char* slash = (const char*)memchr(s, '/', len);
    size_t iplen = slash ? (size_t)(slash - s) : len;
    uint32_t ip;
    if (!parseIp4(s, iplen, &ip)) return "the allow-list takes IPv4 addresses and networks (192.168.1.20, 10.0.0.0/24)";
    unsigned bits = 32;
    if (slash) {
      size_t bl = len - iplen - 1;
      if (bl < 1 || bl > 2) return "a network's prefix is 8 to 32 (10.0.0.0/24)";
      bits = 0;
      for (size_t i = 0; i < bl; i++) {
        char c = slash[1 + i];
        if (c < '0' || c > '9') return "a network's prefix is 8 to 32 (10.0.0.0/24)";
        bits = bits * 10 + (unsigned)(c - '0');
      }
      if (bits < 8 || bits > 32) return "a network's prefix is 8 to 32 (a wider one would let in half the internet)";
    }
    if (ip == 0 || ip == 0xFFFFFFFFu) return "0.0.0.0 and 255.255.255.255 are no client";
    if (out->n >= ALLOW_MAX) return "at most 8 addresses or networks";
    out->net[out->n] = ip & maskOf((uint8_t)bits);
    out->bits[out->n] = (uint8_t)bits;
    out->n++;
  }
  return nullptr;
}

bool allowed(const AllowList& a, uint32_t ip) {
  for (uint8_t i = 0; i < a.n; i++)
    if ((ip & maskOf(a.bits[i])) == a.net[i]) return true;
  return false;
}

void allowText(const AllowList& a, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  size_t o = 0;
  for (uint8_t i = 0; i < a.n && o + 1 < cap; i++) {
    char ip[16];
    ip4Text(a.net[i], ip, sizeof ip);
    int k = a.bits[i] == 32 ? snprintf(out + o, cap - o, "%s%s", i ? ", " : "", ip)
                            : snprintf(out + o, cap - o, "%s%s/%u", i ? ", " : "", ip, a.bits[i]);
    if (k < 0 || (size_t)k >= cap - o) { out[o] = 0; return; }
    o += (size_t)k;
  }
}

// ---- who is let in -------------------------------------------------------------------------------------------------------------------
const char* admitName(int a) {
  switch (a) {
    case ADMIT_NEW: return "new";
    case ADMIT_HANDOVER: return "handover";
    case ADMIT_REFUSE_EMPTY: return "refused: the allow-list is empty";
    case ADMIT_REFUSE_LIST: return "refused: not on the allow-list";
    case ADMIT_REFUSE_IFACE: return "refused: over Wi-Fi, the bridge is for Ethernet only";
    default: return "refused: the radio does not run the mode's firmware";
  }
}

Admit admit(const AllowList& a, bool ethOnly, bool overEth, bool running, bool haveClient, uint32_t ip) {
  if (!running) return ADMIT_REFUSE_OFF;
  if (!a.n) return ADMIT_REFUSE_EMPTY;
  if (!allowed(a, ip)) return ADMIT_REFUSE_LIST;
  if (ethOnly && !overEth) return ADMIT_REFUSE_IFACE;
  return haveClient ? ADMIT_HANDOVER : ADMIT_NEW;
}

// ---- the pump -------------------------------------------------------------------------------------------------------------------------
void Bridge::begin(uint8_t* ring, size_t cap, bool swFlow) {
  ring_.init(ring, cap);
  st_ = BridgeStats();
  swFlow_ = swFlow;
  xoff_ = haveClient_ = false;
}

void Bridge::attach(uint32_t ip, uint32_t nowS, bool handover, uint16_t port) {
  if (handover) {
    st_.handovers++;
    st_.flushed += (uint32_t)ring_.size();
  }
  ring_.clear();
  st_.accepted++;
  st_.clientIp = ip;
  st_.clientSince = nowS;
  st_.clientPort = port;
  haveClient_ = true;
  xoff_ = false;
}

void Bridge::detach() {
  if (!haveClient_) return;
  haveClient_ = false;
  st_.clientIp = 0;
  st_.clientPort = 0;
  st_.disconnects++;
  st_.flushed += (uint32_t)ring_.size();
  ring_.clear();
}

void Bridge::refused(uint32_t ip, Admit why) {
  st_.refused++;
  st_.lastRefusedIp = ip;
  st_.lastRefused = why;
}

void Bridge::scanFlow(const uint8_t* p, size_t n, uint32_t nowMs) {
  if (!swFlow_) return;
  for (size_t i = 0; i < n; i++) {
    if (p[i] == 0x13) {
      if (!xoff_) st_.xoffs++;
      xoff_ = true;
      xoffAt_ = nowMs;
    } else if (p[i] == 0x11) {
      xoff_ = false;
    }
  }
}

bool Bridge::step(BridgeIo& io, uint32_t nowMs) {
  uint8_t buf[CHUNK];
  // the EFR32 -> the ring (or dropped, counted: nobody there, or the ring full)
  for (int rounds = 0; rounds < 16; rounds++) {
    size_t want = sizeof buf;
    if (haveClient_ && ring_.space() && ring_.space() < want) want = ring_.space();
    size_t k = io.uartRead(buf, want);
    if (!k) break;
    scanFlow(buf, k, nowMs);
    if (!haveClient_) { st_.noClient += (uint32_t)k; continue; }
    size_t in = ring_.push(buf, k);
    if (in < k) st_.overflow += (uint32_t)(k - in);
    if (ring_.size() > st_.ringPeak) st_.ringPeak = (uint32_t)ring_.size();
  }
  if (!haveClient_) return true;
  // the ring -> the client, as much as it takes
  for (int rounds = 0; rounds < 64 && ring_.size(); rounds++) {
    const uint8_t* p;
    size_t k = ring_.peek(&p);
    if (k > CHUNK * 4) k = CHUNK * 4;
    int w = io.tcpWrite(p, k);
    if (w < 0) { detach(); return false; }
    if (w == 0) break;
    ring_.drop((size_t)w);
    st_.toClient += (uint32_t)w;
    st_.lastToClientMs = nowMs ? nowMs : 1;
  }
  // the client -> the EFR32, only as fast as the UART takes it and never after an XOFF
  if (xoff_ && nowMs - xoffAt_ >= XOFF_MAX_MS) {
    xoff_ = false;
    st_.xoffTimeouts++;
  }
  for (int rounds = 0; rounds < 16 && !xoff_; rounds++) {
    size_t room = io.uartTxFree();
    if (!room) break;
    int k = io.tcpRead(buf, room < sizeof buf ? room : sizeof buf);
    if (k < 0) { detach(); return false; }
    if (k == 0) break;
    size_t w = io.uartWrite(buf, (size_t)k);
    st_.toRadio += (uint32_t)w;
    if (w) st_.lastToRadioMs = nowMs ? nowMs : 1;
    if (w < (size_t)k) st_.overflow += (uint32_t)((size_t)k - w);   // cannot happen: uartTxFree said there was room
  }
  return true;
}

}  // namespace efr
}  // namespace gw
