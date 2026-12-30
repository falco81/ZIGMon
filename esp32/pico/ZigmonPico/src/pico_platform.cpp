// (Pico) The ESP32 core's and ESP-IDF's calls the gateway makes, on arduino-pico: tasks, ESP, time, randomness,
// the heap, the chip, the flash, the network interface, SNTP, ping, MAC addresses. (The OTA slots are pico_ota.cpp.)
#include "zgw_pico.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_chip_info.h>
#include <esp_core_dump.h>
#include <esp_crt_bundle.h>
#include <esp_flash.h>
#include <esp_heap_caps.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_random.h>
#include <esp_sntp.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <ping/ping_sock.h>

#include <hardware/adc.h>
#include <hardware/flash.h>
#include <hardware/watchdog.h>
#include <hardware/irq.h>
#include <hardware/timer.h>
#include <malloc.h>
#include <pico/rand.h>
#include <pico/time.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "lwip/dns.h"
#include "lwip/icmp.h"
#include "lwip/inet_chksum.h"
#include "lwip/ip.h"
#include "lwip/raw.h"
#include "lwip/apps/sntp.h"

#include "pico_platform.h"
#include "zgw_thread.h"

// ---- tasks: ESP-IDF's stack sizes are bytes, FreeRTOS's words ------------------------------------------------------
#undef xTaskCreate
#undef xTaskCreatePinnedToCore
#undef uxTaskGetStackHighWaterMark
extern "C" BaseType_t zgwTaskCreate(TaskFunction_t fn, const char* name, uint32_t stackBytes, void* param,
                                    UBaseType_t prio, TaskHandle_t* created, BaseType_t core) {
  uint32_t words = (stackBytes + 3) / 4;
  if (words < configMINIMAL_STACK_SIZE) words = configMINIMAL_STACK_SIZE;
  // ESP-IDF's priorities run to 24; the gateway uses 1-5 above idle: kept, capped below the core's own tasks
  UBaseType_t p = prio >= configMAX_PRIORITIES - 2 ? configMAX_PRIORITIES - 3 : prio;
  TaskHandle_t h = nullptr;
  BaseType_t r = xTaskCreate(fn, name, words, param, p, &h);
#if configUSE_CORE_AFFINITY && configNUMBER_OF_CORES > 1
  // the gateway pins nothing that needs a core: everything may run on either (the core's USB and lwIP tasks keep theirs)
  (void)core;
#else
  (void)core;
#endif
  if (created) *created = h;
  return r;
}
extern "C" UBaseType_t zgwStackHighWater(TaskHandle_t t) { return uxTaskGetStackHighWaterMark(t) * sizeof(StackType_t); }
extern "C" BaseType_t xPortInIsrContext(void) { return portCHECK_IF_IN_ISR() ? pdTRUE : pdFALSE; }

// ---- ESP ---------------------------------------------------------------------------------------------------------
EspClass ESP;
static volatile uint32_t g_minFree = UINT32_MAX;
static uint32_t freeNow() {
  uint32_t f = (uint32_t)rp2040.getFreeHeap();
  if (f < g_minFree) g_minFree = f;
  return f;
}
void EspClass::restart() { gwPicoRestart(); }
uint32_t EspClass::getFreeHeap() { return freeNow(); }
uint32_t EspClass::getHeapSize() { return (uint32_t)rp2040.getTotalHeap(); }
uint32_t EspClass::getMinFreeHeap() { freeNow(); return g_minFree; }
uint32_t EspClass::getMaxAllocHeap() { return (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT); }
uint32_t EspClass::getFlashChipSize() { return PICO_FLASH_SIZE_BYTES; }
uint32_t EspClass::getFlashChipSpeed() { return 133000000u / 2u; }   // QSPI at the boot2's clock divider
FlashMode_t EspClass::getFlashChipMode() { return FM_QIO; }
const char* EspClass::getSdkVersion() { return "arduino-pico " ARDUINO_PICO_VERSION_STR; }
uint8_t EspClass::getChipRevision() { return (uint8_t)rp2040_chip_version(); }
uint32_t EspClass::getCpuFreqMHz() { return (uint32_t)(rp2040.f_cpu() / 1000000u); }
uint64_t EspClass::getEfuseMac() {
  uint8_t m[6];
  esp_read_mac(m, ESP_MAC_WIFI_STA);
  uint64_t v = 0;
  for (int i = 5; i >= 0; i--) v = (v << 8) | m[i];
  return v;
}
extern "C" uint8_t __flash_binary_start, __flash_binary_end;
uint32_t EspClass::getSketchSize() { return (uint32_t)(&__flash_binary_end - &__flash_binary_start); }
uint32_t EspClass::getFreeSketchSpace() { return gwPicoAppSlotSize() - getSketchSize(); }

// ---- the ESP32 core's extras --------------------------------------------------------------------------------------
extern "C" uint32_t analogReadMilliVolts(uint8_t pin) {
  analogReadResolution(12);
  uint32_t raw = (uint32_t)analogRead(pin);
  return raw * 3300u / 4095u;
}
extern "C" float temperatureRead(void) { return analogReadTemp(); }
extern "C" bool psramFound(void) { return false; }

namespace {
struct Ledc { int8_t pin; uint32_t freq; uint8_t res; };
Ledc g_ledc[8] = {{-1, 0, 0}, {-1, 0, 0}, {-1, 0, 0}, {-1, 0, 0}, {-1, 0, 0}, {-1, 0, 0}, {-1, 0, 0}, {-1, 0, 0}};
Ledc* ledcOf(uint8_t pin) {
  for (auto& l : g_ledc) if (l.pin == (int8_t)pin) return &l;
  return nullptr;
}
}  // namespace
bool ledcAttach(uint8_t pin, uint32_t freq, uint8_t resolution) {
  Ledc* l = ledcOf(pin);
  if (!l) l = ledcOf((uint8_t)0xff);
  if (!l) {
    for (auto& x : g_ledc) if (x.pin < 0) { l = &x; break; }
  }
  if (!l) return false;
  l->pin = (int8_t)pin;
  l->freq = freq;
  l->res = resolution ? resolution : 8;
  analogWriteFreq(freq ? freq : 1000);
  analogWriteRange((1u << l->res) - 1u);
  pinMode(pin, OUTPUT);
  analogWrite(pin, 0);
  return true;
}
bool ledcWrite(uint8_t pin, uint32_t duty) {
  Ledc* l = ledcOf(pin);
  if (!l) return false;
  analogWriteFreq(l->freq ? l->freq : 1000);
  analogWriteRange((1u << l->res) - 1u);
  analogWrite(pin, (int)duty);
  return true;
}
bool ledcDetach(uint8_t pin) {
  Ledc* l = ledcOf(pin);
  if (!l) return false;
  analogWrite(pin, 0);
  pinMode(pin, INPUT);
  l->pin = -1;
  return true;
}
void attachInterruptArg(uint8_t pin, void (*fn)(void*), void* arg, int mode) {
  attachInterruptParam(pin, fn, (PinStatus)(mode == 1 ? RISING : mode == 2 ? FALLING : CHANGE), arg);
}

// ---- time ----------------------------------------------------------------------------------------------------------
static sntp_sync_time_cb_t g_sntpCb = nullptr;
static uint32_t g_sntpMs = 3600000;
static volatile bool g_sntpStarted = false;
extern "C" void gwPicoSntpSet(uint32_t sec, uint32_t us) {   // lwIP's SNTP_SET_SYSTEM_TIME_US (arduino-pico: settimeofday)
  (void)sec;
  (void)us;
}
static void startSntp(const char* s1, const char* s2, const char* s3) {
  const char* srv[3] = {s1, s2, s3};
  if (sntp_enabled()) sntp_stop();
  sntp_setoperatingmode(SNTP_OPMODE_POLL);
  for (int i = 0; i < 3; i++) {
    if (srv[i] && *srv[i]) sntp_setservername((u8_t)i, srv[i]);
  }
  sntp_init();
  g_sntpStarted = true;
  // tell the firmware once the clock is set (lwIP's SNTP sets it through settimeofday)
  zstd::thread([] {
    for (int i = 0; i < 3600; i++) {
      if (time(nullptr) > 1700000000) {
        if (g_sntpCb) {
          struct timeval tv;
          gettimeofday(&tv, nullptr);
          g_sntpCb(&tv);
        }
        return;
      }
      zstd::sleep_ms(1000);
    }
  }, 3072, "sntpwait").detach();
}
#undef configTime
void configTime(long gmtOffset, int dstOffset, const char* s1, const char* s2, const char* s3) {
  (void)gmtOffset;
  (void)dstOffset;
  startSntp(s1, s2, s3);
}
void configTzTime(const char* tz, const char* s1, const char* s2, const char* s3) {
  if (tz) {
    setenv("TZ", tz, 1);
    tzset();
  }
  startSntp(s1, s2, s3);
}
void sntp_set_time_sync_notification_cb(sntp_sync_time_cb_t cb) { g_sntpCb = cb; }
void sntp_set_sync_interval(uint32_t ms) { g_sntpMs = ms; }
uint32_t sntp_get_sync_interval(void) { return g_sntpMs; }

int64_t esp_timer_get_time(void) { return (int64_t)time_us_64(); }

// ---- randomness: the RP2350's TRNG (pico_rand mixes it with the ring oscillator and timers) ------------------------
void esp_fill_random(void* buf, size_t len) {
  uint8_t* p = (uint8_t*)buf;
  while (len) {
    uint64_t r = get_rand_64();
    size_t n = len < 8 ? len : 8;
    memcpy(p, &r, n);
    p += n;
    len -= n;
  }
}
uint32_t esp_random(void) { return get_rand_32(); }
// Mbed TLS's entropy source (MBEDTLS_ENTROPY_HARDWARE_ALT)
extern "C" int mbedtls_hardware_poll(void*, unsigned char* out, size_t len, size_t* olen) {
  esp_fill_random(out, len);
  *olen = len;
  return 0;
}

// ---- the chip --------------------------------------------------------------------------------------------------------
void esp_chip_info(esp_chip_info_t* o) {
  memset(o, 0, sizeof *o);
  o->model = (esp_chip_model_t)0;
  o->cores = 2;
  o->revision = (uint16_t)rp2040_chip_version();
}
esp_reset_reason_t esp_reset_reason(void) {
  switch (rp2040.getResetReason()) {
    case RP2040::PWRON_RESET: return ESP_RST_POWERON;
    case RP2040::RUN_PIN_RESET: return ESP_RST_EXT;
    case RP2040::SOFT_RESET: return ESP_RST_SW;
    case RP2040::WDT_RESET: return ESP_RST_WDT;
    case RP2040::DEBUG_RESET: return ESP_RST_JTAG;
    case RP2040::GLITCH_RESET: return ESP_RST_PWR_GLITCH;
    case RP2040::BROWNOUT_RESET: return ESP_RST_BROWNOUT;
    default: return ESP_RST_UNKNOWN;
  }
}
void esp_restart(void) { gwPicoRestart(); }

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
    case 0x1503: return "ESP_ERR_OTA_VALIDATE_FAILED";
    default: return "ESP_ERR";
  }
}

// ---- memory: one heap (520 KB SRAM, no PSRAM) ----------------------------------------------------------------------
void* heap_caps_malloc(size_t size, uint32_t caps) { return (caps & MALLOC_CAP_SPIRAM) && !(caps & MALLOC_CAP_8BIT) ? nullptr : malloc(size); }
void* heap_caps_realloc(void* p, size_t size, uint32_t) { return realloc(p, size); }
void* heap_caps_calloc(size_t n, size_t size, uint32_t caps) { return (caps & MALLOC_CAP_SPIRAM) && !(caps & MALLOC_CAP_8BIT) ? nullptr : calloc(n, size); }
void heap_caps_free(void* p) { free(p); }
void* heap_caps_aligned_alloc(size_t a, size_t size, uint32_t) { return memalign(a, size); }
void heap_caps_malloc_extmem_enable(size_t) {}
size_t heap_caps_get_free_size(uint32_t caps) { return (caps & MALLOC_CAP_SPIRAM) && !(caps & MALLOC_CAP_INTERNAL) && !(caps & MALLOC_CAP_8BIT) ? 0 : freeNow(); }
size_t heap_caps_get_largest_free_block(uint32_t caps) {
  if ((caps & MALLOC_CAP_SPIRAM) && !(caps & MALLOC_CAP_8BIT)) return 0;
  // newlib's allocator keeps no such number: the largest block a malloc gets now, found by halving (rarely asked)
  size_t lo = 0, hi = freeNow();
  while (hi - lo > 256) {
    size_t mid = lo + (hi - lo) / 2;
    void* p = malloc(mid);
    if (p) {
      free(p);
      lo = mid;
    } else {
      hi = mid;
    }
  }
  return lo;
}
size_t heap_caps_get_minimum_free_size(uint32_t caps) { freeNow(); return (caps & MALLOC_CAP_SPIRAM) && !(caps & MALLOC_CAP_8BIT) ? 0 : g_minFree; }
size_t heap_caps_get_total_size(uint32_t caps) { return (caps & MALLOC_CAP_SPIRAM) && !(caps & MALLOC_CAP_INTERNAL) && !(caps & MALLOC_CAP_8BIT) ? 0 : (size_t)rp2040.getTotalHeap(); }
int heap_caps_register_failed_alloc_callback(esp_alloc_failed_hook_t) { return ESP_OK; }

// ---- core dumps: none (the RP2350 has no core dump partition; a crash shows on the USB console) --------------------
esp_err_t esp_core_dump_image_check(void) { return ESP_ERR_NOT_FOUND; }
esp_err_t esp_core_dump_image_get(size_t*, size_t*) { return ESP_ERR_NOT_FOUND; }
esp_err_t esp_core_dump_image_erase(void) { return ESP_OK; }
esp_err_t esp_core_dump_get_panic_reason(char*, size_t) { return ESP_ERR_NOT_FOUND; }
esp_err_t esp_core_dump_get_summary(esp_core_dump_summary_t*) { return ESP_ERR_NOT_FOUND; }

// ---- the flash: read through XIP ----------------------------------------------------------------------------------
esp_err_t esp_flash_read(esp_flash_t*, void* buf, uint32_t addr, uint32_t len) {
  if ((uint64_t)addr + len > PICO_FLASH_SIZE_BYTES) return ESP_ERR_INVALID_ARG;
  memcpy(buf, (const void*)(XIP_BASE + addr), len);
  return ESP_OK;
}
esp_err_t esp_flash_get_size(esp_flash_t*, uint32_t* out) { *out = PICO_FLASH_SIZE_BYTES; return ESP_OK; }

// ---- the network interface: lwIP's DNS servers ----------------------------------------------------------------------
uint32_t esp_netif_htonl(uint32_t x) { return lwip_htonl(x); }
esp_netif_t* esp_netif_get_handle_from_ifkey(const char*) { return (esp_netif_t*)1; }
esp_err_t esp_netif_set_dns_info(esp_netif_t*, esp_netif_dns_type_t t, esp_netif_dns_info_t* d) {
  if (!d || t > ESP_NETIF_DNS_BACKUP) return ESP_ERR_INVALID_ARG;
  ip_addr_t a;
  ip_addr_set_ip4_u32(&a, d->ip.u_addr.ip4.addr);
  dns_setserver((u8_t)t, &a);
  return ESP_OK;
}
esp_err_t esp_netif_get_dns_info(esp_netif_t*, esp_netif_dns_type_t t, esp_netif_dns_info_t* d) {
  if (!d || t > ESP_NETIF_DNS_BACKUP) return ESP_ERR_INVALID_ARG;
  const ip_addr_t* a = dns_getserver((u8_t)t);
  memset(d, 0, sizeof *d);
  d->ip.type = ESP_IPADDR_TYPE_V4;
  d->ip.u_addr.ip4.addr = a ? ip_addr_get_ip4_u32(a) : 0;
  return ESP_OK;
}

// ---- the Wi-Fi driver's promiscuous mode: the CYW43439's firmware has no monitor mode here ------------------------
extern "C" {
esp_err_t esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_wifi_set_promiscuous(bool en) { return en ? ESP_ERR_NOT_SUPPORTED : ESP_OK; }
esp_err_t esp_wifi_get_promiscuous(bool* en) { *en = false; return ESP_OK; }
esp_err_t esp_wifi_set_promiscuous_filter(const wifi_promiscuous_filter_t*) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_wifi_set_promiscuous_ctrl_filter(const wifi_promiscuous_filter_t*) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_wifi_set_channel(uint8_t, wifi_second_chan_t) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_wifi_get_channel(uint8_t* p, wifi_second_chan_t* s) { *p = (uint8_t)WiFi.channel(); *s = WIFI_SECOND_CHAN_NONE; return ESP_OK; }
esp_err_t esp_wifi_get_country(wifi_country_t* c) {
  memset(c, 0, sizeof *c);
  snprintf(c->cc, sizeof c->cc, "01");
  c->schan = 1;
  c->nchan = 13;
  return ESP_OK;
}
}

esp_err_t esp_crt_bundle_attach(void*) { return ESP_OK; }   // the TLS client loads the bundled roots itself

esp_err_t esp_read_mac(uint8_t* mac, esp_mac_type_t type) {
  WiFi.macAddress(mac);
  if (type == ESP_MAC_BT) mac[5] = (uint8_t)(mac[5] + 1);   // the CYW43439's Bluetooth address is Wi-Fi's + 1
  if (type == ESP_MAC_WIFI_SOFTAP) mac[0] |= 0x02;
  return ESP_OK;
}

// ---- ping: ICMP echo over lwIP's raw API ----------------------------------------------------------------------------
namespace {
struct PingSess {
  esp_ping_config_t cfg;
  esp_ping_callbacks_t cb;
  raw_pcb* pcb = nullptr;
  volatile bool stop = false, ended = false, deleteAsked = false, got = false;
  volatile uint16_t want = 0;
  uint16_t id = 0xAF49;
  uint32_t seq = 0, req = 0, rep = 0, gap = 0, ttl = 64, total = 0;
};
u8_t onPing(void* arg, raw_pcb*, pbuf* p, const ip_addr_t*) {
  PingSess* s = (PingSess*)arg;
  if (p->tot_len >= PBUF_IP_HLEN + sizeof(icmp_echo_hdr)) {
    icmp_echo_hdr h;
    pbuf_copy_partial(p, &h, sizeof h, PBUF_IP_HLEN);
    if (h.type == ICMP_ER && h.id == lwip_htons(s->id) && h.seqno == lwip_htons(s->want)) {
      uint8_t ttl = 64;
      pbuf_copy_partial(p, &ttl, 1, 8);
      s->ttl = ttl;
      s->got = true;
      pbuf_free(p);
      return 1;
    }
  }
  return 0;
}
}  // namespace
esp_ping_config_t esp_ping_default_config_stub(void) {
  esp_ping_config_t c;
  memset(&c, 0, sizeof c);
  c.count = 5; c.interval_ms = 1000; c.timeout_ms = 1000; c.data_size = 56; c.ttl = 64;
  return c;
}
esp_err_t esp_ping_new_session(const esp_ping_config_t* c, const esp_ping_callbacks_t* cb, esp_ping_handle_t* out) {
  auto* s = new PingSess();
  s->cfg = *c;
  s->cb = *cb;
  s->pcb = raw_new(IP_PROTO_ICMP);
  if (!s->pcb) {
    delete s;
    return ESP_ERR_NO_MEM;
  }
  raw_recv(s->pcb, onPing, s);
  raw_bind(s->pcb, IP_ADDR_ANY);
  *out = s;
  return ESP_OK;
}
esp_err_t esp_ping_start(esp_ping_handle_t h) {
  auto* s = (PingSess*)h;
  if (!s) return ESP_ERR_INVALID_ARG;
  zstd::thread([s] {
    ip_addr_t to;
    to = s->cfg.target_addr;
    uint32_t n = s->cfg.count ? s->cfg.count : 0xFFFFFFFFu;
    uint64_t t0 = time_us_64();
    for (uint32_t i = 0; i < n && !s->stop; i++) {
      size_t data = s->cfg.data_size < 64 ? s->cfg.data_size : 64;
      pbuf* p = pbuf_alloc(PBUF_IP, (u16_t)(sizeof(icmp_echo_hdr) + data), PBUF_RAM);
      s->seq++;
      s->want = (uint16_t)s->seq;
      s->got = false;
      uint64_t sent = time_us_64();
      s->req++;
      if (p) {
        icmp_echo_hdr* e = (icmp_echo_hdr*)p->payload;
        ICMPH_TYPE_SET(e, ICMP_ECHO);
        ICMPH_CODE_SET(e, 0);
        e->chksum = 0;
        e->id = lwip_htons(s->id);
        e->seqno = lwip_htons((uint16_t)s->seq);
        for (size_t k = 0; k < data; k++) ((uint8_t*)p->payload)[sizeof(icmp_echo_hdr) + k] = (uint8_t)k;
        e->chksum = inet_chksum(e, (u16_t)(sizeof(icmp_echo_hdr) + data));
        raw_sendto(s->pcb, p, &to);
        pbuf_free(p);
        uint64_t until = sent + (uint64_t)s->cfg.timeout_ms * 1000u;
        while (!s->got && time_us_64() < until && !s->stop) zstd::sleep_ms(2);
      }
      if (s->got) {
        s->rep++;
        s->gap = (uint32_t)((time_us_64() - sent) / 1000);
        if (s->cb.on_ping_success) s->cb.on_ping_success(s, s->cb.cb_args);
      } else if (s->cb.on_ping_timeout) {
        s->cb.on_ping_timeout(s, s->cb.cb_args);
      }
      if (i + 1 < n && !s->stop) zstd::sleep_ms(s->cfg.interval_ms);
    }
    s->total = (uint32_t)((time_us_64() - t0) / 1000);
    if (s->cb.on_ping_end) s->cb.on_ping_end(s, s->cb.cb_args);
    s->ended = true;
    if (s->deleteAsked) {
      raw_remove(s->pcb);
      delete s;
    }
  }, 4096, "ping").detach();
  return ESP_OK;
}
esp_err_t esp_ping_delete_session(esp_ping_handle_t h) {
  auto* s = (PingSess*)h;
  if (!s) return ESP_ERR_INVALID_ARG;
  s->stop = true;
  if (s->ended || !s->req) {
    raw_remove(s->pcb);
    delete s;
  } else {
    s->deleteAsked = true;
  }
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

// ---- the restart ----------------------------------------------------------------------------------------------------
void gwPicoRestart() {
  gwPicoNvsFlush();
  Serial.flush();
  delay(50);
  rp2040.reboot();
  for (;;) {}
}

// Mbed TLS's millisecond clock (MBEDTLS_PLATFORM_MS_TIME_ALT)
extern "C" int64_t mbedtls_ms_time(void) { return (int64_t)(time_us_64() / 1000u); }

// ---- setup() and loop() on a stack of their own (pico_platform.h) ---------------------------------------------------
extern void setup();
extern void loop();
static TaskHandle_t g_mainTask = nullptr;
static void gwMainTask(void*) {
  g_mainTask = xTaskGetCurrentTaskHandle();
  setup();
  for (;;) loop();
}
bool gwPicoMoveToMainTask(uint32_t stackBytes) {
  if (g_mainTask && xTaskGetCurrentTaskHandle() == g_mainTask) return false;   // in it: the start goes on
  TaskHandle_t h = nullptr;
  // the core's own priority and core (core 0, as lwIP's and USB's tasks)
  BaseType_t r;
#if configUSE_CORE_AFFINITY && configNUMBER_OF_CORES > 1
  r = xTaskCreateAffinitySet(gwMainTask, "main", (stackBytes + 3) / 4, nullptr, uxTaskPriorityGet(nullptr), 1 << 0, &h);
#else
  r = xTaskCreate(gwMainTask, "main", (stackBytes + 3) / 4, nullptr, uxTaskPriorityGet(nullptr), &h);
#endif
  if (r != pdPASS || !h) return false;   // no memory for it: the start goes on here
  g_mainTask = h;
  vTaskDelete(nullptr);   // the core's task ends here: its loop() never runs
  return true;
}

// ---- crashes: kept for the next start, then an immediate watchdog reset (pico_platform.h) ---------------------------
// arduino-pico's own handlers stop the core for good: the RP2350's hard fault handler is a breakpoint loop, and
// FreeRTOS's stack overflow and failed-allocation hooks call panic(), which prints over USB with interrupts off and
// then spins. USB stops answering (the port stays listed, a terminal hangs opening it) until the cable is pulled.
namespace {
struct CrashRec {
  uint32_t magic;
  uint32_t kind, pc, lr;
  char task[32];
  uint32_t check;
};
const uint32_t CRASH_MAGIC = 0x5a434831;   // "ZCH1"
__attribute__((section(".uninitialized_data.zgwcrash"))) CrashRec g_crash;
volatile uint32_t g_rtosAllocFails = 0;
uint32_t crashCheck(const CrashRec& c) { return c.magic ^ c.kind ^ c.pc ^ c.lr ^ 0xa5a5a5a5u; }
[[noreturn]] void crashReset() {
  // (1.16.3) also in two watchdog scratch registers (2 and 3; 0-1 are the boot crumbs, 4-7 the boot ROM's): they survive
  // the reset for certain, where the RAM record may not - the kind and 3 characters of its words, then the pc (a fault),
  // the caller (a panic), the length (a freeze: and 4 characters of core 1's task)
  uint32_t w2 = (g_crash.kind & 0xFF) << 24;
  for (int i = 0; i < 3 && g_crash.task[i]; i++) w2 |= (uint32_t)(uint8_t)g_crash.task[i] << (16 - 8 * i);
  uint32_t w3 = g_crash.kind == GW_PICO_CRASH_FAULT ? g_crash.pc : g_crash.kind == GW_PICO_CRASH_PANIC ? g_crash.lr : 0;
  if (g_crash.kind == GW_PICO_CRASH_HANG) {   // "c0name / c1name": core 1's first 4 characters
    const char* sl = strchr(g_crash.task, '/');
    const char* c1 = sl ? sl + 2 : "";
    for (int i = 0; i < 4 && c1[i]; i++) w3 |= (uint32_t)(uint8_t)c1[i] << (24 - 8 * i);
  }
  watchdog_hw->scratch[2] = w2;
  watchdog_hw->scratch[3] = w3;
  // the watchdog with the shortest delay: the reset reason reads "watchdog", so the next start counts this one as a crash
  watchdog_enable(1, false);
  for (;;) {}
}
}  // namespace

extern "C" [[noreturn]] void gwPicoHardFault(uint32_t* frame) {
  g_crash.magic = CRASH_MAGIC;
  g_crash.kind = GW_PICO_CRASH_FAULT;
  g_crash.pc = frame ? frame[6] : 0;   // the exception frame: r0-r3, r12, lr, pc, xpsr
  g_crash.lr = frame ? frame[5] : 0;
  g_crash.task[0] = 0;
  g_crash.check = crashCheck(g_crash);
  crashReset();
}
// the frame is on the stack that was in use: the process stack (a task) or the main stack (an interrupt)
extern "C" __attribute__((naked)) void isr_hardfault(void) {
  __asm volatile(
      "movs r0, #4      \n"
      "mov r1, lr       \n"
      "tst r0, r1       \n"
      "beq 1f           \n"
      "mrs r0, psp      \n"
      "b 2f             \n"
      "1: mrs r0, msp   \n"
      "2: ldr r1, =gwPicoHardFault \n"
      "bx r1            \n");
}

extern "C" void vApplicationStackOverflowHook(TaskHandle_t, char* name) {
  g_crash.magic = CRASH_MAGIC;
  g_crash.kind = GW_PICO_CRASH_STACK;
  g_crash.pc = g_crash.lr = 0;
  size_t i = 0;
  for (; name && name[i] && i + 1 < sizeof g_crash.task; i++) g_crash.task[i] = name[i];
  g_crash.task[i] = 0;
  g_crash.check = crashCheck(g_crash);
  crashReset();
}

// (1.16.3) the SDK's and the core's panic() (an RTOS assert, "Fatal error", lwIP's own): its words and who called it
// kept for the next start, then a reset - it stopped the gateway with interrupts off until the watchdog, saying
// nothing. The firmware build links it in place of panic (-Wl,--wrap=panic, esp32/pico/build.sh).
extern "C" [[noreturn]] void __wrap_panic(const char* fmt, ...) {
  g_crash.magic = CRASH_MAGIC;
  g_crash.kind = GW_PICO_CRASH_PANIC;
  g_crash.pc = 0;
  g_crash.lr = (uint32_t)__builtin_return_address(0);
  size_t i = 0;
  for (; fmt && fmt[i] && i + 1 < sizeof g_crash.task; i++) g_crash.task[i] = fmt[i];
  g_crash.task[i] = 0;
  g_crash.check = crashCheck(g_crash);
  crashReset();
}

// (1.16.3) a freeze: the feeder (core_bootcrumb.cpp) silent for 5 s - a task that never yields, both cores busy, a
// lock never let go. The alarm interrupt keeps what each core was running, then resets (before the watchdog's 8 s).
static volatile uint32_t g_fedMs = 0;
static repeating_timer_t g_hangTimer;
static void taskOf(int core, char* out, size_t n) {
  TaskHandle_t h = xTaskGetCurrentTaskHandleForCore(core);
  const char* nm = h ? pcTaskGetName(h) : "?";
  size_t i = 0;
  for (; nm && nm[i] && i + 1 < n; i++) out[i] = nm[i];
  out[i] = 0;
}
static volatile bool g_hangFired = false;
static bool hangCheck(repeating_timer_t*) {
  uint32_t now = to_ms_since_boot(get_absolute_time());
  uint32_t fed = g_fedMs;
  if (fed && now - fed > 5000 && !g_hangFired) {
    g_hangFired = true;
    char a[12], b[12];
    taskOf(0, a, sizeof a);
    taskOf(1, b, sizeof b);
    g_crash.magic = CRASH_MAGIC;
    g_crash.kind = GW_PICO_CRASH_HANG;
    g_crash.pc = now - fed;
    g_crash.lr = 0;
    snprintf(g_crash.task, sizeof g_crash.task, "%s / %s", a, b);
    g_crash.check = crashCheck(g_crash);
    crashReset();
  }
  return true;
}
void gwPicoFed() { g_fedMs = to_ms_since_boot(get_absolute_time()); }
static repeating_timer_t g_hangTimer1;
static void hangWatchCore1(void*) {
  // (1.16.3) a second watch on core 1, its own alarm: one core stuck with its interrupts masked still has the other
  alarm_pool_t* pool = alarm_pool_create_with_unused_hardware_alarm(2);
  if (pool) {
    alarm_pool_add_repeating_timer_ms(pool, -500, hangCheck, nullptr, &g_hangTimer1);
    irq_set_priority(hardware_alarm_get_irq_num(alarm_pool_hardware_alarm_num(pool)), PICO_HIGHEST_IRQ_PRIORITY);
  }
  vTaskDelete(nullptr);
}
void gwPicoHangWatch() {
  gwPicoFed();
  add_repeating_timer_ms(-500, hangCheck, nullptr, &g_hangTimer);
  // the highest priority: FreeRTOS masks only those at or below its syscall level (BASEPRI), so it runs inside them
  irq_set_priority(hardware_alarm_get_irq_num(alarm_pool_hardware_alarm_num(alarm_pool_get_default())), PICO_HIGHEST_IRQ_PRIORITY);
  TaskHandle_t h = nullptr;
  xTaskCreateAffinitySet(hangWatchCore1, "hangw1", 1024, nullptr, configMAX_PRIORITIES - 2, 1 << 1, &h);
}

// (1.16.3) abort() too (a failed `new`, std::terminate): kept as a panic "abort" with its caller (-Wl,--wrap=abort)
extern "C" [[noreturn]] void __wrap_abort(void) {
  g_crash.magic = CRASH_MAGIC;
  g_crash.kind = GW_PICO_CRASH_PANIC;
  g_crash.pc = 0;
  g_crash.lr = (uint32_t)__builtin_return_address(0);
  memcpy(g_crash.task, "abort", 6);
  g_crash.check = crashCheck(g_crash);
  crashReset();
}

// a failed pvPortMalloc: xTaskCreate and the queue calls return their error, as on the ESP32
extern "C" void vApplicationMallocFailedHook(void) { g_rtosAllocFails++; }
uint32_t gwPicoRtosAllocFails() { return g_rtosAllocFails; }

bool gwPicoLastCrash(uint32_t* kind, uint32_t* pc, uint32_t* lr, char* task, size_t taskLen) {
  CrashRec c = g_crash;
  g_crash.magic = 0;
  // (1.16.3) the scratch copy when the RAM record did not survive
  uint32_t w2 = watchdog_hw->scratch[2], w3 = watchdog_hw->scratch[3];
  watchdog_hw->scratch[2] = watchdog_hw->scratch[3] = 0;
  if ((c.magic != CRASH_MAGIC || c.check != crashCheck(c)) && (w2 >> 24) >= GW_PICO_CRASH_FAULT && (w2 >> 24) <= GW_PICO_CRASH_HANG) {
    memset(&c, 0, sizeof c);
    c.kind = w2 >> 24;
    for (int i = 0; i < 3; i++) c.task[i] = (char)((w2 >> (16 - 8 * i)) & 0xFF);
    if (c.kind == GW_PICO_CRASH_FAULT) c.pc = w3;
    else if (c.kind == GW_PICO_CRASH_PANIC) c.lr = w3;
    else if (c.kind == GW_PICO_CRASH_HANG) {
      size_t n = strlen(c.task);
      c.task[n++] = ' '; c.task[n++] = '/'; c.task[n++] = ' ';
      for (int i = 0; i < 4; i++) { char ch = (char)((w3 >> (24 - 8 * i)) & 0xFF); if (ch) c.task[n++] = ch; }
      c.task[n] = 0;
    }
    c.magic = CRASH_MAGIC;
    c.check = crashCheck(c);
  }
  if (c.magic != CRASH_MAGIC || c.check != crashCheck(c) || (c.kind != GW_PICO_CRASH_FAULT && c.kind != GW_PICO_CRASH_STACK && c.kind != GW_PICO_CRASH_PANIC && c.kind != GW_PICO_CRASH_HANG))
    return false;
  if (kind) *kind = c.kind;
  if (pc) *pc = c.pc;
  if (lr) *lr = c.lr;
  if (task && taskLen) {
    size_t i = 0;
    for (; i + 1 < taskLen && i + 1 < sizeof c.task && c.task[i]; i++) task[i] = c.task[i];
    task[i] = 0;
  }
  return true;
}
