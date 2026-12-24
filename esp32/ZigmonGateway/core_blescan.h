// ZIGMon ESP32 Gateway - the shared passive BLE scanner (firmware 1.1.0, PROTOCOL.md 11.3/11.4).
//
// One scanner feeds every module that listens to advertisements (`blesense`, `blepresence`):
//  - it runs on the BLE task (core_ble.h) between jobs, passive (it never asks for a scan
//    response, so the sensors' batteries don't pay for it), continuously or duty-cycled; (1.1.1)
//    only an active learn scan (Find nearby, 20 s) asks for scan responses, for the names;
//  - a job (a Yeelock command, its scan) always comes first: the scan stops for it and starts
//    again once the job queue is empty;
//  - NimBLE's callback (on NimBLE's host task) only copies the advertisement into a small queue -
//    no allocation, no parsing, no lock; the BLE task then hands each one to the listeners,
//    with the gateway lock held;
//  - while it is not wanted (no listener, no learn scan) nothing runs: no queue, no wake-ups.
// NimBLE-Arduino 1.4 and 2.x through core_nimble.h.
#pragma once

#include <Arduino.h>

#include "ble_adv.h"

namespace gw {
namespace blescan {

class Listener {
 public:
  virtual ~Listener() {}
  // One advertisement, on the BLE task, with the gateway lock held. Keep it short.
  virtual void onAdvert(const bleadv::Advert& a, uint32_t nowMs) = 0;
};

// (1.11.0) 6 (was 4): blesense, blepresence, bleproxy, lightremote, blesniff (PROTOCOL.md 23) and one spare
static const size_t MAX_LISTENERS = 6;

// With the gateway lock. Scans windowS seconds every periodS (periodS <= windowS: all the time).
// A listener already subscribed gets the new duty. False when the table is full.
bool subscribe(Listener* l, uint16_t windowS, uint16_t periodS);
void unsubscribe(Listener* l);
// A learn scan: all the time for `seconds` (at most 120), whatever the duty. (1.1.1) active: ask
// every device for its scan response (its name, often) while it runs - BLE presence's Find nearby;
// the listeners' own scan stays passive.
void learn(uint16_t seconds, bool active = false);
uint32_t learnLeftS();
// (1.6.0) Scan responses all the time, while any listener is subscribed: the Bluetooth proxy (mod_bleproxy) - Home
// Assistant's Tuya BLE finds a protocol-4 device only by the identity in its scan response. Off: passive again.
void setActive(bool on);
// (1.11.0) The same for another listener that wants scan responses (who: A_SNIFFER, the Bluetooth sniffer): the scan
// is active while any of them wants it, so one switching off never turns the other's off. setActive() is A_PROXY's.
enum ActiveBy : uint8_t { A_PROXY = 0, A_SNIFFER = 1 };
void setActiveBy(uint8_t who, bool on);

// (1.3.0) Full radio time while Ethernet carries the gateway and Wi-Fi is idle (core_bleduty.h): off by
// default; kept in NVS (namespace zgw, "ble_full"). The blesense and blepresence settings both show it.
void setFullDuty(bool allowed);
bool fullDuty();
// The duty in effect now: {interval, window, percent, why}.
struct DutyNow {
  uint16_t intervalMs, windowMs;
  uint8_t pct;
  const char* why;
};
DutyNow dutyNow();
// (BLE HID, PROTOCOL.md 19.4) A BLE HID host holds a link to the gateway: the scan's window shrinks so the link's
// connection events find the radio free (hid_sched.h: 30 of 100 ms beside Wi-Fi, 60 of 100 with the whole radio).
void setLinkUp(bool up);

struct Stats {
  bool scanning;          // the radio listens now
  bool active;            // (1.1.1) ... and asks for scan responses (an active learn scan)
  bool wanted;            // a listener or a learn scan
  uint16_t windowS, periodS;   // the duty in effect (window == period: continuous)
  uint8_t listeners;
  uint32_t adverts;       // handed to the listeners since boot
  uint32_t dropped;       // lost because the queue was full
  uint32_t external;      // (EFR32) of the adverts, those a second receiver handed in (inject)
  bool espScan;           // (EFR32) the ESP32's own radio scans (else only during an active learn scan)
};
Stats stats();

// (EFR32) A second receiver (the EFR32, core_efr32.h) hands its advertisements in, from any task:
// they reach the listeners as the ESP32's own do. False when no listener wants them now.
bool inject(const bleadv::Advert& a);
// (EFR32) false: the ESP32's own radio does not scan for the listeners (the second receiver does),
// which leaves it to Wi-Fi and the Yeelock connections; an active learn scan (Find nearby) still uses
// it, for the names. true (the default): as before.
void setEspScan(bool on);

// ---- for core_ble.cpp (the BLE task) ------------------------------------------------------------
uint32_t idleWaitMs();    // how long the task may wait for a job: 0xFFFFFFFF = until one comes
void tick();              // the duty, and the advertisements to the listeners
void beforeJob();         // stops the scan and gives NimBLE's scan back as a job expects it

}  // namespace blescan
}  // namespace gw
