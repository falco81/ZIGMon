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
#include <BluetoothLock.h>
#include <btstack.h>
#include "host/ble_store.h"
#include "zgw_hid_db.h"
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
void NimBLEAdvertising::setAdvertisementType(uint8_t t) { type_ = t == 2 ? 0 : 3; }   // NimBLE 1.4's conn modes: 2 undirected connectable (ADV_IND), else non-connectable
void NimBLEAdvertising::setAdvertisementData(NimBLEAdvertisementData& d) {
  len_ = (uint8_t)(d.data_.size() > 31 ? 31 : d.data_.size());
  memcpy(data_, d.data_.data(), len_);
}
void NimBLEAdvertising::setScanResponse(bool) {}
void NimBLEAdvertising::setMinInterval(uint16_t v) { min_ = v; }
void NimBLEAdvertising::setMaxInterval(uint16_t v) { max_ = v; }
bool NimBLEAdvertising::start(uint32_t, void (*)(NimBLEAdvertising*)) {
  if (!zbt::begin()) return false;
  zbt::advertise(data_, len_, min_, max_, true, type_);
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

// ---- (Pico) the GATT server: HID over GATT on BTstack (the Bluetooth remote module) ---------------------------------
// The database is BTstack's, built once at startServices() with att_db_util (as NimBLE builds its services once per
// boot): GAP (name, appearance "keyboard"), Device Information (manufacturer, PnP ID), Battery, and HID (information,
// report map, control point, protocol mode, the input reports with their Report Reference, the output report, the boot
// keyboard's input and output). Every value is dynamic: read from and written to the NimBLECharacteristic objects the
// module holds. Reports and the map need an encrypted link, so a host pairs ("just works", secure connections) before
// it reads them; bonds are BTstack's LE device database. Connections, encryption and pairing come from zgw_bt.cpp's
// events (gwPicoServer*), on a task of their own, never in BTstack's context.

namespace {
NimBLEServer* g_srv = nullptr;
NimBLEHIDDevice* g_hidDev = nullptr;
std::vector<NimBLECharacteristic*> g_chars;   // by value handle
char g_devName[33] = "ZIGMon Remote";
NimBLECharacteristic g_nameChr;
const uint8_t kAppearance[2] = {0xC1, 0x03};   // 0x03C1 keyboard
uint8_t g_refs[8][2];                          // the Report Reference descriptors' values: {id, 1 input / 2 output}
uint16_t g_conns[4] = {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};

NimBLECharacteristic* byHandle(uint16_t h) {
  for (auto* c : g_chars)
    if (c->handle_ == h) return c;
  return nullptr;
}

uint16_t readCb(hci_con_handle_t, uint16_t h, uint16_t offset, uint8_t* buf, uint16_t size) {
  NimBLECharacteristic* c = byHandle(h);
  if (!c) return 0;
  return att_read_callback_handle_blob(c->v_.data(), (uint16_t)c->v_.size(), offset, buf, size);
}
int writeCb(hci_con_handle_t, uint16_t h, uint16_t mode, uint16_t offset, uint8_t* buf, uint16_t size) {
  if (mode != ATT_TRANSACTION_MODE_NONE) return 0;
  NimBLECharacteristic* c = byHandle(h);
  if (!c) return 0;   // a CCCD: BTstack's att_server keeps nothing for us, notifications go out regardless
  if (offset) return ATT_ERROR_INVALID_OFFSET;
  c->v_.assign(buf, buf + size);
  return 0;
}

// BTstack's builder for zgwhid::build(): each value bound to the module's characteristic it stands for
struct BtBuilder {
  NimBLEHIDDevice* d;
  NimBLECharacteristic* mapChr;
  NimBLECharacteristic* chrOf(zgwhid::Value v, uint8_t i) {
    switch (v) {
      case zgwhid::V_NAME: return &g_nameChr;
      case zgwhid::V_MAKER: return &d->maker_;
      case zgwhid::V_PNP: return &d->pnp_;
      case zgwhid::V_BATTERY: return &d->battery_;
      case zgwhid::V_INFO: return &d->info_;
      case zgwhid::V_MAP: return mapChr;
      case zgwhid::V_CONTROL: return &d->control_;
      case zgwhid::V_MODE: return &d->mode_;
      case zgwhid::V_IN: return i < d->in_.size() ? d->in_[i].second : nullptr;
      case zgwhid::V_OUT: return i < d->out_.size() ? d->out_[i].second : nullptr;
      case zgwhid::V_BOOT_IN: return &d->bootIn_;
      case zgwhid::V_BOOT_OUT: return &d->bootOut_;
      default: return nullptr;
    }
  }
  void addService(uint16_t u) { att_db_util_add_service_uuid16(u); }
  uint16_t addChar(zgwhid::Value v, uint8_t i, uint16_t uuid, uint16_t props, uint8_t rd, uint8_t wr, const uint8_t* data,
                   uint16_t len) {
    uint16_t h = att_db_util_add_characteristic_uuid16(uuid, props, rd, wr, (uint8_t*)data, len);
    NimBLECharacteristic* c = (props & zgwhid::P_DYNAMIC) ? chrOf(v, i) : nullptr;
    if (c) {
      c->uuid_ = uuid;
      c->handle_ = h;
      g_chars.push_back(c);
    }
    return h;
  }
  void addDesc(uint16_t uuid, uint16_t props, uint8_t rd, uint8_t slot, uint8_t id, uint8_t type) {
    if (slot >= 8) return;
    g_refs[slot][0] = id;
    g_refs[slot][1] = type;
    att_db_util_add_descriptor_uuid16(uuid, props, rd, ATT_SECURITY_NONE, g_refs[slot], 2);
  }
};

zgwhid::Layout layoutOf(NimBLEHIDDevice* d) {
  zgwhid::Layout l{};
  for (auto& x : d->in_)
    if (l.nIn < 4) l.inIds[l.nIn++] = x.first;
  for (auto& x : d->out_)
    if (l.nOut < 4) l.outIds[l.nOut++] = x.first;
  l.bootIn = d->hasBootIn_;
  l.bootOut = d->hasBootOut_;
  return l;
}

char g_dbProblem[96] = "";

// The database: its exact size first (zgwhid::dbSize, the same layout code), refused before anything is built when it
// would not fit MAX_ATT_DB_SIZE; then built and checked to be exactly that size (att_db_util drops what does not fit
// without a word)
bool buildDb(NimBLEHIDDevice* d) {
  g_chars.clear();
  g_dbProblem[0] = 0;
  zgwhid::Layout l = layoutOf(d);
  uint32_t want = zgwhid::dbSize(l);
  if (want > zgwhid::DB_MAX) {
    snprintf(g_dbProblem, sizeof g_dbProblem, "the GATT database needs %lu bytes, BTstack has %u", (unsigned long)want,
             (unsigned)zgwhid::DB_MAX);
    return false;
  }
  static NimBLECharacteristic mapChr;
  mapChr.v_ = d->map_;
  g_nameChr.v_.assign((const uint8_t*)g_devName, (const uint8_t*)g_devName + strlen(g_devName));
  att_db_util_init();
  BtBuilder b{d, &mapChr};
  zgwhid::build(b, l);
  uint16_t got = att_db_util_get_size();
  bool handles = true;
  for (auto* c : g_chars) handles = handles && c->handle_;
  if (got != want || !handles) {
    snprintf(g_dbProblem, sizeof g_dbProblem, "the GATT database came out %u bytes, %lu expected (BTstack has %u)",
             (unsigned)got, (unsigned long)want, (unsigned)zgwhid::DB_MAX);
    g_chars.clear();
    return false;
  }
  return true;
}
}  // namespace

void NimBLECharacteristic::setValue(const uint8_t* d, size_t n) { v_.assign(d, d + n); }
NimBLEAttValue NimBLECharacteristic::getValue() { return NimBLEAttValue(v_); }
void NimBLECharacteristic::notify(bool) {
  if (!handle_) return;
  for (uint16_t h : g_conns) {
    if (h == 0xFFFF) continue;
    for (int tries = 0; tries < 20; tries++) {
      uint8_t st;
      {
        BluetoothLock b;
        st = att_server_notify(h, handle_, v_.data(), (uint16_t)v_.size());
      }
      if (st != BTSTACK_ACL_BUFFERS_FULL) break;
      zstd::sleep_ms(5);   // the controller's buffers full: a moment, then again
    }
  }
}

void NimBLEServerCallbacks::onConnect(NimBLEServer*) {}
void NimBLEServerCallbacks::onConnect(NimBLEServer* s, ble_gap_conn_desc*) { onConnect(s); }
void NimBLEServerCallbacks::onDisconnect(NimBLEServer*) {}
void NimBLEServerCallbacks::onDisconnect(NimBLEServer* s, ble_gap_conn_desc*) { onDisconnect(s); }
uint32_t NimBLEServerCallbacks::onPassKeyRequest() { return 123456; }
void NimBLEServerCallbacks::onAuthenticationComplete(ble_gap_conn_desc*) {}
bool NimBLEServerCallbacks::onConfirmPIN(uint32_t) { return true; }

size_t NimBLEServer::getConnectedCount() {
  size_t n = 0;
  for (uint16_t h : g_conns) n += h != 0xFFFF;
  return n;
}
void NimBLEServer::setCallbacks(NimBLEServerCallbacks* cb, bool) { cb_ = cb; }
void NimBLEServer::start() {
  if (g_hidDev && !g_hidDev->started_) g_hidDev->startServices();
}
// (Pico) why the GATT server did not start ("" when it did): the module reports it instead of "GATT server up"
const char* gwPicoGattProblem() {
  if (g_dbProblem[0]) return g_dbProblem;
  if (g_hidDev && !g_hidDev->started_) return "the GATT database was not built";
  return "";
}
int NimBLEServer::disconnect(uint16_t h, uint8_t) {
  BluetoothLock b;
  return gap_disconnect(h);
}
void NimBLEServer::updateConnParams(uint16_t h, uint16_t mn, uint16_t mx, uint16_t lat, uint16_t to) {
  BluetoothLock b;
  gap_request_connection_parameter_update(h, mn, mx, lat, to);
}
void NimBLEServer::advertiseOnDisconnect(bool) {}

NimBLEHIDDevice::NimBLEHIDDevice(NimBLEServer* s) : srv_(s) {
  g_hidDev = this;
  uint8_t mode = 1;   // the report protocol
  mode_.setValue(&mode, 1);
  uint8_t full = 100;
  battery_.setValue(&full, 1);
}
NimBLEHIDDevice::~NimBLEHIDDevice() {
  for (auto& x : in_) delete x.second;
  for (auto& x : out_) delete x.second;
}
void NimBLEHIDDevice::reportMap(uint8_t* m, uint16_t n) { map_.assign(m, m + n); }
void NimBLEHIDDevice::startServices() {
  if (started_) return;
  bool ok;
  {
    BluetoothLock b;
    ok = buildDb(this);
    if (ok) att_server_init(att_db_util_get_address(), readCb, writeCb);
  }
  started_ = ok;
}
void NimBLEHIDDevice::manufacturer(std::string name) { maker_.setValue((const uint8_t*)name.data(), name.size()); }
NimBLECharacteristic* NimBLEHIDDevice::manufacturer() { return &maker_; }
void NimBLEHIDDevice::pnp(uint8_t sig, uint16_t vid, uint16_t pid, uint16_t version) {
  uint8_t v[7] = {sig, (uint8_t)vid, (uint8_t)(vid >> 8), (uint8_t)pid, (uint8_t)(pid >> 8), (uint8_t)version, (uint8_t)(version >> 8)};
  pnp_.setValue(v, 7);
}
void NimBLEHIDDevice::hidInfo(uint8_t country, uint8_t flags) {
  uint8_t v[4] = {0x11, 0x01, country, flags};
  info_.setValue(v, 4);
}
void NimBLEHIDDevice::setBatteryLevel(uint8_t level) {
  battery_.setValue(&level, 1);
  if (started_) battery_.notify();
}
NimBLECharacteristic* NimBLEHIDDevice::inputReport(uint8_t id) {
  auto* c = new NimBLECharacteristic();
  in_.push_back({id, c});
  return c;
}
NimBLECharacteristic* NimBLEHIDDevice::outputReport(uint8_t id) {
  auto* c = new NimBLECharacteristic();
  out_.push_back({id, c});
  return c;
}
NimBLECharacteristic* NimBLEHIDDevice::protocolMode() { return &mode_; }
NimBLECharacteristic* NimBLEHIDDevice::bootInput() { hasBootIn_ = true; return &bootIn_; }
NimBLECharacteristic* NimBLEHIDDevice::bootOutput() { hasBootOut_ = true; return &bootOut_; }

NimBLEServer* NimBLEDevice::createServer() {
  zbt::begin();
  if (!g_srv) g_srv = new NimBLEServer();
  return g_srv;
}
void NimBLEDevice::setDeviceName(const std::string& n) {
  snprintf(g_devName, sizeof g_devName, "%s", n.c_str());
  g_nameChr.v_.assign((const uint8_t*)g_devName, (const uint8_t*)g_devName + strlen(g_devName));
}
void NimBLEDevice::setSecurityAuth(bool bonding, bool mitm, bool sc) {
  BluetoothLock b;
  sm_set_authentication_requirements((bonding ? SM_AUTHREQ_BONDING : 0) | (mitm ? SM_AUTHREQ_MITM_PROTECTION : 0) |
                                     (sc ? SM_AUTHREQ_SECURE_CONNECTION : 0));
}
void NimBLEDevice::setSecurityIOCap(uint8_t) {
  BluetoothLock b;
  sm_set_io_capabilities(IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
}
void NimBLEDevice::setSecurityInitKey(uint8_t) {}   // BTstack distributes the encryption and identity keys by default
void NimBLEDevice::setSecurityRespKey(uint8_t) {}
int NimBLEDevice::startSecurity(uint16_t h) {
  BluetoothLock b;
  sm_request_pairing(h);
  return 0;
}
namespace {
// the i-th valid entry of BTstack's LE device database (bonds)
int bondIndex(int nth, int* type, uint8_t addr[6], uint8_t irk[16]) {
  int k = 0;
  for (int i = 0; i < le_device_db_max_count(); i++) {
    int t = BD_ADDR_TYPE_UNKNOWN;
    bd_addr_t a;
    sm_key_t key;
    le_device_db_info(i, &t, a, key);
    if (t == BD_ADDR_TYPE_UNKNOWN) continue;
    if (k++ == nth) {
      *type = t;
      memcpy(addr, a, 6);
      if (irk) memcpy(irk, key, 16);
      return i;
    }
  }
  return -1;
}
}  // namespace
int NimBLEDevice::getNumBonds() {
  BluetoothLock b;
  int n = 0, t;
  uint8_t a[6];
  while (bondIndex(n, &t, a, nullptr) >= 0) n++;
  return n;
}
NimBLEAddress NimBLEDevice::getBondedAddress(int i) {
  BluetoothLock b;
  int t = 0;
  uint8_t a[6] = {0};
  NimBLEAddress out;
  if (bondIndex(i, &t, a, nullptr) >= 0) {
    memcpy(out.mac_, a, 6);
    out.type_ = (uint8_t)(t & 1);
  }
  return out;
}
bool NimBLEDevice::deleteBond(const NimBLEAddress& addr) {
  BluetoothLock b;
  bd_addr_t a;
  memcpy(a, addr.mac_, 6);
  gap_delete_bonding((bd_addr_type_t)(addr.type_ & 1), a);
  return true;
}

// NimBLE's bond store, the part the module reads: a bonded peer's IRK (NimBLE keeps it least significant byte first)
int ble_store_read_peer_sec(const struct ble_store_key_sec* key, struct ble_store_value_sec* v) {
  BluetoothLock b;
  uint8_t want[6];
  for (int i = 0; i < 6; i++) want[i] = key->peer_addr.val[5 - i];
  for (int n = 0;; n++) {
    int t;
    uint8_t a[6], irk[16];
    if (bondIndex(n, &t, a, irk) < 0) return -1;
    if (memcmp(a, want, 6)) continue;
    memset(v, 0, sizeof *v);
    v->peer_addr = key->peer_addr;
    for (int i = 0; i < 16; i++) v->irk[i] = irk[15 - i];
    v->irk_present = 1;
    return 0;
  }
}

// ---- the server's events from zgw_bt.cpp (a task of its own): a host connected, encrypted, gone -------------------
void gwPicoServerConnected(uint16_t h, const uint8_t peer[6], uint8_t type) {
  for (auto& c : g_conns)
    if (c == 0xFFFF) { c = h; break; }
  if (!g_srv || !g_srv->cb_) return;
  ble_gap_conn_desc d;
  memset(&d, 0, sizeof d);
  d.conn_handle = h;
  d.peer_ota_addr.type = type;
  for (int i = 0; i < 6; i++) d.peer_ota_addr.val[i] = peer[5 - i];
  d.peer_id_addr = d.peer_ota_addr;
  g_srv->cb_->onConnect(g_srv, &d);
}
void gwPicoServerDisconnected(uint16_t h) {
  bool mine = false;
  for (auto& c : g_conns)
    if (c == h) { c = 0xFFFF; mine = true; }
  if (!mine || !g_srv || !g_srv->cb_) return;
  ble_gap_conn_desc d;
  memset(&d, 0, sizeof d);
  d.conn_handle = h;
  g_srv->cb_->onDisconnect(g_srv, &d);
}
void gwPicoServerEncrypted(uint16_t h, bool enc, const uint8_t peer[6], uint8_t type) {
  bool mine = false;
  for (auto c : g_conns) mine = mine || c == h;
  if (!mine || !g_srv || !g_srv->cb_) return;
  ble_gap_conn_desc d;
  memset(&d, 0, sizeof d);
  d.conn_handle = h;
  d.sec_state.encrypted = enc;
  int idx;
  {
    BluetoothLock b;
    idx = sm_le_device_index(h);
  }
  d.sec_state.bonded = idx >= 0;
  uint8_t id[6];
  memcpy(id, peer, 6);
  uint8_t idType = type;
  if (idx >= 0) {   // its identity address (a phone behind a resolvable private address)
    BluetoothLock b;
    int t = 0;
    bd_addr_t a;
    sm_key_t k;
    le_device_db_info(idx, &t, a, k);
    if (t != BD_ADDR_TYPE_UNKNOWN) {
      memcpy(id, a, 6);
      idType = (uint8_t)(t & 1);
    }
  }
  d.peer_id_addr.type = idType;
  for (int i = 0; i < 6; i++) d.peer_id_addr.val[i] = id[5 - i];
  g_srv->cb_->onAuthenticationComplete(&d);
}
