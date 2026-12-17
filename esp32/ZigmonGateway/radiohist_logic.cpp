// ZIGMon ESP32 Gateway - (1.5.0) the radio's history (see radiohist_logic.h).
#include "radiohist_logic.h"

#include <string.h>

namespace gw {
namespace radiohist {

void History::reset() {
  minHead_ = nMin_ = hourHead_ = nHour_ = 0;
  memset(&min_, 0, sizeof min_);
  memset(&hour_, 0, sizeof hour_);
  haveLast_ = false;
}

void History::open(Acc& a, uint32_t s) {
  memset(&a, 0, sizeof a);
  a.s = s;
}

void History::take(Acc& a, const Sample& x, uint32_t dBle, uint32_t dZb, uint32_t dExt) {
  a.n++;
  if (x.temp != NO_TEMP) { a.temp += x.temp; a.tempN++; }
  for (int i = 0; i < 16; i++) {
    if (x.noise[i] != NONE) { a.noise[i] += x.noise[i]; a.noiseN[i]++; }
    if (x.busy[i] != NO_BUSY) { a.busy[i] += x.busy[i]; a.busyN[i]++; }
  }
  if (x.floor != NONE) { a.floor += x.floor; a.floorN++; }
  a.ble += dBle;
  a.zb += dZb;
  a.ext += dExt;
}

static uint16_t clip16(uint32_t v) { return (uint16_t)(v > 65535 ? 65535 : v); }

Point History::close(const Acc& a, uint32_t perMinDiv) const {
  Point p;
  memset(&p, 0, sizeof p);
  p.s = a.s;
  p.n = clip16(a.n);
  p.temp = a.tempN ? (int16_t)(a.temp / (int32_t)a.tempN) : NO_TEMP;
  for (int i = 0; i < 16; i++) {
    p.noise[i] = a.noiseN[i] ? (int8_t)(a.noise[i] / (int32_t)a.noiseN[i]) : NONE;
    p.busy[i] = a.busyN[i] ? (uint8_t)(a.busy[i] / a.busyN[i]) : NO_BUSY;
  }
  p.floor = a.floorN ? (int8_t)(a.floor / (int32_t)a.floorN) : NONE;
  p.ble = clip16(a.ble / perMinDiv);
  p.zb = clip16(a.zb / perMinDiv);
  p.ext = clip16(a.ext / perMinDiv);
  return p;
}

void History::push(Point* ring, size_t cap, size_t& head, size_t& n, const Point& p) {
  ring[(head + n) % cap] = p;
  if (n < cap) n++;
  else head = (head + 1) % cap;
}

void History::add(const Sample& x) {
  uint32_t dBle = 0, dZb = 0, dExt = 0;
  if (haveLast_) {   // totals: a restart of a counter (it went down) counts as nothing
    dBle = x.ble >= lastBle_ ? x.ble - lastBle_ : 0;
    dZb = x.zb >= lastZb_ ? x.zb - lastZb_ : 0;
    dExt = x.ext >= lastExt_ ? x.ext - lastExt_ : 0;
  }
  haveLast_ = true;
  lastBle_ = x.ble;
  lastZb_ = x.zb;
  lastExt_ = x.ext;
  uint32_t m = x.s / 60 * 60, h = x.s / 3600 * 3600;
  if (min_.n && min_.s != m) {
    push(minRing_, MINUTES, minHead_, nMin_, close(min_, 1));
    min_.n = 0;
  }
  if (hour_.n && hour_.s != h) {
    push(hourRing_, HOURS, hourHead_, nHour_, close(hour_, 60));   // the hour's counts as a minute's mean
    hour_.n = 0;
  }
  if (!min_.n) open(min_, m);
  if (!hour_.n) open(hour_, h);
  take(min_, x, dBle, dZb, dExt);
  take(hour_, x, dBle, dZb, dExt);
}

uint32_t History::oldest() const {
  if (nHour_) return hourRing_[hourHead_].s;
  if (nMin_) return minRing_[minHead_].s;
  return min_.n ? min_.s : 0;
}

// several points as one, added one at a time
struct Merger {
  Point o;
  int32_t t, tn, f, fn, ns[16], nn[16], bs[16], bn[16];
  uint32_t ble, zb, ext, cnt;
  bool any;
  void reset() { memset(this, 0, sizeof *this); }
  void add(const Point& x) {
    if (!any) { o.s = x.s; any = true; }
    if (!x.n) return;
    cnt++;
    o.n = clip16(o.n + x.n);
    if (x.temp != NO_TEMP) { t += x.temp; tn++; }
    if (x.floor != NONE) { f += x.floor; fn++; }
    for (int k = 0; k < 16; k++) {
      if (x.noise[k] != NONE) { ns[k] += x.noise[k]; nn[k]++; }
      if (x.busy[k] != NO_BUSY) { bs[k] += x.busy[k]; bn[k]++; }
    }
    ble += x.ble;
    zb += x.zb;
    ext += x.ext;
  }
  Point out() const {
    Point p = o;
    p.temp = tn ? (int16_t)(t / tn) : NO_TEMP;
    p.floor = fn ? (int8_t)(f / fn) : NONE;
    for (int k = 0; k < 16; k++) {
      p.noise[k] = nn[k] ? (int8_t)(ns[k] / nn[k]) : NONE;
      p.busy[k] = bn[k] ? (uint8_t)(bs[k] / bn[k]) : NO_BUSY;
    }
    p.ble = clip16(cnt ? ble / cnt : 0);
    p.zb = clip16(cnt ? zb / cnt : 0);
    p.ext = clip16(cnt ? ext / cnt : 0);
    return p;
  }
};

Point merge(const Point* p, size_t n) {
  Merger m;
  m.reset();
  for (size_t i = 0; i < n; i++) m.add(p[i]);
  return m.out();
}

bool History::hourIn(const Point& p, uint32_t from, uint32_t to) const {
  uint32_t minStart = nMin_ ? minRing_[minHead_].s : (min_.n ? min_.s : 0xFFFFFFFFu);
  return p.s + 3600 <= minStart && p.s + 3600 > from && p.s <= to;
}

size_t History::read(uint32_t from, uint32_t to, Point* out, size_t max) const {
  if (!max || to < from) return 0;
  // count what falls in the span (hours older than the minutes, then minutes), and its ends
  size_t nh = 0, nm = 0;
  uint32_t t0 = 0, t1 = 0;
  for (size_t k = 0; k < nHour_; k++) {
    const Point& p = hourRing_[(hourHead_ + k) % HOURS];
    if (!hourIn(p, from, to)) continue;
    if (!nh) t0 = p.s;
    t1 = p.s;
    nh++;
  }
  for (size_t k = 0; k < nMin_; k++) {
    const Point& p = minRing_[(minHead_ + k) % MINUTES];
    if (p.s < from || p.s > to) continue;
    if (!nh && !nm) t0 = p.s;
    t1 = p.s;
    nm++;
  }
  size_t total = nh + nm;
  if (!total) return 0;
  // walk them in order (one pass over each ring), into at most max buckets by time
  Merger m;
  m.reset();
  size_t o = 0, b = 0;
  uint32_t span = t1 + 1 - t0;
  auto end = [&](size_t bb) { return t0 + (uint32_t)((uint64_t)span * (bb + 1) / max); };
  auto feed = [&](const Point& p) {
    if (total <= max) { out[o++] = p; return; }
    while (b < max - 1 && p.s >= end(b)) {
      if (m.any) { out[o++] = m.out(); m.reset(); }
      b++;
    }
    m.add(p);
  };
  for (size_t k = 0; k < nHour_; k++) {
    const Point& p = hourRing_[(hourHead_ + k) % HOURS];
    if (hourIn(p, from, to)) feed(p);
  }
  for (size_t k = 0; k < nMin_; k++) {
    const Point& p = minRing_[(minHead_ + k) % MINUTES];
    if (p.s >= from && p.s <= to) feed(p);
  }
  if (total > max && m.any && o < max) out[o++] = m.out();
  return o;
}

}  // namespace radiohist
}  // namespace gw
