// ZIGMon ESP32 Gateway - what ZIGMon already has, kept in RAM (PROTOCOL.md 11.11; the logic is ble_known.h).
//
//  - POST /zigmon/v1/known {"devices":[{"mac","name","via","model"?,"match"?,"gw"?}]} replaces the list
//    (at most capacity() entries: 512 with PSRAM, 64 without; the body up to GW_KNOWN_BODY bytes).
//    Nothing of it is kept on the flash: a restart forgets it until ZIGMon sends it again (after hello).
//  - GET /zigmon/v1/known: what the gateway heard of those devices (their address, signal, when).
//  - The web UI's lists carry "zigmon": {...} on a row whose MAC is in the list (annotate()).
// Every function wants the gateway lock (Guard), except push(), which parses outside it and takes it to swap.
#pragma once

#include <ArduinoJson.h>

#include "ble_adv.h"
#include "ble_known.h"
#include "core_https.h"

namespace gw {
namespace known {

size_t capacity();
size_t count();

// The signed POST's body (raw bytes): parsed, then the list replaced. Answers r. Takes the lock itself.
void push(const uint8_t* body, size_t len, https::Response& r);
// GET /zigmon/v1/known
void seenGet(https::Response& r);
// Unpaired: ZIGMon's list goes.
void forget();

// o["mac"] ("AA:BB:CC:DD:EE:FF") found in the list: o["zigmon"] = {name, via, model?, match, gw?, text}.
void annotate(JsonObject o);
void annotateAll(JsonArray a);
// The same as a sentence for the CLI's lists ("Already in ZIGMon as ..."); false when mac is not in the list.
bool text(const uint8_t mac[6], char* out, size_t cap);

// (blesniff, PROTOCOL.md 23) For the Bluetooth sniffer's detectors, with the gateway lock like the rest (its
// listener's onAdvert runs with it): mac belongs to a device ZIGMon has (exact or likely); and a name that is the
// name of a device ZIGMon has heard from an address of none of them (ble_known.h nameClash) - true, that device's
// name into knownName.
bool isKnown(const uint8_t mac[6]);
bool nameClash(const char* name, const uint8_t mac[6], char* knownName, size_t cap);

// (PROTOCOL.md 23.8) The Wi-Fi sniffer's rows: o[key] (a station's "mac", an access point's "bssid") a Shelly Wi-Fi
// device's or a gateway's address as ZIGMon gave it (ble_known.h lookupWifi): o["zigmon"] = {name, via, model?, match, text}.
void annotateWifi(JsonObject o, const char* key);

// (PROTOCOL.md 23.8) What ZIGMon gave, for the sniffers' "Your devices from ZIGMon" card.
struct Summary {
  bool have;            // a list came (since the gateway started)
  uint32_t count;
  uint32_t byVia[V_COUNT];
  uint32_t ageS;        // since it came
  uint32_t heardNow;    // its devices heard over Bluetooth in the last minute
};
void summary(Summary* out);

// Every advertisement (core_blescan.cpp, on the BLE task, the lock held): a known device's packet noted.
void onAdvert(const bleadv::Advert& a, uint32_t nowMs);

}  // namespace known
}  // namespace gw
