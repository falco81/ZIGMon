// ZIGMon ESP32 Gateway - (1.5.4) which EFR32 radio submodules cannot run together (portable, unit-tested natively).
//
// The submodules share one receiver in turns (ZIGMon radio's schedule: BLE, GFSK, 802.15.4). Most share it well: the
// spectrum's sweeps are short, the range test only borrows it while a test runs. Two kinds of listening do not: the
// Zigbee monitor and Green Power need the 802.15.4 receiver nearly all the time (a Green Power switch sends each press a
// few times within milliseconds - missed while the radio is on Bluetooth, the press is lost), and Bluetooth long range
// doubles the Bluetooth turn (each advertising channel on the coded PHY as well). Together, the Zigbee channel got well
// under half of the time. So they exclude each other: the one switched on second is refused, and when both are on
// (switched on before this rule) Bluetooth long range waits while the 802.15.4 listeners run.
#pragma once

#include <stddef.h>
#include <string.h>

namespace gw {
namespace radioclash {

struct Pair {
  const char* a;
  const char* b;
};
static const Pair PAIRS[] = {{"blelr", "zbmon"}, {"blelr", "gpower"}};
static const size_t NPAIRS = sizeof PAIRS / sizeof PAIRS[0];

// the first module that clashes with `id` and is on (isOn(other)), nullptr none
inline const char* with(const char* id, bool (*isOn)(const char*)) {
  if (!id || !isOn) return nullptr;
  for (size_t i = 0; i < NPAIRS; i++) {
    const char* other = !strcmp(PAIRS[i].a, id) ? PAIRS[i].b : !strcmp(PAIRS[i].b, id) ? PAIRS[i].a : nullptr;
    if (other && isOn(other)) return other;
  }
  return nullptr;
}

// whether `id` waits for another one (both on): Bluetooth long range gives way to the 802.15.4 listeners
inline bool yields(const char* id, bool (*isOn)(const char*)) { return id && !strcmp(id, "blelr") && with(id, isOn); }

}  // namespace radioclash
}  // namespace gw
