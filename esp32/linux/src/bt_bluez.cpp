// (Pi) The Bluetooth speaker or headset for the audio module, through BlueZ's bluetoothctl (the zigmon-gw user is in
// the bluetooth group, which BlueZ's D-Bus policy lets drive it): power on, scan, pair with a speaker (no PIN:
// NoInputNoOutput, as speakers pair), trust it (it may reconnect by itself), connect, forget. The sound itself goes
// through bluez-alsa (bluealsa: an ALSA device per connected speaker), see audio_alsa.cpp.
#include <Arduino.h>

#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "linux_audio.h"
#include "linux_platform.h"

namespace {

std::mutex g_mx;
std::map<std::string, LbtDev> g_found;
bool g_scanning = false;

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

bool lbtUp() {
  int rc;
  std::string o = bt({"show"}, 5, &rc);
  if (rc != 0 || o.find("Controller") == std::string::npos) return false;
  if (field(o, "Powered") != "yes") bt({"power", "on"}, 5);
  return true;
}

bool lbtInfo(const char* mac, LbtDev* d) {
  if (!validMac(mac)) return false;
  int rc;
  std::string o = bt({"info", up(mac)}, 5, &rc);
  if (rc != 0 || o.find("Device ") == std::string::npos) return false;
  memset(d, 0, sizeof *d);
  snprintf(d->mac, sizeof d->mac, "%s", up(mac).c_str());
  snprintf(d->name, sizeof d->name, "%s", field(o, "Name").c_str());
  d->paired = field(o, "Paired") == "yes";
  d->connected = field(o, "Connected") == "yes";
  d->cod = (uint32_t)strtoul(field(o, "Class").c_str(), nullptr, 16);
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
    lbtUp();
    std::string o = bt({"--timeout", std::to_string(seconds), "scan", "on"}, seconds + 10);
    std::map<std::string, LbtDev> f;
    for (auto& d : devices(bt({"devices"}, 5))) {
      LbtDev x;
      if (!lbtInfo(d.first.c_str(), &x)) continue;
      if (!x.name[0]) snprintf(x.name, sizeof x.name, "%s", d.second.c_str());
      f[x.mac] = x;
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
int lbtPaired(LbtDev* out, int max) {
  std::string o = bt({"devices", "Paired"}, 5);
  if (o.find("Device ") == std::string::npos) o = bt({"paired-devices"}, 5);   // BlueZ before 5.65
  int n = 0;
  for (auto& d : devices(o)) {
    if (n >= max) break;
    LbtDev x;
    if (!lbtInfo(d.first.c_str(), &x)) { memset(&x, 0, sizeof x); snprintf(x.mac, sizeof x.mac, "%s", d.first.c_str()); snprintf(x.name, sizeof x.name, "%s", d.second.c_str()); x.paired = true; }
    out[n++] = x;
  }
  return n;
}
bool lbtPair(const char* mac, char* why, size_t cap) {
  if (!validMac(mac)) { snprintf(why, cap, "not a Bluetooth address"); return false; }
  lbtUp();
  std::string m = up(mac);
  LbtDev d;
  bool paired = lbtInfo(m.c_str(), &d) && d.paired;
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
  return rc == 0;
}
bool lbtConnected(const char* mac) {
  LbtDev d;
  return lbtInfo(mac, &d) && d.connected;
}
bool lbtConnect(const char* mac, int timeoutS) {
  if (!validMac(mac)) return false;
  if (lbtConnected(mac)) return true;
  bt({"--timeout", std::to_string(timeoutS), "connect", up(mac)}, timeoutS + 5);
  return lbtConnected(mac);
}
