// ZIGMon ESP32 Gateway - crypto primitives over mbedTLS (ESP32, and the Linux build: esp32/linux).
//
// mbedTLS 3.x (ESP-IDF 5, Arduino core 3.x) and 2.x (ESP-IDF 4.4, core 2.x) both have the
// mbedtls_md_* API used here, with the same signatures.
#include "gw_config.h"
#if defined(ESP_PLATFORM) || GW_IS_LINUX || GW_IS_PICO   // (Pico) Mbed TLS as on the ESP and the Pi

#include "core_crypto.h"
#include "core_util.h"

#include <string.h>
#include "mbedtls/gcm.h"
#include "mbedtls/md.h"
#if __has_include("esp_random.h")
#  include "esp_random.h"  // IDF 5 (core 3.x)
#else
#  include "esp_system.h"  // IDF 4.4 (core 2.x): esp_fill_random() lives here
#endif

namespace gw {
namespace crypto {

static_assert(sizeof(mbedtls_md_context_t) <= 512, "HmacSha256 state too small");

static mbedtls_md_context_t* ctx(uint8_t* state) {
  return reinterpret_cast<mbedtls_md_context_t*>(state);
}

static void hmac(mbedtls_md_type_t t, const uint8_t* key, size_t keyLen, const void* msg,
                 size_t msgLen, uint8_t* out) {
  // One-shot; mbedtls_md_hmac() allocates and frees its own context.
  mbedtls_md_hmac(mbedtls_md_info_from_type(t), key, keyLen, (const unsigned char*)msg, msgLen,
                  out);
}

void sha256(const void* data, size_t len, uint8_t out[SHA256_LEN]) {
  mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), (const unsigned char*)data, len, out);
}

void hmacSha256(const uint8_t* key, size_t keyLen, const void* msg, size_t msgLen,
                uint8_t out[SHA256_LEN]) {
  hmac(MBEDTLS_MD_SHA256, key, keyLen, msg, msgLen, out);
}

void hmacSha1(const uint8_t* key, size_t keyLen, const void* msg, size_t msgLen,
              uint8_t out[SHA1_LEN]) {
  hmac(MBEDTLS_MD_SHA1, key, keyLen, msg, msgLen, out);
}

HmacSha256::HmacSha256() {
  memset(state_, 0, sizeof state_);
  mbedtls_md_init(ctx(state_));
}

HmacSha256::~HmacSha256() {
  mbedtls_md_free(ctx(state_));  // also wipes the key pads
}

void HmacSha256::begin(const uint8_t* key, size_t keyLen) {
  mbedtls_md_free(ctx(state_));
  mbedtls_md_init(ctx(state_));
  mbedtls_md_setup(ctx(state_), mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1 /* hmac */);
  mbedtls_md_hmac_starts(ctx(state_), key, keyLen);
}

void HmacSha256::update(const void* data, size_t len) {
  mbedtls_md_hmac_update(ctx(state_), (const unsigned char*)data, len);
}

void HmacSha256::finish(uint8_t out[SHA256_LEN]) { mbedtls_md_hmac_finish(ctx(state_), out); }

void HmacSha256::reset() { mbedtls_md_hmac_reset(ctx(state_)); }

// (1.0.3) mbedtls_md with hmac = 0: plain SHA-256, the same API in mbedTLS 2.x and 3.x.
static_assert(sizeof(mbedtls_md_context_t) <= 256, "Sha256 state too small");

Sha256::Sha256() {
  memset(state_, 0, sizeof state_);
  mbedtls_md_init(ctx(state_));
}

Sha256::~Sha256() { mbedtls_md_free(ctx(state_)); }

void Sha256::begin() {
  mbedtls_md_free(ctx(state_));
  mbedtls_md_init(ctx(state_));
  mbedtls_md_setup(ctx(state_), mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0);
  mbedtls_md_starts(ctx(state_));
}

void Sha256::update(const void* data, size_t len) { mbedtls_md_update(ctx(state_), (const unsigned char*)data, len); }

void Sha256::finish(uint8_t out[SHA256_LEN]) { mbedtls_md_finish(ctx(state_), out); }

void randomBytes(void* out, size_t len) { esp_fill_random(out, len); }

// (1.3) AES-256-GCM over mbedTLS (the ESP32's AES accelerator underneath)
bool aesGcmSeal(const uint8_t key[32], const uint8_t* iv, size_t ivLen, const uint8_t* aad, size_t aadLen,
                const uint8_t* in, size_t n, uint8_t* out, uint8_t tag[16]) {
  mbedtls_gcm_context g;
  mbedtls_gcm_init(&g);
  bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
            mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, n, iv, ivLen, aad, aadLen, in, out, 16, tag) == 0;
  mbedtls_gcm_free(&g);
  return ok;
}

bool aesGcmOpen(const uint8_t key[32], const uint8_t* iv, size_t ivLen, const uint8_t* aad, size_t aadLen,
                const uint8_t* in, size_t n, uint8_t* out, const uint8_t tag[16]) {
  mbedtls_gcm_context g;
  mbedtls_gcm_init(&g);
  bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
            mbedtls_gcm_auth_decrypt(&g, n, iv, ivLen, aad, aadLen, tag, 16, in, out) == 0;
  mbedtls_gcm_free(&g);
  return ok;
}

}  // namespace crypto
}  // namespace gw

#endif  // ESP_PLATFORM || GW_IS_LINUX
