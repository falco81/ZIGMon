// ZIGMon ESP32 Gateway - (1.5.0) the Interference guard's logic (see rfguard_logic.h).
#include "rfguard_logic.h"

#include <string.h>

namespace gw {
namespace rfguard {

void Guard::reset() {
  intf_ = jam_ = false;
  base4_ = fbase4_ = INT16_MIN;
  noise_ = floor_ = NONE;
  busy_ = NO_BUSY;
  overSince_ = underSince_ = jamOverSince_ = jamUnderSince_ = since_ = 0;
  memset(avg4_, 0, sizeof avg4_);
  memset(busyAvg8_, 0, sizeof busyAvg8_);
  memset(haveAvg_, 0, sizeof haveAvg_);
  sweeps_ = events_ = 0;
  nPts_ = head_ = 0;
  memset(&cur_, 0, sizeof cur_);
  curN_ = 0;
}

Event Guard::add(const Sweep& w) {
  sweeps_++;
  uint8_t k = (uint8_t)(cfg_.channel < 11 || cfg_.channel > 26 ? 4 : cfg_.channel - 11);
  // each channel's hour average (an EMA of about 300 sweeps: an hour at one a 12 s; the sweeps come every second or so,
  // so it is a few minutes there - the recommendation follows the band without a hiccup moving it)
  for (int i = 0; i < 16; i++) {
    if (w.noise[i] == NONE) continue;
    if (!haveAvg_[i]) { avg4_[i] = w.noise[i] * 4; busyAvg8_[i] = w.busy[i] == NO_BUSY ? 0 : w.busy[i] * 8; haveAvg_[i] = true; }
    else {
      avg4_[i] += (w.noise[i] * 4 - avg4_[i]) / 64;
      if (w.busy[i] != NO_BUSY) busyAvg8_[i] = (int16_t)(busyAvg8_[i] + (w.busy[i] * 8 - busyAvg8_[i]) / 64);
    }
  }
  Event ev = E_NONE;
  int8_t n = w.noise[k];
  if (n != NONE) {
    noise_ = noise_ == NONE ? n : (int8_t)(noise_ + (n - noise_) / 2);
    busy_ = w.busy[k];
    // the baseline: follows slowly, and only while quiet (an interferer must not become the new normal)
    if (base4_ == INT16_MIN) base4_ = (int16_t)(n * 4);
    else if (!intf_) base4_ = (int16_t)(base4_ + (n * 4 - base4_) / (n * 4 > base4_ ? 256 : 32));
    bool loud = n >= baseline() + cfg_.riseDb;   // the hold time smooths it
    bool busy = busy_ != NO_BUSY && busy_ >= cfg_.busyPct;
    bool over = loud || busy;
    if (over) {
      underSince_ = 0;
      if (!overSince_) overSince_ = w.s;
      if (!intf_ && w.s - overSince_ >= cfg_.holdS) { intf_ = true; since_ = overSince_; ev = E_INTERFERENCE_ON; }
    } else {
      overSince_ = 0;
      if (!underSince_) underSince_ = w.s;
      if (intf_ && w.s - underSince_ >= cfg_.holdS) { intf_ = false; if (!jam_) since_ = 0; ev = E_INTERFERENCE_OFF; }
    }
  }
  if (w.floor != NONE) {
    floor_ = w.floor;
    if (fbase4_ == INT16_MIN) fbase4_ = (int16_t)(w.floor * 4);
    else if (!jam_) fbase4_ = (int16_t)(fbase4_ + (w.floor * 4 - fbase4_) / (w.floor * 4 > fbase4_ ? 256 : 32));
    bool over = w.floor >= floorBaseline() + cfg_.jamDb;
    if (over) {
      jamUnderSince_ = 0;
      if (!jamOverSince_) jamOverSince_ = w.s;
      if (!jam_ && w.s - jamOverSince_ >= cfg_.jamHoldS) { jam_ = true; since_ = jamOverSince_; ev = E_JAM_ON; }
    } else {
      jamOverSince_ = 0;
      if (!jamUnderSince_) jamUnderSince_ = w.s;
      if (jam_ && w.s - jamUnderSince_ >= cfg_.jamHoldS) { jam_ = false; if (!intf_) since_ = 0; if (ev == E_NONE) ev = E_JAM_OFF; }
    }
  }
  if (ev != E_NONE) events_++;
  // the minute's point
  uint32_t minute = w.s / 60 * 60;
  if (curN_ && cur_.s != minute) {
    cur_.noise = (int8_t)(curSum_ / (int32_t)curN_);
    cur_.busy = curBusyN_ ? (uint8_t)(curBusy_ / (int32_t)curBusyN_) : NO_BUSY;
    cur_.floor = curFloorN_ ? (int8_t)(curFloor_ / (int32_t)curFloorN_) : NONE;
    pts_[(head_ + nPts_) % HIST] = cur_;
    if (nPts_ < HIST) nPts_++;
    else head_ = (head_ + 1) % HIST;
    curN_ = 0;
  }
  if (n != NONE) {
    if (!curN_) {
      memset(&cur_, 0, sizeof cur_);
      cur_.s = minute;
      cur_.noiseMax = NONE;
      curSum_ = curBusy_ = curFloor_ = 0;
      curBusyN_ = curFloorN_ = 0;
    }
    curN_++;
    curSum_ += n;
    if (n > cur_.noiseMax) cur_.noiseMax = n;
    if (w.busy[k] != NO_BUSY) { curBusy_ += w.busy[k]; curBusyN_++; }
    if (w.floor != NONE) { curFloor_ += w.floor; curFloorN_++; }
    cur_.base = baseline();
    cur_.state |= (uint8_t)((intf_ ? 1 : 0) | (jam_ ? 2 : 0));
  }
  return ev;
}

int8_t Guard::chanAvg(uint8_t ch) const {
  if (ch < 11 || ch > 26 || !haveAvg_[ch - 11]) return NONE;
  int32_t v = avg4_[ch - 11];
  return (int8_t)(v >= 0 ? (v + 2) / 4 : -((-v + 2) / 4));
}

uint8_t Guard::chanBusy(uint8_t ch) const {
  if (ch < 11 || ch > 26 || !haveAvg_[ch - 11]) return NO_BUSY;
  return (uint8_t)((busyAvg8_[ch - 11] + 4) / 8);
}

// a channel's cost: its noise, plus 1 dB for each 5 % busy (a busy channel loses frames even when its mean is low)
static int cost(int8_t n, uint8_t b) { return n * 10 + (b == NO_BUSY ? 0 : b * 2); }

uint8_t Guard::best(int* gainDb) const {
  uint8_t best = 0;
  int bc = 0;
  for (uint8_t ch = 11; ch <= 26; ch++) {
    int8_t n = chanAvg(ch);
    if (n == NONE) continue;
    int c = cost(n, chanBusy(ch));
    // the usual quiet ones between Wi-Fi 1, 6 and 11 win a tie (within 2 dB)
    bool pref = ch == 15 || ch == 20 || ch == 25 || ch == 11;
    if (!best || c + (pref ? -20 : 0) < bc + ((best == 15 || best == 20 || best == 25 || best == 11) ? -20 : 0)) {
      best = ch;
      bc = c;
    }
  }
  if (gainDb) {
    int8_t w = chanAvg(cfg_.channel);
    *gainDb = best && w != NONE ? (cost(w, chanBusy(cfg_.channel)) - bc) / 10 : 0;
  }
  return best;
}

}  // namespace rfguard
}  // namespace gw
