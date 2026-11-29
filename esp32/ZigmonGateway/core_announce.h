// ZIGMon ESP32 Gateway - "Tell ZIGMon when my address changes" (PROTOCOL.md 15): opt-in, off by default.
//
// The gateway otherwise never opens a connection to ZIGMon - ZIGMon always asks it - so a gateway in a
// VLAN of its own needs no rule towards ZIGMon. With this on, it sends a signed notice to ZIGMon's address
// (set on its ZIGMon page) on boot and whenever its address changes; that needs the gateway to reach ZIGMon
// (HTTPS, 443 by default). Without it ZIGMon finds the gateway by itself (its name over mDNS) or is told by
// hand (Change address...). ZIGMon takes the address only after the certificate and a signed hello check.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "esp_http_server.h"

namespace gw {
namespace announce {

void begin();                       // the setting from NVS (namespace "zgw_ann")
void loop();                        // the address now; a notice to the network worker when one is due
bool enabled();
// The address of a correctly signed ZIGMon request (its peer): suggested as ZIGMon's address. RAM only.
void noteZigmon(httpd_req_t* req);
// Sets the opt-in and ZIGMon's address (validated; on needs an address). Saved in NVS.
bool set(bool on, const char* url, String& err);
void kick();                        // send it again now ("Send now")
void json(JsonObject o);            // {"on","url","suggest","state":{...}} for the web UI

}  // namespace announce
}  // namespace gw
