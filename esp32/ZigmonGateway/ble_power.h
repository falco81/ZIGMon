// ZIGMon ESP32 Gateway - (1.15.8) the Bluetooth (BLE) TX power steps the ESP32's controller has (dBm), the strongest by
// default: drawers are often behind wood. Plain C++ (esp32/tests: testBleTxSteps).
#pragma once
#include <stdint.h>

namespace gw {
namespace ble {

constexpr int8_t TX_STEPS[] = {-12, -9, -6, -3, 0, 3, 6, 9};   // ESP_PWR_LVL_N12 ... ESP_PWR_LVL_P9
constexpr int8_t TX_MAX = 9;
inline bool txStepOk(int v) {
  for (int8_t s : TX_STEPS)
    if (s == v) return true;
  return false;
}

}  // namespace ble
}  // namespace gw
