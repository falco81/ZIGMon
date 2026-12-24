// ZIGMon ESP32 Gateway - what ZIGMon already has (PROTOCOL.md 11.11): the portable part.
//
// ZIGMon pushes a list of the devices it already has by another route (POST /zigmon/v1/known):
// Zigbee devices, Shelly Wi-Fi devices, BLE devices added on another gateway, the other gateways.
// The BLE scan lists (Find sensors, Find nearby) and the sensors / tags lists then say "already in
// ZIGMon as <name>" for a device the gateway hears. The rules are deterministic, never by name:
//  - Zigbee: an IEEE address (EUI-64) made from a MAC-48 has FF:FE inserted in the middle
//    (IEEE 0xC02CEDFFFE2126A8 = MAC C0:2C:ED:21:26:A8). A Shelly BLU ZB device (BLU H&T ZB, BLU
//    Button1 ZB...) advertises over Bluetooth from that MAC-48 (as observed). An EUI-64 without
//    FF:FE in the middle matches nothing.
//  - Shelly Wi-Fi (Gen2+, ESP32) and the ZIGMon gateways: the ESP32's base-MAC scheme - Wi-Fi STA =
//    base, AP = +1, Bluetooth = +2, Ethernet = +3. The Wi-Fi MAC + 2 is the match ZIGMon said
//    (usually "exact"); + 1 and + 3 are "likely" (a device that numbers its interfaces otherwise).
//    ESP-IDF adds to the last byte (it wraps); the carried sum is matched too.
//  - BLE (added on another gateway): the same address.
// Unit-tested natively (tests/test_known.cpp); core_known.cpp keeps the table and speaks JSON.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace known {

enum Via : uint8_t { V_ZIGBEE = 0, V_SHELLY, V_BLE, V_GATEWAY, V_COUNT };
enum Match : uint8_t { M_EXACT = 0, M_LIKELY };

static const size_t KNOWN_NAME_MAX = 32;
static const size_t KNOWN_MODEL_MAX = 24;
static const size_t MAX_ENTRIES = 512;        // with PSRAM; without it core_known.cpp keeps fewer
static const size_t MAX_CANDS_PER_ENTRY = 6;

struct Entry {
  uint8_t mac[6];              // as ZIGMon gave it (an EUI-64 already turned into its MAC-48)
  uint8_t via;                 // Via
  uint8_t match;               // Match: what ZIGMon said
  char name[KNOWN_NAME_MAX + 1];
  char model[KNOWN_MODEL_MAX + 1];
  char gw[KNOWN_NAME_MAX + 1];       // V_BLE: the gateway it is added on
};

struct Cand {                  // one Bluetooth address an entry is heard as
  uint64_t addr;
  uint16_t entry;
  uint8_t match;
};

struct Seen {                  // what the gateway heard of an entry (zero: nothing)
  uint8_t heard[6];
  int8_t rssi, best;
  uint8_t match;
  uint32_t at;                 // Unix s (0: the clock was not set)
  uint32_t ms;                 // millis() of the last packet
  uint32_t n;                  // packets
};

struct Table {
  Entry* e = nullptr;          // capacity cap
  Cand* c = nullptr;           // capacity cap * MAX_CANDS_PER_ENTRY
  Seen* s = nullptr;           // capacity cap (optional)
  size_t cap = 0, n = 0, nc = 0;
  size_t skipped = 0, dropped = 0;   // bad entries, entries over the cap
};

// ---- addresses ---------------------------------------------------------------------------------
uint64_t u64(const uint8_t mac[6]);
void fromU64(uint64_t v, uint8_t mac[6]);
// mac + n on the last byte, as ESP-IDF derives its interface MACs (wraps within the byte)
void addLast(const uint8_t in[6], int n, uint8_t out[6]);
// mac + n as a 48-bit number (carries)
void addCarry(const uint8_t in[6], int n, uint8_t out[6]);
// EUI-64 -> MAC-48: false unless bytes 3 and 4 are FF FE
bool euiToMac(const uint8_t eui[8], uint8_t mac[6]);
// MAC-48 -> EUI-64: FF FE inserted in the middle
void macToEui(const uint8_t mac[6], uint8_t eui[8]);
// 12 or 16 hex digits, with or without ':' '-' '.' separators or a "0x" in front ("C02CED2126A8",
// "c0:2c:ed:21:26:a8", "0xC02CEDFFFE2126A8"). A 16-digit one is an EUI-64: its MAC-48 (*wasEui set).
bool parseId(const char* s, uint8_t mac[6], bool* wasEui = nullptr);
void hex12(const uint8_t mac[6], char out[13]);   // "C02CED2126A8"

// ---- words ---------------------------------------------------------------------------------------
int viaOf(const char* s);              // -1 unknown
const char* viaName(uint8_t v);        // "zigbee", "shelly", "ble", "gateway"
const char* viaLabel(uint8_t v);       // "Zigbee", "Shelly Wi-Fi", "Bluetooth", "gateway"
const char* matchName(uint8_t m);      // "exact", "likely"
// Copies at most cap-1 bytes of UTF-8 without cutting a character; control characters become spaces.
void cleanText(const char* in, char* out, size_t cap);

// ---- the table -----------------------------------------------------------------------------------
void clear(Table& t);
// One entry of the list: nullptr when kept, else why it was skipped (t.skipped / t.dropped count).
const char* add(Table& t, const char* mac, const char* name, const char* via, const char* model, const char* match,
                const char* gw);
// After the last add: the candidates sorted for lookup, the seen slots cleared.
void finish(Table& t);
// The entry a Bluetooth address belongs to (-1: none), and how sure (*match). Exact before likely.
int lookup(const Table& t, const uint8_t mac[6], uint8_t* match);
// A packet heard from mac: noted in the entry's seen slot. The entry, or -1.
int heard(Table& t, const uint8_t mac[6], int8_t rssi, uint32_t unixNow, uint32_t ms);
// (blesniff, PROTOCOL.md 23) A Bluetooth name that equals an entry's name (ASCII case ignored, at least
// KNOWN_CLASH_MIN characters) heard from an address that belongs to no entry of that name: the first such entry,
// else -1. Only a name: the caller decides whether the address is one that stays (public / random static).
static const size_t KNOWN_CLASH_MIN = 4;
int nameClash(const Table& t, const char* name, const uint8_t mac[6]);

// (blesniff / wifisniff, PROTOCOL.md 23.8) The Wi-Fi side: a station or an access point heard by the Wi-Fi sniffer
// whose address is a Shelly Wi-Fi device's or a ZIGMon gateway's as ZIGMon gave it (its Wi-Fi station MAC: exact), or
// that address + 1 on the last byte (the ESP32's soft-AP MAC: likely). Zigbee and Bluetooth entries never match here.
int lookupWifi(const Table& t, const uint8_t mac[6], uint8_t* match);
// How many entries of each Via the list has (byVia[V_COUNT], zeroed here).
void countVia(const Table& t, uint32_t byVia[V_COUNT]);
// How many entries had a packet heard within windowMs before nowMs (millis(), wraps).
size_t heardWithin(const Table& t, uint32_t nowMs, uint32_t windowMs);

// The sentence a list row shows: "Already in ZIGMon as Temp-Obyvak (Zigbee)",
// "Probably in ZIGMon as Plug (Shelly Wi-Fi)", "Already added on Hall as Car keys",
// "This is the gateway Hall".
void label(const Entry& e, uint8_t match, char* out, size_t cap);

}  // namespace known
}  // namespace gw
