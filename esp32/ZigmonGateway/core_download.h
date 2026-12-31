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

// (1.3.0) A download a module provides (the Wi-Fi sniffer's pcap: "what":"wifipcap"), offered and served as the
// others. open() with the gateway lock: the file's name and length, or false with err (409); read() from the
// HTTPS task without the lock; close() once it was sent, broken off, or its link expired unused.
struct Source {
  const char* what;
  bool password;        // the admin password asked again
  const char* mime;
  bool (*open)(char* name, size_t cap, uint32_t* len, String& err);
  size_t (*read)(uint32_t off, uint8_t* buf, size_t n);
  void (*close)();
};
bool addSource(const Source* s);   // at most 4
// (sdcard 1.1.0) The source's offer that was never fetched (the browser never asked for its link) let go - its close()
// runs - so the next pick does not find the file still open. False when none, or while a download streams.
bool dropUnfetched(const Source* s);

}  // namespace download
}  // namespace gw
