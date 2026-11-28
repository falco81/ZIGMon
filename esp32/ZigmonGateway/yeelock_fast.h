// ZIGMon ESP32 Gateway - what makes a Yeelock command quick (firmware 1.1.0), the portable part:
// the steps a job reports while it runs, their timings, the lock's address as kept in NVS, when the
// battery is worth reading, and the window a connection is kept open after a job. Unit-tested
// natively (tests/test_main.cpp); mod_yeelock.cpp does the radio work.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace yeelock {

// The step a job is at, in STATE.step while it runs ("busy" events carry it).
enum Step : uint8_t { STEP_NONE = 0, STEP_SCANNING, STEP_CONNECTING, STEP_SENDING, STEP_WAITING, STEP_BATTERY };
const char* stepName(uint8_t s);   // "", "scanning", "connecting", "sending", "waiting", "battery"

// Where a job's time went, in milliseconds (0 = the step did not run).
struct Timing {
  uint32_t scanMs;       // looking for the lock (no address known, or the known one failed)
  uint32_t connectMs;    // connecting (0 with a connection kept from the job before)
  uint32_t discoverMs;   // finding the command and notify characteristics
  uint32_t sendMs;       // writing the time and the action packets
  uint32_t answerMs;     // from the action packet to the lock's answer (UNLOCK_CMP, LOCK_CMP, ...)
  uint32_t batteryMs;    // reading the battery (after the answer)
  uint32_t totalMs;      // the whole job
  bool reused;           // the connection was still open from the job before
  char answer[16];       // the answer's name ("UNLOCK_CMP"), "" when none came
};

// "connect 1240 ms, send 35 ms, UNLOCK_CMP after 610 ms, total 1.9 s" (only the steps that ran;
// "kept connection" instead of connect when it was reused).
void timingText(const Timing& t, char* out, size_t cap);

// The lock's BLE address as kept in NVS: 6 address bytes, then the address type (0 public, 1
// random). "aa:bb:cc:dd:ee:ff" (either case) in, the same lower-case out.
static const size_t ADDR_RECORD = 7;
bool packAddr(const char* addr, uint8_t type, uint8_t out[ADDR_RECORD]);
bool unpackAddr(const uint8_t in[ADDR_RECORD], char out[18], uint8_t* type);

// Read the battery after an action only when it was never read, or not for maxAgeMs.
bool batteryDue(bool everRead, uint32_t lastMs, uint32_t nowMs, uint32_t maxAgeMs);

// A connection kept open after a job, for one lock, until a deadline (millis(), wrap-safe).
class KeepWindow {
 public:
  void open(const char* lockId, uint32_t nowMs, uint32_t windowMs);   // windowMs 0 = none
  void close();
  bool active() const { return on_; }
  bool canReuse(const char* lockId, uint32_t nowMs) const;   // the same lock, still in the window
  bool expired(uint32_t nowMs) const;                         // open, and past its deadline
  uint32_t leftMs(uint32_t nowMs) const;                      // 0 when closed or past it
  const char* lockId() const { return id_; }

 private:
  bool on_ = false;
  char id_[24] = {0};
  uint32_t until_ = 0;
};

}  // namespace yeelock
}  // namespace gw
