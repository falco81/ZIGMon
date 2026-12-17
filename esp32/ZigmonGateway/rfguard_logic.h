// ZIGMon ESP32 Gateway - (1.5.0) the Interference guard's logic: from the EFR32's sweeps (each Zigbee channel's noise
// and how busy it is), a baseline that follows the band slowly, and two alarms - interference on the Zigbee channel the
// network uses (louder than its baseline, or busy, for a while) and jamming (the band's quiet floor raised everywhere at
// once: no Wi-Fi network or oven does that) - with the quietest channel to move to and by how much it is quieter.
// Portable, unit-tested natively (esp32/tests/test_rfguard.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace rfguard {

static const int8_t NONE = -128;        // a value not measured
static const uint8_t NO_BUSY = 255;
static const size_t HIST = 120;         // the last 2 hours, a point a minute

struct Cfg {
  uint8_t channel = 15;                 // the Zigbee channel watched (11..26)
  uint8_t riseDb = 10;                  // interference: this much above its baseline
  uint8_t busyPct = 40;                 // ... or busy this much of the time
  uint16_t holdS = 30;                  // for this long (and as long to clear)
  uint8_t jamDb = 15;                   // jamming: the quiet floor this much above its baseline
  uint16_t jamHoldS = 10;
};

struct Sweep {
  uint32_t s;                           // seconds (unix or monotonic)
  int8_t noise[16];                     // channels 11..26, dBm (NONE: not measured)
  uint8_t busy[16];                     // %, NO_BUSY when not measured
  int8_t floor;                         // the band's quiet floor (NONE: not enough measured)
};

struct Point {                          // a minute
  uint32_t s;
  int8_t noise, noiseMax;               // the watched channel
  uint8_t busy;                         // %, NO_BUSY none
  int8_t floor;
  int8_t base;                          // its baseline then
  uint8_t state;                        // bit 0 interference, bit 1 jamming
};

enum Event : uint8_t { E_NONE = 0, E_INTERFERENCE_ON, E_INTERFERENCE_OFF, E_JAM_ON, E_JAM_OFF };

class Guard {
 public:
  void reset();
  Cfg& cfg() { return cfg_; }
  // One sweep; what changed (E_NONE most of the time).
  Event add(const Sweep& w);

  bool interference() const { return intf_; }
  bool jamming() const { return jam_; }
  int8_t noise() const { return noise_; }            // the watched channel now (smoothed), dBm
  uint8_t busy() const { return busy_; }
  int8_t baseline() const { return base4_ == INT16_MIN ? NONE : (int8_t)(base4_ / 4); }
  int8_t floor() const { return floor_; }
  int8_t floorBaseline() const { return fbase4_ == INT16_MIN ? NONE : (int8_t)(fbase4_ / 4); }
  uint32_t since() const { return since_; }          // when the current alarm began (0 none)
  // The quietest channel over the last hour (noise and busy together), and how much quieter than the watched one, dB.
  uint8_t best(int* gainDb) const;
  int8_t chanAvg(uint8_t ch) const;                   // the last hour's mean noise of a channel (NONE)
  uint8_t chanBusy(uint8_t ch) const;                 // ... and busy %
  size_t points() const { return nPts_; }
  const Point& point(size_t i) const { return pts_[(head_ + i) % HIST]; }   // oldest first
  uint32_t sweeps() const { return sweeps_; }
  uint32_t events() const { return events_; }

 private:
  Cfg cfg_;
  bool intf_ = false, jam_ = false;
  int16_t base4_ = INT16_MIN, fbase4_ = INT16_MIN;   // dBm x 4
  int8_t noise_ = NONE, floor_ = NONE;
  uint8_t busy_ = NO_BUSY;
  uint32_t overSince_ = 0, underSince_ = 0, jamOverSince_ = 0, jamUnderSince_ = 0, since_ = 0;
  int32_t avg4_[16];                                  // each channel's hour mean, x 4 (EMA)
  int16_t busyAvg8_[16];
  bool haveAvg_[16];
  uint32_t sweeps_ = 0, events_ = 0;
  Point pts_[HIST];
  size_t nPts_ = 0, head_ = 0;
  Point cur_;
  uint32_t curN_ = 0;
  int32_t curSum_ = 0, curBusy_ = 0, curFloor_ = 0;
  uint32_t curBusyN_ = 0, curFloorN_ = 0;
};

}  // namespace rfguard
}  // namespace gw
