// (Pi) The rest of ESP-IDF the firmware calls, on Linux: timers, randomness, the chip, memory, errors, the flash and its
// partitions (none: the firmware's updates on the Pi are a signed package, a later milestone), core dumps (none: a crash
// shows in the journal), ping, the network interface's DNS, SNTP (systemd-timesyncd keeps the clock) and the Wi-Fi
// driver's promiscuous mode (not on the Pi's brcmfmac driver).
#include <Arduino.h>
#include <esp_app_desc.h>
#include <esp_chip_info.h>
#include <esp_core_dump.h>
#include <esp_crt_bundle.h>
#include <esp_flash.h>
#include <esp_heap_caps.h>
#include <esp_netif.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_random.h>
#include <esp_sntp.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <lwip/ip_addr.h>
#include <ping/ping_sock.h>

#include <arpa/inet.h>
#include <malloc.h>
#include <sys/random.h>
#include <unistd.h>

#include <atomic>
#include <limits.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <vector>
#include <string>
#include <errno.h>
#include <cstring>
#include <thread>
#include <algorithm>
#include <dirent.h>

#include "gw_config.h"
#include "linux_platform.h"

int64_t esp_timer_get_time(void) { return gwLinuxUptimeUs(); }

void esp_fill_random(void* buf, size_t len) {
  uint8_t* p = (uint8_t*)buf;
  while (len) {
    ssize_t n = getrandom(p, len, 0);
    if (n <= 0) continue;
    p += n;
    len -= (size_t)n;
  }
}
uint32_t esp_random(void) { uint32_t v; esp_fill_random(&v, sizeof v); return v; }

void esp_chip_info(esp_chip_info_t* o) {
  memset(o, 0, sizeof *o);
  o->model = (esp_chip_model_t)0;
  o->cores = (uint8_t)std::thread::hardware_concurrency();
}

const char* esp_err_to_name(esp_err_t c) {
  switch (c) {
    case ESP_OK: return "ESP_OK";
    case ESP_FAIL: return "ESP_FAIL";
    case ESP_ERR_NO_MEM: return "ESP_ERR_NO_MEM";
    case ESP_ERR_INVALID_ARG: return "ESP_ERR_INVALID_ARG";
    case ESP_ERR_INVALID_STATE: return "ESP_ERR_INVALID_STATE";
    case ESP_ERR_INVALID_SIZE: return "ESP_ERR_INVALID_SIZE";
    case ESP_ERR_NOT_FOUND: return "ESP_ERR_NOT_FOUND";
    case ESP_ERR_NOT_SUPPORTED: return "ESP_ERR_NOT_SUPPORTED";
    case ESP_ERR_TIMEOUT: return "ESP_ERR_TIMEOUT";
    case ESP_ERR_NVS_NOT_FOUND: return "ESP_ERR_NVS_NOT_FOUND";
    default: return "ESP_ERR";
  }
}

// ---- memory: the heap is Linux's; "free" is what the kernel says is available -----------------------------------
void* heap_caps_malloc(size_t size, uint32_t) { return malloc(size); }
void* heap_caps_realloc(void* p, size_t size, uint32_t) { return realloc(p, size); }
void* heap_caps_calloc(size_t n, size_t size, uint32_t) { return calloc(n, size); }
void heap_caps_free(void* p) { free(p); }
void* heap_caps_aligned_alloc(size_t a, size_t size, uint32_t) { void* p = nullptr; return posix_memalign(&p, a, size) ? nullptr : p; }
void heap_caps_malloc_extmem_enable(size_t) {}
static size_t clampSz(uint64_t v) { return v > (uint64_t)SIZE_MAX ? SIZE_MAX : (size_t)v; }
size_t heap_caps_get_free_size(uint32_t) { return clampSz(gwLinuxMemAvailable()); }   // one pool: Linux's
size_t heap_caps_get_largest_free_block(uint32_t caps) { return heap_caps_get_free_size(caps); }
size_t heap_caps_get_minimum_free_size(uint32_t caps) { return heap_caps_get_free_size(caps); }
size_t heap_caps_get_total_size(uint32_t) { return clampSz(gwLinuxMemTotal()); }
int heap_caps_register_failed_alloc_callback(esp_alloc_failed_hook_t) { return ESP_OK; }

// ---- core dumps: none (systemd-coredump / the journal has a crash) -------------------------------------------------
esp_err_t esp_core_dump_image_check(void) { return ESP_ERR_NOT_FOUND; }
esp_err_t esp_core_dump_image_get(size_t*, size_t*) { return ESP_ERR_NOT_FOUND; }
esp_err_t esp_core_dump_image_erase(void) { return ESP_OK; }
esp_err_t esp_core_dump_get_panic_reason(char*, size_t) { return ESP_ERR_NOT_FOUND; }
esp_err_t esp_core_dump_get_summary(esp_core_dump_summary_t*) { return ESP_ERR_NOT_FOUND; }

// ---- (Pi) the app: two "partitions", app0 and app1 -------------------------------------------------------------------
// Each is a file, $ZGW_DATA/fw/app0 and app1; $ZGW_DATA/fw/boot names the one to start. The installed program
// (/opt/zigmon-gw/zigmon-gw, put there by install.sh) is app0 while no app0 file was written: it starts the slot boot
// names (gwLinuxStartSlot, from main()). core_ota.cpp does the rest as on the ESP: writes the other slot, checks the
// marker, the chip ("linux"), the board and the SHA-256, sets the boot slot, restarts, keeps the update on trial and
// goes back (NVS rollback) when it does not confirm itself.
static const uint32_t kSlotSize = 64u * 1024u * 1024u;
static esp_partition_t g_part[2] = {
    {nullptr, ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, 0, kSlotSize, 4096, "app0", false, true},
    {nullptr, ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, kSlotSize, kSlotSize, 4096, "app1", false, true}};
static std::string fwDir() { return std::string(gwLinuxDataDir()) + "/fw"; }
static std::string slotFile(int i) { return fwDir() + "/app" + std::to_string(i); }
static int g_running = -1;
// which slot this program is: its own path ($ZGW_DATA/fw/appN), else app0 (the installed program)
static int runningSlot() {
  if (g_running >= 0) return g_running;
  char b[PATH_MAX];
  ssize_t n = readlink("/proc/self/exe", b, sizeof b - 1);
  g_running = 0;
  if (n > 0) {
    b[n] = 0;
    if (std::string(b) == slotFile(1)) g_running = 1;
  }
  return g_running;
}
static std::string readSmall(const std::string& p) {
  FILE* f = fopen(p.c_str(), "r");
  if (!f) return "";
  char b[32] = "";
  if (!fgets(b, sizeof b, f)) b[0] = 0;
  fclose(f);
  std::string s = b;
  while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
  return s;
}
static int bootSlot() {
  std::string b = readSmall(fwDir() + "/boot");
  return b == "app1" ? 1 : b == "app0" ? 0 : runningSlot();
}
// the installed program (install.sh: /opt/zigmon-gw/zigmon-gw; ZGW_BASE for the tests)
static std::string basePath() { const char* b = getenv("ZGW_BASE"); return b && *b ? b : "/opt/zigmon-gw/zigmon-gw"; }
// the file a slot reads from: app0 with no app0 file is the installed program
static std::string slotPath(int i) {
  std::string f = slotFile(i);
  if (access(f.c_str(), F_OK) == 0) return f;
  if (i == 0) return runningSlot() == 0 ? "/proc/self/exe" : access(basePath().c_str(), F_OK) == 0 ? basePath() : "";
  return "";
}
static int idx(const esp_partition_t* p) { return p == &g_part[0] ? 0 : p == &g_part[1] ? 1 : -1; }

static bool writeBoot(int i);
static void writeSmall(const std::string& p, const std::string& v) {
  std::string tmp = p + ".tmp";
  FILE* f = fopen(tmp.c_str(), "w");
  if (!f) return;
  fprintf(f, "%s\n", v.c_str());
  fflush(f);
  fsync(fileno(f));
  fclose(f);
  rename(tmp.c_str(), p.c_str());
}

bool gwLinuxStartSlot(char** argv) {
  // an update not confirmed yet (fw/valid names the last confirmed slot) that keeps failing to come up - a crash before
  // core_ota could revert it - goes back after 3 starts
  int b = bootSlot();
  std::string valid = readSmall(fwDir() + "/valid");
  int v = valid == "app1" ? 1 : 0;
  if (b != v && access(fwDir().c_str(), F_OK) == 0) {
    int tries = atoi(readSmall(fwDir() + "/tries").c_str()) + 1;
    if (tries > 3) {
      fprintf(stderr, "zigmon-gw: app%d did not come up in 3 starts: back to app%d\n", b, v);
      writeBoot(v);
      unlink((fwDir() + "/tries").c_str());
      b = v;
    } else {
      writeSmall(fwDir() + "/tries", std::to_string(tries));
    }
  }
  // the program the boot slot names: its file, or for app0 without one the installed program; started unless it is this
  std::string target = slotFile(b);
  if (access(target.c_str(), X_OK) != 0) target = b == 0 ? basePath() : "";
  char self[PATH_MAX];
  ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
  if (n <= 0 || target.empty()) return false;
  self[n] = 0;
  char real[PATH_MAX];
  if (!realpath(target.c_str(), real) || !strcmp(real, self) || access(real, X_OK) != 0) return false;
  fprintf(stderr, "zigmon-gw: starting app%d (%s)\n", b, real);
  execv(real, argv);
  fprintf(stderr, "zigmon-gw: app%d did not start (%s)\n", b, strerror(errno));
  return false;
}

// (helper 3) which program runs, as the root helper's system-update names it: app0/app1 (a slot file), base (the
// program install.sh put in /opt/zigmon-gw)
const char* gwLinuxRunningSlotName() {
  int r = runningSlot();
  if (r == 1) return "app1";
  return access(slotFile(0).c_str(), F_OK) == 0 ? "app0" : "base";
}

// (helper 3) the firmware.json that names an image (and its signature) beside the slots, as fw/signed-<sha256>.json and
// .json.sig: the root helper checks them itself before it takes the system files from that program. The 4 newest kept.
void gwLinuxStashSigned(const uint8_t* man, size_t manLen, const uint8_t* sig, size_t sigLen, const char* sha) {
  if (!man || !sig || !sha || strlen(sha) != 64 || strspn(sha, "0123456789abcdef") != 64) return;
  mkdir(fwDir().c_str(), 0700);
  std::string base = fwDir() + "/signed-" + sha + ".json";
  auto put = [](const std::string& path, const uint8_t* b, size_t n) {
    std::string tmp = path + ".tmp";
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return false;
    bool ok = write(fd, b, n) == (ssize_t)n && fsync(fd) == 0;
    close(fd);
    return ok && rename(tmp.c_str(), path.c_str()) == 0;
  };
  if (!put(base, man, manLen) || !put(base + ".sig", sig, sigLen)) return;
  // the older ones out: 4 manifests at most (by time)
  std::vector<std::pair<time_t, std::string>> have;
  if (DIR* d = opendir(fwDir().c_str())) {
    while (struct dirent* e = readdir(d)) {
      std::string n = e->d_name;
      if (n.rfind("signed-", 0) != 0 || n.size() != 7 + 64 + 5 || n.compare(n.size() - 5, 5, ".json") != 0) continue;
      struct stat st;
      if (stat((fwDir() + "/" + n).c_str(), &st) == 0) have.push_back({st.st_mtime, n});
    }
    closedir(d);
  }
  std::sort(have.begin(), have.end());
  for (size_t i = 0; i + 4 < have.size(); i++) {
    if (have[i].second == "signed-" + std::string(sha) + ".json") continue;
    unlink((fwDir() + "/" + have[i].second).c_str());
    unlink((fwDir() + "/" + have[i].second + ".sig").c_str());
  }
}

static esp_app_desc_t g_desc;
const esp_app_desc_t* esp_app_get_description(void) {
  if (!g_desc.magic_word) {
    g_desc.magic_word = ESP_APP_DESC_MAGIC_WORD;
    snprintf(g_desc.version, sizeof g_desc.version, "%s", GW_FW_VERSION);
    snprintf(g_desc.project_name, sizeof g_desc.project_name, "ZigmonGateway");
    snprintf(g_desc.time, sizeof g_desc.time, "%s", __TIME__);
    snprintf(g_desc.date, sizeof g_desc.date, "%s", __DATE__);
    snprintf(g_desc.idf_ver, sizeof g_desc.idf_ver, "%s", gwLinuxKernel());
  }
  return &g_desc;
}
int esp_app_get_elf_sha256(char* dst, size_t size) {
  if (size) dst[0] = 0;
  return 0;
}
esp_err_t esp_flash_read(esp_flash_t*, void*, uint32_t, uint32_t) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_flash_get_size(esp_flash_t*, uint32_t* out) { *out = 0; return ESP_OK; }
struct esp_partition_iterator_opaque_ { int at; esp_partition_type_t type; esp_partition_subtype_t sub; std::string label; };
static bool matches(int i, esp_partition_type_t type, esp_partition_subtype_t sub, const char* label) {
  return (type == ESP_PARTITION_TYPE_APP || type == ESP_PARTITION_TYPE_ANY) &&
         (sub == ESP_PARTITION_SUBTYPE_ANY || sub == g_part[i].subtype) && (!label || !strcmp(label, g_part[i].label));
}
const esp_partition_t* esp_partition_find_first(esp_partition_type_t type, esp_partition_subtype_t sub, const char* label) {
  for (int i = 0; i < 2; i++) if (matches(i, type, sub, label)) return &g_part[i];
  return nullptr;
}
esp_partition_iterator_t esp_partition_find(esp_partition_type_t type, esp_partition_subtype_t sub, const char* label) {
  for (int i = 0; i < 2; i++)
    if (matches(i, type, sub, label)) return new esp_partition_iterator_opaque_{i, type, sub, label ? label : ""};
  return nullptr;
}
const esp_partition_t* esp_partition_get(esp_partition_iterator_t it) { return it && it->at < 2 ? &g_part[it->at] : nullptr; }
esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t it) {
  if (!it) return nullptr;
  for (int i = it->at + 1; i < 2; i++)
    if (matches(i, it->type, it->sub, it->label.empty() ? nullptr : it->label.c_str())) { it->at = i; return it; }
  delete it;
  return nullptr;
}
void esp_partition_iterator_release(esp_partition_iterator_t it) { delete it; }
esp_err_t esp_partition_read(const esp_partition_t* p, size_t off, void* dst, size_t n) {
  int i = idx(p);
  if (i < 0) return ESP_ERR_INVALID_ARG;
  std::string f = slotPath(i);
  if (f.empty()) return ESP_ERR_NOT_FOUND;
  int fd = open(f.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return ESP_ERR_NOT_FOUND;
  ssize_t got = pread(fd, dst, n, (off_t)off);
  close(fd);
  if (got < 0) return ESP_FAIL;
  if ((size_t)got < n) memset((char*)dst + got, 0xFF, n - (size_t)got);   // past the end: erased flash
  return ESP_OK;
}

// ---- (Pi) OTA: into the other slot's file ----------------------------------------------------------------------------
struct OtaFile { int fd; int slot; std::string tmp; };
static OtaFile* g_ota = nullptr;
esp_err_t esp_ota_begin(const esp_partition_t* p, size_t, esp_ota_handle_t* out) {
  int i = idx(p);
  if (i < 0 || i == runningSlot()) return ESP_ERR_INVALID_ARG;
  mkdir(fwDir().c_str(), 0700);
  if (g_ota) { close(g_ota->fd); unlink(g_ota->tmp.c_str()); delete g_ota; g_ota = nullptr; }
  std::string tmp = slotFile(i) + ".new";
  int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0700);
  if (fd < 0) return ESP_FAIL;
  g_ota = new OtaFile{fd, i, tmp};
  *out = 1;
  return ESP_OK;
}
esp_err_t esp_ota_write(esp_ota_handle_t, const void* d, size_t n) {
  if (!g_ota) return ESP_ERR_INVALID_STATE;
  const char* p = (const char*)d;
  while (n) {
    ssize_t w = write(g_ota->fd, p, n);
    if (w < 0) { if (errno == EINTR) continue; return errno == ENOSPC ? ESP_ERR_NO_MEM : ESP_FAIL; }
    p += w;
    n -= (size_t)w;
  }
  return ESP_OK;
}
esp_err_t esp_ota_end(esp_ota_handle_t) {
  if (!g_ota) return ESP_ERR_INVALID_STATE;
  OtaFile o = *g_ota;
  delete g_ota;
  g_ota = nullptr;
  bool ok = fsync(o.fd) == 0;
  close(o.fd);
  // the program must be one this processor runs: its ELF header (core_otalogic's linuxImageProblem checked the first chunk)
  if (ok) {
    int fd = open(o.tmp.c_str(), O_RDONLY | O_CLOEXEC);
    unsigned char h[20] = {0};
    ok = fd >= 0 && read(fd, h, sizeof h) == (ssize_t)sizeof h && !memcmp(h, "\x7f" "ELF", 4);
    if (fd >= 0) close(fd);
    if (!ok) { unlink(o.tmp.c_str()); return ESP_ERR_OTA_VALIDATE_FAILED; }
  }
  if (!ok || chmod(o.tmp.c_str(), 0700) != 0 || rename(o.tmp.c_str(), slotFile(o.slot).c_str()) != 0) {
    unlink(o.tmp.c_str());
    return ESP_FAIL;
  }
  return ESP_OK;
}
esp_err_t esp_ota_abort(esp_ota_handle_t) {
  if (g_ota) { close(g_ota->fd); unlink(g_ota->tmp.c_str()); delete g_ota; g_ota = nullptr; }
  return ESP_OK;
}
static bool writeBoot(int i) {
  mkdir(fwDir().c_str(), 0700);
  std::string p = fwDir() + "/boot", tmp = p + ".tmp";
  FILE* f = fopen(tmp.c_str(), "w");
  if (!f) return false;
  fprintf(f, "app%d\n", i);
  fflush(f);
  fsync(fileno(f));
  fclose(f);
  return rename(tmp.c_str(), p.c_str()) == 0;
}
esp_err_t esp_ota_set_boot_partition(const esp_partition_t* p) {
  int i = idx(p);
  if (i < 0) return ESP_ERR_INVALID_ARG;
  if (i == 1 && access(slotFile(1).c_str(), X_OK) != 0) return ESP_ERR_NOT_FOUND;
  return writeBoot(i) ? ESP_OK : ESP_FAIL;
}
const esp_partition_t* esp_ota_get_boot_partition(void) { return &g_part[bootSlot()]; }
const esp_partition_t* esp_ota_get_running_partition(void) { return &g_part[runningSlot()]; }
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) { return &g_part[runningSlot() ? 0 : 1]; }
esp_err_t esp_ota_get_partition_description(const esp_partition_t* p, esp_app_desc_t* d) {
  int i = idx(p);
  if (i < 0) return ESP_ERR_NOT_FOUND;
  if (i == runningSlot()) { *d = *esp_app_get_description(); return ESP_OK; }
  // the other slot: its marker's version (ZGWFW1|version|...)
  std::string f = slotPath(i);
  FILE* fp = f.empty() ? nullptr : fopen(f.c_str(), "rb");
  if (!fp) return ESP_ERR_NOT_FOUND;
  static const char kMark[] = "ZGWFW1|";
  std::vector<char> buf(1 << 16);
  std::string carry;
  bool found = false;
  size_t n;
  while (!found && (n = fread(buf.data(), 1, buf.size(), fp)) > 0) {
    std::string chunk = carry + std::string(buf.data(), n);
    size_t at = chunk.find(kMark);
    if (at != std::string::npos && chunk.size() - at > 40) {
      size_t v0 = at + 7, v1 = chunk.find('|', v0);
      if (v1 != std::string::npos && v1 - v0 < sizeof d->version) {
        memset(d, 0, sizeof *d);
        d->magic_word = ESP_APP_DESC_MAGIC_WORD;
        memcpy(d->version, chunk.data() + v0, v1 - v0);
        snprintf(d->project_name, sizeof d->project_name, "ZigmonGateway");
        found = true;
      }
    }
    carry = chunk.size() > 64 ? chunk.substr(chunk.size() - 64) : chunk;
  }
  fclose(fp);
  return found ? ESP_OK : ESP_ERR_NOT_FOUND;
}
esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) {   // confirmed: the slot the starter keeps
  mkdir(fwDir().c_str(), 0700);
  writeSmall(fwDir() + "/valid", std::string("app") + std::to_string(runningSlot()));
  unlink((fwDir() + "/tries").c_str());
  return ESP_OK;
}
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot(void) {
  int back = runningSlot() ? 0 : 1;
  if (back == 1 && access(slotFile(1).c_str(), X_OK) != 0) return ESP_ERR_NOT_FOUND;
  if (!writeBoot(back)) return ESP_FAIL;
  gwLinuxNextRestart(LinuxRestart::Service);
  gwLinuxRestart();
  return ESP_FAIL;
}
const esp_partition_t* esp_ota_get_last_invalid_partition(void) { return nullptr; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t* p, esp_ota_img_states_t* s) {
  int i = idx(p);
  if (i < 0) return ESP_ERR_NOT_FOUND;
  *s = ESP_OTA_IMG_VALID;   // the trial and the rollback are core_ota's (NVS)
  return slotPath(i).empty() ? ESP_ERR_NOT_FOUND : ESP_OK;
}
bool esp_ota_check_rollback_is_possible(void) { return access(slotFile(runningSlot() ? 0 : 1).c_str(), X_OK) == 0 || runningSlot() == 1; }

// ---- ping: ICMP echo over an unprivileged ping socket (SOCK_DGRAM, IPPROTO_ICMP: net.ipv4.ping_group_range) ------
#include <netinet/ip_icmp.h>
#include <poll.h>
#include <sys/socket.h>
struct PingSess {
  esp_ping_config_t cfg;
  esp_ping_callbacks_t cb;
  int fd = -1;
  std::atomic<bool> stop{false}, ended{false}, deleteAsked{false};
  uint32_t seq = 0, req = 0, rep = 0, gap = 0, ttl = 64, total = 0;
};
esp_ping_config_t esp_ping_default_config_stub(void) {
  esp_ping_config_t c;
  memset(&c, 0, sizeof c);
  c.count = 5; c.interval_ms = 1000; c.timeout_ms = 1000; c.data_size = 56; c.ttl = 64;
  return c;
}
esp_err_t esp_ping_new_session(const esp_ping_config_t* c, const esp_ping_callbacks_t* cb, esp_ping_handle_t* out) {
  int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_ICMP);
  if (fd < 0) return ESP_ERR_NOT_SUPPORTED;   // not allowed for this user (net.ipv4.ping_group_range)
  auto* s = new PingSess();
  s->cfg = *c;
  s->cb = *cb;
  s->fd = fd;
  *out = s;
  return ESP_OK;
}
esp_err_t esp_ping_start(esp_ping_handle_t h) {
  auto* s = (PingSess*)h;
  if (!s) return ESP_ERR_INVALID_ARG;
  std::thread([s] {
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = s->cfg.target_addr.u_addr.ip4.addr;
    uint32_t n = s->cfg.count ? s->cfg.count : 0xFFFFFFFFu;
    int64_t t0 = gwLinuxUptimeUs();
    for (uint32_t i = 0; i < n && !s->stop; i++) {
      uint8_t pkt[8 + 64];
      memset(pkt, 0, sizeof pkt);
      size_t len = 8 + (s->cfg.data_size < 64 ? s->cfg.data_size : 64);
      struct icmphdr* ic = (struct icmphdr*)pkt;
      ic->type = ICMP_ECHO;
      ic->un.echo.sequence = htons((uint16_t)++s->seq);
      int64_t sent = gwLinuxUptimeUs();
      s->req++;
      bool got = false;
      if (sendto(s->fd, pkt, len, 0, (struct sockaddr*)&to, sizeof to) >= 0) {
        int64_t until = sent + (int64_t)s->cfg.timeout_ms * 1000;
        while (!got && gwLinuxUptimeUs() < until) {
          struct pollfd p = {s->fd, POLLIN, 0};
          int left = (int)((until - gwLinuxUptimeUs()) / 1000);
          if (poll(&p, 1, left > 0 ? left : 0) <= 0) break;
          uint8_t in[256];
          ssize_t r = recv(s->fd, in, sizeof in, 0);
          if (r >= 8 && ((struct icmphdr*)in)->type == ICMP_ECHOREPLY && ntohs(((struct icmphdr*)in)->un.echo.sequence) == s->seq) got = true;
        }
      }
      if (got) {
        s->rep++;
        s->gap = (uint32_t)((gwLinuxUptimeUs() - sent) / 1000);
        if (s->cb.on_ping_success) s->cb.on_ping_success(s, s->cb.cb_args);
      } else if (s->cb.on_ping_timeout) {
        s->cb.on_ping_timeout(s, s->cb.cb_args);
      }
      if (i + 1 < n && !s->stop) usleep((useconds_t)s->cfg.interval_ms * 1000u);
    }
    s->total = (uint32_t)((gwLinuxUptimeUs() - t0) / 1000);
    if (s->cb.on_ping_end) s->cb.on_ping_end(s, s->cb.cb_args);
    s->ended = true;
    if (s->deleteAsked) { close(s->fd); delete s; }
  }).detach();
  return ESP_OK;
}
esp_err_t esp_ping_delete_session(esp_ping_handle_t h) {
  auto* s = (PingSess*)h;
  if (!s) return ESP_ERR_INVALID_ARG;
  s->stop = true;
  if (s->ended || !s->req) { close(s->fd); delete s; }   // not running (or not started): now
  else s->deleteAsked = true;                           // from its end callback: freed once it returns
  return ESP_OK;
}
esp_err_t esp_ping_stop(esp_ping_handle_t h) { auto* s = (PingSess*)h; if (s) s->stop = true; return ESP_OK; }
esp_err_t esp_ping_get_profile(esp_ping_handle_t h, esp_ping_profile_t prof, void* data, uint32_t size) {
  auto* s = (PingSess*)h;
  if (!s || size < 4) return ESP_ERR_INVALID_ARG;
  uint32_t v = 0;
  switch (prof) {
    case ESP_PING_PROF_SEQNO: v = s->seq; break;
    case ESP_PING_PROF_TTL: v = s->ttl; break;
    case ESP_PING_PROF_REQUEST: v = s->req; break;
    case ESP_PING_PROF_REPLY: v = s->rep; break;
    case ESP_PING_PROF_TIMEGAP: v = s->gap; break;
    case ESP_PING_PROF_DURATION: v = s->total; break;
    case ESP_PING_PROF_SIZE: v = s->cfg.data_size; break;
    default: return ESP_ERR_INVALID_ARG;
  }
  memcpy(data, &v, 4);
  return ESP_OK;
}

int ipaddr_aton(const char* cp, ip_addr_t* addr) {
  struct in_addr a;
  if (!cp || inet_pton(AF_INET, cp, &a) != 1) return 0;
  memset(addr, 0, sizeof *addr);
  addr->u_addr.ip4.addr = a.s_addr;
  addr->type = 0;
  return 1;
}

// ---- the network interface: Linux (NetworkManager / dhcpcd) owns addresses and DNS --------------------------------
uint32_t esp_netif_htonl(uint32_t x) { return htonl(x); }
esp_netif_t* esp_netif_get_handle_from_ifkey(const char*) { return nullptr; }
esp_err_t esp_netif_set_dns_info(esp_netif_t*, esp_netif_dns_type_t, esp_netif_dns_info_t*) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_netif_get_dns_info(esp_netif_t*, esp_netif_dns_type_t, esp_netif_dns_info_t*) { return ESP_ERR_NOT_SUPPORTED; }

// ---- SNTP: the system keeps the clock; the firmware's callback is told once it is set -----------------------------
static sntp_sync_time_cb_t g_sntpCb = nullptr;
static uint32_t g_sntpMs = 3600000;
void sntp_set_time_sync_notification_cb(sntp_sync_time_cb_t cb) {
  g_sntpCb = cb;
  if (!cb) return;
  std::thread([] {
    for (int i = 0; i < 600; i++) {
      if (time(nullptr) > GW_CLOCK_VALID_FROM) {
        struct timeval tv;
        gettimeofday(&tv, nullptr);
        if (g_sntpCb) g_sntpCb(&tv);
        return;
      }
      sleep(1);
    }
  }).detach();
}
void sntp_set_sync_interval(uint32_t ms) { g_sntpMs = ms; }
uint32_t sntp_get_sync_interval(void) { return g_sntpMs; }

// ---- the Wi-Fi driver's promiscuous mode: brcmfmac has no monitor mode without a patched firmware (nexmon) ---------
extern "C" {
esp_err_t esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_wifi_set_promiscuous(bool en) { return en ? ESP_ERR_NOT_SUPPORTED : ESP_OK; }
esp_err_t esp_wifi_get_promiscuous(bool* en) { *en = false; return ESP_OK; }
esp_err_t esp_wifi_set_promiscuous_filter(const wifi_promiscuous_filter_t*) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_wifi_set_promiscuous_ctrl_filter(const wifi_promiscuous_filter_t*) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_wifi_set_channel(uint8_t, wifi_second_chan_t) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_wifi_get_channel(uint8_t* p, wifi_second_chan_t* s) { *p = 0; *s = WIFI_SECOND_CHAN_NONE; return ESP_OK; }
esp_err_t esp_wifi_get_country(wifi_country_t* c) {
  memset(c, 0, sizeof *c);
  snprintf(c->cc, sizeof c->cc, "01");
  c->schan = 1;
  c->nchan = 13;
  return ESP_OK;
}
}

esp_err_t esp_crt_bundle_attach(void*) { return ESP_OK; }   // the client code loads the system's CA store itself

#include <esp_mac.h>
esp_err_t esp_read_mac(uint8_t* mac, esp_mac_type_t type) {
  gwLinuxMac(mac);
  if (type == ESP_MAC_BT) mac[5] = (uint8_t)(mac[5] + 2);   // as on an ESP: the Bluetooth address follows Wi-Fi's
  return ESP_OK;
}
