// (Pico) The Bluetooth remote's GATT database, in one place: the layout (which services, characteristics and
// descriptors, in which order) and its exact size in BTstack's format. nimble_btstack.cpp builds it with BTstack's
// att_db_util through this same function; its size is computed through it first with a counting builder, and the
// database is not built (the module reports why) when it would not fit. esp32/tests/test_pico_hiddb.cpp builds it
// with the module's real layout, counted and with BTstack's own att_db_util.c, and checks they agree and fit.
//
// BTstack's format (att_db_util.c): one version byte, then per attribute 2 (size) + 2 (flags) + 2 (handle) + 2 (16-bit
// UUID) + its value; a characteristic is its declaration (value: properties, handle, UUID = 5 bytes) and its value, and
// a CCCD (2 bytes) after a value that notifies or indicates; the database ends with two zero bytes. The storage is
// arduino-pico's MAX_ATT_DB_SIZE (512 bytes, in its precompiled BTstack: it cannot be raised from the sketch).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace zgwhid {

const uint16_t DB_MAX = 512;   // arduino-pico's btstack_config.h MAX_ATT_DB_SIZE

// what the module asks for (mod_blehid.cpp SetupJob: the keyboard and consumer-control input reports, the keyboard's
// output report, the boot keyboard's input and output)
struct Layout {
  uint8_t inIds[4];
  uint8_t nIn;
  uint8_t outIds[4];
  uint8_t nOut;
  bool bootIn, bootOut;
};

// the attribute properties and permissions as BTstack numbers them (att_db.h), so this header needs no BTstack
enum : uint16_t { P_READ = 0x02, P_WRITE_NR = 0x04, P_WRITE = 0x08, P_NOTIFY = 0x10, P_DYNAMIC = 0x100 };
enum : uint8_t { S_NONE = 0, S_ENC = 1 };

// what one char/descriptor is, for the builder: a dynamic value (served by the module's characteristic), or a fixed one
enum Value : uint8_t {
  V_NAME, V_APPEARANCE, V_MAKER, V_PNP, V_BATTERY, V_INFO, V_MAP, V_CONTROL, V_MODE, V_IN, V_OUT, V_BOOT_IN, V_BOOT_OUT, V_REF
};

// B: addService(uuid16); addChar(Value, index, uuid16, props, readPerm, writePerm, fixedData, fixedLen) -> value handle
// (0 = no room); addDesc(uuid16, props, readPerm, fixedData, fixedLen)
template <class B>
void build(B& b, const Layout& l) {
  static const uint8_t kAppearance[2] = {0xC1, 0x03};   // 0x03C1 keyboard
  const uint16_t R = P_READ, N = P_NOTIFY, W = P_WRITE, WN = P_WRITE_NR, D = P_DYNAMIC;
  b.addService(0x1800);
  b.addChar(V_NAME, 0, 0x2A00, R | D, S_NONE, S_NONE, nullptr, 0);
  b.addChar(V_APPEARANCE, 0, 0x2A01, R, S_NONE, S_NONE, kAppearance, 2);
  b.addService(0x180A);
  b.addChar(V_MAKER, 0, 0x2A29, R | D, S_NONE, S_NONE, nullptr, 0);
  b.addChar(V_PNP, 0, 0x2A50, R | D, S_NONE, S_NONE, nullptr, 0);
  b.addService(0x180F);
  b.addChar(V_BATTERY, 0, 0x2A19, R | N | D, S_NONE, S_NONE, nullptr, 0);
  b.addService(0x1812);
  b.addChar(V_INFO, 0, 0x2A4A, R | D, S_ENC, S_NONE, nullptr, 0);
  b.addChar(V_MAP, 0, 0x2A4B, R | D, S_ENC, S_NONE, nullptr, 0);
  b.addChar(V_CONTROL, 0, 0x2A4C, WN | D, S_ENC, S_ENC, nullptr, 0);
  b.addChar(V_MODE, 0, 0x2A4E, R | WN | D, S_ENC, S_ENC, nullptr, 0);
  for (uint8_t i = 0; i < l.nIn; i++) {
    b.addChar(V_IN, i, 0x2A4D, R | N | D, S_ENC, S_ENC, nullptr, 0);
    b.addDesc(0x2908, R, S_ENC, i, l.inIds[i], 1);   // Report Reference: {id, input}
  }
  for (uint8_t i = 0; i < l.nOut; i++) {
    b.addChar(V_OUT, i, 0x2A4D, R | W | WN | D, S_ENC, S_ENC, nullptr, 0);
    b.addDesc(0x2908, R, S_ENC, (uint8_t)(l.nIn + i), l.outIds[i], 2);   // {id, output}
  }
  if (l.bootIn) b.addChar(V_BOOT_IN, 0, 0x2A22, R | N | D, S_ENC, S_ENC, nullptr, 0);
  if (l.bootOut) b.addChar(V_BOOT_OUT, 0, 0x2A32, R | W | WN | D, S_ENC, S_ENC, nullptr, 0);
}

// the size build() makes, byte for byte as att_db_util stores it (the version byte and the end tag included)
struct Counter {
  uint32_t bytes = 1;   // the version byte
  void addService(uint16_t) { bytes += 8 + 2; }
  uint16_t addChar(Value, uint8_t, uint16_t, uint16_t props, uint8_t, uint8_t, const uint8_t*, uint16_t len) {
    bytes += 8 + 5;                          // the declaration
    bytes += 8 + len;                        // the value
    if (props & P_NOTIFY) bytes += 8 + 2;    // its CCCD
    return 1;
  }
  void addDesc(uint16_t, uint16_t, uint8_t, uint8_t, uint8_t, uint8_t) { bytes += 8 + 2; }   // a Report Reference
  uint32_t total() const { return bytes + 2; }   // the end tag
};

inline uint32_t dbSize(const Layout& l) {
  Counter c;
  build(c, l);
  return c.total();
}

// the module's layout (mod_blehid.cpp: REPORT_KEYBOARD 1 and REPORT_CONSUMER 2 in; the keyboard's LEDs out; boot both)
inline Layout moduleLayout(uint8_t kbId, uint8_t consId) {
  Layout l{};
  l.inIds[0] = kbId;
  l.inIds[1] = consId;
  l.nIn = 2;
  l.outIds[0] = kbId;
  l.nOut = 1;
  l.bootIn = l.bootOut = true;
  return l;
}

}  // namespace zgwhid
