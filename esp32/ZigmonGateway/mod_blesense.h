// ZIGMon ESP32 Gateway - the `blesense` module: BLE thermometers and sensors, read passively from
// their advertisements (PROTOCOL.md 11.3). Off by default.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "core_module.h"

namespace gw {

// The one instance, registered in ZigmonGateway.ino.
Module* blesenseModule();

// (blesniff, PROTOCOL.md 23.7) A sensor the user configured here with that exact address: true, its name into name
// (cap bytes; may be nullptr) and whether it has an encryption key. With the gateway lock (a web call).
bool blesenseConfigured(const uint8_t mac[6], char* name, size_t cap, bool* hasKey);
// ... and its 16-byte key, for decrypting its frames in the Bluetooth sniffer's device sheet: a pointer into the
// module's own table (valid while the gateway lock is held - use it at once, never keep or copy it), or nullptr when
// no key is set for that address. Nothing else ever: no other device's frames are decrypted.
const uint8_t* blesenseKeyFor(const uint8_t mac[6]);

}  // namespace gw
