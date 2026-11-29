// ZIGMon ESP32 Gateway - memory for big buffers.
//
// On boards with PSRAM (the primary target, ESP32-S3-N16R8, has 8 MB of octal PSRAM) big,
// rarely touched buffers (the event ring, the log ring, JSON documents) go to PSRAM and leave
// internal RAM to Wi-Fi, BLE and TLS. Without PSRAM they fall back to the internal heap.
//
// (1.3.0, RAM) The modules' objects, the big tables and the scratch buffers are not statics in
// internal RAM (.bss) any more: the core's sdkconfig has no CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY
// (no EXT_RAM_BSS_ATTR), and the Arduino core adds PSRAM to the heap only in initArduino() - after
// the constructors of globals ran. So they are made on first use (always after setup() started) by
// bigNew<T>() / bigStatic<T>() / bigScratch<T, N>(): in PSRAM, in internal RAM only without PSRAM.
// Never for memory that an interrupt routine registered as IRAM-safe touches (with the flash cache
// off PSRAM can't be read), and never for the stack of a task that writes the flash.
#pragma once

#include <stddef.h>
#include <new>

namespace gw {

void* bigAlloc(size_t n);        // zeroed; PSRAM if present, else internal heap. NULL on OOM.
void* bigRealloc(void* p, size_t n);
void bigFree(void* p);
bool havePsram();
// Zeroed and aligned to `align` (a power of two, at least 4); PSRAM first. NULL on OOM. bigFree() frees it.
void* bigAllocAligned(size_t align, size_t n);

// An object of type T in PSRAM (zeroed memory, then T's constructor), for objects that live as
// long as the firmware (a module, a table). NULL only when no heap has the room.
template <class T, class... A> T* bigNew(A&&... a) {
  void* p = bigAllocAligned(alignof(T) > 4 ? alignof(T) : 4, sizeof(T));
  return p ? new (p) T(static_cast<A&&>(a)...) : nullptr;
}
// Made on the first call, kept for good - a module getter:  Module* fooModule() { return bigStatic<Foo>(); }
template <class T> T* bigStatic() {
  static T* p = bigNew<T>();
  return p;
}
// A scratch buffer of N elements (zeroed), made on the first call and kept: what used to be a
// function's `static uint8_t buf[N]` (as before, the caller serialises its use). NULL on OOM.
template <class T, size_t N> T* bigScratch() {
  static T* p = (T*)bigAllocAligned(alignof(T) > 4 ? alignof(T) : 4, sizeof(T) * N);
  return p;
}

namespace mem {
// (1.3.0, RAM) malloc() of more than `bytes` goes to PSRAM first (the core's default is 4096: all
// that is smaller took internal RAM). Called at the end of setup(), so the drivers started at boot
// keep their internal memory as before. A no-op without PSRAM. Returns the threshold in force.
size_t mallocToPsramAbove(size_t bytes);
size_t mallocThreshold();
}  // namespace mem

}  // namespace gw
