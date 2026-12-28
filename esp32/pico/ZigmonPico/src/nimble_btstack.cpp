// (Pico) NimBLE-Arduino 1.4's client and scan (NimBLEDevice.h) on BTstack, for the lock modules (yeelock, tuyalock), the
// Bluetooth proxy and the shared scanner (core_blescan.cpp): a connection is BTstack's LE link with our own GATT client
// over ATT (att_client.h, as on the Raspberry Pi); a scan is BTstack's LE scan (zgw_bt.h), each advertisement handed
// to the callbacks as it comes. Nothing of the server, HID or advertising is here: those modules are not in the Pico
// build (GW_WITH_NIMBLE 0).
#include <NimBLEDevice.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include <map>
#include <string>
#include <vector>

#include "Arduino.h"
#include "att_client.h"
#include "zgw_bt.h"
#include "zgw_thread.h"

using gw::att::Uuid;

// ---- UUID, address --------------------------------------------------------------------------------------------------
NimBLEUUID::NimBLEUUID() { memset(b, 0, sizeof b); }
NimBLEUUID::NimBLEUUID(const std::string& s) {
  Uuid u;
  if (!Uuid::parse(s, &u)) memset(u.b, 0, 16);
  memcpy(b, u.b, 16);
}
NimBLEUUID::NimBLEUUID(const char* s) : NimBLEUUID(std::string(s ? s : "")) {}
NimBLEUUID::NimBLEUUID(uint16_t v) { memcpy(b, Uuid::of16(v).b, 16); }
bool NimBLEUUID::operator==(const NimBLEUUID& o) const { return memcmp(b, o.b, 16) == 0; }
std::string NimBLEUUID::toString() const {
  Uuid u;
  memcpy(u.b, b, 16);
  return u.str();
}

NimBLEAddress::NimBLEAddress() {}
NimBLEAddress::NimBLEAddress(const uint64_t& a, uint8_t type) : type_(type) {
  for (int i = 0; i < 6; i++) mac_[i] = (uint8_t)(a >> (8 * (5 - i)));
}
NimBLEAddress::NimBLEAddress(ble_addr_t a) : type_(a.type) {
  for (int i = 0; i < 6; i++) mac_[i] = a.val[5 - i];
}
NimBLEAddress::NimBLEAddress(const std::string& s, uint8_t type) : type_(type) {
  unsigned v[6] = {0};
  if (sscanf(s.c_str(), "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6)
    for (int i = 0; i < 6; i++) mac_[i] = (uint8_t)v[i];
}
std::string NimBLEAddress::toString() const {
  char t[18];
  snprintf(t, sizeof t, "%02x:%02x:%02x:%02x:%02x:%02x", mac_[0], mac_[1], mac_[2], mac_[3], mac_[4], mac_[5]);
  return t;
}
uint8_t NimBLEAddress::getType() const { return type_; }
const uint8_t* NimBLEAddress::getNative() const { return mac_; }
NimBLEAddress::operator uint64_t() const {
  uint64_t v = 0;
  for (int i = 0; i < 6; i++) v = (v << 8) | mac_[i];
  return v;
}

// ---- the characteristic -----------------------------------------------------------------------------------------------
NimBLEUUID NimBLERemoteCharacteristic::getUUID() { return uuid_; }
uint16_t NimBLERemoteCharacteristic::getHandle() { return value_; }
bool NimBLERemoteCharacteristic::canBroadcast() { return props_ & 0x01; }
bool NimBLERemoteCharacteristic::canRead() { return props_ & 0x02; }
bool NimBLERemoteCharacteristic::canWriteNoResponse() { return props_ & 0x04; }
bool NimBLERemoteCharacteristic::canWrite() { return props_ & 0x08; }
bool NimBLERemoteCharacteristic::canNotify() { return props_ & 0x10; }
bool NimBLERemoteCharacteristic::canIndicate() { return props_ & 0x20; }
NimBLERemoteCharacteristic::~NimBLERemoteCharacteristic() {
  for (auto* d : descs_) delete d;
}
std::vector<NimBLERemoteDescriptor*>* NimBLERemoteCharacteristic::getDescriptors(bool) { return &descs_; }
NimBLEUUID NimBLERemoteDescriptor::getUUID() { return uuid_; }
uint16_t NimBLERemoteDescriptor::getHandle() { return handle_; }
NimBLEAttValue NimBLERemoteDescriptor::readValue() {
  std::vector<uint8_t> v;
  if (cl_ && cl_->att_) cl_->att_->read(handle_, &v);
  return NimBLEAttValue(v);
}
bool NimBLERemoteDescriptor::writeValue(const uint8_t* d, size_t n, bool response) {
  return cl_ && cl_->att_ && cl_->att_->write(handle_, d, n, response);
}
NimBLEAttValue NimBLERemoteCharacteristic::readValue(time_t*) {
  std::vector<uint8_t> v;
  if (cl_ && cl_->att_) cl_->att_->read(value_, &v);
  return NimBLEAttValue(v);
}
bool NimBLERemoteCharacteristic::writeValue(const uint8_t* d, size_t n, bool response) {
  return cl_ && cl_->att_ && cl_->att_->write(value_, d, n, response);
}
bool NimBLERemoteCharacteristic::subscribe(bool notifications, notify_callback cb, bool response) {
  if (!cl_ || !cl_->att_ || !cccd_) return false;
  cb_ = cb;
  uint8_t v[2] = {(uint8_t)(notifications ? 1 : 2), 0};
  return cl_->att_->write(cccd_, v, 2, true) || (!response && cl_->att_->alive());
}
bool NimBLERemoteCharacteristic::unsubscribe(bool) {
  if (!cl_ || !cl_->att_ || !cccd_) return false;
  uint8_t v[2] = {0, 0};
  cb_ = nullptr;
  return cl_->att_->write(cccd_, v, 2, true);
}

// ---- the service ---------------------------------------------------------------------------------------------------
NimBLERemoteService::~NimBLERemoteService() {
  for (auto* c : chrs_) delete c;
}
NimBLEUUID NimBLERemoteService::getUUID() { return uuid_; }
uint16_t NimBLERemoteService::getStartHandle() { return start_; }
std::vector<NimBLERemoteCharacteristic*>* NimBLERemoteService::getCharacteristics(bool refresh) {
  if ((!known_ || refresh) && cl_ && cl_->att_) {
    gw::att::Svc s;
    s.start = start_;
    s.end = end_;
    memcpy(s.uuid.b, uuid_.b, 16);
    if (cl_->att_->characteristics(&s)) {
      for (auto* c : chrs_) delete c;
      chrs_.clear();
      for (auto& c : s.chrs) {
        auto* r = new NimBLERemoteCharacteristic();
        r->cl_ = cl_;
        memcpy(r->uuid_.b, c.uuid.b, 16);
        r->value_ = c.value;
        r->cccd_ = c.cccd;
        r->props_ = c.props;
        for (auto& dd : c.descs) {
          auto* x = new NimBLERemoteDescriptor();
          x->cl_ = cl_;
          memcpy(x->uuid_.b, dd.second.b, 16);
          x->handle_ = dd.first;
          r->descs_.push_back(x);
        }
        chrs_.push_back(r);
      }
      known_ = true;
    }
  }
  return &chrs_;
}
NimBLERemoteCharacteristic* NimBLERemoteService::getCharacteristic(const NimBLEUUID& u) {
  for (auto* c : *getCharacteristics(false))
    if (c->uuid_ == u) return c;
  return nullptr;
}

// ---- the client ---------------------------------------------------------------------------------------------------
NimBLEClient::~NimBLEClient() {
  disconnect();
  clearAttrs();
}
void NimBLEClient::clearAttrs() {
  for (auto* s : svcs_) delete s;
  svcs_.clear();
  svcKnown_ = false;
}
void NimBLEClient::setConnectTimeout(uint8_t s) { timeoutS_ = s ? s : 10; }
bool NimBLEClient::connect(const NimBLEAddress& a, bool deleteAttributes) {
  disconnect();
  if (deleteAttributes) clearAttrs();
  peer_ = a;
  std::string why;
  std::string mac = a.toString();
  for (auto& c : mac) c = (char)toupper((unsigned char)c);
  int fd = gw::att::connectLe(mac.c_str(), a.getType(), timeoutS_ * 1000, &why);
  if (fd < 0) return false;
  att_ = new gw::att::Client();
  att_->onNotify([this](uint16_t h, const uint8_t* d, size_t n, bool isNotify) {
    for (auto* s : svcs_)
      for (auto* c : s->chrs_)
        if (c->value_ == h && c->cb_) {
          std::vector<uint8_t> copy(d, d + n);
          c->cb_(c, copy.data(), copy.size(), isNotify);
          return;
        }
  });
  if (!att_->begin(fd)) {
    delete att_;
    att_ = nullptr;
    return false;
  }
  return true;
}
int NimBLEClient::disconnect(uint8_t) {
  if (att_) {
    att_->close();
    delete att_;
    att_ = nullptr;
  }
  return 0;
}
bool NimBLEClient::isConnected() { return att_ && att_->alive(); }
int NimBLEClient::getRssi() { return 0; }   // (Pico) not over ATT: the scan's RSSI stands
uint16_t NimBLEClient::getMTU() { return att_ ? att_->mtu() : 23; }
std::vector<NimBLERemoteService*>* NimBLEClient::getServices(bool refresh) {
  if ((!svcKnown_ || refresh) && att_) {
    std::vector<gw::att::Svc> l;
    if (att_->services(&l)) {
      clearAttrs();
      for (auto& s : l) {
        auto* r = new NimBLERemoteService();
        r->cl_ = this;
        memcpy(r->uuid_.b, s.uuid.b, 16);
        r->start_ = s.start;
        r->end_ = s.end;
        svcs_.push_back(r);
      }
      svcKnown_ = true;
    }
  }
  if (refresh)
    for (auto* s : svcs_) s->getCharacteristics(false);
  return &svcs_;
}
NimBLERemoteService* NimBLEClient::getService(const NimBLEUUID& u) {
  for (auto* s : *getServices(false))
    if (s->uuid_ == u) return s;
  return nullptr;
}

// ---- the advertised device, the scan --------------------------------------------------------------------------------
NimBLEAddress NimBLEAdvertisedDevice::getAddress() { return addr_; }
std::string NimBLEAdvertisedDevice::getName() { return name_; }
int NimBLEAdvertisedDevice::getRSSI() { return rssi_; }
bool NimBLEAdvertisedDevice::haveName() { return !name_.empty(); }
uint8_t* NimBLEAdvertisedDevice::getPayload() { return payload_.data(); }
size_t NimBLEAdvertisedDevice::getPayloadLength() { return payload_.size(); }
uint8_t NimBLEAdvertisedDevice::getAddressType() { return addr_.type_; }
int NimBLEScanResults::getCount() { return (int)devs_.size(); }
NimBLEAdvertisedDevice NimBLEScanResults::getDevice(uint32_t i) { return i < devs_.size() ? devs_[i] : NimBLEAdvertisedDevice(); }

namespace {
struct ScanState {
  zstd::mutex mx;
  NimBLEAdvertisedDeviceCallbacks* cb = nullptr;
  bool active = false;
  uint16_t interval = 100, window = 100;
  uint8_t maxResults = 0xFF;
  bool collect = false;                          // a blocking start(): results gathered
  std::map<uint64_t, NimBLEAdvertisedDevice> found;
  NimBLEScanResults last;
  volatile uint32_t stopAt = 0;                  // millis(); 0 = no end
  volatile bool running = false;
  void (*done)(NimBLEScanResults) = nullptr;
};
ScanState& st() {
  static ScanState* s = new ScanState();
  return *s;
}

// the name from the advertising data (0x09 complete, 0x08 shortened)
std::string nameOf(const uint8_t* d, size_t n) {
  for (size_t i = 0; i + 1 < n;) {
    uint8_t l = d[i];
    if (!l || i + 1 + l > n) break;
    if (d[i + 1] == 0x09 || d[i + 1] == 0x08) return std::string((const char*)d + i + 2, l - 1);
    i += 1 + l;
  }
  return "";
}

void onAdv(const uint8_t mac[6], uint8_t type, int rssi, const uint8_t* data, size_t len, void*) {
  ScanState& s = st();
  if (s.stopAt && (int32_t)(millis() - s.stopAt) >= 0) return;
  NimBLEAdvertisedDevice d;
  memcpy(d.addr_.mac_, mac, 6);
  d.addr_.type_ = type;
  d.rssi_ = rssi;
  d.payload_.assign(data, data + len);
  d.name_ = nameOf(data, len);
  if (s.cb) s.cb->onResult(&d);
  if (s.collect && s.maxResults) {
    std::lock_guard<zstd::mutex> g(s.mx);
    uint64_t k = (uint64_t)d.addr_;
    auto it = s.found.find(k);
    if (it == s.found.end()) {
      if (s.found.size() < 64) s.found[k] = d;
    } else {
      if (d.name_.empty()) d.name_ = it->second.name_;
      it->second = d;
    }
  }
}

// a timed scan's end, for start(seconds, callback)
void watchEnd() {
  zstd::thread([] {
    ScanState& s = st();
    while (s.running && s.stopAt && (int32_t)(millis() - s.stopAt) < 0) zstd::sleep_ms(50);
    if (!s.running) return;
    zbt::stopScan();
    s.running = false;
    NimBLEScanResults r;
    {
      std::lock_guard<zstd::mutex> g(s.mx);
      for (auto& kv : s.found) r.devs_.push_back(kv.second);
      s.found.clear();
      s.collect = false;
      s.last = r;
    }
    if (s.done) s.done(r);
  }, 3072, "scanend").detach();
}
}  // namespace

NimBLEScanResults NimBLEScan::start(uint32_t seconds, bool) {
  ScanState& s = st();
  if (seconds == 0 || seconds > 60) seconds = 10;
  {
    std::lock_guard<zstd::mutex> g(s.mx);
    s.found.clear();
    s.collect = true;
  }
  zbt::setAdvCallback(onAdv, nullptr);
  s.stopAt = 0;
  s.running = true;
  zbt::startScan(s.active, s.interval, s.window);
  uint32_t until = millis() + seconds * 1000u;
  while ((int32_t)(until - millis()) > 0 && s.running) zstd::sleep_ms(50);
  zbt::stopScan();
  s.running = false;
  NimBLEScanResults r;
  std::lock_guard<zstd::mutex> g(s.mx);
  for (auto& kv : s.found) r.devs_.push_back(kv.second);
  s.found.clear();
  s.collect = false;
  s.last = r;
  return r;
}
bool NimBLEScan::start(uint32_t seconds, void (*done)(NimBLEScanResults), bool) {
  ScanState& s = st();
  zbt::setAdvCallback(onAdv, nullptr);
  {
    std::lock_guard<zstd::mutex> g(s.mx);
    s.found.clear();
    s.collect = s.maxResults != 0;
  }
  s.done = done;
  s.stopAt = seconds ? millis() + seconds * 1000u : 0;
  if (s.stopAt == 0) s.stopAt = 0;
  if (!zbt::startScan(s.active, s.interval, s.window)) return false;
  s.running = true;
  if (seconds) watchEnd();
  return true;
}
void NimBLEScan::setActiveScan(bool a) { st().active = a; }
void NimBLEScan::setInterval(uint16_t ms) { st().interval = ms; }
void NimBLEScan::setWindow(uint16_t ms) { st().window = ms; }
void NimBLEScan::clearResults() {
  std::lock_guard<zstd::mutex> g(st().mx);
  st().found.clear();
  st().last.devs_.clear();
}
bool NimBLEScan::stop() {
  zbt::stopScan();
  st().running = false;
  return true;
}
bool NimBLEScan::isScanning() { return st().running && zbt::scanning(); }
void NimBLEScan::setDuplicateFilter(bool) {}
void NimBLEScan::setMaxResults(uint8_t n) { st().maxResults = n; }
void NimBLEScan::setAdvertisedDeviceCallbacks(NimBLEAdvertisedDeviceCallbacks* cb, bool) { st().cb = cb; }

// ---- the device ---------------------------------------------------------------------------------------------------
void NimBLEDevice::init(const std::string&) { zbt::begin(); }
void NimBLEDevice::setPower(esp_power_level_t, esp_ble_power_type_t) {}
NimBLEScan* NimBLEDevice::getScan() {
  static NimBLEScan s;
  return &s;
}
NimBLEClient* NimBLEDevice::createClient() { return new NimBLEClient(); }
bool NimBLEDevice::deleteClient(NimBLEClient* c) {
  delete c;
  return true;
}

// ---- advertising (the Light remotes module's BLE lamps): BTstack's LE advertising, non-connectable ------------------
void NimBLEAdvertisementData::addData(const std::string& d) { data_ += d; }
void NimBLEAdvertisementData::addData(char* d, size_t n) { data_.append(d, n); }
void NimBLEAdvertising::setAdvertisementType(uint8_t t) { type_ = t == 0 ? 3 : t; }   // NimBLE 1.4's "0" here is non-connectable
void NimBLEAdvertising::setAdvertisementData(NimBLEAdvertisementData& d) {
  len_ = (uint8_t)(d.data_.size() > 31 ? 31 : d.data_.size());
  memcpy(data_, d.data_.data(), len_);
}
void NimBLEAdvertising::setScanResponse(bool) {}
void NimBLEAdvertising::setMinInterval(uint16_t v) { min_ = v; }
void NimBLEAdvertising::setMaxInterval(uint16_t v) { max_ = v; }
bool NimBLEAdvertising::start(uint32_t, void (*)(NimBLEAdvertising*)) {
  if (!zbt::begin()) return false;
  zbt::advertise(data_, len_, min_, max_, true);
  on_ = true;
  return true;
}
void NimBLEAdvertising::stop() {
  zbt::advertise(nullptr, 0, 0, 0, false);
  on_ = false;
}
bool NimBLEAdvertising::isAdvertising() { return on_; }
NimBLEAdvertising* NimBLEDevice::getAdvertising() {
  static NimBLEAdvertising a;
  return &a;
}
