// ZIGMon ESP32 Gateway - 1-Wire and the DS18B20 (firmware 1.3, the `onewire` module). Portable,
// unit-tested in esp32/tests/test_generic.cpp.
//
// From Maxim's public documents: the DS18B20 datasheet (the scratchpad, the conversion times, the
// resolution bits, the temperature table) and application notes 27 (the CRC-8, x^8 + x^5 + x^4 + 1)
// and 187 (the ROM search). The bit timing is the line's (mod_onewire.cpp); everything above it goes
// through drv::OneWireBus, so the search and the conversions run against a simulated bus in the tests.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace drv {

class OneWireBus {
 public:
  virtual ~OneWireBus() {}
  virtual bool reset() = 0;                 // true when a device answers with a presence pulse
  virtual void writeBit(bool b) = 0;
  virtual bool readBit() = 0;
  void writeByte(uint8_t v);
  uint8_t readByte();
};

// Dallas/Maxim CRC-8 (AN27): 0 over a ROM code or a scratchpad that is intact.
uint8_t crc8Maxim(const uint8_t* data, size_t n);

// The ROM search (AN187): every device's 8-byte ROM code (family, serial, CRC) on the bus, at most max;
// codes with a bad CRC are left out. Returns how many.
size_t searchRoms(OneWireBus& bus, uint8_t (*out)[8], size_t max);

// "28-0000a1b2c3d4" style text (family-serial, as Linux's w1 names them) and back. out[20].
void romText(const uint8_t rom[8], char out[20]);
bool parseRom(const char* s, uint8_t rom[8]);   // the text above, or 16 hex digits; checks the CRC

// ---- DS18B20 (family 0x28; also 0x22 DS1822, 0x3B DS1825) ---------------------------------------------
bool isDs18b20(uint8_t family);
// 9-12 bits: the scratchpad's configuration byte, and the conversion time (93.75 ms per bit above 9)
uint8_t resolutionConfig(uint8_t bits);
uint32_t conversionMs(uint8_t bits);
// The scratchpad's two temperature bytes as °C at that resolution (the undefined low bits ignored).
float ds18b20Temp(uint8_t lsb, uint8_t msb, uint8_t bits);
// The power-on value (85 °C) and a sensor that is not there (0xFFFF) are not readings.
bool ds18b20Plausible(uint8_t lsb, uint8_t msb);

// Commands
static const uint8_t OW_SKIP_ROM = 0xCC, OW_MATCH_ROM = 0x55, OW_SEARCH_ROM = 0xF0;
static const uint8_t DS_CONVERT = 0x44, DS_READ_SCRATCH = 0xBE, DS_WRITE_SCRATCH = 0x4E;

// Select one device (MATCH ROM), or all (SKIP ROM) with rom == nullptr. False when nobody answers the reset.
bool select(OneWireBus& bus, const uint8_t* rom);
// The 9 scratchpad bytes of one device, CRC checked.
bool readScratchpad(OneWireBus& bus, const uint8_t rom[8], uint8_t sp[9]);
// Writes the resolution (TH, TL kept as 0x4B, 0x46) to one device.
bool writeResolution(OneWireBus& bus, const uint8_t rom[8], uint8_t bits);

}  // namespace drv
}  // namespace gw
