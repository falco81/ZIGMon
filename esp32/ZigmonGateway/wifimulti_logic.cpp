// ZIGMon ESP32 Gateway - which Wi-Fi network to join (see wifimulti_logic.h). Portable.
#include "wifimulti_logic.h"

#include <string.h>

namespace gw {
namespace wifimulti {

void Selector::begin(const Cand* c, size_t n, uint32_t nowS) {
  n_ = n > MAX_NETS ? MAX_NETS : n;
  memset(c_, 0, sizeof c_);
  if (n_) memcpy(c_, c, sizeof(Cand) * n_);
  memset(fails_, 0, sizeof fails_);
  memset(until_, 0, sizeof until_);
  cur_ = -1;
  joining_ = up_ = false;
  since_ = nowS;
  lastScan_ = nowS;
}

// a before b: the lower priority number, then the earlier in the list
static bool before(const Cand* c, int a, int b) {
  return c[a].priority < c[b].priority || (c[a].priority == c[b].priority && a < b);
}

int Selector::best() const {
  int b = -1;
  for (size_t i = 0; i < n_; i++)
    if (c_[i].priority && (b < 0 || before(c_, (int)i, b))) b = (int)i;
  return b;
}

int Selector::pick(uint32_t nowS) const {
  int seenBest = -1, anyBest = -1, soonest = -1;
  for (size_t i = 0; i < n_; i++) {
    if (!c_[i].priority) continue;
    int k = (int)i;
    if (soonest < 0 || until_[i] < until_[soonest] || (until_[i] == until_[soonest] && before(c_, k, soonest))) soonest = k;
    if (until_[i] > nowS) continue;   // backing off
    if (anyBest < 0 || before(c_, k, anyBest)) anyBest = k;
    if (c_[i].seenRssi && (seenBest < 0 || before(c_, k, seenBest))) seenBest = k;
  }
  if (seenBest >= 0) return seenBest;
  if (anyBest >= 0) return anyBest;
  return soonest;   // all are backing off: the one whose wait ends first
}

void Selector::joining(int i, uint32_t nowS) {
  cur_ = i;
  joining_ = true;
  up_ = false;
  since_ = nowS;
}

void Selector::fail(int i, uint32_t nowS) {
  if (i < 0 || (size_t)i >= n_) return;
  if (fails_[i] < 250) fails_[i]++;
  uint32_t b = BACKOFF_MIN_S;
  for (uint8_t k = 1; k < fails_[i] && b < BACKOFF_MAX_S; k++) b *= 2;
  if (b > BACKOFF_MAX_S) b = BACKOFF_MAX_S;
  until_[i] = nowS + b;
  c_[i].seenRssi = 0;   // not seen again until a new scan says so
}

bool Selector::timedOut(bool connectedNow, uint32_t nowS) {
  if (cur_ < 0) return false;
  if (connectedNow) return false;
  if (!joining_ && up_) {   // it dropped: the driver tries again for JOIN_S
    up_ = false;
    joining_ = true;
    since_ = nowS;
    return false;
  }
  if (joining_ && nowS - since_ >= JOIN_S) {
    fail(cur_, nowS);
    joining_ = false;
    return true;
  }
  return false;
}

void Selector::connected(int i, uint32_t nowS) {
  cur_ = i;
  joining_ = false;
  up_ = true;
  if (i >= 0 && (size_t)i < n_) {
    fails_[i] = 0;
    until_[i] = 0;
  }
  lastScan_ = nowS;
}

void Selector::disconnected(uint32_t nowS) {
  if (!up_) return;
  up_ = false;
  joining_ = true;
  since_ = nowS;
}

void Selector::seen(const int8_t* rssi, size_t n) {
  for (size_t i = 0; i < n_ && i < n; i++) c_[i].seenRssi = rssi[i];
}

bool Selector::wantScan(uint32_t nowS, uint32_t periodS) {
  if (!up_ || cur_ < 0 || cur_ == best()) return false;
  if (nowS - lastScan_ < periodS) return false;
  lastScan_ = nowS;
  return true;
}

int Selector::better() const {
  if (cur_ < 0 || !up_) return -1;
  int b = -1;
  for (size_t i = 0; i < n_; i++) {
    int k = (int)i;
    if (!c_[i].priority || k == cur_ || !before(c_, k, cur_)) continue;
    if (!c_[i].seenRssi || c_[i].seenRssi < SWITCH_RSSI) continue;
    if (b < 0 || before(c_, k, b)) b = k;
  }
  return b;
}

}  // namespace wifimulti
}  // namespace gw
