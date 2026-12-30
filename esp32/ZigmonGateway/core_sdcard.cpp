// ZIGMon ESP32 Gateway - (audio 1.3.0) the M5Stack Core2's microSD card (see core_sdcard.h).
#include "core_sdcard.h"

#include "core_log.h"
#include "core_mem.h"
#include "core_util.h"
#include "sd_logic.h"

#if GW_WITH_SDCARD
#include <SD.h>
#include <SPI.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/unistd.h>
#include <vfs_api.h>

#include <atomic>

#include "core_core2.h"
#include "diskio.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sd_diskio.h"
#endif

namespace gw {
namespace sdcard {

#if GW_WITH_SDCARD
namespace {

const char* const TAG = "sdcard";
constexpr uint8_t SD_CS = 4;
constexpr uint32_t SD_HZ = 25000000;          // the SD library's highest (the card's default speed)
constexpr uint32_t SD_LOOK_MS = 5000;          // a card that came or went is seen within this
constexpr size_t SD_QUEUE = 24;
constexpr char SD_MOUNT[] = "/sd";

// The SD library's file system, our own instance: its drive number is wanted (FAT type, sizes).
class Card : public fs::SDFS {
 public:
  Card() : fs::SDFS(fs::FSImplPtr(new VFSImpl())) {}
  uint8_t drive() const { return _pdrv; }
};
Card* g_card = nullptr;

struct Item {
  Job fn;
  Job drop;
  void* arg;
};

SemaphoreHandle_t g_mx = nullptr;
QueueHandle_t g_q = nullptr;
TaskHandle_t g_task = nullptr;
volatile uint8_t g_want = 0;
volatile bool g_mounted = false, g_present = false, g_leaving = false, g_formatting = false, g_kick = false;
std::atomic<uint32_t> g_rev{1};
int g_holds = 0;
uint8_t g_type = 0;          // CARD_SD, CARD_SDHC ...
uint8_t g_fat = 0;           // FS_FAT12 / 16 / 32
uint64_t g_size = 0, g_total = 0, g_free = 0;
uint32_t g_freeAt = 0;
char g_why[80] = "";
char g_fmtWhy[80] = "";
uint32_t g_fmtDone = 0;      // when the last format ended (ms), for the page

struct Lock {
  Lock() { xSemaphoreTake(g_mx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_mx); }
};

void setWhy(const char* w) {
  Lock l;
  copyStr(g_why, sizeof g_why, w);
}

// The free and total bytes from FatFs (its FSInfo: fast on a card formatted by FatFs or a PC)
void readSpace() {
  if (!g_card) return;
  char drv[3] = {(char)('0' + g_card->drive()), ':', 0};
  FATFS* fs = nullptr;
  DWORD fre = 0;
  if (f_getfree(drv, &fre, &fs) == FR_OK && fs) {
    uint64_t clust = (uint64_t)fs->csize * 512u;
    Lock l;
    g_fat = fs->fs_type;
    g_total = (uint64_t)(fs->n_fatent - 2) * clust;
    g_free = (uint64_t)fre * clust;
  }
  g_freeAt = millis() | 1;
}

// Why a card does not mount: none answers, or what its first sector says (exFAT, NTFS, nothing)
void classify() {
  uint8_t pd = sdcard_init(SD_CS, &SPI, SD_HZ);
  if (pd == 0xFF) { setWhy("the card driver did not start"); return; }
  if (disk_initialize(pd) & STA_NOINIT) {
    setWhy("no card in the slot");
    g_present = false;
  } else {
    g_present = true;
    uint8_t* s = (uint8_t*)bigAlloc(512);
    const char* why = "the card has no FAT32 file system: Format it here (FAT32)";
    if (s && disk_read(pd, s, 0, 1) == RES_OK) {
      uint32_t lba = 0;
      if (s[510] == 0x55 && s[511] == 0xAA && memcmp(s + 3, "EXFAT   ", 8) && memcmp(s + 3, "NTFS    ", 8) &&
          s[0x1C2] != 0) {
        uint8_t t = s[0x1C2];   // the first partition's type
        lba = sdlogic::rd32(s + 0x1C6);
        if (t == 0x07) why = "the card is exFAT (or NTFS): this gateway reads FAT32 only - Format it here (FAT32)";
        if (lba && disk_read(pd, s, lba, 1) == RES_OK && !memcmp(s + 3, "EXFAT   ", 8))
          why = "the card is exFAT: this gateway reads FAT32 only - Format it here (FAT32)";
      } else if (!memcmp(s + 3, "EXFAT   ", 8)) {
        why = "the card is exFAT: this gateway reads FAT32 only - Format it here (FAT32)";
      } else if (!memcmp(s + 3, "NTFS    ", 8)) {
        why = "the card is NTFS: this gateway reads FAT32 only - Format it here (FAT32)";
      }
    } else {
      why = "the card does not answer reads";
    }
    if (s) bigFree(s);
    setWhy(why);
  }
  sdcard_uninit(pd);
}

void mountNow() {
  if (!core2hw::ready()) { setWhy("the display has not started (the card shares its bus)"); return; }
  if (!g_card) g_card = new Card();
  uint32_t t0 = millis();
  if (!g_card->begin(SD_CS, SPI, SD_HZ, SD_MOUNT, 6, false)) {
    g_card->end();
    classify();
    return;
  }
  {
    Lock l;
    g_type = (uint8_t)g_card->cardType();
    g_size = g_card->cardSize();
    g_present = true;
    g_mounted = true;
    g_leaving = false;
    g_why[0] = 0;
  }
  readSpace();
  mkdirs("/sounds");
  mkdirs("/rec");
  g_rev++;
  LOGI(TAG, "a %s card mounted: %lu MB, %lu MB free (%s, %lu ms)", g_type == CARD_SDHC ? "SDHC" : "SD",
       (unsigned long)(g_size >> 20), (unsigned long)(g_free >> 20), g_fat == FS_FAT32 ? "FAT32" : "FAT16/12",
       (unsigned long)(millis() - t0));
}

void unmountNow(const char* why) {
  if (!g_card) return;
  g_card->end();
  {
    Lock l;
    g_mounted = false;
    g_leaving = false;
    g_total = g_free = 0;
    copyStr(g_why, sizeof g_why, why);
  }
  g_rev++;
  LOGI(TAG, "the card unmounted: %s", why);
}

// Still there? One sector read (a card taken out answers nothing).
bool probe() {
  uint8_t* s = (uint8_t*)bigAlloc(512);
  if (!s) return true;
  bool ok = g_card->readRAW(s, 0);
  if (!ok) ok = g_card->readRAW(s, 0);
  bigFree(s);
  return ok;
}

void doFormat() {
  uint32_t t0 = millis();
  const char* bad = nullptr;
  if (g_mounted) unmountNow("formatting");
  uint8_t pd = sdcard_init(SD_CS, &SPI, SD_HZ);
  uint8_t* work = (uint8_t*)bigAlloc(32768);
  if (pd == 0xFF) bad = "the card driver did not start";
  else if (!work) bad = "no memory for the format";
  else if (disk_initialize(pd) & STA_NOINIT) bad = "no card in the slot";
  else {
    char drv[3] = {(char)('0' + pd), ':', 0};
    MKFS_PARM opt = {(BYTE)FM_FAT32, 0, 0, 0, 0};
    FRESULT r = f_mkfs(drv, &opt, work, 32768);
    if (r == FR_MKFS_ABORTED) {   // a small card: too few clusters for FAT32 - FAT16 then
      opt.fmt = (BYTE)(FM_FAT | FM_FAT32);
      r = f_mkfs(drv, &opt, work, 32768);
    }
    if (r != FR_OK) bad = "the format failed (the card refused a write?)";
  }
  if (work) bigFree(work);
  if (pd != 0xFF) sdcard_uninit(pd);
  {
    Lock l;
    copyStr(g_fmtWhy, sizeof g_fmtWhy, bad ? bad : "");
    g_fmtDone = millis() | 1;
  }
  if (bad) LOGW(TAG, "format: %s", bad);
  else LOGI(TAG, "the card formatted as FAT32 in %lu s", (unsigned long)((millis() - t0) / 1000));
  mountNow();
  g_formatting = false;
  g_rev++;
}

void task(void*) {
  uint32_t lookAt = 0;
  uint8_t fails = 0;
  for (;;) {
    Item it;
    if (xQueueReceive(g_q, &it, pdMS_TO_TICKS(250)) == pdTRUE) {
      Hold h;
      if (h.ok()) it.fn(it.arg);
      else if (it.drop) it.drop(it.arg);
      continue;
    }
    if (g_formatting) { doFormat(); lookAt = millis(); continue; }
    uint32_t now = millis();
    if (!g_kick && lookAt && now - lookAt < SD_LOOK_MS) continue;
    g_kick = false;
    lookAt = now | 1;
    bool want = g_want != 0;
    if (g_mounted) {
      bool gone = false;
      if (want) {
        int holds;
        { Lock l; holds = g_holds; }
        // a card that plays or records shows itself by its reads; an idle one is asked
        if (!holds) {
          if (probe()) fails = 0;
          else if (++fails >= 2) gone = true;
        }
        if (!gone && (!g_freeAt || now - g_freeAt > 30000)) readSpace();
      }
      if (!want || gone || g_leaving) {
        {
          Lock l;
          g_leaving = true;   // no new Hold
          if (g_holds) continue;   // the files open now end first
        }
        unmountNow(gone ? "the card was taken out (or stopped answering)" : "not used now");
        g_present = !gone && g_present;
        fails = 0;
      }
    } else if (want) {
      mountNow();
    }
  }
}

void ensureTask() {
  if (g_task) return;
  if (!g_mx) g_mx = xSemaphoreCreateMutex();
  if (!g_q) g_q = xQueueCreate(SD_QUEUE, sizeof(Item));
  if (xTaskCreate(task, "gw_sd", 5120, nullptr, 2, &g_task) != pdPASS) {
    g_task = nullptr;
    LOGW(TAG, "no memory for the card's task");
  }
}

}  // namespace

void want(User u, bool on) {
  ensureTask();
  uint8_t w = g_want;
  w = on ? (uint8_t)(w | u) : (uint8_t)(w & ~u);
  if (w != g_want) {
    g_want = w;
    g_kick = true;
  }
}
bool mounted() { return g_mounted && !g_leaving; }
uint32_t rev() { return g_rev; }
void changed() {
  g_rev++;
  g_freeAt = 0;   // the free space read again at the next look
}
void ioFailed() { g_kick = true; }

void status(JsonObject o) {
  o["slot"] = true;
  if (!g_mx) {
    o["mounted"] = false;
    o["present"] = false;
    o["why"] = "not used now (the audio module is off)";
    return;
  }
  Lock l;
  o["mounted"] = g_mounted && !g_leaving;
  o["present"] = g_present || g_mounted;
  o["fs_ok"] = "FAT32";   // what this gateway reads (no exFAT)
  if (g_mounted) {
    o["type"] = g_type == CARD_SDHC ? "SDHC/SDXC" : g_type == CARD_SD ? "SDSC" : g_type == CARD_MMC ? "MMC" : "unknown";
    o["fs"] = g_fat == FS_FAT32 ? "FAT32" : g_fat == FS_FAT16 ? "FAT16" : g_fat == FS_FAT12 ? "FAT12" : "FAT";
    o["size"] = g_size;
    o["total"] = g_total;
    o["free"] = g_free;
  } else {
    o["why"] = g_why[0] ? g_why : g_want ? "looking for a card" : "not used now (the audio module is off)";
  }
  if (g_formatting) o["busy"] = "formatting";
  if (g_fmtDone) {
    o["format_error"] = g_fmtWhy;
    o["format_ago_s"] = (millis() - g_fmtDone) / 1000;
  }
  o["rev"] = g_rev.load();
  o["holds"] = g_holds;
}

uint64_t freeBytes() {
  if (!mounted()) return 0;
  if (!g_freeAt) readSpace();
  return g_free;
}

Hold::Hold() : ok_(false) {
  if (!g_mx) return;
  Lock l;
  if (g_mounted && !g_leaving && !g_formatting) {
    g_holds++;
    ok_ = true;
  }
}
Hold::~Hold() {
  if (!ok_) return;
  Lock l;
  g_holds--;
}

void full(const char* path, char* out, size_t cap) { snprintf(out, cap, "%s%s", SD_MOUNT, path); }

FILE* open(const char* path, const char* mode) {
  char f[sdlogic::PATH_LEN + 8];
  full(path, f, sizeof f);
  return fopen(f, mode);
}
bool remove(const char* path) {
  char f[sdlogic::PATH_LEN + 8];
  full(path, f, sizeof f);
  bool ok = unlink(f) == 0;
  if (ok) changed();
  return ok;
}
bool rename(const char* from, const char* to) {
  char a[sdlogic::PATH_LEN + 8], b[sdlogic::PATH_LEN + 8];
  full(from, a, sizeof a);
  full(to, b, sizeof b);
  unlink(b);   // FatFs does not rename over a file
  bool ok = ::rename(a, b) == 0;
  if (ok) changed();
  return ok;
}
bool mkdirs(const char* dir) {
  char f[sdlogic::PATH_LEN + 8];
  full(dir, f, sizeof f);
  for (char* p = f + strlen(SD_MOUNT) + 1; *p; p++) {
    if (*p != '/') continue;
    *p = 0;
    mkdir(f, 0775);
    *p = '/';
  }
  mkdir(f, 0775);
  struct stat st;
  return stat(f, &st) == 0;
}
long size(const char* path) {
  char f[sdlogic::PATH_LEN + 8];
  full(path, f, sizeof f);
  struct stat st;
  return stat(f, &st) == 0 ? (long)st.st_size : -1;
}
bool writeAtomic(const char* path, const void* head, size_t nh, const void* body, size_t nb) {
  Hold h;
  if (!h.ok()) return false;
  char tmp[sdlogic::PATH_LEN + 8];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE* fp = open(tmp, "wb");
  if (!fp) { ioFailed(); return false; }
  bool ok = (!nh || fwrite(head, 1, nh, fp) == nh) && (!nb || fwrite(body, 1, nb, fp) == nb);
  ok = fclose(fp) == 0 && ok;
  if (!ok) {
    remove(tmp);
    ioFailed();
    return false;
  }
  return rename(tmp, path);
}

bool post(Job fn, void* arg, Job drop) {
  if (!g_q || !mounted()) {
    if (drop) drop(arg);
    return false;
  }
  Item it{fn, drop, arg};
  if (xQueueSend(g_q, &it, 0) != pdTRUE) {
    if (drop) drop(arg);
    return false;
  }
  return true;
}

int format(String& err) {
  if (!g_task) { err = "the card is not used now: switch the audio module on"; return 409; }
  {
    Lock l;
    if (g_formatting) { err = "a format runs already"; return 409; }
    if (g_holds) { err = "a file on the card is open (a sound plays or a recording runs): stop it first"; return 409; }
    g_formatting = true;
    g_fmtDone = 0;
  }
  g_kick = true;
  return 0;
}

#else   // no card slot on this board

void want(User, bool) {}
bool mounted() { return false; }
uint32_t rev() { return 0; }
void changed() {}
void ioFailed() {}
void status(JsonObject o) {
  o["slot"] = false;
  o["mounted"] = false;
}
uint64_t freeBytes() { return 0; }
Hold::Hold() : ok_(false) {}
Hold::~Hold() {}
void full(const char* path, char* out, size_t cap) { snprintf(out, cap, "/sd%s", path); }
FILE* open(const char*, const char*) { return nullptr; }
bool remove(const char*) { return false; }
bool rename(const char*, const char*) { return false; }
bool mkdirs(const char*) { return false; }
long size(const char*) { return -1; }
bool writeAtomic(const char*, const void*, size_t, const void*, size_t) { return false; }
bool post(Job, void* arg, Job drop) {
  if (drop) drop(arg);
  return false;
}
int format(String& err) {
  err = "this board has no microSD slot";
  return 404;
}

#endif

}  // namespace sdcard
}  // namespace gw
