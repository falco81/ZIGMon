// ZIGMon ESP32 Gateway - (sdcard 1.1.0) the microSD card's file manager: the System page's microSD card section and
// ZIGMon's (PROTOCOL.md 29). Any path on the card (sdlogic::fmClean: no "..", length limits), folders browsed, files
// uploaded in raw pieces of up to 16 KB (to "<name>.part", renamed when the last piece came: a broken upload never
// leaves half a file under its name, and one can go on from where the card has it), downloaded in pieces (the web page:
// the streamed download of core_download.h, "what": "sdcard"; ZIGMon: read {path, offset, length}), renamed or moved,
// deleted (a folder: empty, or everything in it when asked), new folders; the card's partitions, label and the
// format with its progress (sdcard::info).
//
// Every call runs WITHOUT the gateway lock (the card is slow; the card's own lock and its Hold keep it mounted). The
// card is leased (sdcard::lease): mounted while the file manager is used, also with the audio module off.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "core_https.h"
#include "esp_http_server.h"

namespace gw {
namespace sdfm {

// sub: "" (GET: the card), "/list", "/mkdir", "/rename", "/delete", "/format", "/read", "/pick" (POST). who: "the
// web UI" or "ZIGMon" (the log). False: not one of them (404).
bool route(const char* sub, bool post, JsonObjectConst in, const char* who, https::Response& r);
// POST .../upload?path=<url-encoded>&offset=N&total=T[&replace=1] with the raw bytes of one piece
void upload(httpd_req_t* req, const uint8_t* data, size_t n, const char* who, https::Response& r);

}  // namespace sdfm
}  // namespace gw
