// (Pi) The process: main() (Arduino's setup() and loop()), a clean restart, the reset reason, memory, the MAC, the
// data folder. The service runs unprivileged (zigmon-gw user, systemd: AmbientCapabilities=CAP_NET_BIND_SERVICE).
#include <Arduino.h>
#include <esp_system.h>

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

#include "linux_platform.h"
#include "core_sys.h"
#include "linux_pihw.h"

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

static std::atomic<int> g_next{(int)LinuxRestart::Service};
void gwLinuxNextRestart(LinuxRestart how) { g_next = (int)how; }
bool gwLinuxCanReboot() { const char* e = getenv("ZGW_REBOOT_SYSTEM"); return e && !strcmp(e, "1"); }

[[noreturn]] void gwLinuxRestart() {
  gwLinuxNvsFlush();
  LinuxRestart how = (LinuxRestart)g_next.load();
  FILE* f = fopen(dataFile("reset-reason").c_str(), "w");
  if (f) { fputs(how == LinuxRestart::Service ? "sw\n" : "reboot\n", f); fclose(f); }
  unlink(dataFile("running").c_str());
  fflush(stdout);
  if (how != LinuxRestart::Service && gwLinuxCanReboot()) {
    int rc = -1;
    gwLinuxRun({"systemctl", how == LinuxRestart::PowerOff ? "poweroff" : "reboot"}, &rc, 20);
    // systemd stops us on the way down (SIGTERM): then out at once - pausing here kept the service up until systemd's
    // stop timeout (90 s) and made a reboot take minutes
    if (rc == 0) {
      while (!g_stop) usleep(50000);
      gwLinuxQuit();
    }
    // refused (no polkit rule): the service at least
  }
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

std::string gwLinuxRun(const std::vector<std::string>& argv, int* rc, int timeoutS) {
  return gwLinuxRunIn(argv, nullptr, rc, timeoutS);
}
// (1.15.0) the same with text on the program's stdin (a secret never on its command line: /proc/*/cmdline is readable
// by every local user)
std::string gwLinuxRunIn(const std::vector<std::string>& argv, const char* input, int* rc, int timeoutS) {
  gw::Unguard ug;   // (1.15.0) a program that takes seconds never holds every plug and light up
  if (rc) *rc = -1;
  int pfd[2], ifd[2] = {-1, -1};
  if (argv.empty() || pipe2(pfd, O_CLOEXEC) != 0) return "";
  if (input && pipe2(ifd, O_CLOEXEC) != 0) { close(pfd[0]); close(pfd[1]); return ""; }
  pid_t pid = fork();
  if (pid < 0) {
    close(pfd[0]); close(pfd[1]);
    if (input) { close(ifd[0]); close(ifd[1]); }
    return "";
  }
  if (pid == 0) {
    dup2(pfd[1], 1);
    dup2(pfd[1], 2);
    if (input) dup2(ifd[0], 0);
    else {
      int nul = open("/dev/null", O_RDONLY);
      if (nul >= 0) dup2(nul, 0);
    }
    std::vector<char*> a;
    for (auto& s : argv) a.push_back(const_cast<char*>(s.c_str()));
    a.push_back(nullptr);
    execvp(a[0], a.data());
    _exit(127);
  }
  close(pfd[1]);
  if (input) {   // small (a password): written at once, then EOF
    close(ifd[0]);
    size_t len = strlen(input), off = 0;
    while (off < len) {
      ssize_t w = write(ifd[1], input + off, len - off);
      if (w <= 0) break;
      off += (size_t)w;
    }
    close(ifd[1]);
  }
  fcntl(pfd[0], F_SETFL, O_NONBLOCK);
  std::string out;
  char b[2048];
  int st = 0;
  bool done = false;
  unsigned long t0 = millis();
  while (!done) {
    ssize_t n;
    while ((n = read(pfd[0], b, sizeof b)) > 0) if (out.size() < 1 << 20) out.append(b, (size_t)n);
    pid_t w = waitpid(pid, &st, WNOHANG);
    if (w == pid) { done = true; break; }
    if (millis() - t0 > (unsigned long)timeoutS * 1000UL) { kill(pid, SIGKILL); waitpid(pid, &st, 0); break; }
    usleep(20000);
  }
  ssize_t n;
  while ((n = read(pfd[0], b, sizeof b)) > 0) out.append(b, (size_t)n);
  close(pfd[0]);
  if (rc && done) *rc = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
  return out;
}

// SIGTERM (systemd stopping the service, a reboot) or SIGINT: the main loop ends; if it does not within 3 s (a module
// busy), SIGALRM's default ends the process anyway
static void onSignal(int) {
  g_stop = true;
  alarm(3);
}
// the way out: the settings on disk, the display dark, no destructors (threads may still run)
[[noreturn]] void gwLinuxQuit() {
  gwLinuxNvsFlush();
  if (pihwOpened()) pihwBacklight(false);
  unlink(dataFile("running").c_str());
  fflush(stdout);
  _exit(0);
}

int main(int argc, char** argv) {
  g_argv = argv;
  const char* d = getenv("ZGW_DATA");
  g_data = d && *d ? d : "/var/lib/zigmon-gw";
  for (int i = 1; i < argc; i++)
    if (!strcmp(argv[i], "--data") && i + 1 < argc) g_data = argv[++i];
  mkdir(g_data.c_str(), 0700);
  gwLinuxStartSlot(argv);   // (Pi) an update's slot, when $ZGW_DATA/fw/boot names another program than this one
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
  gwLinuxSystemSyncStart();   // (helper 3) the system files of this program, when the helper's differ (helper.cpp)
  while (!g_stop) loop();
  gwLinuxQuit();
}
