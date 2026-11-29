// ZIGMon ESP32 Gateway - the Light remotes module's proprietary 2.4 GHz radio, behind one interface
// (PROTOCOL.md 11.9, 14.6): an nRF24L01+ on SPI (mod_lightremote.cpp), or the EFR32 of a board that
// has one (the SLZB-06Mg26U's EFR32MG26 running the ZIGMon radio firmware, core_efr32.h). Portable:
// the EFR32 backend and its translation are unit-tested natively (esp32/tests/test_efr32.cpp).
//
// The interface speaks nRF24 terms, which the module was written in: a channel (2400 + n MHz), a rate,
// an address of `aw` bytes in register order (least significant byte first, as RF24 takes it), a fixed
// payload length, no CRC, no auto-ack. On the air an nRF24 sends a preamble, the address (the register's
// LAST byte first, each byte most significant bit first), then the payload, most significant bit first.
// The EFR32's GFSK PHY does the same with the address as its sync word (up to 32 bits): a 5-byte
// address puts its fifth on-air byte at the head of the payload, which the backend adds when sending
// and checks and strips when receiving.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace lr {

struct Settings;

class Radio24 {
 public:
  virtual ~Radio24() {}
  virtual const char* kind() const = 0;                      // "nrf24" | "efr32"
  // problem: why it is not up ("" when it is)
  virtual bool start(const Settings& s, char* problem, size_t cap) = 0;
  virtual void stop() = 0;
  virtual bool plus() const { return true; }                 // 250 kbps available
  virtual void listen(uint8_t ch, uint8_t rate, uint8_t aw, const uint8_t* addr, uint8_t len) = 0;
  virtual bool poll(uint8_t* buf, uint8_t len) = 0;
  virtual void send(const uint8_t* chs, uint8_t nch, uint8_t rate, uint8_t aw, const uint8_t* addr, const uint8_t* data,
                    uint8_t len, uint16_t repeats) = 0;
};

// The EFR32's raw GFSK (PROTOCOL.md 14.4, ZR_GFSK_CFG).
struct GfskCfg {
  uint8_t rate;        // 0 250 kbps, 1 1 Mbps, 2 2 Mbps (the EFR32's numbering)
  uint32_t dev;        // Hz
  uint8_t syncBits;    // 8..32
  uint32_t sync;       // the first bit on the air is bit syncBits-1
  uint8_t len;         // fixed payload bytes
  uint8_t flags;       // 1: least significant bit first
  uint16_t preamble;   // bits sent
};
bool operator==(const GfskCfg& a, const GfskCfg& b);
inline bool operator!=(const GfskCfg& a, const GfskCfg& b) { return !(a == b); }

// What the EFR32 backend needs from the link (core_efr32 implements it; the tests fake it). Never blocks.
class GfskLink {
 public:
  virtual ~GfskLink() {}
  virtual bool ready() = 0;           // our firmware runs and answers
  virtual const char* problem() = 0;  // why not ("" when ready)
  virtual void listen(const GfskCfg& c, uint8_t ch) = 0;
  virtual void stopListen() = 0;
  virtual bool send(const GfskCfg& c, const uint8_t* chs, uint8_t nch, const uint8_t* d, uint8_t n, uint16_t repeats) = 0;
  // a received packet of the configuration listened with, oldest first
  virtual bool poll(uint8_t* ch, int8_t* rssi, uint8_t* d, uint8_t cap, uint8_t* n) = 0;
};

// An nRF24 listening/sending configuration as the EFR32's. rate: lr::Rate (RATE_1M, RATE_2M, RATE_250K).
// *lead: the address byte that goes at the head of the payload (aw 5), *extra: 1 then, else 0.
// False for a configuration the EFR32 cannot do (aw < 2 or > 5, len 0 or > 63 with the extra byte).
bool nrfAsGfsk(uint8_t rate, uint8_t aw, const uint8_t* addr, uint8_t len, GfskCfg* c, uint8_t* lead, uint8_t* extra);

class EfrRadio : public Radio24 {
 public:
  explicit EfrRadio(GfskLink* link) : link_(link) {}
  const char* kind() const override { return "efr32"; }
  bool start(const Settings& s, char* problem, size_t cap) override;
  void stop() override;
  void listen(uint8_t ch, uint8_t rate, uint8_t aw, const uint8_t* addr, uint8_t len) override;
  bool poll(uint8_t* buf, uint8_t len) override;
  void send(const uint8_t* chs, uint8_t nch, uint8_t rate, uint8_t aw, const uint8_t* addr, const uint8_t* data,
            uint8_t len, uint16_t repeats) override;
  uint32_t dropped() const { return dropped_; }   // heard with a wrong fifth address byte or length

 private:
  GfskLink* link_;
  bool listening_ = false;
  GfskCfg cfg_ = {};
  uint8_t lead_ = 0, extra_ = 0, len_ = 0;
  uint32_t dropped_ = 0;
};

}  // namespace lr
}  // namespace gw
