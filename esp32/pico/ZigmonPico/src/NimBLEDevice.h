// (Pi) NimBLE-Arduino 1.4.x's client side for real (src/nimble_bluez.cpp: BlueZ, a GATT client over ATT); the server,
// HID and advertising parts declared only (their modules are not in the Raspberry Pi build). Was: stub: NimBLE-Arduino 1.4.x (NimBLEDevice, NimBLEScan and its advertised-device callbacks, NimBLEClient, NimBLERemote*)
#pragma once
#include <stdint.h>
#include <ctime>
#include <functional>
#include <string>
#include <vector>
#define BLE_ADDR_PUBLIC 0
typedef struct { uint8_t type; uint8_t val[6]; } ble_addr_t;   // (BLE HID) NimBLE's C address
typedef enum { ESP_PWR_LVL_N12 = 0, ESP_PWR_LVL_P3 = 5, ESP_PWR_LVL_P9 = 7 } esp_power_level_t;
typedef enum { ESP_BLE_PWR_TYPE_DEFAULT = 9 } esp_ble_power_type_t;
namespace gw { namespace att { class Client; struct Svc; } }
class NimBLEUUID {
 public:
  NimBLEUUID();
  NimBLEUUID(const std::string& uuid);
  NimBLEUUID(uint16_t uuid);
  NimBLEUUID(const char* uuid);
  bool operator==(const NimBLEUUID& rhs) const;
  bool operator!=(const NimBLEUUID& rhs) const { return !(*this == rhs); }
  std::string toString() const;
  uint8_t b[16];   // (Pi) little endian
};
class NimBLEAddress {
 public:
  NimBLEAddress();
  NimBLEAddress(const uint64_t& address, uint8_t type = BLE_ADDR_PUBLIC);
  NimBLEAddress(ble_addr_t address);
  NimBLEAddress(const std::string& stringAddress, uint8_t type = BLE_ADDR_PUBLIC);
  std::string toString() const;
  uint8_t getType() const;
  const uint8_t* getNative() const;
  operator uint64_t() const;
  uint8_t mac_[6] = {0};   // (Pi) printed order
  uint8_t type_ = 0;
};
class NimBLEAttValue {
 public:
  NimBLEAttValue() {}
  NimBLEAttValue(const std::vector<uint8_t>& v) : v_(v) {}
  operator std::string() const { return std::string(v_.begin(), v_.end()); }
  const uint8_t* data() const { return v_.data(); }
  uint16_t length() const { return (uint16_t)v_.size(); }
  uint16_t size() const { return (uint16_t)v_.size(); }
  std::vector<uint8_t> v_;
};
class NimBLEClient;
class NimBLERemoteService;
class NimBLERemoteCharacteristic;
typedef std::function<void(NimBLERemoteCharacteristic* pBLERemoteCharacteristic, uint8_t* pData, size_t length,
                           bool isNotify)> notify_callback;
class NimBLERemoteDescriptor {
 public:
  NimBLEUUID getUUID();
  uint16_t getHandle();
  NimBLEAttValue readValue();
  bool writeValue(const uint8_t* data, size_t length, bool response = false);
  NimBLEClient* cl_ = nullptr;   // (Pi)
  NimBLEUUID uuid_;
  uint16_t handle_ = 0;
};
class NimBLERemoteCharacteristic {
 public:
  NimBLEUUID getUUID();
  uint16_t getHandle();
  bool canBroadcast();
  bool canIndicate();
  std::vector<NimBLERemoteDescriptor*>* getDescriptors(bool refresh = false);
  bool unsubscribe(bool response = false);
  bool canRead();
  bool canWrite();
  bool canWriteNoResponse();
  bool canNotify();
  NimBLEAttValue readValue(time_t* timestamp = nullptr);
  bool writeValue(const uint8_t* data, size_t length, bool response = false);
  bool subscribe(bool notifications = true, notify_callback notifyCallback = nullptr, bool response = false);
  // (Pi)
  NimBLEClient* cl_ = nullptr;
  NimBLEUUID uuid_;
  uint16_t value_ = 0, cccd_ = 0;
  uint8_t props_ = 0;
  notify_callback cb_;
  std::vector<NimBLERemoteDescriptor*> descs_;
  ~NimBLERemoteCharacteristic();
};
class NimBLERemoteService {
 public:
  ~NimBLERemoteService();
  NimBLEUUID getUUID();
  uint16_t getStartHandle();
  NimBLERemoteCharacteristic* getCharacteristic(const NimBLEUUID& uuid);
  std::vector<NimBLERemoteCharacteristic*>* getCharacteristics(bool refresh = false);
  // (Pi)
  NimBLEClient* cl_ = nullptr;
  NimBLEUUID uuid_;
  uint16_t start_ = 0, end_ = 0;
  bool known_ = false;
  std::vector<NimBLERemoteCharacteristic*> chrs_;
};
class NimBLEClient {
 public:
  ~NimBLEClient();
  bool connect(const NimBLEAddress& address, bool deleteAttributes = true);
  int disconnect(uint8_t reason = 0x13);
  bool isConnected();
  void setConnectTimeout(uint8_t timeout);
  int getRssi();
  NimBLERemoteService* getService(const NimBLEUUID& uuid);
  std::vector<NimBLERemoteService*>* getServices(bool refresh = false);
  uint16_t getMTU();
  // (Pi)
  void clearAttrs();
  gw::att::Client* att_ = nullptr;
  uint8_t timeoutS_ = 10;
  bool svcKnown_ = false;
  std::vector<NimBLERemoteService*> svcs_;
  NimBLEAddress peer_;
};
class NimBLEAdvertisedDevice {
 public:
  NimBLEAddress getAddress();
  std::string getName();
  int getRSSI();
  bool haveName();
  uint8_t* getPayload();          // the advertisement (and scan response) as received
  size_t getPayloadLength();
  uint8_t getAddressType();
  // (Pi)
  NimBLEAddress addr_;
  int rssi_ = -127;
  std::string name_;
  std::vector<uint8_t> payload_;
};
// 1.4: what a scan hands each advertisement to (setAdvertisedDeviceCallbacks)
class NimBLEAdvertisedDeviceCallbacks {
 public:
  virtual ~NimBLEAdvertisedDeviceCallbacks() {}
  virtual void onResult(NimBLEAdvertisedDevice* advertisedDevice) = 0;
};
class NimBLEScanResults {
 public:
  int getCount();
  NimBLEAdvertisedDevice getDevice(uint32_t i);
  std::vector<NimBLEAdvertisedDevice> devs_;   // (Pi)
};
class NimBLEScan {
 public:
  bool start(uint32_t duration, void (*scanCompleteCB)(NimBLEScanResults), bool is_continue = false);
  NimBLEScanResults start(uint32_t duration, bool is_continue = false);
  void setActiveScan(bool active);
  void setInterval(uint16_t intervalMSecs);
  void setWindow(uint16_t windowMSecs);
  void clearResults();
  bool stop();
  bool isScanning();
  void setDuplicateFilter(bool enabled);
  void setMaxResults(uint8_t maxResults);
  void setAdvertisedDeviceCallbacks(NimBLEAdvertisedDeviceCallbacks* pAdvertisedDeviceCallbacks, bool wantDuplicates = false);
};
// (1.2.0) advertising, as NimBLE-Arduino 1.4 has it (the Light remotes module's BLE lamps)
// (Pico) BTstack's LE advertising (nimble_btstack.cpp): the Light remotes module's lamp packets
class NimBLEAdvertisementData {
 public:
  void addData(const std::string& data);
  void addData(char* data, size_t length);
  std::string data_;
};
class NimBLEAdvertising {
 public:
  void setAdvertisementType(uint8_t adv_type);
  void setAdvertisementData(NimBLEAdvertisementData& advertisementData);
  void setScanResponse(bool);
  void setMinInterval(uint16_t mininterval);
  void setMaxInterval(uint16_t maxinterval);
  bool start(uint32_t duration = 0, void (*advCompleteCB)(NimBLEAdvertising* pAdv) = nullptr);
  void stop();
  bool isAdvertising();
  uint8_t type_ = 3;              // ADV_NONCONN_IND
  uint16_t min_ = 0x20, max_ = 0x28;
  uint8_t data_[31];
  uint8_t len_ = 0;
  bool on_ = false;
};


// (BLE HID, PROTOCOL.md 19) the peripheral side: a GATT server, NimBLE's HID device, security, bonds
#define BLE_HS_IO_NO_INPUT_OUTPUT 3
#define BLE_GAP_CONN_MODE_UND 2
#define BLE_SM_PAIR_KEY_DIST_ENC 0x01
#define BLE_SM_PAIR_KEY_DIST_ID 0x02
#define BLE_HS_CONN_HANDLE_NONE 0xffff
struct ble_gap_sec_state { unsigned encrypted : 1; unsigned authenticated : 1; unsigned bonded : 1; unsigned key_size : 5; };
struct ble_gap_conn_desc {
  struct ble_gap_sec_state sec_state;
  ble_addr_t our_id_addr, peer_id_addr, our_ota_addr, peer_ota_addr;
  uint16_t conn_handle, conn_itvl, conn_latency, supervision_timeout;
  uint8_t role, master_clock_accuracy;
};
// (Pico) the GATT server on BTstack (nimble_btstack.cpp): each value kept here, read and written through BTstack's
// dynamic attributes, notified with att_server_notify
class NimBLECharacteristic {
 public:
  void setValue(const uint8_t* data, size_t size);
  NimBLEAttValue getValue();
  void notify(bool is_notification = true);
  uint16_t uuid_ = 0;
  uint16_t handle_ = 0;        // its value's attribute handle (0: not in the database yet)
  std::vector<uint8_t> v_;
};
class NimBLEConnInfo {
 public:
  NimBLEAddress getIdAddress();
  uint16_t getConnHandle();
  bool isBonded();
  bool isEncrypted();
};
class NimBLEServer;
class NimBLEServerCallbacks {
 public:
  virtual ~NimBLEServerCallbacks() {}
  virtual void onConnect(NimBLEServer* pServer);
  virtual void onConnect(NimBLEServer* pServer, ble_gap_conn_desc* desc);
  virtual void onDisconnect(NimBLEServer* pServer);
  virtual void onDisconnect(NimBLEServer* pServer, ble_gap_conn_desc* desc);
  virtual uint32_t onPassKeyRequest();
  virtual void onAuthenticationComplete(ble_gap_conn_desc* desc);
  virtual bool onConfirmPIN(uint32_t pin);
};
class NimBLEServer {
 public:
  size_t getConnectedCount();
  void setCallbacks(NimBLEServerCallbacks* pCallbacks, bool deleteCallbacks = true);
  void start();
  int disconnect(uint16_t connID, uint8_t reason = 0x13);
  void updateConnParams(uint16_t conn_handle, uint16_t minInterval, uint16_t maxInterval, uint16_t latency, uint16_t timeout);
  void advertiseOnDisconnect(bool);
  NimBLEServerCallbacks* cb_ = nullptr;   // (Pico)
};
class NimBLEHIDDevice {
 public:
  NimBLEHIDDevice(NimBLEServer*);
  virtual ~NimBLEHIDDevice();
  void reportMap(uint8_t* map, uint16_t);
  void startServices();
  void manufacturer(std::string name);
  NimBLECharacteristic* manufacturer();
  void pnp(uint8_t sig, uint16_t vid, uint16_t pid, uint16_t version);
  void hidInfo(uint8_t country, uint8_t flags);
  void setBatteryLevel(uint8_t level);
  NimBLECharacteristic* inputReport(uint8_t reportID);
  NimBLECharacteristic* outputReport(uint8_t reportID);
  NimBLECharacteristic* protocolMode();
  NimBLECharacteristic* bootInput();
  NimBLECharacteristic* bootOutput();
  // (Pico) what the database is built from at startServices()
  NimBLEServer* srv_;
  std::vector<uint8_t> map_;
  NimBLECharacteristic maker_, pnp_, info_, battery_, mode_, control_, bootIn_, bootOut_;
  std::vector<std::pair<uint8_t, NimBLECharacteristic*>> in_, out_;
  bool hasBootIn_ = false, hasBootOut_ = false, started_ = false;
};

class NimBLEDevice {
 public:
  static NimBLEAdvertising* getAdvertising();
  static void init(const std::string& deviceName);
  static void setPower(esp_power_level_t powerLevel, esp_ble_power_type_t powerType = ESP_BLE_PWR_TYPE_DEFAULT);
  static NimBLEScan* getScan();
  static NimBLEClient* createClient();
  static bool deleteClient(NimBLEClient* pClient);
  static NimBLEServer* createServer();
  static void setDeviceName(const std::string& deviceName);
  static void setSecurityAuth(bool bonding, bool mitm, bool sc);
  static void setSecurityIOCap(uint8_t iocap);
  static void setSecurityInitKey(uint8_t init_key);
  static void setSecurityRespKey(uint8_t init_key);
  static int startSecurity(uint16_t conn_id);
  static bool deleteBond(const NimBLEAddress& address);
  static int getNumBonds();
  static NimBLEAddress getBondedAddress(int index);
};
