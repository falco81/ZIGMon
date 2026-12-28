// (Pico) ESPmDNS.h on lwIP's mDNS responder (LWIP_MDNS_RESPONDER, up to MDNS_MAX_SERVICES services): the gateway's
// _https and _zigmon-gw services with their TXT records, the Bluetooth proxy's _esphomelib.
#include "ESPmDNS.h"

#include <string.h>

#include "lwip/apps/mdns.h"
#include "lwip/netif.h"

MDNSResponder MDNS;

namespace {
struct Svc {
  bool used;
  char name[24];
  char proto[8];
  uint16_t port;
  int8_t slot;           // lwIP's service slot, -1 = not added yet
  char txt[6][64];       // "key=value"
  uint8_t ntxt;
};
Svc g_svc[4];
char g_host[33];
netif* g_nif = nullptr;
bool g_init = false;

void txtCb(struct mdns_service* service, void* ud) {
  Svc* s = (Svc*)ud;
  for (uint8_t i = 0; i < s->ntxt; i++) mdns_resp_add_service_txtitem(service, s->txt[i], (u8_t)strlen(s->txt[i]));
}
Svc* find(const char* name, const char* proto) {
  for (auto& s : g_svc)
    if (s.used && !strcmp(s.name, name) && !strcmp(s.proto, proto)) return &s;
  return nullptr;
}
void add(Svc& s) {
  if (!g_nif) return;
  char n[32];
  snprintf(n, sizeof n, "_%s", s.name);
  s.slot = (int8_t)mdns_resp_add_service(g_nif, g_host, n, !strcmp(s.proto, "udp") ? DNSSD_PROTO_UDP : DNSSD_PROTO_TCP,
                                         s.port, txtCb, &s);
}
}  // namespace

bool MDNSResponder::begin(const char* host) {
  g_nif = netif_default;
  if (!g_nif || !host || !*host) return false;
  snprintf(g_host, sizeof g_host, "%s", host);
  if (!g_init) {
    mdns_resp_init();
    g_init = true;
  }
  mdns_resp_remove_netif(g_nif);
  if (mdns_resp_add_netif(g_nif, g_host) != ERR_OK) return false;
  for (auto& s : g_svc)
    if (s.used) add(s);
  mdns_resp_announce(g_nif);
  return true;
}
void MDNSResponder::end() {
  if (g_nif) mdns_resp_remove_netif(g_nif);
  for (auto& s : g_svc) s = Svc{};
  g_nif = nullptr;
}
bool MDNSResponder::addService(const char* service, const char* proto, uint16_t port) {
  Svc* s = find(service, proto);
  if (!s) {
    for (auto& x : g_svc) {
      if (!x.used) { s = &x; break; }
    }
  }
  if (!s) return false;
  if (s->used && s->slot >= 0 && g_nif) mdns_resp_del_service(g_nif, (u8_t)s->slot);
  *s = Svc{};
  s->used = true;
  s->slot = -1;
  snprintf(s->name, sizeof s->name, "%s", service);
  snprintf(s->proto, sizeof s->proto, "%s", proto);
  s->port = port;
  add(*s);
  return true;
}
bool MDNSResponder::addServiceTxt(const char* name, const char* proto, const char* key, const char* value) {
  Svc* s = find(name, proto);
  if (!s || s->ntxt >= 6) return false;
  snprintf(s->txt[s->ntxt++], sizeof s->txt[0], "%s=%s", key, value ? value : "");
  if (g_nif && s->slot >= 0) {   // the TXT callback runs when the service is (re)announced: announce again
    mdns_resp_del_service(g_nif, (u8_t)s->slot);
    add(*s);
    mdns_resp_announce(g_nif);
  }
  return true;
}
