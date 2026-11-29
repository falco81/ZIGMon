// ZIGMon ESP32 Gateway - 1-Wire and the DS18B20 (see drv_onewire.h). Portable.
#include "drv_onewire.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace drv {

void OneWireBus::writeByte(uint8_t v) {
  for (int i = 0; i < 8; i++) writeBit((v >> i) & 1);   // least significant bit first
}

uint8_t OneWireBus::readByte() {
  uint8_t v = 0;
  for (int i = 0; i < 8; i++)
    if (readBit()) v |= (uint8_t)(1u << i);
  return v;
}

uint8_t crc8Maxim(const uint8_t* data, size_t n) {
  uint8_t crc = 0;
  for (size_t i = 0; i < n; i++) {
    uint8_t b = data[i];
    for (int k = 0; k < 8; k++) {
      uint8_t mix = (crc ^ b) & 0x01;
      crc >>= 1;
      if (mix) crc ^= 0x8C;   // x^8 + x^5 + x^4 + 1, reflected
      b >>= 1;
    }
  }
  return crc;
}

size_t searchRoms(OneWireBus& bus, uint8_t (*out)[8], size_t max) {
  size_t n = 0;
  uint8_t rom[8] = {0};
  int lastDiscrepancy = 0;
  bool lastDevice = false;
  for (int guard = 0; !lastDevice && n < max && guard < 64; guard++) {
    if (!bus.reset()) return n;
    bus.writeByte(OW_SEARCH_ROM);
    int lastZero = 0;
    bool fail = false;
    for (int bit = 1; bit <= 64; bit++) {
      bool idBit = bus.readBit();
      bool cmpBit = bus.readBit();
      if (idBit && cmpBit) { fail = true; break; }   // nobody there any more
      int byteI = (bit - 1) / 8;
      uint8_t mask = (uint8_t)(1u << ((bit - 1) % 8));
      bool dir;
      if (idBit != cmpBit) {
        dir = idBit;                                  // every device has this bit
      } else {
        // a discrepancy: take the same path as before below the last one, 1 at it, 0 above it
        if (bit < lastDiscrepancy) dir = (rom[byteI] & mask) != 0;
        else dir = bit == lastDiscrepancy;
        if (!dir) lastZero = bit;
      }
      if (dir) rom[byteI] |= mask;
      else rom[byteI] &= (uint8_t)~mask;
      bus.writeBit(dir);
    }
    if (fail) return n;
    lastDiscrepancy = lastZero;
    if (lastDiscrepancy == 0) lastDevice = true;
    if (crc8Maxim(rom, 8) == 0 && rom[0] != 0) {
      bool dup = false;
      for (size_t i = 0; i < n; i++) dup = dup || memcmp(out[i], rom, 8) == 0;
      if (!dup) memcpy(out[n++], rom, 8);
    }
  }
  return n;
}

void romText(const uint8_t rom[8], char out[20]) {
  // family-serial (6 bytes, most significant first), as Linux's w1 bus names its devices
  snprintf(out, 20, "%02x-%02x%02x%02x%02x%02x%02x", rom[0], rom[6], rom[5], rom[4], rom[3], rom[2], rom[1]);
}

static int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parseRom(const char* s, uint8_t rom[8]) {
  if (!s) return false;
  size_t n = strlen(s);
  char hex[17];
  if (n == 15 && s[2] == '-') {
    // fam-serial: the CRC is made here
    uint8_t b[8];
    for (int i = 0; i < 2; i++) if (hexv(s[i]) < 0) return false;
    b[0] = (uint8_t)(hexv(s[0]) * 16 + hexv(s[1]));
    for (int i = 0; i < 6; i++) {
      int h = hexv(s[3 + 2 * i]), l = hexv(s[4 + 2 * i]);
      if (h < 0 || l < 0) return false;
      b[6 - i] = (uint8_t)(h * 16 + l);
    }
    b[7] = crc8Maxim(b, 7);
    memcpy(rom, b, 8);
    return b[0] != 0;
  }
  if (n != 16) return false;
  memcpy(hex, s, 16);
  hex[16] = 0;
  for (int i = 0; i < 8; i++) {
    int h = hexv(hex[2 * i]), l = hexv(hex[2 * i + 1]);
    if (h < 0 || l < 0) return false;
    rom[i] = (uint8_t)(h * 16 + l);
  }
  return crc8Maxim(rom, 8) == 0 && rom[0] != 0;
}

bool isDs18b20(uint8_t family) { return family == 0x28 || family == 0x22 || family == 0x3B; }

uint8_t resolutionConfig(uint8_t bits) {
  if (bits < 9) bits = 9;
  if (bits > 12) bits = 12;
  return (uint8_t)(((bits - 9) << 5) | 0x1F);
}

uint32_t conversionMs(uint8_t bits) {
  if (bits < 9) bits = 9;
  if (bits > 12) bits = 12;
  return (uint32_t)(94u << (bits - 9));   // 93.75, 187.5, 375, 750 ms
}

float ds18b20Temp(uint8_t lsb, uint8_t msb, uint8_t bits) {
  if (bits < 9) bits = 9;
  if (bits > 12) bits = 12;
  int16_t raw = (int16_t)(uint16_t)((msb << 8) | lsb);
  raw = (int16_t)(raw & ~((1 << (12 - bits)) - 1));   // the undefined low bits
  return (float)raw / 16.0f;
}

bool ds18b20Plausible(uint8_t lsb, uint8_t msb) {
  uint16_t raw = (uint16_t)((msb << 8) | lsb);
  return raw != 0x0550 && raw != 0xFFFF;
}

bool select(OneWireBus& bus, const uint8_t* rom) {
  if (!bus.reset()) return false;
  if (!rom) {
    bus.writeByte(OW_SKIP_ROM);
    return true;
  }
  bus.writeByte(OW_MATCH_ROM);
  for (int i = 0; i < 8; i++) bus.writeByte(rom[i]);
  return true;
}

bool readScratchpad(OneWireBus& bus, const uint8_t rom[8], uint8_t sp[9]) {
  if (!select(bus, rom)) return false;
  bus.writeByte(DS_READ_SCRATCH);
  for (int i = 0; i < 9; i++) sp[i] = bus.readByte();
  bool allOnes = true;
  for (int i = 0; i < 9; i++) allOnes = allOnes && sp[i] == 0xFF;
  return !allOnes && crc8Maxim(sp, 9) == 0;
}

bool writeResolution(OneWireBus& bus, const uint8_t rom[8], uint8_t bits) {
  if (!select(bus, rom)) return false;
  bus.writeByte(DS_WRITE_SCRATCH);
  bus.writeByte(0x4B);
  bus.writeByte(0x46);
  bus.writeByte(resolutionConfig(bits));
  return true;
}

}  // namespace drv
}  // namespace gw
