// ZIGMon ESP32 Gateway - AES-128 and AES-CCM (see core_aesccm.h). Portable.
#include "core_aesccm.h"

#include <string.h>

namespace gw {
namespace aes {

namespace {

const uint8_t kSbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76, 0xca, 0x82, 0xc9,
    0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0, 0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f,
    0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15, 0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07,
    0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75, 0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3,
    0x29, 0xe3, 0x2f, 0x84, 0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58,
    0xcf, 0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8, 0x51, 0xa3,
    0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2, 0xcd, 0x0c, 0x13, 0xec, 0x5f,
    0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73, 0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88,
    0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb, 0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac,
    0x62, 0x91, 0x95, 0xe4, 0x79, 0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a,
    0xae, 0x08, 0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a, 0x70,
    0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e, 0xe1, 0xf8, 0x98, 0x11,
    0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf, 0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42,
    0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16};

uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }

void wipe(void* p, size_t n) {
  volatile uint8_t* v = (volatile uint8_t*)p;
  while (n--) *v++ = 0;
}

// The counter-mode block i (A_i): flags = L-1, the nonce, i in the last L bytes.
void ctrBlock(const uint8_t* nonce, size_t nonceLen, uint32_t i, uint8_t a[16]) {
  const size_t L = 15 - nonceLen;
  memset(a, 0, 16);
  a[0] = (uint8_t)(L - 1);
  memcpy(a + 1, nonce, nonceLen);
  for (size_t k = 0; k < L && k < 4; k++) a[15 - k] = (uint8_t)(i >> (8 * k));
}

bool paramsOk(size_t nonceLen, size_t tagLen, size_t len) {
  if (nonceLen < 7 || nonceLen > 13) return false;
  if (tagLen < 4 || tagLen > 16 || (tagLen & 1)) return false;
  const size_t L = 15 - nonceLen;
  return L >= 4 || len < ((size_t)1 << (8 * L));
}

// CBC-MAC over B_0, the AAD (with its length) and the message: the unencrypted tag T.
void cbcMac(const Key128& k, const uint8_t* nonce, size_t nonceLen, const uint8_t* aad, size_t aadLen, const uint8_t* m,
            size_t mLen, size_t tagLen, uint8_t x[16]) {
  const size_t L = 15 - nonceLen;
  uint8_t b[16];
  memset(b, 0, 16);
  b[0] = (uint8_t)((aadLen ? 0x40 : 0) | (((tagLen - 2) / 2) << 3) | (L - 1));
  memcpy(b + 1, nonce, nonceLen);
  for (size_t i = 0; i < L && i < 4; i++) b[15 - i] = (uint8_t)(mLen >> (8 * i));
  encryptBlock(k, b, x);
  if (aadLen) {
    // the AAD's length (2 bytes: shorter than 0xFF00, all this needs) and the AAD, zero-padded
    uint8_t blk[16];
    memset(blk, 0, 16);
    blk[0] = (uint8_t)(aadLen >> 8);
    blk[1] = (uint8_t)aadLen;
    size_t used = 2, i = 0;
    while (i < aadLen) {
      while (used < 16 && i < aadLen) blk[used++] = aad[i++];
      for (int j = 0; j < 16; j++) x[j] ^= blk[j];
      encryptBlock(k, x, x);
      memset(blk, 0, 16);
      used = 0;
    }
  }
  for (size_t i = 0; i < mLen; i += 16) {
    size_t n = mLen - i < 16 ? mLen - i : 16;
    for (size_t j = 0; j < n; j++) x[j] ^= m[i + j];
    encryptBlock(k, x, x);
  }
  wipe(b, sizeof b);
}

void ctrXor(const Key128& k, const uint8_t* nonce, size_t nonceLen, const uint8_t* in, size_t n, uint8_t* out) {
  uint8_t a[16], s[16];
  for (size_t i = 0; i < n; i += 16) {
    ctrBlock(nonce, nonceLen, (uint32_t)(i / 16 + 1), a);
    encryptBlock(k, a, s);
    size_t m = n - i < 16 ? n - i : 16;
    for (size_t j = 0; j < m; j++) out[i + j] = in[i + j] ^ s[j];
  }
  wipe(s, sizeof s);
}

}  // namespace

void expand(const uint8_t key[16], Key128* out) {
  uint8_t* w = out->rk;
  memcpy(w, key, 16);
  uint8_t rcon = 1;
  for (int i = 16; i < 176; i += 4) {
    uint8_t t[4] = {w[i - 4], w[i - 3], w[i - 2], w[i - 1]};
    if (i % 16 == 0) {
      uint8_t u = t[0];
      t[0] = (uint8_t)(kSbox[t[1]] ^ rcon);
      t[1] = kSbox[t[2]];
      t[2] = kSbox[t[3]];
      t[3] = kSbox[u];
      rcon = xtime(rcon);
    }
    for (int j = 0; j < 4; j++) w[i + j] = (uint8_t)(w[i - 16 + j] ^ t[j]);
  }
}

void encryptBlock(const Key128& k, const uint8_t in[16], uint8_t out[16]) {
  uint8_t s[16];
  for (int i = 0; i < 16; i++) s[i] = in[i] ^ k.rk[i];
  for (int round = 1; round <= 10; round++) {
    uint8_t t[16];
    // SubBytes + ShiftRows (the state is column-major: s[c*4 + r])
    for (int c = 0; c < 4; c++)
      for (int r = 0; r < 4; r++) t[c * 4 + r] = kSbox[s[((c + r) % 4) * 4 + r]];
    if (round != 10) {
      for (int c = 0; c < 4; c++) {   // MixColumns
        uint8_t* col = t + c * 4;
        uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        uint8_t all = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
        col[0] = (uint8_t)(a0 ^ all ^ xtime((uint8_t)(a0 ^ a1)));
        col[1] = (uint8_t)(a1 ^ all ^ xtime((uint8_t)(a1 ^ a2)));
        col[2] = (uint8_t)(a2 ^ all ^ xtime((uint8_t)(a2 ^ a3)));
        col[3] = (uint8_t)(a3 ^ all ^ xtime((uint8_t)(a3 ^ a0)));
      }
    }
    for (int i = 0; i < 16; i++) s[i] = t[i] ^ k.rk[round * 16 + i];
    wipe(t, sizeof t);
  }
  memcpy(out, s, 16);
  wipe(s, sizeof s);
}

namespace {
uint8_t gmul(uint8_t a, uint8_t b) {
  uint8_t p = 0;
  while (b) {
    if (b & 1) p ^= a;
    a = xtime(a);
    b >>= 1;
  }
  return p;
}
const uint8_t* invSbox() {
  static uint8_t inv[256];
  static bool made = false;
  if (!made) {
    for (int i = 0; i < 256; i++) inv[kSbox[i]] = (uint8_t)i;
    made = true;
  }
  return inv;
}
}  // namespace

void decryptBlock(const Key128& k, const uint8_t in[16], uint8_t out[16]) {
  const uint8_t* inv = invSbox();
  uint8_t s[16];
  memcpy(s, in, 16);
  for (int round = 10; round >= 1; round--) {
    for (int i = 0; i < 16; i++) s[i] ^= k.rk[round * 16 + i];
    if (round != 10) {
      for (int c = 0; c < 4; c++) {   // InvMixColumns
        uint8_t* col = s + c * 4;
        uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        col[0] = (uint8_t)(gmul(a0, 14) ^ gmul(a1, 11) ^ gmul(a2, 13) ^ gmul(a3, 9));
        col[1] = (uint8_t)(gmul(a0, 9) ^ gmul(a1, 14) ^ gmul(a2, 11) ^ gmul(a3, 13));
        col[2] = (uint8_t)(gmul(a0, 13) ^ gmul(a1, 9) ^ gmul(a2, 14) ^ gmul(a3, 11));
        col[3] = (uint8_t)(gmul(a0, 11) ^ gmul(a1, 13) ^ gmul(a2, 9) ^ gmul(a3, 14));
      }
    }
    uint8_t t[16];   // InvShiftRows + InvSubBytes
    for (int c = 0; c < 4; c++)
      for (int r = 0; r < 4; r++) t[c * 4 + r] = inv[s[((c - r + 4) % 4) * 4 + r]];
    memcpy(s, t, 16);
    wipe(t, sizeof t);
  }
  for (int i = 0; i < 16; i++) out[i] = s[i] ^ k.rk[i];
  wipe(s, sizeof s);
}

bool cbcEncrypt(const uint8_t key[16], const uint8_t iv[16], const uint8_t* in, size_t n, uint8_t* out) {
  if (n % 16) return false;
  Key128 k;
  expand(key, &k);
  uint8_t x[16];
  memcpy(x, iv, 16);
  for (size_t i = 0; i < n; i += 16) {
    for (int j = 0; j < 16; j++) x[j] ^= in[i + j];
    encryptBlock(k, x, x);
    memcpy(out + i, x, 16);
  }
  wipe(&k, sizeof k);
  wipe(x, sizeof x);
  return true;
}

bool cbcDecrypt(const uint8_t key[16], const uint8_t iv[16], const uint8_t* in, size_t n, uint8_t* out) {
  if (n % 16) return false;
  Key128 k;
  expand(key, &k);
  uint8_t prev[16], cur[16], p[16];
  memcpy(prev, iv, 16);
  for (size_t i = 0; i < n; i += 16) {
    memcpy(cur, in + i, 16);
    decryptBlock(k, cur, p);
    for (int j = 0; j < 16; j++) out[i + j] = p[j] ^ prev[j];
    memcpy(prev, cur, 16);
  }
  wipe(&k, sizeof k);
  wipe(p, sizeof p);
  return true;
}

bool ccmDecrypt(const uint8_t key[16], const uint8_t* nonce, size_t nonceLen, const uint8_t* aad, size_t aadLen,
                const uint8_t* ct, size_t ctLen, const uint8_t* tag, size_t tagLen, uint8_t* out) {
  if (!paramsOk(nonceLen, tagLen, ctLen) || aadLen >= 0xFF00) return false;
  Key128 k;
  expand(key, &k);
  ctrXor(k, nonce, nonceLen, ct, ctLen, out);
  uint8_t x[16], a[16], s0[16];
  cbcMac(k, nonce, nonceLen, aad, aadLen, out, ctLen, tagLen, x);
  ctrBlock(nonce, nonceLen, 0, a);
  encryptBlock(k, a, s0);
  uint8_t diff = 0;
  for (size_t i = 0; i < tagLen; i++) diff |= (uint8_t)((x[i] ^ s0[i]) ^ tag[i]);
  wipe(&k, sizeof k);
  wipe(x, sizeof x);
  wipe(s0, sizeof s0);
  if (diff) {
    memset(out, 0, ctLen);
    return false;
  }
  return true;
}

bool ccmEncrypt(const uint8_t key[16], const uint8_t* nonce, size_t nonceLen, const uint8_t* aad, size_t aadLen,
                const uint8_t* pt, size_t ptLen, uint8_t* out, uint8_t* tag, size_t tagLen) {
  if (!paramsOk(nonceLen, tagLen, ptLen) || aadLen >= 0xFF00) return false;
  Key128 k;
  expand(key, &k);
  uint8_t x[16], a[16], s0[16];
  cbcMac(k, nonce, nonceLen, aad, aadLen, pt, ptLen, tagLen, x);
  ctrBlock(nonce, nonceLen, 0, a);
  encryptBlock(k, a, s0);
  for (size_t i = 0; i < tagLen; i++) tag[i] = x[i] ^ s0[i];
  ctrXor(k, nonce, nonceLen, pt, ptLen, out);
  wipe(&k, sizeof k);
  return true;
}

bool parseKey(const char* hex, uint8_t out[16]) {
  if (!hex) return false;
  size_t n = 0;
  int hi = -1;
  for (const char* p = hex; *p; p++) {
    char c = *p;
    if (c == ' ' || c == ':' || c == '-') continue;
    int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (v < 0 || n >= 16) return false;
    if (hi < 0) hi = v;
    else { out[n++] = (uint8_t)(hi << 4 | v); hi = -1; }
  }
  return n == 16 && hi < 0;
}

}  // namespace aes
}  // namespace gw
