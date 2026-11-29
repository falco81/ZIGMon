// ZIGMon ESP32 Gateway - the BLE sensor formats of the `blesense` module (PROTOCOL.md 11.3, 11.10).
// Portable and unit-tested (tests/test_ble.cpp). Passive advertisements only: nothing here connects
// to a device. (1.3.0) A device's 16-byte key (BTHome's or a MiBeacon bindkey) decrypts its
// encrypted frames (AES-CCM, core_aesccm.h); the key is the caller's and is never kept or printed here.
//
//  - ATC1441 custom firmware (LYWSD03MMC): service data 0x181A, 13 bytes, big-endian.
//  - PVVX custom firmware ("custom" format): service data 0x181A, 15 bytes, little-endian.
//  - Xiaomi MiBeacon (service data 0xFE95): objects 0x1004 temperature, 0x1006 humidity, 0x100A
//    battery, 0x100D temperature + humidity, 0x1007 illuminance, 0x1008 moisture, 0x1009 conductivity,
//    (1.3.0) 0x1018 light, 0x1019 opening, 0x1017/0x4818 no-motion time, 0x000F/0x4A08 motion with
//    illuminance, 0x4803/0x4C03 battery, 0x4C01 temperature, 0x4C02/0x4C08 humidity, 0x4A01 battery
//    low; (1.3.0) MiBeacon v4/v5 encrypted frames with the device's bindkey.
//  - SwitchBot Meter / Meter Plus / Outdoor Meter: service data 0x0D00 or 0xFD3D.
//  - Govee H5072/H5075, H5074, H5179, H5101/H5102/H5174/H5177.
//  - BTHome v2 (service data 0xFCD2): (1.3.0) every object id of the format - sensors, binary
//    sensors, events (button, dimmer, command), device information - and encrypted frames with the
//    device's key; the packet id for de-duplication.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "ble_adv.h"

namespace gw {
namespace blesense {

enum Format : uint8_t { F_NONE = 0, F_ATC, F_PVVX, F_MIBEACON, F_SWITCHBOT, F_GOVEE, F_BTHOME, F_COUNT };
const char* formatName(uint8_t f);    // "atc1441", "pvvx", "mibeacon", "switchbot", "govee", "bthome", "auto"
const char* formatLabel(uint8_t f);   // "ATC1441 firmware", ...
int parseFormat(const char* s);       // F_NONE for "auto" / "", -1 when unknown

// ---- the quantities: numbers, the attrs of the sensor entity (PROTOCOL.md 11.3, 11.10) ----------------
// The first seven are 1.1.0's (and keep their bits); the rest came with BTHome's full object list.
enum QIndex : uint8_t {
  Q_I_TEMP = 0, Q_I_HUM, Q_I_BATT, Q_I_VOLT, Q_I_MOIST, Q_I_COND, Q_I_LUX,
  Q_I_PRESSURE, Q_I_MASS, Q_I_MASS_LB, Q_I_DEW, Q_I_COUNT, Q_I_ENERGY, Q_I_POWER, Q_I_PM25, Q_I_PM10, Q_I_CO2,
  Q_I_TVOC, Q_I_ROTATION, Q_I_DIST_MM, Q_I_DIST_M, Q_I_DURATION, Q_I_CURRENT, Q_I_SPEED, Q_I_UV, Q_I_VOLUME,
  Q_I_VOLUME_ML, Q_I_FLOW, Q_I_GAS, Q_I_WATER, Q_I_TIMESTAMP, Q_I_ACCEL, Q_I_GYRO, Q_I_VOL_STORAGE, Q_I_DIRECTION,
  Q_I_PRECIP, Q_I_CHANNEL, Q_I_RPM, Q_I_FREQ, Q_I_LIGHT_LEVEL, Q_I_PROGRESS, Q_I_SETTINGS_REV,
  N_QUANTITIES
};
typedef uint64_t QMask;
static const QMask Q_TEMP = 1ull << Q_I_TEMP, Q_HUM = 1ull << Q_I_HUM, Q_BATT = 1ull << Q_I_BATT,
                   Q_VOLT = 1ull << Q_I_VOLT, Q_MOIST = 1ull << Q_I_MOIST, Q_COND = 1ull << Q_I_COND,
                   Q_LUX = 1ull << Q_I_LUX;
inline QMask qbit(int i) { return (QMask)1 << i; }
const char* quantityKey(int i);       // "temperature", "humidity", ..., "pressure", "co2", "power", ...
const char* quantityLabel(int i);
const char* quantityUnit(int i);      // "°C", "%", "%", "V", "%", "µS/cm", "lx", "hPa", ...
uint8_t quantityDecimals(int i);      // how the value is rounded
float quantityStep(int i);            // the change an event waits for

// ---- binary sensors (BTHome 0x0F-0x2D, MiBeacon motion/opening/light): own entities -------------------
enum BIndex : uint8_t {
  B_GENERIC = 0, B_POWER, B_OPENING, B_BATTERY_LOW, B_CHARGING, B_CO, B_COLD, B_CONNECTIVITY, B_DOOR, B_GARAGE,
  B_GAS, B_HEAT, B_LIGHT, B_LOCK, B_WET, B_MOTION, B_MOVING, B_OCCUPANCY, B_PLUG, B_PRESENCE, B_PROBLEM, B_RUNNING,
  B_SAFETY, B_SMOKE, B_SOUND, B_TAMPER, B_VIBRATION, B_WINDOW, N_BINARY
};
const char* binaryKey(int i);         // "motion", "window", "opening", "smoke", ... (the entity id's suffix)
const char* binaryLabel(int i);       // "Motion", "Window", ...
const char* binaryClass(int i);       // ZIGMon's device_class: "motion", "opening", "door", "smoke", ...
int binaryFromBthome(uint8_t objectId);   // B_* or -1

// ---- events: a button's press, a dimmer's turn, a command ------------------------------------------------
static const int MAX_BUTTONS = 4;     // a BTHome frame's n-th 0x3A object is button n (Wall Switch 4: four)
enum Press : uint8_t { P_NONE = 0, P_PRESS = 1, P_DOUBLE = 2, P_TRIPLE = 3, P_LONG = 4, P_LONG_DOUBLE = 5,
                       P_LONG_TRIPLE = 6, P_HOLD = 0x80, P_HOLD_RELEASE = 0x81 };
const char* pressName(uint8_t ev);    // "press", "double_press", ..., "hold_press"; nullptr for 0 / unknown
const char* dimmerName(uint8_t ev);   // "rotate_left" | "rotate_right"; nullptr otherwise
const char* commandName(uint8_t ev);  // "off", "on", "toggle", "step_up", "step_down"; nullptr otherwise

struct Reading {
  uint8_t format;       // Format
  QMask have;           // quantities in this packet
  float v[N_QUANTITIES];
  uint32_t binHave;     // binary sensors in this packet (bits B_*)
  uint32_t binVal;      // ... their values
  uint8_t nButtons;     // button objects in this packet (a 0 = "no event" counts: it holds the place)
  uint8_t button[MAX_BUTTONS];   // Press per button
  bool hasDimmer;
  uint8_t dimmer;       // 1 left, 2 right
  uint8_t dimmerSteps;
  bool hasCommand;
  uint8_t command;
  bool hasPacketId;     // BTHome 0x00
  uint8_t packetId;
  uint16_t deviceType;  // BTHome 0xF0 (0 = none)
  uint32_t fwVersion;   // BTHome 0xF1/0xF2 (0 = none)
  char text[24];        // BTHome 0x53 (cut), "" when none
  bool encrypted;       // encrypted and not read: no key, or the wrong one (keyFailed)
  bool keyFailed;       // a key was given and the frame did not verify with it
  bool decrypted;       // read with the key
  bool keyable;         // an encryption a key can read (BTHome, MiBeacon v4/v5); the others are not readable
  uint32_t counter;     // the encryption counter of an encrypted frame (BTHome) or its ext. counter (MiBeacon)
  char model[24];       // "LYWSD03MMC", "H5075", "Meter Plus", "Shelly BLU H&T", ... or ""
};

// Decodes an advertisement. `allowGovee0001`: accept the H5101/H5102/H5177 frames (company id
// 0x0001) without a "GV..." name - for a device the user configured as Govee. key: the device's
// 16-byte key, or nullptr. True when the packet is in a known format.
bool parse(const bleadv::Advert& a, Reading* r, bool allowGovee0001 = false, const uint8_t* key = nullptr);

// A Shelly BLU device's name from its advertised name ("SBHT-003C" -> "Shelly BLU H&T") or its BTHome
// device type id; nullptr when it is not one this table knows.
const char* shellyModel(const char* bleName, uint16_t deviceType);

// Default quantities of a format (what its entity describes before any packet).
QMask defaultQuantities(uint8_t format, const char* model);

// BTHome's packet id: a new packet, not a repeat (the same id) or an older one (within 64 back), once
// a packet was heard less than 4 s ago; after that any id is new.
bool newPacket(bool haveLast, uint8_t lastId, uint32_t lastMs, uint8_t id, uint32_t nowMs);
// An encrypted frame's counter: a repeat or an older frame is refused (replay), unless the device
// restarted (a counter below 16 after a larger one).
bool newCounter(bool haveLast, uint32_t last, uint32_t counter);

// "22.5 °C · 45 % · 89 %" for the learn list (at most cap-1 bytes); binary sensors and events too.
void summary(const Reading& r, char* out, size_t cap);

}  // namespace blesense
}  // namespace gw
