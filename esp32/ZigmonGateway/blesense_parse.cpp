// ZIGMon ESP32 Gateway - BLE sensor formats (portable). Written from the formats as their
// projects document them (the layouts are summarised next to each decoder); no code was taken
// from those projects.
#include "blesense_parse.h"

#include <stdio.h>
#include <string.h>

#include "core_aesccm.h"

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
struct QDef {
  const char* key;
  const char* label;
  const char* unit;
  uint8_t decimals;
  float step;
};
// Index = QIndex. The first seven as in 1.1.0 (their decimals unchanged).
const QDef kQ[N_QUANTITIES] = {
    {"temperature", "Temperature", "\xC2\xB0" "C", 2, 0.1f},
    {"humidity", "Humidity", "%", 2, 1.0f},
    {"battery", "Battery", "%", 0, 1.0f},
    {"voltage", "Voltage", "V", 3, 0.05f},
    {"moisture", "Moisture", "%", 0, 1.0f},
    {"conductivity", "Conductivity", "\xC2\xB5S/cm", 0, 1.0f},
    {"illuminance", "Illuminance", "lx", 0, 1.0f},
    {"pressure", "Pressure", "hPa", 2, 0.5f},
    {"mass", "Mass", "kg", 2, 0.05f},
    {"mass_lb", "Mass", "lb", 2, 0.1f},
    {"dew_point", "Dew point", "\xC2\xB0" "C", 2, 0.1f},
    {"count", "Count", "", 0, 1.0f},
    {"energy", "Energy", "kWh", 3, 0.001f},
    {"power", "Power", "W", 2, 0.5f},
    {"pm25", "PM2.5", "\xC2\xB5g/m\xC2\xB3", 0, 1.0f},
    {"pm10", "PM10", "\xC2\xB5g/m\xC2\xB3", 0, 1.0f},
    {"co2", "CO\xE2\x82\x82", "ppm", 0, 10.0f},
    {"tvoc", "TVOC", "\xC2\xB5g/m\xC2\xB3", 0, 5.0f},
    {"rotation", "Rotation", "\xC2\xB0", 1, 1.0f},
    {"distance", "Distance", "mm", 0, 5.0f},
    {"distance_m", "Distance", "m", 1, 0.1f},
    {"duration", "Duration", "s", 3, 0.01f},
    {"current", "Current", "A", 3, 0.01f},
    {"speed", "Speed", "m/s", 2, 0.1f},
    {"uv_index", "UV index", "", 1, 0.1f},
    {"volume", "Volume", "L", 3, 0.01f},
    {"volume_ml", "Volume", "mL", 0, 1.0f},
    {"flow", "Flow rate", "m\xC2\xB3/h", 3, 0.001f},
    {"gas", "Gas", "m\xC2\xB3", 3, 0.001f},
    {"water", "Water", "L", 3, 0.01f},
    {"timestamp", "Timestamp", "s", 0, 1.0f},
    {"acceleration", "Acceleration", "m/s\xC2\xB2", 3, 0.05f},
    {"gyroscope", "Gyroscope", "\xC2\xB0/s", 3, 0.5f},
    {"volume_storage", "Stored volume", "L", 3, 0.01f},
    {"direction", "Direction", "\xC2\xB0", 2, 1.0f},
    {"precipitation", "Precipitation", "mm", 1, 0.1f},
    {"channel", "Channel", "", 0, 1.0f},
    {"rotational_speed", "Rotational speed", "rpm", 0, 1.0f},
    {"frequency", "Frequency", "Hz", 2, 0.1f},
    {"light_level", "Light level", "", 0, 1.0f},
    {"progress", "Progress", "%", 0, 1.0f},
    {"settings_revision", "Settings revision", "", 0, 1.0f},
};

struct BDef {
  const char* key;
  const char* label;
  const char* cls;
};
const BDef kB[N_BINARY] = {
    {"generic", "State", "generic"},        {"power", "Power", "power"},
    {"opening", "Opening", "opening"},       {"battery_low", "Battery low", "battery"},
    {"charging", "Charging", "battery_charging"}, {"carbon_monoxide", "Carbon monoxide", "carbon_monoxide"},
    {"cold", "Cold", "cold"},                {"connectivity", "Connected", "connectivity"},
    {"door", "Door", "door"},                {"garage_door", "Garage door", "garage_door"},
    {"gas", "Gas", "gas"},                   {"heat", "Heat", "heat"},
    {"light", "Light", "light"},             {"lock", "Unlocked", "lock"},
    {"wet", "Wet", "moisture"},              {"motion", "Motion", "motion"},
    {"moving", "Moving", "moving"},          {"occupancy", "Occupancy", "occupancy"},
    {"plug", "Plugged in", "plug"},          {"presence", "Presence", "presence"},
    {"problem", "Problem", "problem"},       {"running", "Running", "running"},
    {"safety", "Unsafe", "safety"},          {"smoke", "Smoke", "smoke"},
    {"sound", "Sound", "sound"},             {"tamper", "Tamper", "tamper"},
    {"vibration", "Vibration", "vibration"}, {"window", "Window", "window"},
};

void put(Reading* r, int q, float v) {
  r->v[q] = v;
  r->have |= qbit(q);
}
void putBin(Reading* r, int b, bool on) {
  r->binHave |= 1u << b;
  if (on) r->binVal |= 1u << b;
  else r->binVal &= ~(1u << b);
}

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
    put(r, Q_I_TEMP, (int16_t)be16(p + 6) / 10.0f);
    put(r, Q_I_HUM, p[8]);
    put(r, Q_I_BATT, p[9]);
    put(r, Q_I_VOLT, be16(p + 10) / 1000.0f);
    return true;
  }
  if (n == 15) {
    start(r, F_PVVX, "LYWSD03MMC");
    put(r, Q_I_TEMP, (int16_t)le16(p + 6) / 100.0f);
    put(r, Q_I_HUM, le16(p + 8) / 100.0f);
    put(r, Q_I_VOLT, le16(p + 10) / 1000.0f);
    put(r, Q_I_BATT, p[12]);
    return true;
  }
  if (n == 11 || n == 8) {
    start(r, F_PVVX, "LYWSD03MMC");
    r->encrypted = true;
    return true;
  }
  return false;
}

int64_t leN(const uint8_t* v, size_t n, bool sign) {
  uint64_t u = 0;
  for (size_t i = 0; i < n; i++) u |= (uint64_t)v[i] << (8 * i);
  if (sign && n < 8 && (u & ((uint64_t)1 << (8 * n - 1)))) u |= ~(((uint64_t)1 << (8 * n)) - 1);
  return (int64_t)u;
}

// ---- Xiaomi MiBeacon: service data 0xFE95 --------------------------------------------------------
// Frame control uint16 LE (bit 3 encrypted, bit 4 MAC included, bit 5 capability included, bit 6
// object included, bits 12-15 the version), product id uint16 LE, frame counter uint8, then the
// MAC (6 bytes, lowest first) if bit 4, a capability byte if bit 5 (from version 4 on, capability
// bit 5 adds two I/O capability bytes), then objects: id uint16 LE, length uint8, the value LE.
// (1.3.0) Encrypted v4/v5 (bit 3, version >= 4): the objects are AES-CCM with the device's 16-byte
// bindkey, followed by a 3-byte extended counter and a 4-byte tag; nonce = the MAC lowest byte first,
// the product id, the frame counter and the extended counter; associated data 0x11. Older encrypted
// versions (v2/v3) are recognised and left unread.
const char* miModel(uint16_t pid) {
  switch (pid) {
    case 0x0098: return "HHCCJCY01";     // Mi Flora
    case 0x01AA: return "LYWSDCGQ";      // the round MiJia thermometer
    case 0x055B: return "LYWSD03MMC";
    case 0x045B: return "LYWSD02";
    case 0x0347: return "CGG1";
    case 0x0576: return "CGD1";
    case 0x16E4: return "LYWSD02MMC";
    case 0x2542: return "LYWSD03MMC";    // newer hardware (MiBeacon v5, encrypted)
    case 0x1203: return "XMWSDJ04MMC";
    case 0x098B: return "MCCGQ02HL";     // door/window sensor 2
    case 0x07F6: return "MJYD02YL";      // night light with motion
    case 0x0A8D: return "RTCGQ02LM";     // motion sensor 2
    default: return nullptr;
  }
}

float leFloat(const uint8_t* v) {
  uint32_t u = (uint32_t)v[0] | ((uint32_t)v[1] << 8) | ((uint32_t)v[2] << 16) | ((uint32_t)v[3] << 24);
  float f;
  memcpy(&f, &u, 4);
  return f;
}

void miObjects(const uint8_t* p, size_t n, Reading* r) {
  size_t i = 0;
  while (i + 3 <= n) {
    uint16_t id = le16(p + i);
    uint8_t len = p[i + 2];
    const uint8_t* v = p + i + 3;
    if (i + 3 + len > n) break;
    switch (id) {
      case 0x1004: if (len >= 2) put(r, Q_I_TEMP, (int16_t)le16(v) / 10.0f); break;
      case 0x1006: if (len >= 2) put(r, Q_I_HUM, le16(v) / 10.0f); break;
      case 0x100A: if (len >= 1) put(r, Q_I_BATT, v[0]); break;
      case 0x100D:
        if (len >= 4) {
          put(r, Q_I_TEMP, (int16_t)le16(v) / 10.0f);
          put(r, Q_I_HUM, le16(v + 2) / 10.0f);
        }
        break;
      case 0x1007: if (len >= 3) put(r, Q_I_LUX, (float)le24(v)); break;
      case 0x1008: if (len >= 1) put(r, Q_I_MOIST, v[0]); break;
      case 0x1009: if (len >= 2) put(r, Q_I_COND, le16(v)); break;
      case 0x1018: if (len >= 1) putBin(r, B_LIGHT, v[0] != 0); break;
      case 0x1019: if (len >= 1 && v[0] <= 2) putBin(r, B_OPENING, v[0] != 1); break;   // 0 open, 1 closed, 2 left open
      case 0x1017:   // seconds without motion: up to 30 counts as motion (as the Mi Home app)
        if (len >= 4) putBin(r, B_MOTION, (uint32_t)leN(v, 4, false) <= 30);
        break;
      case 0x4818: if (len >= 2) putBin(r, B_MOTION, le16(v) <= 30); break;
      case 0x000F:
        if (len >= 3) {
          putBin(r, B_MOTION, true);
          put(r, Q_I_LUX, (float)le24(v));
        }
        break;
      case 0x4A08:
        if (len >= 4) {
          putBin(r, B_MOTION, true);
          put(r, Q_I_LUX, leFloat(v));
        }
        break;
      case 0x4803:
      case 0x4C03: if (len >= 1) put(r, Q_I_BATT, v[0]); break;
      case 0x4C01: if (len >= 4) put(r, Q_I_TEMP, leFloat(v)); break;
      case 0x4C02: if (len >= 1) put(r, Q_I_HUM, v[0]); break;
      case 0x4C08: if (len >= 4) put(r, Q_I_HUM, leFloat(v)); break;
      case 0x4A01: if (len >= 1) putBin(r, B_BATTERY_LOW, v[0] != 0); break;
      default: break;
    }
    i += 3 + len;
  }
}

bool miBeacon(const Advert& a, Reading* r, const uint8_t* key) {
  const uint8_t* p;
  size_t n;
  if (!bleadv::serviceData16(a, 0xFE95, &p, &n) || n < 5) return false;
  uint16_t fc = le16(p);
  uint16_t pid = le16(p + 2);
  const uint8_t version = (uint8_t)(fc >> 12);
  char model[24];
  const char* m = miModel(pid);
  if (m) snprintf(model, sizeof model, "%s", m);
  else snprintf(model, sizeof model, "Xiaomi %04X", pid);
  start(r, F_MIBEACON, model);
  size_t i = 5;
  const uint8_t* macLe = nullptr;
  if (fc & 0x10) {
    if (n < i + 6) return true;
    macLe = p + i;
    i += 6;
  }
  if (fc & 0x20) {
    if (i >= n) return true;
    uint8_t cap = p[i++];
    if (version >= 4 && (cap & 0x20)) i += 2;
  }
  if (!(fc & 0x40)) return true;   // a frame without readings (e.g. while pairing)
  if (!(fc & 0x08)) {
    if (i < n) miObjects(p + i, n - i, r);
    return true;
  }
  r->encrypted = true;
  if (version < 4 || n < i + 3 + 7) return true;   // v2/v3 encryption: not read
  r->keyable = true;
  r->counter = (uint32_t)p[4] | ((uint32_t)le24(p + n - 7) << 8);
  if (!key) return true;
  uint8_t nonce[12];
  if (macLe) memcpy(nonce, macLe, 6);
  else for (int k = 0; k < 6; k++) nonce[k] = a.mac[5 - k];
  memcpy(nonce + 6, p + 2, 3);
  memcpy(nonce + 9, p + n - 7, 3);
  const uint8_t aad = 0x11;
  uint8_t plain[bleadv::ADV_MAX];
  size_t ct = n - 7 - i;
  if (!aes::ccmDecrypt(key, nonce, sizeof nonce, &aad, 1, p + i, ct, p + n - 4, 4, plain)) {
    r->keyFailed = true;
    return true;
  }
  r->encrypted = false;
  r->decrypted = true;
  miObjects(plain, ct, r);
  memset(plain, 0, sizeof plain);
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
  put(r, Q_I_TEMP, c);
  put(r, Q_I_HUM, t[2] & 0x7F);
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
  put(r, Q_I_BATT, p[2] & 0x7F);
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
  put(r, Q_I_TEMP, neg ? -t : t);
  put(r, Q_I_HUM, (float)(v % 1000) / 10.0f);
  put(r, Q_I_BATT, p[3] > 100 ? 100 : p[3]);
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
      put(r, Q_I_TEMP, (int16_t)le16(p + 1) / 100.0f);
      put(r, Q_I_HUM, le16(p + 3) / 100.0f);
      put(r, Q_I_BATT, p[5] > 100 ? 100 : p[5]);
      return true;
    }
    if (n == 8 && p[0] == 0x00 && p[1] == 0x01 && p[2] == 0x01) {  // H5179
      start(r, F_GOVEE, "H5179");
      put(r, Q_I_TEMP, (int16_t)le16(p + 3) / 100.0f);
      put(r, Q_I_HUM, le16(p + 5) / 100.0f);
      put(r, Q_I_BATT, p[7] > 100 ? 100 : p[7]);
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
// The device information byte (bits 5-7 the version, 2; bit 0 encrypted; bit 2 sent on a trigger), then
// objects: an id byte and a value of a size fixed by the id, little-endian. Every object id of the format
// (bthome.io/format; the table below gives each id's size, scale and what it is). An id this table does
// not know ends the parse (its size is not known). 0x53 text, 0x54 raw and 0x3B command carry their own
// length byte. Encrypted (bit 0): AES-CCM with the device's key, nonce = the MAC (printed order), the
// UUID 0xFCD2 little-endian, the information byte and the 4-byte counter; the payload ends with the
// counter and a 4-byte tag; no associated data.
enum BtKind : uint8_t { K_NONE = 0, K_Q, K_BIN, K_BUTTON, K_DIMMER, K_COMMAND, K_PID, K_DEVTYPE, K_FW, K_TEXT, K_RAW };
struct BtObj {
  uint8_t size;      // bytes; 0xFF = length-prefixed
  uint8_t kind;      // BtKind
  int8_t q;          // QIndex for K_Q
  bool sign;
  float scale;
};
// clang-format off
bool btObj(uint8_t id, BtObj* o) {
  struct Row { uint8_t id, size, kind; int8_t q; bool sign; float scale; };
  static const Row kRows[] = {
    {0x00, 1, K_PID, -1, false, 1},             {0x01, 1, K_Q, Q_I_BATT, false, 1},
    {0x02, 2, K_Q, Q_I_TEMP, true, 0.01f},      {0x03, 2, K_Q, Q_I_HUM, false, 0.01f},
    {0x04, 3, K_Q, Q_I_PRESSURE, false, 0.01f}, {0x05, 3, K_Q, Q_I_LUX, false, 0.01f},
    {0x06, 2, K_Q, Q_I_MASS, false, 0.01f},     {0x07, 2, K_Q, Q_I_MASS_LB, false, 0.01f},
    {0x08, 2, K_Q, Q_I_DEW, true, 0.01f},       {0x09, 1, K_Q, Q_I_COUNT, false, 1},
    {0x0A, 3, K_Q, Q_I_ENERGY, false, 0.001f},  {0x0B, 3, K_Q, Q_I_POWER, false, 0.01f},
    {0x0C, 2, K_Q, Q_I_VOLT, false, 0.001f},    {0x0D, 2, K_Q, Q_I_PM25, false, 1},
    {0x0E, 2, K_Q, Q_I_PM10, false, 1},         {0x12, 2, K_Q, Q_I_CO2, false, 1},
    {0x13, 2, K_Q, Q_I_TVOC, false, 1},         {0x14, 2, K_Q, Q_I_MOIST, false, 0.01f},
    {0x2E, 1, K_Q, Q_I_HUM, false, 1},          {0x2F, 1, K_Q, Q_I_MOIST, false, 1},
    {0x3A, 1, K_BUTTON, -1, false, 1},          {0x3B, 0xFF, K_COMMAND, -1, false, 1},
    {0x3C, 2, K_DIMMER, -1, false, 1},          {0x3D, 2, K_Q, Q_I_COUNT, false, 1},
    {0x3E, 4, K_Q, Q_I_COUNT, false, 1},        {0x3F, 2, K_Q, Q_I_ROTATION, true, 0.1f},
    {0x40, 2, K_Q, Q_I_DIST_MM, false, 1},      {0x41, 2, K_Q, Q_I_DIST_M, false, 0.1f},
    {0x42, 3, K_Q, Q_I_DURATION, false, 0.001f},{0x43, 2, K_Q, Q_I_CURRENT, false, 0.001f},
    {0x44, 2, K_Q, Q_I_SPEED, false, 0.01f},    {0x45, 2, K_Q, Q_I_TEMP, true, 0.1f},
    {0x46, 1, K_Q, Q_I_UV, false, 0.1f},        {0x47, 2, K_Q, Q_I_VOLUME, false, 0.1f},
    {0x48, 2, K_Q, Q_I_VOLUME_ML, false, 1},    {0x49, 2, K_Q, Q_I_FLOW, false, 0.001f},
    {0x4A, 2, K_Q, Q_I_VOLT, false, 0.1f},      {0x4B, 3, K_Q, Q_I_GAS, false, 0.001f},
    {0x4C, 4, K_Q, Q_I_GAS, false, 0.001f},     {0x4D, 4, K_Q, Q_I_ENERGY, false, 0.001f},
    {0x4E, 4, K_Q, Q_I_VOLUME, false, 0.001f},  {0x4F, 4, K_Q, Q_I_WATER, false, 0.001f},
    {0x50, 4, K_Q, Q_I_TIMESTAMP, false, 1},    {0x51, 2, K_Q, Q_I_ACCEL, false, 0.001f},
    {0x52, 2, K_Q, Q_I_GYRO, false, 0.001f},    {0x53, 0xFF, K_TEXT, -1, false, 1},
    {0x54, 0xFF, K_RAW, -1, false, 1},          {0x55, 4, K_Q, Q_I_VOL_STORAGE, false, 0.001f},
    {0x56, 2, K_Q, Q_I_COND, false, 1},         {0x57, 1, K_Q, Q_I_TEMP, true, 1},
    {0x58, 1, K_Q, Q_I_TEMP, true, 0.35f},      {0x59, 1, K_Q, Q_I_COUNT, true, 1},
    {0x5A, 2, K_Q, Q_I_COUNT, true, 1},         {0x5B, 4, K_Q, Q_I_COUNT, true, 1},
    {0x5C, 4, K_Q, Q_I_POWER, true, 0.01f},     {0x5D, 2, K_Q, Q_I_CURRENT, true, 0.001f},
    {0x5E, 2, K_Q, Q_I_DIRECTION, false, 0.01f},{0x5F, 2, K_Q, Q_I_PRECIP, false, 0.1f},
    {0x60, 1, K_Q, Q_I_CHANNEL, false, 1},      {0x61, 2, K_Q, Q_I_RPM, false, 1},
    {0x62, 4, K_Q, Q_I_SPEED, true, 0.000001f}, {0x63, 4, K_Q, Q_I_ACCEL, true, 0.000001f},
    {0x64, 1, K_Q, Q_I_LIGHT_LEVEL, false, 1},  {0x65, 1, K_Q, Q_I_SETTINGS_REV, false, 1},
    {0x66, 2, K_Q, Q_I_FREQ, false, 0.01f},     {0x67, 1, K_Q, Q_I_PROGRESS, false, 1},
    {0xF0, 2, K_DEVTYPE, -1, false, 1},         {0xF1, 4, K_FW, -1, false, 1},
    {0xF2, 3, K_FW, -1, false, 1},
  };
  // clang-format on
  if (binaryFromBthome(id) >= 0) {
    *o = BtObj{1, K_BIN, -1, false, 1};
    return true;
  }
  for (const Row& r : kRows)
    if (r.id == id) {
      *o = BtObj{r.size, r.kind, r.q, r.sign, r.scale};
      return true;
    }
  return false;
}

void btObjects(const uint8_t* p, size_t n, Reading* r) {
  size_t i = 0;
  while (i < n) {
    uint8_t id = p[i++];
    BtObj o;
    if (!btObj(id, &o)) break;
    size_t sz = o.size;
    if (o.kind == K_COMMAND) {        // a length byte (its low 5 bits: the arguments), the opcode, the arguments
      if (i >= n) break;
      sz = (size_t)(p[i++] & 0x1F) + 1;
    } else if (sz == 0xFF) {
      if (i >= n) break;
      sz = p[i++];
    }
    if (i + sz > n) break;
    const uint8_t* v = p + i;
    switch (o.kind) {
      case K_Q: put(r, o.q, (float)((double)leN(v, sz, o.sign) * o.scale)); break;
      case K_BIN: putBin(r, binaryFromBthome(id), v[0] != 0); break;
      case K_BUTTON:
        if (r->nButtons < MAX_BUTTONS) r->button[r->nButtons++] = v[0];
        break;
      case K_DIMMER:
        r->hasDimmer = v[0] != 0;
        r->dimmer = v[0];
        r->dimmerSteps = v[1];
        break;
      case K_COMMAND:
        if (sz >= 1) { r->hasCommand = true; r->command = v[0]; }
        break;
      case K_PID: r->hasPacketId = true; r->packetId = v[0]; break;
      case K_DEVTYPE: r->deviceType = (uint16_t)leN(v, 2, false); break;
      case K_FW: r->fwVersion = (uint32_t)leN(v, sz, false); break;
      case K_TEXT: {
        size_t k = 0;
        for (; k < sz && k + 1 < sizeof r->text; k++) r->text[k] = (v[k] >= 0x20 && v[k] < 0x7F) ? (char)v[k] : '?';
        r->text[k] = 0;
        break;
      }
      default: break;   // raw: skipped (its length is known)
    }
    i += sz;
  }
}

bool btHome(const Advert& a, Reading* r, const uint8_t* key) {
  const uint8_t* p;
  size_t n;
  if (!bleadv::serviceData16(a, 0xFCD2, &p, &n) || n < 1) return false;
  uint8_t info = p[0];
  if ((info >> 5) != 2) return false;   // BTHome v1 or not BTHome
  start(r, F_BTHOME, "");
  // bit 1: the device's MAC (lowest byte first) comes before the objects (a device on a random address)
  size_t at = 1;
  uint8_t mac[6];
  memcpy(mac, a.mac, 6);
  if (info & 0x02) {
    if (n < 7) return true;
    for (int k = 0; k < 6; k++) mac[k] = p[6 - k];
    at = 7;
  }
  if (!(info & 0x01)) {
    btObjects(p + at, n - at, r);
    return true;
  }
  // encrypted: the objects, the 4-byte counter, the 4-byte tag
  r->encrypted = true;
  r->keyable = true;
  if (n < at + 8 + 1) return true;
  r->counter = (uint32_t)leN(p + n - 8, 4, false);
  if (!key) return true;
  uint8_t nonce[13];
  memcpy(nonce, mac, 6);
  nonce[6] = 0xD2;
  nonce[7] = 0xFC;
  nonce[8] = info;
  memcpy(nonce + 9, p + n - 8, 4);
  uint8_t plain[bleadv::ADV_MAX];
  size_t ct = n - at - 8;
  if (!aes::ccmDecrypt(key, nonce, sizeof nonce, nullptr, 0, p + at, ct, p + n - 4, 4, plain)) {
    r->keyFailed = true;
    return true;
  }
  r->encrypted = false;
  r->decrypted = true;
  btObjects(plain, ct, r);
  memset(plain, 0, sizeof plain);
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
const char* quantityKey(int i) { return i >= 0 && i < N_QUANTITIES ? kQ[i].key : ""; }
const char* quantityLabel(int i) { return i >= 0 && i < N_QUANTITIES ? kQ[i].label : ""; }
const char* quantityUnit(int i) { return i >= 0 && i < N_QUANTITIES ? kQ[i].unit : ""; }
uint8_t quantityDecimals(int i) { return i >= 0 && i < N_QUANTITIES ? kQ[i].decimals : 0; }
float quantityStep(int i) { return i >= 0 && i < N_QUANTITIES ? kQ[i].step : 1.0f; }

const char* binaryKey(int i) { return i >= 0 && i < N_BINARY ? kB[i].key : ""; }
const char* binaryLabel(int i) { return i >= 0 && i < N_BINARY ? kB[i].label : ""; }
const char* binaryClass(int i) { return i >= 0 && i < N_BINARY ? kB[i].cls : ""; }

int binaryFromBthome(uint8_t id) {
  switch (id) {
    case 0x0F: return B_GENERIC;
    case 0x10: return B_POWER;
    case 0x11: return B_OPENING;
    case 0x15: return B_BATTERY_LOW;
    case 0x16: return B_CHARGING;
    case 0x17: return B_CO;
    case 0x18: return B_COLD;
    case 0x19: return B_CONNECTIVITY;
    case 0x1A: return B_DOOR;
    case 0x1B: return B_GARAGE;
    case 0x1C: return B_GAS;
    case 0x1D: return B_HEAT;
    case 0x1E: return B_LIGHT;
    case 0x1F: return B_LOCK;
    case 0x20: return B_WET;
    case 0x21: return B_MOTION;
    case 0x22: return B_MOVING;
    case 0x23: return B_OCCUPANCY;
    case 0x24: return B_PLUG;
    case 0x25: return B_PRESENCE;
    case 0x26: return B_PROBLEM;
    case 0x27: return B_RUNNING;
    case 0x28: return B_SAFETY;
    case 0x29: return B_SMOKE;
    case 0x2A: return B_SOUND;
    case 0x2B: return B_TAMPER;
    case 0x2C: return B_VIBRATION;
    case 0x2D: return B_WINDOW;
    default: return -1;
  }
}

const char* pressName(uint8_t ev) {
  switch (ev) {
    case P_PRESS: return "press";
    case P_DOUBLE: return "double_press";
    case P_TRIPLE: return "triple_press";
    case P_LONG: return "long_press";
    case P_LONG_DOUBLE: return "long_double_press";
    case P_LONG_TRIPLE: return "long_triple_press";
    case P_HOLD: return "hold_press";
    case P_HOLD_RELEASE: return "hold_release";
    default: return nullptr;
  }
}
const char* dimmerName(uint8_t ev) { return ev == 1 ? "rotate_left" : ev == 2 ? "rotate_right" : nullptr; }
const char* commandName(uint8_t ev) {
  static const char* const k[] = {"off", "on", "toggle", "step_up", "step_down"};
  return ev < 5 ? k[ev] : nullptr;
}

// The names as Shelly's own devices advertise them (the BTHome project's table), and the TRV's BTHome
// device type id (8, from Shelly's Home Assistant library). The BLU Distance's name is not confirmed.
const char* shellyModel(const char* nm, uint16_t deviceType) {
  struct Row { const char* name; const char* model; };
  static const Row kRows[] = {
      {"SBBT-002C", "Shelly BLU Button1"},      {"SBBT-102C", "Shelly BLU Button1 ZB"},
      {"SBDW-002C", "Shelly BLU Door/Window"},  {"SBMO-003Z", "Shelly BLU Motion"},
      {"SBHT-003C", "Shelly BLU H&T"},          {"SBHT-203C", "Shelly BLU H&T ZB"},
      {"SBHT-103C", "Shelly BLU H&T Display ZB"}, {"SBBT-004CEU", "Shelly BLU Wall Switch 4"},
      {"SBBT-004CUS", "Shelly BLU RC Button 4"}, {"SBTR-001AEU", "Shelly BLU TRV"},
  };
  if (nm && *nm) {
    for (const Row& r : kRows)
      if (strcmp(nm, r.name) == 0) return r.model;
    // a newer revision of a known family: by its prefix
    if (strncmp(nm, "SBHT-", 5) == 0) return "Shelly BLU H&T";
    if (strncmp(nm, "SBDW-", 5) == 0) return "Shelly BLU Door/Window";
    if (strncmp(nm, "SBMO-", 5) == 0) return "Shelly BLU Motion";
    if (strncmp(nm, "SBTR-", 5) == 0) return "Shelly BLU TRV";
    if (strncmp(nm, "SBDI-", 5) == 0) return "Shelly BLU Distance";
    if (strncmp(nm, "SBBT-", 5) == 0) return "Shelly BLU Button";
  }
  if (deviceType == 8) return "Shelly BLU TRV";
  return nullptr;
}

bool parse(const Advert& a, Reading* r, bool allowGovee0001, const uint8_t* key) {
  if (a.len > bleadv::ADV_MAX) return false;
  if (btHome(a, r, key)) {
    char nm[24];
    const char* sh = shellyModel(bleadv::name(a, nm, sizeof nm) ? nm : nullptr, r->deviceType);
    if (sh) snprintf(r->model, sizeof r->model, "%s", sh);
    return true;
  }
  return atcPvvx(a, r) || miBeacon(a, r, key) || switchBot(a, r) || govee(a, r, allowGovee0001);
}

QMask defaultQuantities(uint8_t format, const char* model) {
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

bool newPacket(bool haveLast, uint8_t lastId, uint32_t lastMs, uint8_t id, uint32_t nowMs) {
  if (!haveLast || nowMs - lastMs > 4000) return true;
  uint8_t d = (uint8_t)(id - lastId);
  return d != 0 && d < 64;
}

bool newCounter(bool haveLast, uint32_t last, uint32_t counter) {
  if (!haveLast) return true;
  if (counter > last) return true;
  return counter < 16 && last >= 16;   // the device started again
}

void summary(const Reading& r, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (r.encrypted) {
    snprintf(out, cap, r.keyFailed ? "encrypted: the key does not fit" : r.keyable ? "encrypted: set its key to read it" : "encrypted: not readable");
    return;
  }
  size_t len = 0;
  auto add = [&](const char* fmt, auto... args) {
    if (len + 1 >= cap) return;
    int k = snprintf(out + len, cap - len, fmt, args...);
    if (k < 0) return;
    len += (size_t)k;
    if (len >= cap) { len = cap - 1; out[len] = 0; }
  };
  for (int i = 0; i < N_QUANTITIES; i++) {
    if (!(r.have & qbit(i))) continue;
    // the first seven as 1.1.0 wrote them (22.5 °C, 45 %, 2.97 V), the others to at most 2 decimals
    int d = i < Q_I_PRESSURE ? (i == Q_I_TEMP ? 1 : i == Q_I_VOLT ? 2 : 0) : (kQ[i].decimals > 2 ? 2 : kQ[i].decimals);
    add("%s%.*f%s%s", len ? " \xC2\xB7 " : "", d, (double)r.v[i], kQ[i].unit[0] ? " " : "", kQ[i].unit);
  }
  for (int b = 0; b < N_BINARY; b++)
    if (r.binHave & (1u << b)) add("%s%s %s", len ? " \xC2\xB7 " : "", kB[b].label, (r.binVal & (1u << b)) ? "on" : "off");
  for (int k = 0; k < r.nButtons; k++)
    if (pressName(r.button[k])) add("%sbutton%s%s %s", len ? " \xC2\xB7 " : "", r.nButtons > 1 ? " " : "",
                                    r.nButtons > 1 ? (k == 0 ? "1" : k == 1 ? "2" : k == 2 ? "3" : "4") : "", pressName(r.button[k]));
  if (r.hasDimmer && dimmerName(r.dimmer)) add("%s%s %u", len ? " \xC2\xB7 " : "", dimmerName(r.dimmer), r.dimmerSteps);
  if (r.hasCommand && commandName(r.command)) add("%scommand %s", len ? " \xC2\xB7 " : "", commandName(r.command));
  if (!len) snprintf(out, cap, "no readings in this packet");
}

}  // namespace blesense
}  // namespace gw
