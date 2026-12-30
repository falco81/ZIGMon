// ZIGMon ESP32 Gateway - BLE task and queue.
#include "core_ble.h"

#include "gw_config.h"
#if GW_WITH_BLEGATT
#include <NimBLEDevice.h>
#include <Preferences.h>
#include "core_nimble.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "core_blescan.h"
#include "core_log.h"
#include "core_memdiag.h"
#include "core_net.h"

// (1.0.2) The classic ESP32 has Bluetooth Classic; its controller memory (~30-40 KB of internal
// RAM) is released before NimBLE starts, since only BLE is used. The S3 and C3 have no Classic BT.
#if defined(CONFIG_IDF_TARGET_ESP32) && defined(CONFIG_BT_ENABLED) && __has_include("esp_bt.h")
#  include "esp_bt.h"
#  define GW_RELEASE_CLASSIC_BT 1
#else
#  define GW_RELEASE_CLASSIC_BT 0
#endif

namespace gw {
namespace ble {

static QueueHandle_t g_q = nullptr;
static volatile bool g_running = false;
static bool g_ok = false;
static volatile bool g_up = false;   // NimBLE itself started (on the first job, not at boot)

// (1.0.1) NimBLE is started on the BLE task when the first job needs it - not in setup(). A gateway
// whose radio stack fails then still boots, joins Wi-Fi and serves its web UI and the ZIGMon API;
// the steps are logged, so a failure shows where it happened.
static void bringUp() {
  if (g_up) return;
  LOGI("ble", "starting NimBLE (first BLE job)");
  mem::log("ble", "before NimBLE");
  uint32_t before = mem::costBefore();   // (1.3.0, RAM) what it takes, for the next start's check
#if GW_RELEASE_CLASSIC_BT
  // Allowed only while the controller is idle (before init); harmless if already released.
  esp_err_t rel = esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
  LOGI("ble", "Classic BT memory released: %s", esp_err_to_name(rel));
#endif
  net::bleStarting();                    // Wi-Fi modem sleep is required with BLE
  NimBLEDevice::init("");                // no advertising name: we are a central only
  LOGI("ble", "NimBLE host up; setting the TX power");
  nb::setPower(txPower());               // (1.15.8) the set TX power - the strongest unless lowered (drawers are behind wood)
  g_up = true;
  LOGI("ble", "NimBLE ready");
  mem::log("ble", "after NimBLE");
  mem::costAfter(memwatch::C_NIMBLE, before);
  mem::selfCheck("after NimBLE started");
}

// (1.1.0) Between jobs the task runs the shared passive scan (core_blescan.h): it waits on its queue
// only as long as the scan allows, and a job always comes first - the scan is stopped for it
// (PROTOCOL.md 11.4) and picks up again once the queue is empty.
// (1.1.0) what a job kept open for the next one (core_ble.h, hold())
static ReleaseFn g_release = nullptr;
static uint32_t g_holdUntil = 0;

void hold(uint32_t ms, ReleaseFn release) {
  if (g_release && g_release != release) releaseHeld();
  if (!ms || !release) {
    if (g_release == release) g_release = nullptr;
    if (release) release();
    return;
  }
  g_release = release;
  g_holdUntil = (uint32_t)millis() + ms;
}

void releaseHeld() {
  ReleaseFn r = g_release;
  g_release = nullptr;
  if (r) r();
}

bool holding() { return g_release != nullptr; }

// (BLE HID) the peripheral role's hooks (core_ble.h)
static Peripheral* volatile g_periph = nullptr;
void setPeripheral(Peripheral* p) {
  g_periph = p;
  wake();
}

static void applyTxIfDirty();   // (1.15.8) below, beside the TX power it applies

static void task(void*) {
  for (;;) {
    applyTxIfDirty();
    Job* j = nullptr;
    uint32_t w = blescan::idleWaitMs();
    Peripheral* per = g_periph;
    if (per && g_up) {
      uint32_t pw = per->waitMs();
      if (pw < w) w = pw;
    }
    if (g_release) {
      int32_t left = (int32_t)(g_holdUntil - (uint32_t)millis());
      uint32_t l = left > 0 ? (uint32_t)left : 0;
      if (l < w) w = l;
    }
    TickType_t wait = w == 0xFFFFFFFFu ? portMAX_DELAY : pdMS_TO_TICKS(w);
    if (xQueueReceive(g_q, &j, wait) == pdTRUE && j) {
      // A command never waits behind the passive scan: it is stopped the moment a job arrives.
      g_running = true;
      bringUp();
      blescan::beforeJob();
      per = g_periph;
      if (per) per->beforeJob();
      if (!j->keepsHold()) releaseHeld();
      j->run();
      delete j;
      if (per) per->afterJob();
      g_running = false;
      continue;
    }
    if (g_release && (int32_t)((uint32_t)millis() - g_holdUntil) >= 0) releaseHeld();
    if (!g_release) blescan::tick();   // also after a wake-up (a null job)
    per = g_periph;
    if (per && g_up) per->tick();
  }
}

void ensureUp() { bringUp(); }
bool up() { return g_up; }

void wake() {
  Job* none = nullptr;
  if (g_q) xQueueSend(g_q, &none, 0);
}

bool begin() {
  if (g_ok) return true;
  g_q = xQueueCreate(GW_BLE_QUEUE, sizeof(Job*));
  if (!g_q) return false;
  // Not pinned: works on the single-core C3 and the dual-core ESP32/S3 alike.
  TaskHandle_t h = nullptr;
  if (xTaskCreate(task, "gw_ble", GW_BLE_TASK_STACK, nullptr, 3, &h) != pdPASS) return false;
  mem::registerTask("gw_ble", h);
  g_ok = true;
  LOGI("ble", "BLE task ready; NimBLE starts with the first lock job or scan");
  return true;
}

bool available() { return g_ok; }

// (1.15.8) the TX power, kept in NVS; read once, set at once on the BLE task's next turn (NimBLE's own calls stay there)
static int8_t g_tx = 127;
static volatile bool g_txDirty = false;
int8_t txPower() {
  if (g_tx == 127) {
    Preferences p;
    int v = TX_MAX;
    if (p.begin("zgw_ble", true)) {
      v = p.getChar("tx", TX_MAX);
      p.end();
    }
    g_tx = txStepOk(v) ? (int8_t)v : TX_MAX;
  }
  return g_tx;
}
static void applyTxIfDirty() {   // on the BLE task: NimBLE's own calls stay there
  if (!g_txDirty || !g_up) return;
  g_txDirty = false;
  nb::setPower(g_tx);
}
bool setTxPower(int dbm, const char* who, String& err) {
  if (!txStepOk(dbm)) {
    err = "tx_dbm: -12, -9, -6, -3, 0, 3, 6 or 9";
    return false;
  }
  Preferences p;
  if (p.begin("zgw_ble", false)) {
    if (dbm == TX_MAX) p.remove("tx");
    else p.putChar("tx", (int8_t)dbm);
    p.end();
  }
  g_tx = (int8_t)dbm;
  g_txDirty = true;
  LOGI("ble", "TX power %+d dBm%s by %s", dbm, dbm == TX_MAX ? " (the strongest)" : "", who ? who : "?");
  wake();
  return true;
}

bool submit(Job* job) {
  if (!g_ok || xQueueSend(g_q, &job, 0) != pdTRUE) {
    job->dropped();
    delete job;
    return false;
  }
  return true;
}

size_t queued() { return g_q ? (size_t)uxQueueMessagesWaiting(g_q) : 0; }
bool busy() { return g_running; }

}  // namespace ble
}  // namespace gw

#else  // GW_WITH_BLEGATT: (1.12.0) no BLE in this image (a Bluetooth Classic build). A job is dropped, nothing runs.

namespace gw {
namespace ble {

bool begin() { return false; }
bool available() { return false; }
int8_t txPower() { return TX_MAX; }
bool setTxPower(int, const char*, String& err) {
  err = "this gateway has no Bluetooth LE of its own";
  return false;
}
bool submit(Job* job) {
  if (job) job->dropped();
  return false;
}
size_t queued() { return 0; }
bool busy() { return false; }
void ensureUp() {}
bool up() { return false; }
void wake() {}
void hold(uint32_t, ReleaseFn release) {
  if (release) release();
}
void releaseHeld() {}
bool holding() { return false; }
void setPeripheral(Peripheral*) {}

}  // namespace ble
}  // namespace gw

#endif  // GW_WITH_BLEGATT
