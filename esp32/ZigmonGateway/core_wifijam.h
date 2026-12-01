// ZIGMon ESP32 Gateway - "possible jamming on 2.4 GHz" for the Wi-Fi sniffer's security monitor (PROTOCOL.md 18.6).
// Portable (no Arduino, no ESP-IDF); fed once a second by Db::tick (core_wifisniffdb.cpp) and, on a gateway with an
// EFR32 whose spectrum runs, by the EFR32's sweeps; unit-tested natively in esp32/tests/test_wifisniff.cpp.
//
// A promiscuous ESP32 cannot measure "the channel is busy without a decodable frame" directly: what it can see is
// which frames still arrive and the noise floor the radio reports with each of them. So the evidence, per channel and
// per second of listening there (a slice: at least SLICE_MS of listening, gathered across hops):
//   * beacons lost: access points beacon ~10 times a second whatever the traffic, so beacons per second of listening
//     are a steady baseline (learned per channel); far fewer (beaconDropPct) is a sign;
//   * your access points' beacons missing: an own access point (ZIGMon's UniFi description) heard on this channel in
//     the last half hour, enough listening for 3+ of its beacons, and none heard;
//   * the noise floor of the frames still heard noiseRiseDb above its baseline;
//   * (EFR32) the quiet floor of the Zigbee channels (the 2nd quietest of 16 - only a broadband signal raises it)
//     efrRiseDb above its baseline.
// A channel's latest verdict counts for windowS (one hop cycle and some). "Suspect" in a second: the bad channels are
// at least 60 % of the channels with a verdict and span 5+ channels (one channel only when only one is listened to,
// e.g. a fixed channel) - or the EFR32's broadband rise alone. A microwave oven (a few channels, on and off) or one
// access point restarting (its own channel) is not broadband. The alarm starts after minS suspect seconds in a row
// (gaps of up to 2 s forgiven) and is over after clearS clean seconds. Baselines are not learned while a channel is
// bad or the alarm is on. Memory: a few hundred bytes; no allocation; O(channels) a second.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace wsniff {

struct JamConfig {
  bool on = false;               // off by default (the module's "jam_detect")
  uint8_t noiseRiseDb = 10;      // the noise floor this far above its baseline
  uint8_t beaconDropPct = 80;    // beacons this much below their baseline
  uint16_t minS = 30;            // suspect this long without a break before it is said (bursts shorter are ignored)
  uint16_t clearS = 60;          // clean this long before it is over
  uint8_t efrRiseDb = 10;        // the EFR32's quiet floor this far above its baseline
  uint16_t windowS = 10;         // how long a channel's verdict counts (the module: two hop cycles, 5..90 s)
  bool oneChannel = false;       // only one channel is listened to (fixed, or the station's): its verdict alone
};

// What one channel heard since the last call (the caller's deltas).
struct JamSlice {
  uint32_t listenMs;             // listening there
  uint32_t beacons;              // beacons heard there (anyone's)
  uint32_t ownBeacons;           // ... of your access points
  uint8_t ownAps;                // your access points known on this channel (heard in the last 30 min)
  int32_t noiseSum;              // the frames' noise floors (dBm), summed
  uint32_t noiseN;
};

enum JamWhy : uint8_t { J_BEACONS = 1, J_OWN = 2, J_NOISE = 4, J_EFR = 8 };
enum JamEvent : uint8_t { JAM_NONE = 0, JAM_START = 1, JAM_OVER = 2 };

class Jam {
 public:
  static const uint8_t CH = 14;
  static const uint32_t SLICE_MS = 1000;   // a channel is judged on at least this much listening
  static const uint32_t LEARN_MS = 20000;  // ... once its beacon baseline has this much behind it
  static const int8_t EFR_FLOOR = -110;    // efr::Spectrum::FLOOR: "not measured"

  void configure(const JamConfig& c);
  const JamConfig& config() const { return cfg_; }
  void reset();                            // forget the baselines and any alarm (the configuration stays)

  // A channel (1..14): what it heard since the last call. Gathered into slices; judged per slice.
  void observe(uint8_t ch, const JamSlice& s, uint32_t nowS);
  // The EFR32's quiet floor (dBm; EFR_FLOOR: unknown) from a new sweep.
  void observeEfr(int8_t floorDbm, uint32_t nowS);
  // Once a second, after the channels: JAM_START when the alarm starts, JAM_OVER when it is over, else JAM_NONE.
  uint8_t step(uint32_t nowS);

  bool active() const { return active_; }
  uint32_t since() const { return since_; }          // monotonic s the suspicion began (active)
  uint32_t lastedS() const { return lasted_; }        // how long the last one lasted (after JAM_OVER)
  uint32_t suspectS() const { return run_; }          // suspect seconds in a row now
  uint16_t mask() const { return mask_; }             // bit n: channel n bad within the window (the last step)
  uint16_t incidentMask() const { return incMask_; }  // every channel bad during this (or the last) alarm
  uint8_t why() const { return incWhy_; }             // JamWhy bits seen during it
  uint8_t rise() const { return incRise_; }           // the highest noise / EFR rise in dB seen during it
  bool learned(uint8_t ch) const { return ch >= 1 && ch <= CH && b_[ch].learnMs >= LEARN_MS; }
  float beaconBase(uint8_t ch) const { return ch >= 1 && ch <= CH ? b_[ch].rate : 0; }
  float noiseBase(uint8_t ch) const { return ch >= 1 && ch <= CH && b_[ch].noiseN ? b_[ch].noise : 0; }
  bool efrSeen() const { return efrN_ > 0; }

 private:
  struct Base {
    float rate;                  // beacons per second of listening (EWMA)
    float noise;                 // the noise floor (EWMA)
    uint32_t learnMs, noiseN;
    // the slice being gathered
    uint32_t accMs, accBeacons, accOwn, accNoiseN;
    int32_t accNoise;
    uint8_t accOwnAps;
    // the latest verdict
    uint32_t badAt, goodAt;      // monotonic s (0: none)
    uint8_t badWhy, badRise;
  };
  JamConfig cfg_;
  Base b_[CH + 1] = {};
  float efrBase_ = 0;
  uint32_t efrN_ = 0, efrBadAt_ = 0, efrGoodAt_ = 0;
  uint8_t efrRise_ = 0;
  bool active_ = false;
  uint32_t since_ = 0, run_ = 0, gap_ = 0, clean_ = 0, lasted_ = 0, lastStep_ = 0;
  uint16_t mask_ = 0, incMask_ = 0;
  uint8_t incWhy_ = 0, incRise_ = 0;

  void judge(uint8_t ch, uint32_t nowS);
};

}  // namespace wsniff
}  // namespace gw
