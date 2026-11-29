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
class NimBLERemoteCharacteristic {
 public:
  NimBLEUUID getUUID() const;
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

class NimBLEDevice {
 public:
  static NimBLEAdvertising* getAdvertising();
  static bool init(const std::string& deviceName);
  static bool setPower(int8_t dbm, NimBLETxPowerType type = NimBLETxPowerType::All);
  static NimBLEScan* getScan();
  static NimBLEClient* createClient();
  static bool deleteClient(NimBLEClient* pClient);
};
