// ZIGMon ESP32 Gateway - the configuration backup's portable parts (see backup_logic.h).
#include "backup_logic.h"

#include <string.h>

#include "core_board.h"
#include "core_crypto.h"
#include "led_logic.h"
#include "core_util.h"

namespace gw {
namespace backup {

namespace {
bool starts(const char* s, const char* p) { return s && strncmp(s, p, strlen(p)) == 0; }
bool eq(const char* a, const char* b) { return a && b && strcmp(a, b) == 0; }
}  // namespace

uint8_t classify(const char* ns, const char* key) {
  if (!ns || !key) return C_NEVER;
  if (eq(ns, "zgw")) {
    // what makes this gateway itself: its TLS identity and its pairing with ZIGMon
    // the TLS identity: its private key never leaves the gateway (new hardware makes its own certificate)
    if (eq(key, "tls_cert") || eq(key, "tls_key")) return C_NEVER;
    // secrets: the Wi-Fi password, the admin password's hash, the ZIGMon pairing (safe to move: the old
    // board is retired)
    if (eq(key, "w_pass") || eq(key, "pw_salt") || eq(key, "pw_dk") || eq(key, "pw_rounds") || eq(key, "z_key") ||
        eq(key, "z_name"))
      return C_SECRET;
    return C_NORMAL;
  }
  if (eq(ns, "zgw_wifi")) return (key[0] == 'p' && key[1] >= '0' && key[1] <= '9') ? C_SECRET : C_NORMAL;
  if (eq(ns, "zgw_health")) return eq(key, "cfg") ? C_NORMAL : C_NEVER;   // the boot record is this run's
  if (eq(ns, "zgw_gh")) return C_NORMAL;
  if (eq(ns, "m_yeelock")) {
    bool slot = key[1] >= '0' && key[1] <= '9' && !key[2];
    if (key[0] == 'l' && slot) return C_SECRET;                // a lock with its sign key
    if ((key[0] == 'v' || key[0] == 'a') && slot) return C_STATE;   // its last state, its BLE address
    return C_NORMAL;
  }
  if (eq(ns, "m_tuyalock")) {   // (1.4.0) a Tuya lock's record holds its local_key and device id: sealed, as a Yeelock's key
    bool slot = key[1] >= '0' && key[1] <= '9' && !key[2];
    if ((key[0] == 'l' || key[0] == 'c') && slot) return C_SECRET;   // (1.5.8) "c": its cloud unlock check too
    if (key[0] == 'b' && slot) return C_STATE;                        // (1.10.5) its last battery reading
    return C_NORMAL;
  }
  // (screen 1.4.0) the Core2's screen lock: its PIN's salted hash sealed as a password's, the wrong tries a state
  if (eq(ns, "m_screen")) return (eq(key, "pin_s") || eq(key, "pin_h")) ? C_SECRET : eq(key, "pin_f") ? C_STATE : C_NORMAL;
  if (eq(ns, "m_gpower")) return eq(key, "dev") ? C_SECRET : C_NORMAL;
  if (eq(ns, "m_blesniff")) return C_NORMAL;   // (1.11.0) the Bluetooth sniffer: its settings, trusted addresses - nothing secret   // (1.5.0) the Green Power switches with their keys
  // what the modules keep while running
  if ((eq(ns, "m_rf433") && eq(key, "sw")) || (eq(ns, "m_ir") && eq(key, "cst")) || (eq(ns, "m_lightremote") && eq(key, "st")) ||
      (eq(ns, "m_gpio") && (eq(key, "out") || eq(key, "cnt"))) || (eq(ns, "m_localrules") && eq(key, "st")))
    return C_STATE;
  if (starts(ns, "m_")) return C_NORMAL;
  return C_NEVER;
}

bool namespaceIncluded(const char* ns) {
  return eq(ns, "zgw") || eq(ns, "zgw_wifi") || eq(ns, "zgw_health") || eq(ns, "zgw_gh") ||
         (starts(ns, "m_") && strlen(ns) > 2);
}

const char* sectionTitle(const char* ns) {
  if (eq(ns, "zgw")) return "Network, names, time and the admin password";
  if (eq(ns, "zgw_wifi")) return "More Wi-Fi networks";
  if (eq(ns, "zgw_health")) return "Restarts and recovery";
  if (eq(ns, "zgw_gh")) return "Updates from GitHub";
  return nullptr;
}

uint8_t applyAction(const char* ns, const char* key, bool selected, bool secretsOpen) {
  uint8_t c = classify(ns, key);
  if (c == C_NEVER) return A_SKIP_NEVER;
  if (!selected) return A_SKIP_NOT_CHOSEN;
  if (c == C_SECRET && !secretsOpen) return A_SKIP_NO_SECRET;
  return A_WRITE;
}

bool isPairingKey(const char* ns, const char* key) { return eq(ns, "zgw") && (eq(key, "z_key") || eq(key, "z_name")); }

const char* pinFlag(int pin, uint8_t target, uint8_t boardId) {
  if (pin < 0) return nullptr;
  const board::Profile& p = board::of(boardId);
  const char* why = led::pinProblem(pin, (led::Target)target, board::isBoardLed(p, pin) ? pin : -1);
  if (why) return why;
  for (size_t i = 0; i < p.nReserved; i++)
    if (p.reserved[i].pin == pin) return p.reserved[i].role;
  const int8_t own[] = {p.eth.sck, p.eth.miso, p.eth.mosi, p.eth.cs, p.eth.irq, p.eth.rst, p.radioRst, p.statusLed, p.linkLed};
  for (int8_t x : own)
    if (x >= 0 && x == pin) return "a pin of the board's own parts";
  if (!p.gpioHeader) return "not wired out on this board (no GPIO header)";
  return nullptr;
}

static const char* const kTypes[N_TYPES] = {"u8", "i8", "u16", "i16", "u32", "i32", "u64", "i64", "str", "blob"};
const char* typeName(uint8_t t) { return t < N_TYPES ? kTypes[t] : "blob"; }
int parseType(const char* s) {
  for (int i = 0; s && i < N_TYPES; i++)
    if (strcmp(s, kTypes[i]) == 0) return i;
  return -1;
}

// ---- Base64 -------------------------------------------------------------------------------------------------
static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t b64Len(size_t n) { return (n + 2) / 3 * 4; }

size_t b64Encode(const uint8_t* in, size_t n, char* out, size_t cap) {
  size_t need = b64Len(n);
  if (cap < need + 1) return 0;
  size_t o = 0;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)in[i] << 16;
    if (i + 1 < n) v |= (uint32_t)in[i + 1] << 8;
    if (i + 2 < n) v |= in[i + 2];
    out[o++] = kB64[(v >> 18) & 63];
    out[o++] = kB64[(v >> 12) & 63];
    out[o++] = i + 1 < n ? kB64[(v >> 6) & 63] : '=';
    out[o++] = i + 2 < n ? kB64[v & 63] : '=';
  }
  out[o] = 0;
  return o;
}

static int b64v(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

bool b64Decode(const char* in, size_t len, uint8_t* out, size_t cap, size_t* outLen) {
  *outLen = 0;
  if (len % 4) return false;
  size_t o = 0;
  for (size_t i = 0; i < len; i += 4) {
    int v[4];
    int pad = 0;
    for (int k = 0; k < 4; k++) {
      char c = in[i + k];
      if (c == '=') {
        if (i + 4 != len || k < 2) return false;
        v[k] = 0;
        pad++;
      } else {
        if (pad) return false;   // data after a '='
        v[k] = b64v(c);
        if (v[k] < 0) return false;
      }
    }
    uint32_t x = ((uint32_t)v[0] << 18) | ((uint32_t)v[1] << 12) | ((uint32_t)v[2] << 6) | (uint32_t)v[3];
    size_t m = 3 - (size_t)pad;
    if (o + m > cap) return false;
    out[o++] = (uint8_t)(x >> 16);
    if (m > 1) out[o++] = (uint8_t)(x >> 8);
    if (m > 2) out[o++] = (uint8_t)x;
  }
  *outLen = o;
  return true;
}

// ---- the envelope ----------------------------------------------------------------------------------------------
bool passphraseOk(const char* p) {
  size_t n = p ? strlen(p) : 0;
  return n >= PASS_MIN && n <= PASS_MAX && isCleanText(p, PASS_MAX);
}

static void derive(const char* pass, const Envelope& e, uint8_t key[KEY_LEN]) {
  crypto::pbkdf2Sha256((const uint8_t*)pass, strlen(pass), e.salt, SALT_LEN, e.rounds, key, KEY_LEN);
}

bool seal(const char* pass, const uint8_t* aad, size_t aadLen, uint8_t* data, size_t n, Envelope* env) {
  if (!passphraseOk(pass)) return false;
  crypto::randomBytes(env->salt, SALT_LEN);
  crypto::randomBytes(env->iv, IV_LEN);
  env->rounds = KDF_ROUNDS;
  uint8_t key[KEY_LEN];
  derive(pass, *env, key);
  bool ok = crypto::aesGcmSeal(key, env->iv, IV_LEN, aad, aadLen, data, n, data, env->tag);
  secureZero(key, sizeof key);
  return ok;
}

bool open(const char* pass, const uint8_t* aad, size_t aadLen, uint8_t* data, size_t n, const Envelope& env) {
  if (!pass || !*pass || env.rounds < 1000 || env.rounds > 1000000) return false;
  uint8_t key[KEY_LEN];
  derive(pass, env, key);
  bool ok = crypto::aesGcmOpen(key, env.iv, IV_LEN, aad, aadLen, data, n, data, env.tag);
  secureZero(key, sizeof key);
  return ok;
}

// ---- the preview -------------------------------------------------------------------------------------------------
static const char* const kDiff[4] = {"same", "changed", "new", "gone"};
const char* diffName(uint8_t d) { return d < 4 ? kDiff[d] : "same"; }

uint8_t compare(bool inBackup, const uint8_t* b, size_t bn, bool onGateway, const uint8_t* g, size_t gn) {
  if (inBackup && !onGateway) return D_NEW;
  if (!inBackup && onGateway) return D_GONE;
  if (!inBackup) return D_SAME;
  return (bn == gn && (bn == 0 || memcmp(b, g, bn) == 0)) ? D_SAME : D_CHANGED;
}

}  // namespace backup
}  // namespace gw
