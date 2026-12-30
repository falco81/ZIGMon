// ZIGMon ESP32 Gateway - the Module interface.
//
// A module is one feature of the gateway (Yeelock locks today; relays, reed contacts, IR,
// sensors tomorrow). It owns entities (contract section 5: ENTITY and STATE), its settings
// (drawn generically by the web UI from settingsSchema()), optional "items" (a collection the
// user adds/edits/deletes, e.g. locks, with optional discovery, e.g. a BLE scan), its CLI
// commands, and its own NVS namespace.
//
// Adding a module = one new file (mod_<id>.cpp) + one registration line in ZigmonGateway.ino.
// See README.md, "Writing a new module".
//
// Threading: every method below is called with the gateway lock held (core_sys.h), from the
// HTTPS task, the CLI (loop task) or the BLE task. Don't block in them: hand slow work to a
// job (core_jobs.h, core_ble.h) and report the result through events::emitEntity().
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "core_cliline.h"

namespace gw {

struct CommandResult {
  int status;        // 202 accepted, 400 bad, 404 unknown, 409 busy / not possible now
  String error;      // for 4xx
  String job;        // for 202
  static CommandResult accepted(const String& job) { return CommandResult{202, String(), job}; }
  static CommandResult fail(int status, const char* error) {
    return CommandResult{status, String(error), String()};
  }
};

class Module {
 public:
  virtual ~Module() {}

  // ---- identity ----------------------------------------------------------------------------
  // [a-z0-9_], at most 13 characters (the NVS namespace "m_<id>" must fit 15). It is also the
  // entity id prefix ("<id>.<item>") and the CLI command word.
  virtual const char* id() const = 0;
  virtual const char* name() const = 0;        // "Yeelock locks"
  virtual const char* version() const = 0;     // "1.0.0"
  // (1.1.0, PROTOCOL.md 11.5.1) one line for ZIGMon beside the module's switch, at most 160 characters
  virtual const char* description() const { return nullptr; }
  // A hint for the web UI's icon: lock, switch, sensor, bolt, box; (1.1.0) thermo, presence.
  virtual const char* icon() const { return "box"; }
  // (1.5.0) a submodule: the id of the module it runs on ("efr32radio"), nullptr for a module of its own. It has
  // its own switch, settings and page (under its parent's in the menu); it can be switched on only while its parent
  // is on, and it rests (no radio time, its state kept) while its parent is off.
  virtual const char* parent() const { return nullptr; }
  String nvsNamespace() const { return String("m_") + id(); }

  // ---- lifecycle ---------------------------------------------------------------------------
  // begin(): load the settings from NVS; called once from setup(), also for a module that is
  // switched off (its settings can be edited while it is off), so it must not allocate, start a
  // task, touch a pin or the radio. start() does that.
  virtual void begin() = 0;
  // loop(): called from loop(), WITHOUT the gateway lock, once the module has been started -
  // and still after a stop() at run time, so check enabled() (under the lock) in it.
  virtual void loop() {}

  // ---- on/off (PROTOCOL.md 11.1, firmware 1.1.0) -------------------------------------------------
  // The switch "enabled" is the core's: kept in the module's namespace (key "enabled"), the first
  // field of its settings, `<id> on|off` in the CLI. A module that is off is not started, describes
  // no entities and owns none (commands answer 404).
  virtual bool enabledByDefault() const { return false; }   // new modules start off
  // start(): bring the module up (tasks, tables, pins, the BLE scan): at boot when it is on, and when
  // it is switched on. stop(): take it down again and free what start() took. Both run with the
  // gateway lock. Returning false means "not safely possible now": the gateway saves the switch and
  // reboots to apply it (the answer says {"reboot":true}).
  virtual bool start() { return true; }
  // (1.3.0, RAM) Asked before the module is switched on: false (with the reason in `why`) when what it
  // would start (NimBLE, a GATT server) does not fit into internal RAM now - the switch is then refused
  // (409) instead of running the gateway out of RAM (core_memwatch.h).
  virtual bool fitsToStart(char* why, size_t cap) { return true; }
  virtual bool stop() { return false; }
  // True when "<id> on|off" already mean something to the module (the LED's mode); its switch is
  // then only "<id> enable|disable".
  virtual bool cliOwnsOnOff() const { return false; }
  // Running now. A module that keeps its switch itself (ownsSwitch()) overrides it.
  virtual bool enabled() const { return enabled_; }
  // True for a module whose own settings carry "enabled" (first field) and whose begin() /
  // settingsSet() start and stop it (ir, rf433): the core then forwards the switch to settingsSet()
  // ({"enabled": bool}) and calls its loop() always; it never needs a restart.
  virtual bool ownsSwitch() const { return false; }
  bool started() const { return started_; }   // start() has run since boot
  // For the registry only (core_registry.cpp).
  void setRunState(bool enabled, bool started) { enabled_ = enabled; started_ = started; }

  // ---- entities (ZIGMon API) ---------------------------------------------------------------
  virtual void describe(JsonArray entities) = 0;              // append ENTITY objects
  virtual void state(JsonObject entities) = 0;                // "<entity id>": STATE, each
  virtual bool stateOf(const char* entityId, JsonObject out) = 0;
  virtual CommandResult command(const char* entityId, const char* action, JsonObjectConst args) = 0;
  // (PROTOCOL.md 5.4) The entity ids of its items switched off on the gateway (a lock's own on/off switch): not
  // described, no state, no command - only their ids, so ZIGMon knows they are off on purpose, not lost.
  virtual void describeOff(JsonArray entityIds) {}

  // A one-line summary for the web UI's overview card: {"text": "...", "level": "ok|warn|crit"}.
  virtual void overview(JsonObject out) {}

  // ---- settings (web UI) -------------------------------------------------------------------
  // {"settings":[FIELD...], "collection":{...}}; see README.md for the FIELD format.
  virtual void settingsSchema(JsonObject schema) = 0;
  virtual void settingsGet(JsonObject values) = 0;            // secrets masked, never raw
  virtual bool settingsSet(JsonObjectConst values, String& err) = 0;

  // ---- collection (optional) ------------------------------------------------------------------
  virtual void itemsGet(JsonArray items) {}
  // itemId == nullptr: add a new item. Secret fields left empty keep their stored value.
  virtual bool itemSave(const char* itemId, JsonObjectConst item, String& savedId, String& err) {
    err = "this module has no items";
    return false;
  }
  virtual bool itemDelete(const char* itemId, String& err) {
    err = "this module has no items";
    return false;
  }
  virtual bool discoverStart(String& err) {
    err = "this module has no discovery";
    return false;
  }
  // {"running":bool,"results":[{...fields to prefill...,"label":"","detail":"","known":bool}]}
  virtual void discoverGet(JsonObject out) {}

  // ---- module-specific web calls (optional) ---------------------------------------------------
  // GET/POST /api/m/<id>/x/<name> (session + CSRF checked by the core). Fill `out`, return the
  // HTTP status (200, 202, 4xx with err). The schema's collection.import / collection.check
  // name the calls the generic web UI uses (see README.md).
  virtual int webCall(const char* name, bool post, JsonObjectConst in, JsonObject out, String& err) {
    err = "not found";
    return 404;
  }
  // (1.12.0, PROTOCOL.md 24) Signed calls from ZIGMon: /zigmon/v1/m/<id>/<name> (name: [a-z0-9_/-], the core checked the
  // signature; with the gateway lock). Only a module that offers some answers anything but 404.
  virtual int zigmonCall(const char* name, bool post, JsonObjectConst in, JsonObject out, String& err) {
    err = "not found";
    return 404;
  }

  // ---- CLI ------------------------------------------------------------------------------------
  virtual void cliHelp(Print& out) {}
  // argv[0] is the module id. Return false if the subcommand is unknown (help is printed).
  virtual bool cliCommand(Print& out, int argc, char** argv) { return false; }
  // Arguments the CLI must echo as '*' (e.g. a sign key). nullptr if none.
  virtual const cli::SecretRule* cliSecrets(size_t* n) { *n = 0; return nullptr; }

  // (1.6.1) For a plain export (core_backup.h) only: this module's secrets in words - each an object such as
  // {"item": "Front drawer", "local_key": "...", ...}. With the gateway lock. Nothing by default.
  virtual void secretsReadable(JsonArray out) {}

  // ---- factory reset --------------------------------------------------------------------------
  // Default: clears the module's namespace. The core erases all of NVS afterwards anyway.
  virtual void factoryReset();

 private:
  bool enabled_ = false;
  bool started_ = false;
};

}  // namespace gw
