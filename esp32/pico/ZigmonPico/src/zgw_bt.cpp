// (Pico) zgw_bt.h on BTstack.
//
// BTstack runs in the CYW43 driver's context; its events come to hci_handler()/att_handler() there. They only copy what
// they get into small queues (a critical section) for the gateway's tasks, which wait in short sleeps. Our calls into
// BTstack take the BluetoothLock.
#include "zgw_bt.h"

#include <Arduino.h>
#include <BluetoothLock.h>
#include <btstack.h>
#include <string.h>

#include <deque>
#include <vector>

#include "zgw_thread.h"
#include <queue.h>

void gwPicoBtClassicInit();   // pico_bluedroid.cpp
// the GATT server's events (nimble_btstack.cpp), handed over on a task of their own
void gwPicoServerConnected(uint16_t h, const uint8_t peer[6], uint8_t type);
void gwPicoServerDisconnected(uint16_t h);
void gwPicoServerEncrypted(uint16_t h, bool enc, const uint8_t peer[6], uint8_t type);

namespace zbt {
namespace {

volatile bool g_started = false, g_working = false;
btstack_packet_callback_registration_t g_hciReg;

AdvCb g_advCb = nullptr;
void* g_advCtx = nullptr;
volatile bool g_scanning = false, g_active = false;
volatile uint32_t g_adv = 0;

// the last connectable advertisement per address, for its scan response (active scans)
struct Last {
  uint8_t mac[6];
  uint8_t type;
  uint8_t len;
  uint8_t data[31];
};
Last g_last[8];
uint8_t g_lastNext = 0;

struct Conn {
  bool used;
  hci_con_handle_t h;
  bool up;
  std::deque<std::vector<uint8_t>>* rx;
  uint16_t mtu;
};
Conn g_conn[4];

// a connection being made
volatile bool g_connecting = false;
volatile int g_connResult = 0;   // 0 pending, 1 up, -1 failed
volatile hci_con_handle_t g_connHandle = HCI_CON_HANDLE_INVALID;
uint8_t g_connMac[6];
zstd::mutex g_connMx;   // one connection attempt at a time

// a host's link (the peripheral role: the Bluetooth remote module's GATT server), for its events
struct SrvEv {
  uint8_t kind;   // 0 connected, 1 gone, 2 encryption changed
  uint16_t h;
  uint8_t peer[6];
  uint8_t type;
  bool enc;
};
QueueHandle_t g_srvq = nullptr;
struct Peer {
  uint16_t h;
  uint8_t mac[6];
  uint8_t type;
};
Peer g_peers[4] = {{0xFFFF, {0}, 0}, {0xFFFF, {0}, 0}, {0xFFFF, {0}, 0}, {0xFFFF, {0}, 0}};
btstack_packet_callback_registration_t g_smReg;
void srvPost(const SrvEv& e) { if (g_srvq) xQueueSend(g_srvq, &e, 0); }
void srvTask() {
  SrvEv e;
  for (;;) {
    if (xQueueReceive(g_srvq, &e, portMAX_DELAY) != pdTRUE) continue;
    if (e.kind == 0) gwPicoServerConnected(e.h, e.peer, e.type);
    else if (e.kind == 1) gwPicoServerDisconnected(e.h);
    else gwPicoServerEncrypted(e.h, e.enc, e.peer, e.type);
  }
}
void smHandler(uint8_t type, uint16_t, uint8_t* packet, uint16_t) {
  if (type != HCI_EVENT_PACKET) return;
  switch (hci_event_packet_get_type(packet)) {
    case SM_EVENT_JUST_WORKS_REQUEST: sm_just_works_confirm(sm_event_just_works_request_get_handle(packet)); break;
    case SM_EVENT_NUMERIC_COMPARISON_REQUEST: sm_numeric_comparison_confirm(sm_event_numeric_comparison_request_get_handle(packet)); break;
    default: break;
  }
}

inline void lk() { taskENTER_CRITICAL(); }
inline void ulk() { taskEXIT_CRITICAL(); }

Conn* byHandle(hci_con_handle_t h) {
  for (auto& c : g_conn)
    if (c.used && c.h == h) return &c;
  return nullptr;
}

void deliver(const uint8_t mac[6], uint8_t type, int rssi, const uint8_t* d, size_t n) {
  g_adv = g_adv + 1;
  if (g_advCb) g_advCb(mac, type, rssi, d, n, g_advCtx);
}

void onAdvReport(uint8_t* packet) {
  bd_addr_t a;
  gap_event_advertising_report_get_address(packet, a);   // printed order
  uint8_t evt = gap_event_advertising_report_get_advertising_event_type(packet);
  uint8_t type = gap_event_advertising_report_get_address_type(packet) & 1;
  int rssi = (int8_t)gap_event_advertising_report_get_rssi(packet);
  uint8_t len = gap_event_advertising_report_get_data_length(packet);
  const uint8_t* data = gap_event_advertising_report_get_data(packet);
  if (len > 31) len = 31;
  if (evt == 4) {   // SCAN_RSP: after the advertisement it answers
    for (auto& l : g_last) {
      if (l.len && !memcmp(l.mac, a, 6)) {
        uint8_t both[62];
        memcpy(both, l.data, l.len);
        memcpy(both + l.len, data, len);
        deliver(a, l.type, rssi, both, (size_t)l.len + len);
        l.len = 0;
        return;
      }
    }
    deliver(a, type, rssi, data, len);
    return;
  }
  if (g_active && (evt == 0 || evt == 2)) {   // scannable: kept for its scan response
    Last& l = g_last[g_lastNext];
    g_lastNext = (uint8_t)((g_lastNext + 1) % 8);
    memcpy(l.mac, a, 6);
    l.type = type;
    l.len = len;
    memcpy(l.data, data, len);
  }
  deliver(a, type, rssi, data, len);
}

void hciHandler(uint8_t packet_type, uint16_t channel, uint8_t* packet, uint16_t size) {
  (void)channel;
  (void)size;
  if (packet_type != HCI_EVENT_PACKET) return;
  switch (hci_event_packet_get_type(packet)) {
    case BTSTACK_EVENT_STATE:
      g_working = btstack_event_state_get_state(packet) == HCI_STATE_WORKING;
      break;
    case GAP_EVENT_ADVERTISING_REPORT:
      onAdvReport(packet);
      break;
    case HCI_EVENT_LE_META: {
      uint8_t sub = hci_event_le_meta_get_subevent_code(packet);
      if (sub == HCI_SUBEVENT_LE_CONNECTION_COMPLETE || sub == HCI_SUBEVENT_LE_ENHANCED_CONNECTION_COMPLETE_V1 ||
          sub == HCI_SUBEVENT_LE_ENHANCED_CONNECTION_COMPLETE_V2) {
        uint8_t status;
        hci_con_handle_t h;
        if (sub == HCI_SUBEVENT_LE_CONNECTION_COMPLETE) {
          status = hci_subevent_le_connection_complete_get_status(packet);
          h = hci_subevent_le_connection_complete_get_connection_handle(packet);
        } else if (sub == HCI_SUBEVENT_LE_ENHANCED_CONNECTION_COMPLETE_V1) {
          status = hci_subevent_le_enhanced_connection_complete_v1_get_status(packet);
          h = hci_subevent_le_enhanced_connection_complete_v1_get_connection_handle(packet);
        } else {
          status = hci_subevent_le_enhanced_connection_complete_v2_get_status(packet);
          h = hci_subevent_le_enhanced_connection_complete_v2_get_connection_handle(packet);
        }
        uint8_t role = sub == HCI_SUBEVENT_LE_CONNECTION_COMPLETE ? hci_subevent_le_connection_complete_get_role(packet)
                       : sub == HCI_SUBEVENT_LE_ENHANCED_CONNECTION_COMPLETE_V1 ? hci_subevent_le_enhanced_connection_complete_v1_get_role(packet)
                       : hci_subevent_le_enhanced_connection_complete_v2_get_role(packet);
        if (role == HCI_ROLE_SLAVE) {   // a host connected to our GATT server (we advertised)
          if (status == 0) {
            SrvEv e{0, h, {0}, 0, false};
            if (sub == HCI_SUBEVENT_LE_CONNECTION_COMPLETE) {
              hci_subevent_le_connection_complete_get_peer_address(packet, e.peer);
              e.type = hci_subevent_le_connection_complete_get_peer_address_type(packet) & 1;
            } else if (sub == HCI_SUBEVENT_LE_ENHANCED_CONNECTION_COMPLETE_V1) {
              hci_subevent_le_enhanced_connection_complete_v1_get_peer_addresss(packet, e.peer);
              e.type = hci_subevent_le_enhanced_connection_complete_v1_get_peer_address_type(packet) & 1;
            } else {
              hci_subevent_le_enhanced_connection_complete_v2_get_peer_addresss(packet, e.peer);
              e.type = hci_subevent_le_enhanced_connection_complete_v2_get_peer_address_type(packet) & 1;
            }
            for (auto& p : g_peers)
              if (p.h == 0xFFFF) { p.h = h; memcpy(p.mac, e.peer, 6); p.type = e.type; break; }
            srvPost(e);
          }
          break;
        }
        if (g_connecting) {
          g_connHandle = h;
          g_connResult = status == 0 ? 1 : -1;
        }
      }
      break;
    }
    case HCI_EVENT_DISCONNECTION_COMPLETE: {
      hci_con_handle_t h = hci_event_disconnection_complete_get_connection_handle(packet);
      for (auto& p : g_peers)
        if (p.h == h) {
          p.h = 0xFFFF;
          srvPost(SrvEv{1, h, {0}, 0, false});
        }
      lk();
      Conn* c = byHandle(h);
      if (c) c->up = false;
      ulk();
      break;
    }
    case HCI_EVENT_ENCRYPTION_CHANGE: {
      hci_con_handle_t h = hci_event_encryption_change_get_connection_handle(packet);
      for (auto& p : g_peers)
        if (p.h == h) {
          SrvEv e{2, h, {0}, p.type, hci_event_encryption_change_get_status(packet) == 0 &&
                                       hci_event_encryption_change_get_encryption_enabled(packet) != 0};
          memcpy(e.peer, p.mac, 6);
          srvPost(e);
        }
      break;
    }
    default:
      break;
  }
}

// ATT PDUs for the client role (responses, notifications, indications) from att_dispatch
void attHandler(uint8_t packet_type, uint16_t handle, uint8_t* packet, uint16_t size) {
  if (packet_type != ATT_DATA_PACKET || !size) return;
  lk();
  Conn* c = byHandle(handle);
  bool keep = c && c->up && c->rx && c->rx->size() < 16;
  ulk();
  if (!keep) return;
  std::vector<uint8_t> v(packet, packet + size);   // (allocation outside the critical section)
  lk();
  c = byHandle(handle);
  if (c && c->rx) c->rx->push_back(std::move(v));
  ulk();
}

}  // namespace

bool begin() {
  static zstd::mutex once;
  std::lock_guard<zstd::mutex> g(once);
  if (!g_started) {
    g_started = true;
    // Classic and LE in one stack: the A2DP source (pico_bluedroid.cpp: L2CAP, the security manager, A2DP, AVRCP,
    // SDP, then the controller powered on), and our ATT client and events beside it
    gwPicoBtClassicInit();
    BluetoothLock b;
    sm_set_io_capabilities(IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    sm_set_authentication_requirements(0);
    att_dispatch_register_client(attHandler);
    g_hciReg.callback = hciHandler;
    hci_add_event_handler(&g_hciReg);
    g_smReg.callback = smHandler;   // pairing as a peripheral: "just works" confirmed
    sm_add_event_handler(&g_smReg);
    g_srvq = xQueueCreate(8, sizeof(SrvEv));
    zstd::thread(srvTask, 3072, "gattsrv", 3).detach();
  }
  for (int i = 0; i < 250 && !g_working; i++) delay(20);
  return g_working;
}
bool up() { return g_working; }

const char* stateText() { return !g_started ? "off" : g_working ? "on" : "starting"; }

void setAdvCallback(AdvCb cb, void* ctx) {
  lk();
  g_advCb = cb;
  g_advCtx = ctx;
  ulk();
}

bool startScan(bool active, uint16_t intervalMs, uint16_t windowMs) {
  if (!begin()) return false;
  if (!intervalMs) intervalMs = 100;
  if (!windowMs || windowMs > intervalMs) windowMs = intervalMs;
  BluetoothLock b;
  if (g_scanning) gap_stop_scan();
  g_active = active;
  // BTstack's units are 0.625 ms
  gap_set_scan_params(active ? 1 : 0, (uint16_t)(intervalMs * 8u / 5u), (uint16_t)(windowMs * 8u / 5u), 0);
  gap_start_scan();
  g_scanning = true;
  return true;
}
void stopScan() {
  if (!g_started) return;
  BluetoothLock b;
  if (g_scanning) gap_stop_scan();
  g_scanning = false;
}
bool scanning() { return g_scanning; }
uint32_t advCount() { return g_adv; }

int connectLe(const uint8_t mac[6], uint8_t type, int timeoutMs, std::string* why) {
  if (!begin()) {
    *why = "Bluetooth is not up";
    return -1;
  }
  std::lock_guard<zstd::mutex> one(g_connMx);
  Conn* slot = nullptr;
  lk();
  for (auto& c : g_conn)
    if (!c.used) { slot = &c; break; }
  ulk();
  if (!slot) {
    *why = "too many connections";
    return -1;
  }
  bool wasScanning = g_scanning;
  {
    BluetoothLock b;
    if (wasScanning) gap_stop_scan();   // the CYW43439 connects more reliably without a scan running
    g_connResult = 0;
    g_connHandle = HCI_CON_HANDLE_INVALID;
    g_connecting = true;
    memcpy(g_connMac, mac, 6);
    bd_addr_t a;
    memcpy(a, mac, 6);
    uint8_t st = gap_connect(a, type ? BD_ADDR_TYPE_LE_RANDOM : BD_ADDR_TYPE_LE_PUBLIC);
    if (st) {
      g_connecting = false;
      if (wasScanning) gap_start_scan();
      *why = "the controller refused to connect";
      return -1;
    }
  }
  uint32_t t0 = millis();
  while (g_connResult == 0 && (int)(millis() - t0) < timeoutMs) delay(10);
  int res = g_connResult;
  hci_con_handle_t h = g_connHandle;
  {
    BluetoothLock b;
    g_connecting = false;
    if (res == 0) gap_connect_cancel();
    if (wasScanning) gap_start_scan();
  }
  if (res != 1) {
    *why = res == 0 ? "timed out" : "the connection failed";
    return -1;
  }
  lk();
  slot->used = true;
  slot->h = h;
  slot->up = true;
  slot->mtu = 23;
  ulk();
  slot->rx = new std::deque<std::vector<uint8_t>>();
  return (int)h;
}

void disconnect(int handle) {
  lk();
  Conn* c = byHandle((hci_con_handle_t)handle);
  bool up = c && c->up;
  ulk();
  if (up) {
    BluetoothLock b;
    gap_disconnect((hci_con_handle_t)handle);
  }
  if (c) {
    for (int i = 0; i < 100 && c->up; i++) delay(10);
    lk();
    auto* q = c->rx;
    c->rx = nullptr;
    c->used = false;
    c->up = false;
    ulk();
    delete q;
  }
}

bool connected(int handle) {
  lk();
  Conn* c = byHandle((hci_con_handle_t)handle);
  bool up = c && c->up;
  ulk();
  return up;
}

int attSend(int handle, const uint8_t* pdu, size_t n) {
  uint32_t t0 = millis();
  for (;;) {
    if (!connected(handle)) return -1;
    {
      BluetoothLock b;
      if (l2cap_can_send_fixed_channel_packet_now((hci_con_handle_t)handle, L2CAP_CID_ATTRIBUTE_PROTOCOL)) {
        uint8_t st = l2cap_send_connectionless((hci_con_handle_t)handle, L2CAP_CID_ATTRIBUTE_PROTOCOL, (uint8_t*)pdu, (uint16_t)n);
        return st == 0 ? (int)n : -1;
      }
    }
    if (millis() - t0 > 3000) return -1;
    delay(5);
  }
}

int attRecv(int handle, uint8_t* buf, size_t cap, int timeoutMs) {
  uint32_t t0 = millis();
  for (;;) {
    lk();
    Conn* c = byHandle((hci_con_handle_t)handle);
    if (!c || !c->rx) {
      ulk();
      return 0;
    }
    if (!c->rx->empty()) {
      std::vector<uint8_t> v = std::move(c->rx->front());
      c->rx->pop_front();
      ulk();
      size_t n = v.size() < cap ? v.size() : cap;
      memcpy(buf, v.data(), n);
      return (int)n;
    }
    bool up = c->up;
    ulk();
    if (!up) return 0;
    if (timeoutMs >= 0 && (int)(millis() - t0) >= timeoutMs) return -1;
    delay(3);
  }
}

void attMtu(int handle, uint16_t mtu) {
  BluetoothLock b;
  att_dispatch_client_mtu_exchanged((hci_con_handle_t)handle, mtu);
  lk();
  Conn* c = byHandle((hci_con_handle_t)handle);
  if (c) c->mtu = mtu;
  ulk();
}

void advertise(const uint8_t* data, uint8_t len, uint16_t minUnits, uint16_t maxUnits, bool on, uint8_t advType) {
  static uint8_t keep[31];   // BTstack keeps the pointer: the data must stay
  BluetoothLock b;
  if (!on) {
    gap_advertisements_enable(0);
    return;
  }
  if (len > 31) len = 31;
  memcpy(keep, data, len);
  bd_addr_t none = {0};
  gap_advertisements_enable(0);
  gap_advertisements_set_params(minUnits, maxUnits, advType, 0, none, 0x07, 0);   // 0 ADV_IND, 3 ADV_NONCONN_IND
  gap_advertisements_set_data(len, keep);
  gap_advertisements_enable(1);
}

int rssi(int handle) {
  (void)handle;
  return 0;   // (BTstack reports it only as an event after gap_read_rssi: the scan's RSSI stands)
}

}  // namespace zbt
