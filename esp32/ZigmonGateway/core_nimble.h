// ZIGMon ESP32 Gateway - one source for NimBLE-Arduino 1.4.x and 2.x.
// 2.x changed a few calls: the service and characteristic lists come back as const references
// (pointers in 1.4), a blocking scan is getResults(ms) (start(seconds) in 1.4), a scan result
// hands out pointers, the connect timeout is in ms (seconds in 1.4) and the TX power is in dBm
// (an esp_power_level_t in 1.4). These helpers pick the right call at compile time, so the
// Library Manager's current NimBLE-Arduino works as well as the 1.4 the firmware was written for.
#pragma once
#include <NimBLEDevice.h>
#include <stdint.h>
#include <type_traits>
#include <utility>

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

}  // namespace nb
}  // namespace gw
