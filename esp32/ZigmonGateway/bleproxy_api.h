// ZIGMon ESP32 Gateway - the Bluetooth proxy's protocol (firmware 1.6.0): the ESPHome native API, as far as a Bluetooth
// proxy needs it, so Home Assistant adds the gateway as an "ESPHome" device and uses its Bluetooth - the
// advertisements it hears, and connections (GATT) it makes for Home Assistant.
//
// Portable (no Arduino): the plaintext framing (0x00, varint size, varint type, protobuf), the messages a proxy
// answers (Hello, Authentication, DeviceInfo, ListEntities, Ping, Disconnect, the Bluetooth ones), and the replies
// the radio's results become. The field numbers are the ESPHome API's (api.proto, as aioesphomeapi carries it).
// The radio is behind Backend: on the gateway mod_bleproxy.cpp (NimBLE, the BLE task), in the tests a fake one.
// One Server per TCP client, used by one task.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace bleproxy {

// What the proxy tells Home Assistant it can do (aioesphomeapi BluetoothProxyFeature).
enum Feature : uint32_t {
  F_PASSIVE_SCAN = 1u << 0,
  F_ACTIVE_CONNECTIONS = 1u << 1,
  F_REMOTE_CACHING = 1u << 2,
  F_RAW_ADVERTISEMENTS = 1u << 5,
  F_STATE_AND_MODE = 1u << 6,
};

// The message types (api.proto's ids) this proxy knows.
enum MsgType : uint32_t {
  M_HELLO_REQ = 1, M_HELLO_RESP = 2, M_AUTH_REQ = 3, M_AUTH_RESP = 4, M_DISCONNECT_REQ = 5, M_DISCONNECT_RESP = 6,
  M_PING_REQ = 7, M_PING_RESP = 8, M_DEVICE_INFO_REQ = 9, M_DEVICE_INFO_RESP = 10, M_LIST_ENTITIES_REQ = 11,
  M_LIST_ENTITIES_DONE = 19, M_SUBSCRIBE_STATES = 20, M_SUBSCRIBE_LOGS = 28, M_SUBSCRIBE_HA_SERVICES = 34,
  M_GET_TIME_REQ = 36, M_GET_TIME_RESP = 37, M_SUBSCRIBE_HA_STATES = 38,
  M_BT_SUBSCRIBE_ADV = 66, M_BT_DEVICE_REQ = 68, M_BT_CONNECTION = 69, M_BT_GET_SERVICES = 70, M_BT_SERVICES = 71,
  M_BT_SERVICES_DONE = 72, M_BT_READ = 73, M_BT_READ_RESP = 74, M_BT_WRITE = 75, M_BT_READ_DESC = 76,
  M_BT_WRITE_DESC = 77, M_BT_NOTIFY = 78, M_BT_NOTIFY_DATA = 79, M_BT_SUBSCRIBE_FREE = 80, M_BT_FREE = 81,
  M_BT_ERROR = 82, M_BT_WRITE_RESP = 83, M_BT_NOTIFY_RESP = 84, M_BT_PAIRING = 85, M_BT_UNPAIRING = 86,
  M_BT_UNSUBSCRIBE_ADV = 87, M_BT_CLEAR_CACHE = 88, M_BT_RAW_ADVS = 93, M_BT_SCANNER_STATE = 126,
  M_BT_SCANNER_MODE = 127,
};

enum DeviceReq : uint32_t {
  REQ_CONNECT = 0, REQ_DISCONNECT = 1, REQ_PAIR = 2, REQ_UNPAIR = 3, REQ_CONNECT_V3_CACHE = 4,
  REQ_CONNECT_V3_NO_CACHE = 5, REQ_CLEAR_CACHE = 6,
};

// A growing byte buffer (malloc/realloc: PSRAM first on the gateway).
class Buf {
 public:
  ~Buf();
  bool put(const uint8_t* p, size_t n);
  bool byte(uint8_t b) { return put(&b, 1); }
  void clear() { n_ = 0; }
  void drop(size_t k);            // the first k bytes, sent
  const uint8_t* data() const { return p_; }
  size_t size() const { return n_; }
  void release();

 private:
  uint8_t* p_ = nullptr;
  size_t n_ = 0, cap_ = 0;
};

// Protobuf writing, as the messages need it.
class Pb {
 public:
  explicit Pb(Buf* b) : b_(b) {}
  void varint(uint64_t v);
  void tag(uint32_t field, uint8_t wire) { varint(((uint64_t)field << 3) | wire); }
  void u64(uint32_t f, uint64_t v) { if (v) { tag(f, 0); varint(v); } }
  void u32(uint32_t f, uint32_t v) { u64(f, v); }
  void boolean(uint32_t f, bool v) { if (v) { tag(f, 0); varint(1); } }
  void s32(uint32_t f, int32_t v) { if (v) { tag(f, 0); varint(((uint32_t)v << 1) ^ (uint32_t)(v >> 31)); } }
  void i32(uint32_t f, int32_t v) { if (v) { tag(f, 0); varint((uint64_t)(int64_t)v); } }
  void bytes(uint32_t f, const uint8_t* p, size_t n);
  void str(uint32_t f, const char* s);
  void packed64(uint32_t f, const uint64_t* v, size_t n);
  void fixed32(uint32_t f, uint32_t v);
  Buf* buf() { return b_; }

 private:
  Buf* b_;
};

// One received protobuf message, read field by field.
struct Field {
  uint32_t num;
  uint8_t wire;
  uint64_t v;            // varint / fixed
  const uint8_t* p;      // length-delimited
  size_t n;
};
bool nextField(const uint8_t* msg, size_t len, size_t* pos, Field* f);

// "aa:bb:cc:dd:ee:ff" <-> the API's address (big endian in 48 bits).
uint64_t macToAddr(const uint8_t mac[6]);
void addrToMac(uint64_t a, uint8_t mac[6]);
void uuidHalves(const uint8_t uuid[16], uint64_t* high, uint64_t* low);   // uuid: its bytes as written, MSB first
void uuid16(uint16_t u, uint8_t out[16]);                                 // a 16-bit UUID on the Bluetooth base

// What the gateway is, for HelloResponse and DeviceInfoResponse.
struct Info {
  const char* name;           // the node name (a-z 0-9 -)
  const char* friendlyName;
  const char* mac;            // "AA:BB:CC:DD:EE:FF"
  const char* btMac;
  const char* model;          // "ZIGMon Gateway (ESP32-S3)"
  const char* projectVersion; // the firmware's
  const char* password;       // "" = none
  uint8_t slots;              // connections at most (1-3)
};

// The radio, as the proxy uses it. The calls come from the Server's task; the results go back through the Server's
// on...() methods, from that same task (the gateway queues them over).
class Backend {
 public:
  virtual ~Backend() {}
  virtual void scan(bool on, bool active) = 0;
  virtual void connect(uint64_t addr, int addrType) = 0;     // addrType -1: not given
  virtual void disconnect(uint64_t addr) = 0;
  virtual void services(uint64_t addr) = 0;
  virtual void read(uint64_t addr, uint16_t handle, bool descriptor) = 0;
  virtual void write(uint64_t addr, uint16_t handle, bool descriptor, bool response, const uint8_t* d, size_t n) = 0;
  virtual void notify(uint64_t addr, uint16_t handle, bool on) = 0;
  virtual void clientGone() = 0;                             // the TCP client left: drop every connection
};

class Server {
 public:
  Server(Backend* be, const Info& info) : be_(be), info_(info) {}
  // Bytes from the TCP client. False: close the connection (a bad frame, a wrong password, a Disconnect).
  bool feed(const uint8_t* p, size_t n);
  Buf& out() { return out_; }       // to send
  bool closing() const { return closing_; }
  bool subscribed() const { return advSub_; }
  bool authed() const { return authed_; }
  bool activeMode() const { return active_; }
  void setActiveMode(bool a) { active_ = a; }

  // ---- from the radio ----
  void advert(const uint8_t mac[6], uint8_t addrType, int rssi, const uint8_t* data, size_t len);
  void flushAdverts();                // a batch (93) of what advert() collected
  size_t pendingAdverts() const { return nAdv_; }
  void onConnected(uint64_t addr, bool ok, uint16_t mtu, int err);
  void onDisconnected(uint64_t addr, int reason);
  void servicesBegin(uint64_t addr);
  void service(const uint8_t uuid[16], uint16_t handle);
  void characteristic(const uint8_t uuid[16], uint16_t handle, uint8_t props);
  void descriptor(const uint8_t uuid[16], uint16_t handle);
  void servicesDone(uint64_t addr);
  void onRead(uint64_t addr, uint16_t handle, const uint8_t* d, size_t n);
  void onWritten(uint64_t addr, uint16_t handle);
  void onNotifySet(uint64_t addr, uint16_t handle);
  void onNotifyData(uint64_t addr, uint16_t handle, const uint8_t* d, size_t n);
  void onError(uint64_t addr, uint16_t handle, int err);
  void sendFree();

  uint8_t used() const;
  static const size_t MAX_FRAME = 4096;
  static const size_t MAX_SLOTS = 3;
  static const size_t ADV_BATCH = 16;

 private:
  void handle(uint32_t type, const uint8_t* m, size_t n);
  void send(uint32_t type, Buf& msg);
  void sendScannerState();
  void flushService();
  bool slotOf(uint64_t addr, size_t* i) const;

  Backend* be_;
  Info info_;
  Buf in_, out_;
  bool hello_ = false, authed_ = false, closing_ = false, advSub_ = false, freeSub_ = false, active_ = true;
  uint64_t slots_[MAX_SLOTS] = {0};
  // a batch of advertisements
  struct Adv { uint64_t addr; int8_t rssi; uint8_t type; uint8_t len; uint8_t data[62]; };
  Adv adv_[ADV_BATCH];
  size_t nAdv_ = 0;
  // the service being listed (one message per service)
  Buf svc_;
  Buf chr_;
  bool inSvc_ = false, inChr_ = false;
  uint64_t svcAddr_ = 0;
  uint8_t svcUuid_[16] = {0};
  uint16_t svcHandle_ = 0;
  uint8_t chrUuid_[16] = {0};
  uint16_t chrHandle_ = 0;
  uint8_t chrProps_ = 0;
  Buf descs_;
};

}  // namespace bleproxy
}  // namespace gw
