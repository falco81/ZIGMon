// (Pi) bluetoothctl's discovery lines -> each device's advertisement again (blescan_bluez.cpp). Pure: a test feeds it
// lines. bluetoothctl prints, per change:
//   [NEW] Device AA:BB:CC:DD:EE:FF Name
//   [CHG] Device AA:..:FF RSSI: 0xffffffaf (-81)        (or "RSSI: -81")
//   [CHG] Device AA:..:FF ManufacturerData.Key: 0x004c (76)
//   [CHG] Device AA:..:FF ManufacturerData.Value:
//     01 02 03 ...   ascii                              (hex dump lines, up to 16 bytes each)
//   [CHG] Device AA:..:FF ServiceData.Key: 0000fcd2-0000-1000-8000-00805f9b34fb
//   [CHG] Device AA:..:FF ServiceData.Value:  + the dump
//   [CHG] Device AA:..:FF Name: Living room
//   [DEL] Device AA:..:FF ...
// with prompts and colour codes around. A device's changes are gathered and handed on once (one advertisement)
// when a line about another device comes, or 120 ms after its last line.
#pragma once

#include <ctype.h>
#include <stdint.h>
#include <string.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "ble_adv.h"

namespace gw {
namespace bluezadv {

struct Dev {
  std::string mac;                                   // "AA:BB:..", upper case
  std::string name;
  int rssi = -127;
  std::map<uint16_t, std::vector<uint8_t>> mfr;     // company -> data
  std::map<std::string, std::vector<uint8_t>> svc;  // the UUID as BlueZ prints it -> data
  uint32_t lastMs = 0;
  bool dirty = false;
};

inline std::string clean(const std::string& in) {   // the colour codes and a prompt gone
  std::string o;
  for (size_t i = 0; i < in.size(); i++) {
    if (in[i] == 0x1b) {
      i++;
      if (i < in.size() && in[i] == '[') {
        while (i + 1 < in.size() && !isalpha((unsigned char)in[i + 1])) i++;
        i++;
      }
      continue;
    }
    if (in[i] == '\r' || in[i] == 0x01 || in[i] == 0x02) continue;
    o += in[i];
  }
  size_t p = o.find("]# ");   // "[bluetooth]# [CHG] ..." or "[Speaker]# ..."
  if (p != std::string::npos && o[0] == '[' && p < 40) o.erase(0, p + 3);
  return o;
}

inline bool hexDump(const std::string& l, std::vector<uint8_t>* out) {
  // "  01 ff 4c 00 ...   ..L." : two spaces, then pairs of hex digits separated by single spaces
  size_t i = 0;
  while (i < l.size() && l[i] == ' ') i++;
  if (i < 2) return false;
  int got = 0;
  while (i + 1 < l.size() && isxdigit((unsigned char)l[i]) && isxdigit((unsigned char)l[i + 1]) &&
         (i + 2 == l.size() || l[i + 2] == ' ')) {
    out->push_back((uint8_t)strtoul(l.substr(i, 2).c_str(), nullptr, 16));
    got++;
    i += 3;
    if (got == 16) break;
  }
  return got > 0;
}

// a 16-bit UUID in the Bluetooth base ("0000fcd2-0000-1000-8000-00805f9b34fb"): true and *u
inline bool uuid16(const std::string& s, uint16_t* u) {
  if (s.size() != 36 || s.compare(0, 4, "0000") || s.compare(8, 28, "-0000-1000-8000-00805f9b34fb")) return false;
  *u = (uint16_t)strtoul(s.substr(4, 4).c_str(), nullptr, 16);
  return true;
}

// the advertisement: the name, the manufacturer data, the service data, as far as ADV_MAX allows
inline bool build(const Dev& d, bleadv::Advert* a) {
  memset(a, 0, sizeof *a);
  if (!bleadv::parseMac(d.mac.c_str(), a->mac)) return false;
  a->rssi = (int8_t)(d.rssi < -127 ? -127 : d.rssi > 20 ? 20 : d.rssi);
  size_t n = 0;
  auto add = [&](uint8_t type, const uint8_t* pre, size_t preN, const std::vector<uint8_t>& v) {
    size_t len = 1 + preN + v.size();
    if (n + 1 + len > bleadv::ADV_MAX || len > 255) return;
    a->data[n++] = (uint8_t)len;
    a->data[n++] = type;
    memcpy(a->data + n, pre, preN);
    n += preN;
    if (!v.empty()) memcpy(a->data + n, v.data(), v.size());
    n += v.size();
  };
  for (auto& kv : d.svc) {   // service data first: the sensors' payloads (BTHome, Xiaomi) fit before a long name
    uint16_t u;
    if (uuid16(kv.first, &u)) {
      uint8_t pre[2] = {(uint8_t)(u & 0xFF), (uint8_t)(u >> 8)};
      add(0x16, pre, 2, kv.second);
    } else if (kv.first.size() == 36) {
      uint8_t pre[16];
      std::string h;
      for (char c : kv.first) if (c != '-') h += c;
      for (int i = 0; i < 16; i++) pre[15 - i] = (uint8_t)strtoul(h.substr(i * 2, 2).c_str(), nullptr, 16);
      add(0x21, pre, 16, kv.second);
    }
  }
  for (auto& kv : d.mfr) {
    uint8_t pre[2] = {(uint8_t)(kv.first & 0xFF), (uint8_t)(kv.first >> 8)};
    add(0xFF, pre, 2, kv.second);
  }
  if (!d.name.empty() && d.name.size() <= 29) {
    std::vector<uint8_t> v(d.name.begin(), d.name.end());
    add(0x09, nullptr, 0, v);
  }
  a->len = (uint8_t)n;
  return true;
}

// before BlueZ says: top bits 11 = random static (stable), 01/00 = random private (changes), else taken as public
inline uint8_t guessType(const uint8_t mac[6]) {
  uint8_t top = mac[0] >> 6;
  return top == 3 || top == 1 ? 1 : 0;
}

class Parser {
 public:
  using Emit = std::function<void(const Dev&)>;

  void line(const std::string& raw, uint32_t now, const Emit& emit) {
    std::string l = clean(raw);
    std::vector<uint8_t> bytes;
    if (dumpInto_ && hexDump(l, &bytes)) {   // the rest of a Value
      dumpInto_->insert(dumpInto_->end(), bytes.begin(), bytes.end());
      if (cur_) { cur_->dirty = true; cur_->lastMs = now; }
      return;
    }
    dumpInto_ = nullptr;
    const char* kinds[] = {"[NEW] Device ", "[CHG] Device ", "[DEL] Device "};
    int kind = -1;
    size_t at = std::string::npos;
    for (int k = 0; k < 3 && kind < 0; k++)
      if ((at = l.find(kinds[k])) != std::string::npos) kind = k;
    if (kind < 0 || l.size() < at + 13 + 17) return;
    std::string mac = l.substr(at + 13, 17);
    for (auto& c : mac) c = (char)toupper((unsigned char)c);
    uint8_t m6[6];
    if (!bleadv::parseMac(mac.c_str(), m6)) return;
    std::string rest = l.size() > at + 31 ? l.substr(at + 31) : "";
    if (kind == 2) { devs_.erase(mac); if (cur_ && cur_->mac == mac) cur_ = nullptr; return; }
    if (cur_ && cur_->mac != mac && cur_->dirty) { emit(*cur_); cur_->dirty = false; }
    auto it = devs_.find(mac);
    if (it == devs_.end()) {
      if (devs_.size() >= 512) devs_.clear();   // bounded: a busy street
      it = devs_.emplace(mac, Dev()).first;
      it->second.mac = mac;
      new_ = true;
    }
    Dev& d = it->second;
    cur_ = &d;
    d.lastMs = now;
    if (kind == 0) {
      if (!rest.empty() && rest != mac && !looksLikeMac(rest)) d.name = rest;
      return;
    }
    if (starts(rest, "RSSI: ")) {
      size_t p = rest.find('(');
      d.rssi = p != std::string::npos ? atoi(rest.c_str() + p + 1) : atoi(rest.c_str() + 6);
      d.dirty = true;
    } else if (starts(rest, "Name: ")) {
      d.name = rest.substr(6);
    } else if (starts(rest, "ManufacturerData.Key: ")) {
      key16_ = (uint16_t)strtoul(rest.c_str() + 22, nullptr, 0);
      haveKey16_ = true;
    } else if (starts(rest, "ManufacturerData.Value:")) {
      if (haveKey16_) {
        auto& v = d.mfr[key16_];
        v.clear();
        dumpInto_ = &v;
        rest.erase(0, 23);
        appendInline(rest, &v);
      }
    } else if (starts(rest, "ManufacturerData: ")) {   // older bluetoothctl: "ManufacturerData Key: 0x.."
    } else if (starts(rest, "ServiceData.Key: ")) {
      keySvc_ = rest.substr(17);
      while (!keySvc_.empty() && keySvc_.back() == ' ') keySvc_.pop_back();
    } else if (starts(rest, "ServiceData.Value:")) {
      if (!keySvc_.empty()) {
        auto& v = d.svc[keySvc_];
        v.clear();
        dumpInto_ = &v;
        rest.erase(0, 18);
        appendInline(rest, &v);
      }
    }
  }
  // the device whose lines stopped coming 120 ms ago: handed on
  void tick(uint32_t now, const Emit& emit) {
    if (cur_ && cur_->dirty && now - cur_->lastMs >= 120) {
      emit(*cur_);
      cur_->dirty = false;
    }
  }
  void flushAll(const Emit& emit) {
    for (auto& kv : devs_)
      if (kv.second.dirty) { emit(kv.second); kv.second.dirty = false; }
  }
  bool newDevices() {   // since the last call
    bool n = new_;
    new_ = false;
    return n;
  }
  size_t size() const { return devs_.size(); }

 private:
  static bool starts(const std::string& s, const char* p) { return s.compare(0, strlen(p), p) == 0; }
  static bool looksLikeMac(const std::string& s) {   // BlueZ names a nameless device "AA-BB-CC-..."
    uint8_t m[6];
    std::string t = s;
    for (auto& c : t) if (c == '-') c = ':';
    return t.size() == 17 && bleadv::parseMac(t.c_str(), m);
  }
  static void appendInline(const std::string& rest, std::vector<uint8_t>* v) {   // "Value: 0x01 0x02" (some versions)
    size_t i = 0;
    while ((i = rest.find("0x", i)) != std::string::npos) {
      v->push_back((uint8_t)strtoul(rest.c_str() + i, nullptr, 16));
      i += 2;
    }
  }

  std::map<std::string, Dev> devs_;
  Dev* cur_ = nullptr;
  std::vector<uint8_t>* dumpInto_ = nullptr;
  uint16_t key16_ = 0;
  bool haveKey16_ = false;
  std::string keySvc_;
  bool new_ = false;
};

}  // namespace bluezadv
}  // namespace gw
