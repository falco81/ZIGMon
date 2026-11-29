// ZIGMon ESP32 Gateway - a learn list row's identification as JSON (1.1.1, PROTOCOL.md 11.8):
// shared by blepresence's Find nearby and blesense's Find sensors. ble_ident.h does the work.
#pragma once

#include <ArduinoJson.h>
#include <stdio.h>

#include "ble_ident.h"

namespace gw {
namespace bleid {

// title, what, info, maker | company_id, category, addr, rotating, tx, appearance, services, ble_name
inline void toJson(JsonObject o, const Ident& id) {
  char t[48];
  title(id, t, sizeof t);
  o["title"] = t;
  if (id.what[0]) o["what"] = id.what;
  if (id.detail[0]) o["info"] = id.detail;
  int32_t raw = -1;
  const char* m = maker(id, &raw);
  if (m) o["maker"] = m;
  if (raw >= 0) {
    char c[12];
    snprintf(c, sizeof c, "0x%04X", (unsigned)(raw & 0xFFFF));
    o["company_id"] = c;
  }
  if (id.kind) o["ident"] = kindName(id.kind);
  o["category"] = catName(id.cat);
  o["addr"] = addrKindName(id.addr);
  o["rotating"] = id.addr == ADDR_RPA;
  if (id.flags & F_TX) o["tx"] = id.tx;
  if (id.flags & F_APPEARANCE) {
    const char* a = appearanceName(id.appearance);
    if (a) o["appearance"] = a;
  }
  if (id.nSvc) {
    JsonArray s = o["services"].to<JsonArray>();
    for (uint8_t i = 0; i < id.nSvc; i++) {
      const char* n = serviceName(id.svc[i]);
      if (n) { s.add(n); continue; }
      char u[12];
      snprintf(u, sizeof u, "0x%04X", (unsigned)id.svc[i]);
      s.add(u);
    }
  }
  if (id.name[0]) o["ble_name"] = id.name;
}

}  // namespace bleid
}  // namespace gw
