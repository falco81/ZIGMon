// ZIGMon ESP32 Gateway - the shared passive BLE scanner (see core_blescan.h).
#include "core_blescan.h"

#include "gw_config.h"
#if GW_WITH_NIMBLE || GW_IS_PICO   // (Pico) NimBLE's scan API on BTstack (esp32/pico/ZigmonPico/src/nimble_btstack.cpp)
#include <NimBLEDevice.h>
#include "core_nimble.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include <Preferences.h>

#include "core_ble.h"
#include "core_bleduty.h"
#include "core_eth.h"
#include "hid_sched.h"
#include "core_known.h"
#include "core_net.h"
#include "core_log.h"
#include "core_sys.h"

namespace gw {
namespace blescan {

namespace {

const size_t QUEUE_LEN = 24;          // advertisements between two drains (every 50 ms at most)
const uint32_t WAIT_MS = 50;          // the BLE task's wake-up while the scan is wanted
const size_t DRAIN_MAX = 48;          // per wake-up, so a job never waits long
// the radio listens 40 ms of every 100 while scanning (Wi-Fi shares the radio); (1.3.0) all of it on
// Ethernet with Wi-Fi idle, when allowed (core_bleduty.h)
bool g_fullAllowed = false;
bool g_fullLoaded = false;
volatile bool g_linkUp = false;      // (BLE HID) a host holds a link (core_blescan.h, setLinkUp)
bleduty::Duty g_duty = {bleduty::INTERVAL_MS, bleduty::COEX_WINDOW_MS, 40, "coexistence"};   // the running scan's
uint32_t g_dutyCheck = 0;

void loadFull() {
  if (g_fullLoaded) return;
  g_fullLoaded = true;
  Preferences p;
  if (p.begin("zgw", true)) {
    g_fullAllowed = p.getBool("ble_full", false);
    p.end();
  }
}

bleduty::Duty wantDuty() {
  loadFull();
  return hidsched::scanDuty(bleduty::choose(g_fullAllowed, eth::up(), net::wifiConnected(), net::wifiOff(), net::sniffing()),
                            g_linkUp);   // (BLE HID) a host's link up: a smaller window
}

struct Sub {
  Listener* l;
  uint16_t win, per;
};

// Under the gateway lock (written by subscribe/unsubscribe, read by tick)
Sub g_subs[MAX_LISTENERS];
volatile uint8_t g_nSubs = 0;
volatile uint32_t g_learnUntil = 0;   // millis(); 0 = no learn scan
volatile bool g_learnActive = false;  // (1.1.1) the learn scan asks for scan responses
volatile uint8_t g_wantActive = 0;    // (1.6.0) listeners that want scan responses all the time (bit ActiveBy: the
                                      // Bluetooth proxy, 1.11.0 the Bluetooth sniffer)

// The BLE task's own
QueueHandle_t g_q = nullptr;          // made the first time the scan is wanted, then kept
bool g_scanning = false;
bool g_activeNow = false;             // the running scan is active
bool g_haveCycle = false;
uint32_t g_cycleStart = 0;
uint16_t g_win = 0, g_per = 0;

// NimBLE's host task -> the BLE task
volatile bool g_accept = false;       // only our own passive scan's packets
volatile uint32_t g_adverts = 0, g_dropped = 0;
volatile uint32_t g_external = 0;     // (EFR32) handed in by a second receiver
volatile bool g_espScan = true;       // (EFR32) the ESP32's own radio scans for the listeners

void onAdv(const uint8_t* data, size_t len, uint64_t addr, uint8_t type, int rssi) {
  if (!g_accept || !g_q) return;
  bleadv::Advert a;
  for (int i = 0; i < 6; i++) a.mac[i] = (uint8_t)(addr >> (8 * (5 - i)));
  a.addrType = type;
  a.rssi = (int8_t)(rssi < -127 ? -127 : rssi > 127 ? 127 : rssi);
  a.len = (uint8_t)(len > bleadv::ADV_MAX ? bleadv::ADV_MAX : len);
  if (data && a.len) memcpy(a.data, data, a.len);   // (1.1.1) with a scan response appended when active
  if (xQueueSend(g_q, &a, 0) != pdTRUE) g_dropped = g_dropped + 1;
}

nb::ScanSink<nb::ScanCbBase> g_sink(onAdv);

bool learning(uint32_t now) {
  uint32_t u = g_learnUntil;
  return u && (int32_t)(u - now) > 0;
}

void stopScan() {
  g_accept = false;
  if (!ble::up()) { g_scanning = false; return; }
  NimBLEScan* s = NimBLEDevice::getScan();
  if (s->isScanning()) s->stop();
  s->clearResults();
  nb::maxResults(s, 0xFF);
  g_scanning = false;
}

void startScan(uint32_t ms, bool active) {
  ble::ensureUp();
  NimBLEScan* s = NimBLEDevice::getScan();
  nb::setSink(s, &g_sink);
  // passive: no scan requests, no extra battery for the sensors; active only for a learn scan
  // that wants the names (NimBLE then hands the advertisement and its scan response as one)
  s->setActiveScan(active);
  g_activeNow = active;
  g_duty = wantDuty();
  s->setInterval(g_duty.intervalMs);
  s->setWindow(g_duty.windowMs);
  s->setDuplicateFilter(false);      // every packet: the sensors repeat the same address
  nb::maxResults(s, 0);              // keep nothing: the callback has it
  g_accept = true;
  g_scanning = nb::scanStart(s, ms);
  if (!g_scanning) {
    g_accept = false;
    LOGW("blescan", "the passive scan did not start");
  }
}

void drain() {
  if (!g_q || !uxQueueMessagesWaiting(g_q)) return;
  bleadv::Advert a;
  uint32_t now = (uint32_t)millis();
  Guard g;
  for (size_t n = 0; n < DRAIN_MAX && xQueueReceive(g_q, &a, 0) == pdTRUE; n++) {
    g_adverts = g_adverts + 1;
    for (size_t i = 0; i < g_nSubs; i++) g_subs[i].l->onAdvert(a, now);
    known::onAdvert(a, now);   // a device ZIGMon already has by another route, heard (PROTOCOL.md 11.11)
  }
}

}  // namespace

bool subscribe(Listener* l, uint16_t windowS, uint16_t periodS) {
  if (!windowS) windowS = 1;
  for (size_t i = 0; i < g_nSubs; i++)
    if (g_subs[i].l == l) {
      g_subs[i].win = windowS;
      g_subs[i].per = periodS;
      ble::wake();
      return true;
    }
  if (g_nSubs >= MAX_LISTENERS) return false;
  g_subs[g_nSubs] = Sub{l, windowS, periodS};
  g_nSubs = (uint8_t)(g_nSubs + 1);
  if (!ble::begin()) LOGE("blescan", "BLE is not available: no scan");
  ble::wake();
  return true;
}

void unsubscribe(Listener* l) {
  for (size_t i = 0; i < g_nSubs; i++) {
    if (g_subs[i].l != l) continue;
    for (size_t k = i + 1; k < g_nSubs; k++) g_subs[k - 1] = g_subs[k];
    g_nSubs = (uint8_t)(g_nSubs - 1);
    break;
  }
  ble::wake();
}

void setActiveBy(uint8_t who, bool on) {
  uint8_t bit = (uint8_t)(1u << (who & 7));
  uint8_t want = on ? (uint8_t)(g_wantActive | bit) : (uint8_t)(g_wantActive & ~bit);
  if (g_wantActive == want) return;
  g_wantActive = want;
  ble::wake();
}

void setActive(bool on) { setActiveBy(A_PROXY, on); }

void learn(uint16_t seconds, bool active) {
  if (seconds > 120) seconds = 120;
  g_learnActive = active;
  uint32_t u = (uint32_t)millis() + seconds * 1000u;
  g_learnUntil = u ? u : 1;
  ble::begin();
  ble::wake();
}

uint32_t learnLeftS() {
  uint32_t now = (uint32_t)millis();
  return learning(now) ? (g_learnUntil - now + 999) / 1000 : 0;
}

bool inject(const bleadv::Advert& a) {
  QueueHandle_t q = g_q;
  if (!q || !g_nSubs) return false;
  if (xQueueSend(q, &a, 0) != pdTRUE) {
    g_dropped = g_dropped + 1;
    return false;
  }
  g_external = g_external + 1;
  return true;
}

void setEspScan(bool on) {
  if (g_espScan == on) return;
  g_espScan = on;
  LOGI("blescan", "the ESP32's own radio %s", on ? "scans" : "does not scan (a second receiver feeds the listeners)");
  ble::wake();
}

void setFullDuty(bool allowed) {
  loadFull();
  if (allowed == g_fullAllowed) return;
  g_fullAllowed = allowed;
  Preferences p;
  if (p.begin("zgw", false)) {
    p.putBool("ble_full", allowed);
    p.end();
  }
  LOGI("blescan", "full radio time on Ethernet: %s", allowed ? "allowed" : "off");
  ble::wake();
}

bool fullDuty() {
  loadFull();
  return g_fullAllowed;
}

void setLinkUp(bool up) {
  if (g_linkUp == up) return;
  g_linkUp = up;
  g_dutyCheck = 0;   // the running scan takes the other window at its next tick
  ble::wake();
}

DutyNow dutyNow() {
  bleduty::Duty d = g_scanning ? g_duty : wantDuty();
  return DutyNow{d.intervalMs, d.windowMs, d.pct, d.why};
}

Stats stats() {
  Stats s;
  s.external = g_external;
  s.espScan = g_espScan;
  s.scanning = g_scanning;
  s.active = g_scanning && g_activeNow;
  s.wanted = g_nSubs > 0 || learning((uint32_t)millis());
  s.windowS = g_win;
  s.periodS = g_per;
  s.listeners = g_nSubs;
  s.adverts = g_adverts;
  s.dropped = g_dropped;
  return s;
}

uint32_t idleWaitMs() {
  if (g_nSubs || g_scanning || learning((uint32_t)millis())) return WAIT_MS;
  if (g_q && uxQueueMessagesWaiting(g_q)) return 0;
  return 0xFFFFFFFFu;
}

void beforeJob() {
  bool was = g_scanning;
  stopScan();
  if (was) g_haveCycle = false;   // the window a job cut short starts again after it
  if (ble::up()) nb::maxResults(NimBLEDevice::getScan(), 0xFF);
}

void tick() {
  uint32_t now = (uint32_t)millis();
  bool learn = learning(now);
  if (!learn && g_learnUntil) { g_learnUntil = 0; g_learnActive = false; }
  const bool active = (learn && g_learnActive) || (g_wantActive != 0 && g_nSubs);
  // the duty: the longest window and the shortest period any listener asked for
  uint16_t win = 0, per = 0;
  size_t n;
  {
    Guard g;
    n = g_nSubs;
    for (size_t i = 0; i < n; i++) {
      if (g_subs[i].win > win) win = g_subs[i].win;
      if (!per || g_subs[i].per < per) per = g_subs[i].per;
    }
  }
  if (!n && !learn) {
    if (g_scanning) {
      stopScan();
      LOGI("blescan", "passive scan stopped (no listener)");
    }
    g_haveCycle = false;
    drain();
    return;
  }
  if (!g_q) {
    g_q = xQueueCreate(QUEUE_LEN, sizeof(bleadv::Advert));
    if (!g_q) { LOGE("blescan", "no memory for the scan queue"); return; }
  }
  bool continuous = learn || per <= win;
  if (win != g_win || per != g_per) {
    g_win = win;
    g_per = per;
    if (n) LOGI("blescan", "passive scan: %s", continuous ? "all the time" : "duty-cycled");
  }
  if (!g_espScan && !active) {                   // (EFR32) a second receiver feeds the queue
    if (g_scanning) stopScan();
    g_haveCycle = false;
    drain();
    return;
  }
  if (g_scanning && !NimBLEDevice::getScan()->isScanning()) g_scanning = false;   // a timed scan ended
  if (g_scanning && now - g_dutyCheck >= 2000) {  // (1.3.0) the network changed: the other duty
    g_dutyCheck = now;
    bleduty::Duty w = wantDuty();
    if (w.windowMs != g_duty.windowMs) {
      stopScan();
      g_haveCycle = false;
      LOGI("blescan", "scan duty %u%% (%s)", w.pct, w.why);
    }
  }
  if (g_scanning && g_activeNow != active) {     // a learn scan began or ended: the other kind of scan
    stopScan();
    g_haveCycle = false;                         // start the next one now
    LOGI("blescan", "%s scan", active ? "active (learn)" : "passive");
  }
  if (!g_scanning) {
    if (continuous || !g_haveCycle || now - g_cycleStart >= (uint32_t)per * 1000u) {
      g_cycleStart = now;
      g_haveCycle = true;
      startScan(continuous ? 0 : (uint32_t)win * 1000u, active);
    }
  } else if (!continuous && now - g_cycleStart >= (uint32_t)win * 1000u) {
    stopScan();
  }
  drain();
}

}  // namespace blescan
}  // namespace gw

#elif !GW_IS_LINUX  // GW_WITH_NIMBLE: (1.12.0) no BLE radio in this image (the Pi: esp32/linux/src/blescan_bluez.cpp) (GW_WITH_NIMBLE 0): no listener ever hears an advertisement

namespace gw {
namespace blescan {

bool subscribe(Listener*, uint16_t, uint16_t) { return false; }
void unsubscribe(Listener*) {}
void learn(uint16_t, bool) {}
uint32_t learnLeftS() { return 0; }
void setActive(bool) {}
void setActiveBy(uint8_t, bool) {}
void setFullDuty(bool) {}
bool fullDuty() { return false; }
DutyNow dutyNow() { return DutyNow{0, 0, 0, "no BLE in this image"}; }
void setLinkUp(bool) {}
Stats stats() {
  Stats s;
  memset(&s, 0, sizeof s);
  return s;
}
bool inject(const bleadv::Advert&) { return false; }
void setEspScan(bool) {}
uint32_t idleWaitMs() { return 0xFFFFFFFFu; }
void tick() {}
void beforeJob() {}

}  // namespace blescan
}  // namespace gw

#endif  // GW_WITH_NIMBLE
