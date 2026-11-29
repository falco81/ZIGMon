// ZIGMon ESP32 Gateway - internal RAM over time and before a start (1.3.0, RAM). Portable: unit-tested
// natively in esp32/tests/test_memwatch.cpp; core_memdiag.cpp feeds it from the heap.
//
// What it answers:
//   - is internal RAM low now (the System page's banner, as the boot self-check had it), and was it low
//     earlier: when, how low, after what (the banner says "was" once it recovered)
//   - the lowest internal free / largest block seen, with the uptime when, and the minimum of each of the
//     last 24 hours - a slow decline (a leak, fragmentation) shows as hour minima that keep falling
//   - does a start fit: NimBLE, the Wi-Fi radio, the sniffer, the BLE HID server each take internal RAM
//     that PSRAM can't give (the controllers' buffers, task stacks). A start is refused (with the numbers)
//     when what is free now minus what it takes would leave less than RESERVE - the gateway would then
//     run out under load (a TLS handshake, a burst of frames) and stop answering.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace memwatch {

// The warning thresholds (with mbedTLS in PSRAM; +40 KB free and 20 KB block when TLS is internal).
const uint32_t WARN_FREE = 40 * 1024;
const uint32_t WARN_BLOCK = 16 * 1024;
// What must stay free after a start (a TLS session's internal part, lwIP, a burst of Wi-Fi frames).
const uint32_t RESERVE = 32 * 1024;

bool low(uint32_t freeB, uint32_t largest, bool tlsPsram);

// ---- what a start takes ------------------------------------------------------------------------------
enum Cost : uint8_t { C_NIMBLE = 0, C_WIFI, C_SNIFFER, C_HIDSERVER, C_COUNT };
const char* costName(uint8_t c);       // "NimBLE", "the Wi-Fi radio", "the sniffer", "the BLE HID server"
uint32_t costEstimate(uint8_t c);      // before it was measured on this boot
// The measured costs of this boot (internal free before - after), the estimate where none was measured.
class Costs {
 public:
  void note(uint8_t c, uint32_t before, uint32_t after);   // a start that took (before - after); ignored when it freed
  uint32_t of(uint8_t c) const;
  bool measured(uint8_t c) const { return c < C_COUNT && measured_[c]; }
 private:
  uint32_t bytes_[C_COUNT] = {};
  bool measured_[C_COUNT] = {};
};
// 0 when `need` fits into `freeB` with RESERVE left over, else how many bytes are missing.
uint32_t shortBy(uint32_t freeB, uint32_t need);
// "not enough internal RAM for NimBLE: 33 KB free, it takes about 40 KB and 32 KB must stay free"
void shortText(char* out, size_t cap, const char* what, uint32_t freeB, uint32_t need);

// ---- over time -----------------------------------------------------------------------------------------
class Watch {
 public:
  static const uint8_t HOURS = 24;
  // nowS: the uptime in seconds; called every few seconds.
  void sample(uint32_t nowS, uint32_t freeB, uint32_t largest);
  bool any() const { return n_ > 0; }
  uint32_t lowFree() const { return lowFree_; }
  uint32_t lowFreeAt() const { return lowFreeAt_; }
  uint32_t lowLargest() const { return lowLargest_; }
  uint32_t lowLargestAt() const { return lowLargestAt_; }
  // The minima of the hours so far (the current one last), at most HOURS; returns how many.
  size_t hours(uint32_t* freeOut, uint32_t* largestOut, size_t cap) const;
  // A slow decline: the minimum free fell in each of the last `span` complete hours, by `fell` bytes
  // or more in all. perHour (optional): the average fall per hour.
  bool declining(uint8_t span, uint32_t fell, uint32_t* perHour) const;

 private:
  uint32_t lowFree_ = 0xFFFFFFFFu, lowFreeAt_ = 0, lowLargest_ = 0xFFFFFFFFu, lowLargestAt_ = 0;
  uint32_t hFree_[HOURS] = {}, hLargest_[HOURS] = {};
  uint8_t head_ = 0, count_ = 0;   // the ring of hours: head_ is the current one
  uint32_t hourOf_ = 0xFFFFFFFFu;
  uint32_t n_ = 0;
};

// The banner: "" when fine. Low now: "low internal RAM <where>: 33 KB free, largest block 24 KB (TLS: PSRAM)".
// Low earlier but fine now: "internal RAM was low <where> (4 KB free, largest block 2 KB, 12 min ago);
// now 80 KB free, largest block 40 KB". agoS: how long ago the low was (0 = now).
void bannerText(char* out, size_t cap, bool lowNow, const char* where, uint32_t freeB, uint32_t largest,
                bool tlsPsram, uint32_t agoS, uint32_t nowFree, uint32_t nowLargest);

}  // namespace memwatch
}  // namespace gw
