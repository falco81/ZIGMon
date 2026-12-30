// ZIGMon ESP32 Gateway - BLE: NimBLE on its own FreeRTOS task with a job queue.
//
// Every BLE operation of every module (connect, scan, ...) runs here, one at a time, so the
// HTTPS server and the CLI stay responsive and modules never fight over the radio. (1.1.0) Between
// jobs the same task runs the passive scan the BLE sensor modules share (core_blescan.h).
// NimBLE-Arduino 1.4.x. (The ESP32-S3 and -C3 have BLE 5 only, no Classic BT: fine, NimBLE
// is BLE-only anyway.)
#pragma once

#include <Arduino.h>

#include "gw_config.h"
#include "ble_power.h"

namespace gw {
namespace ble {

class Job {
 public:
  virtual ~Job() {}
  virtual void run() = 0;        // on the BLE task, WITHOUT the gateway lock
  virtual void dropped() {}      // called instead of run() if the job could not be queued
  // (1.1.0) True when the job may use what the job before it kept open (see hold()); it then
  // calls releaseHeld() itself when it can't. Otherwise the core releases it before run().
  virtual bool keepsHold() const { return false; }
};

bool begin();                    // NimBLE init + the task; false if BLE is unavailable
bool available();

// Queues a job (takes ownership). False when the queue is full (GW_BLE_QUEUE): the caller
// answers 409 busy; the job is deleted.
bool submit(Job* job);
size_t queued();                 // waiting, not counting the one running
bool busy();                     // a job is running now (the passive scan does not count)

// (1.1.0) For the passive scan (core_blescan.cpp), on the BLE task:
void ensureUp();                 // NimBLE started (it starts with the first job or scan)
bool up();
// Wakes the BLE task (it re-reads what the scan should do). Any task.
void wake();

// (1.1.0) Something a job keeps after it ends - a Yeelock connection, for the next command - for
// `ms`. On the BLE task only. `release` runs on the BLE task when the time is up, before a job that
// does not keep it, or on releaseHeld(). While something is held the passive scan waits.
typedef void (*ReleaseFn)();
void hold(uint32_t ms, ReleaseFn release);
void releaseHeld();
bool holding();

// (BLE HID, PROTOCOL.md 19.4) A peripheral role beside the jobs and the scan - the `blehid` module's advertising
// and its long-lived HID link. Its calls run on the BLE task: tick() between jobs (also while something is held),
// beforeJob() before each job (it stops advertising: the job has the radio), afterJob() after it.
class Peripheral {
 public:
  virtual ~Peripheral() {}
  virtual uint32_t waitMs() = 0;   // the longest the task may wait before the next tick (0xFFFFFFFF: no need)
  virtual void tick() = 0;
  virtual void beforeJob() {}
  virtual void afterJob() {}
};
void setPeripheral(Peripheral* p);   // one at most; nullptr removes it. With the gateway lock.

// (1.15.8) The Bluetooth (BLE) TX power (its steps: ble_power.h). Kept in NVS (zgw_ble/tx), applied when NimBLE starts
// and at once when set.
int8_t txPower();                                        // the one set
bool setTxPower(int dbm, const char* who, String& err);  // false + err when it is not a step or BLE is not here

}  // namespace ble
}  // namespace gw
