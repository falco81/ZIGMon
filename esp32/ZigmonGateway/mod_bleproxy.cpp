// ZIGMon ESP32 Gateway - the `bleproxy` module (see mod_bleproxy.h).
//
// Its own task holds the TCP port (one client: Home Assistant; a new one replaces it) and the protocol
// (bleproxy::Server). The radio stays the gateway's:
//   - advertisements come from the shared scanner (core_blescan.h) as one of its listeners, active while Home
//     Assistant wants it (a protocol-4 Tuya device gives its identity only in its scan response);
//   - connections, service discovery, reads, writes and notifications run as jobs on the BLE task (core_ble.h),
//     one at a time like every other module's; their results, and the notifications NimBLE delivers, come back to
//     the proxy's task through a queue.
// The gateway's own lock modules share the radio: a lock Home Assistant talks to through the proxy should not be
// driven by the gateway's Tuya or Yeelock module at the same time (a lock serves one connection).
#include "gw_config.h"
// (1.12.0) BLE (NimBLE): not on a board without it (the WROOM-32, Bluetooth Classic there)
#if GW_WITH_BLEGATT

#include "mod_bleproxy.h"

#include <NimBLEDevice.h>
#include <Preferences.h>
#include <ctype.h>
#include <errno.h>
#include <string.h>

#include "ESPmDNS.h"
#include "bleproxy_api.h"
#include "core_ble.h"
#include "core_blescan.h"
#include "core_config.h"
#include "core_events.h"
#include "core_mem.h"
#include "core_log.h"
#include "core_net.h"
#include "core_nimble.h"
#include "core_sys.h"
#include "core_util.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#if GW_IS_PICO
#  include "zgw_sockets.h"   // (Pico) arduino-pico builds lwIP without its socket layer: esp32/pico has one
#else
#  include "lwip/sockets.h"
#endif

namespace gw {
namespace {

const char* const MOD = "bleproxy";
const uint16_t DEFAULT_PORT = 6053;

// ---- what the BLE task and NimBLE hand the proxy's task --------------------------------------------------------------
enum EvKind : uint8_t { EV_CONNECTED, EV_DISCONNECTED, EV_SERVICES, EV_READ, EV_WRITTEN, EV_NOTIFY_SET, EV_NOTIFY,
                        EV_ERROR };
struct Attr {           // one line of a service list
  uint8_t kind;         // 0 service, 1 characteristic, 2 descriptor
  uint8_t props;
  uint16_t handle;
  uint8_t uuid[16];
};
struct Ev {
  EvKind kind;
  bool ok;
  uint16_t handle, mtu;
  int err;
  uint64_t addr;
  size_t len;
  uint8_t* data;        // EV_READ / EV_NOTIFY
  Attr* attrs;          // EV_SERVICES
  size_t nAttrs;
};
QueueHandle_t g_ev = nullptr;
QueueHandle_t g_adv = nullptr;
volatile uint32_t g_dropped = 0;

void freeEv(Ev* e) {
  if (!e) return;
  free(e->data);
  free(e->attrs);
  free(e);
}

Ev* newEv(EvKind k, uint64_t addr) {
  Ev* e = (Ev*)calloc(1, sizeof(Ev));
  if (e) { e->kind = k; e->addr = addr; }
  return e;
}

void post(Ev* e) {
  if (!e) return;
  if (!g_ev || xQueueSend(g_ev, &e, 0) != pdTRUE) { g_dropped = g_dropped + 1; freeEv(e); }
}

void postError(uint64_t addr, uint16_t h, int err) {
  Ev* e = newEv(EV_ERROR, addr);
  if (!e) return;
  e->handle = h;
  e->err = err;
  post(e);
}

// A NimBLE UUID ("0x2902", "0000fd50-0000-1000-8000-00805f9b34fb") as its 16 bytes, MSB first.
void uuidBytes(const std::string& s, uint8_t out[16]) {
  char hex[33];
  size_t n = 0;
  const char* p = s.c_str();
  if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
  for (; *p && n < 32; p++)
    if (isxdigit((unsigned char)*p)) hex[n++] = *p;
  hex[n] = 0;
  if (n == 4 || n == 8) {
    uint32_t v = (uint32_t)strtoul(hex, nullptr, 16);
    bleproxy::uuid16(0, out);
    out[0] = (uint8_t)(v >> 24); out[1] = (uint8_t)(v >> 16); out[2] = (uint8_t)(v >> 8); out[3] = (uint8_t)v;
    return;
  }
  memset(out, 0, 16);
  for (size_t i = 0; i + 1 < n && i / 2 < 16; i += 2) {
    char b[3] = {hex[i], hex[i + 1], 0};
    out[i / 2] = (uint8_t)strtoul(b, nullptr, 16);
  }
}

// ---- the connections (the BLE task's own) ----------------------------------------------------------------------------
struct Conn {
  uint64_t addr;
  NimBLEClient* c;
};
Conn g_conn[bleproxy::Server::MAX_SLOTS] = {};
// the address type each address advertised with lately (a connection request may not say)
struct SeenType { uint64_t addr; uint8_t type; };
SeenType g_seen[32] = {};
size_t g_seenNext = 0;

Conn* connOf(uint64_t addr) {
  for (auto& c : g_conn)
    if (c.c && c.addr == addr) return &c;
  return nullptr;
}

void dropConn(Conn* c) {
  if (!c || !c->c) return;
  if (c->c->isConnected()) c->c->disconnect();
  NimBLEDevice::deleteClient(c->c);
  c->c = nullptr;
  c->addr = 0;
}

// A remote attribute of a connection by its handle: a characteristic, or (desc) a descriptor.
NimBLERemoteCharacteristic* charOf(NimBLEClient* cl, uint16_t h) {
  for (auto* s : nb::deref(cl->getServices(false)))
    for (auto* ch : nb::deref(s->getCharacteristics(false)))
      if (ch->getHandle() == h) return ch;
  return nullptr;
}
NimBLERemoteDescriptor* descOf(NimBLEClient* cl, uint16_t h) {
  for (auto* s : nb::deref(cl->getServices(false)))
    for (auto* ch : nb::deref(s->getCharacteristics(false)))
      for (auto* d : nb::deref(ch->getDescriptors(false)))
        if (d->getHandle() == h) return d;
  return nullptr;
}

// A notification, from NimBLE's host task: the connection it came over is the one subscribe() was called for.
void onNotify(uint64_t addr, NimBLERemoteCharacteristic* ch, const uint8_t* data, size_t len) {
  Ev* e = newEv(EV_NOTIFY, addr);
  if (!e) return;
  e->handle = ch->getHandle();
  e->data = (uint8_t*)malloc(len ? len : 1);
  if (!e->data) { free(e); return; }
  memcpy(e->data, data, len);
  e->len = len;
  post(e);
}

class Op : public ble::Job {
 public:
  enum Kind : uint8_t { CONNECT, DISCONNECT, SERVICES, READ, WRITE, NOTIFY, CHECK, DROP_ALL };
  Op(Kind k, uint64_t addr) : k_(k), addr_(addr) {}
  ~Op() override { free(data_); }
  int type = -1;
  uint16_t handle = 0;
  bool desc = false, resp = false, on = false;
  uint8_t slots = 1;
  bool setData(const uint8_t* d, size_t n) {
    if (!n) return true;
    data_ = (uint8_t*)malloc(n);
    if (!data_) return false;
    memcpy(data_, d, n);
    len_ = n;
    return true;
  }
  void dropped() override {
    if (k_ == CONNECT) {
      Ev* e = newEv(EV_CONNECTED, addr_);
      if (e) { e->ok = false; e->err = -2; post(e); }
    } else if (k_ != CHECK && k_ != DROP_ALL && k_ != DISCONNECT) {
      postError(addr_, handle, -2);
    }
  }
  void run() override {
    switch (k_) {
      case CONNECT: connect(); break;
      case DISCONNECT: {
        Conn* c = connOf(addr_);
        dropConn(c);
        Ev* e = newEv(EV_DISCONNECTED, addr_);
        if (e) { e->err = 0x16; post(e); }
        break;
      }
      case SERVICES: services(); break;
      case READ: read(); break;
      case WRITE: write(); break;
      case NOTIFY: notify(); break;
      case CHECK:
        for (auto& c : g_conn) {
          if (!c.c || c.c->isConnected()) continue;
          uint64_t a = c.addr;
          dropConn(&c);
          Ev* e = newEv(EV_DISCONNECTED, a);
          if (e) { e->err = 0x08; post(e); }   // a supervision timeout, as far as we can tell
        }
        break;
      case DROP_ALL:
        for (auto& c : g_conn) dropConn(&c);
        break;
    }
  }

 private:
  void connect() {
    ble::ensureUp();
    Conn* c = connOf(addr_);
    if (c && c->c->isConnected()) { report(true, c->c->getMTU(), 0); return; }
    if (c) dropConn(c);
    Conn* slot = nullptr;
    for (size_t i = 0; i < slots && i < bleproxy::Server::MAX_SLOTS; i++)
      if (!g_conn[i].c) { slot = &g_conn[i]; break; }
    if (!slot) { report(false, 0, -1); return; }
    uint8_t t = type >= 0 ? (uint8_t)type : 0;
    if (type < 0)
      for (auto& s : g_seen)
        if (s.addr == addr_) t = s.type;
    NimBLEClient* cl = NimBLEDevice::createClient();
    if (!cl) { report(false, 0, -1); return; }
    nb::connectTimeout(cl, 10);
    NimBLEAddress a(addr_, t);
    uint32_t t0 = (uint32_t)millis();
    if (!cl->connect(a, true)) {
      NimBLEDevice::deleteClient(cl);
      LOGI(MOD, "connect %s failed after %lu ms", a.toString().c_str(), (unsigned long)(millis() - t0));
      report(false, 0, 0x3E);   // failed to be established
      return;
    }
    slot->c = cl;
    slot->addr = addr_;
    LOGI(MOD, "connected to %s for Home Assistant (%lu ms, MTU %u)", a.toString().c_str(),
         (unsigned long)(millis() - t0), (unsigned)cl->getMTU());
    report(true, cl->getMTU(), 0);
  }
  void report(bool ok, uint16_t mtu, int err) {
    Ev* e = newEv(EV_CONNECTED, addr_);
    if (!e) return;
    e->ok = ok;
    e->mtu = mtu;
    e->err = err;
    post(e);
  }
  void services() {
    Conn* c = connOf(addr_);
    if (!c || !c->c->isConnected()) { postError(addr_, 0, 0x16); return; }
    size_t cap = 64, n = 0;
    Attr* at = (Attr*)malloc(cap * sizeof(Attr));
    auto add = [&](uint8_t kind, const std::string& u, uint16_t h, uint8_t props) {
      if (!at) return;
      if (n == cap) {
        Attr* m = (Attr*)realloc(at, cap * 2 * sizeof(Attr));
        if (!m) return;
        at = m;
        cap *= 2;
      }
      at[n].kind = kind;
      at[n].props = props;
      at[n].handle = h;
      uuidBytes(u, at[n].uuid);
      n++;
    };
    for (auto* s : nb::deref(c->c->getServices(true))) {
      add(0, s->getUUID().toString(), s->getStartHandle(), 0);
      for (auto* ch : nb::deref(s->getCharacteristics(true))) {
        uint8_t p = (ch->canBroadcast() ? 0x01 : 0) | (ch->canRead() ? 0x02 : 0) | (ch->canWriteNoResponse() ? 0x04 : 0) |
                    (ch->canWrite() ? 0x08 : 0) | (ch->canNotify() ? 0x10 : 0) | (ch->canIndicate() ? 0x20 : 0);
        add(1, ch->getUUID().toString(), ch->getHandle(), p);
        for (auto* d : nb::deref(ch->getDescriptors(true))) add(2, d->getUUID().toString(), d->getHandle(), 0);
      }
    }
    Ev* e = newEv(EV_SERVICES, addr_);
    if (!e || !at) { free(at); free(e); postError(addr_, 0, -3); return; }
    e->attrs = at;
    e->nAttrs = n;
    post(e);
  }
  void read() {
    Conn* c = connOf(addr_);
    if (!c || !c->c->isConnected()) { postError(addr_, handle, 0x16); return; }
    std::string v;
    if (desc) {
      NimBLERemoteDescriptor* d = descOf(c->c, handle);
      if (!d) { postError(addr_, handle, 0x0A); return; }
      NimBLEAttValue a = d->readValue();
      v.assign((const char*)a.data(), a.length());
    } else {
      NimBLERemoteCharacteristic* ch = charOf(c->c, handle);
      if (!ch) { postError(addr_, handle, 0x0A); return; }
      NimBLEAttValue a = ch->readValue();
      v.assign((const char*)a.data(), a.length());
    }
    Ev* e = newEv(EV_READ, addr_);
    if (!e) return;
    e->handle = handle;
    e->data = (uint8_t*)malloc(v.size() ? v.size() : 1);
    if (!e->data) { free(e); return; }
    memcpy(e->data, v.data(), v.size());
    e->len = v.size();
    post(e);
  }
  void write() {
    Conn* c = connOf(addr_);
    if (!c || !c->c->isConnected()) { postError(addr_, handle, 0x16); return; }
    bool ok;
    if (desc) {
      NimBLERemoteDescriptor* d = descOf(c->c, handle);
      if (!d) { postError(addr_, handle, 0x0A); return; }
      ok = d->writeValue(data_, len_, true);
    } else {
      NimBLERemoteCharacteristic* ch = charOf(c->c, handle);
      if (!ch) { postError(addr_, handle, 0x0A); return; }
      ok = ch->writeValue(data_, len_, resp);
    }
    if (!ok) { postError(addr_, handle, 0x0E); return; }
    if (resp || desc) {
      Ev* e = newEv(EV_WRITTEN, addr_);
      if (e) { e->handle = handle; post(e); }
    }
  }
  void notify() {
    Conn* c = connOf(addr_);
    if (!c || !c->c->isConnected()) { postError(addr_, handle, 0x16); return; }
    NimBLERemoteCharacteristic* ch = charOf(c->c, handle);
    if (!ch) { postError(addr_, handle, 0x0A); return; }
    // NimBLE delivers a notification only to a characteristic it has a callback for: subscribe() sets it (and
    // writes the CCCD; Home Assistant writes it once more itself on a remote-caching connection - the same value)
    const uint64_t a = addr_;
    bool ok = on ? ch->subscribe(ch->canNotify(),
                                 [a](NimBLERemoteCharacteristic* c, uint8_t* d, size_t l, bool) { onNotify(a, c, d, l); },
                                 true)
                 : ch->unsubscribe(true);
    if (!ok) { postError(addr_, handle, 0x0E); return; }
    Ev* e = newEv(EV_NOTIFY_SET, addr_);
    if (e) { e->handle = handle; post(e); }
  }

  Kind k_;
  uint64_t addr_;
  uint8_t* data_ = nullptr;
  size_t len_ = 0;
};

// ---- the module ------------------------------------------------------------------------------------------------------
struct Settings {
  uint16_t port;
  uint8_t slots;
  bool active;
  char password[33];
};

class Proxy : public Module, public bleproxy::Backend, public blescan::Listener {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Bluetooth proxy"; }
  const char* version() const override { return "1.0.3"; }
  const char* icon() const override { return "bluetooth"; }
  const char* description() const override {
    return "The gateway as a Bluetooth proxy for Home Assistant (ESPHome API, port 6053): Home Assistant sees what "
           "the gateway hears and connects to Bluetooth devices through it.";
  }

  void begin() override {
    set_ = Settings{DEFAULT_PORT, 1, true, {0}};
    Preferences p;
    if (p.begin("m_bleproxy", true)) {
      set_.port = p.getUShort("port", DEFAULT_PORT);
      set_.slots = p.getUChar("slots", 1);
      set_.active = p.getBool("active", true);
      p.getString("pw", set_.password, sizeof set_.password);
      p.end();
    }
    if (set_.slots < 1 || set_.slots > bleproxy::Server::MAX_SLOTS) set_.slots = 1;
    if (set_.port < 1024) set_.port = DEFAULT_PORT;
    instance_ = this;
    net::setMdnsExtra(&Proxy::mdnsExtra);
  }

  bool start() override {
    if (!g_ev) g_ev = xQueueCreate(32, sizeof(Ev*));
    if (!g_adv) g_adv = xQueueCreate(48, sizeof(bleadv::Advert));
    if (!g_ev || !g_adv) return false;
    run_ = true;
#if GW_C5_PSRAM_STACKS
    // (1.7.4, C5) its stack in PSRAM. The task does not delete itself: it parks when it ends and is
    // deleted from here or from loop() - the way ESP-IDF wants a task made with xTaskCreateWithCaps gone.
    reap(true);
    for (int i = 0; ended_ && i < 100; i++) vTaskDelay(pdMS_TO_TICKS(10));   // loop() is deleting it just now
    if (!task_ && !ended_) {
      TaskHandle_t h = nullptr;
      if (havePsram() && xTaskCreateWithCaps(taskMain, "gw_bproxy", 6144, this, 3, &h, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
        capsTask_ = h;
        if (!ended_) task_ = h;
      } else if (xTaskCreate(taskMain, "gw_bproxy", 6144, this, 3, &task_) == pdPASS) {
      } else {
        task_ = nullptr;
        run_ = false;
        LOGE(MOD, "no memory for its task");
        return false;
      }
    }
#else
    if (!task_ && xTaskCreate(taskMain, "gw_bproxy", 6144, this, 3, &task_) != pdPASS) {
      task_ = nullptr;
      run_ = false;
      LOGE(MOD, "no memory for its task");
      return false;
    }
#endif
    net::restartMdns();
    return true;
  }

  bool stop() override {
    run_ = false;                    // the task closes its sockets, lets go of the scan and the connections, and ends
    blescan::unsubscribe(this);
    blescan::setActive(false);
    net::restartMdns();
    return true;
  }

  // a blescan listener: the BLE task, with the gateway lock
  void onAdvert(const bleadv::Advert& a, uint32_t) override {
    uint64_t addr = bleproxy::macToAddr(a.mac);
    g_seen[g_seenNext] = SeenType{addr, a.addrType};
    g_seenNext = (g_seenNext + 1) % (sizeof g_seen / sizeof g_seen[0]);
    if (!subscribed_ || !g_adv) return;
    if (xQueueSend(g_adv, &a, 0) != pdTRUE) advDropped_ = advDropped_ + 1;
  }

  // ---- Backend: the proxy's task ----
  void scan(bool on, bool active) override {
    Guard g;
    subscribed_ = on;
    if (on) {
      blescan::subscribe(this, 1, 1);   // all the time
      blescan::setActive(active && set_.active);
    } else {
      blescan::unsubscribe(this);
      blescan::setActive(false);
    }
  }
  void connect(uint64_t addr, int addrType) override {
    Op* o = new Op(Op::CONNECT, addr);
    o->type = addrType;
    o->slots = set_.slots;
    submit(o);
  }
  void disconnect(uint64_t addr) override { submit(new Op(Op::DISCONNECT, addr)); }
  void services(uint64_t addr) override { submit(new Op(Op::SERVICES, addr)); }
  void read(uint64_t addr, uint16_t h, bool desc) override {
    Op* o = new Op(Op::READ, addr);
    o->handle = h;
    o->desc = desc;
    submit(o);
  }
  void write(uint64_t addr, uint16_t h, bool desc, bool resp, const uint8_t* d, size_t n) override {
    Op* o = new Op(Op::WRITE, addr);
    o->handle = h;
    o->desc = desc;
    o->resp = resp;
    if (!o->setData(d, n)) { delete o; postError(addr, h, -3); return; }
    submit(o);
  }
  void notify(uint64_t addr, uint16_t h, bool on) override {
    Op* o = new Op(Op::NOTIFY, addr);
    o->handle = h;
    o->on = on;
    submit(o);
  }
  void clientGone() override { submit(new Op(Op::DROP_ALL, 0)); }

  // ---- entities: none of its own (Home Assistant sees the proxy as an ESPHome device) ----
  void describe(JsonArray) override {}
  void state(JsonObject) override {}
  bool stateOf(const char*, JsonObject) override { return false; }
  CommandResult command(const char*, const char*, JsonObjectConst) override {
    return CommandResult::fail(404, "the Bluetooth proxy has no entities");
  }

  void overview(JsonObject out) override {
    char t[160];
    if (!enabled()) snprintf(t, sizeof t, "Off");
    else if (listenErr_[0]) snprintf(t, sizeof t, "%s", listenErr_);
    else if (client_[0])
      snprintf(t, sizeof t, "Home Assistant at %s%s; %lu advertisements passed on, %u connection%s open", client_,
               subscribed_ ? (set_.active ? " (active scan)" : " (passive scan)") : "", (unsigned long)advSent_,
               (unsigned)conns_, conns_ == 1 ? "" : "s");
    else snprintf(t, sizeof t, "Waiting for Home Assistant on port %u (ESPHome)", (unsigned)set_.port);
    out["text"] = t;
    out["level"] = listenErr_[0] ? "warn" : "ok";
    out["client"] = client_[0] ? client_ : nullptr;
    out["port"] = set_.port;
    out["adverts"] = advSent_;
    out["connections"] = conns_;
    out["clients_total"] = clients_;
    out["dropped"] = advDropped_ + g_dropped;
  }

  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    JsonObject p = f.add<JsonObject>();
    p["key"] = "port"; p["label"] = "Port"; p["type"] = "number"; p["min"] = 1024; p["max"] = 65535;
    p["help"] = "The ESPHome API's port; Home Assistant looks for 6053.";
    JsonObject sl = f.add<JsonObject>();
    sl["key"] = "slots"; sl["label"] = "Connections"; sl["type"] = "number"; sl["min"] = 1;
    sl["max"] = (int)bleproxy::Server::MAX_SLOTS;
    sl["help"] = "How many Bluetooth connections Home Assistant may hold through the gateway at once. Each takes "
                 "internal RAM; one is enough to set up a lock.";
    JsonObject a = f.add<JsonObject>();
    a["key"] = "active"; a["label"] = "Active scan"; a["type"] = "bool";
    a["help"] = "Ask every device for its scan response while Home Assistant listens - its name, and a protocol-4 "
                "Tuya device's identity. Off: passive, as the gateway's own sensors scan.";
    JsonObject pw = f.add<JsonObject>();
    pw["key"] = "password"; pw["label"] = "API password"; pw["type"] = "password"; pw["max"] = 32;
    pw["help"] = "Optional: Home Assistant asks for it when it adds the gateway. Sent unencrypted on the LAN (the "
                 "ESPHome API's plain mode). Leave empty to keep it, \"-\" to remove it.";
  }
  void settingsGet(JsonObject v) override {
    v["port"] = set_.port;
    v["slots"] = set_.slots;
    v["active"] = set_.active;
    v["password"] = set_.password[0] ? "set" : "";
  }
  bool settingsSet(JsonObjectConst in, String& err) override {
    Settings s = set_;
    JsonVariantConst v = in["port"];
    if (!v.isNull()) {
      int x = v.as<int>();
      if (!v.is<int>() || x < 1024 || x > 65535) { err = "port: 1024-65535"; return false; }
      s.port = (uint16_t)x;
    }
    v = in["slots"];
    if (!v.isNull()) {
      int x = v.as<int>();
      if (!v.is<int>() || x < 1 || x > (int)bleproxy::Server::MAX_SLOTS) { err = "connections: 1-3"; return false; }
      s.slots = (uint8_t)x;
    }
    v = in["active"];
    if (!v.isNull()) {
      if (!v.is<bool>()) { err = "active scan: true or false"; return false; }
      s.active = v.as<bool>();
    }
    v = in["password"];
    if (!v.isNull()) {
      const char* pw = v.as<const char*>();
      if (!pw) { err = "password: text"; return false; }
      if (strcmp(pw, "-") == 0) s.password[0] = 0;
      else if (*pw && strcmp(pw, "set") != 0) {
        if (strlen(pw) > 32 || !isCleanText(pw, 32)) { err = "password: up to 32 characters"; return false; }
        copyStr(s.password, sizeof s.password, pw);
      }
    }
    bool restart = s.port != set_.port || strcmp(s.password, set_.password) != 0;
    set_ = s;
    Preferences p;
    if (p.begin("m_bleproxy", false)) {
      p.putUShort("port", set_.port);
      p.putUChar("slots", set_.slots);
      p.putBool("active", set_.active);
      p.putString("pw", set_.password);
      p.end();
    }
    if (subscribed_) blescan::setActive(set_.active);
    if (restart) reopen_ = true;     // the task opens the port again (and lets the client go)
    net::restartMdns();
    return true;
  }

 private:
  static void mdnsExtra() {
    Proxy* self = instance_;
    if (!self || !self->enabled()) return;
    MDNS.addService("esphomelib", "tcp", self->set_.port);
    MDNS.addServiceTxt("esphomelib", "tcp", "mac", gatewayId());
    MDNS.addServiceTxt("esphomelib", "tcp", "version", "2025.12.0");
    MDNS.addServiceTxt("esphomelib", "tcp", "platform", "ESP32");
    MDNS.addServiceTxt("esphomelib", "tcp", "network", net::activeName());
    MDNS.addServiceTxt("esphomelib", "tcp", "friendly_name", (const char*)config::net().name);
    MDNS.addServiceTxt("esphomelib", "tcp", "project_name", "zigmon.gateway");
    MDNS.addServiceTxt("esphomelib", "tcp", "project_version", GW_FW_VERSION);
  }

  void submit(Op* o) {
    if (!ble::submit(o)) {}   // the core calls dropped(): its error goes back to Home Assistant
  }

  static void taskMain(void* arg) {
    Proxy* me = static_cast<Proxy*>(arg);
#if GW_C5_PSRAM_STACKS
    me->runTask();
    if (me->capsTask_ == xTaskGetCurrentTaskHandle()) {   // read after the run: start() set it by then                       // parked: reap() deletes it with its PSRAM stack
      me->ended_ = true;
      for (;;) vTaskSuspend(nullptr);
    }
#else
    me->runTask();
#endif
    vTaskDelete(nullptr);
  }
#if GW_C5_PSRAM_STACKS
  void loop() override { if (ended_) reap(false); }   // switched off: its parked task and PSRAM stack go
  // Deletes the ended task made with xTaskCreateWithCaps. `wait`: a start() right after a stop() waits
  // (up to a second) for the task to finish closing its sockets. Single-core: it is not running now.
  // start() (with the gateway lock) and loop() (without it) may both get here: the one that takes the
  // handle deletes the task, the other finds none.
  void reap(bool wait) {
    for (int i = 0; wait && capsTask_ && !ended_ && !task_ && i < 100; i++) vTaskDelay(pdMS_TO_TICKS(10));
    if (!ended_) return;
    TaskHandle_t h = __atomic_exchange_n(&capsTask_, (TaskHandle_t) nullptr, __ATOMIC_ACQ_REL);
    if (!h) return;
    vTaskDeleteWithCaps(h);
    ended_ = false;
  }
#endif

  int listenOn(uint16_t port) {
    int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) return -1;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (sockaddr*)&a, sizeof a) < 0 || listen(s, 1) < 0) {
      close(s);
      return -1;
    }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    return s;
  }

  void runTask() {
    char mac[18], bt[18];
    const char* id = gatewayId();
    snprintf(mac, sizeof mac, "%.2s:%.2s:%.2s:%.2s:%.2s:%.2s", id, id + 2, id + 4, id + 6, id + 8, id + 10);
    for (char* p = mac; *p; p++) *p = (char)toupper((unsigned char)*p);
    // the ESP32's Bluetooth address is its base MAC + 2
    uint8_t m[6];
    for (int i = 0; i < 6; i++) {
      char b[3] = {id[2 * i], id[2 * i + 1], 0};
      m[i] = (uint8_t)strtoul(b, nullptr, 16);
    }
    m[5] = (uint8_t)(m[5] + 2);
    snprintf(bt, sizeof bt, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
    char model[48];
    snprintf(model, sizeof model, "ZIGMon Gateway");
    int ls = -1, cs = -1;
    bleproxy::Server* srv = nullptr;
    uint32_t lastFlush = 0, lastCheck = 0, lastTry = 0;
    while (run_) {
      if (reopen_) {
        reopen_ = false;
        if (cs >= 0) { close(cs); cs = -1; }
        if (ls >= 0) { close(ls); ls = -1; }
      }
      uint32_t now = (uint32_t)millis();
      if (ls < 0 && now - lastTry > 5000) {
        lastTry = now;
        ls = listenOn(set_.port);
        if (ls < 0) snprintf(listenErr_, sizeof listenErr_, "Port %u is not free", (unsigned)set_.port);
        else { listenErr_[0] = 0; LOGI(MOD, "listening on port %u (ESPHome API)", (unsigned)set_.port); }
      }
      // a client: Home Assistant (a new one takes over)
      if (ls >= 0) {
        sockaddr_in a = {};
        socklen_t al = sizeof a;
        int s = accept(ls, (sockaddr*)&a, &al);
        if (s >= 0) {
          if (cs >= 0) { close(cs); endClient(srv); srv = nullptr; }
          cs = s;
          fcntl(cs, F_SETFL, fcntl(cs, F_GETFL, 0) | O_NONBLOCK);
          int one = 1;
          setsockopt(cs, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
          const uint8_t* ip = (const uint8_t*)&a.sin_addr.s_addr;
          snprintf(client_, sizeof client_, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
          clients_ = clients_ + 1;
          bleproxy::Info info = {config::net().hostname, config::net().name, mac, bt, model, GW_FW_VERSION,
                                 set_.password, set_.slots};
          srv = new bleproxy::Server(this, info);
          srv->setActiveMode(set_.active);
          LOGI(MOD, "Home Assistant connected from %s", client_);
        }
      }
      if (cs >= 0 && srv) {
        uint8_t b[512];
        int k = recv(cs, b, sizeof b, 0);
        bool gone = k == 0 || (k < 0 && errno != EWOULDBLOCK && errno != EAGAIN);
        if (k > 0 && !srv->feed(b, (size_t)k)) gone = !srv->out().size();
        // the radio's results
        Ev* e;
        while (xQueueReceive(g_ev, &e, 0) == pdTRUE) {
          handleEv(srv, e);
          freeEv(e);
        }
        bleadv::Advert ad;
        while (xQueueReceive(g_adv, &ad, 0) == pdTRUE) {
          srv->advert(ad.mac, ad.addrType, ad.rssi, ad.data, ad.len);
          advSent_ = advSent_ + 1;
        }
        if (now - lastFlush >= 100) { lastFlush = now; srv->flushAdverts(); }
        if (conns_ && now - lastCheck >= 2000) { lastCheck = now; submit(new Op(Op::CHECK, 0)); }
        // what to send
        while (srv->out().size()) {
          int w = send(cs, srv->out().data(), srv->out().size(), 0);
          if (w > 0) { srv->out().drop((size_t)w); continue; }
          if (w < 0 && (errno == EWOULDBLOCK || errno == EAGAIN)) break;
          gone = true;
          break;
        }
        if (srv->out().size() > 64 * 1024) { gone = true; LOGW(MOD, "Home Assistant does not read: let go"); }
        if (gone || (srv->closing() && !srv->out().size())) {
          close(cs);
          cs = -1;
          endClient(srv);
          srv = nullptr;
        }
      } else {
        Ev* e;
        while (xQueueReceive(g_ev, &e, 0) == pdTRUE) freeEv(e);
        bleadv::Advert ad;
        while (xQueueReceive(g_adv, &ad, 0) == pdTRUE) {}
      }
      vTaskDelay(pdMS_TO_TICKS(cs >= 0 ? 10 : 50));
    }
    if (cs >= 0) close(cs);
    if (ls >= 0) close(ls);
    endClient(srv);
    task_ = nullptr;
  }

  void endClient(bleproxy::Server* srv) {
    if (!srv) return;
    LOGI(MOD, "Home Assistant (%s) went away", client_);
    if (subscribed_) scan(false, false);
    clientGone();
    delete srv;
    client_[0] = 0;
    conns_ = 0;
  }

  void handleEv(bleproxy::Server* srv, Ev* e) {
    switch (e->kind) {
      case EV_CONNECTED:
        srv->onConnected(e->addr, e->ok, e->mtu, e->err);
        conns_ = srv->used();
        break;
      case EV_DISCONNECTED:
        srv->onDisconnected(e->addr, e->err);
        conns_ = srv->used();
        break;
      case EV_SERVICES:
        srv->servicesBegin(e->addr);
        for (size_t i = 0; i < e->nAttrs; i++) {
          const Attr& a = e->attrs[i];
          if (a.kind == 0) srv->service(a.uuid, a.handle);
          else if (a.kind == 1) srv->characteristic(a.uuid, a.handle, a.props);
          else srv->descriptor(a.uuid, a.handle);
        }
        srv->servicesDone(e->addr);
        break;
      case EV_READ: srv->onRead(e->addr, e->handle, e->data, e->len); break;
      case EV_WRITTEN: srv->onWritten(e->addr, e->handle); break;
      case EV_NOTIFY_SET: srv->onNotifySet(e->addr, e->handle); break;
      case EV_NOTIFY: srv->onNotifyData(e->addr, e->handle, e->data, e->len); break;
      case EV_ERROR: srv->onError(e->addr, e->handle, e->err); break;
    }
  }

  Settings set_ = {};
  TaskHandle_t task_ = nullptr;
#if GW_C5_PSRAM_STACKS
  TaskHandle_t capsTask_ = nullptr;      // (1.7.4, C5) the task made with its stack in PSRAM, until reap()
  volatile bool ended_ = false;          // its runTask() returned: it is parked
#endif
  volatile bool run_ = false, reopen_ = false, subscribed_ = false;
  char client_[16] = {0};
  char listenErr_[48] = {0};
  volatile uint32_t advSent_ = 0, advDropped_ = 0, clients_ = 0;
  volatile uint8_t conns_ = 0;
  static Proxy* instance_;
};

Proxy* Proxy::instance_ = nullptr;

}  // namespace

Module* bleproxyModule() {
  static Proxy p;
  return &p;
}

}  // namespace gw

#endif  // GW_WITH_BLEGATT
