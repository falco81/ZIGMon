// (Pi) NimBLE-Arduino 1.4's client side (include/NimBLEDevice.h) on BlueZ, for the lock modules (yeelock, tuyalock):
// a connection is a Bluetooth LE L2CAP socket on the ATT channel (att_client.h: discovery, reads, writes,
// notifications); a scan is a short bluetoothctl LE discovery whose lines bluezadv::Parser turns back into
// advertisements (the same as blescan_bluez.cpp). Nothing of the server, HID or advertising is here: their modules are
// not in the Raspberry Pi build.
#include "gw_config.h"
#if GW_IS_LINUX

#include <NimBLEDevice.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <map>
#include <mutex>

#include "Arduino.h"
#include "att_client.h"
#include "bluez_advparse.h"
#include "core_log.h"
#include "linux_audio.h"
#include "linux_platform.h"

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
  if (fd < 0) {
    LOGD("ble", "connect %s: %s", mac.c_str(), why.c_str());
    return false;
  }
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
  LOGD("ble", "connected to %s (ATT MTU %u)", mac.c_str(), att_->mtu());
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
int NimBLEClient::getRssi() { return 0; }   // (Pi) not over ATT: the scan's RSSI stands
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
NimBLEScanResults g_last;
bool g_scanning = false;
std::mutex g_scanMx;
}  // namespace

NimBLEScanResults NimBLEScan::start(uint32_t seconds, bool) {
  std::lock_guard<std::mutex> one(g_scanMx);
  g_scanning = true;
  if (seconds == 0 || seconds > 60) seconds = 10;
  std::map<std::string, gw::bluezadv::Dev> seen;
  gw::bluezadv::Parser parser;
  auto keep = [&seen](const gw::bluezadv::Dev& d) { seen[d.mac] = d; };
  const char* fake = getenv("ZGW_BLE_FAKE");
  int fd = -1, in = -1;
  pid_t pid = -1;
  if (fake) {
    fd = open(fake, O_RDONLY | O_CREAT | O_NONBLOCK | O_CLOEXEC, 0644);
    if (fd >= 0) lseek(fd, 0, SEEK_END);
  } else {
    lbtUp();
    int a[2], b[2];
    if (!pipe2(a, O_CLOEXEC) && !pipe2(b, O_CLOEXEC)) {
      pid = fork();
      if (pid == 0) {
        dup2(a[0], 0);
        dup2(b[1], 1);
        dup2(b[1], 2);
        setsid();
        execlp("bluetoothctl", "bluetoothctl", (char*)nullptr);
        _exit(127);
      }
      close(a[0]);
      close(b[1]);
      in = a[1];
      fd = b[0];
      fcntl(fd, F_SETFL, O_NONBLOCK);
      const char* go = "menu scan\ntransport le\nduplicate-data on\nback\nscan on\n";
      if (write(in, go, strlen(go)) < 0) {}
    }
  }
  std::string buf;
  uint32_t until = millis() + seconds * 1000u;
  while ((int32_t)(until - millis()) > 0 && fd >= 0) {
    char tmp[4096];
    ssize_t n = read(fd, tmp, sizeof tmp);
    if (n > 0) {
      buf.append(tmp, (size_t)n);
      size_t nl;
      while ((nl = buf.find('\n')) != std::string::npos) {
        parser.line(buf.substr(0, nl), millis(), keep);
        buf.erase(0, nl + 1);
      }
    } else {
      parser.tick(millis(), keep);
      usleep(50000);
    }
  }
  parser.flushAll(keep);
  if (pid > 0) {
    const char* bye = "scan off\nquit\n";
    if (write(in, bye, strlen(bye)) < 0) {}
    for (int i = 0; i < 20 && waitpid(pid, nullptr, WNOHANG) != pid; i++) usleep(50000);
    kill(-pid, SIGTERM);
    waitpid(pid, nullptr, WNOHANG);
  }
  if (in >= 0) close(in);
  if (fd >= 0) close(fd);
  NimBLEScanResults r;
  for (auto& kv : seen) {
    NimBLEAdvertisedDevice d;
    gw::bleadv::Advert a;
    if (!gw::bluezadv::build(kv.second, &a)) continue;
    d.addr_ = NimBLEAddress(kv.first, gw::bluezadv::guessType(a.mac));
    d.rssi_ = kv.second.rssi;
    d.name_ = kv.second.name;
    d.payload_.assign(a.data, a.data + a.len);
    r.devs_.push_back(d);
  }
  g_last = r;
  g_scanning = false;
  return r;
}
bool NimBLEScan::start(uint32_t seconds, void (*done)(NimBLEScanResults), bool c) {
  NimBLEScanResults r = start(seconds, c);
  if (done) done(r);
  return true;
}
void NimBLEScan::setActiveScan(bool) {}
void NimBLEScan::setInterval(uint16_t) {}
void NimBLEScan::setWindow(uint16_t) {}
void NimBLEScan::clearResults() { g_last.devs_.clear(); }
bool NimBLEScan::stop() { return true; }
bool NimBLEScan::isScanning() { return g_scanning; }
void NimBLEScan::setDuplicateFilter(bool) {}
void NimBLEScan::setMaxResults(uint8_t) {}
void NimBLEScan::setAdvertisedDeviceCallbacks(NimBLEAdvertisedDeviceCallbacks*, bool) {}

// ---- the device ---------------------------------------------------------------------------------------------------
void NimBLEDevice::init(const std::string&) { lbtUp(); }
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

#endif  // GW_IS_LINUX
