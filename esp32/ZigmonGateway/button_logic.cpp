// ZIGMon ESP32 Gateway - the board button's presses (see button_logic.h). Portable.
#include "button_logic.h"

namespace gw {
namespace button {

const char* pressName(uint8_t p) {
  switch (p) {
    case P_SINGLE: return "press";
    case P_DOUBLE: return "double_press";
    case P_TRIPLE: return "triple_press";
    case P_LONG: return "long_press";
    case P_HOLD_REBOOT: return "hold_10s";
    case P_HOLD_FACTORY: return "hold_20s";
    default: return "";
  }
}

uint8_t Detector::feed(uint32_t now, bool pressed) {
  // debounce: a level counts once it has held DEBOUNCE_MS
  if (pressed != raw_) {
    raw_ = pressed;
    rawSince_ = now;
  }
  bool level = down_;
  if (now - rawSince_ >= DEBOUNCE_MS) level = raw_;
  uint8_t out = P_NONE;
  if (level && !down_) {
    down_ = true;
    downAt_ = now;
  } else if (!level && down_) {
    down_ = false;
    const uint32_t held = now - downAt_;
    upAt_ = now;
    if (held >= FACTORY_MS) { clicks_ = 0; return P_HOLD_FACTORY; }
    if (held >= REBOOT_MS) { clicks_ = 0; return P_HOLD_REBOOT; }
    if (held >= LONG_MS) { clicks_ = 0; return P_LONG; }
    clicks_++;
    if (clicks_ >= 3) { clicks_ = 0; return P_TRIPLE; }
    return P_NONE;
  }
  if (!down_ && clicks_ && now - upAt_ >= GAP_MS) {
    out = clicks_ == 1 ? P_SINGLE : P_DOUBLE;
    clicks_ = 0;
  }
  return out;
}

uint32_t Detector::heldMs(uint32_t now) const { return down_ ? now - downAt_ : 0; }

uint8_t Detector::stage(uint32_t now) const {
  const uint32_t h = heldMs(now);
  if (!down_ || h < LONG_MS) return S_NONE;
  if (h >= FACTORY_MS) return S_FACTORY;
  if (h >= REBOOT_MS) return S_REBOOT;
  return S_LONG;
}

uint8_t Detector::countdown(uint32_t now) const {
  if (stage(now) != S_REBOOT) return 0;
  return (uint8_t)((FACTORY_MS - heldMs(now) + 999) / 1000);
}

}  // namespace button
}  // namespace gw
