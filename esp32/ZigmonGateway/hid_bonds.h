// ZIGMon ESP32 Gateway - the BLE HID remote's hosts (module `blehid`, PROTOCOL.md 19). Portable, unit-tested in
// esp32/tests/test_blehid.cpp.
//
// NimBLE keeps the bonds themselves (the keys, in NVS); this is what the module adds to each: an id (the entity's,
// "blehid.<id>"), a name the user gives it, when it was paired and last connected - at most MAX_HOSTS (NimBLE's own
// bond store holds CONFIG_BT_NIMBLE_MAX_BONDS, 3 by default). One host is "preferred": the one switched to last; while
// a switch is going on only that one is let in (hid_sched.h). Kept in the module's NVS namespace as one blob.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace hidbond {

static const size_t MAX_HOSTS = 3;
static const size_t ID_LEN = 8;      // "a1b2c3" + room for "a1b2c32" on a clash, and the 0
static const size_t NAME_LEN = 32;   // with the 0

struct Host {
  char id[ID_LEN];
  uint8_t addr[6];        // the identity address, as printed (addr[0] first: AA of AA:BB:...)
  uint8_t addrType;       // 0 public, 1 random (static)
  char name[NAME_LEN];
  uint32_t pairedAt;      // unix time, 0 = not known (the clock was not set)
  uint32_t lastSeen;      // unix time of the last connection
};

class Store {
 public:
  Store() { clear(); }
  void clear();
  size_t count() const { return n_; }
  const Host& at(size_t i) const { return h_[i < n_ ? i : 0]; }
  int find(const uint8_t addr[6]) const;          // index, or -1
  int findId(const char* id) const;
  // A host that just bonded. Already here: updated (lastSeen) and its index returned. A new one while the store
  // is full: the one connected longest ago (never the preferred) makes room - its address goes into *evicted
  // (*didEvict true) so its NimBLE bond is deleted too. Returns the new index.
  int add(const uint8_t addr[6], uint8_t type, uint32_t now, uint8_t evicted[6], bool* didEvict);
  bool remove(const char* id);
  bool rename(const char* id, const char* name);
  void seen(int i, uint32_t now);
  // The preferred host (-1 none): the one switched to, the one let in while a switch goes on.
  int preferred() const { return pref_; }
  bool setPreferred(int i);
  // NimBLE's bonded identity addresses: hosts it does not have any more are dropped (returns how many); bonds
  // it has that are not here are added as unnamed hosts.
  size_t reconcile(const uint8_t (*bonded)[6], const uint8_t* types, size_t n);

  // The NVS blob: version 1, count, preferred, the hosts.
  static const size_t BLOB_MAX = 3 + MAX_HOSTS * (ID_LEN + 6 + 1 + NAME_LEN + 4 + 4);
  size_t save(uint8_t* out, size_t cap) const;
  bool load(const uint8_t* in, size_t len);

  // "a1b2c3": the address's last three bytes; on a clash a digit is added.
  void makeId(const uint8_t addr[6], char out[ID_LEN]) const;
  static void addrText(const uint8_t addr[6], char out[18]);   // "AA:BB:CC:DD:EE:FF"

 private:
  Host h_[MAX_HOSTS];
  size_t n_;
  int pref_;
};

}  // namespace hidbond
}  // namespace gw
