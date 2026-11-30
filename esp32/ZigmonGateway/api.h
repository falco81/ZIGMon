// ZIGMon ESP32 Gateway - request handlers.
//   api_zigmon.cpp  /zigmon/v1/*  the signed ZIGMon API (contract section 5)
//   api_web.cpp     /api/*        the web UI's API (session cookie + CSRF)
//   api_assets.cpp  everything else: the gzipped single-page web UI
#pragma once

#include <ArduinoJson.h>

#include "core_console.h"
#include "core_https.h"
#include "core_ota.h"
#include "esp_http_server.h"

namespace gw {
namespace api {

esp_err_t zigmon(httpd_req_t* req);
esp_err_t web(httpd_req_t* req);
esp_err_t asset(httpd_req_t* req);

// Shared by both APIs: {"entity","action","args"} -> 202 {"ok":true,"job"} or 4xx.
void command(JsonObjectConst body, https::Response& r);

// The path without the query string, into buf.
void routeOf(const char* uri, char* buf, size_t cap);

// ---- (1.0.3) api_fw.cpp: firmware updates, shared by /zigmon/v1/firmware* and /api/fw* -----
// sub: "" (GET: the status), "/begin", "/finish", "/abort", "/rollback", and "/offer" (ZIGMon)
// or "/mark-valid", "/request", "/request/cancel" (the web UI). False: not a firmware route.
// Call WITHOUT the gateway lock (the flash work is slow).
bool fwRoute(const char* sub, bool post, JsonObjectConst in, ota::By by, const char* who, https::Response& r);
// POST .../chunk?offset=N with the raw bytes.
void fwChunk(httpd_req_t* req, ota::By by, const uint8_t* data, size_t len, https::Response& r);

// ---- (1.0.3) api_config.cpp: remote configuration (PROTOCOL.md 10.3), with the lock held ------
void configGet(https::Response& r);
void configSet(JsonObjectConst in, https::Response& r);
void systemAction(JsonObjectConst in, https::Response& r);
void passwordSet(JsonObjectConst in, https::Response& r);
void logGet(httpd_req_t* req, https::Response& r);
void nettestRun(bool post, JsonObjectConst in, https::Response& r);   // POST starts, GET reads

// ---- (1.3) api_extra.cpp: the fallback Wi-Fi networks, recovery, the backup ---------------------------------
// The web UI's /wifi/nets, /recovery, /recovery/leave-safe (with the lock held); true when route is one of
// them. /backup/... sets *backupLater: the caller runs backupRoute() after releasing the lock.
bool extraWeb(const char* route, bool post, JsonObjectConst in, https::Response& r, bool* backupLater);
// sub: "/info" (GET), "/export", "/preview", "/apply", "/clear" (POST). WITHOUT the gateway lock.
void backupRoute(const char* sub, bool post, JsonObjectConst in, const char* who, https::Response& r);
// POST .../backup/chunk?offset=N with the raw bytes of the file.
void backupChunk(httpd_req_t* req, const uint8_t* data, size_t n, https::Response& r);

// ---- (PROTOCOL.md 11.12) api_console.cpp: the web console ------------------------------------------------------
struct ConsoleRun {
  const char* line = "";          // in the request's parsed body
  console::Kind kind = console::Kind::Plain;
  long secretFrom = -1;           // where the line's secret starts (cli::secretFrom), or -1
};
void consoleGet(https::Response& r);   // the command names (Tab completion); with the lock held
// With the lock held: the gate (session, CSRF, rate), the rules, the typed confirmation; true: run it (after the lock).
bool consolePrepare(JsonObjectConst in, bool session, bool csrfOk, ConsoleRun& run, https::Response& r);
// WITHOUT the gateway lock (the loop task runs the line and takes it as the serial console does).
void consoleRun(ConsoleRun& run, https::Response& r);

}  // namespace api
}  // namespace gw
