// ZIGMon ESP32 Gateway - (1.5.0) Zigbee Green Power frames (see gp_logic.h).
#include "gp_logic.h"

#include <stdio.h>
#include <string.h>

#include "core_aesccm.h"
#include "zb_frame.h"

namespace gw {
namespace gp {

static uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

// the default trust-center link key, "ZigBeeAlliance09": what a GPD encrypts its own key with in its commissioning
static const uint8_t TC_LK[16] = {0x5A, 0x69, 0x67, 0x42, 0x65, 0x65, 0x41, 0x6C, 0x6C, 0x69, 0x61, 0x6E, 0x63, 0x65, 0x30, 0x39};

bool parse(const uint8_t* m, size_t n, Frame* f) {
  memset(f, 0, sizeof *f);
  zb::Mac mac;
  if (!zb::parseMac(m, n, &mac) || mac.type != zb::F_DATA) return false;
  size_t k = mac.hdrLen;
  if (k >= n) return false;
  uint8_t fc = m[k];
  if (((fc >> 2) & 0x0F) != 3) return false;   // not Green Power
  f->frameType = fc & 3;
  f->autoCommissioning = (fc >> 6) & 1;
  f->macSeq = mac.seq;
  f->hdrOff = (uint8_t)k;
  size_t p = k + 1;
  uint8_t app = 0;
  if (fc & 0x80) {
    if (p >= n) return false;
    uint8_t e = m[p++];
    app = e & 7;
    f->secLevel = (e >> 3) & 3;
    f->individualKey = (e >> 5) & 1;
    f->rxAfterTx = (e >> 6) & 1;
    if (e & 0x80) return false;   // to a GPD (from a sink or a proxy): not ours to read
  }
  if (f->frameType != 0 || app != 0 || f->secLevel == 1) return false;   // data frames of SrcID GPDs; level 1 is gone from the spec
  if (p + 4 > n) return false;
  f->srcId = le32(m + p);
  p += 4;
  if (f->srcId == 0 || f->srcId == 0xFFFFFFFFu) return false;   // reserved / "all"
  if (f->secLevel >= 2) {
    if (p + 4 > n) return false;
    f->counter = le32(m + p);
    p += 4;
  }
  f->hdrLen = (uint8_t)(p - k);
  size_t mic = f->secLevel >= 2 ? 4 : 0;
  if (p + 1 + mic > n) return false;   // at least the command id
  f->cmdOff = (uint8_t)p;
  f->cmdLen = (uint8_t)(n - mic - p);
  f->micOff = (uint8_t)(n - mic);
  return true;
}

static void nonceOf(uint32_t srcId, uint32_t counter, uint8_t out[13]) {
  put32(out, srcId);
  put32(out + 4, srcId);
  put32(out + 8, counter);
  out[12] = 0x05;   // the security control of a GPDF from the GPD (level 2/3 with the 4-byte counter)
}

bool open(const uint8_t* m, const Frame& f, const uint8_t key[16], uint8_t* out) {
  if (f.secLevel == 0) {
    memcpy(out, m + f.cmdOff, f.cmdLen);
    return true;
  }
  if (!key) return false;
  uint8_t nonce[13];
  nonceOf(f.srcId, f.counter, nonce);
  bool ok;
  if (f.secLevel == 2) {   // authenticated only: the header and the command in the clear, all under the MIC
    uint8_t none[1];
    ok = aes::ccmDecrypt(key, nonce, 13, m + f.hdrOff, (size_t)f.hdrLen + f.cmdLen, m + f.micOff, 0, m + f.micOff, 4, none);
    if (ok) memcpy(out, m + f.cmdOff, f.cmdLen);
  } else {                 // encrypted: the header is the additional data
    ok = aes::ccmDecrypt(key, nonce, 13, m + f.hdrOff, f.hdrLen, m + f.cmdOff, f.cmdLen, m + f.micOff, 4, out);
  }
  memset(nonce, 0, sizeof nonce);
  return ok;
}

bool parseCommissioning(uint32_t srcId, const uint8_t* p, size_t n, Commissioning* c) {
  memset(c, 0, sizeof *c);
  if (n < 2) return false;
  c->deviceId = p[0];
  c->options = p[1];
  size_t k = 2;
  if (!(c->options & 0x80)) return true;   // no extended options: no key, no counter
  if (k >= n) return false;
  c->extOptions = p[k++];
  c->secLevelCap = c->extOptions & 3;
  c->keyType = (c->extOptions >> 2) & 7;
  c->hasKey = (c->extOptions >> 5) & 1;
  c->keyEncrypted = (c->extOptions >> 6) & 1;
  c->hasCounter = (c->extOptions >> 7) & 1;
  if (c->hasKey) {
    if (k + 16 > n) return false;
    const uint8_t* key = p + k;
    k += 16;
    if (c->keyEncrypted) {
      if (k + 4 > n) return false;
      const uint8_t* mic = p + k;
      k += 4;
      // A.1.5.3.3: AES-CCM* with the default TC-LK, the nonce SrcID x3 || 0x05, a 4-byte MIC. Builds differ on what the
      // MIC covers: with the SrcID as additional data, or nothing; either that checks out gives the key. When neither
      // does, the key decrypted is kept unconfirmed (keyOk false): the module confirms it with the device's first
      // secured frame (its MIC), or asks for the key printed on the device.
      uint8_t nonce[13], sid[4];
      put32(nonce, srcId);
      put32(nonce + 4, srcId);
      put32(nonce + 8, srcId);
      nonce[12] = 0x05;
      put32(sid, srcId);
      c->keyOk = aes::ccmDecrypt(TC_LK, nonce, 13, sid, 4, key, 16, mic, 4, c->key) ||
                 aes::ccmDecrypt(TC_LK, nonce, 13, nullptr, 0, key, 16, mic, 4, c->key);
      if (!c->keyOk) {   // the CTR part alone (CCM encryption is its own inverse there)
        uint8_t tag[4];
        aes::ccmEncrypt(TC_LK, nonce, 13, nullptr, 0, key, 16, c->key, tag, 4);
      }
      memset(nonce, 0, sizeof nonce);
    } else {
      memcpy(c->key, key, 16);
      c->keyOk = true;
    }
  }
  if (c->hasCounter) {
    if (k + 4 > n) return false;
    c->counter = le32(p + k);
  }
  return true;
}

void commandName(uint8_t c, const uint8_t* p, size_t n, char* out, size_t cap) {
  if (c >= 0x10 && c <= 0x17) { snprintf(out, cap, "scene_%u", c - 0x10); return; }
  if (c >= 0x18 && c <= 0x1F) { snprintf(out, cap, "store_scene_%u", c - 0x18); return; }
  const char* s = nullptr;
  switch (c) {
    case 0x00: s = "identify"; break;
    case 0x20: s = "off"; break;
    case 0x21: s = "on"; break;
    case 0x22: s = "toggle"; break;
    case 0x23: s = "release"; break;
    case 0x30: s = "move_up"; break;
    case 0x31: s = "move_down"; break;
    case 0x32: s = "step_up"; break;
    case 0x33: s = "step_down"; break;
    case 0x34: s = "level_stop"; break;
    case 0x35: s = "move_up_on"; break;
    case 0x36: s = "move_down_on"; break;
    case 0x37: s = "step_up_on"; break;
    case 0x38: s = "step_down_on"; break;
    case 0x60: s = "press_1_of_1"; break;
    case 0x61: s = "release_1_of_1"; break;
    case 0x62: s = "press_1_of_2"; break;
    case 0x63: s = "release_1_of_2"; break;
    case 0x64: s = "press_2_of_2"; break;
    case 0x65: s = "release_2_of_2"; break;
    case 0x66: s = "short_1_of_1"; break;
    case 0x67: s = "short_1_of_2"; break;
    case 0x68: s = "short_2_of_2"; break;
    case 0x69:   // 8-bit vector press (EnOcean PTM 215Z): which contacts are pressed, A0 A1 B0 B1 = bits 0..3
    case 0x6A: {
      uint8_t v = n ? p[0] : 0;
      char b[16] = "";
      static const char* const K[4] = {"a0", "a1", "b0", "b1"};
      for (int i = 0; i < 4; i++)
        if (v & (1 << i)) { if (*b) strcat(b, "_"); strcat(b, K[i]); }
      if (c == 0x6A && !*b) { snprintf(out, cap, "release"); return; }
      snprintf(out, cap, "%s_%s", c == 0x69 ? "press" : "release", *b ? b : "none");
      return;
    }
    case 0xA0: s = "report"; break;
    case 0xE0: s = "commissioning"; break;
    case 0xE1: s = "decommissioning"; break;
    case 0xE2: s = "success"; break;
    case 0xE3: s = "channel_request"; break;
    default: break;
  }
  if (s) snprintf(out, cap, "%s", s);
  else snprintf(out, cap, "cmd_0x%02x", c);
}

const char* deviceName(uint8_t id) {
  switch (id) {
    case 0x00: return "simple switch";
    case 0x01: return "two-state switch";
    case 0x02: return "on/off switch";
    case 0x03: return "level control switch";
    case 0x05: return "advanced switch";
    case 0x06: return "color dimmer switch";
    case 0x07: return "generic switch";
    case 0x10: return "light sensor";
    case 0x11: return "occupancy sensor";
    case 0x30: return "temperature sensor";
    default: return "Green Power device";
  }
}

bool isPress(uint8_t c) {
  if (c == 0x23 || c == 0x61 || c == 0x63 || c == 0x65 || c == 0x6A || c == 0x34) return false;   // releases, stop
  if (c >= 0xA0) return false;   // reports, commissioning and its kind
  return true;
}

bool fresh(Seen* s, const Frame& f, uint32_t nowMs) {
  if (f.secLevel >= 2) {
    if (s->any && f.counter <= s->counter) return false;   // a repeat, or a replay
    s->counter = f.counter;
  } else {
    if (s->any && f.macSeq == s->macSeq && nowMs - s->atMs < 2000) return false;
    s->macSeq = f.macSeq;
  }
  s->atMs = nowMs;
  s->any = true;
  return true;
}

bool parseKey(const char* hex, uint8_t out[16]) { return aes::parseKey(hex, out); }

}  // namespace gp
}  // namespace gw
