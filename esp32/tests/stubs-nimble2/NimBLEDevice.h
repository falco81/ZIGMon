// stub: NimBLE-Arduino 2.x (the signatures that changed from 1.4: const references for the
// service lists, getResults() for a blocking scan in ms, a pointer from getDevice(), a connect
// timeout in ms, setPower in dBm)
#pragma once
#include <stdint.h>
#include <time.h>
#include <functional>
#include <string>
#include <vector>
#define BLE_ADDR_PUBLIC 0
typedef struct { uint8_t type; uint8_t val[6]; } ble_addr_t;   // (BLE HID) NimBLE's C address
typedef enum { ESP_PWR_LVL_N12 = 0, ESP_PWR_LVL_P3 = 5, ESP_PWR_LVL_P9 = 7 } esp_power_level_t;
enum class NimBLETxPowerType { All = 0, Advertise = 1, Scan = 2, Connection = 3 };
class NimBLEUUID {
 public:
  NimBLEUUID(const std::string& uuid);
  NimBLEUUID(uint16_t uuid);
  NimBLEUUID(const char* uuid);
  bool operator==(const NimBLEUUID& rhs) const;
  std::string toString() const;
};
class NimBLEAddress {
 public:
  NimBLEAddress();
  NimBLEAddress(const uint64_t& address, uint8_t type);
  NimBLEAddress(const ble_addr_t address);
  NimBLEAddress(const std::string& stringAddress, uint8_t type);
  std::string toString() const;
  uint8_t getType() const;
  const uint8_t* getVal() const;
  operator uint64_t() const;
};
class NimBLEAttValue {
 public:
  operator std::string() const;
  const uint8_t* data() const;
  uint16_t length() const;
  uint16_t size() const;
};
class NimBLERemoteCharacteristic;
typedef std::function<void(NimBLERemoteCharacteristic* pBLERemoteCharacteristic, uint8_t* pData, size_t length,
                           bool isNotify)> notify_callback;
class NimBLERemoteDescriptor {
 public:
  const NimBLEUUID& getUUID() const;
  uint16_t getHandle() const;
  NimBLEAttValue readValue(time_t* timestamp = nullptr);
  bool writeValue(const uint8_t* data, size_t length, bool response = false) const;
};
class NimBLERemoteCharacteristic {
 public:
  NimBLEUUID getUUID() const;
  uint16_t getHandle() const;
  bool canBroadcast() const;
  bool canIndicate() const;
  const std::vector<NimBLERemoteDescriptor*>& getDescriptors(bool refresh = false) const;
  bool unsubscribe(bool response = true) const;
  bool canRead() const;
  bool canWrite() const;
  bool canWriteNoResponse() const;
  bool canNotify() const;
  NimBLEAttValue readValue(time_t* timestamp = nullptr);
  bool writeValue(const uint8_t* data, size_t length, bool response = false) const;
  bool subscribe(bool notifications = true, const notify_callback notifyCallback = nullptr, bool response = true) const;
};
class NimBLERemoteService {
 public:
  const NimBLEUUID& getUUID() const;
  uint16_t getStartHandle() const;
  NimBLERemoteCharacteristic* getCharacteristic(const NimBLEUUID& uuid) const;
  const std::vector<NimBLERemoteCharacteristic*>& getCharacteristics(bool refresh = false) const;
};
class NimBLEClient {
 public:
  bool connect(const NimBLEAddress& address, bool deleteAttributes = true, bool asyncConnect = false, bool exchangeMTU = true);
  bool disconnect(uint8_t reason = 0x13);
  bool isConnected() const;
  void setConnectTimeout(uint32_t timeout);
  int getRssi() const;
  NimBLERemoteService* getService(const NimBLEUUID& uuid);
  const std::vector<NimBLERemoteService*>& getServices(bool refresh = false);
  uint16_t getMTU() const;
};
class NimBLEAdvertisedDevice {
 public:
  NimBLEAddress getAddress() const;
  std::string getName() const;
  int8_t getRSSI() const;
  bool haveName() const;
  const std::vector<uint8_t>& getPayload() const;   // 2.x: a reference to the stored bytes
  uint8_t getAdvLength() const;
  uint8_t getAddressType() const;
};
class NimBLEScanResults {
 public:
  int getCount() const;
  const NimBLEAdvertisedDevice* getDevice(uint32_t idx) const;
};
// 2.x: the scan's callbacks (setScanCallbacks), const devices, and the end of a scan
class NimBLEScanCallbacks {
 public:
  virtual ~NimBLEScanCallbacks() {}
  virtual void onDiscovered(const NimBLEAdvertisedDevice* advertisedDevice);
  virtual void onResult(const NimBLEAdvertisedDevice* advertisedDevice);
  virtual void onScanEnd(const NimBLEScanResults& scanResults, int reason);
};
class NimBLEScan {
 public:
  bool start(uint32_t duration, bool isContinue = false, bool restart = true);
  NimBLEScanResults getResults(uint32_t duration, bool is_continue = false);
  NimBLEScanResults getResults();
  void setActiveScan(bool active);
  void setInterval(uint16_t intervalMs);
  void setWindow(uint16_t windowMs);
  void clearResults();
  bool stop();
  bool isScanning();
  void setDuplicateFilter(uint8_t enabled);
  void setMaxResults(uint8_t maxResults);
  void setScanCallbacks(NimBLEScanCallbacks* pScanCallbacks, bool wantDuplicates = false);
};
// (1.2.0) advertising, as NimBLE-Arduino 2.x has it (the Light remotes module's BLE lamps)
class NimBLEAddress;
class NimBLEAdvertisementData {
 public:
  bool addData(const uint8_t* data, size_t length);
  bool addData(const std::vector<uint8_t>& data);
};
class NimBLEAdvertising {
 public:
  bool start(uint32_t duration = 0, const NimBLEAddress* dirAddr = nullptr);
  bool stop();
  bool setConnectableMode(uint8_t mode);
  bool isAdvertising();
  void enableScanResponse(bool enable);
  void setMaxInterval(uint16_t maxInterval);
  void setMinInterval(uint16_t minInterval);
  bool setAdvertisementData(const NimBLEAdvertisementData& advertisementData);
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
class NimBLECharacteristic {
 public:
  void setValue(const uint8_t* data, size_t size);
  NimBLEAttValue getValue(time_t* timestamp = nullptr);
  bool notify(uint16_t connHandle = BLE_HS_CONN_HANDLE_NONE) const;
};
class NimBLEConnInfo {
 public:
  NimBLEAddress getIdAddress() const;
  uint16_t getConnHandle() const;
  bool isBonded() const;
  bool isEncrypted() const;
};
class NimBLEServer;
class NimBLEServerCallbacks {
 public:
  virtual ~NimBLEServerCallbacks() {}
  virtual void onConnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo);
  virtual void onDisconnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo, int reason);
  virtual uint32_t onPassKeyDisplay();
  virtual void onConfirmPassKey(NimBLEConnInfo& connInfo, uint32_t pin);
  virtual void onAuthenticationComplete(NimBLEConnInfo& connInfo);
};
class NimBLEServer {
 public:
  uint8_t getConnectedCount() const;
  bool disconnect(uint16_t connHandle, uint8_t reason = 0x13) const;
  void setCallbacks(NimBLEServerCallbacks* pCallbacks, bool deleteCallbacks = true);
  void updateConnParams(uint16_t connHandle, uint16_t minInterval, uint16_t maxInterval, uint16_t latency, uint16_t timeout) const;
  void advertiseOnDisconnect(bool enable);
  bool start();
};
class NimBLEHIDDevice {
 public:
  NimBLEHIDDevice(NimBLEServer* server);
  void setReportMap(uint8_t* map, uint16_t);
  void startServices() __attribute__((deprecated("Services are now started by the server when start() is called")));
  bool setManufacturer(const std::string& name);
  void setPnp(uint8_t sig, uint16_t vid, uint16_t pid, uint16_t version);
  void setHidInfo(uint8_t country, uint8_t flags);
  void setBatteryLevel(uint8_t level, bool notify = false);
  NimBLECharacteristic* getInputReport(uint8_t reportId);
  NimBLECharacteristic* getOutputReport(uint8_t reportId);
  NimBLECharacteristic* getProtocolMode();
  NimBLECharacteristic* getBootInput();
  NimBLECharacteristic* getBootOutput();
};

class NimBLEDevice {
 public:
  static NimBLEAdvertising* getAdvertising();
  static bool init(const std::string& deviceName);
  static bool setPower(int8_t dbm, NimBLETxPowerType type = NimBLETxPowerType::All);
  static NimBLEScan* getScan();
  static NimBLEClient* createClient();
  static bool deleteClient(NimBLEClient* pClient);
  static NimBLEServer* createServer();
  static bool setDeviceName(const std::string& deviceName);
  static void setSecurityAuth(bool bonding, bool mitm, bool sc);
  static void setSecurityIOCap(uint8_t iocap);
  static void setSecurityInitKey(uint8_t init_key);
  static void setSecurityRespKey(uint8_t init_key);
  static bool startSecurity(uint16_t connHandle, int* rcPtr = nullptr);
  static bool deleteBond(const NimBLEAddress& address);
  static int getNumBonds();
  static NimBLEAddress getBondedAddress(int index);
};
