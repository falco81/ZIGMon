// ZIGMon ESP32 Gateway - everything one Bluetooth advertisement says, for the Bluetooth sniffer's device sheet
// (firmware 1.11.0, PROTOCOL.md 23.7). Portable (no Arduino, no NimBLE, no ArduinoJson): unit-tested natively in
// esp32/tests/test_blesniff.cpp.
//
// What it reads, from what devices broadcast to everyone:
//  - the sensor formats blesense reads (blesense_parse.h: ATC1441, PVVX, MiBeacon, SwitchBot, Govee, BTHome v2) -
//    every quantity with its unit, binary sensors, button / dimmer events, BTHome's packet id and device info;
//  - Ruuvi RAWv2 (format 5) and RAWv1 (format 3): manufacturer data 0x0499;
//  - Inkbird IBS-TH1 / IBS-TH2 ("sps" / "tps"): the reading in the manufacturer data;
//  - Eddystone UID, URL, TLM (battery, temperature, advert count, uptime) and EID; iBeacon (UUID, major, minor, the
//    measured power);
//  - the AD structures themselves: the flags, the service data and the manufacturer data as hex, Apple Continuity's
//    message types, the appearance; what ble_ident.h makes of the device.
//
// Encrypted frames (BTHome encrypted, MiBeacon v4/v5) are read ONLY with the key the user set for that very address
// on this gateway (the BLE sensors module's key; the caller passes it, or nullptr). Without it the frame stays
// encrypted: "encrypted, no key on this gateway", nothing of it decoded. No key is ever guessed or tried, and the key
// is never written out: only whether there is one.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "ble_adv.h"

namespace gw {
namespace bdecode {

// ---- a small JSON writer into a fixed buffer (the module hands the text on as it is) ------------------------------
class Json {
 public:
  Json(char* buf, size_t cap);
  void obj(const char* key = nullptr);       // { (a member when key is given, else an element)
  void arr(const char* key = nullptr);       // [
  void end();                                // } or ]
  void str(const char* key, const char* v);  // escaped; nullptr: null
  void num(const char* key, double v, int decimals);
  void integer(const char* key, long long v);
  void boolean(const char* key, bool v);
  void hex(const char* key, const uint8_t* p, size_t n);   // "0A1B2C"
  bool ok() const { return ok_ && depth_ == 0; }
  size_t len() const { return n_; }
 private:
  char* b_;
  size_t cap_, n_ = 0;
  bool ok_ = true;
  uint8_t depth_ = 0;
  bool first_[12] = {};
  char close_[12] = {};
  void put(const char* s);
  void putc(char c);
  void sep(const char* key);
  void quoted(const char* s);
};

// ---- the formats ---------------------------------------------------------------------------------------------------
// An advertisement that carries readings or a beacon frame (the sniffer keeps the last such one per device).
bool carries(const bleadv::Advert& a);

struct Ruuvi {
  uint8_t format;          // 5 (RAWv2) or 3 (RAWv1)
  bool hasT, hasH, hasP, hasAcc, hasBatt, hasTx, hasMove, hasSeq, hasMac;
  float t, h, p;           // °C, %, hPa
  float ax, ay, az;        // g
  float batt;              // V
  int8_t tx;               // dBm
  uint8_t move;
  uint16_t seq;
  uint8_t mac[6];
};
bool ruuvi(const bleadv::Advert& a, Ruuvi* out);

struct Inkbird {
  float t, h;              // °C, %
  bool hasH;
  bool external;           // the external probe
  uint8_t batt;            // %
  char model[12];          // "IBS-TH" / "IBS-TH2"
};
bool inkbird(const bleadv::Advert& a, Inkbird* out);

enum EddyFrame : uint8_t { E_NONE = 0, E_UID, E_URL, E_TLM, E_ETLM, E_EID };
struct Eddystone {
  uint8_t frame;           // EddyFrame
  int8_t tx;               // UID / URL / EID: the TX power at 0 m
  uint8_t ns[10], inst[6]; // UID
  char url[64];            // URL
  uint8_t eid[8];          // EID
  uint16_t mv;             // TLM: battery, mV (0: not supported)
  bool hasTemp;
  float temp;              // TLM: °C
  uint32_t advCount;       // TLM: advertisements sent since it started
  uint32_t uptime10;       // TLM: 0.1 s since it started
};
bool eddystone(const bleadv::Advert& a, Eddystone* out);

// Apple Continuity's message types in manufacturer data 0x004C ("Nearby info", "Handoff", ...): their count, names in
// out (at most max).
size_t appleTypes(const bleadv::Advert& a, const char** out, size_t max);

// One line for the device list: "22.5 °C · 45 % · 89 %", "encrypted", "iBeacon 1 / 2", "TLM 3.01 V · 21.5 °C"; ""
// when it says nothing readable. key: as detail().
void summary(const bleadv::Advert& a, const uint8_t* key, char* out, size_t cap);

// The device sheet's "decoded" object: {ident, readings, beacon, apple, adv: {...}, data_adv?: {...}}. last: the last
// advertisement heard (lastAgo s ago); data: the last that carried readings or a beacon frame (nullptr: none), dataAgo
// s ago; the readings and the beacon come from it (else from last). key: the user's key for this device's address
// on this gateway (16 bytes), or nullptr - it decrypts, it is never written. The JSON's length; 0 when cap was too
// small (out then holds nothing usable).
size_t detail(const bleadv::Advert* last, uint32_t lastAgo, const bleadv::Advert* data, uint32_t dataAgo,
              const uint8_t* key, char* out, size_t cap);

}  // namespace bdecode
}  // namespace gw
