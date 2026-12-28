// (Pico) ESP-IDF's partitions and OTA calls on the Pico 2 W, for core_ota.cpp to do what it does on the ESP.
//
// The RP2350 runs its program from the start of the flash; 4 MB hold one program, the settings and the file system,
// not two programs. An update is the gzip image ZIGMon and GitHub serve for this board (esp32_fw_dist.py: the ZIGMon
// marker in the gzip header's comment, then the program compressed): it goes into LittleFS as /fw/appN.gz for the slot
// not running, and arduino-pico's OTA bootloader (picoOTA) writes it over the program at the next restart, checking
// it as it decompresses. The two "slots" app0 and app1 are therefore names: the one running is in the flash, the other
// is its .gz file when there is one. The previous image's .gz is kept while the file system has room for both, so
// core_ota's trial and its rollback (an update that does not confirm itself goes back) work as on an ESP without
// the bootloader's rollback; without room, the old image is gone once the new one is installed (rollback then: the
// UF2 over BOOTSEL).
#include <Arduino.h>
#include <LittleFS.h>
#include <PicoOTA.h>
#include <esp_app_desc.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>

#include <string.h>

extern "C" {
#include "uzlib/uzlib.h"
uint32_t uzlib_crc32(const void* data, unsigned int length, uint32_t crc);
}

#include "pico_platform.h"

namespace {

esp_partition_t g_part[3] = {
    {nullptr, ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, 0, 0, 4096, "app0", false, false},
    {nullptr, ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, 0, 0, 4096, "app1", false, false},
    {nullptr, ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_LITTLEFS, 0, 0, 4096, "littlefs", false, false}};
bool g_init = false;
int g_running = 0;   // which name the program in the flash has (/fw/running)
int g_boot = -1;     // set_boot_partition's choice, -1 = the running one


void otaInit() {
  if (g_init) return;
  g_init = true;
  uint32_t slot = gwPicoAppSlotSize();
  g_part[0].size = g_part[1].size = slot;
  g_part[0].address = 0;
  g_part[1].address = 0;   // not a place in the flash: a file (see above)
  g_part[2].address = (uint32_t)(&_FS_start - (uint8_t*)XIP_BASE);
  g_part[2].size = (uint32_t)(&_FS_end - &_FS_start);
  if (gwPicoFsBegin()) {
    File f = LittleFS.open("/fw/running", "r");
    if (f) {
      int c = f.read();
      g_running = c == '1' ? 1 : 0;
      f.close();
    }
    // the OTA bootloader ran: the image it wrote is the one /fw/pending named (and now the running one)
    File p = LittleFS.open("/fw/pending", "r");
    if (p) {
      int c = p.read();
      p.close();
      LittleFS.remove("/fw/pending");
      if (!LittleFS.exists(_OTA_COMMAND_FILE)) {   // picoOTA deletes its command file once it has written the image
        g_running = c == '1' ? 1 : 0;
        File w = LittleFS.open("/fw/running", "w");
        if (w) {
          w.write((uint8_t)('0' + g_running));
          w.close();
        }
      }
    }
  }
}

String gzPath(int i) { return String("/fw/app") + i + ".gz"; }
int idx(const esp_partition_t* p) { return p == &g_part[0] ? 0 : p == &g_part[1] ? 1 : p == &g_part[2] ? 2 : -1; }

struct OtaFile {
  File f;
  int slot;
  size_t n;
};
OtaFile* g_ota = nullptr;

// The ZIGMon marker from a .gz image's header comment (gzip FLG.FCOMMENT), as the ESP image has it in its data
bool markerOf(const String& path, char* out, size_t cap) {
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  uint8_t h[10];
  bool ok = false;
  if (f.read(h, 10) == 10 && h[0] == 0x1f && h[1] == 0x8b && h[2] == 8) {
    uint8_t flg = h[3];
    if (flg & 4) {   // FEXTRA
      uint8_t x[2];
      if (f.read(x, 2) == 2) f.seek(f.position() + (x[0] | (x[1] << 8)));
    }
    if (flg & 8) {   // FNAME
      int c;
      while ((c = f.read()) > 0) {}
    }
    if (flg & 16) {  // FCOMMENT
      size_t n = 0;
      int c;
      while ((c = f.read()) > 0) {
        if (n + 1 < cap) out[n++] = (char)c;
      }
      out[n] = 0;
      ok = n > 7 && !strncmp(out, "ZGWFW1|", 7);
    }
  }
  f.close();
  return ok;
}

// The whole update checked before the OTA bootloader is ever told to copy it, so a bad file cannot reach the flash:
// the gzip header's marker for this chip and board, the program inflated end to end (uzlib, 32 KB window) with gzip's
// CRC-32 and size matching, at most the program's slot, an RP2350 vector table at its start (the stack in SRAM, the
// reset handler a Thumb address inside the slot), and the same marker inside the program. The SHA-256 ZIGMon or the
// signed firmware.json announced was checked by core_ota as the bytes came. nullptr when good, else why.
uzlib_uncomp* g_uz = nullptr;
File g_uzFile;
uint8_t g_uzIn[1024];
int uzRead(uzlib_uncomp* d) {
  int n = g_uzFile.read(g_uzIn, sizeof g_uzIn);
  if (n <= 0) return -1;
  d->source = g_uzIn + 1;
  d->source_limit = g_uzIn + n;
  return g_uzIn[0];
}
const char* verifyImage(const String& path, uint32_t slot, const char* mk) {
  if (!strstr(mk, "|rp2350|") || !strstr(mk, "|rpi-pico2w|")) return "the image is not for the Pico 2 W (rp2350 / rpi-pico2w)";
  File f = LittleFS.open(path, "r");
  if (!f) return "the image cannot be read back";
  size_t total = f.size();
  uint8_t tail[8];
  f.seek(total - 8);
  if (total < 32 || f.read(tail, 8) != 8) { f.close(); return "the image is cut short"; }
  uint32_t wantCrc = tail[0] | tail[1] << 8 | tail[2] << 16 | (uint32_t)tail[3] << 24;
  uint32_t wantLen = tail[4] | tail[5] << 8 | tail[6] << 16 | (uint32_t)tail[7] << 24;
  if (wantLen < 4096 || wantLen > slot) { f.close(); return "the program it holds does not fit this board's 2 MB"; }
  f.seek(0);
  g_uzFile = f;
  uint8_t* dict = (uint8_t*)malloc(32768);
  uint8_t* out = (uint8_t*)malloc(4096);
  g_uz = (uzlib_uncomp*)calloc(1, sizeof(uzlib_uncomp));
  const char* why = nullptr;
  if (!dict || !out || !g_uz) why = "not enough memory to check the image";
  uint32_t crc = 0xFFFFFFFF, got = 0;
  size_t mkLen = strlen(mk), mkAt = 0;
  bool mkFound = false;
  if (!why) {
    uzlib_init();
    g_uz->source = nullptr;
    g_uz->source_limit = nullptr;
    g_uz->source_read_cb = uzRead;
    uzlib_uncompress_init(g_uz, dict, 32768);
    if (uzlib_gzip_parse_header(g_uz) != TINF_OK) why = "not a gzip stream";
  }
  while (!why) {
    g_uz->dest_start = g_uz->dest = out;
    g_uz->dest_limit = out + 4096;
    int r = uzlib_uncompress(g_uz);
    size_t n = (size_t)(g_uz->dest - out);
    if (n) {
      if (got == 0 && n >= 8) {
        uint32_t sp = out[0] | out[1] << 8 | out[2] << 16 | (uint32_t)out[3] << 24;
        uint32_t pc = out[4] | out[5] << 8 | out[6] << 16 | (uint32_t)out[7] << 24;
        if (sp < 0x20000000u || sp > 0x20082000u || !(pc & 1) || pc < XIP_BASE || pc >= XIP_BASE + slot)
          why = "the program does not start with an RP2350 vector table";
      }
      crc = uzlib_crc32(out, n, crc);
      for (size_t i = 0; i < n && !mkFound; i++) {   // the marker, also across two pieces
        mkAt = out[i] == (uint8_t)mk[mkAt] ? mkAt + 1 : out[i] == (uint8_t)mk[0] ? 1 : 0;
        if (mkAt == mkLen) mkFound = true;
      }
      got += n;
      if (got > slot) why = "the program it holds does not fit this board's 2 MB";
    }
    if (r == TINF_DONE) break;
    if (r != TINF_OK) why = "the compressed program is damaged";
  }
  f.close();
  g_uzFile = File();
  free(dict);
  free(out);
  free(g_uz);
  g_uz = nullptr;
  if (!why && (got != wantLen || (crc ^ 0xFFFFFFFF) != wantCrc)) why = "the program does not match its CRC-32 or size";
  if (!why && !mkFound) why = "the program does not carry the marker its header names";
  return why;
}

}  // namespace

const char* gwPicoOtaLastProblem = nullptr;

uint32_t gwPicoAppSlotSize() {
  extern uint8_t __flash_binary_start;
  return (uint32_t)(&_FS_start - &__flash_binary_start);
}

bool gwPicoOtaPending() { return gwPicoFsBegin() && LittleFS.exists(_OTA_COMMAND_FILE); }

const esp_app_desc_t* esp_app_get_description(void) {
  static esp_app_desc_t d;
  if (!d.magic_word) {
    d.magic_word = ESP_APP_DESC_MAGIC_WORD;
    snprintf(d.version, sizeof d.version, "%s", gwPicoFwVersion());
    snprintf(d.project_name, sizeof d.project_name, "ZigmonGateway");
    snprintf(d.time, sizeof d.time, "%s", __TIME__);
    snprintf(d.date, sizeof d.date, "%s", __DATE__);
    snprintf(d.idf_ver, sizeof d.idf_ver, "arduino-pico %s", ARDUINO_PICO_VERSION_STR);
  }
  return &d;
}
int esp_app_get_elf_sha256(char* dst, size_t size) {
  if (size) dst[0] = 0;
  return 0;
}

struct esp_partition_iterator_opaque_ {
  int at;
  esp_partition_type_t type;
  esp_partition_subtype_t sub;
  char label[17];
};
static bool matches(int i, esp_partition_type_t type, esp_partition_subtype_t sub, const char* label) {
  return (type == ESP_PARTITION_TYPE_ANY || type == g_part[i].type) &&
         (sub == ESP_PARTITION_SUBTYPE_ANY || sub == g_part[i].subtype) && (!label || !*label || !strcmp(label, g_part[i].label));
}
const esp_partition_t* esp_partition_find_first(esp_partition_type_t type, esp_partition_subtype_t sub, const char* label) {
  otaInit();
  for (int i = 0; i < 3; i++) if (matches(i, type, sub, label)) return &g_part[i];
  return nullptr;
}
esp_partition_iterator_t esp_partition_find(esp_partition_type_t type, esp_partition_subtype_t sub, const char* label) {
  otaInit();
  for (int i = 0; i < 3; i++) {
    if (matches(i, type, sub, label)) {
      auto* it = new esp_partition_iterator_opaque_{i, type, sub, {0}};
      snprintf(it->label, sizeof it->label, "%s", label ? label : "");
      return it;
    }
  }
  return nullptr;
}
const esp_partition_t* esp_partition_get(esp_partition_iterator_t it) { return it && it->at < 3 ? &g_part[it->at] : nullptr; }
esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t it) {
  if (!it) return nullptr;
  for (int i = it->at + 1; i < 3; i++) {
    if (matches(i, it->type, it->sub, it->label)) {
      it->at = i;
      return it;
    }
  }
  delete it;
  return nullptr;
}
void esp_partition_iterator_release(esp_partition_iterator_t it) { delete it; }
esp_err_t esp_partition_read(const esp_partition_t* p, size_t off, void* dst, size_t n) {
  otaInit();
  int i = idx(p);
  if (i < 0) return ESP_ERR_INVALID_ARG;
  if (i == g_running) {   // the program in the flash
    extern uint8_t __flash_binary_start;
    if (off + n > p->size) return ESP_ERR_INVALID_SIZE;
    memcpy(dst, &__flash_binary_start + off, n);
    return ESP_OK;
  }
  if (i == 2) {
    if (off + n > p->size) return ESP_ERR_INVALID_SIZE;
    memcpy(dst, &_FS_start + off, n);
    return ESP_OK;
  }
  // the other slot is a compressed file: its bytes as stored
  File f = LittleFS.open(gzPath(i), "r");
  if (!f) return ESP_ERR_NOT_FOUND;
  f.seek(off);
  size_t got = f.read((uint8_t*)dst, n);
  f.close();
  if (got < n) memset((uint8_t*)dst + got, 0xFF, n - got);
  return ESP_OK;
}

esp_err_t esp_ota_begin(const esp_partition_t* p, size_t, esp_ota_handle_t* out) {
  otaInit();
  int i = idx(p);
  if (i < 0 || i > 1 || i == g_running) return ESP_ERR_INVALID_ARG;
  if (!gwPicoFsBegin()) return ESP_FAIL;
  if (g_ota) {
    g_ota->f.close();
    LittleFS.remove(gzPath(g_ota->slot) + ".new");
    delete g_ota;
    g_ota = nullptr;
  }
  LittleFS.mkdir("/fw");
  LittleFS.remove(_OTA_COMMAND_FILE);   // an install not done yet is replaced by this one
  String tmp = gzPath(i) + ".new";
  // room: the old image of this slot goes first when the new one would not fit beside it
  File f = LittleFS.open(tmp, "w");
  if (!f) return ESP_FAIL;
  g_ota = new OtaFile{f, i, 0};
  *out = 1;
  return ESP_OK;
}
esp_err_t esp_ota_write(esp_ota_handle_t, const void* d, size_t n) {
  if (!g_ota) return ESP_ERR_INVALID_STATE;
  size_t w = g_ota->f.write((const uint8_t*)d, n);
  if (w != n && g_ota->n == 0) return ESP_ERR_NO_MEM;
  if (w != n) {
    // the file system is full: make room by dropping the old image of this slot (the previous firmware), retry once
    LittleFS.remove(gzPath(g_ota->slot));
    size_t w2 = g_ota->f.write((const uint8_t*)d + w, n - w);
    if (w2 != n - w) return ESP_ERR_NO_MEM;
  }
  g_ota->n += n;
  return ESP_OK;
}
esp_err_t esp_ota_end(esp_ota_handle_t) {
  if (!g_ota) return ESP_ERR_INVALID_STATE;
  OtaFile o = *g_ota;
  delete g_ota;
  g_ota = nullptr;
  o.f.close();
  String tmp = gzPath(o.slot) + ".new";
  char mk[96];
  if (!markerOf(tmp, mk, sizeof mk)) {
    gwPicoOtaLastProblem = "no ZGWFW1 marker in the gzip header";
    LittleFS.remove(tmp);
    return ESP_ERR_OTA_VALIDATE_FAILED;
  }
  gwPicoOtaLastProblem = verifyImage(tmp, g_part[o.slot].size, mk);
  if (gwPicoOtaLastProblem) {   // never handed to the OTA bootloader
    LittleFS.remove(tmp);
    return ESP_ERR_OTA_VALIDATE_FAILED;
  }
  LittleFS.remove(gzPath(o.slot));
  if (!LittleFS.rename(tmp, gzPath(o.slot))) {
    LittleFS.remove(tmp);
    return ESP_FAIL;
  }
  return ESP_OK;
}
esp_err_t esp_ota_abort(esp_ota_handle_t) {
  if (g_ota) {
    g_ota->f.close();
    LittleFS.remove(gzPath(g_ota->slot) + ".new");
    delete g_ota;
    g_ota = nullptr;
  }
  return ESP_OK;
}
esp_err_t esp_ota_set_boot_partition(const esp_partition_t* p) {
  otaInit();
  int i = idx(p);
  if (i < 0 || i > 1) return ESP_ERR_INVALID_ARG;
  if (i == g_running) {   // staying: nothing to install
    LittleFS.remove(_OTA_COMMAND_FILE);
    LittleFS.remove("/fw/pending");
    g_boot = -1;
    return ESP_OK;
  }
  if (!LittleFS.exists(gzPath(i))) return ESP_ERR_NOT_FOUND;
  {
    char mk[96];
    gwPicoOtaLastProblem = markerOf(gzPath(i), mk, sizeof mk) ? verifyImage(gzPath(i), g_part[i].size, mk) : "no marker";
    if (gwPicoOtaLastProblem) return ESP_ERR_OTA_VALIDATE_FAILED;   // checked again right before the copy is asked
  }
  picoOTA.begin();
  if (!picoOTA.addFile(gzPath(i).c_str())) return ESP_FAIL;
  if (!picoOTA.commit()) return ESP_FAIL;
  File w = LittleFS.open("/fw/pending", "w");
  if (!w) return ESP_FAIL;
  w.write((uint8_t)('0' + i));
  w.close();
  g_boot = i;
  return ESP_OK;
}
const esp_partition_t* esp_ota_get_boot_partition(void) { otaInit(); return &g_part[g_boot >= 0 ? g_boot : g_running]; }
const esp_partition_t* esp_ota_get_running_partition(void) { otaInit(); return &g_part[g_running]; }
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) { otaInit(); return &g_part[g_running ? 0 : 1]; }
esp_err_t esp_ota_get_partition_description(const esp_partition_t* p, esp_app_desc_t* d) {
  otaInit();
  int i = idx(p);
  if (i < 0 || i > 1) return ESP_ERR_NOT_FOUND;
  if (i == g_running) {
    *d = *esp_app_get_description();
    return ESP_OK;
  }
  char mk[96];
  if (!markerOf(gzPath(i), mk, sizeof mk)) return ESP_ERR_NOT_FOUND;
  memset(d, 0, sizeof *d);
  d->magic_word = ESP_APP_DESC_MAGIC_WORD;
  const char* v0 = mk + 7;
  const char* v1 = strchr(v0, '|');
  size_t n = v1 ? (size_t)(v1 - v0) : 0;
  if (n == 0 || n >= sizeof d->version) return ESP_ERR_NOT_FOUND;
  memcpy(d->version, v0, n);
  snprintf(d->project_name, sizeof d->project_name, "ZigmonGateway");
  return ESP_OK;
}
esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) { return ESP_OK; }
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot(void) { return ESP_ERR_NOT_SUPPORTED; }
const esp_partition_t* esp_ota_get_last_invalid_partition(void) { return nullptr; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t* p, esp_ota_img_states_t* s) {
  otaInit();
  int i = idx(p);
  if (i < 0 || i > 1) return ESP_ERR_NOT_FOUND;
  *s = ESP_OTA_IMG_VALID;   // the trial and the rollback are core_ota's (NVS)
  if (i == g_running) return ESP_OK;
  return LittleFS.exists(gzPath(i)) ? ESP_OK : ESP_ERR_NOT_FOUND;
}
bool esp_ota_check_rollback_is_possible(void) { otaInit(); return LittleFS.exists(gzPath(g_running ? 0 : 1)); }
