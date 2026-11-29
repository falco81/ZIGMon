// ZIGMon ESP32 Gateway - what a BLE device is (see ble_ident.h).
//
// Sources: Bluetooth SIG Assigned Numbers (company identifiers, member and service UUIDs, the
// Appearance values); Apple's iBeacon specification; Google's Eddystone and Fast Pair
// specifications; Microsoft's Swift Pair and Connected Devices Platform beacon documentation;
// the Apple Continuity messages as documented publicly (furiousMAC/continuity).
#include "ble_ident.h"

#include <stdio.h>
#include <string.h>

#include "blepresence_logic.h"
#include "blesense_parse.h"

namespace gw {
namespace bleid {

using bleadv::Ad;
using bleadv::Advert;

namespace {

struct Co {
  uint16_t id;
  const char* name;
};
// Common Bluetooth SIG company identifiers (sorted by id), short names. 0xEC88 is not assigned by
// the SIG: Govee's thermometers put it in their manufacturer data.
const Co kCompanies[] = {
    {0x0001, "Nokia"}, {0x0002, "Intel"}, {0x0006, "Microsoft"}, {0x0008, "Motorola"}, {0x000A, "Qualcomm"},
    {0x000D, "Texas Instruments"}, {0x000F, "Broadcom"}, {0x001D, "Qualcomm"}, {0x004C, "Apple"},
    {0x0055, "Plantronics"}, {0x0056, "Sony Ericsson"}, {0x0057, "Harman (JBL)"}, {0x0059, "Nordic Semiconductor"},
    {0x005D, "Realtek"}, {0x0067, "GN Hearing"}, {0x006B, "Polar"}, {0x0075, "Samsung"}, {0x0087, "Garmin"},
    {0x0089, "GN Hearing"}, {0x009E, "Bose"}, {0x009F, "Suunto"}, {0x00C4, "LG"}, {0x00CC, "Beats"},
    {0x00CD, "Microchip"}, {0x00CE, "Eve Systems"}, {0x00D1, "Polar"}, {0x00E0, "Google"}, {0x0103, "Bang & Olufsen"},
    {0x012D, "Sony"}, {0x0157, "Huami (Amazfit)"}, {0x015D, "Estimote"}, {0x0171, "Amazon"}, {0x018E, "Google"},
    {0x01AB, "Meta"}, {0x01DA, "Logitech"}, {0x01DD, "Philips"}, {0x01FD, "Kontakt.io"}, {0x0211, "Telink"},
    {0x022B, "Tesla"}, {0x027D, "Huawei"}, {0x02B2, "Oura"}, {0x02C5, "Lenovo"}, {0x02E5, "Espressif"},
    {0x02FF, "Silicon Labs"}, {0x0304, "Oura"}, {0x038F, "Xiaomi"}, {0x03FF, "Withings"}, {0x041E, "Dell"},
    {0x0494, "Sennheiser"}, {0x0499, "Ruuvi"}, {0x04F7, "Goodix"}, {0x0553, "Nintendo"}, {0x055D, "Valve"},
    {0x058E, "Meta"}, {0x05A7, "Sonos"}, {0x060F, "Signify (Philips Hue)"}, {0x065A, "Marshall"}, {0x067C, "Tile"},
    {0x068E, "Razer"}, {0x072F, "OnePlus"}, {0x075A, "Harman"}, {0x0781, "Qingping"}, {0x079A, "Oppo"},
    {0x07C9, "Skullcandy"}, {0x07D0, "Tuya"}, {0x0837, "vivo"}, {0x0870, "Wyze"}, {0x08A4, "Realme"},
    {0x08C3, "Chipolo"}, {0x0969, "SwitchBot"}, {0x09C6, "Honor"}, {0x0B27, "Aqara"}, {0x0BA9, "Shelly"},
    {0x0CC2, "Anker"}, {0x0CCB, "Nothing"}, {0x0E41, "ASUS"}, {0x10D1, "Acer"}, {0xEC88, "Govee"},
};

struct Svc {
  uint16_t uuid;
  const char* name;     // what it is, or nullptr (a vendor's own)
  const char* vendor;   // a member UUID's company, or nullptr (a SIG service)
};
// 16-bit service UUIDs: the SIG's services seen in advertisements, and member UUIDs of the
// vendors above (sorted by UUID).
const Svc kServices[] = {
    {0x1802, "Immediate alert", nullptr}, {0x1803, "Link loss", nullptr}, {0x1804, "TX power", nullptr},
    {0x1805, "Current time", nullptr}, {0x1808, "Glucose", nullptr}, {0x1809, "Health thermometer", nullptr},
    {0x180A, "Device information", nullptr}, {0x180D, "Heart rate", nullptr}, {0x180F, "Battery", nullptr},
    {0x1810, "Blood pressure", nullptr}, {0x1812, "HID", nullptr}, {0x1814, "Running speed", nullptr},
    {0x1816, "Cycling speed", nullptr}, {0x1818, "Cycling power", nullptr}, {0x1819, "Location", nullptr},
    {0x181A, "Environmental sensing", nullptr}, {0x181C, "User data", nullptr}, {0x181D, "Weight scale", nullptr},
    {0x1822, "Pulse oximeter", nullptr}, {0x1826, "Fitness machine", nullptr}, {0x183B, "Binary sensor", nullptr},
    {0x1844, "Volume control", nullptr}, {0x184E, "Audio stream control", nullptr}, {0x1850, "Published audio", nullptr},
    {0x1852, "Broadcast audio", nullptr}, {0x1853, "Common audio", nullptr}, {0x1854, "Hearing access", nullptr},
    {0xFCD2, "BTHome", "Shelly"}, {0xFD3D, nullptr, "SwitchBot"}, {0xFD5A, "SmartTag", "Samsung"},
    {0xFD6F, "Exposure notification", nullptr}, {0xFD84, nullptr, "Tile"}, {0xFDCD, nullptr, "Qingping"},
    {0xFE03, nullptr, "Amazon"}, {0xFE07, nullptr, "Sonos"}, {0xFE0F, nullptr, "Signify (Philips Hue)"},
    {0xFE1F, nullptr, "Garmin"}, {0xFE21, nullptr, "Bose"}, {0xFE2C, "Fast Pair", "Google"},
    {0xFE33, nullptr, "Chipolo"}, {0xFE35, nullptr, "Huawei"}, {0xFE36, nullptr, "Huawei"},
    {0xFE4B, nullptr, "Signify (Philips Hue)"}, {0xFE59, "Nordic DFU", "Nordic Semiconductor"},
    {0xFE61, nullptr, "Logitech"}, {0xFE65, nullptr, "Chipolo"}, {0xFE86, nullptr, "Huawei"},
    {0xFE95, "MiBeacon", "Xiaomi"}, {0xFE9A, nullptr, "Estimote"}, {0xFE9F, nullptr, "Google"},
    {0xFEAA, "Eddystone", "Google"}, {0xFEB2, nullptr, "Microsoft"}, {0xFEBE, nullptr, "Bose"},
    {0xFEE0, nullptr, "Huami (Amazfit)"}, {0xFEE1, nullptr, "Huami (Amazfit)"}, {0xFEEC, nullptr, "Tile"},
    {0xFEED, nullptr, "Tile"}, {0xFEEE, nullptr, "Polar"}, {0xFEEF, nullptr, "Polar"},
};

struct Look {
  uint16_t cat;      // the Appearance's category (value >> 6)
  const char* name;
  uint8_t c;         // Cat
};
const Look kAppearance[] = {
    {0x001, "Phone", CAT_PHONE}, {0x002, "Computer", CAT_COMPUTER}, {0x003, "Watch", CAT_WATCH},
    {0x004, "Clock", CAT_APPLIANCE}, {0x005, "Display", CAT_TV}, {0x006, "Remote control", CAT_INPUT},
    {0x007, "Eye-glasses", CAT_WATCH}, {0x008, "Tag", CAT_TAG}, {0x009, "Keyring", CAT_TAG},
    {0x00A, "Media player", CAT_AUDIO}, {0x00B, "Barcode scanner", CAT_INPUT}, {0x00C, "Thermometer", CAT_SENSOR},
    {0x00D, "Heart rate sensor", CAT_HEALTH}, {0x00E, "Blood pressure", CAT_HEALTH}, {0x00F, "Input device", CAT_INPUT},
    {0x010, "Glucose meter", CAT_HEALTH}, {0x011, "Running sensor", CAT_HEALTH}, {0x012, "Cycling sensor", CAT_HEALTH},
    {0x013, "Control device", CAT_INPUT}, {0x014, "Network device", CAT_APPLIANCE}, {0x015, "Sensor", CAT_SENSOR},
    {0x016, "Light fixture", CAT_LIGHT}, {0x017, "Fan", CAT_APPLIANCE}, {0x018, "HVAC", CAT_APPLIANCE},
    {0x019, "Air conditioning", CAT_APPLIANCE}, {0x01A, "Humidifier", CAT_APPLIANCE}, {0x01B, "Heating", CAT_APPLIANCE},
    {0x01C, "Access control", CAT_APPLIANCE}, {0x01D, "Motorized device", CAT_APPLIANCE}, {0x01E, "Power device", CAT_APPLIANCE},
    {0x01F, "Light source", CAT_LIGHT}, {0x020, "Window covering", CAT_APPLIANCE}, {0x021, "Audio sink", CAT_AUDIO},
    {0x022, "Audio source", CAT_AUDIO}, {0x023, "Vehicle", CAT_APPLIANCE}, {0x024, "Domestic appliance", CAT_APPLIANCE},
    {0x025, "Headphones", CAT_AUDIO}, {0x027, "AV equipment", CAT_TV}, {0x028, "Display equipment", CAT_TV},
    {0x029, "Hearing aid", CAT_AUDIO}, {0x02A, "Gaming", CAT_INPUT}, {0x031, "Pulse oximeter", CAT_HEALTH},
    {0x032, "Weight scale", CAT_HEALTH}, {0x034, "Glucose monitor", CAT_HEALTH}, {0x051, "Outdoor sports", CAT_WATCH},
};

void copy(char* out, size_t cap, const char* s) {
  if (!cap) return;
  snprintf(out, cap, "%s", s ? s : "");
}

void addSvc(Ident* id, uint16_t u) {
  for (uint8_t i = 0; i < id->nSvc; i++)
    if (id->svc[i] == u) return;
  if (id->nSvc < MAX_SVC) id->svc[id->nSvc++] = u;
}
bool hasSvc(const Ident* id, uint16_t u) {
  for (uint8_t i = 0; i < id->nSvc; i++)
    if (id->svc[i] == u) return true;
  return false;
}

// Valid UTF-8 (no overlongs, no surrogates), cut on a character boundary; control characters and
// invalid bytes as '?'.
void cleanText(const uint8_t* p, size_t n, char* out, size_t cap) {
  size_t o = 0;
  for (size_t i = 0; i < n && o + 1 < cap;) {
    uint8_t c = p[i];
    size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    bool ok = len > 0 && i + len <= n;
    if (ok && len > 1) {
      for (size_t k = 1; k < len; k++) ok = ok && (p[i + k] & 0xC0) == 0x80;
      if (ok) {
        uint32_t cp = len == 2 ? (c & 0x1Fu) : len == 3 ? (c & 0x0Fu) : (c & 0x07u);
        for (size_t k = 1; k < len; k++) cp = (cp << 6) | (p[i + k] & 0x3Fu);
        ok = (len == 2 && cp >= 0x80) || (len == 3 && cp >= 0x800 && (cp < 0xD800 || cp > 0xDFFF)) ||
             (len == 4 && cp >= 0x10000 && cp <= 0x10FFFF);
      }
    }
    if (!ok) { out[o++] = '?'; i++; continue; }
    if (len == 1) {
      if (c == 0) break;                         // a NUL-padded name ends here
      out[o++] = (c < 0x20 || c == 0x7F) ? '?' : (char)c;
      i++;
      continue;
    }
    if (o + len + 1 > cap) break;                // never half a character
    memcpy(out + o, p + i, len);
    o += len;
    i += len;
  }
  out[o] = 0;
  while (o && out[o - 1] == ' ') out[--o] = 0;   // trailing blanks
}

void setKind(Ident* id, uint8_t kind, uint8_t cat, const char* what) {
  id->kind = kind;
  if (cat != CAT_UNKNOWN) id->cat = cat;
  copy(id->what, sizeof id->what, what);
  id->detail[0] = 0;
}

// ---- Eddystone (service data 0xFEAA) --------------------------------------------------------------
bool eddystone(const Advert& a, Ident* id) {
  const uint8_t* p;
  size_t n;
  if (!bleadv::serviceData16(a, 0xFEAA, &p, &n) || n < 1) return false;
  const uint8_t frame = p[0];
  if (frame == 0x00 && n >= 18) {                              // UID: tx, namespace 10, instance 6
    setKind(id, K_EDDYSTONE, CAT_BEACON, "Eddystone UID");
    snprintf(id->detail, sizeof id->detail, "ns %02x%02x%02x%02x\xE2\x80\xA6 inst %02x%02x%02x%02x%02x%02x", p[2], p[3], p[4],
             p[5], p[12], p[13], p[14], p[15], p[16], p[17]);
    id->tx = (int8_t)p[1];
    id->flags |= F_TX;
    return true;
  }
  if (frame == 0x10 && n >= 3) {                               // URL: tx, scheme, encoded URL
    static const char* const scheme[] = {"http://www.", "https://www.", "http://", "https://"};
    static const char* const exp[] = {".com/", ".org/", ".edu/", ".net/", ".info/", ".biz/", ".gov/",
                                      ".com", ".org", ".edu", ".net", ".info", ".biz", ".gov"};
    setKind(id, K_EDDYSTONE, CAT_BEACON, "Eddystone URL");
    char url[80];
    size_t o = 0;
    url[0] = 0;
    if (p[2] < 4) o = (size_t)snprintf(url, sizeof url, "%s", scheme[p[2]]);
    for (size_t i = 3; i < n && o + 1 < sizeof url; i++) {
      uint8_t c = p[i];
      const char* add = c < 14 ? exp[c] : nullptr;
      if (add) {
        int k = snprintf(url + o, sizeof url - o, "%s", add);
        if (k < 0) break;
        o += (size_t)k;
        if (o >= sizeof url) { o = sizeof url - 1; break; }
      } else {
        url[o++] = (c > 0x20 && c < 0x7F) ? (char)c : '?';
        url[o] = 0;
      }
    }
    url[o < sizeof url ? o : sizeof url - 1] = 0;
    copy(id->detail, sizeof id->detail, url);
    id->tx = (int8_t)p[1];
    id->flags |= F_TX;
    return true;
  }
  if (frame == 0x20 && n >= 14 && p[1] == 0x00) {              // TLM (unencrypted): battery mV, temperature 8.8
    setKind(id, K_EDDYSTONE, CAT_BEACON, "Eddystone TLM");
    const unsigned mv = bleadv::be16(p + 2);
    const int16_t t = (int16_t)bleadv::be16(p + 4);
    if (t == (int16_t)0x8000)
      snprintf(id->detail, sizeof id->detail, "battery %u.%02u V", mv / 1000, (mv % 1000) / 10);
    else
      snprintf(id->detail, sizeof id->detail, "battery %u.%02u V \xC2\xB7 %.1f \xC2\xB0" "C", mv / 1000, (mv % 1000) / 10, t / 256.0);
    return true;
  }
  if (frame == 0x30) {
    setKind(id, K_EDDYSTONE, CAT_BEACON, "Eddystone EID");
    return true;
  }
  setKind(id, K_EDDYSTONE, CAT_BEACON, "Eddystone");
  return true;
}

// ---- Apple Continuity (manufacturer data 0x004C: type, length, data ...) ----------------------------
const char* airpodsModel(uint16_t m) {
  switch (m) {
    case 0x0220: return "AirPods";
    case 0x0F20: return "AirPods (2nd gen)";
    case 0x1320: return "AirPods (3rd gen)";
    case 0x0E20: return "AirPods Pro";
    case 0x1420: return "AirPods Pro 2";
    case 0x0A20: return "AirPods Max";
    case 0x0320: return "Powerbeats3";
    case 0x0520: return "BeatsX";
    case 0x0620: return "Beats Solo3";
    case 0x0920: return "Beats Studio3";
    case 0x0B20: return "Powerbeats Pro";
    case 0x0C20: return "Beats Solo Pro";
    case 0x1020: return "Beats Flex";
    case 0x1120: return "Beats Studio Buds";
    default: return nullptr;
  }
}

bool apple(const uint8_t* p, size_t n, Ident* id) {
  // the most telling message of the packet wins
  int best = -1, bestRank = 0;
  const uint8_t* bp = nullptr;
  uint8_t blen = 0;
  for (size_t i = 0; i + 2 <= n;) {
    const uint8_t type = p[i], len = p[i + 1];
    if (i + 2 + len > n) break;
    int rank = type == 0x12 ? 9 : type == 0x07 ? 8 : type == 0x09 ? 7 : type == 0x06 ? 6 : type == 0x0B ? 5 :
               type == 0x10 ? 4 : type == 0x0C ? 3 : type == 0x0F ? 2 : 1;
    if (rank > bestRank) { bestRank = rank; best = type; bp = p + i + 2; blen = len; }
    i += 2 + len;
  }
  if (best < 0) {
    setKind(id, K_APPLE, CAT_UNKNOWN, "Apple device");
    return true;
  }
  switch (best) {
    case 0x12:
      setKind(id, K_FINDMY, CAT_TAG, "AirTag / Find My");
      copy(id->detail, sizeof id->detail, blen >= 25 ? "Find My, away from its owner" : "Find My, near its owner");
      break;
    case 0x07: {
      const char* m = blen >= 3 ? airpodsModel(bleadv::be16(bp + 1)) : nullptr;
      setKind(id, K_AIRPODS, CAT_AUDIO, m ? m : "AirPods / Beats");
      break;
    }
    case 0x09: setKind(id, K_APPLE, CAT_TV, "AirPlay target"); break;
    case 0x06: setKind(id, K_APPLE, CAT_APPLIANCE, "HomeKit accessory"); break;
    case 0x0B: setKind(id, K_APPLE, CAT_WATCH, "Apple Watch"); break;
    case 0x10: setKind(id, K_APPLE, CAT_PHONE, "Apple device (nearby info)"); break;
    case 0x0C: setKind(id, K_APPLE, CAT_PHONE, "Apple device (Handoff)"); break;
    case 0x0F: setKind(id, K_APPLE, CAT_PHONE, "Apple device (nearby action)"); break;
    case 0x05: setKind(id, K_APPLE, CAT_PHONE, "Apple device (AirDrop)"); break;
    case 0x0D: case 0x0E: setKind(id, K_APPLE, CAT_PHONE, "Apple device (hotspot)"); break;
    default: setKind(id, K_APPLE, CAT_UNKNOWN, "Apple device"); break;
  }
  return true;
}

// ---- Microsoft (manufacturer data 0x0006) ---------------------------------------------------------------
bool microsoft(const uint8_t* p, size_t n, Ident* id) {
  if (n >= 3 && p[0] == 0x03) {                    // Swift Pair: beacon 03, sub-scenario, RSSI, [address, CoD,] name
    setKind(id, K_SWIFTPAIR, CAT_UNKNOWN, "Swift Pair accessory");
    size_t at = p[1] == 0x00 ? 3 : p[1] == 0x01 ? 12 : p[1] == 0x02 ? 6 : n;
    if (at < n && !id->name[0]) cleanText(p + at, n - at, id->name, sizeof id->name);
    return true;
  }
  if (n >= 2 && p[0] == 0x01) {                    // Connected Devices Platform: scenario 01, version | device type
    const uint8_t t = p[1] & 0x1F;
    const char* w = t == 1 ? "Xbox" : (t == 9 || t == 13) ? "Windows PC" : t == 14 ? "Surface Hub" : t == 11 ? "Windows phone"
                  : (t == 6 || t == 7) ? "iPhone / iPad (Microsoft app)" : t == 8 ? "Android phone (Microsoft app)" : "Windows device";
    setKind(id, K_MS_CDP, t == 1 ? CAT_TV : (t >= 6 && t <= 8) || t == 11 ? CAT_PHONE : CAT_COMPUTER, w);
    return true;
  }
  return false;
}

// ---- the blesense formats ----------------------------------------------------------------------------
bool sensor(const Advert& a, Ident* id) {
  blesense::Reading r;
  if (!blesense::parse(a, &r)) return false;
  const char* src = r.format == blesense::F_ATC ? "ATC" : r.format == blesense::F_PVVX ? "PVVX" : r.format == blesense::F_BTHOME ? "BTHome" : nullptr;
  char model[28];
  if (r.format == blesense::F_SWITCHBOT) snprintf(model, sizeof model, "SwitchBot %.17s", r.model);
  else if (r.format == blesense::F_GOVEE) snprintf(model, sizeof model, "Govee %.21s", r.model);
  else if (r.format == blesense::F_MIBEACON) snprintf(model, sizeof model, "Xiaomi %.20s", r.model);
  else snprintf(model, sizeof model, "%.27s", src ? src : r.model);
  const bool plant = (r.have & (blesense::Q_MOIST | blesense::Q_COND)) != 0 || strcmp(r.model, "HHCCJCY01") == 0;
  const char* word = plant ? "Plant sensor" : r.encrypted || !(r.have & blesense::Q_TEMP) ? "Sensor" : "Thermometer";
  // (1.3.0) what it does, from what it sends: a button, a motion or a door/window sensor
  if (r.nButtons || r.hasDimmer) word = "Button";
  else if (r.binHave & (1u << blesense::B_MOTION)) word = "Motion sensor";
  else if (r.binHave & ((1u << blesense::B_WINDOW) | (1u << blesense::B_DOOR) | (1u << blesense::B_OPENING))) word = "Door/window sensor";
  char w[40];
  // (1.3.0) a Shelly BLU device by its own model name ("Shelly BLU H&T"), not "Thermometer (BTHome)"
  if (strncmp(r.model, "Shelly ", 7) == 0) snprintf(w, sizeof w, "%.39s", r.model);
  else snprintf(w, sizeof w, "%.18s (%.18s)", word, model);
  setKind(id, K_SENSOR, CAT_SENSOR, w);
  blesense::summary(r, id->detail, sizeof id->detail);
  return true;
}

uint8_t svcCat(uint16_t u) {
  switch (u) {
    case 0x180D: case 0x1810: case 0x1808: case 0x1822: case 0x181D: case 0x1814: case 0x1816: case 0x1818: return CAT_HEALTH;
    case 0x1812: return CAT_INPUT;
    case 0x181A: case 0x1809: return CAT_SENSOR;
    case 0x184E: case 0x1850: case 0x1852: case 0x1853: case 0x1844: case 0x1854: return CAT_AUDIO;
    case 0xFE0F: case 0xFE4B: return CAT_LIGHT;
    default: return CAT_UNKNOWN;
  }
}

template <class T, size_t N>
const T* findById(const T (&tab)[N], uint16_t key, uint16_t T::*field) {
  size_t lo = 0, hi = N;
  while (lo < hi) {
    size_t mid = (lo + hi) / 2;
    if (tab[mid].*field < key) lo = mid + 1;
    else hi = mid;
  }
  return lo < N && tab[lo].*field == key ? &tab[lo] : nullptr;
}

}  // namespace

uint8_t addrKind(uint8_t addrType, const uint8_t mac[6]) {
  if (addrType == 0) return ADDR_PUBLIC;
  const uint8_t top = mac[0] >> 6;
  return top == 3 ? ADDR_STATIC : top == 1 ? ADDR_RPA : top == 0 ? ADDR_NRPA : ADDR_STATIC;   // 10: reserved
}
const char* addrKindName(uint8_t k) {
  static const char* const N[] = {"public", "static", "rpa", "nrpa"};
  return k < 4 ? N[k] : "public";
}
const char* catName(uint8_t c) {
  static const char* const N[] = {"unknown", "phone", "computer", "watch", "audio", "keyboard", "mouse", "input",
                                  "tag", "sensor", "beacon", "tv", "light", "health", "appliance"};
  return c < CAT_COUNT ? N[c] : "unknown";
}
const char* kindName(uint8_t k) {
  static const char* const N[] = {"", "ibeacon", "eddystone", "apple", "airpods", "findmy", "swiftpair", "ms_cdp",
                                  "fastpair", "smarttag", "tile", "chipolo", "exposure", "sensor"};
  return k < K_COUNT ? N[k] : "";
}

const char* companyName(uint16_t id) {
  const Co* c = findById(kCompanies, id, &Co::id);
  return c ? c->name : nullptr;
}
const char* serviceName(uint16_t uuid) {
  const Svc* s = findById(kServices, uuid, &Svc::uuid);
  return s ? s->name : nullptr;
}
const char* serviceVendor(uint16_t uuid) {
  const Svc* s = findById(kServices, uuid, &Svc::uuid);
  return s ? s->vendor : nullptr;
}
const char* appearanceName(uint16_t a) {
  const uint16_t c = a >> 6, sub = a & 0x3F;
  if (c == 0x00F) {
    static const char* const H[] = {"Input device", "Keyboard", "Mouse", "Joystick", "Gamepad", "Drawing tablet",
                                    "Card reader", "Digital pen", "Barcode scanner", "Touchpad", "Presentation remote"};
    return sub < 11 ? H[sub] : "Input device";
  }
  if (c == 0x003 && sub == 0x01) return "Sports watch";
  if (c == 0x003 && sub == 0x02) return "Smartwatch";
  if (c == 0x002 && sub == 0x0F) return "Tablet";
  if (c == 0x025 && sub == 0x01) return "Earbud";
  for (const Look& l : kAppearance)
    if (l.cat == c) return l.name;
  return nullptr;
}
uint8_t appearanceCat(uint16_t a) {
  const uint16_t c = a >> 6, sub = a & 0x3F;
  if (c == 0x00F) return sub == 1 ? CAT_KEYBOARD : sub == 2 ? CAT_MOUSE : CAT_INPUT;
  for (const Look& l : kAppearance)
    if (l.cat == c) return l.c;
  return CAT_UNKNOWN;
}

void reset(Ident* id) {
  memset(id, 0, sizeof *id);
}

bool localName(const Advert& a, char* out, size_t cap, bool* complete) {
  if (!cap) return false;
  out[0] = 0;
  const uint8_t* shortP = nullptr;
  uint8_t shortN = 0;
  size_t pos = 0;
  Ad ad;
  while (bleadv::next(a.data, a.len, &pos, &ad)) {
    if (ad.type == 0x09 && ad.n) {
      cleanText(ad.p, ad.n, out, cap < IDENT_NAME_MAX + 1 ? cap : IDENT_NAME_MAX + 1);
      if (out[0]) { if (complete) *complete = true; return true; }
    }
    if (ad.type == 0x08 && ad.n && !shortP) { shortP = ad.p; shortN = ad.n; }
  }
  if (shortP) {
    cleanText(shortP, shortN, out, cap < IDENT_NAME_MAX + 1 ? cap : IDENT_NAME_MAX + 1);
    if (complete) *complete = false;
    return out[0] != 0;
  }
  return false;
}

void identify(const Advert& a, Ident* id) {
  id->addr = addrKind(a.addrType, a.mac);
  // the name: a complete one replaces a shortened one, never the other way round
  char nm[IDENT_NAME_MAX + 1];
  bool complete = false;
  if (localName(a, nm, sizeof nm, &complete) && (!id->name[0] || (complete && !(id->flags & F_NAME_COMPLETE)))) {
    copy(id->name, sizeof id->name, nm);
    if (complete) id->flags |= F_NAME_COMPLETE;
  }
  // the plain fields
  const uint8_t* mfr = nullptr;
  uint8_t mfrN = 0;
  size_t pos = 0;
  Ad ad;
  while (bleadv::next(a.data, a.len, &pos, &ad)) {
    switch (ad.type) {
      case 0x02: case 0x03:                                // 16-bit service UUIDs
        for (uint8_t i = 0; i + 2 <= ad.n; i += 2) addSvc(id, bleadv::le16(ad.p + i));
        break;
      case 0x16:                                           // service data, 16-bit UUID
        if (ad.n >= 2) addSvc(id, bleadv::le16(ad.p));
        break;
      case 0x0A:                                           // TX power level
        if (ad.n >= 1) { id->tx = (int8_t)ad.p[0]; id->flags |= F_TX; }
        break;
      case 0x19:                                           // Appearance
        if (ad.n >= 2) { id->appearance = bleadv::le16(ad.p); id->flags |= F_APPEARANCE; }
        break;
      case 0xFF:                                           // manufacturer data
        if (ad.n >= 2 && !mfr) {
          id->company = bleadv::le16(ad.p);
          id->flags |= F_COMPANY;
          mfr = ad.p + 2;
          mfrN = (uint8_t)(ad.n - 2);
        }
        break;
      default: break;
    }
  }
  // what it is: the first that fits
  blepresence::Ibeacon ib;
  const uint16_t co = (id->flags & F_COMPANY) ? id->company : 0xFFFF;
  if (blepresence::parseIbeacon(a, &ib)) {
    setKind(id, K_IBEACON, CAT_BEACON, "iBeacon");
    char u[37];
    blepresence::uuidStr(ib.uuid, u);
    snprintf(id->detail, sizeof id->detail, "%.8s\xE2\x80\xA6 major %u minor %u \xC2\xB7 %d dBm at 1 m", u, ib.major, ib.minor, ib.txPower);
  } else if (eddystone(a, id)) {
  } else if (sensor(a, id)) {
  } else if (co == 0x004C && mfr) {
    apple(mfr, mfrN, id);
  } else if (co == 0x0006 && mfr && microsoft(mfr, mfrN, id)) {
  } else if (hasSvc(id, 0xFE2C)) {
    const uint8_t* p;
    size_t n;
    setKind(id, K_FASTPAIR, CAT_AUDIO, "Fast Pair device");
    if (bleadv::serviceData16(a, 0xFE2C, &p, &n) && n == 3)
      snprintf(id->detail, sizeof id->detail, "model %02X%02X%02X, pairing mode", p[0], p[1], p[2]);
  } else if (hasSvc(id, 0xFD5A)) {
    setKind(id, K_SMARTTAG, CAT_TAG, "Samsung SmartTag");
  } else if (hasSvc(id, 0xFEED) || hasSvc(id, 0xFEEC) || hasSvc(id, 0xFD84)) {
    setKind(id, K_TILE, CAT_TAG, "Tile tracker");
  } else if (hasSvc(id, 0xFE33) || hasSvc(id, 0xFE65)) {
    setKind(id, K_CHIPOLO, CAT_TAG, "Chipolo tracker");
  } else if (hasSvc(id, 0xFD6F)) {
    setKind(id, K_EXPOSURE, CAT_PHONE, "Phone (COVID app)");
    copy(id->detail, sizeof id->detail, "exposure notification");
  }
  // a category from the Appearance or the services when the kind gave none
  if (id->cat == CAT_UNKNOWN && (id->flags & F_APPEARANCE)) id->cat = appearanceCat(id->appearance);
  for (uint8_t i = 0; id->cat == CAT_UNKNOWN && i < id->nSvc; i++) id->cat = svcCat(id->svc[i]);
}

const char* maker(const Ident& id, int32_t* rawId) {
  if (rawId) *rawId = -1;
  if (id.flags & F_COMPANY) {
    const char* n = companyName(id.company);
    // Govee's H5101/H5102 and others put 0x0001 (Nokia) in their data: the name says Govee
    if (n && id.company != 0x0001) return n;
  }
  for (uint8_t i = 0; i < id.nSvc; i++) {
    const char* v = serviceVendor(id.svc[i]);
    if (v) return v;
  }
  if (id.kind == K_SENSOR) {
    if (strstr(id.what, "(Xiaomi") || strstr(id.what, "(PVVX") || strstr(id.what, "(ATC")) return "Xiaomi";
    if (strstr(id.what, "(Govee")) return "Govee";
    if (strstr(id.what, "(SwitchBot")) return "SwitchBot";
  }
  if (strncmp(id.name, "GVH", 3) == 0 || strncmp(id.name, "Govee", 5) == 0 || strncmp(id.name, "ihoment", 7) == 0) return "Govee";
  if ((id.flags & F_COMPANY) && id.company == 0x0001) return "Nokia";
  if ((id.flags & F_COMPANY) && rawId) *rawId = id.company;
  return nullptr;
}

void title(const Ident& id, char* out, size_t cap) {
  if (!cap) return;
  if (id.name[0]) { copy(out, cap, id.name); return; }
  if (id.what[0]) { copy(out, cap, id.what); return; }
  const char* m = maker(id);
  if (m) { snprintf(out, cap, "%s device", m); return; }
  out[0] = 0;
}

}  // namespace bleid
}  // namespace gw
