// ZIGMon ESP32 Gateway - BLE-advertisement lamps (firmware 1.2.0, PROTOCOL.md 11.8.5): many Chinese
// ceiling lamps ("LampSmart Pro", "FanLamp Pro", "ZhiJia" apps and their remotes) take commands as
// short non-connectable BLE advertisements, so the ESP32's own radio pairs with them and drives them
// directly - no nRF24L01+ needed. A lamp pairs with a remote id: power it on, and within a few
// seconds the pairing advertisement of a new id makes that id one of its remotes.
//
// The frame (our model of the families' common structure, as the community ble_adv projects
// describe them; each variant's header, prefix, CRC start and whitening seed are kept in a table):
//   flags 02 01 02, then one AD structure (a 16-bit UUID list 0x03, or manufacturer data 0xFF):
//     header(2) prefix(1) seed(2 LE) | cmd(1) id(4 LE) group(1) arg(3) seq(1) crc(2 LE)
//   everything after the seed is whitened with a 7-bit LFSR (x^7 + x^4 + 1, as BLE's own data
//   whitening) started from the seed; the CRC is CRC-16/CCITT over cmd..seq started from the
//   variant's value xor the seed. Commands: pair 0x28, unpair 0x45, on 0x10, off 0x11, dim 0x21
//   (args: the cold and the warm channel, 0-255 each).
// A lamp's exact variant is unknown beforehand: pairing tries one, "Try next variant" the next.
// NOT verified against a lamp (no captures were used); when no variant pairs, Detect clones the
// lamp's own remote over BLE (its adverts learned raw and replayed, the counting byte advanced),
// which needs no knowledge of the format. Portable, unit-tested (esp32/tests/test_lightremote.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lr_model.h"

namespace gw {
namespace lr {
namespace bl {

struct Variant {
  const char* name;      // "lampsmart_v1"
  const char* label;     // "LampSmart Pro v1"
  uint8_t adType;        // 0x03 (UUID list) or 0xFF (manufacturer data)
  uint8_t hdr[2];
  uint8_t prefix;
  uint16_t crcInit;
  uint8_t whiteMix;
};
static const int N_VARIANTS = 6;
const Variant* variant(int i);           // nullptr past the end
int parseVariant(const char* name);      // -1 if unknown

enum Cmd : uint8_t { C_ON = 0x10, C_OFF = 0x11, C_DIM = 0x21, C_PAIR = 0x28, C_UNPAIR = 0x45 };

struct Frame {
  uint8_t variant;
  uint32_t id;           // the remote id the lamp is paired with
  uint8_t group;         // 0 = all, 1-4
  uint8_t cmd;
  uint8_t arg[3];
  uint8_t seq;
  uint16_t seed;
};
static const size_t ADV_LEN = 22;        // the advertisement data built
// The advertisement data (flags + the AD structure) of f: ADV_LEN bytes, 0 if cap is short.
size_t build(const Frame& f, uint8_t* adv, size_t cap);
// An advertisement as a frame of any variant (header, prefix and CRC must fit). False otherwise.
bool parse(const uint8_t* adv, size_t n, Frame* f);
// The whitening (its own inverse): n bytes in place, the LFSR started from seed7 (1-127).
void whiten(uint8_t* p, size_t n, uint8_t seed7);
uint16_t crcCcitt(const uint8_t* p, size_t n, uint16_t init);

// A light op as a frame's command and args: dim from the brightness and the colour temperature
// (mired) the light will have. False for an op the family has no command for.
bool frameFor(uint8_t op, int value, const Light& cur, Frame* f);
// A heard frame as up to two keys (dim: the brightness and the colour temperature; a dim to a
// faint warm glow: night). Returns how many.
size_t keysOf(const Frame& f, Key out[2]);
// The two channels for a brightness (0-100) and a colour temperature (mired) and back.
void channels(int bright, int mired, uint8_t* cold, uint8_t* warm);
void fromChannels(uint8_t cold, uint8_t warm, int* bright, int* mired);

}  // namespace bl
}  // namespace lr
}  // namespace gw
