// ZIGMon ESP32 Gateway - an EUI64 in one form (PROTOCOL.md 21; portable, unit-tested natively).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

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

// (1.5.4) one device of ZIGMon's list: its EUI64 (both forms), its NWK short address when ZIGMon sent it (Zigbee2MQTT's
// network_address; NO_NWK when not), its type, its name
static const size_t ENTRY_NAME = 40;   // bytes, with the terminator
static const uint16_t NO_NWK = 0xFFFF;
enum Type : uint8_t { T_UNKNOWN = 0, T_COORDINATOR, T_ROUTER, T_END };
struct Entry {
  char eui[17];
  uint64_t ieee;
  uint16_t nwk;
  uint8_t type;
  char name[ENTRY_NAME];
};

// "00158D0001A2B3C4" -> its value
inline uint64_t euiValue(const char k[17]) {
  uint64_t v = 0;
  for (int i = 0; i < 16 && k[i]; i++) v = v << 4 | (uint64_t)(k[i] <= '9' ? k[i] - '0' : k[i] - 'A' + 10);
  return v;
}
inline uint8_t typeOf(const char* t) {
  if (!t) return T_UNKNOWN;
  if (!strcmp(t, "coordinator")) return T_COORDINATOR;
  if (!strcmp(t, "router")) return T_ROUTER;
  if (!strcmp(t, "end")) return T_END;
  return T_UNKNOWN;
}
inline const char* typeName(uint8_t t) {
  return t == T_COORDINATOR ? "coordinator" : t == T_ROUTER ? "router" : t == T_END ? "end device" : "";
}
inline const Entry* findIeee(const Entry* e, size_t n, uint64_t ieee) {
  if (!ieee) return nullptr;
  for (size_t i = 0; i < n; i++)
    if (e[i].ieee == ieee) return &e[i];
  return nullptr;
}
// by the short address: only when exactly one entry has it (a stale duplicate in ZIGMon's list names nothing)
inline const Entry* findNwk(const Entry* e, size_t n, uint16_t nwk) {
  if (nwk == NO_NWK || nwk >= 0xFFF8) return nullptr;
  const Entry* hit = nullptr;
  for (size_t i = 0; i < n; i++)
    if (e[i].nwk == nwk) {
      if (hit) return nullptr;
      hit = &e[i];
    }
  return hit;
}

}  // namespace zbnames
}  // namespace gw
