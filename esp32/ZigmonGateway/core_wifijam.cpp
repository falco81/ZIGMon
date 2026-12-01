// ZIGMon ESP32 Gateway - "possible jamming on 2.4 GHz" (see core_wifijam.h). Portable.
#include "core_wifijam.h"

#include <string.h>

namespace gw {
namespace wsniff {

void Jam::configure(const JamConfig& c) {
  const bool was = cfg_.on;
  cfg_ = c;
  if (cfg_.windowS < 5) cfg_.windowS = 5;
  if (cfg_.windowS > 90) cfg_.windowS = 90;
  if (cfg_.beaconDropPct > 100) cfg_.beaconDropPct = 100;
  if (was && !cfg_.on) reset();     // switched off: nothing kept, nothing said
}

void Jam::reset() {
  memset(b_, 0, sizeof b_);
  efrBase_ = 0;
  efrN_ = efrBadAt_ = efrGoodAt_ = 0;
  efrRise_ = 0;
  active_ = false;
  since_ = run_ = gap_ = clean_ = lasted_ = lastStep_ = 0;
  mask_ = incMask_ = 0;
  incWhy_ = incRise_ = 0;
}

void Jam::observe(uint8_t ch, const JamSlice& s, uint32_t nowS) {
  if (!cfg_.on || ch < 1 || ch > CH || !s.listenMs) return;
  Base& b = b_[ch];
  b.accMs += s.listenMs;
  b.accBeacons += s.beacons;
  b.accOwn += s.ownBeacons;
  b.accNoise += s.noiseSum;
  b.accNoiseN += s.noiseN;
  if (s.ownAps > b.accOwnAps) b.accOwnAps = s.ownAps;
  if (b.accMs >= SLICE_MS) judge(ch, nowS);
}

void Jam::judge(uint8_t ch, uint32_t nowS) {
  Base& b = b_[ch];
  const uint32_t ms = b.accMs;
  const float rate = (float)b.accBeacons * 1000.0f / (float)ms;
  uint8_t why = 0, rise = 0;
  bool judged = false;
  // beacons: only where the baseline promises 4+ in this slice (fewer is chance, not evidence)
  if (b.learnMs >= LEARN_MS && b.rate * (float)ms / 1000.0f >= 4.0f) {
    judged = true;
    if (rate <= b.rate * (float)(100 - cfg_.beaconDropPct) / 100.0f) why |= J_BEACONS;
  }
  // your access points: 3+ of their beacons expected (one each 102.4 ms), none heard
  if (b.accOwnAps && (float)ms * (float)b.accOwnAps / 102.4f >= 3.0f) {
    judged = true;
    if (!b.accOwn) why |= J_OWN;
  }
  // the noise floor of the frames still heard
  float nmean = 0;
  if (b.accNoiseN >= 3) {
    nmean = (float)b.accNoise / (float)b.accNoiseN;
    if (b.noiseN >= 10) {
      judged = true;
      float d = nmean - b.noise;
      if (d >= (float)cfg_.noiseRiseDb) {
        why |= J_NOISE;
        rise = (uint8_t)(d > 99 ? 99 : d);
      }
    }
  }
  if (why) {
    b.badAt = nowS ? nowS : 1;
    b.badWhy = why;
    b.badRise = rise;
  } else {
    if (judged) b.goodAt = nowS ? nowS : 1;
    if (!active_) {   // the baselines learn from clean slices only
      if (b.learnMs < LEARN_MS) b.rate = (b.rate * (float)b.learnMs + rate * (float)ms) / (float)(b.learnMs + ms);
      else b.rate = b.rate * 0.9f + rate * 0.1f;
      b.learnMs += ms;
      if (b.accNoiseN >= 3) {
        if (b.noiseN < 10) b.noise = (b.noise * (float)b.noiseN + nmean * (float)b.accNoiseN) / (float)(b.noiseN + b.accNoiseN);
        else b.noise = b.noise * 0.9f + nmean * 0.1f;
        b.noiseN += b.accNoiseN;
      }
    }
  }
  b.accMs = b.accBeacons = b.accOwn = b.accNoiseN = 0;
  b.accNoise = 0;
  b.accOwnAps = 0;
}

void Jam::observeEfr(int8_t floorDbm, uint32_t nowS) {
  if (!cfg_.on || floorDbm <= EFR_FLOOR) return;
  if (efrN_ >= 10) {
    float d = (float)floorDbm - efrBase_;
    if (d >= (float)cfg_.efrRiseDb) {
      efrBadAt_ = nowS ? nowS : 1;
      efrRise_ = (uint8_t)(d > 99 ? 99 : d);
      return;
    }
    efrGoodAt_ = nowS ? nowS : 1;
  }
  if (active_) return;
  efrBase_ = efrN_ < 10 ? (efrBase_ * (float)efrN_ + (float)floorDbm) / (float)(efrN_ + 1) : efrBase_ * 0.95f + (float)floorDbm * 0.05f;
  efrN_++;
}

uint8_t Jam::step(uint32_t nowS) {
  if (!cfg_.on || nowS == lastStep_) return JAM_NONE;
  lastStep_ = nowS;
  const uint32_t W = cfg_.windowS;
  uint8_t nBad = 0, nGood = 0, lo = 0, hi = 0, why = 0, rise = 0;
  uint16_t mask = 0;
  for (uint8_t c = 1; c <= CH; c++) {
    const Base& b = b_[c];
    if (b.badAt && nowS - b.badAt <= W && b.badAt >= b.goodAt) {
      nBad++;
      mask |= (uint16_t)(1u << c);
      if (!lo) lo = c;
      hi = c;
      why |= b.badWhy;
      if (b.badRise > rise) rise = b.badRise;
    } else if (b.goodAt && nowS - b.goodAt <= W) {
      nGood++;
    }
  }
  const bool efrBad = efrBadAt_ && nowS - efrBadAt_ <= W && efrBadAt_ >= efrGoodAt_;
  bool wide = nBad >= 2 && hi - lo >= 5 && nBad * 10u >= (unsigned)(nBad + nGood) * 6u;
  // (oneChannel: the module's fixed channel) one channel listened to: its own verdict is all there is
  if (cfg_.oneChannel) wide = nBad >= 1;
  const bool suspect = wide || efrBad;
  mask_ = mask;
  if (suspect) {
    if (!run_ && !active_) {   // a new suspicion: its own record
      since_ = nowS;
      incMask_ = 0;
      incWhy_ = incRise_ = 0;
    }
    run_++;
    gap_ = 0;
    incMask_ |= mask;
    incWhy_ |= (uint8_t)(why | (efrBad ? J_EFR : 0));
    if (rise > incRise_) incRise_ = rise;
    if (efrBad && efrRise_ > incRise_) incRise_ = efrRise_;
  } else if (run_ && !active_ && ++gap_ > 2) {
    run_ = gap_ = 0;          // a burst (a microwave oven): forgotten
  }
  if (!active_) {
    if (run_ >= cfg_.minS) {
      active_ = true;
      clean_ = 0;
      return JAM_START;
    }
    return JAM_NONE;
  }
  if (suspect) {
    clean_ = 0;
    return JAM_NONE;
  }
  if (++clean_ < cfg_.clearS) return JAM_NONE;
  active_ = false;
  lasted_ = nowS - since_ - clean_;
  run_ = gap_ = clean_ = 0;
  return JAM_OVER;
}

}  // namespace wsniff
}  // namespace gw
