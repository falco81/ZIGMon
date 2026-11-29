// ZIGMon ESP32 Gateway - internal RAM over time and before a start (see core_memwatch.h). Portable.
#include "core_memwatch.h"

#include <stdio.h>

namespace gw {
namespace memwatch {

bool low(uint32_t freeB, uint32_t largest, bool tlsPsram) {
  // A TLS session takes ~40 KB of internal RAM unless mbedTLS uses PSRAM.
  uint32_t needFree = tlsPsram ? WARN_FREE : WARN_FREE + 40 * 1024;
  uint32_t needBlock = tlsPsram ? WARN_BLOCK : 20 * 1024;
  return freeB < needFree || largest < needBlock;
}

// ---- what a start takes ------------------------------------------------------------------------------

const char* costName(uint8_t c) {
  switch (c) {
    case C_NIMBLE: return "Bluetooth (NimBLE)";
    case C_WIFI: return "the Wi-Fi radio";
    case C_SNIFFER: return "the Wi-Fi sniffer";
    case C_HIDSERVER: return "the BLE HID server";
    default: return "?";
  }
}

// Internal RAM of an ESP32-S3 with the Arduino core 3.3 (ESP-IDF 5.5) and NimBLE-Arduino 2.x, from the
// boot log's "mem before/after" lines; what this boot measures replaces them (Costs).
uint32_t costEstimate(uint8_t c) {
  switch (c) {
    case C_NIMBLE: return 40 * 1024;     // the BLE controller and NimBLE's host: its pools, its task
    case C_WIFI: return 36 * 1024;       // the driver's RX/TX buffers, its tasks, the station's netif
    case C_SNIFFER: return 10 * 1024;    // the parse task and the driver's promiscuous buffers in flight
    case C_HIDSERVER: return 6 * 1024;   // the GATT server's attributes, the sender task
    default: return 0;
  }
}

void Costs::note(uint8_t c, uint32_t before, uint32_t after) {
  if (c >= C_COUNT || after >= before) return;
  bytes_[c] = before - after;
  measured_[c] = true;
}

uint32_t Costs::of(uint8_t c) const {
  if (c >= C_COUNT) return 0;
  return measured_[c] ? bytes_[c] : costEstimate(c);
}

uint32_t shortBy(uint32_t freeB, uint32_t need) {
  uint64_t want = (uint64_t)need + RESERVE;
  return freeB >= want ? 0 : (uint32_t)(want - freeB);
}

void shortText(char* out, size_t cap, const char* what, uint32_t freeB, uint32_t need) {
  snprintf(out, cap,
           "not enough internal RAM for %s: %lu KB free, it takes about %lu KB and %lu KB must stay free - switch off "
           "a module that uses Bluetooth or the Wi-Fi sniffer, or restart the gateway, then try again",
           what, (unsigned long)(freeB / 1024), (unsigned long)((need + 1023) / 1024), (unsigned long)(RESERVE / 1024));
}

// ---- over time -----------------------------------------------------------------------------------------

void Watch::sample(uint32_t nowS, uint32_t freeB, uint32_t largest) {
  n_++;
  if (freeB < lowFree_) { lowFree_ = freeB; lowFreeAt_ = nowS; }
  if (largest < lowLargest_) { lowLargest_ = largest; lowLargestAt_ = nowS; }
  uint32_t hour = nowS / 3600;
  if (hour != hourOf_) {
    if (hourOf_ != 0xFFFFFFFFu) {
      // hours without a sample (cannot happen while sampling every few seconds) count as the next one
      head_ = (uint8_t)((head_ + 1) % HOURS);
    }
    hourOf_ = hour;
    hFree_[head_] = freeB;
    hLargest_[head_] = largest;
    if (count_ < HOURS) count_++;
    return;
  }
  if (freeB < hFree_[head_]) hFree_[head_] = freeB;
  if (largest < hLargest_[head_]) hLargest_[head_] = largest;
}

size_t Watch::hours(uint32_t* freeOut, uint32_t* largestOut, size_t cap) const {
  size_t n = count_ < cap ? count_ : cap;
  // the last n, oldest first
  for (size_t i = 0; i < n; i++) {
    size_t k = (head_ + HOURS - (n - 1 - i)) % HOURS;
    if (freeOut) freeOut[i] = hFree_[k];
    if (largestOut) largestOut[i] = hLargest_[k];
  }
  return n;
}

bool Watch::declining(uint8_t span, uint32_t fell, uint32_t* perHour) const {
  if (perHour) *perHour = 0;
  // complete hours only: the current one is still running
  if (span < 2 || count_ < (uint32_t)span + 1) return false;
  uint32_t f[HOURS];
  size_t n = hours(f, nullptr, HOURS);
  size_t last = n - 2;                 // the last complete hour
  size_t first = last + 1 - span;
  for (size_t i = first + 1; i <= last; i++)
    if (f[i] >= f[i - 1]) return false;   // it recovered (or stayed) in one of them: not a steady decline
  uint32_t total = f[first] - f[last];
  if (total < fell) return false;
  if (perHour) *perHour = total / (uint32_t)(span - 1);
  return true;
}

void bannerText(char* out, size_t cap, bool lowNow, const char* where, uint32_t freeB, uint32_t largest, bool tlsPsram,
                uint32_t agoS, uint32_t nowFree, uint32_t nowLargest) {
  if (lowNow) {
    snprintf(out, cap, "low internal RAM %s: %lu KB free, largest block %lu KB (TLS: %s)", where,
             (unsigned long)(freeB / 1024), (unsigned long)(largest / 1024), tlsPsram ? "PSRAM" : "internal RAM");
    return;
  }
  char ago[24];
  if (agoS < 120) snprintf(ago, sizeof ago, "%lu s ago", (unsigned long)agoS);
  else if (agoS < 2 * 3600) snprintf(ago, sizeof ago, "%lu min ago", (unsigned long)(agoS / 60));
  else snprintf(ago, sizeof ago, "%lu h ago", (unsigned long)(agoS / 3600));
  snprintf(out, cap, "internal RAM was low %s (%lu KB free, largest block %lu KB, %s); now %lu KB free, largest block %lu KB",
           where, (unsigned long)(freeB / 1024), (unsigned long)(largest / 1024), ago, (unsigned long)(nowFree / 1024),
           (unsigned long)(nowLargest / 1024));
}

}  // namespace memwatch
}  // namespace gw
