// ZIGMon ESP32 Gateway - the module registry.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "core_module.h"

namespace gw {
namespace registry {

static const size_t MAX_MODULES = 32;   // (1.3) four more modules; (1.4.0) Tuya locks made 17; (1.5.0) the EFR32 radio's submodules made 23

// Registers a module (call in setup() before registry::beginAll()). False if the id is
// invalid, taken, or the registry is full.
bool add(Module* m);

void beginAll();
void loopAll();     // without the gateway lock
void factoryResetAll();

size_t count();
Module* at(size_t i);
Module* find(const char* id);
// (1.5.4, radio_clash.h) the module that is on and keeps m from running with it (nullptr none); whether m, on with such
// a module, gives way to it (Bluetooth long range waits for the Zigbee monitor and Green Power)
Module* clashWith(Module* m);
bool yields(Module* m);
// The module that owns "<module>.<item>" (by prefix), or nullptr. A module that is off owns none.
Module* ownerOf(const char* entityId);

// {"v":1,"modules":[{"id","name","version","enabled","entities":[...]}]}: every module, on or off
// (an off module with no entities), PROTOCOL.md 11.1.
void describe(JsonObject out);
// "<entity id>": STATE for every entity of every module.
void stateAll(JsonObject entities);
bool stateOf(const char* entityId, JsonObject out);

// ---- the module switch (PROTOCOL.md 11.1, firmware 1.1.0) ------------------------------------------
// The switch as saved (what the module will be after a pending reboot).
bool wantEnabled(Module* m);
// Switches a module on or off and saves it. Live when start()/stop() can; else the switch is saved and
// a reboot is scheduled (*reboot = true). Emits "removed"/"added" for the entities that go or come.
// 0, or the HTTP status with err. Call with the gateway lock.
int setEnabled(Module* m, bool on, const char* by, bool* reboot, String& err);
bool rebootPending();   // a switch waits for the reboot it scheduled
// The module's settings schema / values with the switch prepended as the first field ("enabled").
void schemaOf(Module* m, JsonObject schema);
void settingsOf(Module* m, JsonObject values);
// Applies a settings object: "enabled" goes to setEnabled(), the rest to the module's settingsSet().
// 0, or the HTTP status with err.
int applySettings(Module* m, JsonObjectConst values, const char* by, bool* reboot, String& err);

// All modules' CLI secret rules, merged with the core's (for the line editor).
const cli::SecretRule* secretRules(size_t* n);

}  // namespace registry
}  // namespace gw
