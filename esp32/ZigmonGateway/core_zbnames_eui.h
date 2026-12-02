// ZIGMon ESP32 Gateway - an EUI64 in one form (PROTOCOL.md 21; portable, unit-tested natively).
#pragma once

#include <stddef.h>

namespace gw {
namespace zbnames {

// "0x00158d0001a2b3c4", "00:15:8D:00:01:A2:B3:C4", "00158D0001A2B3C4" -> "00158D0001A2B3C4" (16 upper-case hex digits);
// false for anything else. Portable (unit-tested).
inline bool normEui(const char* in, char out[17]) {
  if (!in) return false;
  if (in[0] == '0' && (in[1] == 'x' || in[1] == 'X')) in += 2;
  size_t n = 0;
  for (const char* p = in; *p; p++) {
    char c = *p;
    if (c == ':' || c == '-') continue;
    if (c >= 'a' && c <= 'f') c = (char)(c - 32);
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return false;
    if (n >= 16) return false;
    out[n++] = c;
  }
  out[n] = 0;
  return n == 16;
}

}  // namespace zbnames
}  // namespace gw
