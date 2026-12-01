// Stub: NimBLE's bond store (host/ble_store.h), the part mod_blehid.cpp reads - a peer's security
// material, its IRK among it (phones for BLE presence). Mirrors NimBLE-Arduino 1.4 / 2.x.
#pragma once
#include <NimBLEDevice.h>
#include <stdint.h>

struct ble_store_key_sec {
  ble_addr_t peer_addr;
  uint8_t idx;
};
struct ble_store_value_sec {
  ble_addr_t peer_addr;
  uint16_t bond_count;
  uint8_t key_size;
  uint16_t ediv;
  uint64_t rand_num;
  uint8_t ltk[16];
  uint8_t ltk_present : 1;
  uint8_t irk[16];
  uint8_t irk_present : 1;
  uint8_t csrk[16];
  uint8_t csrk_present : 1;
  uint32_t sign_counter;
  unsigned authenticated : 1;
  uint8_t sc : 1;
};
int ble_store_read_peer_sec(const struct ble_store_key_sec* key_sec, struct ble_store_value_sec* value_sec);
