// ZIGMon ESP32 Gateway - BLE sensor formats (portable). Written from the formats as their
// projects document them (the layouts are summarised next to each decoder); no code was taken
// from those projects.
#include "blesense_parse.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace blesense {

using bleadv::Advert;
using bleadv::be16;
using bleadv::be24;
using bleadv::le16;
using bleadv::le24;

namespace {

const char* const kFormats[] = {"auto", "atc1441", "pvvx", "mibeacon", "switchbot", "govee", "bthome"};
const char* const kFormatLabels[] = {"Any", "ATC1441 firmware", "PVVX firmware", "Xiaomi MiBeacon", "SwitchBot", "Govee", "BTHome v2"};
const char* const kKeys[] = {"temperature", "humidity", "battery", "voltage", "moisture", "conductivity", "illuminance"};
const char* const kLabels[] = {"Temperature", "Humidity", "Battery", "Voltage", "Moisture", "Conductivity", "Illuminance"};
const char* const kUnits[] = {"\xC2\xB0" "C", "%", "%", "V", "%", "\xC2\xB5S/cm", "lx"};
const uint8_t kDecimals[] = {2, 2, 0, 3, 0, 0, 0};

void put(Reading* r, int q, float v) {
  r->v[q] = v;
  r->have |= (uint8_t)(1u << q);
}
enum { I_TEMP = 0, I_HUM, I_BATT, I_VOLT, I_MOIST, I_COND, I_LUX };

void start(Reading* r, uint8_t f, const char* model) {
  memset(r, 0, sizeof *r);
  r->format = f;
  snprintf(r->model, sizeof r->model, "%s", model ? model : "");
}

// ---- ATC1441 / PVVX: service data 0x181A ---------------------------------------------------------
// ATC1441 (atc1441/ATC_MiThermometer, "Advertising format of the custom firmware"): 13 bytes,
//   MAC[6] in the printed order, temperature int16 BE in 0.1 °C, humidity uint8 %, battery uint8 %,
//   battery uint16 BE in mV, a frame counter.
// PVVX (pvvx/ATC_MiThermometer, "Custom format", all little-endian): 15 bytes,
//   MAC[6] lowest byte first, temperature int16 in 0.01 °C, humidity uint16 in 0.01 %,
//   battery uint16 in mV, battery uint8 %, a measurement counter, flags.
// An 11-byte (or 8-byte) 0x181A frame is the PVVX/ATC encrypted format: recognised, not readable.
bool atcPvvx(const Advert& a, Reading* r) {
  const uint8_t* p;
  size_t n;
  if (!bleadv::serviceData16(a, 0x181A, &p, &n)) return false;
  if (n == 13) {
    start(r, F_ATC, "LYWSD03MMC");
    put(r, I_TEMP, (int16_t)be16(p + 6) / 10.0f);
    put(r, I_HUM, p[8]);
    put(r, I_BATT, p[9]);
    put(r, I_VOLT, be16(p + 10) / 1000.0f);
    return true;
  }
  if (n == 15) {
    start(r, F_PVVX, "LYWSD03MMC");
    put(r, I_TEMP, (int16_t)le16(p + 6) / 100.0f);
    put(r, I_HUM, le16(p + 8) / 100.0f);
    put(r, I_VOLT, le16(p + 10) / 1000.0f);
    put(r, I_BATT, p[12]);
    return true;
  }
  if (n == 11 || n == 8) {
    start(r, F_PVVX, "LYWSD03MMC");
    r->encrypted = true;
    return true;
  }
  return false;
}

// ---- Xiaomi MiBeacon: service data 0xFE95 --------------------------------------------------------
// Frame control uint16 LE (bit 3 encrypted, bit 4 MAC included, bit 5 capability included, bit 6
// object included, bits 12-15 the version), product id uint16 LE, frame counter uint8, then the
// MAC (6 bytes, lowest first) if bit 4, a capability byte if bit 5 (from version 4 on, capability
// bit 5 adds two I/O capability bytes), then objects: id uint16 LE, length uint8, the value LE.
const char* miModel(uint16_t pid) {
  switch (pid) {
    case 0x0098: return "HHCCJCY01";     // Mi Flora
    case 0x01AA: return "LYWSDCGQ";      // the round MiJia thermometer
    case 0x055B: return "LYWSD03MMC";
    case 0x045B: return "LYWSD02";
    case 0x0347: return "CGG1";
    case 0x0576: return "CGD1";
    default: return nullptr;
  }
}

bool miBeacon(const Advert& a, Reading* r) {
  const uint8_t* p;
  size_t n;
  if (!bleadv::serviceData16(a, 0xFE95, &p, &n) || n < 5) return false;
  uint16_t fc = le16(p);
  uint16_t pid = le16(p + 2);
  char model[20];
  const char* m = miModel(pid);
  if (m) snprintf(model, sizeof model, "%s", m);
  else snprintf(model, sizeof model, "Xiaomi %04X", pid);
  start(r, F_MIBEACON, model);
  if (fc & 0x08) { r->encrypted = true; return true; }
  size_t i = 5;
  if (fc & 0x10) i += 6;
  if (fc & 0x20) {
    if (i >= n) return true;
    uint8_t cap = p[i++];
    if ((fc >> 12) >= 4 && (cap & 0x20)) i += 2;
  }
  if (!(fc & 0x40)) return true;   // a frame without readings (e.g. while pairing)
  while (i + 3 <= n) {
    uint16_t id = le16(p + i);
    uint8_t len = p[i + 2];
    const uint8_t* v = p + i + 3;
    if (i + 3 + len > n) break;
    switch (id) {
      case 0x1004: if (len >= 2) put(r, I_TEMP, (int16_t)le16(v) / 10.0f); break;
      case 0x1006: if (len >= 2) put(r, I_HUM, le16(v) / 10.0f); break;
      case 0x100A: if (len >= 1) put(r, I_BATT, v[0]); break;
      case 0x100D:
        if (len >= 4) {
          put(r, I_TEMP, (int16_t)le16(v) / 10.0f);
          put(r, I_HUM, le16(v + 2) / 10.0f);
        }
        break;
      case 0x1007: if (len >= 3) put(r, I_LUX, (float)le24(v)); break;
      case 0x1008: if (len >= 1) put(r, I_MOIST, v[0]); break;
      case 0x1009: if (len >= 2) put(r, I_COND, le16(v)); break;
      default: break;
    }
    i += 3 + len;
  }
  return true;
}

// ---- SwitchBot meters ----------------------------------------------------------------------------
// The SwitchBot BLE API's Meter broadcast (service data 0x0D00, newer firmware 0xFD3D):
//   byte 0 the device type (bits 0-6: 'T' Meter, 'i' Meter Plus, 'w' Outdoor Meter),
//   byte 2 bits 0-6 the battery %, byte 3 bits 0-3 the temperature's tenths,
//   byte 4 bit 7 the sign (1 = above zero) and bits 0-6 the whole degrees,
//   byte 5 bits 0-6 the humidity % (bit 7 is only the display's °F setting).
// Newer firmware sends 3 bytes of service data (type, status, battery) and the same three
// temperature/humidity bytes at bytes 8-10 of the manufacturer data of company 0x0969 (after
// the device's MAC).
void sbTemp(Reading* r, const uint8_t* t) {
  float c = (t[1] & 0x7F) + (t[0] & 0x0F) / 10.0f;
  if (!(t[1] & 0x80)) c = -c;
  put(r, I_TEMP, c);
  put(r, I_HUM, t[2] & 0x7F);
}

bool switchBot(const Advert& a, Reading* r) {
  const uint8_t* p;
  size_t n;
  if (!bleadv::serviceData16(a, 0x0D00, &p, &n) && !bleadv::serviceData16(a, 0xFD3D, &p, &n)) return false;
  if (n < 3) return false;
  uint8_t type = p[0] & 0x7F;
  const char* model = type == 'T' ? "Meter" : type == 'i' ? "Meter Plus" : type == 'w' ? "Outdoor Meter" : nullptr;
  if (!model) return false;   // a bot, curtain, plug, ...: not a sensor of this module
  start(r, F_SWITCHBOT, model);
  put(r, I_BATT, p[2] & 0x7F);
  if (n >= 6) {
    sbTemp(r, p + 3);
    return true;
  }
  uint16_t co;
  const uint8_t* m;
  size_t mn;
  if (bleadv::manufacturer(a, &co, &m, &mn) && co == 0x0969 && mn >= 11) sbTemp(r, m + 8);
  return true;
}

// ---- Govee ---------------------------------------------------------------------------------------
// "Packed" (H5072/H5075 after 00, H5101/H5102/H5174/H5177 after 01 01): 3 bytes big-endian,
// bit 23 the sign, the rest temperature * 10000 + humidity * 10 (so 0x0370C7 = 225479 is
// 22.5 °C and 47.9 %), then the battery %.
void goveePacked(Reading* r, const uint8_t* p) {
  uint32_t v = be24(p);
  bool neg = v & 0x800000;
  v &= 0x7FFFFF;
  float t = (float)(v / 1000) / 10.0f;
  put(r, I_TEMP, neg ? -t : t);
  put(r, I_HUM, (float)(v % 1000) / 10.0f);
  put(r, I_BATT, p[3] > 100 ? 100 : p[3]);
}

bool govee(const Advert& a, Reading* r, bool allow0001) {
  uint16_t co;
  const uint8_t* p;
  size_t n;
  if (!bleadv::manufacturer(a, &co, &p, &n)) return false;
  char nm[24];
  bool named = bleadv::name(a, nm, sizeof nm) && (strncmp(nm, "GV", 2) == 0 || strncmp(nm, "Govee", 5) == 0);
  if (co == 0xEC88) {
    if (n == 6 && p[0] == 0x00) {                                   // H5072 / H5075
      start(r, F_GOVEE, named && strstr(nm, "5072") ? "H5072" : "H5075");
      goveePacked(r, p + 1);
      return true;
    }
    if (n == 7 && p[0] == 0x00) {                                   // H5074: T, H int16 LE in 0.01
      start(r, F_GOVEE, "H5074");
      put(r, I_TEMP, (int16_t)le16(p + 1) / 100.0f);
      put(r, I_HUM, le16(p + 3) / 100.0f);
      put(r, I_BATT, p[5] > 100 ? 100 : p[5]);
      return true;
    }
    if (n == 8 && p[0] == 0x00 && p[1] == 0x01 && p[2] == 0x01) {  // H5179
      start(r, F_GOVEE, "H5179");
      put(r, I_TEMP, (int16_t)le16(p + 3) / 100.0f);
      put(r, I_HUM, le16(p + 5) / 100.0f);
      put(r, I_BATT, p[7] > 100 ? 100 : p[7]);
      return true;
    }
    return false;
  }
  if (co == 0x0001 && n == 6 && p[0] == 0x01 && p[1] == 0x01 && (named || allow0001)) {
    const char* model = "H5102";
    if (named) {
      if (strstr(nm, "5101")) model = "H5101";
      else if (strstr(nm, "5174")) model = "H5174";
      else if (strstr(nm, "5177")) model = "H5177";
    }
    start(r, F_GOVEE, model);
    goveePacked(r, p + 2);
    return true;
  }
  return false;
}

// ---- BTHome v2: service data 0xFCD2 --------------------------------------------------------------
// The device information byte (bits 5-7 the version, 2; bit 0 encrypted; bit 2 sent on a trigger),
// then objects: an id byte and a value of a size fixed by the id, little-endian, in ascending id
// order. An id this table does not know ends the parse (its size is not known). The size of every
// v2 object id up to 0x61 and 0xF0-0xF2, from bthome.io/format; 0 = not a known id; 0xFF = the
// value starts with its own length byte (text 0x53, raw 0x54).
const uint8_t kBtSize[0x62] = {
    // 0x00 packet id, 01 battery, 02 temperature 0.01, 03 humidity 0.01, 04 pressure, 05 illuminance 0.01,
    // 06 mass kg, 07 mass lb, 08 dew point, 09 count, 0A energy, 0B power, 0C voltage 0.001, 0D pm2.5, 0E pm10, 0F boolean
    1, 1, 2, 2, 3, 3, 2, 2, 2, 1, 3, 3, 2, 2, 2, 1,
    // 0x10-0x2D binary sensors (1 byte) except 0x12 CO2, 0x13 TVOC, 0x14 moisture 0.01 (2 bytes)
    1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    // 0x2E humidity 1 %, 0x2F moisture 1 %
    // 0x30-0x39 are not assigned; 0x3A button, 0x3C dimmer (2), 0x3D count16, 0x3E count32, 0x3F rotation
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 2, 2, 4, 2,
    // 0x40 distance mm, 41 distance m, 42 duration (3), 43 current, 44 speed, 45 temperature 0.1, 46 UV, 47 volume,
    // 48 volume mL, 49 flow, 4A voltage 0.1, 4B gas (3), 4C gas (4), 4D energy (4), 4E volume (4), 4F water (4)
    2, 2, 3, 2, 2, 2, 1, 2, 2, 2, 2, 3, 4, 4, 4, 4,
    // 0x50 timestamp (4), 51 acceleration, 52 gyroscope, 53 text, 54 raw, 55 volume storage (4), 56 conductivity,
    // 57 temperature 1 (sint8), 58 temperature 0.35 (sint8), 59 count sint8, 5A count sint16, 5B count sint32,
    // 5C power sint32, 5D current sint16, 5E direction, 5F precipitation
    4, 2, 2, 0xFF, 0xFF, 4, 2, 1, 1, 1, 2, 4, 4, 2, 2, 2,
    // 0x60 channel, 0x61 rotational speed
    1, 2};

bool btHome(const Advert& a, Reading* r) {
  const uint8_t* p;
  size_t n;
  if (!bleadv::serviceData16(a, 0xFCD2, &p, &n) || n < 1) return false;
  uint8_t info = p[0];
  if ((info >> 5) != 2) return false;   // BTHome v1 or not BTHome
  start(r, F_BTHOME, "");
  if (info & 0x01) { r->encrypted = true; return true; }
  size_t i = 1;
  while (i < n) {
    uint8_t id = p[i++];
    size_t sz;
    if (id < sizeof kBtSize) sz = kBtSize[id];
    else if (id == 0xF0) sz = 2;
    else if (id == 0xF1) sz = 4;
    else if (id == 0xF2) sz = 3;
    else sz = 0;
    if (sz == 0xFF) {
      if (i >= n) break;
      sz = (size_t)p[i++];
    } else if (sz == 0) {
      break;
    }
    if (i + sz > n) break;
    const uint8_t* v = p + i;
    switch (id) {
      case 0x01: put(r, I_BATT, v[0]); break;
      case 0x02: put(r, I_TEMP, (int16_t)le16(v) / 100.0f); break;
      case 0x03: put(r, I_HUM, le16(v) / 100.0f); break;
      case 0x05: put(r, I_LUX, le24(v) / 100.0f); break;
      case 0x0C: put(r, I_VOLT, le16(v) / 1000.0f); break;
      case 0x14: put(r, I_MOIST, le16(v) / 100.0f); break;
      case 0x2E: put(r, I_HUM, v[0]); break;
      case 0x2F: put(r, I_MOIST, v[0]); break;
      case 0x45: put(r, I_TEMP, (int16_t)le16(v) / 10.0f); break;
      case 0x4A: put(r, I_VOLT, le16(v) / 10.0f); break;
      case 0x56: put(r, I_COND, le16(v)); break;
      case 0x57: put(r, I_TEMP, (int8_t)v[0]); break;
      case 0x58: put(r, I_TEMP, (int8_t)v[0] * 0.35f); break;
      default: break;
    }
    i += sz;
  }
  return true;
}

}  // namespace

const char* formatName(uint8_t f) { return f < F_COUNT ? kFormats[f] : "auto"; }
const char* formatLabel(uint8_t f) { return f < F_COUNT ? kFormatLabels[f] : "Any"; }
int parseFormat(const char* s) {
  if (!s || !*s) return F_NONE;
  for (int i = 0; i < F_COUNT; i++)
    if (strcmp(s, kFormats[i]) == 0) return i;
  return -1;
}
const char* quantityKey(int i) { return i >= 0 && i < N_QUANTITIES ? kKeys[i] : ""; }
const char* quantityLabel(int i) { return i >= 0 && i < N_QUANTITIES ? kLabels[i] : ""; }
const char* quantityUnit(int i) { return i >= 0 && i < N_QUANTITIES ? kUnits[i] : ""; }
uint8_t quantityDecimals(int i) { return i >= 0 && i < N_QUANTITIES ? kDecimals[i] : 0; }

bool parse(const Advert& a, Reading* r, bool allowGovee0001) {
  if (a.len > bleadv::ADV_MAX) return false;
  return atcPvvx(a, r) || btHome(a, r) || miBeacon(a, r) || switchBot(a, r) || govee(a, r, allowGovee0001);
}

uint8_t defaultQuantities(uint8_t format, const char* model) {
  switch (format) {
    case F_ATC:
    case F_PVVX: return Q_TEMP | Q_HUM | Q_BATT | Q_VOLT;
    case F_MIBEACON:
      if (model && strcmp(model, "HHCCJCY01") == 0) return Q_TEMP | Q_MOIST | Q_COND | Q_LUX;
      return Q_TEMP | Q_HUM | Q_BATT;
    case F_SWITCHBOT:
    case F_GOVEE: return Q_TEMP | Q_HUM | Q_BATT;
    default: return 0;
  }
}

void summary(const Reading& r, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (r.encrypted) { snprintf(out, cap, "encrypted: not readable"); return; }
  size_t len = 0;
  for (int i = 0; i < N_QUANTITIES && len + 1 < cap; i++) {
    if (!(r.have & (1u << i))) continue;
    int d = i == I_TEMP || i == I_VOLT ? (i == I_VOLT ? 2 : 1) : 0;
    int k = snprintf(out + len, cap - len, "%s%.*f %s", len ? " \xC2\xB7 " : "", d, (double)r.v[i], kUnits[i]);
    if (k < 0) break;
    len += (size_t)k;
    if (len >= cap) { out[cap - 1] = 0; break; }
  }
  if (!len) snprintf(out, cap, "no readings in this packet");
}

}  // namespace blesense
}  // namespace gw
