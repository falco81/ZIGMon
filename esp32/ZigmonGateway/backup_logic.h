// ZIGMon ESP32 Gateway - the configuration backup's portable parts (firmware 1.3, core_backup.cpp):
// what is backed up, what is a secret, Base64, the passphrase envelope (PBKDF2-HMAC-SHA256 + AES-256-GCM),
// and the preview's comparison. Unit-tested in esp32/tests/test_generic.cpp.
//
// A backup is the gateway's settings as NVS holds them, namespace by namespace (a "section"), each
// entry with its type and value: exactly what the gateway reads at boot, so a restore puts back the
// same gateway - its learned IR and 433 MHz codes, its lamps, its rules and pins included. What makes
// the gateway itself (its TLS key and certificate, the ZIGMon pairing key) is never in a backup; what
// is a secret (Wi-Fi passwords, the admin password's hash, the Yeelock sign keys) is left out unless
// asked for - and then the whole backup is encrypted with a passphrase.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace backup {

static const uint8_t FORMAT = 1;
static const uint32_t KDF_ROUNDS = 100000;   // PBKDF2-HMAC-SHA256 (a few seconds on the ESP32)
static const size_t SALT_LEN = 16, IV_LEN = 12, TAG_LEN = 16, KEY_LEN = 32;
static const size_t PASS_MIN = 8, PASS_MAX = 64;

// ---- what is in it ---------------------------------------------------------------------------------
// C_STATE: what the gateway keeps while it runs (a switch's assumed state, a meter's total, a rule's count):
// backed up and restored, but not part of the change hash (it changes without anybody changing a setting).
enum Class : uint8_t { C_NORMAL = 0, C_SECRET, C_NEVER, C_STATE };
// How an NVS entry is treated. ns: the namespace ("zgw", "m_ir", ...).
uint8_t classify(const char* ns, const char* key);
// True for a namespace that is backed up at all (the core's, the modules' "m_*"; not the OTA state).
bool namespaceIncluded(const char* ns);
// The section's title for the preview ("Network, names and password"); nullptr: the caller names it
// (a module's namespace: its module's name).
const char* sectionTitle(const char* ns);

// NVS entry types, as nvs_type_t has them; their names in the file.
enum Type : uint8_t { T_U8 = 0, T_I8, T_U16, T_I16, T_U32, T_I32, T_U64, T_I64, T_STR, T_BLOB, N_TYPES };
const char* typeName(uint8_t t);   // "u8", ..., "str", "blob"
int parseType(const char* s);

// ---- restoring -------------------------------------------------------------------------------------------
// What a restore does with one entry of a section: write it, or keep the gateway's own.
enum Apply : uint8_t { A_WRITE = 0, A_SKIP_NOT_CHOSEN, A_SKIP_NEVER, A_SKIP_NO_SECRET };
// selected: the section was chosen; secretsOpen: the backup's secrets are there and were decrypted.
uint8_t applyAction(const char* ns, const char* key, bool selected, bool secretsOpen);
// The ZIGMon pairing (zgw: z_key, z_name) is its own choice in a restore: the "zigmon" section.
bool isPairingKey(const char* ns, const char* key);

// Why a pin a backup's module uses cannot be used on this board (another chip or board profile), or
// nullptr: the chip's own rules (led::pinProblem) and the pins the board wires to its own parts.
// target: led::Target; boardId: GW_BOARD_*.
const char* pinFlag(int pin, uint8_t target, uint8_t boardId);

// ---- Base64 (RFC 4648, with padding) -------------------------------------------------------------------
size_t b64Len(size_t n);                      // the encoded length, without the NUL
size_t b64Encode(const uint8_t* in, size_t n, char* out, size_t cap);   // NUL-terminated; 0 when cap is short
// Decodes; false on a bad character or length. *outLen: the bytes written (cap must be >= 3/4 of the text).
bool b64Decode(const char* in, size_t len, uint8_t* out, size_t cap, size_t* outLen);

// ---- the passphrase envelope ------------------------------------------------------------------------------
struct Envelope {
  uint8_t salt[SALT_LEN];
  uint8_t iv[IV_LEN];
  uint8_t tag[TAG_LEN];
  uint32_t rounds;
};
bool passphraseOk(const char* p);   // 8-64 printable characters
// Encrypts n bytes in place; fills env (a fresh salt and IV). aad: what is bound to it unencrypted (the
// header text), may be empty.
bool seal(const char* passphrase, const uint8_t* aad, size_t aadLen, uint8_t* data, size_t n, Envelope* env);
// Decrypts in place; false when the passphrase is wrong or anything was changed (the tag does not match).
bool open(const char* passphrase, const uint8_t* aad, size_t aadLen, uint8_t* data, size_t n, const Envelope& env);

// ---- the preview ----------------------------------------------------------------------------------------------
enum Diff : uint8_t { D_SAME = 0, D_CHANGED, D_NEW, D_GONE };
const char* diffName(uint8_t d);   // "same" | "changed" | "new" | "gone"
// One entry as compared: present on each side, the bytes of its value (type byte first).
uint8_t compare(bool inBackup, const uint8_t* b, size_t bn, bool onGateway, const uint8_t* g, size_t gn);

}  // namespace backup
}  // namespace gw
