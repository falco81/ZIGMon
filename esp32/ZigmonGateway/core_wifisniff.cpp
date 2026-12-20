// ZIGMon ESP32 Gateway - the Wi-Fi sniffer's 802.11 parsing (see core_wifisniff.h). Portable.
#include "core_wifisniff.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

namespace gw {
namespace wsniff {

namespace {

inline uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

// The Information Elements after `off`: fn(id, ext id (for id 255), data, len).
template <typename F>
void eachIe(const uint8_t* f, size_t n, size_t off, F fn) {
  while (off + 2 <= n) {
    uint8_t id = f[off], len = f[off + 1];
    if (off + 2 + len > n) break;
    const uint8_t* d = f + off + 2;
    if (id == 255 && len >= 1) fn(id, d[0], d + 1, (size_t)len - 1);
    else fn(id, (uint8_t)0, d, (size_t)len);
    off += 2 + (size_t)len;
  }
}

// RSN / WPA's AKM suites: what security they make.
struct Akm {
  bool psk = false, sae = false, owe = false, dot1x = false, suiteB = false;
};
void akmOf(const uint8_t* oui, uint8_t type, Akm* a) {
  static const uint8_t RSN_OUI[3] = {0x00, 0x0F, 0xAC}, WPA_OUI[3] = {0x00, 0x50, 0xF2};
  if (memcmp(oui, RSN_OUI, 3) != 0 && memcmp(oui, WPA_OUI, 3) != 0) return;
  switch (type) {
    case 1: case 3: case 5: a->dot1x = true; break;
    case 2: case 4: case 6: a->psk = true; break;
    case 8: case 9: case 24: case 25: a->sae = true; break;
    case 11: case 12: case 13: a->dot1x = true; a->suiteB = true; break;
    case 18: a->owe = true; break;
    default: break;
  }
}

// The RSN element (48): the AKMs and the PMF bits. False when it is too short to say.
bool parseRsn(const uint8_t* d, size_t len, Akm* a, bool* mfpc, bool* mfpr) {
  if (len < 8) return false;
  size_t o = 2 + 4;                       // version, group cipher
  uint16_t pc = le16(d + o);
  o += 2 + 4 * (size_t)pc;
  if (o + 2 > len) return true;           // no AKM list: PSK by default (802.11-2020 9.4.2.24.1)
  uint16_t ac = le16(d + o);
  o += 2;
  for (uint16_t i = 0; i < ac && o + 4 <= len; i++, o += 4) akmOf(d + o, d[o + 3], a);
  if (o + 2 <= len) {
    uint16_t cap = le16(d + o);
    *mfpr = (cap & 0x40) != 0;
    *mfpc = (cap & 0x80) != 0;
  }
  return true;
}

struct Oui {
  uint8_t o[3];
  uint8_t v;
};
const char* const VENDORS[] = {
    "Apple", "Samsung", "Google", "Amazon", "Xiaomi", "Espressif", "Raspberry Pi", "TP-Link", "Netgear", "ASUS",
    "Ubiquiti", "AVM (FRITZ!)", "Cisco", "Cisco Meraki", "Huawei", "Intel", "Sonos", "Signify (Philips Hue)",
    "Microsoft", "Nintendo", "Sony", "MikroTik", "D-Link", "Zyxel", "Synology", "LG", "OnePlus", "Realtek",
};
enum : uint8_t {
  V_APPLE, V_SAMSUNG, V_GOOGLE, V_AMAZON, V_XIAOMI, V_ESPRESSIF, V_RPI, V_TPLINK, V_NETGEAR, V_ASUS, V_UBNT, V_AVM,
  V_CISCO, V_MERAKI, V_HUAWEI, V_INTEL, V_SONOS, V_SIGNIFY, V_MS, V_NINTENDO, V_SONY, V_MIKROTIK, V_DLINK, V_ZYXEL,
  V_SYNOLOGY, V_LG, V_ONEPLUS, V_REALTEK,
};
// A compact table of common makers' OUIs (IEEE registry), in flash. A hint, not a complete list.
const Oui OUIS[] = {
    {{0x00, 0x03, 0x93}, V_APPLE}, {{0x00, 0x0A, 0x95}, V_APPLE}, {{0x00, 0x17, 0xF2}, V_APPLE}, {{0x00, 0x1C, 0xB3}, V_APPLE},
    {{0x00, 0x1E, 0xC2}, V_APPLE}, {{0x00, 0x25, 0x00}, V_APPLE}, {{0x28, 0xCF, 0xE9}, V_APPLE}, {{0x3C, 0x07, 0x54}, V_APPLE},
    {{0x40, 0xA6, 0xD9}, V_APPLE}, {{0x60, 0xFB, 0x42}, V_APPLE}, {{0x7C, 0xD1, 0xC3}, V_APPLE}, {{0x88, 0x66, 0xA5}, V_APPLE},
    {{0xA4, 0x5E, 0x60}, V_APPLE}, {{0xAC, 0xBC, 0x32}, V_APPLE}, {{0xD0, 0x23, 0xDB}, V_APPLE}, {{0xF0, 0xDC, 0xE2}, V_APPLE},
    {{0xF4, 0xF1, 0x5A}, V_APPLE}, {{0xBC, 0x52, 0xB7}, V_APPLE}, {{0xF0, 0x18, 0x98}, V_APPLE}, {{0x8C, 0x85, 0x90}, V_APPLE},
    {{0xDC, 0x2B, 0x2A}, V_APPLE}, {{0x14, 0x7D, 0xDA}, V_APPLE}, {{0x3C, 0x22, 0xFB}, V_APPLE},
    {{0x00, 0x12, 0x47}, V_SAMSUNG}, {{0x00, 0x16, 0x32}, V_SAMSUNG}, {{0x00, 0x1D, 0x25}, V_SAMSUNG}, {{0x5C, 0x0A, 0x5B}, V_SAMSUNG},
    {{0x8C, 0x77, 0x12}, V_SAMSUNG}, {{0x94, 0x35, 0x0A}, V_SAMSUNG}, {{0xBC, 0x72, 0xB1}, V_SAMSUNG}, {{0xF4, 0x7B, 0x5E}, V_SAMSUNG},
    {{0x38, 0x01, 0x95}, V_SAMSUNG}, {{0xE8, 0x50, 0x8B}, V_SAMSUNG}, {{0xCC, 0x07, 0xAB}, V_SAMSUNG}, {{0x50, 0x01, 0xBB}, V_SAMSUNG},
    {{0xF4, 0xF5, 0xD8}, V_GOOGLE}, {{0xF4, 0xF5, 0xE8}, V_GOOGLE}, {{0x54, 0x60, 0x09}, V_GOOGLE}, {{0x3C, 0x5A, 0xB4}, V_GOOGLE},
    {{0x1C, 0xF2, 0x9A}, V_GOOGLE}, {{0x00, 0x1A, 0x11}, V_GOOGLE}, {{0xA4, 0x77, 0x33}, V_GOOGLE}, {{0x48, 0xD6, 0xD5}, V_GOOGLE},
    {{0x74, 0xC2, 0x46}, V_AMAZON}, {{0xF0, 0x27, 0x2D}, V_AMAZON}, {{0x68, 0x37, 0xE9}, V_AMAZON}, {{0xFC, 0x65, 0xDE}, V_AMAZON},
    {{0x44, 0x65, 0x0D}, V_AMAZON}, {{0x84, 0xD6, 0xD0}, V_AMAZON}, {{0x40, 0xB4, 0xCD}, V_AMAZON}, {{0x0C, 0x47, 0xC9}, V_AMAZON},
    {{0xA0, 0x02, 0xDC}, V_AMAZON}, {{0x34, 0xD2, 0x70}, V_AMAZON},
    {{0x64, 0x09, 0x80}, V_XIAOMI}, {{0x28, 0x6C, 0x07}, V_XIAOMI}, {{0x34, 0xCE, 0x00}, V_XIAOMI}, {{0x78, 0x11, 0xDC}, V_XIAOMI},
    {{0x7C, 0x49, 0xEB}, V_XIAOMI}, {{0x50, 0xEC, 0x50}, V_XIAOMI}, {{0xF8, 0xA4, 0x5F}, V_XIAOMI}, {{0x58, 0x44, 0x98}, V_XIAOMI},
    {{0x04, 0xCF, 0x8C}, V_XIAOMI}, {{0x9C, 0x99, 0xA0}, V_XIAOMI},
    {{0x18, 0xFE, 0x34}, V_ESPRESSIF}, {{0x24, 0x0A, 0xC4}, V_ESPRESSIF}, {{0x24, 0x6F, 0x28}, V_ESPRESSIF}, {{0x30, 0xAE, 0xA4}, V_ESPRESSIF},
    {{0x3C, 0x71, 0xBF}, V_ESPRESSIF}, {{0x5C, 0xCF, 0x7F}, V_ESPRESSIF}, {{0x60, 0x01, 0x94}, V_ESPRESSIF}, {{0x7C, 0xDF, 0xA1}, V_ESPRESSIF},
    {{0x84, 0xF3, 0xEB}, V_ESPRESSIF}, {{0xA4, 0xCF, 0x12}, V_ESPRESSIF}, {{0xBC, 0xDD, 0xC2}, V_ESPRESSIF}, {{0xCC, 0x50, 0xE3}, V_ESPRESSIF},
    {{0xDC, 0x4F, 0x22}, V_ESPRESSIF}, {{0x68, 0xC6, 0x3A}, V_ESPRESSIF}, {{0xEC, 0xFA, 0xBC}, V_ESPRESSIF}, {{0x2C, 0x3A, 0xE8}, V_ESPRESSIF},
    {{0xA0, 0x20, 0xA6}, V_ESPRESSIF}, {{0x8C, 0xAA, 0xB5}, V_ESPRESSIF}, {{0xC4, 0x4F, 0x33}, V_ESPRESSIF}, {{0x58, 0xBF, 0x25}, V_ESPRESSIF},
    {{0x10, 0x52, 0x1C}, V_ESPRESSIF}, {{0x94, 0xB9, 0x7E}, V_ESPRESSIF}, {{0xE8, 0xDB, 0x84}, V_ESPRESSIF}, {{0x3C, 0x61, 0x05}, V_ESPRESSIF},
    {{0x34, 0x85, 0x18}, V_ESPRESSIF}, {{0x7C, 0x9E, 0xBD}, V_ESPRESSIF},
    {{0xB8, 0x27, 0xEB}, V_RPI}, {{0xDC, 0xA6, 0x32}, V_RPI}, {{0xE4, 0x5F, 0x01}, V_RPI}, {{0xD8, 0x3A, 0xDD}, V_RPI},
    {{0x28, 0xCD, 0xC1}, V_RPI}, {{0x2C, 0xCF, 0x67}, V_RPI},
    {{0x50, 0xC7, 0xBF}, V_TPLINK}, {{0x14, 0xCC, 0x20}, V_TPLINK}, {{0x60, 0xE3, 0x27}, V_TPLINK}, {{0xC0, 0x4A, 0x00}, V_TPLINK},
    {{0xF4, 0xF2, 0x6D}, V_TPLINK}, {{0xEC, 0x08, 0x6B}, V_TPLINK}, {{0x98, 0xDA, 0xC4}, V_TPLINK}, {{0xB0, 0x4E, 0x26}, V_TPLINK},
    {{0x30, 0xB5, 0xC2}, V_TPLINK}, {{0xA4, 0x2B, 0xB0}, V_TPLINK}, {{0x18, 0xA6, 0xF7}, V_TPLINK}, {{0x1C, 0x3B, 0xF3}, V_TPLINK},
    {{0x54, 0xAF, 0x97}, V_TPLINK}, {{0x00, 0x31, 0x92}, V_TPLINK},
    {{0x00, 0x14, 0x6C}, V_NETGEAR}, {{0x00, 0x1B, 0x2F}, V_NETGEAR}, {{0x00, 0x24, 0xB2}, V_NETGEAR}, {{0x20, 0x4E, 0x7F}, V_NETGEAR},
    {{0xA0, 0x40, 0xA0}, V_NETGEAR}, {{0xC4, 0x04, 0x15}, V_NETGEAR}, {{0x9C, 0x3D, 0xCF}, V_NETGEAR}, {{0x28, 0xC6, 0x8E}, V_NETGEAR},
    {{0x44, 0x94, 0xFC}, V_NETGEAR},
    {{0x00, 0x1A, 0x92}, V_ASUS}, {{0x00, 0x1F, 0xC6}, V_ASUS}, {{0x14, 0xDA, 0xE9}, V_ASUS}, {{0x2C, 0x56, 0xDC}, V_ASUS},
    {{0x30, 0x5A, 0x3A}, V_ASUS}, {{0xAC, 0x22, 0x0B}, V_ASUS}, {{0xF8, 0x32, 0xE4}, V_ASUS}, {{0x04, 0xD4, 0xC4}, V_ASUS},
    {{0x1C, 0x87, 0x2C}, V_ASUS},
    {{0x00, 0x15, 0x6D}, V_UBNT}, {{0x00, 0x27, 0x22}, V_UBNT}, {{0x04, 0x18, 0xD6}, V_UBNT}, {{0x24, 0xA4, 0x3C}, V_UBNT},
    {{0x44, 0xD9, 0xE7}, V_UBNT}, {{0x68, 0x72, 0x51}, V_UBNT}, {{0x78, 0x8A, 0x20}, V_UBNT}, {{0x80, 0x2A, 0xA8}, V_UBNT},
    {{0xB4, 0xFB, 0xE4}, V_UBNT}, {{0xDC, 0x9F, 0xDB}, V_UBNT}, {{0xF0, 0x9F, 0xC2}, V_UBNT}, {{0xFC, 0xEC, 0xDA}, V_UBNT},
    {{0x74, 0x83, 0xC2}, V_UBNT}, {{0xE0, 0x63, 0xDA}, V_UBNT},
    {{0x00, 0x04, 0x0E}, V_AVM}, {{0x00, 0x1C, 0x4A}, V_AVM}, {{0x00, 0x24, 0xFE}, V_AVM}, {{0x3C, 0xA6, 0x2F}, V_AVM},
    {{0x7C, 0xFF, 0x4D}, V_AVM}, {{0xC0, 0x25, 0x06}, V_AVM}, {{0xBC, 0x05, 0x43}, V_AVM}, {{0x2C, 0x91, 0xAB}, V_AVM},
    {{0x44, 0x4E, 0x6D}, V_AVM}, {{0x98, 0x9B, 0xCB}, V_AVM}, {{0xE0, 0x28, 0x6D}, V_AVM}, {{0x38, 0x10, 0xD5}, V_AVM},
    {{0xDC, 0x39, 0x6F}, V_AVM}, {{0x5C, 0x49, 0x79}, V_AVM},
    {{0x00, 0x40, 0x96}, V_CISCO}, {{0x00, 0x18, 0x0A}, V_MERAKI}, {{0x88, 0x15, 0x44}, V_MERAKI}, {{0xE0, 0x55, 0x3D}, V_MERAKI},
    {{0x00, 0xE0, 0xFC}, V_HUAWEI}, {{0x00, 0x18, 0x82}, V_HUAWEI}, {{0x00, 0x25, 0x9E}, V_HUAWEI}, {{0x28, 0x6E, 0xD4}, V_HUAWEI},
    {{0x48, 0x46, 0xFB}, V_HUAWEI}, {{0x70, 0x72, 0x3C}, V_HUAWEI}, {{0x80, 0xB6, 0x86}, V_HUAWEI}, {{0xAC, 0xE2, 0x15}, V_HUAWEI},
    {{0xE0, 0x24, 0x7F}, V_HUAWEI}, {{0x20, 0xF3, 0xA3}, V_HUAWEI},
    {{0x00, 0x1B, 0x21}, V_INTEL}, {{0x00, 0x13, 0xE8}, V_INTEL}, {{0x3C, 0xA9, 0xF4}, V_INTEL}, {{0x7C, 0x7A, 0x91}, V_INTEL},
    {{0x8C, 0x8D, 0x28}, V_INTEL}, {{0xA4, 0x34, 0xD9}, V_INTEL}, {{0xB4, 0x6B, 0xFC}, V_INTEL}, {{0xF8, 0x94, 0xC2}, V_INTEL},
    {{0x34, 0x13, 0xE8}, V_INTEL},
    {{0x00, 0x0E, 0x58}, V_SONOS}, {{0x5C, 0xAA, 0xFD}, V_SONOS}, {{0x78, 0x28, 0xCA}, V_SONOS}, {{0x94, 0x9F, 0x3E}, V_SONOS},
    {{0xB8, 0xE9, 0x37}, V_SONOS}, {{0x48, 0xA6, 0xB8}, V_SONOS}, {{0x54, 0x2A, 0x1B}, V_SONOS},
    {{0x00, 0x17, 0x88}, V_SIGNIFY}, {{0xEC, 0xB5, 0xFA}, V_SIGNIFY},
    {{0x28, 0x18, 0x78}, V_MS}, {{0x00, 0x50, 0xF2}, V_MS}, {{0x7C, 0x1E, 0x52}, V_MS},
    {{0x00, 0x09, 0xBF}, V_NINTENDO}, {{0x00, 0x1F, 0x32}, V_NINTENDO}, {{0x98, 0xB6, 0xE9}, V_NINTENDO}, {{0x7C, 0xBB, 0x8A}, V_NINTENDO},
    {{0xE8, 0x4E, 0xCE}, V_NINTENDO}, {{0x40, 0xF4, 0x07}, V_NINTENDO},
    {{0x00, 0x13, 0xA9}, V_SONY}, {{0x00, 0x1D, 0xBA}, V_SONY}, {{0x30, 0x17, 0xC8}, V_SONY}, {{0xFC, 0x0F, 0xE6}, V_SONY},
    {{0x70, 0x9E, 0x29}, V_SONY}, {{0x00, 0x04, 0x1F}, V_SONY},
    {{0x4C, 0x5E, 0x0C}, V_MIKROTIK}, {{0x64, 0xD1, 0x54}, V_MIKROTIK}, {{0x6C, 0x3B, 0x6B}, V_MIKROTIK}, {{0xB8, 0x69, 0xF4}, V_MIKROTIK},
    {{0xCC, 0x2D, 0xE0}, V_MIKROTIK}, {{0xD4, 0xCA, 0x6D}, V_MIKROTIK}, {{0xE4, 0x8D, 0x8C}, V_MIKROTIK}, {{0x2C, 0xC8, 0x1B}, V_MIKROTIK},
    {{0x74, 0x4D, 0x28}, V_MIKROTIK}, {{0x48, 0x8F, 0x5A}, V_MIKROTIK},
    {{0x00, 0x05, 0x5D}, V_DLINK}, {{0x00, 0x0D, 0x88}, V_DLINK}, {{0x00, 0x1B, 0x11}, V_DLINK}, {{0x1C, 0x7E, 0xE5}, V_DLINK},
    {{0x28, 0x10, 0x7B}, V_DLINK}, {{0x78, 0x54, 0x2E}, V_DLINK}, {{0xC8, 0xBE, 0x19}, V_DLINK}, {{0xB0, 0xC5, 0x54}, V_DLINK},
    {{0x00, 0x13, 0x49}, V_ZYXEL}, {{0x00, 0xA0, 0xC5}, V_ZYXEL}, {{0x5C, 0xF4, 0xAB}, V_ZYXEL}, {{0x40, 0x4A, 0x03}, V_ZYXEL},
    {{0xB8, 0xEC, 0xA3}, V_ZYXEL},
    {{0x00, 0x11, 0x32}, V_SYNOLOGY},
    {{0x00, 0x1E, 0x75}, V_LG}, {{0x10, 0x68, 0x3F}, V_LG}, {{0x88, 0xC9, 0xD0}, V_LG}, {{0xA8, 0x16, 0xB2}, V_LG}, {{0xCC, 0x2D, 0x8C}, V_LG},
    {{0x94, 0x65, 0x2D}, V_ONEPLUS}, {{0xC0, 0xEE, 0xFB}, V_ONEPLUS},
    {{0x00, 0xE0, 0x4C}, V_REALTEK},
};

}  // namespace

// ---- header ----------------------------------------------------------------------------------------

bool parseHeader(const uint8_t* f, size_t n, Header* h) {
  memset(h, 0, sizeof *h);
  if (!f || n < 10) return false;
  uint16_t fc = le16(f);
  h->type = (uint8_t)((fc >> 2) & 3);
  h->subtype = (uint8_t)((fc >> 4) & 0xF);
  h->toDs = (fc & 0x0100) != 0;
  h->fromDs = (fc & 0x0200) != 0;
  h->retry = (fc & 0x0800) != 0;
  h->prot = (fc & 0x4000) != 0;
  h->order = (fc & 0x8000) != 0;
  h->duration = le16(f + 2);
  h->a1 = f + 4;
  if (h->type == T_CTRL) {
    // CTS, ACK: 10 bytes; RTS, PS-Poll, BAR, BA, ...: a transmitter too
    if (h->subtype == CT_CTS || h->subtype == CT_ACK) { h->len = 10; return true; }
    if (n < 16) return false;
    h->a2 = f + 10;
    h->len = 16;
    return true;
  }
  if (n < 24) return false;
  h->a2 = f + 10;
  h->a3 = f + 16;
  h->seq = (uint16_t)(le16(f + 22) >> 4);
  size_t len = 24;
  if (h->type == T_DATA) {
    if (h->toDs && h->fromDs) {
      if (n < 30) return false;
      h->a4 = f + 24;
      len = 30;
    }
    h->qos = (h->subtype & 0x8) != 0;
    if (h->qos) len += 2;
  }
  // the HT Control field: Order set on a QoS data or a management frame
  if (h->order && (h->type == T_MGMT || h->qos)) len += 4;
  if (len > n) return false;
  h->len = (uint8_t)len;
  return true;
}

size_t headerLen(const uint8_t* f, size_t n) {
  Header h;
  return parseHeader(f, n, &h) ? h.len : 0;
}

size_t captureLen(const uint8_t* f, size_t n) {
  if (!f || n < 2) return 0;
  uint8_t type = (uint8_t)((f[0] >> 2) & 3);
  if (type == T_MGMT) return n < MGMT_CAP ? n : MGMT_CAP;
  if (type == T_CTRL) return n < 32 ? n : 32;
  if (type != T_DATA) return 0;
  size_t hl = headerLen(f, n);
  if (!hl) return n < 32 ? n : 32;
  size_t want = hl + LLC_LEN;
  return want < n ? want : n;
}

size_t keepLen(const uint8_t* f, size_t n, size_t cap) {
  if (!f || n < 2) return 0;
  uint8_t type = (uint8_t)((f[0] >> 2) & 3);
  size_t k;
  if (type == T_DATA) {
    k = headerLen(f, n);   // never a payload (and so never EAPOL key data)
    if (!k) k = n < 24 ? n : 24;
  } else if (type == T_MGMT || type == T_CTRL) {
    k = n;
  } else {
    return 0;
  }
  return k < cap ? k : cap;
}

const uint8_t* bssidOf(const Header& h) {
  if (h.type == T_MGMT) return h.a3;
  if (h.type != T_DATA) return nullptr;
  if (!h.toDs && !h.fromDs) return h.a3;
  if (h.toDs && !h.fromDs) return h.a1;
  if (!h.toDs && h.fromDs) return h.a2;
  return nullptr;
}

bool stationOf(const Header& h, const uint8_t** sta, const uint8_t** ap) {
  if (h.type != T_DATA) return false;
  if (h.toDs && !h.fromDs) { *sta = h.a2; *ap = h.a1; return true; }
  if (!h.toDs && h.fromDs) { *sta = h.a1; *ap = h.a2; return !isMulticast(h.a1); }
  return false;
}

bool isEapol(const uint8_t* f, size_t n) {
  Header h;
  if (!parseHeader(f, n, &h) || h.type != T_DATA || h.prot || (h.subtype & 0x4)) return false;   // null data: none
  if (n < (size_t)h.len + LLC_LEN) return false;
  static const uint8_t LLC[8] = {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8E};
  return memcmp(f + h.len, LLC, 8) == 0;
}

// ---- security -----------------------------------------------------------------------------------------

const char* secName(uint8_t s) {
  static const char* const N[] = {"Open", "WEP", "WPA", "WPA2", "WPA2/WPA3", "WPA3", "OWE"};
  return s <= SEC_OWE ? N[s] : "?";
}

uint8_t secRank(uint8_t s) {
  switch (s) {
    case SEC_OPEN: return 0;
    case SEC_WEP: return 1;
    case SEC_WPA: return 2;
    case SEC_OWE: return 3;
    case SEC_WPA2: return 3;
    case SEC_WPA2_WPA3: return 4;
    case SEC_WPA3: return 5;
    default: return 0;
  }
}

static void fillSsid(const uint8_t* d, size_t len, char out[33], uint8_t* outLen, bool* hidden) {
  if (len > 32) len = 32;
  bool allZero = true;
  for (size_t i = 0; i < len; i++)
    if (d[i]) allZero = false;
  *hidden = len == 0 || allZero;
  if (outLen) *outLen = (uint8_t)len;
  size_t k = 0;
  if (!*hidden)
    for (size_t i = 0; i < len; i++) out[k++] = d[i] < 0x20 || d[i] == 0x7F ? '?' : (char)d[i];
  out[k] = 0;
}

bool parseBeacon(const uint8_t* f, size_t n, ApInfo* a) {
  memset(a, 0, sizeof *a);
  a->stations = -1;
  a->chanUtil = -1;
  a->width = 20;
  Header h;
  if (!parseHeader(f, n, &h) || h.type != T_MGMT || (h.subtype != ST_BEACON && h.subtype != ST_PROBE_RESP)) return false;
  size_t off = h.len;
  if (n < off + 12) return false;
  a->beaconInt = le16(f + off + 8);
  a->capab = le16(f + off + 10);
  bool privacy = (a->capab & 0x0010) != 0;
  bool haveRsn = false, haveWpa = false, sawSsid = false;
  Akm akm, wpaAkm;
  bool mfpc = false, mfpr = false;
  uint8_t htPrimary = 0;
  bool cap40 = false, opSeen = false, op40 = false;
  uint16_t vhtWidth = 0;
  eachIe(f, n, off + 12, [&](uint8_t id, uint8_t ext, const uint8_t* d, size_t len) {
    switch (id) {
      case 0:
        if (!sawSsid) { fillSsid(d, len, a->ssid, &a->ssidLen, &a->hidden); sawSsid = true; }
        break;
      case 3:
        if (len >= 1) a->channel = d[0];
        break;
      case 7:
        if (len >= 2 && isalpha(d[0]) && isalpha(d[1])) { a->country[0] = (char)d[0]; a->country[1] = (char)d[1]; a->country[2] = 0; }
        break;
      case 11:
        if (len >= 3) { a->stations = (int16_t)le16(d); a->chanUtil = (int16_t)((d[2] * 100 + 127) / 255); }
        break;
      case 45:
        a->ht = true;
        if (len >= 2 && (le16(d) & 0x0002)) cap40 = true;   // 40 MHz supported (the operation IE says if used)
        if (len >= 7) {
          uint8_t s = 0;
          for (int i = 0; i < 4; i++)
            if (d[3 + i]) s++;
          a->streams = s;
        }
        break;
      case 61:
        if (len >= 2) {
          htPrimary = d[0];
          uint8_t off2 = d[1] & 3;
          opSeen = true;
          op40 = (d[1] & 4) && (off2 == 1 || off2 == 3);
        }
        break;
      case 191: a->vht = true; break;
      case 192:
        if (len >= 3) vhtWidth = d[0] == 1 ? (d[2] ? 160 : 80) : d[0] == 2 || d[0] == 3 ? 160 : 0;
        break;
      case 48:
        haveRsn = parseRsn(d, len, &akm, &mfpc, &mfpr) || haveRsn;
        break;
      case 221:
        if (len >= 4 && d[0] == 0x00 && d[1] == 0x50 && d[2] == 0xF2) {
          if (d[3] == 1) {   // WPA (v1): version, group cipher, pairwise list, AKM list
            haveWpa = true;
            size_t o = 4 + 2 + 4;
            if (o + 2 <= len) {
              uint16_t pc = le16(d + o);
              o += 2 + 4 * (size_t)pc;
              if (o + 2 <= len) {
                uint16_t ac = le16(d + o);
                o += 2;
                for (uint16_t i = 0; i < ac && o + 4 <= len; i++, o += 4) akmOf(d + o, d[o + 3], &wpaAkm);
              }
            }
          } else if (d[3] == 4) {
            a->wps = true;
          }
        }
        break;
      case 255:
        if (ext == 35) a->he = true;
        break;
      default: break;
    }
  });
  if (!sawSsid) { a->hidden = true; a->ssid[0] = 0; }
  if (!a->channel) a->channel = htPrimary;
  if (vhtWidth >= 80) a->width = vhtWidth;
  else if (cap40 && (!opSeen || op40)) a->width = 40;
  if (haveRsn) {
    if (!akm.psk && !akm.sae && !akm.owe && !akm.dot1x) akm.psk = true;
    a->pmfCapable = mfpc || mfpr;
    a->pmfRequired = mfpr;
    a->enterprise = akm.dot1x;
    if (akm.owe) a->sec = SEC_OWE;
    else if (akm.dot1x) a->sec = akm.suiteB || (mfpr && !akm.psk) ? SEC_WPA3 : SEC_WPA2;
    else if (akm.sae && akm.psk) a->sec = SEC_WPA2_WPA3;
    else if (akm.sae) a->sec = SEC_WPA3;
    else a->sec = SEC_WPA2;
  } else if (haveWpa) {
    a->sec = SEC_WPA;
    a->enterprise = wpaAkm.dot1x;
  } else {
    a->sec = privacy ? SEC_WEP : SEC_OPEN;
  }
  return true;
}

bool parseProbeReq(const uint8_t* f, size_t n, char out[33], bool* wildcard) {
  out[0] = 0;
  *wildcard = true;
  Header h;
  if (!parseHeader(f, n, &h) || h.type != T_MGMT || h.subtype != ST_PROBE_REQ) return false;
  bool got = false;
  eachIe(f, n, h.len, [&](uint8_t id, uint8_t, const uint8_t* d, size_t len) {
    if (id != 0 || got) return;
    got = true;
    bool hid;
    fillSsid(d, len, out, nullptr, &hid);
    *wildcard = hid;
  });
  return true;
}

uint16_t reasonCode(const uint8_t* f, size_t n) {
  Header h;
  if (!parseHeader(f, n, &h) || h.type != T_MGMT || (h.subtype != ST_DEAUTH && h.subtype != ST_DISASSOC)) return 0;
  if (n < (size_t)h.len + 2) return 0;
  return le16(f + h.len);
}

// ---- air time -----------------------------------------------------------------------------------------

uint32_t legacyKbps(uint8_t r) {
  // ESP-IDF's wifi_phy_rate_t for non-HT: 0-3 DSSS/CCK long preamble, 5-7 short, 8-15 OFDM
  static const uint32_t K[16] = {1000, 2000, 5500, 11000, 0, 2000, 5500, 11000, 48000, 24000, 12000, 6000, 54000, 36000, 18000, 9000};
  return r < 16 ? K[r] : 0;
}

uint32_t airtimeUs(uint16_t bytes, uint8_t sigMode, uint8_t rate, uint8_t mcs, bool cwb, bool sgi) {
  uint32_t bits = 8u * bytes;
  if (sigMode == 0) {
    uint32_t k = legacyKbps(rate);
    if (!k) k = 1000;
    if (rate < 8) {   // DSSS/CCK: a long (192 us) or short (96 us) preamble + PLCP header
      uint32_t pre = rate <= 3 ? 192 : 96;
      return pre + (bits * 1000 + k - 1) / k;
    }
    // OFDM: 20 us preamble + SIGNAL, 4 us symbols of 16 service + 6 tail bits + the data
    uint32_t perSym = k * 4 / 1000;   // bits per 4 us symbol
    uint32_t sym = (16 + bits + 6 + perSym - 1) / perSym;
    return 20 + 4 * sym;
  }
  if (sigMode == 4) {
    // (1.7.0) HE (Wi-Fi 6, heard by an ESP32-C5): its MCS is not in the frame's header the driver gives, so a
    // typical one, HE-MCS 7 one stream at 20 MHz (86 Mbit/s); the HE SU preamble is 36 us + one HE-LTF (8 us)
    const uint32_t k = 86000;
    return 44 + (uint32_t)(((uint64_t)(bits + 22) * 1000 + k - 1) / k);
  }
  // HT / VHT: the rate of one stream at 20 MHz, long GI (kbit/s), by MCS within a stream
  static const uint32_t S20[10] = {6500, 13000, 19500, 26000, 39000, 52000, 58500, 65000, 78000, 86700};
  uint8_t ss = (uint8_t)(sigMode == 1 ? mcs / 8 + 1 : 1);
  uint8_t m = (uint8_t)(sigMode == 1 ? mcs % 8 : (mcs > 9 ? 9 : mcs));
  if (ss > 4) ss = 4;
  uint64_t k = (uint64_t)S20[m] * ss;
  if (cwb) k = k * 27 / 13;          // 40 MHz: 108 instead of 52 data subcarriers
  if (sgi) k = k * 10 / 9;           // 3.6 us symbols instead of 4
  uint32_t pre = 36 + 4 * (uint32_t)(ss - 1);   // HT-mixed preamble: L-STF..HT-SIG, one HT-LTF per stream
  return pre + (uint32_t)(((uint64_t)(bits + 22) * 1000 + k - 1) / k);
}

// ---- addresses -----------------------------------------------------------------------------------------

bool isBroadcast(const uint8_t* m) {
  for (int i = 0; i < 6; i++)
    if (m[i] != 0xFF) return false;
  return true;
}

const char* vendorOf(const uint8_t* m) {
  if (!m || isRandomised(m) || isMulticast(m)) return nullptr;
  for (const Oui& o : OUIS)
    if (o.o[0] == m[0] && o.o[1] == m[1] && o.o[2] == m[2]) return VENDORS[o.v];
  return nullptr;
}

size_t vendorCount() { return sizeof OUIS / sizeof OUIS[0]; }
void vendorOui(size_t i, uint8_t out[3]) {
  if (i < vendorCount()) memcpy(out, OUIS[i].o, 3);
}

void macStr(const uint8_t* m, char out[18]) {
  snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

bool parseMac(const char* s, uint8_t out[6]) {
  if (!s) return false;
  int k = 0, nib = -1;
  for (const char* p = s; *p; p++) {
    char c = *p;
    int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (v < 0) {
      if ((c == ':' || c == '-' || c == '.') && nib < 0) continue;
      return false;
    }
    if (nib < 0) nib = v;
    else {
      if (k >= 6) return false;
      out[k++] = (uint8_t)(nib << 4 | v);
      nib = -1;
    }
  }
  return k == 6 && nib < 0;
}

}  // namespace wsniff
}  // namespace gw
