// ZIGMon ESP32 Gateway - the data partition (1.3.0, PROTOCOL.md 10.6): a file system on the flash's data
// partition, for what does not fit NVS or must survive a restart. Off by default, and nothing touches the
// partition until it is switched on: "Use the data partition (its current contents are erased)", with the
// word "erase" typed to confirm (System page, CLI `datafs on erase`). On the SMLIGHT SLZB-06Mg26U that is
// its 3.4 MB "spiffs" partition (SLZB OS's data, unused by this firmware); on the 16 MB scheme of our own
// builds the 9.9 MB "ffat" one. A SPIFFS/LittleFS partition gets LittleFS, a FAT one FAT (the core's own
// LittleFS and FFat libraries).
//
// What lives there (and the API other code uses):
//   /log/gw.log, gw.1.log   the persistent log: every line, with the date, flushed every 15 s; rotated at
//                           256 KB (two files, at most 512 KB). Downloadable on the System page.
//   /saf/queue.log          store-and-forward (core_saf.h): the events ZIGMon did not fetch while away
//   /blob/<ns>/<key>        small files of modules: learned IR codes beyond NVS's 6 KB (mod_ir)
// All functions take care of their own locking (a mutex of this module; not the gateway lock), and do
// nothing (return false / 0) while it is not mounted.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "core_saf.h"

namespace gw {
namespace datafs {

void begin();     // setup(), after config::begin(): mounts it when switched on
void loop();      // loop(): the switch's work (erase + format), the log's flush, the queue's housekeeping

bool enabled();   // switched on (NVS)
bool mounted();   // ... and mounted
const char* state();   // "off" | "formatting" | "mounted" | "failed"
const char* fsName();  // "LittleFS" | "FAT" | ""
const char* label();   // the partition's label, "" when there is none

// Switching: on needs confirm == "erase" (the partition is formatted in loop(), a few seconds); off
// unmounts it (its contents stay until it is switched on again, which erases them). 0 or the HTTP status.
int setEnabled(bool on, const char* confirm, const char* by, String& err);

// The System page's Storage card (GET /api/system "storage" "data") and GET /zigmon/v1/firmware's.
void toJson(JsonObject o);

// ---- the persistent log ------------------------------------------------------------------------------
void logLine(const char* line);        // from core_log (any task): queued in RAM, written by loop()
size_t logBytes();                     // both files
// Reads [off, off+n) of the log as one stream (gw.1.log, then gw.log); 0 at the end.
size_t logRead(size_t off, uint8_t* buf, size_t n);
void logClear();

// ---- store-and-forward ---------------------------------------------------------------------------------
// The queue itself (core_saf.h); nullptr while not mounted. Use it with lock()/unlock() around.
saf::Queue* queue();
void lock();
void unlock();
// Whether ZIGMon is away now (paired, no event poll for AWAY_S): the events tap queues them then.
static const uint32_t AWAY_S = 90;
bool zigmonAway();
size_t queued();

// ---- blobs ------------------------------------------------------------------------------------------------
// ns and key: [a-z0-9_]{1,15}. put: false when not mounted or the file system is full.
bool blobPut(const char* ns, const char* key, const void* data, size_t n);
size_t blobGet(const char* ns, const char* key, void* buf, size_t cap);   // its length (0: none, or larger than cap)
bool blobRemove(const char* ns, const char* key);
size_t freeBytes();

}  // namespace datafs
}  // namespace gw
