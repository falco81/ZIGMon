// ZIGMon ESP32 Gateway - the serial CLI (115200 baud; contract section 3).
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "core_console.h"

namespace gw {
namespace cli {

void begin();
void loop();       // reads Serial; runs complete lines

// For module commands that need a secret (e.g. `yeelock fetch` asks for the Yeelock account
// password): shows `prompt`, reads one line echoed as '*', then calls fn with it (under the
// gateway lock). The buffer is wiped right after fn returns. Ctrl-C cancels (fn not called).
typedef void (*SecretFn)(const char* secret, void* ctx);
void askSecret(const char* prompt, SecretFn fn, void* ctx);

// Where a command prints: the serial port, or the capture of the web console's command that runs (module and core
// commands print to this, never to Serial directly).
Print& out();

// ---- (web console, PROTOCOL.md 11.12) ---------------------------------------------------------------------------
struct WebOut {
  console::Capture cap;   // the output (finished: cut note, private keys withheld); freed with WebOut
  bool timedOut = false;  // the command still ran at the time limit: its output so far
  bool asked = false;     // it wanted a secret typed on the serial console: cancelled
  const char* error = nullptr;   // 503: why, as one line for the user (never the command line)
};
// Runs one line through the serial console's dispatcher, in the loop task (so never alongside a serial command),
// its output captured (console::OUT_CAP). From the HTTPS task, WITHOUT the gateway lock; waits at most limitMs.
// 200, or 409 (another web console command runs), 503 (o.error: out of memory with the size, or the loop task did
// not take it in time, with what it was busy in). A serial prompt waiting for typed input does not hold it back.
int webRun(const char* line, uint32_t limitMs, WebOut& o);
// {"state":"ready"|"running"|"serial_prompt","serial_prompt",["last_error","last_error_ago_s"]} for the System page
// and GET /api/console: cheap (a few reads), nothing polled. With the gateway lock held.
void webStatus(JsonObject o);
// The command names (and the modules' ids) for the console's Tab completion. With the gateway lock held.
void commandsJson(JsonArray a);

}  // namespace cli
}  // namespace gw
