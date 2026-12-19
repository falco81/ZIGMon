// ZIGMon ESP32 Gateway - the configuration backup and restore (firmware 1.3, PROTOCOL.md 17).
//
// A backup is every setting the gateway keeps in NVS, section by section (a namespace: the core's
// network and names, the Wi-Fi networks, health, updates; each module's settings with its devices,
// learned codes, lamps, rules and pins), as versioned JSON. The secrets (Wi-Fi passwords, the admin
// password's hash, the ZIGMon pairing, the Yeelock sign keys) are left out, or - with a passphrase, or
// the backup key ZIGMon keeps for this gateway - sealed in the file with AES-256-GCM under a key from
// PBKDF2-HMAC-SHA256 (100 000 rounds). The TLS private key is never in a backup: new hardware makes its
// own certificate and is paired again (or takes the old pairing over, from the sealed part).
//
// A restore goes through an upload (chunks into a PSRAM buffer), a preview (per section: what changes,
// which pins this board cannot use, whether its module exists here), and the sections chosen; the
// gateway then restarts. Pins a section uses that this board does not have are flagged in the preview;
// the module refuses them when it starts (it stays off and says why), so nothing is driven wrongly.
// backup_logic.h has the portable parts.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

namespace gw {
namespace backup {

// The whole file into out (call WITHOUT the gateway lock: the KDF takes seconds). secrets: the sealed
// part is included, under `pass` (a passphrase, or the 64 hex characters of ZIGMon's key). 0 or a status.
// (1.6.1) plain: the secrets as they are, not sealed ("secrets_plain"), with each module's secrets in words ("readable")
// - for a person who wants to read them; a restore takes such a file too (no passphrase).
int exportJson(bool secrets, const char* pass, String& out, String& err, bool plain = false);
// The change hash: SHA-256 over every setting, the secrets included (never the values themselves out),
// the run-time state (a meter's total, a switch's assumed state) left out. 64 hex + NUL.
void configHash(char out[65]);
// The NVS entries a backup would hold, for the System page; *moduleEntries: those of the modules
// (0 on a gateway that came back empty: ZIGMon offers its backup, PROTOCOL.md 17.5).
size_t entryCount(size_t* moduleEntries = nullptr);

// ---- restore -------------------------------------------------------------------------------------------
size_t uploadCap();
// offset 0 starts a new upload. 0 or a status (409 a wrong offset: *expect says where to go on).
int uploadChunk(uint32_t offset, const uint8_t* data, size_t n, uint32_t* total, String& err);
void uploadClear();
// The uploaded file, parsed and compared (without the lock). pass: to open the sealed part ("" = do not).
int preview(const char* pass, JsonObject out, String& err);
// Writes the chosen sections (ids as preview gives them; "zigmon" = the pairing) and restarts about 2 s
// after the answer. confirm must be "restore". 0 or a status.
int apply(JsonArrayConst sections, const char* pass, const char* confirm, JsonObject out, String& err);

}  // namespace backup
}  // namespace gw
