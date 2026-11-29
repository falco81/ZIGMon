// ZIGMon ESP32 Gateway - the Wi-Fi sniffer's buffers (see core_wifipcap.h). Portable.
#include "core_wifipcap.h"

#include <string.h>

namespace gw {
namespace wsniff {

namespace {
const uint16_t WRAP = 0xFFFF;   // "the rest of the ring is unused: go on at its start"
const size_t RHDR = 2 + sizeof(Meta);
inline void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
}  // namespace

// ---- FrameQueue ------------------------------------------------------------------------------------------

void FrameQueue::init(uint8_t* buf, size_t cap) {
  buf_ = buf;
  cap_ = buf ? cap : 0;
  head_.store(0);
  tail_.store(0);
  dropped_.store(0);
  pushed_.store(0);
}

bool FrameQueue::push(const Meta& m, const uint8_t* f, size_t n) {
  if (!cap_ || n > 0xFFF0) { dropped_.fetch_add(1, std::memory_order_relaxed); return false; }
  const uint32_t need = (uint32_t)(RHDR + n);
  uint32_t h = head_.load(std::memory_order_relaxed);
  const uint32_t t = tail_.load(std::memory_order_acquire);
  // free bytes, keeping one byte so head == tail means empty
  uint32_t at = h;
  if (h >= t) {
    if (cap_ - h >= need + (t == 0 ? 1 : 0)) {
      at = h;
    } else if (t > need) {      // wrap: mark the rest, write at 0
      if (cap_ - h >= 2) put16(buf_ + h, WRAP);
      at = 0;
    } else {
      dropped_.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
  } else if (t - h > need) {
    at = h;
  } else {
    dropped_.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  put16(buf_ + at, (uint16_t)n);
  memcpy(buf_ + at + 2, &m, sizeof m);
  if (n) memcpy(buf_ + at + RHDR, f, n);
  uint32_t nh = at + need;
  if (nh == cap_) nh = 0;
  head_.store(nh, std::memory_order_release);
  pushed_.fetch_add(1, std::memory_order_relaxed);
  return true;
}

size_t FrameQueue::pop(Meta* m, uint8_t* f, size_t cap) {
  for (;;) {
    uint32_t t = tail_.load(std::memory_order_relaxed);
    const uint32_t h = head_.load(std::memory_order_acquire);
    if (t == h) return 0;
    if (cap_ - t < 2 || (uint16_t)(buf_[t] | buf_[t + 1] << 8) == WRAP) {
      tail_.store(0, std::memory_order_release);
      continue;
    }
    uint16_t n = (uint16_t)(buf_[t] | buf_[t + 1] << 8);
    memcpy(m, buf_ + t + 2, sizeof *m);
    size_t k = n < cap ? n : cap;
    if (k) memcpy(f, buf_ + t + RHDR, k);
    uint32_t nt = t + (uint32_t)(RHDR + n);
    if (nt == cap_) nt = 0;
    tail_.store(nt, std::memory_order_release);
    return n ? k : 0;
  }
}

// ---- pcap ------------------------------------------------------------------------------------------------

uint16_t channelMhz(uint8_t ch) { return ch == 14 ? 2484 : ch >= 1 && ch <= 13 ? (uint16_t)(2407 + 5 * ch) : 0; }

void pcapGlobal(uint8_t o[PCAP_GLOBAL]) {
  put32(o, PCAP_MAGIC);
  put16(o + 4, 2);
  put16(o + 6, 4);
  put32(o + 8, 0);                  // thiszone
  put32(o + 12, 0);                 // sigfigs
  put32(o + 16, (uint32_t)(RADIOTAP_LEN + PCAP_SNAP));
  put32(o + 20, LINKTYPE_RADIOTAP);
}

void radiotap(const Meta& m, uint8_t o[RADIOTAP_LEN]) {
  memset(o, 0, RADIOTAP_LEN);
  o[0] = 0;                         // version
  put16(o + 2, (uint16_t)RADIOTAP_LEN);
  // present: Flags (1), Channel (3), dBm antenna signal (5), dBm antenna noise (6)
  put32(o + 4, (1u << 1) | (1u << 3) | (1u << 5) | (1u << 6));
  o[8] = 0;                         // flags: no FCS at the end
  // o[9]: padding, the channel is 2-byte aligned
  put16(o + 10, channelMhz(m.channel));
  uint16_t cf = 0x0080;             // 2 GHz
  cf |= m.sigMode == 0 && m.rate < 8 ? 0x0020 : 0x0040;   // CCK or OFDM
  put16(o + 12, cf);
  o[14] = (uint8_t)m.rssi;
  o[15] = (uint8_t)m.noise;
}

void PcapRing::init(uint8_t* buf, size_t cap) {
  buf_ = buf;
  cap_ = buf ? cap : 0;
  clear();
}

void PcapRing::clear() {
  head_ = used_ = n_ = 0;
  appended_ = 0;
}

void PcapRing::put(size_t at, const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; i++) buf_[(at + i) % cap_] = p[i];
}

void PcapRing::get(size_t at, uint8_t* p, size_t n) const {
  for (size_t i = 0; i < n; i++) p[i] = buf_[(at + i) % cap_];
}

void PcapRing::dropOldest() {
  uint8_t h[PCAP_REC];
  get(head_, h, PCAP_REC);
  size_t rec = PCAP_REC + le32(h + 8);
  head_ = (head_ + rec) % cap_;
  used_ -= rec;
  n_--;
}

bool PcapRing::append(const Meta& m, const uint8_t* f, size_t n, uint32_t sec, uint32_t usec) {
  if (!cap_ || frozen_) return false;
  size_t k = keepLen(f, n, PCAP_SNAP);
  if (!k) return false;
  size_t rec = PCAP_REC + RADIOTAP_LEN + k;
  if (rec > cap_) return false;
  while (used_ + rec > cap_ && n_) dropOldest();
  uint8_t h[PCAP_REC + RADIOTAP_LEN];
  put32(h, sec);
  put32(h + 4, usec);
  put32(h + 8, (uint32_t)(RADIOTAP_LEN + k));
  put32(h + 12, (uint32_t)(RADIOTAP_LEN + (m.len > n ? m.len : n)));   // the frame's length on air
  radiotap(m, h + PCAP_REC);
  size_t at = (head_ + used_) % cap_;
  put(at, h, sizeof h);
  put((at + sizeof h) % cap_, f, k);
  used_ += rec;
  n_++;
  appended_++;
  return true;
}

size_t PcapRing::read(size_t off, uint8_t* out, size_t n) const {
  size_t total = size(), done = 0;
  if (off >= total) return 0;
  if (n > total - off) n = total - off;
  if (off < PCAP_GLOBAL) {
    uint8_t g[PCAP_GLOBAL];
    pcapGlobal(g);
    size_t k = PCAP_GLOBAL - off < n ? PCAP_GLOBAL - off : n;
    memcpy(out, g + off, k);
    done = k;
    off += k;
  }
  if (done < n) get((head_ + (off - PCAP_GLOBAL)) % (cap_ ? cap_ : 1), out + done, n - done);
  return n;
}

}  // namespace wsniff
}  // namespace gw
