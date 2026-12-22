// ZIGMon ESP32 Gateway - (1.8.0) the `tiradio` module: the SMLIGHT SLZB-06U's TI CC2652P as the gateway's Zigbee radio -
// a Z-Stack coordinator whose UART is bridged to TCP 6638 (Zigbee2MQTT "adapter: zstack", ZHA "zigate/znp"), or a
// standalone Z-Stack router (it joins a network by itself) - and the images that make it one: pinned in the signed
// firmware.json ("radio_ti", fetched from GitHub with their SHA-256 checked), uploaded on its page (.bin or .hex), always
// over the chip's ROM bootloader, which no image is allowed to disable (core_ti.h). Off by default; while it is off the
// radio stays held in reset. Built only on the SLZB-06U profile (GW_WITH_TI).
#pragma once

#include "core_board.h"
#include "core_module.h"

#include <ArduinoJson.h>

#if GW_WITH_TI
namespace gw {

Module* tiradioModule();
// GET /zigmon/v1/ti-radio and the page's "mode": the modes, what runs, the chip, the bridge, the pinned images.
void tiradioModeJson(JsonObject o);
// POST /zigmon/v1/ti-radio {mode, source: github|upload|none, variant?, confirm}: the HTTP status, err.
int tiradioModeSet(JsonObjectConst in, JsonObject out, String& err, const char* who);
// The image a GitHub install put on the radio, recorded for the page (with the gateway lock held).
void tiradioRecordSent(int mode, const char* product, const char* version, const char* file, const char* variant, const char* label,
                       const char* sha256);
int tiradioReset(String& err);

}  // namespace gw
#endif
