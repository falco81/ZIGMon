// ZIGMon ESP32 Gateway - (1.5.0) the radio's history: a point a minute for a day and a point an hour for a month - the
// EFR32's temperature, each Zigbee channel's noise and how busy it is, the band's quiet floor, the BLE advertisements,
// Zigbee frames and extended advertisements a minute - and any span of it read back in at most N points (averaged
// where several fall into one). Kept in memory (since the gateway's last start); ZIGMon keeps its own, longer, from
// the sensors. Portable, unit-tested natively (esp32/tests/test_radiohist.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace radiohist {

static const int8_t NONE = -128;
static const uint8_t NO_BUSY = 255;
static const int16_t NO_TEMP = 0x7FFF;
static const size_t MINUTES = 1440;   // a day
static const size_t HOURS = 720;      // 30 days

struct Point {
  uint32_t s;           // the start of its minute / hour
  int16_t temp;         // the EFR32's, 0.1 °C (NO_TEMP)
  int8_t noise[16];     // Zigbee channels 11..26, dBm (NONE)
  uint8_t busy[16];     // % (NO_BUSY)
  int8_t floor;         // dBm (NONE)
  uint16_t ble, zb, ext;   // a minute
  uint16_t n;           // how many samples made it (0: empty)
};

// One sample (about a second apart or so: the module's tick); the counters are totals since the start, their rate is
// worked out here.
struct Sample {
  uint32_t s;
  int16_t temp;
  int8_t noise[16];
  uint8_t busy[16];
  int8_t floor;
  uint32_t ble, zb, ext;   // running totals
};

class History {
 public:
  void reset();
  void add(const Sample& x);
  // the points of [from, to] (unix s), at most max of them, oldest first; hourly ones where the minutes do not reach
  size_t read(uint32_t from, uint32_t to, Point* out, size_t max) const;
  size_t minutes() const { return nMin_; }
  size_t hours() const { return nHour_; }
  uint32_t oldest() const;

 private:
  struct Acc {
    uint32_t s, n;
    int32_t temp, noise[16], floor;
    uint32_t busy[16], tempN, noiseN[16], busyN[16], floorN;
    uint32_t ble, zb, ext;
  };
  void open(Acc& a, uint32_t s);
  void take(Acc& a, const Sample& x, uint32_t dBle, uint32_t dZb, uint32_t dExt);
  Point close(const Acc& a, uint32_t perMinDiv) const;
  void push(Point* ring, size_t cap, size_t& head, size_t& n, const Point& p);
  bool hourIn(const Point& p, uint32_t from, uint32_t to) const;

  Point minRing_[MINUTES];
  Point hourRing_[HOURS];
  size_t minHead_ = 0, nMin_ = 0, hourHead_ = 0, nHour_ = 0;
  Acc min_, hour_;
  bool haveLast_ = false;
  uint32_t lastBle_ = 0, lastZb_ = 0, lastExt_ = 0;
};

// several points as one (the mean of each value, the sum of the rates over their count)
Point merge(const Point* p, size_t n);

}  // namespace radiohist
}  // namespace gw
