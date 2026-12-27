// (Pi) The Bluetooth speaker or headset for the audio module, through BlueZ's bluetoothctl (the zigmon-gw user is in
// the bluetooth group, which BlueZ's D-Bus policy lets drive it): power on, scan, pair with a speaker (no PIN:
// NoInputNoOutput, as speakers pair), trust it (it may reconnect by itself), connect, forget. The sound itself goes
// through bluez-alsa (bluealsa: an ALSA device per connected speaker), see audio_alsa.cpp.
#include <Arduino.h>

#include <cstring>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <ArduinoJson.h>
#include "core_log.h"
#include "linux_audio.h"
#include "linux_platform.h"

namespace {

std::mutex g_mx;
std::map<std::string, LbtDev> g_found;
bool g_scanning = false;
std::string g_err;   // the last Bluetooth problem, for the page

bool validMac(const char* m) {
  if (!m || strlen(m) != 17) return false;
  for (int i = 0; i < 17; i++) {
    if (i % 3 == 2) { if (m[i] != ':') return false; }
    else if (!isxdigit((unsigned char)m[i])) return false;
  }
  return true;
}
std::string up(const char* m) {
  std::string s = m;
  for (auto& c : s) c = (char)toupper((unsigned char)c);
  return s;
}
std::string bt(std::vector<std::string> args, int timeoutS = 15, int* rc = nullptr) {
  args.insert(args.begin(), "bluetoothctl");
  return gwLinuxRun(args, rc, timeoutS);
}
// the value after "Key: " in bluetoothctl info's text
std::string field(const std::string& text, const char* key) {
  std::string k = std::string(key) + ": ";
  size_t p = text.find(k);
  if (p == std::string::npos) return "";
  size_t e = text.find('\n', p);
  return text.substr(p + k.size(), e == std::string::npos ? std::string::npos : e - p - k.size());
}
// "Device AA:BB:CC:DD:EE:FF Name" lines
std::vector<std::pair<std::string, std::string>> devices(const std::string& text) {
  std::vector<std::pair<std::string, std::string>> v;
  size_t s = 0;
  while (s < text.size()) {
    size_t e = text.find('\n', s);
    std::string line = text.substr(s, e == std::string::npos ? std::string::npos : e - s);
    s = e == std::string::npos ? text.size() : e + 1;
    size_t p = line.find("Device ");
    if (p == std::string::npos || line.size() < p + 24) continue;
    std::string mac = line.substr(p + 7, 17);
    if (!validMac(mac.c_str())) continue;
    std::string name = line.size() > p + 25 ? line.substr(p + 25) : "";
    v.push_back({mac, name});
  }
  return v;
}

}  // namespace

// the Bluetooth radio's rfkill state ("" = not blocked, else why): /sys/class/rfkill/rfkillN of type bluetooth
static std::string rfkillBlock() {
  for (int i = 0; i < 16; i++) {
    std::string d = "/sys/class/rfkill/rfkill" + std::to_string(i);
    FILE* f = fopen((d + "/type").c_str(), "r");
    if (!f) continue;
    char t[32] = "";
    if (!fgets(t, sizeof t, f)) t[0] = 0;
    fclose(f);
    if (strncmp(t, "bluetooth", 9) != 0) continue;
    auto rd = [&](const char* k) { FILE* g = fopen((d + "/" + k).c_str(), "r"); int v = 0; if (g) { if (fscanf(g, "%d", &v) != 1) v = 0; fclose(g); } return v; };
    if (rd("hard")) return "blocked by a hardware switch (rfkill hard)";
    if (rd("soft")) return "blocked (rfkill soft)";
  }
  return "";
}
static void setErr(const std::string& e) {
  std::lock_guard<std::mutex> g(g_mx);
  g_err = e;
}
static std::string tail(const std::string& o) {
  std::string t = o;
  while (!t.empty() && (t.back() == '\n' || t.back() == ' ')) t.pop_back();
  size_t p = t.rfind('\n');
  if (p != std::string::npos) t = t.substr(p + 1);
  for (auto& c : t) if ((unsigned char)c < 0x20) c = ' ';
  return t.size() > 120 ? t.substr(0, 120) : t;
}

bool lbtUp() {
  int rc;
  std::string o = bt({"show"}, 5, &rc);
  if (rc != 0 || o.find("Controller") == std::string::npos) {
    std::string why = rc == 127 ? "bluetoothctl is not installed (sudo apt install bluez)"
                      : o.find("No default controller") != std::string::npos ? "no Bluetooth adapter (bluetoothd sees none: is bluetooth.service running, hciuart up?)"
                      : o.find("org.bluez") != std::string::npos || o.find("ccess denied") != std::string::npos || o.find("not authorized") != std::string::npos
                          ? "BlueZ refuses the zigmon-gw user (D-Bus policy): " + tail(o)
                          : "bluetoothctl show: " + (o.empty() ? std::string("no answer (rc ") + std::to_string(rc) + ")" : tail(o));
    setErr(why);
    LOGW("audio", "Bluetooth: %s", why.c_str());
    return false;
  }
  std::string rf = rfkillBlock();
  if (!rf.empty()) {
    // the root helper unblocks it (rfkill unblock bluetooth)
    JsonDocument a;
    char w[100];
    bool ok = gwLinuxHelper("bt-unblock", a.as<JsonObjectConst>(), nullptr, w, sizeof w);
    LOGI("audio", "Bluetooth: the radio was %s; unblocking it: %s", rf.c_str(), ok ? "done" : w);
    if (!ok) { setErr("the Bluetooth radio is " + rf + " and could not be unblocked: " + w); return false; }
  }
  if (field(o, "Powered") != "yes") {
    // right after an unblock bluetoothd powers it up itself: "org.bluez.Error.Busy" means wait and look again
    std::string p;
    bool on = false;
    for (int i = 0; i < 6 && !on; i++) {
      p = bt({"power", "on"}, 5, &rc);
      on = rc == 0 && p.find("Failed") == std::string::npos;
      if (!on) {
        delay(1000);
        on = field(bt({"show"}, 5), "Powered") == "yes";
      }
    }
    LOGI("audio", "Bluetooth: powering the adapter on: %s", on ? "done" : tail(p).c_str());
    if (!on) { setErr("the adapter does not power on: " + tail(p)); return false; }
  }
  if (field(o, "Pairable") != "yes") bt({"pairable", "on"}, 5);
  return true;
}
const char* lbtLastError() {
  static std::string copy;
  std::lock_guard<std::mutex> g(g_mx);
  copy = g_err;
  return copy.c_str();
}

bool lbtInfo(const char* mac, LbtDev* d) {
  if (!validMac(mac)) return false;
  int rc;
  // (1.15.1) 10 s: on the Zero, with Wi-Fi and the BLE modules busy on its one chip, bluetoothctl can take more than 5
  std::string o = bt({"info", up(mac)}, 10, &rc);
  if (rc != 0 || o.find("Device ") == std::string::npos) return false;
  memset(d, 0, sizeof *d);
  d->battery = -1;
  snprintf(d->mac, sizeof d->mac, "%s", up(mac).c_str());
  snprintf(d->name, sizeof d->name, "%s", field(o, "Name").c_str());
  // (1.15.1) no Name: an Alias someone set (BlueZ's default Alias is the address with dashes, dropped below)
  if (!d->name[0]) snprintf(d->name, sizeof d->name, "%s", field(o, "Alias").c_str());
  // "Device AA:BB:CC:DD:EE:FF (random)": a changing LE address (phones, tags, watches), never a classic speaker
  {
    size_t e = o.find('\n');
    d->randomAddr = o.substr(0, e).find("(random)") != std::string::npos;
  }
  d->trusted = field(o, "Trusted") == "yes";
  d->paired = field(o, "Paired") == "yes" || field(o, "Bonded") == "yes";
  d->connected = field(o, "Connected") == "yes";
  d->cod = (uint32_t)strtoul(field(o, "Class").c_str(), nullptr, 16);
  // what it offers: Audio Sink 110b, A2DP 110d, Headset 1108, Handsfree 111e (bluetoothctl's "UUID: Audio Sink (0000110b-...)")
  std::string icon = field(o, "Icon");
  snprintf(d->icon, sizeof d->icon, "%s", icon.c_str());
  {
    // "Battery Percentage: 0x5a (90)"
    std::string b = field(o, "Battery Percentage");
    size_t q = b.find('(');
    if (!b.empty()) d->battery = atoi(q != std::string::npos ? b.c_str() + q + 1 : b.c_str());
    if (d->battery < 0 || d->battery > 100) d->battery = -1;
  }
  d->audioUuid = icon.compare(0, 6, "audio-") == 0 || o.find("0000110b-") != std::string::npos || o.find("0000110d-") != std::string::npos ||
                 o.find("00001108-") != std::string::npos || o.find("0000111e-") != std::string::npos;
  d->kindKnown = d->cod != 0 || !icon.empty() || o.find("UUID: ") != std::string::npos;
  // a name that is only the address ("AA-BB-CC-DD-EE-FF") is no name
  if (strlen(d->name) == 17 && d->name[2] == '-' && d->name[5] == '-') d->name[0] = 0;
  snprintf(d->vendor, sizeof d->vendor, "%s", lbtVendorOf(o, d->mac, d->randomAddr).c_str());
  std::string r = field(o, "RSSI");
  if (!r.empty()) d->rssi = atoi(r.c_str() + (r[0] == '0' && r.find('(') != std::string::npos ? r.find('(') + 1 : 0));
  return true;
}

bool lbtScanStart(int seconds) {
  {
    std::lock_guard<std::mutex> g(g_mx);
    if (g_scanning) return true;
    g_scanning = true;
    g_found.clear();
  }
  std::thread([seconds] {
    setErr("");
    std::map<std::string, LbtDev> f;
    if (lbtUp()) {
      // one discovery of classic Bluetooth and LE together (BlueZ's "auto": a speaker in pairing mode answers the
      // inquiry part), bounded to 12 s and switched off after - a long inquiry can upset the Zero's shared Wi-Fi and
      // Bluetooth chip. The list grows while it runs (every 3 s), names and classes filled in as BlueZ learns them.
      int br = seconds < 10 ? 10 : seconds > 12 ? 12 : seconds;
      LOGI("audio", "Bluetooth: scanning for %d s (classic and LE)", br);
      std::atomic<bool> done{false};
      int rc = -1;
      std::string o;
      std::thread scan([&] {
        o = bt({"--timeout", std::to_string(br), "scan", "on"}, br + 5, &rc);
        bt({"scan", "off"}, 5);
        done = true;
      });
      auto snapshot = [&f]() {
        for (auto& d : devices(bt({"devices"}, 5))) {
          auto it = f.find(d.first);
          if (it != f.end() && it->second.name[0] && it->second.kindKnown) continue;   // known already
          LbtDev x;
          if (!lbtInfo(d.first.c_str(), &x)) continue;
          // (1.15.1) BlueZ drops RSSI once the discovery ends: a device read again after it keeps what it was heard at
          if (it != f.end()) {
            if (!x.rssi) x.rssi = it->second.rssi;
            if (!x.name[0]) snprintf(x.name, sizeof x.name, "%s", it->second.name);
            if (!x.vendor[0]) snprintf(x.vendor, sizeof x.vendor, "%s", it->second.vendor);
          }
          f[x.mac] = x;
        }
        std::lock_guard<std::mutex> g(g_mx);
        g_found = f;
      };
      while (!done) {
        for (int i = 0; i < 30 && !done; i++) delay(100);
        snapshot();
      }
      scan.join();
      snapshot();
      if (o.find("Failed to start discovery") != std::string::npos || o.find("org.bluez.Error") != std::string::npos) {
        setErr("the scan did not start: " + tail(o));
        LOGW("audio", "Bluetooth: the scan did not start: %s", tail(o).c_str());
      }
      int audio = 0;
      for (auto& kv : f) audio += kv.second.audioUuid || ((kv.second.cod >> 8) & 0x1F) == 4;
      LOGI("audio", "Bluetooth: the scan ended (rc %d): %u device(s), %d audio", rc, (unsigned)f.size(), audio);
    }
    std::lock_guard<std::mutex> g(g_mx);
    g_found = f;
    g_scanning = false;
  }).detach();
  return true;
}
bool lbtScanning() { std::lock_guard<std::mutex> g(g_mx); return g_scanning; }
int lbtFound(LbtDev* out, int max) {
  std::lock_guard<std::mutex> g(g_mx);
  int n = 0;
  for (auto& kv : g_found) { if (n >= max) break; out[n++] = kv.second; }
  return n;
}
// (1.15.0) the Audio page asks every 5 s: the list is read from bluetoothctl at most every 10 s (a pair, a forget or a
// connect reads it afresh), not a handful of bluetoothctl runs on every poll
static std::vector<LbtDev> g_paired;
static unsigned long g_pairedAt = 0;
static bool g_pairedOk = false;
static unsigned g_pairedGen = 0;   // (1.15.0, the third bug hunt) a look that began before a pair or a forget keeps nothing
static void pairedStale() { std::lock_guard<std::mutex> g(g_mx); g_pairedOk = false; g_pairedGen++; }
// (1.15.1) a "devices" list answered: its lines, or bluetoothctl's own words that there are none. A run that timed out
// (the Zero's chip busy with Wi-Fi), was killed or did not start is not an answer
static bool listAnswered(const std::string& o, int rc) { return rc == 0 || o.find("Device ") != std::string::npos; }
int lbtPaired(LbtDev* out, int max, bool* stale) {
  unsigned gen;
  if (stale) *stale = false;
  {
    std::lock_guard<std::mutex> g(g_mx);
    gen = g_pairedGen;
    if (g_pairedOk && millis() - g_pairedAt < 10000) {
      int n = 0;
      for (auto& x : g_paired) { if (n >= max) break; out[n++] = x; }
      return n;
    }
  }
  // the paired ones and the trusted ones (a speaker trusted when paired; BlueZ 5.65+ "devices Paired", before it
  // "paired-devices"), each read once; 10 s each: the Zero's one chip does Wi-Fi and Bluetooth and can be slow
  int rc1 = -1, rc2 = -1;
  std::string o = bt({"devices", "Paired"}, 10, &rc1);
  if (o.find("Device ") == std::string::npos && (o.find("nvalid") != std::string::npos || o.find("nknown") != std::string::npos))
    o = bt({"paired-devices"}, 10, &rc1);   // BlueZ before 5.65
  std::string t = listAnswered(o, rc1) ? bt({"devices", "Trusted"}, 10, &rc2) : std::string();
  if (!listAnswered(o, rc1)) {
    // no answer: the last good list (marked stale), never "nothing paired"
    LOGW("audio", "Bluetooth: the paired list did not come (rc %d): the last one kept", rc1);
    std::lock_guard<std::mutex> g(g_mx);
    if (stale) *stale = true;
    int n = 0;
    for (auto& x : g_paired) { if (n >= max) break; out[n++] = x; }
    return n;
  }
  std::vector<std::pair<std::string, std::string>> all = devices(o);
  if (t.find("Invalid") == std::string::npos)
    for (auto& d : devices(t)) {
      bool have = false;
      for (auto& a : all) have = have || a.first == d.first;
      if (!have) all.push_back(d);
    }
  std::vector<LbtDev> before;
  {
    std::lock_guard<std::mutex> g(g_mx);
    before = g_paired;
  }
  std::vector<LbtDev> got;
  for (auto& d : all) {
    if (got.size() >= 16) break;
    LbtDev x;
    if (!lbtInfo(d.first.c_str(), &x)) {
      // its info did not come: what was known of it, else its name from the list
      bool had = false;
      for (auto& b : before) if (!strcasecmp(b.mac, d.first.c_str())) { x = b; had = true; }
      if (!had) {
        memset(&x, 0, sizeof x);
        x.battery = -1;
        snprintf(x.mac, sizeof x.mac, "%s", d.first.c_str());
        snprintf(x.name, sizeof x.name, "%s", d.second.c_str());
        x.paired = true;
      }
    }
    if (!x.name[0]) snprintf(x.name, sizeof x.name, "%s", d.second.c_str());
    if (strlen(x.name) == 17 && x.name[2] == '-' && x.name[5] == '-') x.name[0] = 0;
    got.push_back(x);
  }
  int n = 0;
  for (auto& x : got) { if (n >= max) break; out[n++] = x; }
  std::lock_guard<std::mutex> g(g_mx);
  if (gen != g_pairedGen) return n;   // a pair or a forget came meanwhile: the next look reads it afresh
  g_paired = got;
  g_pairedAt = millis();
  g_pairedOk = true;
  return n;
}
static bool lbtPairRun(const char* mac, char* why, size_t cap);
bool lbtPair(const char* mac, char* why, size_t cap) {
  if (!validMac(mac)) { snprintf(why, cap, "not a Bluetooth address"); return false; }
  pairedStale();
  bool ok = lbtPairRun(mac, why, cap);
  pairedStale();   // (1.15.0) whatever the pair ended as: the polls during it kept the old list
  return ok;
}
static bool lbtPairRun(const char* mac, char* why, size_t cap) {
  lbtUp();
  std::string m = up(mac);
  LbtDev d;
  bool known = lbtInfo(m.c_str(), &d);
  if (!known) {   // paired by its address: BlueZ must have heard it once - a short scan (bounded, switched off after)
    LOGI("audio", "Bluetooth: %s is not known yet: a 10 s scan first", m.c_str());
    bt({"--timeout", "10", "scan", "on"}, 15);
    bt({"scan", "off"}, 5);
    if (!lbtInfo(m.c_str(), &d)) { snprintf(why, cap, "the speaker was not heard (on, in pairing mode, near?)"); return false; }
  }
  bool paired = d.paired;
  if (!paired) {
    int rc;
    std::string o = bt({"--agent", "NoInputNoOutput", "--timeout", "30", "pair", m}, 40, &rc);
    if (o.find("Pairing successful") == std::string::npos && !(lbtInfo(m.c_str(), &d) && d.paired)) {
      snprintf(why, cap, "the speaker did not pair (is it in pairing mode?)");
      return false;
    }
  }
  bt({"trust", m}, 5);
  if (!lbtConnect(m.c_str(), 20)) { snprintf(why, cap, "paired, but it did not connect (is it on, not connected elsewhere?)"); return false; }
  return true;
}
bool lbtForget(const char* mac) {
  if (!validMac(mac)) return false;
  int rc;
  bt({"remove", up(mac)}, 10, &rc);
  pairedStale();
  return rc == 0;
}
bool lbtConnected(const char* mac) {
  LbtDev d;
  return lbtInfo(mac, &d) && d.connected;
}
// (1.15.1) the Audio page's Disconnect: the link let go, the pairing kept
bool lbtDisconnect(const char* mac) {
  if (!validMac(mac)) return false;
  bt({"disconnect", up(mac)}, 10);
  pairedStale();
  return !lbtConnected(mac);
}
bool lbtConnect(const char* mac, int timeoutS) {
  if (!validMac(mac)) return false;
  if (lbtConnected(mac)) return true;
  bt({"--timeout", std::to_string(timeoutS), "connect", up(mac)}, timeoutS + 5);
  pairedStale();
  return lbtConnected(mac);
}
