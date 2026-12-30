// ZIGMon ESP32 Gateway - (audio 1.3.0) the M5Stack Core2's microSD card: CS on GPIO 4, on the display's SPI bus
// (SCK 18, MOSI 23, MISO 38).
//
// The bus is shared with the display the way M5Stack's own libraries share it: M5GFX drives the panel through the
// Arduino core's global SPI bus (SPI.bus(), its begin() with the Core2's pins), taking that bus's lock for every
// frame (startWrite .. endWrite) and leaving it set up for "another SPI device (e.g. SD card)" when it lets go; the
// SD library takes the same lock round every card command. So a frame and a card transfer never mix, whichever task
// runs them. The card is mounted only after the display started (core2hw::begin), at 25 MHz.
//
// Mounted while a user wants it (the audio module: sounds and recordings; the deck and the screen: their cache - see
// sdlogic) and a card is in. There is no card-detect line on the Core2: a task looks every 5 s - mounts a card that
// came, reads a sector of one mounted to see it is still there, and unmounts a card taken out (or one whose reads
// fail), once its files are let go. The card's own task also runs the cache's writes in order (post()), so a picture
// or a layout is written once, away from the HTTPS task and the screen.
//
// FAT32 only (the core's FatFs has no exFAT): an exFAT card shows "not FAT32" until formatted (format(), the whole
// card as FAT32 - only from the gateway's admin page, after the word FORMAT was typed).
//
// Paths: "/sounds/x.wav" - relative to the card (under the VFS mount point "/sd"). Elsewhere (no card slot) every call
// says no card.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <stdint.h>
#include <stdio.h>

#include "gw_config.h"

#ifndef GW_WITH_SDCARD
#  define GW_WITH_SDCARD GW_WITH_SCREEN
#endif

namespace gw {
namespace sdcard {

enum User : uint8_t { U_AUDIO = 1, U_DECK = 2, U_SCREEN = 4, U_FILES = 8 };

// A user wants the card mounted (or not any more): the card's task acts on it within a moment. The first call starts
// that task.
void want(User u, bool on);
bool mounted();
// A counter that changes whenever the card's files changed (a file written, deleted, renamed, the card came or went).
uint32_t rev();
void changed();

// What the card is: {"slot": true, "present", "mounted", "type" (SDSC, SDHC), "fs" (FAT32...), "size", "total",
// "free", "why" (why it is not mounted), "busy" (a format runs)}
void status(JsonObject o);
uint64_t freeBytes();     // 0 when not mounted (read at most every 5 s; written files make it fresh)

// Holds the card mounted while a file is open: the card's task unmounts only once every Hold is gone. ok() false =
// no card (do nothing).
class Hold {
 public:
  Hold();
  ~Hold();
  Hold(const Hold&) = delete;
  Hold& operator=(const Hold&) = delete;
  bool ok() const { return ok_; }

 private:
  bool ok_;
};

// The card's full path of a card path ("/sounds/x.wav" -> "/sd/sounds/x.wav").
void full(const char* path, char* out, size_t cap);
FILE* open(const char* path, const char* mode);   // with a Hold held
bool remove(const char* path);
bool rename(const char* from, const char* to);
bool mkdirs(const char* dir);                        // "/zigmon/deck": every folder of it
// Written whole or not at all: to path + ".tmp", then renamed over path. head (nh bytes) then body (nb bytes).
bool writeAtomic(const char* path, const void* head, size_t nh, const void* body, size_t nb);
// The size of a file, -1 when there is none.
long size(const char* path);
// A read or a write failed: the card may be gone - the task looks now.
void ioFailed();

// A job for the card's task (in order, one at a time): fn(arg) runs there with the card held; when the card is not
// mounted or the queue is full, drop(arg) runs instead (on the caller's task, at once when the queue is full).
typedef void (*Job)(void* arg);
bool post(Job fn, void* arg, Job drop);

// (1.1.0) The file manager (the System page, ZIGMon): the card wanted for 2 minutes after the last call - mounted also
// while the audio module is off, let go again when nobody looks. Waits up to waitMs for it to mount; true when mounted.
bool lease(uint32_t waitMs);
// (1.1.0) The card's partitions (its first sector), its volume label and serial, the cluster size, the format's
// progress: {"table": "mbr"|"superfloppy"|"gpt"|"none", "sectors", "parts": [{type, name, boot, start, sectors}],
// "label", "serial", "cluster", "format": {phase, words, pct, elapsed_ms, error}}
void info(JsonObject o);
// (1.1.0) A file the audio module has open (plays or records it): not deleted or renamed under it
void setInUse(bool (*fn)(const char* path));
bool inUse(const char* path);
// (1.1.0) The full path ("/sd/...") of a clean card path (sdlogic::fmClean)
void fullAny(const char* path, char* out, size_t cap);

// Formats the whole card as FAT32 (every file on it is lost) and mounts it again. Only when nothing holds it: 409 with
// err while a file is open (a sound plays, a recording runs). 0 when done.
int format(String& err);

}  // namespace sdcard
}  // namespace gw
