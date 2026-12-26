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
#include <cstring>
#include <thread>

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

// ---- the app: one "partition" standing for the installed program ---------------------------------------------------
static esp_partition_t g_app = {nullptr, ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, 0, 0, 4096, "app0", false, true};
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
struct esp_partition_iterator_opaque_ { bool done; };
const esp_partition_t* esp_partition_find_first(esp_partition_type_t type, esp_partition_subtype_t sub, const char* label) {
  if ((type == ESP_PARTITION_TYPE_APP || type == ESP_PARTITION_TYPE_ANY) &&
      (sub == ESP_PARTITION_SUBTYPE_ANY || sub == g_app.subtype) && (!label || !strcmp(label, g_app.label)))
    return &g_app;
  return nullptr;
}
esp_partition_iterator_t esp_partition_find(esp_partition_type_t type, esp_partition_subtype_t sub, const char* label) {
  if (!esp_partition_find_first(type, sub, label)) return nullptr;
  auto* it = new esp_partition_iterator_opaque_();
  it->done = false;
  return it;
}
const esp_partition_t* esp_partition_get(esp_partition_iterator_t it) { return it && !it->done ? &g_app : nullptr; }
esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t it) { delete it; return nullptr; }
void esp_partition_iterator_release(esp_partition_iterator_t it) { delete it; }
esp_err_t esp_partition_read(const esp_partition_t*, size_t, void*, size_t) { return ESP_ERR_NOT_SUPPORTED; }

// ---- OTA: not this way on the Pi (a signed package and an updater: a later milestone) ------------------------------
esp_err_t esp_ota_begin(const esp_partition_t*, size_t, esp_ota_handle_t*) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_ota_write(esp_ota_handle_t, const void*, size_t) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_ota_end(esp_ota_handle_t) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_ota_abort(esp_ota_handle_t) { return ESP_OK; }
esp_err_t esp_ota_set_boot_partition(const esp_partition_t*) { return ESP_ERR_NOT_SUPPORTED; }
const esp_partition_t* esp_ota_get_boot_partition(void) { return &g_app; }
const esp_partition_t* esp_ota_get_running_partition(void) { return &g_app; }
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) { return nullptr; }
esp_err_t esp_ota_get_partition_description(const esp_partition_t* p, esp_app_desc_t* d) {
  if (p != &g_app) return ESP_ERR_NOT_FOUND;
  *d = *esp_app_get_description();
  return ESP_OK;
}
esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) { return ESP_OK; }
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot(void) { return ESP_ERR_NOT_SUPPORTED; }
const esp_partition_t* esp_ota_get_last_invalid_partition(void) { return nullptr; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t* p, esp_ota_img_states_t* s) {
  if (p != &g_app) return ESP_ERR_NOT_FOUND;
  *s = ESP_OTA_IMG_VALID;
  return ESP_OK;
}
bool esp_ota_check_rollback_is_possible(void) { return false; }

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
