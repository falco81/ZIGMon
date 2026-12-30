// ZIGMon ESP32 Gateway - one source for NimBLE-Arduino 1.4.x and 2.x.
// 2.x changed a few calls: the service and characteristic lists come back as const references
// (pointers in 1.4), a blocking scan is getResults(ms) (start(seconds) in 1.4), a scan result
// hands out pointers, the connect timeout is in ms (seconds in 1.4) and the TX power is in dBm
// (an esp_power_level_t in 1.4). These helpers pick the right call at compile time, so the
// Library Manager's current NimBLE-Arduino works as well as the 1.4 the firmware was written for.
// (1.1.0) Also the passive scan: its callbacks, the advertisement bytes, starting it without waiting.
#pragma once
#include "gw_config.h"
#if !GW_WITH_BLEGATT
#  error "core_nimble.h: this image has no NimBLE (GW_WITH_NIMBLE 0: a Bluetooth Classic build)"
#endif
#include <NimBLEDevice.h>
#include <stddef.h>
#include <stdint.h>
#include <type_traits>
#include <utility>

// (1.1.0) The passive scan's callbacks are a class of 1.4 (NimBLEAdvertisedDeviceCallbacks,
// onResult(NimBLEAdvertisedDevice*)) and another of 2.x (NimBLEScanCallbacks,
// onResult(const NimBLEAdvertisedDevice*)). Declaring both names here is harmless: only the one
// of the installed version is ever complete, and that one is the base of nb::ScanSink below.
class NimBLEScanCallbacks;
class NimBLEAdvertisedDeviceCallbacks;

namespace gw {
namespace nb {

// a pointer or the thing itself (which one depends on the version) - the thing, by reference
template <class T> T& deref(T* p) { return *p; }
template <class T> T& deref(T& r) { return r; }

// true for NimBLE-Arduino 2.x: its scan has getResults(duration_ms, is_continue)
template <class S, class = void> struct IsV2 : std::false_type {};
template <class S>
struct IsV2<S, decltype(void(std::declval<S&>().getResults(uint32_t(1), false)))> : std::true_type {};
constexpr bool kV2 = IsV2<NimBLEScan>::value;

// a blocking scan for `seconds`
template <class S> auto scanFor(S* s, uint32_t seconds, int) -> decltype(s->getResults(seconds * 1000u, false)) {
  return s->getResults(seconds * 1000u, false);  // 2.x: milliseconds
}
template <class S> auto scanFor(S* s, uint32_t seconds, long) -> decltype(s->start(seconds, false)) {
  return s->start(seconds, false);  // 1.4: seconds, blocking
}
template <class S> auto scanFor(S* s, uint32_t seconds) -> decltype(scanFor(s, seconds, 0)) { return scanFor(s, seconds, 0); }

// the connect timeout, given in seconds
template <class C> void connectTimeout(C* c, uint32_t seconds) {
  c->setConnectTimeout(kV2 ? seconds * 1000u : seconds);
}

// the strongest TX power (drawers are often behind wood)
template <class D> auto maxPower(int) -> decltype(D::setPower(int8_t(9)), void()) { D::setPower(int8_t(9)); }       // 2.x: dBm
template <class D> auto maxPower(long) -> decltype(D::setPower(ESP_PWR_LVL_P9), void()) { D::setPower(ESP_PWR_LVL_P9); }  // 1.4
inline void maxPower() { maxPower<NimBLEDevice>(0); }
// (1.15.8) a TX power of the steps (dBm): -12 ... +9 in 3 dB steps, as ESP_PWR_LVL_N12 ... P9
template <class D> auto setPower(int8_t dbm, int) -> decltype(D::setPower(int8_t(9)), void()) { D::setPower(dbm); }  // 2.x: dBm
template <class D> auto setPower(int8_t dbm, long) -> decltype(D::setPower(ESP_PWR_LVL_P9), void()) {             // 1.4
  D::setPower((esp_power_level_t)((dbm + 12) / 3));     // ESP_PWR_LVL_N12 = 0 ... ESP_PWR_LVL_P9 = 7
}
inline void setPower(int8_t dbm) { setPower<NimBLEDevice>(dbm, 0); }

// (1.1.0) The full GATT discovery - the fallback when a characteristic's service is not known: the
// characteristics `ua` and `ub` of any service, and the UUID of the service that holds `ua`.
template <class C, class RC>
bool findChars(C* cl, const NimBLEUUID& ua, const NimBLEUUID& ub, RC** a, RC** b, std::string* svc) {
  *a = *b = nullptr;
  for (auto* s : deref(cl->getServices(true))) {
    for (auto* c : deref(s->getCharacteristics(true))) {
      if (c->getUUID() == ua) {
        *a = c;
        if (svc) *svc = s->getUUID().toString();
      } else if (c->getUUID() == ub) {
        *b = c;
      }
    }
  }
  return *a && *b;
}

// ---- (1.1.0) the shared passive scan (core_blescan.cpp) ------------------------------------------
template <class T, class = void> struct Complete : std::false_type {};
template <class T> struct Complete<T, decltype(void(sizeof(T)))> : std::true_type {};
// 2.x's callback class if it exists, else 1.4's
using ScanCbBase = typename std::conditional<Complete<NimBLEScanCallbacks>::value, NimBLEScanCallbacks,
                                             NimBLEAdvertisedDeviceCallbacks>::type;

// The advertisement's bytes, without copying: 1.4 hands out a pointer and a length, 2.x a
// reference to its vector.
template <class D>
auto payload(D& d, const uint8_t** p, size_t* n, int)
    -> decltype(d.getPayloadLength(), (void)(std::declval<const uint8_t*&>() = d.getPayload())) {
  *p = d.getPayload();
  *n = d.getPayloadLength();
}
template <class D>
auto payload(D& d, const uint8_t** p, size_t* n, long) -> decltype(d.getPayload().data(), d.getPayload().size(), void()) {
  const auto& v = d.getPayload();
  *p = v.data();
  *n = v.size();
}

// The callback object a scan feeds: each advertisement goes to `fn` as raw bytes, the address
// (NimBLE's 48-bit value: the lowest byte is the last one printed), its type and the RSSI. Called
// on NimBLE's host task: `fn` must be quick and must not allocate.
typedef void (*AdvFn)(const uint8_t* data, size_t len, uint64_t addr, uint8_t addrType, int rssi);
template <class Base>
class ScanSink : public Base {
 public:
  explicit ScanSink(AdvFn fn) : fn_(fn) {}
  void onResult(NimBLEAdvertisedDevice* d) { take(*d); }         // 1.4 (overrides its pure virtual)
  void onResult(const NimBLEAdvertisedDevice* d) { take(*d); }   // 2.x (overrides its virtual)

 private:
  template <class D> void take(D& d) {
    const uint8_t* p = nullptr;
    size_t n = 0;
    payload(d, &p, &n, 0);
    auto a = d.getAddress();
    fn_(p, n, (uint64_t)a, a.getType(), (int)d.getRSSI());
  }
  AdvFn fn_;
};

// Hands the scan our callbacks, every advertisement (duplicates too).
template <class S, class C>
auto setSink(S* s, C* c, int) -> decltype(s->setScanCallbacks(c, true), void()) { s->setScanCallbacks(c, true); }      // 2.x
template <class S, class C>
auto setSink(S* s, C* c, long) -> decltype(s->setAdvertisedDeviceCallbacks(c, true), void()) {
  s->setAdvertisedDeviceCallbacks(c, true);                                                                            // 1.4
}
template <class S, class C> void setSink(S* s, C* c) { setSink(s, c, 0); }

// How many results the scan keeps: 0 = none (the callbacks only; no memory grows while it runs),
// 0xFF = NimBLE's default, which the blocking scans of a Yeelock job need. A no-op where missing.
template <class S> auto maxResults(S* s, uint8_t n, int) -> decltype(s->setMaxResults(n), void()) { s->setMaxResults(n); }
template <class S> void maxResults(S*, uint8_t, long) {}
template <class S> void maxResults(S* s, uint8_t n) { maxResults(s, n, 0); }

// Starts a scan without waiting for it: for `ms` milliseconds, 0 = until stopped. 1.4 counts in
// seconds and takes a completion callback; 2.x counts in milliseconds.
template <class S> bool scanStart(S* s, uint32_t ms) {
  if constexpr (IsV2<S>::value) {
    return s->start(ms, false, true);
  } else {
    return s->start(ms ? (ms + 999u) / 1000u : 0u, (void (*)(NimBLEScanResults)) nullptr, false);
  }
}

}  // namespace nb
}  // namespace gw
