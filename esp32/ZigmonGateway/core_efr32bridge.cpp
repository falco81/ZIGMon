// ZIGMon ESP32 Gateway - the TCP serial bridge's device side (see core_efr32bridge.h, efr_bridge.h, PROTOCOL.md 14.8).
#include "core_efr32bridge.h"

#if GW_WITH_RADIO_BRIDGE

#include <errno.h>
#include <memory>
#include <new>

#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "gw_config.h"
#if GW_IS_PICO
#  include "zgw_sockets.h"   // (Pico) arduino-pico builds lwIP without its socket layer: esp32/pico has one
#else
#  include "lwip/sockets.h"
#endif

#include "core_eth.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_util.h"
#include "efr_modes.h"

namespace gw {
namespace efr32bridge {

namespace {

const char* const TAG = "bridge";
const size_t RING = 64 * 1024;          // the EFR32's bytes waiting for the client (PSRAM)

SemaphoreHandle_t g_mx = nullptr;
struct Lock {
  Lock() {
    if (!g_mx) g_mx = xSemaphoreCreateMutex();
    xSemaphoreTake(g_mx, portMAX_DELAY);
  }
  ~Lock() { xSemaphoreGive(g_mx); }
};

Config g_cfg = defaults();
uint32_t g_cfgGen = 1;
// the task's own
efr::Bridge g_br;
uint8_t* g_ring = nullptr;
int g_listen = -1, g_client = -1;
int g_mode = -1;
uart_port_t g_uart = UART_NUM_1;
uint16_t g_port = 0;
uint32_t g_openGen = 0;
efr::AllowList g_allow = {};
bool g_ethOnly = false;
// for everybody (under the lock)
efr::BridgeStats g_stats = {};
bool g_listening = false;
int g_statMode = -1;
uint16_t g_statPort = 0;
size_t g_ringUsed = 0;
char g_err[96] = {0};
// (1.3.6) the bridge's look for its page: the log, the last hour per minute, the frames - copied at most every second
struct Look {
  efr::BridgeEvent log[efr::Bridge::LOG_N];
  size_t logN;
  efr::BridgeMinute perMin[efr::Bridge::HIST_MIN];
  efr::FrameTally fromRadio, toRadio;
  uint32_t atS;
};
Look g_look = {};
uint32_t g_lookMs = 0;
uint32_t g_clockMs = 0;

void closeFd(int& fd) {
  if (fd >= 0) ::close(fd);
  fd = -1;
}

// (1.8.0) what a mode is to the bridge: an EFR32 mode, or the TI coordinator
struct Kind {
  const char* id;
  const char* label;
  bool swFlow;
  efr::Framing framing;
};
Kind kindOf(int mode) {
  if (mode == MODE_TI_ZNP) return {"ti_coordinator", "Zigbee coordinator (Z-Stack ZNP)", false, efr::FR_ZNP};
  const efr::ModeInfo& mi = efr::modeInfo(mode);
  return {mi.id, mi.label, mi.swFlow, mi.swFlow ? efr::FR_ASH : efr::FR_HDLC};
}

uint16_t portOf(const Config& c, int mode) { return mode == efr::MODE_THREAD_RCP ? c.portThread : c.portZigbee; }

bool listenOn(uint16_t port, char* err, size_t cap) {
  closeFd(g_listen);
  int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s < 0) { snprintf(err, cap, "no socket (errno %d)", errno); return false; }
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(s, (sockaddr*)&a, sizeof a) < 0 || listen(s, 2) < 0) {
    snprintf(err, cap, "port %u is taken (errno %d)", (unsigned)port, errno);
    ::close(s);
    return false;
  }
  fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
  g_listen = s;
  g_port = port;
  return true;
}

void applyConfig() {
  Config c;
  uint32_t gen;
  {
    Lock l;
    c = g_cfg;
    gen = g_cfgGen;
  }
  if (gen == g_openGen) return;
  g_openGen = gen;
  if (efr::parseAllow(c.allow, &g_allow)) memset(&g_allow, 0, sizeof g_allow);   // a bad list (cannot be saved): nobody
  g_ethOnly = c.ethOnly;
  // a client no longer allowed goes
  if (g_client >= 0 && !efr::allowed(g_allow, g_br.stats().clientIp)) {
    LOGI(TAG, "the client is no longer on the allow-list: closed");
    closeFd(g_client);
    g_br.detach();
  }
  uint16_t want = portOf(c, g_mode);
  if (g_listen < 0 || want != g_port) {
    char err[96] = {0};
    bool ok = listenOn(want, err, sizeof err);
    Lock l;
    g_listening = ok;
    g_statPort = want;
    copyStr(g_err, sizeof g_err, ok ? "" : err);
  }
}

void keepalive(int s) {
  int one = 1, idle = 10, intvl = 5, cnt = 3;
  setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);
  setsockopt(s, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle);
  setsockopt(s, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof intvl);
  setsockopt(s, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof cnt);
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);   // ASH and Spinel frames are small and want to go now
  fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
}

bool overEthernet(int s) {
  if (!eth::up()) return false;
  sockaddr_in me = {};
  socklen_t ml = sizeof me;
  if (getsockname(s, (sockaddr*)&me, &ml) < 0) return false;
  // IPAddress's uint32_t is the address as lwIP keeps it: in network order, as sin_addr
  return (uint32_t)eth::localIP() == (uint32_t)me.sin_addr.s_addr;
}

void publish(bool now = false);   // (1.3.6) below: the stats and the look for the page

void acceptOne() {
  if (g_listen < 0) return;
  sockaddr_in a = {};
  socklen_t al = sizeof a;
  int s = accept(g_listen, (sockaddr*)&a, &al);
  if (s < 0) return;
  uint32_t ip = ntohl(a.sin_addr.s_addr);
  efr::Admit how = efr::admit(g_allow, g_ethOnly, overEthernet(s), true, g_client >= 0, ip);
  char ipt[16];
  efr::ip4Text(ip, ipt, sizeof ipt);
  g_br.now(nowUnix());
  if (how != efr::ADMIT_NEW && how != efr::ADMIT_HANDOVER) {
    g_br.refused(ip, how);
    publish(true);
    ::close(s);
    LOGW(TAG, "%s: %s", ipt, efr::admitName(how));
    return;
  }
  if (how == efr::ADMIT_HANDOVER) {
    closeFd(g_client);
    LOGI(TAG, "%s takes over from the client before", ipt);
  } else {
    LOGI(TAG, "%s connected", ipt);
  }
  keepalive(s);
  g_client = s;
  g_br.attach(ip, nowUnix(), how == efr::ADMIT_HANDOVER, ntohs(a.sin_port));
  publish(true);
}

class Io : public efr::BridgeIo {
 public:
  size_t uartRead(uint8_t* p, size_t cap) override {
    size_t have = 0;
    if (uart_get_buffered_data_len(g_uart, &have) != ESP_OK || !have) return 0;
    int k = uart_read_bytes(g_uart, p, (uint32_t)(have < cap ? have : cap), 0);
    return k > 0 ? (size_t)k : 0;
  }
  size_t uartTxFree() override {
    size_t f = 0;
    return uart_get_tx_buffer_free_size(g_uart, &f) == ESP_OK ? f : 0;
  }
  size_t uartWrite(const uint8_t* p, size_t n) override {
    int k = uart_write_bytes(g_uart, p, n);
    return k > 0 ? (size_t)k : 0;
  }
  int tcpRead(uint8_t* p, size_t cap) override {
    if (g_client < 0) return -1;
    int k = recv(g_client, p, cap, MSG_DONTWAIT);
    if (k > 0) return k;
    if (k == 0) return -1;   // closed by the client
    return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1;
  }
  int tcpWrite(const uint8_t* p, size_t n) override {
    if (g_client < 0) return -1;
    int k = send(g_client, p, n, MSG_DONTWAIT);
    if (k >= 0) return k;
    return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1;
  }
};

// now: the log changed (a client in or refused) - else the look is copied at most every second, so the pump stays light
void publish(bool now) {
  uint32_t ms = (uint32_t)millis();
  bool look = now || !g_lookMs || ms - g_lookMs >= 1000;
  if (look) g_br.now(nowUnix());
  Lock l;
  g_stats = g_br.stats();
  g_ringUsed = g_br.ringUsed();
  if (!look) return;
  g_lookMs = ms ? ms : 1;
  g_look.logN = g_br.logCount();
  for (size_t i = 0; i < g_look.logN; i++) g_look.log[i] = g_br.logAt(i);
  for (size_t m = 0; m < efr::Bridge::HIST_MIN; m++) g_look.perMin[m] = g_br.minuteAgo(m);
  g_look.fromRadio = g_br.framesFromRadio();
  g_look.toRadio = g_br.framesToRadio();
  g_look.atS = nowUnix();
}

}  // namespace

Config defaults() {
  Config c;
  memset(&c, 0, sizeof c);
  c.portZigbee = efr::PORT_ZIGBEE;
  c.portThread = efr::PORT_THREAD;
  c.ethOnly = false;
  return c;
}

void configure(const Config& c) {
  Lock l;
  g_cfg = c;
  g_cfgGen++;
}

Config config() {
  Lock l;
  return g_cfg;
}

bool open(int mode, int uart, char* err, size_t cap) {
  close();
  if (!g_ring) g_ring = (uint8_t*)bigAlloc(RING);
  if (!g_ring) { snprintf(err, cap, "no memory for the bridge's buffer"); return false; }
  g_mode = mode;
  g_uart = (uart_port_t)uart;
  g_br.begin(g_ring, RING, kindOf(mode).swFlow);
  g_br.framing(kindOf(mode).framing);
  g_br.now(nowUnix());
  g_openGen = 0;
  {
    Lock l;
    g_statMode = mode;
    g_stats = g_br.stats();
  }
  publish(true);
  applyConfig();
  Lock l;
  if (!g_listening) { snprintf(err, cap, "%s", g_err); return false; }
  LOGI(TAG, "%s bridged on TCP port %u", kindOf(mode).label, (unsigned)g_statPort);
  return true;
}

void service(uint32_t waitMs) {
  if (g_mode < 0) { vTaskDelay(pdMS_TO_TICKS(waitMs ? waitMs : 1)); return; }
  applyConfig();
  // wait for a connection, the client's bytes, or the EFR32's (polled: the UART driver has no descriptor)
  fd_set rd;
  FD_ZERO(&rd);
  int mx = -1;
  if (g_listen >= 0) { FD_SET(g_listen, &rd); mx = g_listen; }
  if (g_client >= 0) { FD_SET(g_client, &rd); if (g_client > mx) mx = g_client; }
  size_t have = 0;
  uart_get_buffered_data_len(g_uart, &have);
  if (mx >= 0 && !have && !g_br.pending()) {
    timeval tv = {0, (long)(waitMs * 1000)};
    select(mx + 1, &rd, nullptr, nullptr, &tv);
  } else if (mx < 0) {
    vTaskDelay(pdMS_TO_TICKS(waitMs ? waitMs : 1));
  }
  if (g_listen >= 0 && FD_ISSET(g_listen, &rd)) acceptOne();
  Io io;
  uint32_t ms = (uint32_t)millis();
  if (ms - g_clockMs >= 1000) { g_br.now(nowUnix()); g_clockMs = ms; }   // the minutes' clock, read once a second
  bool gone = !g_br.step(io, ms);
  if (gone) {
    LOGI(TAG, "the client went away");
    closeFd(g_client);
  }
  if (g_br.pending() && g_client >= 0) vTaskDelay(1);   // the client's window is full: let lwIP send
  publish(gone);
}

void radioReset() {
  // what was in the ring is from before the reset; the client sees the EFR32 start again (an RSTACK, a Spinel reset)
  g_br.now(nowUnix());
  g_br.flush();
  publish(true);
}

void close() {
  g_br.now(nowUnix());
  if (g_client >= 0) g_br.detach();
  closeFd(g_client);
  closeFd(g_listen);
  g_mode = -1;
  publish(true);
  Lock l;
  g_listening = false;
  g_statMode = -1;
}

bool listening() {
  Lock l;
  return g_listening;
}

bool clientConnected() {
  Lock l;
  return g_stats.clientIp != 0;
}

efr::BridgeStats stats() {
  Lock l;
  return g_stats;
}

void json(JsonObject o) {
  Config c;
  efr::BridgeStats s;
  bool lis;
  int mode;
  uint16_t port;
  size_t used;
  char err[96];
  // (about 1.2 KB: off the web task's stack, copied under the lock)
  std::unique_ptr<Look> lp(new (std::nothrow) Look());
  {
    Lock l;
    if (lp) *lp = g_look;
    c = g_cfg;
    s = g_stats;
    lis = g_listening;
    mode = g_statMode;
    port = g_statPort;
    used = g_ringUsed;
    copyStr(err, sizeof err, g_err);
  }
  o["listening"] = lis;
  if (mode >= 0) o["mode"] = kindOf(mode).id;
  else o["mode"] = nullptr;
  o["port"] = lis ? port : 0;
  o["port_zigbee"] = c.portZigbee;
  o["port_thread"] = c.portThread;
  efr::AllowList al;
  char at[128];
  if (efr::parseAllow(c.allow, &al)) al.n = 0;
  efr::allowText(al, at, sizeof at);
  o["allow"] = at;
  o["allow_count"] = al.n;
  o["eth_only"] = c.ethOnly;
  char ip[16];
  if (s.clientIp) {
    JsonObject cl = o["client"].to<JsonObject>();
    efr::ip4Text(s.clientIp, ip, sizeof ip);
    cl["ip"] = ip;
    cl["since"] = s.clientSince;
    if (s.clientPort) cl["port"] = s.clientPort;
  } else {
    o["client"] = nullptr;
  }
  JsonObject st = o["stats"].to<JsonObject>();
  st["to_client"] = s.toClient;
  st["to_radio"] = s.toRadio;
  st["overflow"] = s.overflow;
  st["no_client"] = s.noClient;
  st["flushed"] = s.flushed;
  st["accepted"] = s.accepted;
  st["handovers"] = s.handovers;
  st["refused"] = s.refused;
  st["disconnects"] = s.disconnects;
  // (radio modes) how long ago bytes went each way (the pump's clock is millis())
  uint32_t nowMs = (uint32_t)millis();
  if (s.lastToClientMs) st["to_client_ago_ms"] = nowMs - s.lastToClientMs;
  if (s.lastToRadioMs) st["to_radio_ago_ms"] = nowMs - s.lastToRadioMs;
  st["xoffs"] = s.xoffs;
  st["xoff_timeouts"] = s.xoffTimeouts;
  JsonObject r = o["ring"].to<JsonObject>();
  r["used"] = (uint32_t)used;
  r["size"] = (uint32_t)RING;
  r["peak"] = s.ringPeak;
  if (s.refused) {
    JsonObject lr = o["last_refused"].to<JsonObject>();
    efr::ip4Text(s.lastRefusedIp, ip, sizeof ip);
    lr["ip"] = ip;
    lr["why"] = efr::admitName(s.lastRefused);
  } else {
    o["last_refused"] = nullptr;
  }
  if (err[0]) o["error"] = err;
  if (!lp) return;
  const Look& look = *lp;
  // (1.3.6) the look: frames each way, the last hour per minute (the oldest first), the log (the newest last)
  bool ash = mode >= 0 && kindOf(mode).swFlow;
  bool znp = mode >= 0 && kindOf(mode).framing == efr::FR_ZNP;
  JsonObject fr = o["frames"].to<JsonObject>();
  fr["kind"] = znp ? "znp" : ash ? "ash" : "hdlc";
  auto tally = [&](const char* k, const efr::FrameTally& t) {
    JsonObject x = fr[k].to<JsonObject>();
    x["frames"] = t.frames;
    x["cancelled"] = t.cancelled;
    if (znp) {   // (1.8.0) Z-Stack MT: what the radio said by itself, its answers, the requests, bad FCS
      x["areq"] = t.data;
      x["srsp"] = t.ack;
      x["sreq"] = t.other;
      x["bad"] = t.error;
      return;
    }
    if (!ash) return;
    x["data"] = t.data;
    x["ack"] = t.ack;
    x["nak"] = t.nak;
    x["rst"] = t.rst;
    x["rstack"] = t.rstack;
    x["error"] = t.error;
    x["other"] = t.other;
  };
  tally("from_radio", look.fromRadio);
  tally("to_radio", look.toRadio);
  o["now"] = look.atS;
  JsonArray pc = o["per_min"]["to_client"].to<JsonArray>();
  JsonArray pr = o["per_min"]["to_radio"].to<JsonArray>();
  for (size_t m = efr::Bridge::HIST_MIN; m-- > 0;) {
    pc.add(look.perMin[m].toClient);
    pr.add(look.perMin[m].toRadio);
  }
  JsonArray lg = o["log"].to<JsonArray>();
  for (size_t i = 0; i < look.logN; i++) {
    const efr::BridgeEvent& e = look.log[i];
    JsonObject x = lg.add<JsonObject>();
    x["at"] = e.atS;
    x["what"] = efr::bridgeEventName(e.kind);
    if (e.ip) {
      efr::ip4Text(e.ip, ip, sizeof ip);
      x["ip"] = ip;
    }
    if (e.kind == efr::EV_LEAVE) {
      x["to_client"] = e.a;
      x["to_radio"] = e.b;
    } else if (e.kind == efr::EV_REFUSED) {
      x["why"] = efr::admitName((int)e.a);
    } else if (e.kind == efr::EV_OVERFLOW && e.a) {
      x["bytes"] = e.a;
    }
  }
}

}  // namespace efr32bridge
}  // namespace gw

#endif  // GW_WITH_RADIO_BRIDGE
