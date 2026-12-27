// (Pi) What the Raspberry Pi itself is and has, for the Overview, the System page and the CLI's `mem`: the model
// (the device tree's), the architecture, the kernel and OS, RAM and swap (/proc/meminfo), this program's own memory
// (VmRSS, VmHWM), its threads, the load, the CPU temperature, the SD card's use (/ and the data folder), the time zone
// (the system's IANA name) and how long the Pi and the service have been up.
#include <Arduino.h>
#include <ArduinoJson.h>

#include <ftw.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <cmath>
#include <cstring>
#include <string>

#include "core_pins.h"
#include "linux_platform.h"

namespace {
uint64_t g_dataBytes = 0;
int addSize(const char*, const struct stat* st, int type, struct FTW*) {
  if (type == FTW_F) g_dataBytes += (uint64_t)st->st_size;
  return 0;
}
std::string readFile(const char* p, size_t max = 4096) {
  FILE* f = fopen(p, "r");
  if (!f) return "";
  std::string s(max, '\0');
  size_t n = fread(&s[0], 1, max, f);
  fclose(f);
  s.resize(n);
  while (!s.empty() && (s.back() == '\n' || s.back() == '\0')) s.pop_back();
  return s;
}
uint64_t meminfoKb(const std::string& text, const char* key) {
  size_t p = text.find(std::string("\n") + key + ":");
  if (p == std::string::npos && text.compare(0, strlen(key), key) == 0) p = 0; else if (p != std::string::npos) p++;
  if (p == std::string::npos) return 0;
  return strtoull(text.c_str() + p + strlen(key) + 1, nullptr, 10);
}
}  // namespace

void gwLinuxHostJson(JsonObject o) {
  std::string model = readFile("/proc/device-tree/model");
  struct utsname u;
  uname(&u);
  o["model"] = model.empty() ? "Linux computer" : model.c_str();
  o["arch"] = u.machine;
  o["kernel"] = u.release;
  std::string osr = readFile("/etc/os-release");
  size_t p = osr.find("PRETTY_NAME=");
  if (p != std::string::npos) {
    size_t e = osr.find('\n', p);
    std::string v = osr.substr(p + 12, e == std::string::npos ? std::string::npos : e - p - 12);
    if (v.size() >= 2 && v.front() == '"') v = v.substr(1, v.size() - 2);
    o["os"] = v.c_str();
  }
  std::string mi = readFile("/proc/meminfo", 8192);
  o["ram_total"] = meminfoKb(mi, "MemTotal") * 1024;
  o["ram_avail"] = meminfoKb(mi, "MemAvailable") * 1024;
  o["swap_total"] = meminfoKb(mi, "SwapTotal") * 1024;
  o["swap_free"] = meminfoKb(mi, "SwapFree") * 1024;
  std::string st = readFile("/proc/self/status", 8192);
  o["rss"] = meminfoKb(st, "VmRSS") * 1024;
  o["rss_peak"] = meminfoKb(st, "VmHWM") * 1024;
  o["threads"] = (uint32_t)meminfoKb(st, "Threads");
  double l1 = 0, l5 = 0, l15 = 0;
  if (sscanf(readFile("/proc/loadavg").c_str(), "%lf %lf %lf", &l1, &l5, &l15) == 3) {
    JsonArray l = o["load"].to<JsonArray>();
    l.add(l1); l.add(l5); l.add(l15);
  }
  float t = temperatureRead();
  if (!std::isnan(t)) o["temp_c"] = roundf(t * 10) / 10;
  struct statvfs v;
  if (statvfs("/", &v) == 0) {
    o["disk_total"] = (uint64_t)v.f_blocks * v.f_frsize;
    o["disk_free"] = (uint64_t)v.f_bavail * v.f_frsize;
  }
  if (statvfs(gwLinuxDataDir(), &v) == 0) o["data_free"] = (uint64_t)v.f_bavail * v.f_frsize;
  // the SD card's boot partition (bootfs: config.txt, the kernel) and the gateway's own data folder
  const char* bootDir = access("/boot/firmware/config.txt", F_OK) == 0 ? "/boot/firmware" : "/boot";
  if (statvfs(bootDir, &v) == 0 && v.f_blocks) {
    o["boot_dir"] = bootDir;
    o["boot_total"] = (uint64_t)v.f_blocks * v.f_frsize;
    o["boot_free"] = (uint64_t)v.f_bavail * v.f_frsize;
  }
  g_dataBytes = 0;
  nftw(gwLinuxDataDir(), addSize, 16, FTW_PHYS);
  o["data_size"] = g_dataBytes;
  // the pins the modules hold (the 40-pin header's map on the System page)
  JsonArray cl = o["pins"].to<JsonArray>();
  for (size_t i = 0; i < gw::pins::count(); i++) {
    int pin;
    const char* owner;
    const char* role;
    if (!gw::pins::at(i, &pin, &owner, &role) || pin < 0 || pin > 27) continue;
    JsonObject c = cl.add<JsonObject>();
    c["gpio"] = pin;
    c["owner"] = owner ? owner : "";
    c["role"] = role ? role : "";
  }
  double up = 0;
  if (sscanf(readFile("/proc/uptime").c_str(), "%lf", &up) == 1) o["uptime"] = (uint32_t)up;
  std::string tz = readFile("/etc/timezone");
  if (tz.empty()) {
    char b[256];
    ssize_t n = readlink("/etc/localtime", b, sizeof b - 1);
    if (n > 0) {
      b[n] = 0;
      const char* z = strstr(b, "zoneinfo/");
      if (z) tz = z + 9;
    }
  }
  if (!tz.empty()) o["timezone"] = tz.c_str();
  o["data_dir"] = gwLinuxDataDir();
  o["can_reboot"] = gwLinuxCanReboot();
}

static std::string mb(uint64_t b) { char s[32]; snprintf(s, sizeof s, "%llu MB", (unsigned long long)(b / 1048576)); return s; }

void gwLinuxMemText(Print& p) {
  JsonDocument d;
  JsonObject o = d.to<JsonObject>();
  gwLinuxHostJson(o);
  uint64_t tot = o["ram_total"] | 0ULL, av = o["ram_avail"] | 0ULL;
  p.println("Memory (Linux):");
  p.printf("  RAM       %s available of %s (%s used)\r\n", mb(av).c_str(), mb(tot).c_str(), mb(tot > av ? tot - av : 0).c_str());
  uint64_t st = o["swap_total"] | 0ULL, sf = o["swap_free"] | 0ULL;
  if (st) p.printf("  swap      %s used of %s\r\n", mb(st - sf).c_str(), mb(st).c_str());
  p.printf("  gateway   %s resident, at most %s so far, %u threads\r\n", mb(o["rss"] | 0ULL).c_str(), mb(o["rss_peak"] | 0ULL).c_str(),
           (unsigned)(o["threads"] | 0));
  if (o["load"].is<JsonArray>()) p.printf("  load      %.2f %.2f %.2f\r\n", o["load"][0].as<double>(), o["load"][1].as<double>(), o["load"][2].as<double>());
  if (!o["temp_c"].isNull()) p.printf("  CPU       %.1f C\r\n", o["temp_c"].as<double>());
  if (!o["disk_total"].isNull()) {
    uint64_t dt = o["disk_total"] | 0ULL, df = o["disk_free"] | 0ULL;
    p.printf("  SD card   %s free of %s\r\n", mb(df).c_str(), mb(dt).c_str());
  }
  uint32_t up = o["uptime"] | 0u, mine = (uint32_t)(millis() / 1000);
  p.printf("  up        the Pi %ud %02uh %02um, the gateway %ud %02uh %02um\r\n", up / 86400, up / 3600 % 24, up / 60 % 60,
           mine / 86400, mine / 3600 % 24, mine / 60 % 60);
}
