// ZIGMon ESP32 Gateway - (1.8.0) talking to the TI CC2652P's ROM bootloader over a byte link: sync, the chip, reading,
// installing an image (erase, write, CRC-32 check), reset. Portable: the link is the caller's (the gateway's UART in
// core_ti.cpp; a simulated ROM in esp32/tests/test_ti.cpp). See ti_proto.h for the packets.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "ti_proto.h"

namespace gw {
namespace ti {

class Link {
 public:
  virtual ~Link() {}
  virtual void write(const uint8_t* p, size_t n) = 0;
  // Up to cap bytes, waiting at most ms for the first; 0 when none came.
  virtual size_t read(uint8_t* p, size_t cap, uint32_t ms) = 0;
  virtual void drain() = 0;   // what is waiting to be read, dropped
};

class Bsl {
 public:
  explicit Bsl(Link& l) : l_(l) {}
  // 0x55 0x55 and its ACK (tries a few times). False: no bootloader answers.
  bool sync();
  bool ping();
  bool chip(Chip* c);                  // GET_CHIP_ID + the three words
  bool ieee(uint8_t out[8]);           // the primary IEEE address, MSB first
  bool readWord(uint32_t addr, uint8_t out[4]);
  bool crc(uint32_t addr, uint32_t size, uint32_t* crc);
  bool bankErase();
  bool sectorErase(uint32_t addr);
  // The image written from address 0 (chunks that are all 0xFF skipped: the flash is erased), CRC-32 checked.
  // progress(sent, total) after each chunk; it may return false to stop. False with why.
  typedef bool (*Progress)(void* ctx, uint32_t done, uint32_t total);
  bool install(const uint8_t* img, size_t n, uint32_t flashBytes, Progress progress, void* ctx, char* why, size_t cap);
  bool reset();
  const char* lastError() const { return err_; }
  uint32_t retries() const { return retries_; }

 private:
  bool send(const uint8_t* pkt, size_t n, uint32_t ackMs, const char* what);
  bool answer(uint8_t* out, size_t cap, size_t* outN, uint32_t ms, const char* what);
  bool status(const char* what);
  bool download(uint32_t addr, uint32_t size);
  bool sendData(const uint8_t* p, size_t n);
  void fail(const char* what, const char* why);
  Link& l_;
  uint8_t rx_[300];
  size_t rxN_ = 0;
  char err_[96] = "";
  uint32_t retries_ = 0;
};

}  // namespace ti
}  // namespace gw
