// ZIGMon ESP32 Gateway - downloads from the web UI (1.3.0): a firmware image (the running app or the other
// slot's, exactly the image: its length from the headers, the appended SHA-256 with it), a partition, the
// whole flash (a backup that `esptool write-flash 0 <file>` restores), the persistent log, the core dump.
//
// Two steps, so a link alone can never fetch anything:
//   POST /api/dl {"what":"image"|"part"|"flash"|"log"|"coredump", "label":"app1", "nvs":true|false,
//                 "password":"..."}      (session + CSRF; the password for the whole flash, nvs and coredump)
//        -> {"url":"/api/dl/<token>","name":"<file name>","size":n}
//   GET  /api/dl/<token>                 (the same session's cookie) streams it once, within 60 s
// One download at a time (409 while one runs). It is streamed in 4 KB pieces read straight from the flash
// (esp_flash_read), outside the gateway lock; a whole 16 MB flash takes a minute or two over TLS, while
// the web UI's other requests wait (the HTTPS server has one task).
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "esp_http_server.h"

namespace gw {
namespace download {

// With the gateway lock (the web UI's dispatcher). slot: the session. 0 or the HTTP status, with err.
int offer(int slot, JsonObjectConst in, JsonObject out, String& err);
// GET /api/dl/<token>: answers the request itself (the session is checked here).
esp_err_t serve(httpd_req_t* req);

}  // namespace download
}  // namespace gw
