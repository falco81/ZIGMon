// (Pico) Bluetooth on the Pico 2 W's CYW43439 through BTstack (arduino-pico's "IPv4 + Bluetooth" stack): the parts the
// gateway's NimBLE-shaped layer (nimble_btstack.cpp, att_client.cpp) and its audio (pico_audio.cpp) need. BLE scanning
// with a callback per advertisement, LE connections, raw ATT PDUs per connection (our own GATT client, as on the
// Raspberry Pi), and the controller's state. Every BTstack call is made under arduino-pico's BluetoothLock.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>

namespace zbt {

// BTstack and the controller up (once; the first caller waits up to 5 s for HCI_STATE_WORKING)
bool begin();
bool up();

// ---- scanning ------------------------------------------------------------------------------------------------------
// one report: the address in printed order (MSB first), its type (0 public, 1 random), RSSI, the advertising data -
// with an active scan, a scan response comes merged after the advertisement it answers (as NimBLE hands them)
typedef void (*AdvCb)(const uint8_t mac[6], uint8_t type, int rssi, const uint8_t* data, size_t len, void* ctx);
void setAdvCallback(AdvCb cb, void* ctx);
bool startScan(bool active, uint16_t intervalMs, uint16_t windowMs);
void stopScan();
bool scanning();
uint32_t advCount();

// ---- LE connections and ATT ----------------------------------------------------------------------------------------
// a connection to mac (printed order) of that type: its handle, or -1 and why
int connectLe(const uint8_t mac[6], uint8_t type, int timeoutMs, std::string* why);
void disconnect(int handle);
bool connected(int handle);
int attSend(int handle, const uint8_t* pdu, size_t n);              // n, or -1 (gone)
int attRecv(int handle, uint8_t* buf, size_t cap, int timeoutMs);   // one PDU's length; 0 gone; -1 timeout
void attMtu(int handle, uint16_t mtu);                              // the MTU the exchange agreed on
int rssi(int handle);

// ---- advertising: non-connectable (the Light remotes module's lamp packets, advType 3) or connectable (the
// Bluetooth remote, 0), or off ------------------
void advertise(const uint8_t* data, uint8_t len, uint16_t minUnits, uint16_t maxUnits, bool on, uint8_t advType = 3);

// ---- classic: the audio module's A2DP source lives in pico_audio.cpp; this only reports what the radio does --------
const char* stateText();

}  // namespace zbt
