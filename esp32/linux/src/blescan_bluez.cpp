// (Pi) The shared passive BLE scanner (core_blescan.h) on the Raspberry Pi: BlueZ hears the advertisements, a long-running
// bluetoothctl holds the LE discovery (transport le, duplicate data on, so every advertisement comes through) and prints
// each change - RSSI, manufacturer data, service data, the name. From those lines each device's advertisement is built
// again (the name, 0xFF manufacturer data, 0x16 / 0x21 service data) and handed to the listeners (blesense, blepresence,
// blesniff) on this file's own thread, with the gateway lock held, exactly as the ESP's BLE task does.
// - The discovery runs only while a listener or a learn scan wants it; a duty (window every period) is followed by
//   turning the discovery on and off (LE only: never classic inquiry, which starves the Zero's Wi-Fi).
// - The address type (public / random) comes from BlueZ's own objects (busctl, every 15 s and for each new device);
//   until then it is guessed from the address (top bits 11: random static).
// - ZGW_BLE_FAKE=<file>: the test feed - bluetoothctl's lines appended to a file, no Bluetooth at all.
#include "gw_config.h"
#if GW_IS_LINUX

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ble_adv.h"
#include "core_ble.h"
#include "core_blescan.h"
#include "core_log.h"
#include "core_sys.h"
#include "linux_audio.h"
#include "linux_platform.h"
#include "bluez_advparse.h"

namespace gw {

namespace blescan {
namespace {

struct Sub {
  Listener* l;
  uint16_t win, per;
};
Sub g_subs[MAX_LISTENERS];
uint8_t g_nSubs = 0;   // under the gateway lock
std::atomic<uint32_t> g_learnUntil{0};
std::atomic<uint32_t> g_adverts{0}, g_dropped{0};
std::atomic<bool> g_scanning{false}, g_wanted{false};
std::atomic<uint16_t> g_win{0}, g_per{0};
uint8_t g_wantActive = 0;
bool g_full = false;

std::mutex g_qmx;
std::vector<bleadv::Advert> g_q;   // the reader -> the dispatcher
const size_t Q_MAX = 256;

std::once_flag g_once;

void push(const bleadv::Advert& a) {
  std::lock_guard<std::mutex> g(g_qmx);
  if (g_q.size() >= Q_MAX) { g_dropped++; return; }
  g_q.push_back(a);
}

// ---- the bluetoothctl process ---------------------------------------------------------------------------------------
struct Proc {
  pid_t pid = -1;
  int in = -1, out = -1;
};

Proc startCtl() {
  Proc p;
  int a[2], b[2];
  if (pipe2(a, O_CLOEXEC) || pipe2(b, O_CLOEXEC)) return p;
  pid_t pid = fork();
  if (pid == 0) {
    dup2(a[0], 0);
    dup2(b[1], 1);
    dup2(b[1], 2);
    setsid();
    execlp("bluetoothctl", "bluetoothctl", (char*)nullptr);
    _exit(127);
  }
  close(a[0]);
  close(b[1]);
  if (pid < 0) { close(a[1]); close(b[0]); return p; }
  p.pid = pid;
  p.in = a[1];
  p.out = b[0];
  return p;
}
void say(const Proc& p, const char* s) {
  if (p.in >= 0 && write(p.in, s, strlen(s)) < 0) {}
}
void stopCtl(Proc& p) {
  if (p.pid > 0) {
    say(p, "scan off\nquit\n");
    for (int i = 0; i < 20; i++) {
      if (waitpid(p.pid, nullptr, WNOHANG) == p.pid) { p.pid = -1; break; }
      usleep(50000);
    }
    if (p.pid > 0) { kill(-p.pid, SIGTERM); waitpid(p.pid, nullptr, 0); }
  }
  if (p.in >= 0) close(p.in);
  if (p.out >= 0) close(p.out);
  p = Proc();
}

// the address types BlueZ knows (busctl: every Device1's Address and AddressType)
std::map<std::string, uint8_t> addrTypes() {
  std::map<std::string, uint8_t> m;
  int rc = -1;
  std::string o = gwLinuxRun({"busctl", "--system", "--json=short", "call", "org.bluez", "/", "org.freedesktop.DBus.ObjectManager",
                              "GetManagedObjects"}, &rc, 10);
  if (rc != 0) return m;
  // scan the JSON for "Address":{"type":"s","data":"AA:.."} ... "AddressType":{"type":"s","data":"random"} pairs
  size_t at = 0;
  while ((at = o.find("\"Address\":{\"type\":\"s\",\"data\":\"", at)) != std::string::npos) {
    at += 30;
    std::string mac = o.substr(at, 17);
    size_t t = o.find("\"AddressType\":{\"type\":\"s\",\"data\":\"", at);
    size_t next = o.find("\"Address\":{", at);
    if (t != std::string::npos && (next == std::string::npos || t < next)) m[mac] = o.compare(t + 34, 6, "random") == 0 ? 1 : 0;
  }
  return m;
}

void readerLoop() {
  const char* fake = getenv("ZGW_BLE_FAKE");
  bluezadv::Parser parser;
  std::map<std::string, uint8_t> types;
  uint32_t typesAt = 0;
  Proc ctl;
  int fakeFd = -1;
  bool on = false;
  uint32_t cycleStart = 0;
  std::string buf;
  auto emit = [&](const bluezadv::Dev& d) {
    bleadv::Advert a;
    if (!bluezadv::build(d, &a)) return;
    auto it = types.find(d.mac);
    a.addrType = it != types.end() ? it->second : bluezadv::guessType(a.mac);
    push(a);
  };
  for (;;) {
    uint32_t now = millis();
    // what is wanted now: the longest window, the shortest period of the listeners; a learn scan all the time
    bool want = g_wanted.load();
    uint16_t win = g_win, per = g_per;
    bool learn = g_learnUntil && (int32_t)(g_learnUntil - now) > 0;
    bool continuous = learn || per <= win;
    bool shouldRun = want && (continuous || now - cycleStart < (uint32_t)win * 1000u || now - cycleStart >= (uint32_t)per * 1000u);
    if (want && !continuous && now - cycleStart >= (uint32_t)per * 1000u) cycleStart = now;
    if (shouldRun && !on) {
      if (fake) {
        if (fakeFd < 0) {
          fakeFd = open(fake, O_RDONLY | O_CREAT | O_NONBLOCK | O_CLOEXEC, 0644);
          if (fakeFd >= 0) lseek(fakeFd, 0, SEEK_END);
        }
      } else {
        lbtUp();   // unblocked and powered (the audio module's own check)
        ctl = startCtl();
        if (ctl.pid > 0) {
          fcntl(ctl.out, F_SETFL, O_NONBLOCK);
          say(ctl, "menu scan\ntransport le\nduplicate-data on\nback\nscan on\n");
        }
      }
      on = true;
      if (!continuous) cycleStart = now;
      g_scanning = true;
      LOGI("blescan", "BLE scan on (BlueZ, LE%s)", continuous ? ", all the time" : ", duty-cycled");
    } else if (!shouldRun && on) {
      if (!fake) stopCtl(ctl);
      on = false;
      g_scanning = false;
      parser.flushAll(emit);
      if (!want) LOGI("blescan", "BLE scan off (no listener)");
    }
    if (!fake && on && (now - typesAt > 15000 || parser.newDevices())) {
      types = addrTypes();
      typesAt = now;
    }
    int fd = fake ? fakeFd : ctl.out;
    char tmp[4096];
    ssize_t n = (on && fd >= 0) ? read(fd, tmp, sizeof tmp) : 0;
    if (n > 0) {
      buf.append(tmp, (size_t)n);
      size_t nl;
      while ((nl = buf.find('\n')) != std::string::npos) {
        parser.line(buf.substr(0, nl), now, emit);
        buf.erase(0, nl + 1);
      }
    } else {
      if (n == 0 && !fake && on && ctl.pid > 0 && waitpid(ctl.pid, nullptr, WNOHANG) == ctl.pid) {
        LOGW("blescan", "bluetoothctl ended: starting it again");
        ctl.pid = -1;
        stopCtl(ctl);
        on = false;
        g_scanning = false;
      }
      parser.tick(now, emit);
      usleep(50000);
    }
  }
}

void dispatchLoop() {
  std::vector<bleadv::Advert> batch;
  for (;;) {
    {
      std::lock_guard<std::mutex> g(g_qmx);
      batch.swap(g_q);
    }
    if (!batch.empty()) {
      Guard lk;
      uint32_t now = millis();
      for (auto& a : batch) {
        g_adverts++;
        for (uint8_t i = 0; i < g_nSubs; i++) g_subs[i].l->onAdvert(a, now);
      }
      batch.clear();
    }
    usleep(20000);
  }
}

void startThreads() {
  std::call_once(g_once, [] {
    std::thread(readerLoop).detach();
    std::thread(dispatchLoop).detach();
  });
}

void recompute() {   // with the gateway lock
  uint16_t win = 0, per = 0xFFFF;
  for (uint8_t i = 0; i < g_nSubs; i++) {
    if (g_subs[i].win > win) win = g_subs[i].win;
    if (g_subs[i].per < per) per = g_subs[i].per;
  }
  g_win = win;
  g_per = g_nSubs ? per : 0;
  g_wanted = g_nSubs > 0 || g_learnUntil.load() != 0;
  if (g_wanted) startThreads();
}

}  // namespace

bool subscribe(Listener* l, uint16_t windowS, uint16_t periodS) {
  for (uint8_t i = 0; i < g_nSubs; i++)
    if (g_subs[i].l == l) { g_subs[i].win = windowS; g_subs[i].per = periodS; recompute(); return true; }
  if (g_nSubs >= MAX_LISTENERS) return false;
  g_subs[g_nSubs++] = Sub{l, windowS, periodS};
  recompute();
  return true;
}
void unsubscribe(Listener* l) {
  for (uint8_t i = 0; i < g_nSubs; i++)
    if (g_subs[i].l == l) {
      g_subs[i] = g_subs[--g_nSubs];
      break;
    }
  recompute();
}
void learn(uint16_t seconds, bool) {
  if (seconds > 120) seconds = 120;
  uint32_t u = millis() + (uint32_t)seconds * 1000u;
  g_learnUntil = u ? u : 1;
  recompute();
  std::thread([seconds] {   // the learn scan's end: the discovery off again when nobody else wants it
    sleep(seconds + 1);
    Guard lk;
    uint32_t u2 = g_learnUntil;
    if (u2 && (int32_t)(u2 - millis()) <= 0) { g_learnUntil = 0; recompute(); }
  }).detach();
}
uint32_t learnLeftS() {
  uint32_t u = g_learnUntil, now = millis();
  return u && (int32_t)(u - now) > 0 ? (u - now + 999) / 1000 : 0;
}
void setActive(bool on) { setActiveBy(A_PROXY, on); }
void setActiveBy(uint8_t who, bool on) {
  if (on) g_wantActive |= (uint8_t)(1 << who);
  else g_wantActive &= (uint8_t)~(1 << who);
}
void setFullDuty(bool allowed) { g_full = allowed; }
bool fullDuty() { return g_full; }
DutyNow dutyNow() { return DutyNow{100, 100, 100, "BlueZ (the Pi's own Bluetooth, LE only)"}; }
void setLinkUp(bool) {}
Stats stats() {
  Stats s;
  memset(&s, 0, sizeof s);
  s.scanning = g_scanning;
  s.active = true;   // BlueZ's discovery asks for scan responses
  s.wanted = g_wanted;
  s.windowS = g_win;
  s.periodS = g_per;
  s.listeners = g_nSubs;
  s.adverts = g_adverts;
  s.dropped = g_dropped;
  s.espScan = true;
  return s;
}
bool inject(const bleadv::Advert& a) {
  if (!g_wanted) return false;
  push(a);
  return true;
}
void setEspScan(bool) {}
uint32_t idleWaitMs() { return 0xFFFFFFFFu; }
void tick() {}
void beforeJob() {}

}  // namespace blescan
}  // namespace gw

#endif  // GW_IS_LINUX
