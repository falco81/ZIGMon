// ZIGMon ESP32 Gateway - the 2.4 GHz spectrum the EFR32 measures (PROTOCOL.md 14.5): its sweeps
// aggregated into a smoothed level, a decaying peak hold and a waterfall per 1 MHz bin from 2400 to
// 2483 MHz, the 16 Zigbee channels' noise, the Wi-Fi channels' load and the quietest of each.
// Portable, unit-tested natively (esp32/tests/test_efr32.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "efr_link.h"

namespace gw {
namespace efr {

class Spectrum {
 public:
  static const uint8_t BINS = 84;        // 2400..2483 MHz
  static const uint8_t ROWS = 48;        // the waterfall's depth
  static const int8_t FLOOR = -110;      // dBm: "nothing measured"

  void clear();
  // One sweep (any start and step: the bins it covers are updated, the others keep their value).
  void add(const Energy& e, uint32_t nowS);
  void addBusy(const Energy& e);   // (ZIGMon radio 1.1.1) EV_BUSY: the busy % of the sweep just added
  uint32_t sweeps() const { return sweeps_; }
  uint32_t lastS() const { return lastS_; }

  int8_t level(uint8_t bin) const;       // smoothed average, dBm (FLOOR: never measured)
  int8_t peak(uint8_t bin) const;        // the peak hold (decays 1 dB a sweep)
  int8_t now(uint8_t bin) const;         // the last sweep's average
  // The waterfall: row 0 the newest; FLOOR where a sweep did not cover a bin.
  uint8_t rows() const { return nRows_; }
  int8_t cell(uint8_t row, uint8_t bin) const;

  // The noise of Zigbee channel 11..26 (2405 + 5 (k - 11) MHz, 2 MHz wide): the bins within 1 MHz of
  // its centre, the louder one.
  int8_t zigbee(uint8_t ch) const;
  // The quietest Zigbee channel, preferring 15, 20, 25 and 11 (between the usual Wi-Fi channels)
  // within 3 dB.
  uint8_t bestZigbee() const;
  // The load of Wi-Fi channel 1..13 (2412 + 5 (n - 1) MHz, 22 MHz wide): the mean of its bins' levels
  // in mW, as dBm.
  int8_t wifi(uint8_t ch) const;
  // The quietest of Wi-Fi channels 1, 6 and 11.
  uint8_t bestWifi() const;
  // (PROTOCOL.md 18.6) The band's quiet floor: the 2nd quietest of the 16 Zigbee channels' noise (FLOOR when fewer
  // than 8 are measured). Wi-Fi on a few channels or a microwave oven leaves the quiet gaps quiet; only a signal
  // across the whole band (a jammer) raises it - the Wi-Fi sniffer's jamming detector compares it with its baseline.
  int8_t quietFloor() const;
  // (ZIGMon radio 1.1.0) how busy each bin is: the share of the samples at or above the busy threshold, smoothed, %
  // (NO_BUSY: never measured - a 1.0.x radio, or the threshold off)
  static const uint8_t NO_BUSY = 255;
  uint8_t busy(uint8_t bin) const;
  uint8_t zigbeeBusy(uint8_t ch) const;   // the busiest bin within 1 MHz of the channel's centre
  uint8_t wifiBusy(uint8_t ch) const;     // the mean over its 22 MHz
  bool hasBusy() const { return busySweeps_ != 0; }

  static int zigbeeMhz(uint8_t ch) { return 2405 + 5 * (ch - 11); }
  static int wifiMhz(uint8_t ch) { return 2412 + 5 * (ch - 1); }

 private:
  int16_t lvl_[BINS];                    // dBm x 4 (smoothed)
  int8_t now_[BINS], peak_[BINS];
  int8_t wf_[ROWS][BINS];
  uint8_t head_ = 0, nRows_ = 0;
  uint32_t sweeps_ = 0, lastS_ = 0;
  bool have_[BINS];
  uint16_t busy_[BINS];                  // % x 8 (smoothed)
  bool haveBusy_[BINS];
  uint32_t busySweeps_ = 0;
};

}  // namespace efr
}  // namespace gw
