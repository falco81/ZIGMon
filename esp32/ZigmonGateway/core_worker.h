// ZIGMon ESP32 Gateway - the network worker (1.0.2): one task that runs the blocking network jobs
// one after another - the Yeelock cloud import and the network tests (DNS, TCP, HTTPS, NTP, ping).
//
// TLS needs a deep stack (~12 KB). Where the core allows task stacks in PSRAM
// (CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY, ESP32-S3) the worker is one long-lived task whose
// stack is in PSRAM: no internal RAM at all. Otherwise a task with an internal stack is created
// for the jobs and deletes itself when the queue is empty, as the cloud import did before.
// Jobs must not write flash (NVS): a task with its stack in PSRAM must not run while the flash
// cache is off.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace worker {

typedef void (*Fn)(void* arg);

void begin();             // in setup(), before anything submits

// Queues fn(arg). False when the queue is full or no task could be made (then fn is not run and
// the caller still owns arg).
bool submit(Fn fn, void* arg);
bool busy();               // a job is running or queued
bool stackInPsram();       // the long-lived PSRAM worker is in use
const char* mode();        // for `mem` / the System page

}  // namespace worker
}  // namespace gw
