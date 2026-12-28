// (Pico) A small GATT client over BTstack's LE ATT channel (CID 4), for the NimBLE-shaped API the lock modules use
// (NimBLEDevice.h, nimble_btstack.cpp): the Raspberry Pi build's att_client, its PDUs through zgw_bt.h instead of a
// BlueZ socket. Requests are one at a time (ATT allows nothing else); a reader
// thread takes notifications and indications (confirmed) and hands the answers to the request waiting.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "zgw_thread.h"

namespace gw {
namespace att {

struct Uuid {   // 16 bytes, little endian as ATT sends a 128-bit UUID
  uint8_t b[16];
  static Uuid of16(uint16_t u);
  static bool parse(const std::string& s, Uuid* out);   // "fd50", "0xfd50", "0000fd50-0000-1000-...", 32 hex
  bool is16(uint16_t* u = nullptr) const;
  bool operator==(const Uuid& o) const;
  std::string str() const;                              // NimBLE's way: "0xfd50" for 16-bit, else the dashed form
};

struct Chr {
  uint16_t decl, value, end;   // the declaration's handle, the value's, the last handle that is still this one's
  uint8_t props;
  Uuid uuid;
  uint16_t cccd;               // 0: none found
  std::vector<std::pair<uint16_t, Uuid>> descs;   // every descriptor (handle, type)
};
struct Svc {
  uint16_t start, end;
  Uuid uuid;
  std::vector<Chr> chrs;
  bool chrsKnown = false;
};

class Client {
 public:
  using Notify = std::function<void(uint16_t handle, const uint8_t* data, size_t len, bool notification)>;
  ~Client();
  bool begin(int fd);          // owns the connection (zgw_bt handle); starts the reader; exchanges the MTU
  void close();
  bool alive() const { return alive_; }
  uint16_t mtu() const { return mtu_; }
  bool services(std::vector<Svc>* out);
  bool characteristics(Svc* s);
  bool read(uint16_t handle, std::vector<uint8_t>* out);
  bool write(uint16_t handle, const uint8_t* d, size_t n, bool response);
  void onNotify(Notify fn) { std::lock_guard<zstd::mutex> g(mx_); notify_ = fn; }
  std::string lastError() const { return err_; }

 private:
  bool request(const std::vector<uint8_t>& pdu, uint8_t expect, std::vector<uint8_t>* rsp, int timeoutMs = 5000);
  void reader();
  int fd_ = -1;
  bool alive_ = false;
  uint16_t mtu_ = 23;
  zstd::thread th_;
  zstd::mutex mx_, reqMx_;
  zstd::condition_variable cv_;
  std::vector<uint8_t> rsp_;
  bool haveRsp_ = false;
  Notify notify_;
  std::string err_;
};

// a Bluetooth LE connection to the device (addrType 0 public, 1 random): its handle, or -1 and why
int connectLe(const char* mac, uint8_t addrType, int timeoutMs, std::string* why);

}  // namespace att
}  // namespace gw
