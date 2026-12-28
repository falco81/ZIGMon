// (Pico) The Bluetooth remote's GATT database on the Pico 2 W (esp32/pico/ZigmonPico/src/zgw_hid_db.h): built with the
// module's real layout (mod_blehid.cpp's SetupJob: the keyboard and consumer-control input reports, the keyboard's output
// report, the boot keyboard in and out), its size counted, and - when BTstack's sources are given (WITH_BTSTACK: the
// att_db_util.c arduino-pico compiles into its Bluetooth library) - built again with BTstack's own code, which must come
// out exactly that size and inside MAX_ATT_DB_SIZE, every value with its handle.
#include <stdio.h>
#include <string.h>

#include "../pico/ZigmonPico/src/zgw_hid_db.h"
#include "../ZigmonGateway/hid_report.h"

#ifdef WITH_BTSTACK
extern "C" {
#include "btstack_config.h"
#include "ble/att_db.h"
#include "ble/att_db_util.h"
void btstack_crypto_aes128_cmac_generator(btstack_crypto_aes128_cmac_t*, const uint8_t*, uint16_t, uint8_t (*)(uint16_t), uint8_t*,
                                          void (*)(void*), void*) {}   // (the database hash: not asked here)
}
#endif

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#ifdef WITH_BTSTACK
struct Real {
  int values = 0, handlesOk = 0;
  uint8_t refs[8][2];
  void addService(uint16_t u) { att_db_util_add_service_uuid16(u); }
  uint16_t addChar(zgwhid::Value, uint8_t, uint16_t uuid, uint16_t props, uint8_t rd, uint8_t wr, const uint8_t* d, uint16_t n) {
    uint16_t h = att_db_util_add_characteristic_uuid16(uuid, props, rd, wr, (uint8_t*)d, n);
    values++;
    handlesOk += h != 0;
    return h;
  }
  void addDesc(uint16_t uuid, uint16_t props, uint8_t rd, uint8_t slot, uint8_t id, uint8_t type) {
    refs[slot][0] = id;
    refs[slot][1] = type;
    att_db_util_add_descriptor_uuid16(uuid, props, rd, 0, refs[slot], 2);
  }
};
#endif

int main() {
  printf("Pico 2 W: the Bluetooth remote's GATT database\n");
  zgwhid::Layout l = zgwhid::moduleLayout(gw::hid::REPORT_KEYBOARD, gw::hid::REPORT_CONSUMER);
  uint32_t n = zgwhid::dbSize(l);
  printf("  its size: %u of %u bytes\n", (unsigned)n, (unsigned)zgwhid::DB_MAX);
  CHECK(n == 409);
  CHECK(n <= zgwhid::DB_MAX);
  // what would no longer fit is said, not built: four more input reports exceed it
  zgwhid::Layout big = l;
  big.nIn = 4;
  big.inIds[2] = 3;
  big.inIds[3] = 4;
  big.nOut = 4;
  CHECK(zgwhid::dbSize(big) > n);
#ifdef WITH_BTSTACK
  CHECK(MAX_ATT_DB_SIZE == zgwhid::DB_MAX);
  att_db_util_init();
  Real r;
  zgwhid::build(r, l);
  printf("  BTstack's att_db_util: %u bytes, %d of %d values with a handle\n", (unsigned)att_db_util_get_size(), r.handlesOk, r.values);
  CHECK(att_db_util_get_size() == n);
  CHECK(r.handlesOk == r.values && r.values == 14);
  // and one too big: BTstack drops what does not fit, silently - which is why the size is checked first
  att_db_util_init();
  Real r2;
  for (int k = 0; k < 3; k++) zgwhid::build(r2, l);
  CHECK(att_db_util_get_size() < 3 * n);
#else
  printf("  (BTstack's sources not given: the counted size only)\n");
#endif
  printf("Pico HID database: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
