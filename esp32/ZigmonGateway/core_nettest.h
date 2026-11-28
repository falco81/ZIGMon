// ZIGMon ESP32 Gateway - network tests (1.0.2): DNS, TCP, HTTPS, NTP and ping, run one at a time
// on the network worker (core_worker.h), each with its own timeout. The web UI's Network page and
// the CLI (`net test ...`, `net ping`) start them and read the same result.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

namespace gw {
namespace nettest {

// kind: "dns" (host), "tcp" (host, port), "https" (url), "ntp", "ping" (host = IPv4; "" = the
// router). False (err) on bad input or while a test runs.
bool start(const char* kind, const char* host, const char* port, const char* url, const char* source,
           String& err);
bool running();
uint32_t seq();                 // +1 for every finished test
// {"running","kind","target","ok","ms","summary","details":[[k,v],...],"seq","age"}
void get(JsonObject out);
void print(Print& p);           // the last result, for the CLI

}  // namespace nettest
}  // namespace gw
