// (Pico) ESP-IDF's Bluedroid calls the audio module makes (GW_WITH_BT_CLASSIC: esp_bt_gap_*, esp_a2d_*, esp_avrc_*),
// on BTstack, so mod_audio.cpp runs on the Pico 2 W exactly as on the M5Stack Core2: a speaker found by name, paired,
// forgotten, connected now or by itself, ZIGMon's sounds streamed to it.
//
// - The A2DP source is arduino-pico's A2DPSource (BTstack's A2DP/AVDTP, its SBC encoder, AVRCP, SDP), started with the
//   rest of Bluetooth (zgw_bt.cpp: one stack, Classic and LE); the module's data callback (esp_a2d_source_register_data_
//   callback: 44.1 kHz stereo s16 on demand) is pumped into it by a task of ours.
// - Discovery is BTstack's inquiry (names from the EIR, else asked one by one), bonds are BTstack's link keys, pairing
//   is Secure Simple Pairing "just works" or the legacy PIN the module answers with.
// - The volume: the speaker's AVRCP absolute volume is not used here - the module then plays at its own digital gain,
//   which follows the gateway's volume live (as on any speaker without absolute volume).
// - No A2DP sink: the module's caps say so (a2dp_sink false), and esp_a2d_sink_init() refuses.
#include <Arduino.h>
#include <A2DPSource.h>
#include <BluetoothLock.h>
#include <btstack.h>

#include <esp32-hal-bt.h>
#include <esp_a2dp_api.h>
#include <esp_a2dp_legacy_api.h>
#include <esp_avrc_api.h>
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <esp_gap_bt_api.h>

#include <string.h>

#include <FreeRTOS.h>
#include <queue.h>

#include "zgw_thread.h"

namespace {

// A2DPSource's sample buffer is private and allocated once, in begin(), for as long as Bluetooth runs. An explicit
// instantiation may name private members: the buffer starts at the smallest size and grows when audio is switched on.
template <int16_t* A2DPSource::*Buf, auto Size, auto Rd, auto Wr>
struct PcmAccess {
  friend bool pcmGrow(A2DPSource* s, size_t samples) {
    BluetoothLock b;   // the stream's timer and write() use the buffer under it
    if ((size_t)(s->*Size) >= samples) return true;
    int16_t* n = (int16_t*)malloc(samples * sizeof(int16_t));
    if (!n) return false;
    int16_t* old = s->*Buf;
    s->*Buf = n;
    s->*Size = samples;
    s->*Rd = 0;
    s->*Wr = 0;
    free(old);
    return true;
  }
};
bool pcmGrow(A2DPSource* s, size_t samples);
template struct PcmAccess<&A2DPSource::_pcmBuffer, &A2DPSource::_pcmBufferSize, &A2DPSource::_pcmReader, &A2DPSource::_pcmWriter>;
constexpr size_t PCM_IDLE = 1024, PCM_AUDIO = 8192;   // samples of 2 bytes: 2 KB and 16 KB

A2DPSource* g_src = nullptr;
volatile bool g_up = false;
esp_bt_gap_cb_t g_gapCb = nullptr;
esp_a2d_cb_t g_a2dCb = nullptr;
esp_avrc_ct_cb_t g_avrcCb = nullptr;
esp_a2d_source_data_cb_t g_dataCb = nullptr;
volatile bool g_srcOn = false, g_linked = false, g_connecting = false;
uint8_t g_peer[6];
btstack_packet_callback_registration_t g_reg;
volatile bool g_inquiry = false;
uint8_t g_pin[16];
uint8_t g_pinLen = 4;

// names heard (inquiry, remote name, pairing): the module keeps its own too, this one fills auth_cmpl.device_name
struct Heard {
  uint8_t mac[6];
  char name[64];
};
Heard g_heard[16];
uint8_t g_heardNext = 0;

const char* heardName(const uint8_t* mac) {
  for (auto& h : g_heard)
    if (!memcmp(h.mac, mac, 6)) return h.name;
  return "";
}
void heard(const uint8_t* mac, const char* name) {
  if (!name || !*name) return;
  for (auto& h : g_heard)
    if (!memcmp(h.mac, mac, 6)) {
      snprintf(h.name, sizeof h.name, "%s", name);
      return;
    }
  Heard& h = g_heard[g_heardNext];
  g_heardNext = (uint8_t)((g_heardNext + 1) % 16);
  memcpy(h.mac, mac, 6);
  snprintf(h.name, sizeof h.name, "%s", name);
}

// The module's callbacks run on a task of their own, as Bluedroid's BTC task runs them: never in BTstack's context,
// which holds the Bluetooth lock while the module may hold its own and call back into Bluetooth (no lock-order trap).
struct Ev {
  uint8_t kind;   // 0 GAP, 1 A2DP
  int event;
  union {
    esp_bt_gap_cb_param_t gap;
    esp_a2d_cb_param_t a2d;
  } p;
  esp_bt_gap_dev_prop_t props[3];
  uint32_t cod;
  int8_t rssi;
  char name[64];
};
QueueHandle_t g_evq = nullptr;
void post(const Ev& e) {
  if (g_evq) xQueueSend(g_evq, &e, 0);
}
void dispatch() {
  static Ev e;
  for (;;) {
    if (xQueueReceive(g_evq, &e, portMAX_DELAY) != pdTRUE) continue;
    if (e.kind == 1) {
      if (g_a2dCb) g_a2dCb((esp_a2d_cb_event_t)e.event, &e.p.a2d);
      continue;
    }
    if (e.event == ESP_BT_GAP_DISC_RES_EVT) {   // its properties point into the event itself
      int n = 0;
      e.props[n++] = {ESP_BT_GAP_DEV_PROP_COD, 4, &e.cod};
      e.props[n++] = {ESP_BT_GAP_DEV_PROP_RSSI, 1, &e.rssi};
      if (e.name[0]) e.props[n++] = {ESP_BT_GAP_DEV_PROP_BDNAME, (int)strlen(e.name), e.name};
      e.p.gap.disc_res.num_prop = n;
      e.p.gap.disc_res.prop = e.props;
    }
    if (g_gapCb) g_gapCb((esp_bt_gap_cb_event_t)e.event, &e.p.gap);
  }
}

void a2dEvent(esp_a2d_cb_event_t ev, esp_a2d_cb_param_t* p) {
  Ev* e = (Ev*)calloc(1, sizeof(Ev));
  if (!e) return;
  e->kind = 1;
  e->event = ev;
  e->p.a2d = *p;
  post(*e);
  free(e);
}

void connState(esp_a2d_connection_state_t st, const uint8_t* mac) {
  esp_a2d_cb_param_t p;
  memset(&p, 0, sizeof p);
  p.conn_stat.state = st;
  if (mac) memcpy(p.conn_stat.remote_bda, mac, 6);
  a2dEvent(ESP_A2D_CONNECTION_STATE_EVT, &p);
}

void onConnect(void*, bool on) {
  if (on) {
    const uint8_t* a = g_src ? g_src->getSinkAddress() : nullptr;
    if (a) memcpy(g_peer, a, 6);
    g_linked = true;
    g_connecting = false;
    connState(ESP_A2D_CONNECTION_STATE_CONNECTED, g_peer);
    esp_a2d_cb_param_t p;
    memset(&p, 0, sizeof p);
    p.audio_stat.state = ESP_A2D_AUDIO_STATE_STARTED;   // the stream starts with the connection
    memcpy(p.audio_stat.remote_bda, g_peer, 6);
    a2dEvent(ESP_A2D_AUDIO_STATE_EVT, &p);
  } else {
    g_linked = false;
    g_connecting = false;
    connState(ESP_A2D_CONNECTION_STATE_DISCONNECTED, g_peer);
  }
}

// the module's samples into A2DPSource while connected: as much as it has room for, every few ms
void pump() {
  static uint8_t buf[1024];
  for (;;) {
    if (!g_src || !g_srcOn || !g_linked || !g_dataCb) {
      zstd::sleep_ms(20);
      continue;
    }
    int room = g_src->availableForWrite();
    if (room < 256) {
      zstd::sleep_ms(4);
      continue;
    }
    int k = room > (int)sizeof buf ? (int)sizeof buf : room;
    k &= ~3;
    int32_t n = g_dataCb(buf, k);
    if (n > 0) g_src->write(buf, (size_t)n);
  }
}

void gapEvent(esp_bt_gap_cb_event_t ev, esp_bt_gap_cb_param_t* p, uint32_t cod = 0, int8_t rssi = -127, const char* name = nullptr) {
  Ev* e = (Ev*)calloc(1, sizeof(Ev));
  if (!e) return;
  e->kind = 0;
  e->event = ev;
  e->p.gap = *p;
  e->cod = cod;
  e->rssi = rssi;
  if (name) snprintf(e->name, sizeof e->name, "%s", name);
  post(*e);
  free(e);
}

void hci(uint8_t type, uint16_t, uint8_t* packet, uint16_t) {
  if (type != HCI_EVENT_PACKET) return;
  switch (hci_event_packet_get_type(packet)) {
    case GAP_EVENT_INQUIRY_RESULT: {
      if (!g_inquiry) return;
      bd_addr_t a;
      gap_event_inquiry_result_get_bd_addr(packet, a);
      uint32_t cod = gap_event_inquiry_result_get_class_of_device(packet);
      int8_t rssi = gap_event_inquiry_result_get_rssi_available(packet) ? (int8_t)gap_event_inquiry_result_get_rssi(packet) : -127;
      char name[64] = "";
      if (gap_event_inquiry_result_get_name_available(packet)) {
        int n = gap_event_inquiry_result_get_name_len(packet);
        if (n > 63) n = 63;
        memcpy(name, gap_event_inquiry_result_get_name(packet), n);
        name[n] = 0;
        heard(a, name);
      }
      esp_bt_gap_cb_param_t p;
      memset(&p, 0, sizeof p);
      memcpy(p.disc_res.bda, a, 6);
      gapEvent(ESP_BT_GAP_DISC_RES_EVT, &p, cod, rssi, name);
      break;
    }
    case GAP_EVENT_INQUIRY_COMPLETE: {
      if (!g_inquiry) return;
      g_inquiry = false;
      esp_bt_gap_cb_param_t p;
      memset(&p, 0, sizeof p);
      p.disc_st_chg.state = ESP_BT_GAP_DISCOVERY_STOPPED;
      gapEvent(ESP_BT_GAP_DISC_STATE_CHANGED_EVT, &p);
      break;
    }
    case HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE: {
      esp_bt_gap_cb_param_t* p = (esp_bt_gap_cb_param_t*)calloc(1, sizeof(esp_bt_gap_cb_param_t));
      if (!p) return;
      hci_event_remote_name_request_complete_get_bd_addr(packet, p->read_rmt_name.bda);
      p->read_rmt_name.stat = hci_event_remote_name_request_complete_get_status(packet) == 0 ? ESP_BT_STATUS_SUCCESS : ESP_BT_STATUS_FAIL;
      if (p->read_rmt_name.stat == ESP_BT_STATUS_SUCCESS) {
        snprintf((char*)p->read_rmt_name.rmt_name, sizeof p->read_rmt_name.rmt_name, "%s",
                 hci_event_remote_name_request_complete_get_remote_name(packet));
        heard(p->read_rmt_name.bda, (const char*)p->read_rmt_name.rmt_name);
      }
      gapEvent(ESP_BT_GAP_READ_REMOTE_NAME_EVT, p);
      free(p);
      break;
    }
    case HCI_EVENT_PIN_CODE_REQUEST: {
      esp_bt_gap_cb_param_t p;
      memset(&p, 0, sizeof p);
      hci_event_pin_code_request_get_bd_addr(packet, p.pin_req.bda);
      if (g_gapCb) gapEvent(ESP_BT_GAP_PIN_REQ_EVT, &p);   // the module answers (esp_bt_gap_pin_reply)
      else gap_pin_code_response_binary(p.pin_req.bda, g_pin, g_pinLen);
      break;
    }
    case HCI_EVENT_LINK_KEY_NOTIFICATION: {   // bonded: SSP or the legacy PIN
      esp_bt_gap_cb_param_t* p = (esp_bt_gap_cb_param_t*)calloc(1, sizeof(esp_bt_gap_cb_param_t));
      if (!p) return;
      reverse_bd_addr(&packet[2], p->auth_cmpl.bda);   // Link_Key_Notification: BD_ADDR first
      p->auth_cmpl.stat = ESP_BT_STATUS_SUCCESS;
      snprintf((char*)p->auth_cmpl.device_name, sizeof p->auth_cmpl.device_name, "%s", heardName(p->auth_cmpl.bda));
      gapEvent(ESP_BT_GAP_AUTH_CMPL_EVT, p);
      free(p);
      break;
    }
    case HCI_EVENT_SIMPLE_PAIRING_COMPLETE: {
      if (hci_event_simple_pairing_complete_get_status(packet) == 0) return;   // the link key says it
      esp_bt_gap_cb_param_t* p = (esp_bt_gap_cb_param_t*)calloc(1, sizeof(esp_bt_gap_cb_param_t));
      if (!p) return;
      hci_event_simple_pairing_complete_get_bd_addr(packet, p->auth_cmpl.bda);
      p->auth_cmpl.stat = ESP_BT_STATUS_FAIL;
      gapEvent(ESP_BT_GAP_AUTH_CMPL_EVT, p);
      free(p);
      break;
    }
    case HCI_EVENT_CONNECTION_COMPLETE: {   // an ACL that did not come up while A2DP was connecting
      if (g_connecting && hci_event_connection_complete_get_status(packet) != 0) {
        g_connecting = false;
        connState(ESP_A2D_CONNECTION_STATE_DISCONNECTED, g_peer);
      }
      break;
    }
    default:
      break;
  }
}

// What only the audio module needs - its events' queue and task, the samples' task and buffer (about 25 KB): from its
// first start, not from Bluetooth's (the sniffer, the sensors and the locks use LE only).
bool audioParts() {
  static zstd::mutex once;
  static bool tasks = false;
  std::lock_guard<zstd::mutex> g(once);
  if (!g_src || !pcmGrow(g_src, PCM_AUDIO)) return false;
  if (tasks) return true;
  if (!g_evq) g_evq = xQueueCreate(12, sizeof(Ev));
  if (!g_evq) return false;
  static bool haveDispatch = false;
  if (!haveDispatch) {
    zstd::thread d(dispatch, 4096, "btcb", 3);
    if (!d.joinable()) return false;
    d.detach();
    haveDispatch = true;
  }
  zstd::thread p(pump, 3072, "a2dpsrc", 3);
  if (!p.joinable()) return false;
  p.detach();
  tasks = true;
  return true;
}

}  // namespace

// ---- the start (from zbt::begin: one Bluetooth stack for Classic and LE) -------------------------------------------
void gwPicoBtClassicInit() {
  g_src = new A2DPSource();
  g_src->setFrequency(44100);
  g_src->setBufferSize(PCM_IDLE);   // audioParts() makes it PCM_AUDIO
  g_src->setName("ZIGMon Gateway");
  g_src->onConnect(onConnect, nullptr);
  {
    BluetoothLock b;
    g_reg.callback = hci;
    hci_add_event_handler(&g_reg);
  }
  g_src->begin();   // L2CAP, SM, A2DP, AVRCP, SDP; the controller powered on
  {
    BluetoothLock b;
    gap_discoverable_control(0);   // only the audio module makes it visible (its role says when)
    gap_connectable_control(1);
    gap_set_bondable_mode(1);
    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    gap_ssp_set_auto_accept(1);
  }
  g_up = true;
}

// ---- the controller and Bluedroid: BTstack is up with the rest of Bluetooth ---------------------------------------
extern "C" bool btMemRelease(bt_mode) { return true; }
extern "C" bool btMemReleased(bt_mode) { return false; }
esp_err_t esp_bt_controller_mem_release(esp_bt_mode_t) { return ESP_OK; }
esp_err_t esp_bt_controller_init(esp_bt_controller_config_t*) { return ESP_OK; }
esp_err_t esp_bt_controller_enable(esp_bt_mode_t) { return ESP_OK; }
namespace zbt { bool begin(); }
esp_bt_controller_status_t esp_bt_controller_get_status(void) {
  return zbt::begin() ? ESP_BT_CONTROLLER_STATUS_ENABLED : ESP_BT_CONTROLLER_STATUS_IDLE;
}
esp_bluedroid_status_t esp_bluedroid_get_status(void) { return g_up ? ESP_BLUEDROID_STATUS_ENABLED : ESP_BLUEDROID_STATUS_UNINITIALIZED; }
esp_err_t esp_bluedroid_init(void) { return zbt::begin() ? ESP_OK : ESP_FAIL; }
esp_err_t esp_bluedroid_enable(void) { return zbt::begin() ? ESP_OK : ESP_FAIL; }

// ---- GAP ------------------------------------------------------------------------------------------------------------
esp_err_t esp_bt_gap_register_callback(esp_bt_gap_cb_t cb) {
  if (cb && !audioParts()) return ESP_ERR_NO_MEM;
  g_gapCb = cb;
  return ESP_OK;
}
esp_err_t esp_bt_gap_set_scan_mode(esp_bt_connection_mode_t c, esp_bt_discovery_mode_t d) {
  BluetoothLock b;
  gap_connectable_control(c == ESP_BT_CONNECTABLE ? 1 : 0);
  gap_discoverable_control(d == ESP_BT_NON_DISCOVERABLE ? 0 : 1);
  return ESP_OK;
}
esp_err_t esp_bt_gap_start_discovery(esp_bt_inq_mode_t, uint8_t len, uint8_t) {
  {
    BluetoothLock b;
    if (g_inquiry) return ESP_ERR_INVALID_STATE;
    if (gap_inquiry_start(len ? len : 8) != 0) return ESP_FAIL;   // units of 1.28 s, as Bluedroid's
    g_inquiry = true;
  }
  esp_bt_gap_cb_param_t p;
  memset(&p, 0, sizeof p);
  p.disc_st_chg.state = ESP_BT_GAP_DISCOVERY_STARTED;
  gapEvent(ESP_BT_GAP_DISC_STATE_CHANGED_EVT, &p);
  return ESP_OK;
}
esp_err_t esp_bt_gap_cancel_discovery(void) {
  BluetoothLock b;
  if (g_inquiry) gap_inquiry_stop();
  return ESP_OK;
}
uint8_t* esp_bt_gap_resolve_eir_data(uint8_t* eir, esp_bt_eir_type_t type, uint8_t* length) {
  for (int i = 0; eir && i < 240;) {
    uint8_t l = eir[i];
    if (!l) break;
    if (eir[i + 1] == type) {
      if (length) *length = (uint8_t)(l - 1);
      return eir + i + 2;
    }
    i += l + 1;
  }
  if (length) *length = 0;
  return nullptr;
}
esp_err_t esp_bt_gap_set_cod(esp_bt_cod_t cod, esp_bt_cod_mode_t) {
  uint32_t v = ((uint32_t)cod.service << 13) | ((uint32_t)cod.major << 8) | ((uint32_t)cod.minor << 2);
  BluetoothLock b;
  gap_set_class_of_device(v);
  return ESP_OK;
}
int esp_bt_gap_get_bond_device_num(void) {
  BluetoothLock b;
  btstack_link_key_iterator_t it;
  if (!gap_link_key_iterator_init(&it)) return 0;
  bd_addr_t a;
  link_key_t k;
  link_key_type_t t;
  int n = 0;
  while (gap_link_key_iterator_get_next(&it, a, k, &t)) n++;
  gap_link_key_iterator_done(&it);
  return n;
}
esp_err_t esp_bt_gap_get_bond_device_list(int* num, esp_bd_addr_t* list) {
  BluetoothLock b;
  btstack_link_key_iterator_t it;
  int n = 0;
  if (gap_link_key_iterator_init(&it)) {
    bd_addr_t a;
    link_key_t k;
    link_key_type_t t;
    while (n < *num && gap_link_key_iterator_get_next(&it, a, k, &t)) memcpy(list[n++], a, 6);
    gap_link_key_iterator_done(&it);
  }
  *num = n;
  return ESP_OK;
}
esp_err_t esp_bt_gap_remove_bond_device(esp_bd_addr_t a) {
  BluetoothLock b;
  gap_drop_link_key_for_bd_addr(a);
  return ESP_OK;
}
esp_err_t esp_bt_gap_set_pin(esp_bt_pin_type_t, uint8_t len, esp_bt_pin_code_t pin) {
  g_pinLen = len > 16 ? 16 : len;
  memcpy(g_pin, pin, g_pinLen);
  return ESP_OK;
}
esp_err_t esp_bt_gap_pin_reply(esp_bd_addr_t a, bool accept, uint8_t len, esp_bt_pin_code_t pin) {
  BluetoothLock b;
  if (accept) gap_pin_code_response_binary(a, pin, len > 16 ? 16 : len);
  else gap_pin_code_negative(a);
  return ESP_OK;
}
esp_err_t esp_bt_gap_set_security_param(esp_bt_sp_param_t, void*, uint8_t) { return ESP_OK; }   // set at the start
esp_err_t esp_bt_gap_ssp_confirm_reply(esp_bd_addr_t, bool) { return ESP_OK; }               // auto-accepted
esp_err_t esp_bt_gap_read_remote_name(esp_bd_addr_t a) {
  BluetoothLock b;
  return gap_remote_name_request(a, 1, 0) == 0 ? ESP_OK : ESP_FAIL;
}
esp_err_t esp_bt_gap_set_device_name(const char* name) {
  BluetoothLock b;
  static char keep[33];
  snprintf(keep, sizeof keep, "%s", name ? name : "");
  gap_set_local_name(keep);
  return ESP_OK;
}

// ---- A2DP: the source (A2DPSource); no sink on this board ---------------------------------------------------------
esp_err_t esp_a2d_register_callback(esp_a2d_cb_t cb) { g_a2dCb = cb; return ESP_OK; }
esp_err_t esp_a2d_source_register_data_callback(esp_a2d_source_data_cb_t cb) { g_dataCb = cb; return ESP_OK; }
esp_err_t esp_a2d_sink_register_data_callback(esp_a2d_sink_data_cb_t) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_a2d_source_init(void) { g_srcOn = audioParts(); return g_srcOn ? ESP_OK : ESP_FAIL; }
esp_err_t esp_a2d_source_deinit(void) {
  if (g_linked && g_src) g_src->disconnect();
  g_srcOn = false;
  return ESP_OK;
}
esp_err_t esp_a2d_sink_init(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_a2d_sink_deinit(void) { return ESP_OK; }
esp_err_t esp_a2d_sink_disconnect(esp_bd_addr_t) { return ESP_OK; }
esp_err_t esp_a2d_source_connect(esp_bd_addr_t a) {
  if (!g_src || !g_srcOn) return ESP_ERR_INVALID_STATE;
  if (g_linked || g_connecting) return ESP_ERR_INVALID_STATE;
  memcpy(g_peer, a, 6);
  g_connecting = true;
  connState(ESP_A2D_CONNECTION_STATE_CONNECTING, g_peer);
  bool ok = g_src->connect(a);   // (it waits for the controller: never under the Bluetooth lock)
  if (!ok) {
    g_connecting = false;
    connState(ESP_A2D_CONNECTION_STATE_DISCONNECTED, g_peer);
    return ESP_FAIL;
  }
  // a speaker that is off never answers: given up after 20 s (the module tries again later, further apart)
  zstd::thread([] {
    for (int i = 0; i < 200 && g_connecting; i++) zstd::sleep_ms(100);
    if (g_connecting && !g_linked) {
      g_connecting = false;
      connState(ESP_A2D_CONNECTION_STATE_DISCONNECTED, g_peer);
    }
  }, 2048, "a2dpconn", 1).detach();
  return ESP_OK;
}
esp_err_t esp_a2d_source_disconnect(esp_bd_addr_t) {
  if (g_src && (g_linked || g_connecting)) g_src->disconnect();
  return ESP_OK;
}
esp_err_t esp_a2d_media_ctrl(esp_a2d_media_ctrl_t c) {
  // the stream runs from the connection on (silence while the module has nothing): every request is granted
  esp_a2d_cb_param_t p;
  memset(&p, 0, sizeof p);
  p.media_ctrl_stat.cmd = c;
  p.media_ctrl_stat.status = ESP_A2D_MEDIA_CTRL_ACK_SUCCESS;
  if (c == ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY || c == ESP_A2D_MEDIA_CTRL_START) a2dEvent(ESP_A2D_MEDIA_CTRL_ACK_EVT, &p);
  if (c == ESP_A2D_MEDIA_CTRL_START && g_linked) {
    esp_a2d_cb_param_t q;
    memset(&q, 0, sizeof q);
    q.audio_stat.state = ESP_A2D_AUDIO_STATE_STARTED;
    memcpy(q.audio_stat.remote_bda, g_peer, 6);
    a2dEvent(ESP_A2D_AUDIO_STATE_EVT, &q);
  }
  return ESP_OK;
}

// ---- AVRCP: the controller is A2DPSource's; absolute volume is not offered to the module (its gain is used) --------
esp_err_t esp_avrc_ct_register_callback(esp_avrc_ct_cb_t cb) { g_avrcCb = cb; return ESP_OK; }
esp_err_t esp_avrc_ct_init(void) { return ESP_OK; }
esp_err_t esp_avrc_ct_send_get_rn_capabilities_cmd(uint8_t) { return ESP_OK; }
esp_err_t esp_avrc_ct_send_register_notification_cmd(uint8_t, uint8_t, uint32_t) { return ESP_OK; }
esp_err_t esp_avrc_ct_send_set_absolute_volume_cmd(uint8_t, uint8_t) { return ESP_ERR_NOT_SUPPORTED; }
bool esp_avrc_rn_evt_bit_mask_operation(esp_avrc_bit_mask_op_t, esp_avrc_rn_evt_cap_mask_t*, uint8_t) { return false; }
