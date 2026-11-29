// ZIGMon ESP32 Gateway - which Wi-Fi network to join (firmware 1.3, core_wifimulti.cpp). Portable,
// unit-tested in esp32/tests/test_generic.cpp.
//
// Up to five networks, each with a priority (1 = preferred). The gateway joins the best one it can:
//   * a network that did not join within JOIN_S, or dropped and did not come back within JOIN_S, is
//     "failed" and waits a back-off (30 s, doubling to 10 min) before it is tried again;
//   * among the others, one seen in the last scan comes first (a hidden network is tried even so);
//   * on a network that is not the preferred one, every switch-back period (5 min by default) a scan
//     looks for a better one; seen at RSSI >= SWITCH_RSSI, the gateway moves to it.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace wifimulti {

static const size_t MAX_NETS = 5;
static const uint32_t JOIN_S = 20;
static const int SWITCH_RSSI = -75;
static const uint32_t BACKOFF_MIN_S = 30, BACKOFF_MAX_S = 600;

struct Cand {
  uint8_t priority;     // 1..5; 0 = not set (left out)
  int8_t seenRssi;      // the last scan: 0 = not seen
};

class Selector {
 public:
  // n candidates, in their list order; priorities decide.
  void begin(const Cand* c, size_t n, uint32_t nowS);
  // The candidate to join now, or -1 when there is none.
  int pick(uint32_t nowS) const;
  // A join started on i at nowS.
  void joining(int i, uint32_t nowS);
  // Call every second or so: true when the join (or the reconnect) of the current one has taken too
  // long; it is then marked failed and pick() gives the next.
  bool timedOut(bool connected, uint32_t nowS);
  void connected(int i, uint32_t nowS);
  void disconnected(uint32_t nowS);
  // A scan finished: the RSSI of each candidate (0 = not seen).
  void seen(const int8_t* rssi, size_t n);
  // On a network that is not the best: true when the switch-back scan is due (and then not again for
  // the period).
  bool wantScan(uint32_t nowS, uint32_t periodS);
  // After a scan: a better candidate than the current one seen strongly enough, or -1.
  int better() const;
  int current() const { return cur_; }
  uint8_t fails(int i) const { return i >= 0 && (size_t)i < n_ ? fails_[i] : 0; }
  uint32_t retryAt(int i) const { return i >= 0 && (size_t)i < n_ ? until_[i] : 0; }
  bool joiningNow() const { return joining_; }

 private:
  Cand c_[MAX_NETS];
  size_t n_ = 0;
  uint8_t fails_[MAX_NETS] = {0};
  uint32_t until_[MAX_NETS] = {0};
  int cur_ = -1;
  bool joining_ = false, up_ = false;
  uint32_t since_ = 0, lastScan_ = 0;
  int best() const;     // the best priority, whatever its state
  void fail(int i, uint32_t nowS);
};

}  // namespace wifimulti
}  // namespace gw
