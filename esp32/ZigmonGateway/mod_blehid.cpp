// ZIGMon ESP32 Gateway - the `blehid` module: the gateway as a Bluetooth LE remote (see mod_blehid.h, PROTOCOL.md 19).
//
// Who does what:
//  - the BLE task (core_ble.h): a job sets the GATT server up once (it needs the radio idle: no scan, no link, no
//    advertising - a job has that); then, as the Peripheral, it starts and stops the advertising between jobs as
//    hid_sched::advertising() says, and stops it before each job (a Yeelock connection, a light remote's burst);
//  - NimBLE's host task: the server's callbacks only copy what happened into a small queue (no lock, no allocation);
//  - loop(): takes those, with the gateway lock - who is let in (hid_sched::accept), the hosts (hid_bonds.h), the
//    events for ZIGMon - and asks the host for the connection parameters a few seconds after it connected;
//  - its own small task ("gw_hid"): sends the reports - a key down, a pause, the key up; text a character at a time -
//    so a command never waits behind a Yeelock job and never holds the gateway lock while it waits.
// NimBLE-Arduino 1.4 and 2.x: the HID device's, the advertising's and the callbacks' calls differ (below).
#include "mod_blehid.h"

#include "gw_config.h"

#if GW_WITH_BLEHID

#include <NimBLEDevice.h>
#if GW_IS_PICO
const char* gwPicoGattProblem();   // esp32/pico/ZigmonPico/src/nimble_btstack.cpp
#endif
#if __has_include(<NimBLEHIDDevice.h>)
#  include <NimBLEHIDDevice.h>   // 2.x: not included by NimBLEDevice.h
#endif
#if __has_include("nimble/nimble/host/include/host/ble_store.h")
#  include "nimble/nimble/host/include/host/ble_store.h"   // (phones) a bonded peer's IRK
#else
#  include "host/ble_store.h"
#endif
#include "blepresence_logic.h"
#include "core_json.h"
#include "core_mem.h"
#include "core_nimble.h"

#include <Preferences.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "core_ble.h"
#include "core_blescan.h"
#include "core_events.h"
#include "core_jobs.h"
#include "core_log.h"
#include "core_memdiag.h"
#include "core_sys.h"
#include "core_util.h"
#include "hid_bonds.h"
#include "hid_report.h"
#include "hid_sched.h"

namespace gw {
namespace {

const char* const MOD = "blehid";
const char* const NVS = "m_blehid";
const char* const PAIR_EID = "blehid.pair";
const uint16_t NO_CONN = 0xFFFF;
const uint32_t HELD_MAX_MS = 10000;       // a key left down by "mode":"down" is let go after this
const uint32_t CONN_PARAMS_AFTER_MS = 4000;
const uint32_t AUTH_WAIT_MS = 15000;      // a link that is not encrypted by then is dropped
const size_t ADV_NAME_MAX = 29;

struct Settings {        // NVS "cfg" (version 1)
  uint8_t ver;
  char name[ADV_NAME_MAX + 1];
  uint16_t pairS;        // the pairing window, 30-300 s
  uint8_t profile;       // hidsched::Profile
  uint16_t pressMs;      // how long a key is down for a press, 20-300 ms
  uint8_t typeMs;        // the pause between typed characters, 5-100 ms
};
Settings defaults() {
  Settings s;
  memset(&s, 0, sizeof s);
  s.ver = 1;
  copyStr(s.name, sizeof s.name, "ZIGMon Remote");
  s.pairS = 120;
  s.profile = hidsched::P_BALANCED;
  s.pressMs = 40;
  s.typeMs = 15;
  return s;
}

// ---- NimBLE 1.4 and 2.x -----------------------------------------------------------------------------------
template <class H> auto hidMap(H* h, uint8_t* m, uint16_t n, int) -> decltype(h->setReportMap(m, n), void()) { h->setReportMap(m, n); }
template <class H> auto hidMap(H* h, uint8_t* m, uint16_t n, long) -> decltype(h->reportMap(m, n), void()) { h->reportMap(m, n); }
template <class H> auto hidMaker(H* h, const std::string& s, int) -> decltype(h->setManufacturer(s), void()) { h->setManufacturer(s); }
template <class H> auto hidMaker(H* h, const std::string& s, long) -> decltype(h->manufacturer(s), void()) { h->manufacturer(s); }
template <class H> auto hidPnp(H* h, int) -> decltype(h->setPnp(0, 0, 0, 0), void()) { h->setPnp(0x02, 0x303A, 0x4002, 0x0100); }
template <class H> auto hidPnp(H* h, long) -> decltype(h->pnp(0, 0, 0, 0), void()) { h->pnp(0x02, 0x303A, 0x4002, 0x0100); }
template <class H> auto hidInfo(H* h, int) -> decltype(h->setHidInfo(0, 0), void()) { h->setHidInfo(0x00, 0x01); }
template <class H> auto hidInfo(H* h, long) -> decltype(h->hidInfo(0, 0), void()) { h->hidInfo(0x00, 0x01); }
template <class H> auto hidIn(H* h, uint8_t id, int) -> decltype(h->getInputReport(id)) { return h->getInputReport(id); }
template <class H> auto hidIn(H* h, uint8_t id, long) -> decltype(h->inputReport(id)) { return h->inputReport(id); }
template <class H> auto hidOut(H* h, uint8_t id, int) -> decltype(h->getOutputReport(id)) { return h->getOutputReport(id); }
template <class H> auto hidOut(H* h, uint8_t id, long) -> decltype(h->outputReport(id)) { return h->outputReport(id); }
template <class H> auto hidBootIn(H* h, int) -> decltype(h->getBootInput()) { return h->getBootInput(); }
template <class H> auto hidBootIn(H* h, long) -> decltype(h->bootInput()) { return h->bootInput(); }
template <class H> auto hidBootOut(H* h, int) -> decltype(h->getBootOutput()) { return h->getBootOutput(); }
template <class H> auto hidBootOut(H* h, long) -> decltype(h->bootOutput()) { return h->bootOutput(); }
template <class H> auto hidMode(H* h, int) -> decltype(h->getProtocolMode()) { return h->getProtocolMode(); }
template <class H> auto hidMode(H* h, long) -> decltype(h->protocolMode()) { return h->protocolMode(); }
// 2.x starts the services with the server (its startServices() is deprecated); 1.4 needs startServices()
template <class H> auto hidStart(H* h, int) -> decltype(h->getBootInput(), void()) { (void)h; }
template <class H> auto hidStart(H* h, long) -> decltype(h->startServices(), void()) { h->startServices(); }
template <class A> auto advConn(A* a, int) -> decltype(a->setConnectableMode(uint8_t(0)), void()) { a->setConnectableMode(BLE_GAP_CONN_MODE_UND); }
template <class A> auto advConn(A* a, long) -> decltype(a->setAdvertisementType(uint8_t(0)), void()) { a->setAdvertisementType(BLE_GAP_CONN_MODE_UND); }
template <class A> auto advNoScanResp(A* a, int) -> decltype(a->enableScanResponse(false), void()) { a->enableScanResponse(false); }
template <class A> auto advNoScanResp(A* a, long) -> decltype(a->setScanResponse(false), void()) { a->setScanResponse(false); }
template <class D> auto advAdd(D& d, const uint8_t* p, size_t n, int) -> decltype(d.addData(p, n), void()) { d.addData(p, n); }
template <class D> auto advAdd(D& d, const uint8_t* p, size_t n, long) -> decltype(d.addData(std::string()), void()) {
  d.addData(std::string((const char*)p, n));
}

void addrOf(uint64_t v, uint8_t out[6]) {
  for (int i = 0; i < 6; i++) out[i] = (uint8_t)(v >> (8 * (5 - i)));
}
uint64_t addrNum(const uint8_t a[6]) {
  uint64_t v = 0;
  for (int i = 0; i < 6; i++) v = (v << 8) | a[i];
  return v;
}

// ---- what NimBLE's host task hands over --------------------------------------------------------------------
enum EvKind : uint8_t { E_CONN = 1, E_DISC, E_AUTH };
struct Ev {
  uint8_t kind;
  uint16_t handle;
  uint8_t addr[6];
  uint8_t type;
  uint8_t encrypted, bonded;
  int reason;
};
QueueHandle_t g_evq = nullptr;

void post(const Ev& e) {
  if (g_evq) xQueueSend(g_evq, &e, 0);
}
void evConn(uint16_t h) {
  Ev e;
  memset(&e, 0, sizeof e);
  e.kind = E_CONN;
  e.handle = h;
  post(e);
}
void evDisc(uint16_t h, int reason) {
  Ev e;
  memset(&e, 0, sizeof e);
  e.kind = E_DISC;
  e.handle = h;
  e.reason = reason;
  post(e);
}
void evAuth(uint16_t h, const NimBLEAddress& id, bool enc, bool bonded) {
  Ev e;
  memset(&e, 0, sizeof e);
  e.kind = E_AUTH;
  e.handle = h;
  addrOf((uint64_t)id, e.addr);
  e.type = id.getType();
  e.encrypted = enc;
  e.bonded = bonded;
  post(e);
}

// Both versions' callbacks: only the installed version's signatures override (as nb::ScanSink).
class ServerCb : public NimBLEServerCallbacks {
 public:
  using NimBLEServerCallbacks::onAuthenticationComplete;
  using NimBLEServerCallbacks::onConnect;
  using NimBLEServerCallbacks::onDisconnect;
  // 1.4
  void onConnect(NimBLEServer*, ble_gap_conn_desc* d) { evConn(d->conn_handle); }
  void onDisconnect(NimBLEServer*, ble_gap_conn_desc* d) { evDisc(d->conn_handle, 0); }
  void onAuthenticationComplete(ble_gap_conn_desc* d) {
    evAuth(d->conn_handle, NimBLEAddress(d->peer_id_addr), d->sec_state.encrypted, d->sec_state.bonded);
  }
  // 2.x
  void onConnect(NimBLEServer*, NimBLEConnInfo& c) { evConn(c.getConnHandle()); }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo& c, int reason) { evDisc(c.getConnHandle(), reason); }
  void onAuthenticationComplete(NimBLEConnInfo& c) { evAuth(c.getConnHandle(), c.getIdAddress(), c.isEncrypted(), c.isBonded()); }
};
ServerCb g_cb;

// ---- the GATT server (made once per boot: NimBLE cannot take services away again) -------------------------------
NimBLEServer* g_srv = nullptr;
NimBLEHIDDevice* g_hid = nullptr;
NimBLECharacteristic* g_inKb = nullptr;
NimBLECharacteristic* g_inCons = nullptr;
NimBLECharacteristic* g_bootIn = nullptr;
NimBLECharacteristic* g_mode = nullptr;
volatile bool g_serverUp = false;
char g_srvFail[96] = "";                 // (Pico) why the GATT server could not start ("" = no problem)
volatile bool g_setupQueued = false;
volatile uint16_t g_link = NO_CONN;      // the accepted host's link: the sender's
volatile bool g_typing = false;

// the BLE task's
uint8_t g_adv = hidsched::ADV_NONE;
volatile bool g_advDirty = false;        // the name changed: advertise again
uint32_t g_advRetryAt = 0;
char g_advName[ADV_NAME_MAX + 1] = "ZIGMon Remote";

// ---- the sender ----------------------------------------------------------------------------------------------
enum CmdKind : uint8_t { C_PRESS = 1, C_HOLD, C_DOWN, C_UP, C_TEXT, C_RELEASE };
struct Cmd {
  uint8_t kind;
  uint8_t page;
  uint16_t usage;
  uint16_t ms;
  uint16_t pressMs;
  uint8_t typeMs;
  char job[12];
  char text[hid::TEXT_MAX + 1];
};
QueueHandle_t g_cmdq = nullptr;
const size_t CMD_QUEUE = 6;

bool bootMode() {
  if (!g_mode) return false;
  NimBLEAttValue v = g_mode->getValue();
  return v.length() >= 1 && v.data()[0] == 0;   // 0: the boot protocol (a BIOS, some TVs' first moments)
}

bool sendReport(uint8_t id, const uint8_t* d, size_t n) {
  if (g_link == NO_CONN) return false;
  NimBLECharacteristic* c = id == hid::REPORT_KEYBOARD ? (bootMode() && g_bootIn ? g_bootIn : g_inKb) : g_inCons;
  if (!c) return false;
  c->setValue(d, n);
  c->notify();
  return true;
}

bool sendKey(uint8_t page, uint16_t usage, bool down) {
  hid::Key k{"", page, usage, 0, ""};
  uint8_t id = 0, r[hid::KEYBOARD_LEN];
  size_t n = 0;
  if (!(down ? hid::reportDown(k, &id, r, &n) : hid::reportUp(k, &id, r, &n))) return false;
  return sendReport(id, r, n);
}

void releaseAll() {
  uint8_t r[hid::KEYBOARD_LEN];
  hid::packKeyboard(0, nullptr, 0, r);
  sendReport(hid::REPORT_KEYBOARD, r, hid::KEYBOARD_LEN);
  hid::packConsumer(0, r);
  sendReport(hid::REPORT_CONSUMER, r, hid::CONSUMER_LEN);
}

void finish(const Cmd& c, bool ok, const char* msg) {
  if (c.job[0]) jobs::finish(c.job, ok, msg);
}

void senderTask(void*) {
  bool held = false;
  uint32_t heldAt = 0;
  for (;;) {
    Cmd c;
    TickType_t wait = held ? pdMS_TO_TICKS(250) : portMAX_DELAY;
    if (xQueueReceive(g_cmdq, &c, wait) != pdTRUE) {
      if (held && (uint32_t)millis() - heldAt >= HELD_MAX_MS) {
        releaseAll();
        held = false;
      }
      continue;
    }
    if (c.job[0]) jobs::started(c.job);
    char msg[64];
    switch (c.kind) {
      case C_PRESS:
      case C_HOLD: {
        if (!sendKey(c.page, c.usage, true)) { finish(c, false, "not connected"); break; }
        vTaskDelay(pdMS_TO_TICKS(c.kind == C_HOLD ? c.ms : c.pressMs));
        bool ok = sendKey(c.page, c.usage, false);
        held = false;
        if (c.kind == C_HOLD) snprintf(msg, sizeof msg, "held %u ms", (unsigned)c.ms);
        else snprintf(msg, sizeof msg, "pressed");
        finish(c, ok, ok ? msg : "the link ended before the key was let go");
        break;
      }
      case C_DOWN:
        held = sendKey(c.page, c.usage, true);
        heldAt = (uint32_t)millis();
        finish(c, held, held ? "down (let go within 10 s)" : "not connected");
        break;
      case C_UP: {
        bool ok = sendKey(c.page, c.usage, false);
        held = false;
        finish(c, ok, ok ? "up" : "not connected");
        break;
      }
      case C_RELEASE:
        releaseAll();
        held = false;
        finish(c, true, "every key up");
        break;
      case C_TEXT: {
        g_typing = true;
        size_t n = strlen(c.text), done = 0;
        bool ok = true;
        for (; done < n && ok; done++) {
          uint8_t key = 0, mod = 0, r[hid::KEYBOARD_LEN];
          if (!hid::asciiKey(c.text[done], &key, &mod)) continue;
          hid::packKeyboard(mod, &key, 1, r);
          ok = sendReport(hid::REPORT_KEYBOARD, r, hid::KEYBOARD_LEN);
          vTaskDelay(pdMS_TO_TICKS(c.typeMs));
          hid::packKeyboard(0, nullptr, 0, r);
          ok = sendReport(hid::REPORT_KEYBOARD, r, hid::KEYBOARD_LEN) && ok;
          vTaskDelay(pdMS_TO_TICKS(c.typeMs));
        }
        g_typing = false;
        if (ok) snprintf(msg, sizeof msg, "typed %u characters", (unsigned)n);
        else snprintf(msg, sizeof msg, "the link ended after %u of %u characters", (unsigned)(done ? done - 1 : 0), (unsigned)n);
        finish(c, ok, msg);
        break;
      }
      default:
        finish(c, false, "?");
    }
  }
}

// ---- the module ------------------------------------------------------------------------------------------------
class Hid;
Hid* g_self = nullptr;
Hid* g_inst = nullptr;   // (phones) set by begin(): the hosts are known while the module is off too

class SetupJob : public ble::Job {
 public:
  void run() override;
  void dropped() override { g_setupQueued = false; }
};

class Hid : public Module, public ble::Peripheral {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Bluetooth remote"; }
  const char* version() const override { return "1.0.1"; }
  const char* icon() const override { return "remote"; }
  const char* description() const override {
    return "The gateway as a Bluetooth LE keyboard and remote (HID): arrows, OK, Back, Home, volume, media keys, text - "
           "for a TV, a streamer or a PC.";
  }

  void begin() override {
    g_inst = this;
    set_ = defaults();
    Preferences p;
    if (p.begin(NVS, true)) {
      if (p.getBytesLength("cfg") == sizeof(Settings)) {
        Settings s;
        p.getBytes("cfg", &s, sizeof s);
        s.name[ADV_NAME_MAX] = 0;
        if (s.ver == 1 && s.name[0] && s.pairS >= 30 && s.pairS <= 300 && s.profile < hidsched::N_PROFILES &&
            s.pressMs >= 20 && s.pressMs <= 300 && s.typeMs >= 5 && s.typeMs <= 100)
          set_ = s;
      }
      size_t n = p.getBytesLength("hosts");
      if (n && n <= hidbond::Store::BLOB_MAX) {
        uint8_t buf[hidbond::Store::BLOB_MAX];
        if (p.getBytes("hosts", buf, n) == n && !store_.load(buf, n)) LOGW(MOD, "the hosts kept in NVS are not readable: ignored");
      }
      p.end();
    }
    copyStr(g_advName, sizeof g_advName, set_.name);
  }

  // (1.3.0, RAM) its GATT server, and NimBLE when no other BLE module runs
  bool fitsToStart(char* why, size_t cap) override {
    if (g_serverUp) return true;
    if (ble::up()) return mem::fits(memwatch::C_HIDSERVER, 0, why, cap);
    return mem::fits(memwatch::C_NIMBLE, mem::costOf(memwatch::C_HIDSERVER), why, cap);
  }
  bool start() override {
    g_self = this;
    if (!g_evq) g_evq = xQueueCreate(8, sizeof(Ev));
    if (!g_cmdq) g_cmdq = xQueueCreate(CMD_QUEUE, sizeof(Cmd));
    if (!g_evq || !g_cmdq) { LOGE(MOD, "no memory for the queues"); return true; }
    if (!sender_) {
      TaskHandle_t h = nullptr;
      if (xTaskCreate(senderTask, "gw_hid", 3072, nullptr, 4, &h) == pdPASS) {
        sender_ = h;
        mem::registerTask("gw_hid", h);
      } else {
        LOGE(MOD, "no memory for its task");
        return true;
      }
    }
    running_ = true;
    idleSince_ = (uint32_t)millis();
    if (!ble::begin()) { LOGE(MOD, "BLE is not available"); return true; }
    ble::setPeripheral(this);
    queueSetup();
    LOGI(MOD, "on: %u host%s paired, advertised as \"%s\"", (unsigned)store_.count(), store_.count() == 1 ? "" : "s", set_.name);
    return true;
  }

  bool stop() override {
    running_ = false;
    pairUntil_ = 0;
    if (g_serverUp) NimBLEDevice::setSecurityAuth(false, false, true);
    dropLink(true);
    ble::wake();   // the tick stops the advertising (the GATT services stay until a restart: nobody can reach them)
    LOGI(MOD, "off");
    return true;
  }

  void loop() override {
    if (!g_evq) return;
    Ev e;
    while (xQueueReceive(g_evq, &e, 0) == pdTRUE) {
      Guard g;
      onEvent(e);
    }
    uint32_t now = (uint32_t)millis();
    Guard g;
    if (!running_ || !enabled()) return;
    if (!g_setupQueued && !g_serverUp && now - setupAt_ >= 10000) queueSetup();   // the first one was dropped
    if (pairUntil_ && (int32_t)(now - pairUntil_) >= 0) endPairing("the pairing window closed");
    if (switchUntil_ && (int32_t)(now - switchUntil_) >= 0) switchUntil_ = 0;
    if (pendHandle_ != NO_CONN && now - pendAt_ >= AUTH_WAIT_MS) {
      LOGW(MOD, "a host connected but did not encrypt the link: dropped");
      if (g_srv) g_srv->disconnect(pendHandle_);
      pendHandle_ = NO_CONN;
    }
    if (connIdx_ >= 0 && paramsAt_ && (int32_t)(now - paramsAt_) >= 0) {
      paramsAt_ = 0;
      hidsched::ConnParams c = hidsched::connParams(set_.profile);
      if (g_srv && g_link != NO_CONN) g_srv->updateConnParams(g_link, c.minUnits, c.maxUnits, c.latency, c.timeoutUnits);
    }
    // the state a page shows changes on its own: the advertising word, the pairing countdown
    const char* adv = advNow();
    if (adv != lastAdvWord_) {
      lastAdvWord_ = adv;
      emitAll("state");
    }
  }

  // ---- the Peripheral (BLE task) ------------------------------------------------------------------------------
  uint32_t waitMs() override { return running_ || g_adv != hidsched::ADV_NONE ? 250 : 0xFFFFFFFFu; }
  void beforeJob() override {
    if (g_adv == hidsched::ADV_NONE) return;
    NimBLEAdvertising* a = NimBLEDevice::getAdvertising();
    if (a && a->isAdvertising()) a->stop();
    g_adv = hidsched::ADV_NONE;   // the tick after the job starts it again (with our data: a burst may have changed it)
  }
  void tick() override {
    hidsched::In in;
    {
      Guard g;
      in.enabled = running_ && enabled() && g_serverUp;
      in.connected = connIdx_ >= 0 || pendHandle_ != NO_CONN || (g_srv && g_srv->getConnectedCount() > 0);
      in.jobRunning = ble::busy();
      uint32_t now = (uint32_t)millis();
      in.pairingLeftMs = pairUntil_ && (int32_t)(pairUntil_ - now) > 0 ? pairUntil_ - now : 0;
      in.bonded = (uint8_t)store_.count();
      in.idleMs = now - idleSince_;
    }
    hidsched::AdvPlan p = hidsched::advertising(in);
    apply(p);
  }

  // ---- entities ------------------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    JsonObject e = out.add<JsonObject>();
    e["id"] = PAIR_EID;
    e["module"] = MOD;
    e["type"] = "switch";
    e["name"] = "Bluetooth remote: pairing";
    JsonArray a = e["actions"].to<JsonArray>();
    a.add("on");
    a.add("off");
    JsonArray at = e["attrs"].to<JsonArray>();
    attr(at, "left", "Pairing time left", "number", "s");
    attr(at, "hosts", "Hosts paired", "number", nullptr);
    attr(at, "advertising", "Advertising", "string", nullptr);
    e["confirm"].to<JsonArray>();
    for (size_t i = 0; i < store_.count(); i++) {
      const hidbond::Host& h = store_.at(i);
      JsonObject o = out.add<JsonObject>();
      char eid[24];
      entityId(h, eid);
      o["id"] = eid;
      o["module"] = MOD;
      o["type"] = "remote";
      o["name"] = h.name;
      JsonArray ac = o["actions"].to<JsonArray>();
      for (const char* x : {"key", "media", "text", "connect", "disconnect"}) ac.add(x);
      JsonArray oa = o["attrs"].to<JsonArray>();
      attr(oa, "connected", "Connected", "bool", nullptr);
      attr(oa, "address", "Address", "string", nullptr);
      attr(oa, "last_key", "Last key", "string", nullptr);
      attr(oa, "last_seen", "Last connected", "number", "s");
      o["confirm"].to<JsonArray>();
      JsonArray keys = o["keys"].to<JsonArray>();   // (PROTOCOL.md 19.2) the key names "key" takes
      for (size_t k = 0; k < hid::keyCount(); k++) keys.add(hid::keyAt(k).name);
    }
  }
  void state(JsonObject out) override {
    pairState(out[PAIR_EID].to<JsonObject>());
    for (size_t i = 0; i < store_.count(); i++) {
      char eid[24];
      entityId(store_.at(i), eid);
      hostState((int)i, out[eid].to<JsonObject>());
    }
  }
  bool stateOf(const char* eid, JsonObject out) override {
    if (strcmp(eid, PAIR_EID) == 0) { pairState(out); return true; }
    int i = hostOf(eid);
    if (i < 0) return false;
    hostState(i, out);
    return true;
  }

  CommandResult command(const char* eid, const char* action, JsonObjectConst args) override {
    char job[12];
    if (strcmp(eid, PAIR_EID) == 0) {
      String err;
      if (strcmp(action, "on") == 0) {
        if (!startPairing(args["seconds"] | 0, err)) return CommandResult::fail(409, err.c_str());
      } else if (strcmp(action, "off") == 0) {
        endPairing("stopped");
      } else {
        return CommandResult::fail(400, "action: on or off");
      }
      jobs::create(eid, action, job);
      setLast(-1, action, true, strcmp(action, "on") == 0 ? "pairing" : "not pairing");
      jobs::finish(job, true, lastPair_.msg);
      return CommandResult::accepted(job);
    }
    int i = hostOf(eid);
    if (i < 0) return CommandResult::fail(404, "unknown entity");
    if (strcmp(action, "connect") == 0) {
      selectHost(i);
      jobs::create(eid, action, job);
      setLast(i, action, true, connIdx_ == i ? "connected already" : "waiting for it to connect");
      jobs::finish(job, true, last_[i].msg);
      return CommandResult::accepted(job);
    }
    if (strcmp(action, "disconnect") == 0) {
      bool was = connIdx_ == i;
      if (was) dropLink(false);
      jobs::create(eid, action, job);
      setLast(i, action, true, was ? "disconnected" : "was not connected");
      jobs::finish(job, true, last_[i].msg);
      return CommandResult::accepted(job);
    }
    if (strcmp(action, "key") != 0 && strcmp(action, "media") != 0 && strcmp(action, "text") != 0)
      return CommandResult::fail(400, "action: key, media, text, connect or disconnect");
    Cmd c;
    const char* why = build(action, args, c);
    if (why) return CommandResult::fail(400, why);
    if (connIdx_ != i) {
      if (connIdx_ >= 0) return CommandResult::fail(409, "another host is connected (one link at a time): connect this one first");
      return CommandResult::fail(409, "not connected: the gateway advertises for it - is it on and in range?");
    }
    jobs::create(eid, action, job);
    copyStr(c.job, sizeof c.job, job);
    if (!g_cmdq || xQueueSend(g_cmdq, &c, 0) != pdTRUE) {
      jobs::finish(job, false, "busy");
      return CommandResult::fail(409, "busy: keys are still being sent");
    }
    const char* label = c.kind == C_TEXT ? "text" : keyName(c.page, c.usage);
    copyStr(lastKey_[i], sizeof lastKey_[i], label);
    setLast(i, action, true, label);
    return CommandResult::accepted(job);
  }

  void overview(JsonObject out) override {
    char t[112];   // (Pico) "Failed: " + g_srvFail (96)
    const char* lvl = "ok";
    uint32_t left = pairLeftS();
    if (g_srvFail[0]) { snprintf(t, sizeof t, "Failed: %s", g_srvFail); lvl = "crit"; }
    else if (!g_serverUp) snprintf(t, sizeof t, "Starting");
    else if (left) snprintf(t, sizeof t, "Pairing as \"%s\": %lu s left", set_.name, (unsigned long)left);
    else if (connIdx_ >= 0) snprintf(t, sizeof t, "%s connected", store_.at(connIdx_).name);
    else if (store_.count()) snprintf(t, sizeof t, "%u host%s paired, none connected", (unsigned)store_.count(), store_.count() == 1 ? "" : "s");
    else { snprintf(t, sizeof t, "No host paired yet"); lvl = "warn"; }
    out["text"] = t;
    out["level"] = lvl;
  }

  // ---- settings --------------------------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    JsonObject n = f.add<JsonObject>();
    n["key"] = "name"; n["label"] = "Name"; n["type"] = "text"; n["max"] = (int)ADV_NAME_MAX;
    n["help"] = "What a TV or a computer lists while pairing, and calls the remote afterwards.";
    JsonObject ps = f.add<JsonObject>();
    ps["key"] = "pair_seconds"; ps["label"] = "Pairing window"; ps["type"] = "number"; ps["min"] = 30; ps["max"] = 300; ps["unit"] = "s";
    ps["help"] = "How long \"Pair a new device\" makes the gateway visible.";
    JsonObject pr = f.add<JsonObject>();
    pr["key"] = "profile"; pr["label"] = "Link timing"; pr["type"] = "select";
    pr["help"] = "The connection interval the gateway asks the host for (the host decides). Balanced leaves the radio "
                 "time for the BLE scan and Yeelock; Fast answers a little sooner; Saver keeps the radio quietest.";
    JsonArray op = pr["options"].to<JsonArray>();
    const char* labels[hidsched::N_PROFILES] = {"Balanced (30-50 ms)", "Fast (15-30 ms)", "Saver (50-100 ms)"};
    for (uint8_t i = 0; i < hidsched::N_PROFILES; i++) {
      JsonObject x = op.add<JsonObject>();
      x["value"] = hidsched::profileName(i);
      x["label"] = labels[i];
    }
    JsonObject pm = f.add<JsonObject>();
    pm["key"] = "press_ms"; pm["label"] = "Key press"; pm["type"] = "number"; pm["min"] = 20; pm["max"] = 300; pm["unit"] = "ms";
    pm["help"] = "How long a key is held down for one press. Some TVs miss presses shorter than 40 ms.";
    JsonObject tm = f.add<JsonObject>();
    tm["key"] = "type_ms"; tm["label"] = "Typing pause"; tm["type"] = "number"; tm["min"] = 5; tm["max"] = 100; tm["unit"] = "ms";
    tm["help"] = "The pause after each typed character's down and up.";
    s["most_hosts"] = (int)hidbond::MAX_HOSTS;
  }
  void settingsGet(JsonObject v) override {
    v["name"] = set_.name;
    v["pair_seconds"] = set_.pairS;
    v["profile"] = hidsched::profileName(set_.profile);
    v["press_ms"] = set_.pressMs;
    v["type_ms"] = set_.typeMs;
  }
  bool settingsSet(JsonObjectConst in, String& err) override {
    Settings s = set_;
    if (!in["name"].isNull()) {
      const char* n = in["name"].as<const char*>();
      if (!n || !*n || strlen(n) > ADV_NAME_MAX || !isCleanText(n, ADV_NAME_MAX)) { err = "name: 1 to 29 characters"; return false; }
      copyStr(s.name, sizeof s.name, n);
    }
    struct { const char* key; long lo, hi; } nums[] = {{"pair_seconds", 30, 300}, {"press_ms", 20, 300}, {"type_ms", 5, 100}};
    long got[3] = {s.pairS, s.pressMs, s.typeMs};
    for (int k = 0; k < 3; k++) {
      JsonVariantConst v = in[nums[k].key];
      if (v.isNull()) continue;
      if (!v.is<long>() || v.as<long>() < nums[k].lo || v.as<long>() > nums[k].hi) {
        err = String(nums[k].key) + ": " + nums[k].lo + " to " + nums[k].hi;
        return false;
      }
      got[k] = v.as<long>();
    }
    s.pairS = (uint16_t)got[0];
    s.pressMs = (uint16_t)got[1];
    s.typeMs = (uint8_t)got[2];
    if (!in["profile"].isNull()) {
      int p = hidsched::profileOf(in["profile"].as<const char*>());
      if (p < 0) { err = "profile: balanced, fast or saver"; return false; }
      s.profile = (uint8_t)p;
    }
    bool renamed = strcmp(s.name, set_.name) != 0;
    bool timing = s.profile != set_.profile;
    set_ = s;
    Preferences p;
    if (p.begin(NVS, false)) {
      p.putBytes("cfg", &set_, sizeof set_);
      p.end();
    }
    if (renamed) {
      copyStr(g_advName, sizeof g_advName, set_.name);
      if (g_serverUp) NimBLEDevice::setDeviceName(set_.name);
      g_advDirty = true;
      ble::wake();
    }
    if (timing && connIdx_ >= 0) paramsAt_ = (uint32_t)millis() + 200;
    return true;
  }

  // ---- web calls (PROTOCOL.md 19.3) -------------------------------------------------------------------------------
  int webCall(const char* name, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (strcmp(name, "status") == 0) { status(out); return 200; }
    if (strcmp(name, "keys") == 0) {
      JsonArray a = out["keys"].to<JsonArray>();
      for (size_t i = 0; i < hid::keyCount(); i++) {
        const hid::Key& k = hid::keyAt(i);
        JsonObject o = a.add<JsonObject>();
        o["name"] = k.name;
        o["label"] = k.label;
        o["group"] = hid::groupName(k.group);
        o["page"] = k.page == hid::P_KEYBOARD ? "keyboard" : "consumer";
        o["usage"] = k.usage;
      }
      return 200;
    }
    if (!post) { err = "POST"; return 405; }
    if (!running_ || !enabled()) { err = "the Bluetooth remote is off"; return 409; }
    if (strcmp(name, "pair") == 0) {
      if (!startPairing(in["seconds"] | 0, err)) return 409;
      status(out);
      return 200;
    }
    if (strcmp(name, "pair_stop") == 0) { endPairing("stopped"); status(out); return 200; }
    if (strcmp(name, "disconnect") == 0) { dropLink(false); status(out); return 200; }
    int i = store_.findId(in["host"] | "");
    if (strcmp(name, "select") == 0 || strcmp(name, "forget") == 0 || strcmp(name, "rename") == 0) {
      if (i < 0) { err = "host: no such host"; return 404; }
      if (strcmp(name, "select") == 0) selectHost(i);
      else if (strcmp(name, "rename") == 0) {
        const char* n = in["name"] | "";
        if (!store_.rename(store_.at(i).id, n)) { err = "name: 1 to 31 characters"; return 400; }
        saveHosts();
        char eid[24];
        entityId(store_.at(i), eid);
        events::emitEntity(eid, "added");   // ZIGMon reads the name again
      } else if (!forget(i, err)) {
        return 409;
      }
      status(out);
      return 200;
    }
    if (strcmp(name, "key") == 0 || strcmp(name, "text") == 0) {
      if (connIdx_ < 0) { err = "no host is connected"; return 409; }
      char eid[24];
      entityId(store_.at(connIdx_), eid);
      CommandResult r = command(eid, name, in);
      if (r.status != 202) { err = r.error; return r.status; }
      out["job"] = r.job;
      out["host"] = store_.at(connIdx_).id;
      return 200;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI -------------------------------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("blehid                          the Bluetooth remote: hosts, link, advertising");
    p.println("blehid pair [s] | stop          make it visible to pair a new device (120 s) / stop");
    p.println("blehid select|forget <host>     switch the link to a host / forget it");
    p.println("blehid disconnect               drop the link");
    p.println("blehid key <name> [hold ms]     press (or hold) a key on the connected host");
    p.println("blehid text <words>             type on the connected host (US layout)");
    p.println("blehid keys                     the key names");
  }
  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argc >= 2 ? argv[1] : "info";
    String err;
    if (strcmp(sub, "info") == 0 || strcmp(sub, "hosts") == 0) {
      p.printf("%s; advertised as \"%s\"; advertising: %s%s\n", g_serverUp ? "GATT server up" : "starting", set_.name, advNow(),
               pairLeftS() ? " (pairing)" : "");
      for (size_t i = 0; i < store_.count(); i++) {
        const hidbond::Host& h = store_.at(i);
        char a[18];
        hidbond::Store::addrText(h.addr, a);
        p.printf("  %-8s %-24s %s %s%s%s\n", h.id, h.name, a, h.addrType ? "random" : "public", (int)i == connIdx_ ? "  CONNECTED" : "",
                 (int)i == store_.preferred() ? "  (preferred)" : "");
      }
      if (!store_.count()) p.println("  no host paired: blehid pair");
      return true;
    }
    if (strcmp(sub, "keys") == 0) {
      for (size_t i = 0; i < hid::keyCount(); i++) p.printf("%s%s", i ? " " : "", hid::keyAt(i).name);
      p.println();
      return true;
    }
    if (!running_ || !enabled()) { p.println("the Bluetooth remote is off: blehid on"); return true; }
    if (strcmp(sub, "pair") == 0) {
      uint32_t s = 0;
      if (argc >= 3 && !parseU32(argv[2], &s)) return false;
      if (!startPairing((int)s, err)) p.println(err);
      else p.printf("visible as \"%s\" for %lu s: pair it from the TV's or computer's Bluetooth settings\n", set_.name, (unsigned long)pairLeftS());
      return true;
    }
    if (strcmp(sub, "stop") == 0) { endPairing("stopped"); p.println("not pairing"); return true; }
    if (strcmp(sub, "disconnect") == 0) { dropLink(false); p.println("disconnected"); return true; }
    if ((strcmp(sub, "select") == 0 || strcmp(sub, "forget") == 0) && argc == 3) {
      int i = store_.findId(argv[2]);
      if (i < 0) { p.println("no such host (blehid hosts)"); return true; }
      if (sub[0] == 's') { selectHost(i); p.println("switching: waiting for it to connect"); }
      else if (forget(i, err)) p.println("forgotten (remove the gateway from the host's Bluetooth list too)");
      else p.println(err);
      return true;
    }
    if ((strcmp(sub, "key") == 0 && (argc == 3 || argc == 4)) || (strcmp(sub, "text") == 0 && argc >= 3)) {
      if (connIdx_ < 0) { p.println("no host is connected"); return true; }
      JsonDocument d(jsonAlloc());   // (1.3.0, RAM) PSRAM
      if (sub[0] == 'k') {
        d["key"] = argv[2];
        if (argc == 4) { d["mode"] = "hold"; d["ms"] = atoi(argv[3]); }
      } else {
        String t;
        for (int k = 2; k < argc; k++) { if (k > 2) t += ' '; t += argv[k]; }
        d["text"] = t;
      }
      char eid[24];
      entityId(store_.at(connIdx_), eid);
      CommandResult r = command(eid, sub, d.as<JsonObjectConst>());
      p.println(r.status == 202 ? "sent" : r.error.c_str());
      return true;
    }
    return false;
  }

  // ---- (phones) for BLE presence (mod_blehid.h: blehid::), with the gateway lock ----------------------------------
  blehid::Status phoneStatus() const {
    blehid::Status s;
    memset(&s, 0, sizeof s);
    s.compiled = true;
    s.enabled = running_ && enabled();
    s.ready = s.enabled && g_serverUp;
    s.pairLeftS = s.enabled ? pairLeftS() : 0;
    copyStr(s.advName, sizeof s.advName, set_.name);
    return s;
  }
  size_t phoneHosts(blehid::HostInfo* out, size_t cap) const {
    size_t n = 0;
    for (size_t i = 0; i < store_.count() && n < cap; i++, n++) {
      const hidbond::Host& h = store_.at(i);
      copyStr(out[n].id, sizeof out[n].id, h.id);
      copyStr(out[n].name, sizeof out[n].name, h.name);
      uint8_t k[16];
      out[n].hasIrk = bondIrk(h, k);
      secureZero(k, sizeof k);
      out[n].connected = connIdx_ == (int)i;
    }
    return n;
  }
  bool phoneIrk(const char* id, uint8_t irk[16]) const {
    int i = store_.findId(id ? id : "");
    return i >= 0 && bondIrk(store_.at((size_t)i), irk);
  }
  bool phonePair(int seconds, String& err) { return startPairing(seconds, err); }
  bool phoneForget(const char* id, String& err) {
    if (!running_ || !enabled()) { err = "the Bluetooth remote is off"; return false; }
    int i = store_.findId(id ? id : "");
    if (i < 0) { err = "no such host"; return false; }
    return forget(i, err);
  }

 private:
  // A host's IRK from NimBLE's bond store (kept least significant byte first), most significant first. Read
  // under NimBLE's own lock (ble_store_read); nothing of the bond is kept or printed.
  static bool bondIrk(const hidbond::Host& h, uint8_t out[16]) {
    if (!ble::up()) return false;
    struct ble_store_key_sec key;
    memset(&key, 0, sizeof key);
    key.peer_addr.type = h.addrType;
    for (int i = 0; i < 6; i++) key.peer_addr.val[i] = h.addr[5 - i];   // NimBLE: least significant byte first
    struct ble_store_value_sec v;
    memset(&v, 0, sizeof v);
    bool ok = ble_store_read_peer_sec(&key, &v) == 0 && v.irk_present;
    if (ok) {
      uint8_t any = 0;
      for (int i = 0; i < 16; i++) any |= v.irk[i];
      ok = any != 0;
      if (ok) blepresence::irkFromStore(v.irk, out);
    }
    secureZero(&v, sizeof v);
    return ok;
  }

  Settings set_;
  hidbond::Store store_;
  TaskHandle_t sender_ = nullptr;
  bool running_ = false;
  uint32_t setupAt_ = 0;
  uint32_t pairUntil_ = 0;          // millis(); 0 = not pairing
  uint32_t switchUntil_ = 0;        // millis(); a switch to the preferred host goes on
  int connIdx_ = -1;                // the host that holds the link
  uint16_t pendHandle_ = NO_CONN;   // connected, not encrypted yet
  uint32_t pendAt_ = 0;
  uint32_t paramsAt_ = 0;
  uint32_t idleSince_ = 0;
  const char* lastAdvWord_ = "off";
  char lastKey_[hidbond::MAX_HOSTS][16] = {};
  struct Last {
    bool have;
    char action[12];
    bool ok;
    uint32_t at;
    char msg[48];
  };
  Last last_[hidbond::MAX_HOSTS] = {};
  Last lastPair_ = {};

  static void attr(JsonArray at, const char* key, const char* label, const char* type, const char* unit) {
    JsonObject o = at.add<JsonObject>();
    o["key"] = key;
    o["label"] = label;
    o["type"] = type;
    if (unit) o["unit"] = unit;
  }
  static void entityId(const hidbond::Host& h, char out[24]) { snprintf(out, 24, "blehid.%s", h.id); }
  int hostOf(const char* eid) const {
    if (strncmp(eid, "blehid.", 7) != 0) return -1;
    return store_.findId(eid + 7);
  }
  static const char* keyName(uint8_t page, uint16_t usage) {
    for (size_t i = 0; i < hid::keyCount(); i++)
      if (hid::keyAt(i).page == page && hid::keyAt(i).usage == usage) return hid::keyAt(i).name;
    return "?";
  }

  uint32_t pairLeftS() const {
    uint32_t now = (uint32_t)millis();
    return pairUntil_ && (int32_t)(pairUntil_ - now) > 0 ? (pairUntil_ - now + 999) / 1000 : 0;
  }
  const char* advNow() const {
    if (!running_ || !g_serverUp) return "off";
    if (pairLeftS()) return "pairing";
    if (connIdx_ >= 0) return "connected";
    return store_.count() ? "reconnecting" : "off";
  }

  void setLast(int i, const char* action, bool ok, const char* msg) {
    Last& l = i < 0 ? lastPair_ : last_[i];
    l.have = true;
    copyStr(l.action, sizeof l.action, action);
    l.ok = ok;
    l.at = nowUnix();
    copyStr(l.msg, sizeof l.msg, msg);
  }
  static void putLast(JsonObject st, const Last& l) {
    if (!l.have) { st["last"] = nullptr; return; }
    JsonObject o = st["last"].to<JsonObject>();
    o["action"] = l.action;
    o["ok"] = l.ok;
    o["at"] = l.at;
    o["msg"] = l.msg;
  }

  void pairState(JsonObject st) {
    st["available"] = running_ && g_serverUp;
    st["busy"] = false;
    uint32_t left = pairLeftS();
    st["value"] = left ? "on" : "off";
    JsonObject a = st["attrs"].to<JsonObject>();
    a["left"] = left;
    a["hosts"] = (unsigned)store_.count();
    a["advertising"] = advNow();
    putLast(st, lastPair_);
  }
  void hostState(int i, JsonObject st) {
    const hidbond::Host& h = store_.at(i);
    bool conn = connIdx_ == i;
    st["available"] = running_ && g_serverUp;
    st["busy"] = conn && g_typing;
    // connected / advertising (waiting for it) / idle (another host holds the link, or it is not wanted now)
    st["value"] = conn ? "connected" : connIdx_ < 0 && store_.count() ? "advertising" : "idle";
    JsonObject a = st["attrs"].to<JsonObject>();
    a["connected"] = conn;
    char addr[18];
    hidbond::Store::addrText(h.addr, addr);
    a["address"] = addr;
    if (lastKey_[i][0]) a["last_key"] = lastKey_[i];
    else a["last_key"] = nullptr;
    if (h.lastSeen) a["last_seen"] = h.lastSeen;
    else a["last_seen"] = nullptr;
    a["preferred"] = store_.preferred() == i;
    putLast(st, last_[i]);
  }
  void emitAll(const char* what) {
    events::emitEntity(PAIR_EID, what);
    for (size_t i = 0; i < store_.count(); i++) {
      char eid[24];
      entityId(store_.at(i), eid);
      events::emitEntity(eid, what);
    }
  }

  void status(JsonObject out) {
    out["on"] = running_ && enabled();
    out["server"] = (bool)g_serverUp;
    if (g_srvFail[0]) out["server_error"] = g_srvFail;   // (Pico) the GATT server did not start: why
    out["name"] = set_.name;
    out["advertising"] = advNow();
    out["pairing_left"] = pairLeftS();
    out["pair_seconds"] = set_.pairS;
    out["most"] = (int)hidbond::MAX_HOSTS;
    out["typing"] = (bool)g_typing;
    out["switching"] = switchUntil_ ? (unsigned)((switchUntil_ - (uint32_t)millis() + 999) / 1000) : 0u;
    if (connIdx_ >= 0) out["connected"] = store_.at(connIdx_).id;
    else out["connected"] = nullptr;
    JsonArray hs = out["hosts"].to<JsonArray>();
    for (size_t i = 0; i < store_.count(); i++) {
      const hidbond::Host& h = store_.at(i);
      JsonObject o = hs.add<JsonObject>();
      char eid[24], addr[18];
      entityId(h, eid);
      hidbond::Store::addrText(h.addr, addr);
      o["id"] = h.id;
      o["entity"] = eid;
      o["name"] = h.name;
      o["address"] = addr;
      o["random"] = h.addrType != 0;
      o["connected"] = connIdx_ == (int)i;
      o["preferred"] = store_.preferred() == (int)i;
      if (h.pairedAt) o["paired_at"] = h.pairedAt;
      if (h.lastSeen) o["last_seen"] = h.lastSeen;
      if (lastKey_[i][0]) o["last_key"] = lastKey_[i];
    }
    hidsched::ConnParams c = hidsched::connParams(set_.profile);
    JsonObject cp = out["link"].to<JsonObject>();
    cp["profile"] = hidsched::profileName(set_.profile);
    cp["min_ms"] = c.minUnits * 5 / 4.0;
    cp["max_ms"] = c.maxUnits * 5 / 4.0;
    cp["latency"] = c.latency;
    cp["timeout_ms"] = c.timeoutUnits * 10;
    blescan::DutyNow d = blescan::dutyNow();
    JsonObject sc = out["scan"].to<JsonObject>();
    sc["window_ms"] = d.windowMs;
    sc["interval_ms"] = d.intervalMs;
    sc["pct"] = d.pct;
    sc["why"] = d.why;
    sc["listening"] = blescan::stats().wanted;
    out["ble_jobs"] = (unsigned)ble::queued() + (ble::busy() ? 1u : 0u);
  }

  void queueSetup() {
    if (g_serverUp || g_setupQueued) return;
    setupAt_ = (uint32_t)millis();
    g_setupQueued = true;
    if (!ble::submit(new SetupJob())) LOGW(MOD, "the BLE queue is full: setting up later");
  }

  void saveHosts() {
    uint8_t buf[hidbond::Store::BLOB_MAX];
    size_t n = store_.save(buf, sizeof buf);
    Preferences p;
    if (p.begin(NVS, false)) {
      if (n) p.putBytes("hosts", buf, n);
      else p.remove("hosts");
      p.end();
    }
  }

  bool startPairing(int seconds, String& err) {
    if (!running_ || !enabled()) { err = "the Bluetooth remote is off"; return false; }
    if (!g_serverUp) { err = "still starting: try again in a moment"; return false; }
    if (store_.count() >= hidbond::MAX_HOSTS) {
      err = "3 hosts are paired already: forget one first";
      return false;
    }
    uint32_t s = seconds >= 30 && seconds <= 300 ? (uint32_t)seconds : set_.pairS;
    if (connIdx_ >= 0) dropLink(false);   // one link at a time: the new host gets it
    NimBLEDevice::setSecurityAuth(true, false, true);   // bonding allowed while the window is open
    pairUntil_ = (uint32_t)millis() + s * 1000u;
    if (!pairUntil_) pairUntil_ = 1;
    LOGI(MOD, "pairing for %lu s as \"%s\"", (unsigned long)s, set_.name);
    setLast(-1, "on", true, "pairing");
    events::emitEntity(PAIR_EID, "state");
    ble::wake();
    return true;
  }
  void endPairing(const char* why) {
    if (!pairUntil_) return;
    pairUntil_ = 0;
    if (g_serverUp) NimBLEDevice::setSecurityAuth(false, false, true);   // bonded hosts still encrypt with their keys
    LOGI(MOD, "pairing ended: %s", why);
    setLast(-1, "off", true, why);
    events::emitEntity(PAIR_EID, "state");
    ble::wake();
  }

  void selectHost(int i) {
    if (!store_.setPreferred(i)) return;
    saveHosts();
    if (connIdx_ == i) return;
    if (connIdx_ >= 0) dropLink(false);
    switchUntil_ = (uint32_t)millis() + hidsched::SWITCH_MS;
    idleSince_ = (uint32_t)millis();   // advertise fast again
    LOGI(MOD, "switching to %s", store_.at(i).name);
    ble::wake();
  }

  void dropLink(bool quiet) {
    uint16_t h = g_link != NO_CONN ? (uint16_t)g_link : pendHandle_;
    g_link = NO_CONN;
    pendHandle_ = NO_CONN;
    if (h != NO_CONN && g_srv) g_srv->disconnect(h);
    if (connIdx_ >= 0) {
      int was = connIdx_;
      connIdx_ = -1;
      blescan::setLinkUp(false);
      idleSince_ = (uint32_t)millis();
      if (!quiet) LOGI(MOD, "%s disconnected", store_.at(was).name);
      emitAll("state");
    }
  }

  bool forget(int i, String& err) {
    const hidbond::Host h = store_.at(i);
    if (connIdx_ == i) dropLink(false);
    else if (connIdx_ > i) connIdx_--;
    NimBLEDevice::deleteBond(NimBLEAddress(addrNum(h.addr), h.addrType));
    char eid[24];
    entityId(h, eid);
    // the per-host last results follow their hosts
    for (size_t k = (size_t)i + 1; k < hidbond::MAX_HOSTS; k++) {
      last_[k - 1] = last_[k];
      memcpy(lastKey_[k - 1], lastKey_[k], sizeof lastKey_[k]);
    }
    last_[hidbond::MAX_HOSTS - 1] = Last{};
    lastKey_[hidbond::MAX_HOSTS - 1][0] = 0;
    if (!store_.remove(h.id)) { err = "no such host"; return false; }
    saveHosts();
    LOGI(MOD, "%s forgotten", h.name);
    events::emitEntity(eid, "removed");
    events::emitEntity(PAIR_EID, "state");
    ble::wake();
    return true;
  }

  // What the command's args say, as a Cmd for the sender - or why not.
  const char* build(const char* action, JsonObjectConst args, Cmd& c) {
    memset(&c, 0, sizeof c);
    c.pressMs = set_.pressMs;
    c.typeMs = set_.typeMs;
    if (strcmp(action, "text") == 0) {
      const char* t = args["text"] | "";
      const char* why = nullptr;
      if (!hid::textOk(t, &why)) return why;
      c.kind = C_TEXT;
      copyStr(c.text, sizeof c.text, t);
      return nullptr;
    }
    const char* kn = args["key"] | "";
    const hid::Key* k = hid::findKey(kn);
    if (!k) return strcmp(action, "media") == 0 ? "key: a media key (volup, voldown, mute, playpause, next, prev, ...)" : "key: an unknown key name (blehid keys)";
    if (strcmp(action, "media") == 0 && !hid::isMedia(*k)) return "key: a media key (volup, voldown, mute, playpause, next, prev, chup, chdown, power, ...)";
    c.page = k->page;
    c.usage = k->usage;
    const char* mode = args["mode"] | "press";
    if (strcmp(mode, "press") == 0) c.kind = C_PRESS;
    else if (strcmp(mode, "down") == 0) c.kind = C_DOWN;
    else if (strcmp(mode, "up") == 0 || strcmp(mode, "release") == 0) c.kind = C_UP;
    else if (strcmp(mode, "hold") == 0) {
      long ms = args["ms"] | 500L;
      if (ms < 50 || ms > 10000) return "ms: 50 to 10000";
      c.kind = C_HOLD;
      c.ms = (uint16_t)ms;
    } else {
      return "mode: press, hold, down or up";
    }
    return nullptr;
  }

  // ---- what NimBLE said (loop(), with the gateway lock) --------------------------------------------------------
  void onEvent(const Ev& e) {
    if (e.kind == E_CONN) {
      if (!running_ || !enabled() || (connIdx_ >= 0 && g_link != NO_CONN && e.handle != g_link)) {
        if (g_srv) g_srv->disconnect(e.handle);   // off, or one link at a time
        return;
      }
      pendHandle_ = e.handle;
      pendAt_ = (uint32_t)millis();
      NimBLEDevice::startSecurity(e.handle);   // a bonded host encrypts by itself; a Security Request does no harm
      return;
    }
    if (e.kind == E_DISC) {
      if (e.handle == pendHandle_) pendHandle_ = NO_CONN;
      if (connIdx_ >= 0 && e.handle == g_link) {
        int was = connIdx_;
        g_link = NO_CONN;
        connIdx_ = -1;
        blescan::setLinkUp(false);
        idleSince_ = (uint32_t)millis();
        store_.seen(was, nowUnix());
        LOGI(MOD, "%s disconnected (reason 0x%x)", store_.at(was).name, e.reason);
        emitAll("state");
      }
      ble::wake();
      return;
    }
    if (e.kind != E_AUTH) return;
    if (e.handle != pendHandle_) return;   // not the link we wait for (dropped meanwhile)
    pendHandle_ = NO_CONN;
    int known = store_.find(e.addr);
    bool pairing = pairLeftS() > 0;
    uint8_t verdict = hidsched::accept(known, pairing && e.bonded, switchUntil_ != 0, store_.preferred(), !e.encrypted);
    char a[18];
    hidbond::Store::addrText(e.addr, a);
    if (verdict != hidsched::ACCEPT && verdict != hidsched::ACCEPT_NEW) {
      LOGW(MOD, "%s refused: %s", a, hidsched::acceptWord(verdict));
      if (known < 0 && e.bonded) NimBLEDevice::deleteBond(NimBLEAddress(addrNum(e.addr), e.type));
      if (g_srv) g_srv->disconnect(e.handle);
      return;
    }
    int i = known;
    if (verdict == hidsched::ACCEPT_NEW) {
      uint8_t ev[6];
      bool did = false;
      i = store_.add(e.addr, e.type, nowUnix(), ev, &did);
      if (did) NimBLEDevice::deleteBond(NimBLEAddress(addrNum(ev), 0));
      last_[i] = Last{};   // a new host: nothing sent to it yet
      lastKey_[i][0] = 0;
      LOGI(MOD, "paired with %s", a);
      endPairing("a host paired");
      char eid[24];
      entityId(store_.at(i), eid);
      events::emitEntity(eid, "added");
    }
    store_.setPreferred(i);
    store_.seen(i, nowUnix());
    saveHosts();
    switchUntil_ = 0;
    connIdx_ = i;
    g_link = e.handle;
    paramsAt_ = (uint32_t)millis() + CONN_PARAMS_AFTER_MS;
    blescan::setLinkUp(true);
    LOGI(MOD, "%s connected (%s)", store_.at(i).name, a);
    emitAll("state");
    ble::wake();
  }

  // ---- the advertising (BLE task) ------------------------------------------------------------------------------
  void apply(const hidsched::AdvPlan& p) {
    NimBLEAdvertising* a = NimBLEDevice::getAdvertising();
    if (!a) return;
    if (p.mode == hidsched::ADV_NONE) {
      if (g_adv != hidsched::ADV_NONE) {
        if (a->isAdvertising()) a->stop();
        g_adv = hidsched::ADV_NONE;
      }
      return;
    }
    if (g_adv == p.mode && !g_advDirty && a->isAdvertising()) return;
    uint32_t now = (uint32_t)millis();
    if (g_adv == hidsched::ADV_NONE && g_advRetryAt && (int32_t)(now - g_advRetryAt) < 0) return;
    g_advDirty = false;
    if (a->isAdvertising()) a->stop();
    uint8_t ad[31];
    char nm[ADV_NAME_MAX + 1];
    {
      Guard g;
      copyStr(nm, sizeof nm, g_advName);
    }
    uint8_t n = hidsched::advData(p.flags, nm, ad);
    NimBLEAdvertisementData d;
    advAdd(d, ad, n, 0);
    advConn(a, 0);
    advNoScanResp(a, 0);
    a->setMinInterval(p.minUnits);
    a->setMaxInterval(p.maxUnits);
    a->setAdvertisementData(d);
    if (a->start()) {
      if (g_adv != p.mode) LOGI(MOD, "advertising: %s", hidsched::advWord(p.mode));
      g_adv = p.mode;
      g_advRetryAt = 0;
    } else {
      g_adv = hidsched::ADV_NONE;
      g_advRetryAt = now + 2000;
      LOGW(MOD, "advertising did not start");
    }
  }

  friend class SetupJob;
};

void SetupJob::run() {
  if (!g_self || g_serverUp || g_srvFail[0]) { g_setupQueued = false; return; }   // (a failed one is not tried again)
  char nm[ADV_NAME_MAX + 1];
  {
    Guard g;
    copyStr(nm, sizeof nm, g_advName);
  }
  NimBLEDevice::setSecurityAuth(false, false, true);   // "Just Works", secure connections; bonding while pairing only
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  NimBLEDevice::setSecurityInitKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);   // the host's identity (IRK) too:
  NimBLEDevice::setSecurityRespKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);   // it is known again behind an RPA
  uint32_t memBefore = mem::costBefore();   // (1.3.0, RAM) what the server takes
  g_srv = NimBLEDevice::createServer();
  if (!g_srv) { LOGE(MOD, "no GATT server"); g_setupQueued = false; return; }
  NimBLEDevice::setDeviceName(nm);
  g_srv->setCallbacks(&g_cb, false);
  g_srv->advertiseOnDisconnect(false);
  g_hid = new NimBLEHIDDevice(g_srv);
  hidMaker(g_hid, std::string("ZIGMon"), 0);
  hidPnp(g_hid, 0);
  hidInfo(g_hid, 0);
  g_inKb = hidIn(g_hid, hid::REPORT_KEYBOARD, 0);
  hidOut(g_hid, hid::REPORT_KEYBOARD, 0);   // the LEDs (Caps Lock ...): read and ignored
  g_inCons = hidIn(g_hid, hid::REPORT_CONSUMER, 0);
  g_bootIn = hidBootIn(g_hid, 0);
  hidBootOut(g_hid, 0);
  g_mode = hidMode(g_hid, 0);
  hidMap(g_hid, const_cast<uint8_t*>(hid::REPORT_MAP), (uint16_t)hid::REPORT_MAP_LEN, 0);
  hidStart(g_hid, 0);
  g_hid->setBatteryLevel(100);
  g_srv->start();
  mem::costAfter(memwatch::C_HIDSERVER, memBefore);
#if GW_IS_PICO
  // (Pico) BTstack's GATT database has a fixed size: one that does not fit is said, never "up"
  if (const char* why = gwPicoGattProblem(); why && *why) {
    LOGE(MOD, "GATT server not started: %s", why);
    Guard g;
    copyStr(g_srvFail, sizeof g_srvFail, why);
    g_setupQueued = false;
    g_self->emitAll("state");
    return;
  }
#endif
  // the hosts against NimBLE's bonds (one forgotten on the host's side alone is still bonded here)
  int nb = NimBLEDevice::getNumBonds();
  uint8_t bonded[hidbond::MAX_HOSTS + 2][6], types[hidbond::MAX_HOSTS + 2];
  size_t n = 0;
  for (int i = 0; i < nb && n < hidbond::MAX_HOSTS + 2; i++, n++) {
    NimBLEAddress ad = NimBLEDevice::getBondedAddress(i);
    addrOf((uint64_t)ad, bonded[n]);
    types[n] = ad.getType();
  }
  {
    Guard g;
    size_t dropped = g_self->store_.reconcile(bonded, types, n);
    if (dropped) LOGW(MOD, "%u host%s without a bond any more: forgotten", (unsigned)dropped, dropped == 1 ? "" : "s");
    g_self->saveHosts();
    g_serverUp = true;
    g_setupQueued = false;
    LOGI(MOD, "GATT server up: HID (keyboard + consumer control), device information, battery; %u host%s",
         (unsigned)g_self->store_.count(), g_self->store_.count() == 1 ? "" : "s");
    g_self->emitAll("state");
  }
  mem::log(MOD, "after the HID server");
}

}  // namespace

Module* blehidModule() {
  return bigStatic<Hid>();   // (1.3.0, RAM) in PSRAM, not in internal .bss
}

namespace blehid {
Status status() {
  if (g_inst) return g_inst->phoneStatus();
  Status s;
  memset(&s, 0, sizeof s);
  s.compiled = true;
  return s;
}
size_t hosts(HostInfo* out, size_t cap) { return g_inst ? g_inst->phoneHosts(out, cap) : 0; }
bool hostIrk(const char* id, uint8_t irk[16]) { return g_inst && g_inst->phoneIrk(id, irk); }
bool startPairing(int seconds, String& err) {
  if (!g_inst) { err = "the Bluetooth remote is off"; return false; }
  return g_inst->phonePair(seconds, err);
}
bool forgetHost(const char* id, String& err) {
  if (!g_inst) { err = "the Bluetooth remote is off"; return false; }
  return g_inst->phoneForget(id, err);
}
}  // namespace blehid

}  // namespace gw

#else  // GW_WITH_BLEHID: without the remote, no phone pairs with the gateway

#include <string.h>

namespace gw {
namespace blehid {
Status status() {
  Status s;
  memset(&s, 0, sizeof s);
  return s;
}
size_t hosts(HostInfo*, size_t) { return 0; }
bool hostIrk(const char*, uint8_t*) { return false; }
bool startPairing(int, String& err) { err = "this firmware has no Bluetooth remote"; return false; }
bool forgetHost(const char*, String& err) { err = "this firmware has no Bluetooth remote"; return false; }
}  // namespace blehid
}  // namespace gw

#endif  // GW_WITH_BLEHID
