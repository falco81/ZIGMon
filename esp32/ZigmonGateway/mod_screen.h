// ZIGMon ESP32 Gateway - (1.14.0) the screen module: the M5Stack Core2's display and touch panel (mod_screen.cpp).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace gw {
class Module;
Module* screenModule();
namespace https {
struct Response;
}
namespace screen {
// (PROTOCOL.md 26) POST /zigmon/v1/m/screen/screens | values: ZIGMon's screens and their values, a body of up to
// 64 KB already read and its signature checked; parsed and answered outside the gateway's lock (api_zigmon.cpp)
void zigmonBig(const char* call, const uint8_t* body, size_t len, https::Response& r);
}  // namespace screen
}  // namespace gw
