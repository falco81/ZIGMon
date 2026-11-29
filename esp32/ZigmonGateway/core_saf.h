// ZIGMon ESP32 Gateway - store-and-forward (1.3.0, PROTOCOL.md 5.2): the events ZIGMon did not
// fetch while it was away, kept in order on the data partition and handed out again once it is back
// (GET /zigmon/v1/stored), each with its real time and "replayed": true. Portable and unit-tested
// (esp32/tests/test_storage.cpp): the storage is a Backend (a file on LittleFS/FAT on the gateway,
// memory in the tests).
//
// The queue is one append-only file of lines "<rid>\t<event JSON>\n"; rid counts up from 1 and is
// never reused (it survives restarts: the last line gives it back). Acknowledging up to a rid keeps
// only the lines after it (a rewrite of the tail). When the file would pass maxBytes, the oldest
// quarter goes (counted in dropped()): the newest events matter more than the oldest.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace saf {

class Backend {
 public:
  virtual ~Backend() {}
  virtual size_t size() = 0;
  virtual size_t read(size_t off, char* buf, size_t n) = 0;    // bytes read
  virtual bool append(const char* data, size_t n) = 0;
  virtual bool keepFrom(size_t off) = 0;                        // drop [0, off)
  virtual void clear() = 0;
};

class Queue {
 public:
  static const size_t MAX_LINE = 640;      // an event's JSON (STATE is at most 384 bytes) and its rid

  // Reads the backend once: the next rid, the count. maxBytes: the file's most (e.g. 512 KB).
  void open(Backend* b, size_t maxBytes);
  bool isOpen() const { return b_ != nullptr; }
  // Appends one event (a JSON object, one line, no tabs or newlines); returns its rid, 0 on failure.
  uint32_t push(const char* json);
  // Calls fn for each event with rid > after, oldest first, at most max; returns how many. *more: some
  // are left after those.
  typedef void (*Fn)(uint32_t rid, const char* json, void* ctx);
  size_t read(uint32_t after, size_t max, Fn fn, void* ctx, bool* more);
  // Everything up to rid (inclusive) was received: dropped from the file.
  void ack(uint32_t rid);
  void clear();
  size_t count() const { return count_; }
  uint32_t lastRid() const { return next_ - 1; }
  uint32_t firstRid() const { return first_; }   // 0 when empty
  uint32_t dropped() const { return dropped_; }
  size_t bytes();

 private:
  // The byte offset of the first line whose rid is > rid (the file's size when none).
  size_t offsetAfter(uint32_t rid, size_t* left);
  void rescan();
  Backend* b_ = nullptr;
  size_t max_ = 0;
  uint32_t next_ = 1;
  uint32_t first_ = 0;
  size_t count_ = 0;
  uint32_t dropped_ = 0;
};

// One line: the rid and the JSON, or false (a torn line, a bad rid).
bool parseLine(const char* line, size_t n, uint32_t* rid, const char** json, size_t* jsonLen);

// Whether an event of this kind is kept for a later replay: state changes, results, presses and
// received codes are; "busy", "added", "removed" and the gateway's fw_request are not (ZIGMon
// describes the gateway again and reads its state when it is back).
bool keep(const char* what);

}  // namespace saf
}  // namespace gw
