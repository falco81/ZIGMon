// ZIGMon ESP32 Gateway - Tuya locks: "Import from my Tuya cloud project" (the requests; the signature
// and the checks are in tuyalock_cloudlogic). Tuya's documented OpenAPI, verified HTTPS against the
// ESP-IDF certificate bundle, no insecure fallback. The Access Secret and the token live in RAM only for
// the requests and are zeroed after; they are never stored, logged or printed.
//
// Set GW_TUYALOCK_CLOUD to 0 to build without it (the file import and the manual way remain).
#pragma once

#include <Arduino.h>

#include "tuyalock_cloudlogic.h"

#ifndef GW_TUYALOCK_CLOUD
#define GW_TUYALOCK_CLOUD 1
#endif

namespace gw {
namespace tuyalock {

// Blocking (a few seconds): a token, the linked accounts' devices (up to 4 pages), the uuids the list
// lacks. Returns the count (<= max), or -1 with a user-facing err.
int cloudFetch(const char* region, const char* accessId, const char* accessSecret, CloudDevice* out, size_t max,
               String& err);

}  // namespace tuyalock
}  // namespace gw
