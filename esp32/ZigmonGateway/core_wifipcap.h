// ZIGMon ESP32 Gateway - the Wi-Fi sniffer's buffers (1.3.0): the lock-free queue from the promiscuous
// callback to the parse task, and the pcap ring the Export downloads. Portable (std::atomic only);
// unit-tested natively in esp32/tests/test_wifisniff.cpp.
//
// FrameQueue: one producer (the Wi-Fi driver's task, in the promiscuous callback: it copies at most
// captureLen() bytes and returns), one consumer (the parse task). Records [u16 len][Meta][bytes] in a byte
// ring; a full queue drops the frame (counted), it never waits.
//
// PcapRing: what the Export page downloads, as a pcap file (libpcap 2.4, link type 127 = 802.11 with a
// radiotap header: the channel, the signal and the noise). Only what keepLen() allows goes in: management
// and control frames, and data frames cut to their 802.11 header - never a payload, never EAPOL key data.
// When full, the oldest records go. freeze() stops appending while a download reads it (one at a time).
#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>

#include "core_wifisniffdb.h"

namespace gw {
namespace wsniff {

class FrameQueue {
 public:
  void init(uint8_t* buf, size_t cap);
  // The callback's side: false (and counted) when it does not fit.
  bool push(const Meta& m, const uint8_t* f, size_t n);
  // The task's side: the next frame's length (0: empty) into f (cap bytes).
  size_t pop(Meta* m, uint8_t* f, size_t cap);
  uint32_t dropped() const { return dropped_.load(std::memory_order_relaxed); }
  uint32_t pushed() const { return pushed_.load(std::memory_order_relaxed); }
  size_t capacity() const { return cap_; }
 private:
  uint8_t* buf_ = nullptr;
  size_t cap_ = 0;
  std::atomic<uint32_t> head_{0}, tail_{0};   // byte offsets; head: next write, tail: next read
  std::atomic<uint32_t> dropped_{0}, pushed_{0};
};

static const uint32_t PCAP_MAGIC = 0xA1B2C3D4;
static const uint32_t LINKTYPE_RADIOTAP = 127;
static const size_t PCAP_GLOBAL = 24, PCAP_REC = 16, RADIOTAP_LEN = 16;
static const size_t PCAP_SNAP = MGMT_CAP;     // the most of a frame kept

// The 16-byte radiotap header this writer puts in front of every frame (flags, channel, signal, noise).
void radiotap(const Meta& m, uint8_t out[RADIOTAP_LEN]);
// The 24-byte pcap global header.
void pcapGlobal(uint8_t out[PCAP_GLOBAL]);
// 2.4 GHz channel -> MHz (14: 2484).
uint16_t channelMhz(uint8_t ch);

class PcapRing {
 public:
  void init(uint8_t* buf, size_t cap);
  bool enabled() const { return cap_ > 0; }
  // A frame (n bytes without its FCS) at Unix time sec.usec: kept as keepLen() allows. False when frozen,
  // off, or nothing may be kept of it.
  bool append(const Meta& m, const uint8_t* f, size_t n, uint32_t sec, uint32_t usec);
  void clear();
  // While frozen, nothing is appended and size()/read() describe one fixed file.
  void freeze(bool on) { frozen_ = on; }
  bool frozen() const { return frozen_; }
  size_t size() const { return PCAP_GLOBAL + used_; }   // the whole file
  size_t records() const { return n_; }
  size_t bytesUsed() const { return used_; }
  size_t capacity() const { return cap_; }
  uint32_t appended() const { return appended_; }
  // The file's bytes from off (at most n): the global header, then the records oldest first.
  size_t read(size_t off, uint8_t* out, size_t n) const;
 private:
  uint8_t* buf_ = nullptr;
  size_t cap_ = 0, head_ = 0, used_ = 0, n_ = 0;   // head_: the oldest record
  uint32_t appended_ = 0;
  bool frozen_ = false;
  void put(size_t at, const uint8_t* p, size_t n);
  void get(size_t at, uint8_t* p, size_t n) const;
  void dropOldest();
};

}  // namespace wsniff
}  // namespace gw
