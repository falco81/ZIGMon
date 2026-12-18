// ZIGMon ESP32 Gateway - the 2.4 GHz spectrum (see efr_spectrum.h).
#include "efr_spectrum.h"

#include <math.h>
#include <string.h>

namespace gw {
namespace efr {

void Spectrum::clear() {
  for (uint8_t i = 0; i < BINS; i++) {
    lvl_[i] = FLOOR * 4;
    now_[i] = peak_[i] = FLOOR;
    have_[i] = false;
  }
  memset(wf_, FLOOR, sizeof wf_);
  memset(busy_, 0, sizeof busy_);
  memset(haveBusy_, 0, sizeof haveBusy_);
  busySweeps_ = 0;
  head_ = nRows_ = 0;
  sweeps_ = lastS_ = 0;
}

void Spectrum::add(const Energy& e, uint32_t nowS) {
  if (!sweeps_ && !nRows_) clear();
  // a new waterfall row
  head_ = (uint8_t)((head_ + ROWS - 1) % ROWS);
  memset(wf_[head_], FLOOR, BINS);
  if (nRows_ < ROWS) nRows_++;
  // the peak hold decays everywhere
  for (uint8_t i = 0; i < BINS; i++)
    if (peak_[i] > FLOOR) peak_[i]--;
  for (uint8_t k = 0; k < e.n; k++) {
    unsigned b = (unsigned)e.start + (unsigned)e.step * k;
    if (b >= BINS) break;
    int8_t a = e.avg[k] < FLOOR ? FLOOR : e.avg[k], p = e.peak[k] < FLOOR ? FLOOR : e.peak[k];
    now_[b] = a;
    wf_[head_][b] = a;
    if (!have_[b]) lvl_[b] = (int16_t)(a * 4);
    else lvl_[b] = (int16_t)(lvl_[b] + (a * 4 - lvl_[b]) / 4);   // EMA, 1/4
    have_[b] = true;
    if (p > peak_[b]) peak_[b] = p;
    if (e.hasBusy) {   // (1.1.0) EMA 1/4, as the level
      uint16_t v = (uint16_t)(e.busy[k] > 100 ? 800 : e.busy[k] * 8);
      busy_[b] = haveBusy_[b] ? (uint16_t)(busy_[b] + ((int)v - (int)busy_[b]) / 4) : v;
      haveBusy_[b] = true;
    }
  }
  if (e.hasBusy) busySweeps_++;
  sweeps_++;
  lastS_ = nowS;
}

void Spectrum::addBusy(const Energy& e) {
  for (uint8_t k = 0; k < e.n; k++) {
    unsigned b = (unsigned)e.start + (unsigned)e.step * k;
    if (b >= BINS) break;
    uint16_t v = (uint16_t)(e.busy[k] > 100 ? 800 : e.busy[k] * 8);
    busy_[b] = haveBusy_[b] ? (uint16_t)(busy_[b] + ((int)v - (int)busy_[b]) / 4) : v;
    haveBusy_[b] = true;
  }
  busySweeps_++;
}

int8_t Spectrum::level(uint8_t b) const {
  if (b >= BINS || !have_[b]) return FLOOR;
  int v = lvl_[b] >= 0 ? (lvl_[b] + 2) / 4 : -((-lvl_[b] + 2) / 4);
  return (int8_t)v;
}
int8_t Spectrum::peak(uint8_t b) const { return b < BINS ? peak_[b] : FLOOR; }
int8_t Spectrum::now(uint8_t b) const { return b < BINS && have_[b] ? now_[b] : FLOOR; }

int8_t Spectrum::cell(uint8_t row, uint8_t b) const {
  if (row >= nRows_ || b >= BINS) return FLOOR;
  return wf_[(head_ + row) % ROWS][b];
}

int8_t Spectrum::zigbee(uint8_t ch) const {
  if (ch < 11 || ch > 26) return FLOOR;
  int c = zigbeeMhz(ch) - 2400;
  int8_t best = FLOOR;
  for (int b = c - 1; b <= c + 1; b++)
    if (b >= 0 && b < BINS && have_[b] && level((uint8_t)b) > best) best = level((uint8_t)b);
  return best;
}

uint8_t Spectrum::bestZigbee() const {
  uint8_t best = 0;
  int bv = 1000;
  for (uint8_t ch = 11; ch <= 26; ch++) {
    int8_t v = zigbee(ch);
    if (v == FLOOR && !have_[zigbeeMhz(ch) - 2400]) continue;
    if (v < bv) { bv = v; best = ch; }
  }
  if (!best) return 0;
  static const uint8_t PREF[] = {15, 20, 25, 11};
  for (uint8_t p : PREF)
    if (have_[zigbeeMhz(p) - 2400] && zigbee(p) <= bv + 3) return p;
  return best;
}

int8_t Spectrum::wifi(uint8_t ch) const {
  if (ch < 1 || ch > 13) return FLOOR;
  int c = wifiMhz(ch) - 2400;
  double mw = 0;
  int n = 0;
  for (int b = c - 10; b <= c + 10; b++) {
    if (b < 0 || b >= BINS || !have_[b]) continue;
    mw += pow(10.0, level((uint8_t)b) / 10.0);
    n++;
  }
  if (!n) return FLOOR;
  double d = 10.0 * log10(mw / n);
  return (int8_t)(d < FLOOR ? FLOOR : d > 20 ? 20 : lround(d));
}

uint8_t Spectrum::bestWifi() const {
  static const uint8_t C[] = {1, 6, 11};
  uint8_t best = 0;
  int bv = 1000;
  for (uint8_t ch : C) {
    int8_t v = wifi(ch);
    if (v == FLOOR) continue;
    if (v < bv) { bv = v; best = ch; }
  }
  return best;
}

int8_t Spectrum::quietFloor() const {
  int8_t v[16];
  uint8_t n = 0;
  for (uint8_t ch = 11; ch <= 26; ch++) {
    if (!have_[zigbeeMhz(ch) - 2400]) continue;
    int8_t x = zigbee(ch), k = (int8_t)n++;
    while (k > 0 && v[k - 1] > x) { v[k] = v[k - 1]; k--; }   // insertion: 16 at most
    v[k] = x;
  }
  return n >= 8 ? v[1] : FLOOR;
}

uint8_t Spectrum::busy(uint8_t b) const {
  if (b >= BINS || !haveBusy_[b]) return NO_BUSY;
  return (uint8_t)((busy_[b] + 4) / 8);
}

uint8_t Spectrum::zigbeeBusy(uint8_t ch) const {
  if (ch < 11 || ch > 26) return NO_BUSY;
  int c = zigbeeMhz(ch) - 2400;
  uint8_t best = NO_BUSY;
  for (int b = c - 1; b <= c + 1; b++) {
    uint8_t v = busy((uint8_t)b);
    if (v != NO_BUSY && (best == NO_BUSY || v > best)) best = v;
  }
  return best;
}

uint8_t Spectrum::wifiBusy(uint8_t ch) const {
  if (ch < 1 || ch > 13) return NO_BUSY;
  int c = wifiMhz(ch) - 2400;
  unsigned sum = 0, n = 0;
  for (int b = c - 11; b <= c + 11; b++) {
    if (b < 0 || b >= BINS) continue;
    uint8_t v = busy((uint8_t)b);
    if (v == NO_BUSY) continue;
    sum += v;
    n++;
  }
  return n ? (uint8_t)((sum + n / 2) / n) : NO_BUSY;
}

}  // namespace efr
}  // namespace gw
