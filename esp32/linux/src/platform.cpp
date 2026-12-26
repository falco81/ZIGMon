// (Pi) The process: main() (Arduino's setup() and loop()), a clean restart, the reset reason, memory, the MAC, the
// data folder. The service runs unprivileged (zigmon-gw user, systemd: AmbientCapabilities=CAP_NET_BIND_SERVICE).
#include <Arduino.h>
#include <esp_system.h>

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

#include "linux_platform.h"

void setup();
void loop();
void gwLinuxFirstboot();

static char** g_argv = nullptr;
static std::string g_data;
static esp_reset_reason_t g_reason = ESP_RST_POWERON;
static std::atomic<bool> g_stop{false};

const char* gwLinuxDataDir() { return g_data.c_str(); }
const char* gwLinuxIface() {
  static std::string ifc;
  if (ifc.empty()) {
    const char* e = getenv("ZGW_IFACE");
    if (e && *e) ifc = e;
    else {
      FILE* f = fopen("/proc/net/route", "r");
      char line[256], name[64];
      unsigned long dst = 1;
      if (f) {
        if (fgets(line, sizeof line, f)) {}
        while (fgets(line, sizeof line, f))
          if (sscanf(line, "%63s %lx", name, &dst) == 2 && dst == 0) { ifc = name; break; }
        fclose(f);
      }
      if (ifc.empty()) ifc = "wlan0";
    }
  }
  return ifc.c_str();
}
static int envPort(const char* name, int dflt) {
  const char* e = getenv(name);
  return e && *e ? atoi(e) : dflt;
}
int gwLinuxPortSecure(int dflt) { return envPort("ZGW_HTTPS_PORT", dflt); }
int gwLinuxPortPlain(int dflt) { return envPort("ZGW_HTTP_PORT", dflt); }

uint64_t meminfo(const char* key) {
  FILE* f = fopen("/proc/meminfo", "r");
  if (!f) return 0;
  char k[64];
  unsigned long long v = 0, out = 0;
  while (fscanf(f, "%63s %llu kB\n", k, &v) == 2)
    if (strncmp(k, key, strlen(key)) == 0 && k[strlen(key)] == ':') { out = v * 1024ULL; break; }
  fclose(f);
  return out;
}
uint64_t gwLinuxMemAvailable() { return meminfo("MemAvailable"); }
uint64_t gwLinuxMemTotal() { return meminfo("MemTotal"); }
const char* gwLinuxKernel() {
  static char b[96];
  if (!b[0]) {
    struct utsname u;
    if (uname(&u) == 0) snprintf(b, sizeof b, "%s %s", u.sysname, u.release);
    else snprintf(b, sizeof b, "Linux");
  }
  return b;
}
void gwLinuxMac(uint8_t mac[6]) {
  char path[128];
  snprintf(path, sizeof path, "/sys/class/net/%s/address", gwLinuxIface());
  FILE* f = fopen(path, "r");
  unsigned m[6];
  if (f) {
    int n = fscanf(f, "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]);
    fclose(f);
    if (n == 6 && (m[0] | m[1] | m[2] | m[3] | m[4] | m[5])) {
      for (int i = 0; i < 6; i++) mac[i] = (uint8_t)m[i];
      return;
    }
  }
  // no such interface (a container, tests): stable bytes from /etc/machine-id, locally administered
  memset(mac, 0, 6);
  f = fopen("/etc/machine-id", "r");
  char id[64] = "";
  if (f) { if (!fgets(id, sizeof id, f)) id[0] = 0; fclose(f); }
  uint32_t h = 2166136261u;
  for (const char* p = id; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
  const char* salt = getenv("ZGW_MAC_SALT");   // tests: two gateways on one machine
  for (const char* p = salt ? salt : ""; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
  mac[0] = 0x02; mac[1] = 0x5a;
  mac[2] = (uint8_t)(h >> 24); mac[3] = (uint8_t)(h >> 16); mac[4] = (uint8_t)(h >> 8); mac[5] = (uint8_t)h;
}

static std::string dataFile(const char* name) { return g_data + "/" + name; }

esp_reset_reason_t esp_reset_reason(void) { return g_reason; }

[[noreturn]] void gwLinuxRestart() {
  gwLinuxNvsFlush();
  FILE* f = fopen(dataFile("reset-reason").c_str(), "w");
  if (f) { fputs("sw\n", f); fclose(f); }
  unlink(dataFile("running").c_str());
  fflush(stdout);
  // close everything but the console, then become a fresh copy of ourselves
  DIR* d = opendir("/proc/self/fd");
  if (d) {
    int keep = dirfd(d);
    struct dirent* e;
    while ((e = readdir(d)))
      if (e->d_name[0] != '.') { int fd = atoi(e->d_name); if (fd > 2 && fd != keep) close(fd); }
    closedir(d);
  }
  execv("/proc/self/exe", g_argv);
  _exit(3);   // systemd (Restart=always) starts it again
}
void esp_restart(void) { gwLinuxRestart(); }

static void onSignal(int) { g_stop = true; }

int main(int argc, char** argv) {
  g_argv = argv;
  const char* d = getenv("ZGW_DATA");
  g_data = d && *d ? d : "/var/lib/zigmon-gw";
  for (int i = 1; i < argc; i++)
    if (!strcmp(argv[i], "--data") && i + 1 < argc) g_data = argv[++i];
  mkdir(g_data.c_str(), 0700);
  // why the last run ended: a restart we asked for, a crash (the running mark left behind), else a power-on
  FILE* f = fopen(dataFile("reset-reason").c_str(), "r");
  if (f) { g_reason = ESP_RST_SW; fclose(f); unlink(dataFile("reset-reason").c_str()); }
  else if (access(dataFile("running").c_str(), F_OK) == 0) g_reason = ESP_RST_PANIC;
  f = fopen(dataFile("running").c_str(), "w");
  if (f) fclose(f);
  signal(SIGPIPE, SIG_IGN);
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = onSignal;
  sigaction(SIGTERM, &sa, nullptr);
  sigaction(SIGINT, &sa, nullptr);
  setvbuf(stdout, nullptr, _IOLBF, 0);
  setup();
  gwLinuxFirstboot();   // the SD card's first start settings, once (firstboot.cpp)
  while (!g_stop) loop();
  gwLinuxNvsFlush();
  unlink(dataFile("running").c_str());
  return 0;
}
