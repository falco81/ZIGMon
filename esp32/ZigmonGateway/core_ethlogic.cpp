// ZIGMon ESP32 Gateway - Ethernet's settings and the network priority (see core_ethlogic.h). Portable.
#include "core_ethlogic.h"

#include <string.h>

namespace gw {
namespace eth {

static const char* const kNames[N_PRIORITIES] = {"wifi", "eth_first", "eth_only"};

const char* priorityName(uint8_t p) { return p < N_PRIORITIES ? kNames[p] : kNames[0]; }

bool parsePriority(const char* s, uint8_t* out) {
  for (uint8_t i = 0; s && i < N_PRIORITIES; i++)
    if (strcmp(s, kNames[i]) == 0) {
      *out = i;
      return true;
    }
  return false;
}

Config defaults(uint8_t priority) {
  Config c;
  memset(&c, 0, sizeof c);
  c.priority = priority < N_PRIORITIES ? priority : (uint8_t)P_WIFI;
  c.dhcp = true;
  return c;
}

bool same(const Config& a, const Config& b) {
  netcfg::AddrSettings x, y;
  memset(&x, 0, sizeof x);
  memset(&y, 0, sizeof y);
  x.dhcp = a.dhcp; memcpy(x.ip, a.ip, 4); memcpy(x.mask, a.mask, 4); memcpy(x.gw, a.gw, 4);
  x.dnsManual = a.dnsManual; memcpy(x.dns1, a.dns1, 4); memcpy(x.dns2, a.dns2, 4);
  y.dhcp = b.dhcp; memcpy(y.ip, b.ip, 4); memcpy(y.mask, b.mask, 4); memcpy(y.gw, b.gw, 4);
  y.dnsManual = b.dnsManual; memcpy(y.dns1, b.dns1, 4); memcpy(y.dns2, b.dns2, 4);
  return a.priority == b.priority && netcfg::sameAddr(x, y);
}

const char* validate(const char* priority, const netcfg::AddrInput& addr, Config& out) {
  Config c;
  memset(&c, 0, sizeof c);
  if (!parsePriority(priority, &c.priority)) return "priority: wifi, eth_first or eth_only";
  netcfg::AddrSettings a;
  const char* e = netcfg::validateAddr(addr, a);
  if (e) return e;
  c.dhcp = a.dhcp;
  memcpy(c.ip, a.ip, 4);
  memcpy(c.mask, a.mask, 4);
  memcpy(c.gw, a.gw, 4);
  c.dnsManual = a.dnsManual;
  memcpy(c.dns1, a.dns1, 4);
  memcpy(c.dns2, a.dns2, 4);
  out = c;
  return nullptr;
}

void Chooser::reset(uint8_t priority, uint32_t nowS) {
  priority_ = priority < N_PRIORITIES ? priority : (uint8_t)P_WIFI;
  // Ethernet first: it gets FALLBACK_S to come up before Wi-Fi is tried.
  wifiWanted_ = priority_ == P_WIFI;
  lastUp_ = false;
  since_ = nowS;
}

void Chooser::tick(uint32_t nowS, bool ethUp) {
  if (priority_ == P_WIFI) { wifiWanted_ = true; return; }
  if (priority_ == P_ETH_ONLY) { wifiWanted_ = false; return; }
  if (ethUp != lastUp_) {
    lastUp_ = ethUp;
    since_ = nowS;
  }
  uint32_t el = nowS - since_;
  if (ethUp && el >= RETURN_S) wifiWanted_ = false;
  else if (!ethUp && el >= FALLBACK_S) wifiWanted_ = true;
}

}  // namespace eth
}  // namespace gw
