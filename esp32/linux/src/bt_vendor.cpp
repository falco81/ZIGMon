// (Pi, 1.15.2) the maker of a Bluetooth device that gives no name: kept apart from bt_bluez.cpp so it is tested alone
#include <cstdlib>
#include <cstring>
#include <string>
#include "ble_ident.h"
#include "core_wifisniff.h"

// (1.15.2) who made a device that gives no name: its advert's company ("ManufacturerData.Key: 0x004c (76)" or, on
// older bluetoothctl, "ManufacturerData Key: 0x004c") from the Bluetooth SIG's list, else the maker of a fixed
// (public) address from the IEEE's list - a changing address has no maker. "" when neither is known
std::string lbtVendorOf(const std::string& info, const char* mac, bool randomAddr) {
  for (const char* k : {"ManufacturerData.Key:", "ManufacturerData Key:"}) {
    size_t p = info.find(k);
    if (p == std::string::npos) continue;
    p += strlen(k);
    while (p < info.size() && info[p] == ' ') p++;
    unsigned long id = strtoul(info.c_str() + p, nullptr, 0);
    if (id > 0 && id <= 0xFFFF) {
      const char* n = gw::bleid::companyName((uint16_t)id);
      if (n) return n;
    }
  }
  if (!randomAddr && mac && strlen(mac) == 17) {
    uint8_t m[6];
    for (int i = 0; i < 6; i++) m[i] = (uint8_t)strtoul(mac + i * 3, nullptr, 16);
    const char* v = gw::wsniff::vendorOf(m);
    if (v) return v;
  }
  return "";
}

