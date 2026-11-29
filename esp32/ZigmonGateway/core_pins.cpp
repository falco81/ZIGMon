// ZIGMon ESP32 Gateway - the pin registry (see core_pins.h). Portable.
#include "core_pins.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace pins {

namespace {
struct Slot {
  const char* owner;   // nullptr = free slot
  Claim c;
};
Slot g_slots[MAX_CLAIMS];
}  // namespace

void clear(const char* owner) {
  if (!owner) return;
  for (auto& s : g_slots)
    if (s.owner && strcmp(s.owner, owner) == 0) s.owner = nullptr;
}

void reset() {
  for (auto& s : g_slots) s.owner = nullptr;
}

bool set(const char* owner, const Claim* claims, size_t n) {
  if (!owner) return false;
  clear(owner);
  bool all = true;
  for (size_t i = 0; i < n; i++) {
    if (claims[i].pin < 0) continue;
    bool put = false;
    for (auto& s : g_slots)
      if (!s.owner) {
        s.owner = owner;
        s.c = claims[i];
        put = true;
        break;
      }
    all = all && put;
  }
  return all;
}

const char* ownerOf(int pin, const char* except, const char** role) {
  if (pin < 0) return nullptr;
  for (const auto& s : g_slots) {
    if (!s.owner || s.c.pin != pin) continue;
    if (except && strcmp(except, s.owner) == 0) continue;
    if (role) *role = s.c.role;
    return s.owner;
  }
  return nullptr;
}

const char* problemFor(int pin, bool input, const char* owner, led::Target t, char* buf, size_t cap,
                       const char* busRole) {
  if (pin == -1) return nullptr;
  const char* why = nullptr;
  // A receiver may use the classic ESP32's input-only GPIOs (34-39); everything else follows
  // the output rules.
  if (!(input && t == led::T_ESP32 && pin >= 34 && pin <= 39)) why = led::pinProblem(pin, t, -1);
  if (why) {
    snprintf(buf, cap, "GPIO %d: %s", pin, why);
    return buf;
  }
  const char* role = nullptr;
  const char* other = nullptr;
  for (const auto& s : g_slots) {
    if (!s.owner || s.c.pin != pin || (owner && strcmp(owner, s.owner) == 0)) continue;
    if (busRole && s.c.shared && s.c.role && strcmp(s.c.role, busRole) == 0) continue;   // the same bus line
    other = s.owner;
    role = s.c.role;
    break;
  }
  if (other) {
    snprintf(buf, cap, "GPIO %d is used by %s%s%s%s", pin, other, role ? " (" : "", role ? role : "", role ? ")" : "");
    return buf;
  }
  return nullptr;
}

const char* problem(int pin, bool input, const char* owner, char* buf, size_t cap, const char* busRole) {
  return problemFor(pin, input, owner, led::buildTarget(), buf, cap, busRole);
}

size_t count() {
  size_t n = 0;
  for (const auto& s : g_slots) n += s.owner ? 1 : 0;
  return n;
}

bool at(size_t i, int* pin, const char** owner, const char** role) {
  for (const auto& s : g_slots) {
    if (!s.owner) continue;
    if (i-- == 0) {
      if (pin) *pin = s.c.pin;
      if (owner) *owner = s.owner;
      if (role) *role = s.c.role;
      return true;
    }
  }
  return false;
}

const char* duplicate(const int8_t* p, const char* const* roles, size_t n, char* buf, size_t cap) {
  for (size_t i = 0; i < n; i++) {
    if (p[i] < 0) continue;
    for (size_t k = i + 1; k < n; k++)
      if (p[k] == p[i]) {
        snprintf(buf, cap, "%s and %s: the same GPIO %d", roles[i], roles[k], p[i]);
        return buf;
      }
  }
  return nullptr;
}

}  // namespace pins
}  // namespace gw
