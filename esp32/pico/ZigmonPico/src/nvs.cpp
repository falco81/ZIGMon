// (Pico) NVS and Preferences over one file in LittleFS: /nvs.bin (the Raspberry Pi build's esp32/linux/src/nvs.cpp, on
// the Pico's file system). Written whole (a temporary file, then a rename) a moment after the last commit - commits come
// in bursts, one per Preferences put - and at once before a restart, so a power cut leaves the old or the new settings,
// never half. The same namespaces, keys and types as on the
// ESP, so the firmware's settings code, its backups and restores work unchanged.
#include <Arduino.h>
#include <Preferences.h>
#include <nvs.h>
#include <nvs_flash.h>

#include <LittleFS.h>

#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "pico_platform.h"
#include "zgw_thread.h"

namespace {

struct Entry {
  nvs_type_t type;
  std::vector<uint8_t> v;
};
typedef std::map<std::string, Entry> Ns;

zstd::recursive_mutex g_mx;
std::map<std::string, Ns> g_db;
bool g_loaded = false;
bool g_dirty = false;
std::map<nvs_handle_t, std::pair<std::string, bool>> g_handles;   // handle -> namespace, read-only
nvs_handle_t g_next = 1;

const uint32_t MAGIC = 0x5a475731;   // "ZGW1"

const char* path() { return "/nvs.bin"; }

void load() {
  if (g_loaded) return;
  g_loaded = true;
  if (!gwPicoFsBegin()) return;
  File f = LittleFS.open(path(), "r");
  if (!f) f = LittleFS.open("/nvs.bin.tmp", "r");   // a power cut between the write and the rename
  if (!f) return;
  std::vector<uint8_t> b(f.size());
  size_t n = b.empty() ? 0 : f.read(b.data(), b.size());
  f.close();
  b.resize(n);
  size_t p = 0;
  auto u32 = [&](uint32_t* o) {
    if (p + 4 > b.size()) return false;
    *o = (uint32_t)b[p] | (uint32_t)b[p + 1] << 8 | (uint32_t)b[p + 2] << 16 | (uint32_t)b[p + 3] << 24;
    p += 4;
    return true;
  };
  auto str = [&](std::string* o) {
    uint32_t l;
    if (!u32(&l) || p + l > b.size()) return false;
    o->assign((const char*)&b[p], l);
    p += l;
    return true;
  };
  uint32_t m;
  if (!u32(&m) || m != MAGIC) return;
  while (p < b.size()) {
    std::string ns, key;
    uint32_t type, len;
    if (!str(&ns) || !str(&key) || !u32(&type) || !u32(&len) || p + len > b.size()) break;
    g_db[ns][key] = Entry{(nvs_type_t)type, std::vector<uint8_t>(b.begin() + p, b.begin() + p + len)};
    p += len;
  }
}

void save() {
  std::vector<uint8_t> b;
  auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) b.push_back((uint8_t)(v >> (8 * i))); };
  auto str = [&](const std::string& s) { u32((uint32_t)s.size()); b.insert(b.end(), s.begin(), s.end()); };
  u32(MAGIC);
  for (auto& ns : g_db)
    for (auto& kv : ns.second) {
      str(ns.first);
      str(kv.first);
      u32((uint32_t)kv.second.type);
      u32((uint32_t)kv.second.v.size());
      b.insert(b.end(), kv.second.v.begin(), kv.second.v.end());
    }
  if (!gwPicoFsBegin()) return;
  const char* tmp = "/nvs.bin.tmp";
  File f = LittleFS.open(tmp, "w");
  if (!f) return;
  size_t w = f.write(b.data(), b.size());
  f.close();
  if (w != b.size()) { LittleFS.remove(tmp); return; }
  LittleFS.remove(path());
  LittleFS.rename(tmp, path());
  g_dirty = false;
}

bool validName(const char* s) { return s && *s && strlen(s) < NVS_KEY_NAME_MAX_SIZE; }

esp_err_t setRaw(nvs_handle_t h, const char* key, nvs_type_t t, const void* v, size_t n) {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  auto it = g_handles.find(h);
  if (it == g_handles.end()) return ESP_ERR_NVS_INVALID_HANDLE;
  if (it->second.second) return ESP_ERR_NVS_READ_ONLY;
  if (!validName(key)) return ESP_ERR_NVS_INVALID_NAME;
  load();
  g_db[it->second.first][key] = Entry{t, std::vector<uint8_t>((const uint8_t*)v, (const uint8_t*)v + n)};
  g_dirty = true;
  return ESP_OK;
}
esp_err_t getRaw(nvs_handle_t h, const char* key, nvs_type_t t, std::vector<uint8_t>* out) {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  auto it = g_handles.find(h);
  if (it == g_handles.end()) return ESP_ERR_NVS_INVALID_HANDLE;
  if (!validName(key)) return ESP_ERR_NVS_INVALID_NAME;
  load();
  auto ns = g_db.find(it->second.first);
  if (ns == g_db.end()) return ESP_ERR_NVS_NOT_FOUND;
  auto e = ns->second.find(key);
  if (e == ns->second.end() || e->second.type != t) return ESP_ERR_NVS_NOT_FOUND;
  *out = e->second.v;
  return ESP_OK;
}
template <typename T>
esp_err_t getNum(nvs_handle_t h, const char* key, nvs_type_t t, T* out) {
  std::vector<uint8_t> v;
  esp_err_t e = getRaw(h, key, t, &v);
  if (e != ESP_OK) return e;
  if (v.size() != sizeof(T)) return ESP_ERR_NVS_NOT_FOUND;
  memcpy(out, v.data(), sizeof(T));
  return ESP_OK;
}

}  // namespace

void gwPicoNvsFlush() {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  if (g_dirty) save();
}

// the writer: saves a moment after the last commit (a burst of Preferences puts is one write)
namespace {
volatile uint32_t g_commitAt = 0;
volatile bool g_writer = false;
void scheduleSave() {
  g_commitAt = millis();
  if (g_writer) return;
  g_writer = true;
  zstd::thread t([] {
    for (;;) {
      zstd::sleep_ms(250);
      if (millis() - g_commitAt < 1500) continue;
      std::lock_guard<zstd::recursive_mutex> g(g_mx);
      if (g_dirty) save();
      if (!g_dirty) { g_writer = false; return; }
    }
  }, 3072, "nvswrite");
  if (t.joinable()) {
    t.detach();
    return;
  }
  // no room for the writer's task (low memory): written now, and the next commit tries the task again - else g_writer
  // stayed set for good and no setting reached the flash until a restart (a watchdog reset lost them all)
  g_writer = false;
  save();
}
}  // namespace

esp_err_t nvs_flash_init(void) { std::lock_guard<zstd::recursive_mutex> g(g_mx); load(); return ESP_OK; }
esp_err_t nvs_flash_erase(void) {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  load();
  g_db.clear();
  save();
  return ESP_OK;
}
esp_err_t nvs_get_stats(const char*, nvs_stats_t* s) {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  load();
  size_t used = 0;
  for (auto& ns : g_db) used += ns.second.size();
  s->used_entries = used;
  s->total_entries = 65536;
  s->free_entries = s->available_entries = s->total_entries - used;
  s->namespace_count = g_db.size();
  return ESP_OK;
}
esp_err_t nvs_open(const char* ns, nvs_open_mode_t mode, nvs_handle_t* out) {
  if (!validName(ns)) return ESP_ERR_NVS_INVALID_NAME;
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  load();
  if (mode == NVS_READONLY && g_db.find(ns) == g_db.end()) return ESP_ERR_NVS_NOT_FOUND;
  *out = g_next++;
  g_handles[*out] = {ns, mode == NVS_READONLY};
  return ESP_OK;
}
void nvs_close(nvs_handle_t h) { std::lock_guard<zstd::recursive_mutex> g(g_mx); g_handles.erase(h); }
esp_err_t nvs_commit(nvs_handle_t h) {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  if (!g_handles.count(h)) return ESP_ERR_NVS_INVALID_HANDLE;
  if (g_dirty) scheduleSave();
  return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t h, const char* key) {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  auto it = g_handles.find(h);
  if (it == g_handles.end()) return ESP_ERR_NVS_INVALID_HANDLE;
  if (it->second.second) return ESP_ERR_NVS_READ_ONLY;
  load();
  auto ns = g_db.find(it->second.first);
  if (ns == g_db.end() || !ns->second.erase(key)) return ESP_ERR_NVS_NOT_FOUND;
  g_dirty = true;
  return ESP_OK;
}
#define ZGW_NUM(SUF, T, TYPE) \
  esp_err_t nvs_get_##SUF(nvs_handle_t h, const char* k, T* o) { return getNum(h, k, TYPE, o); } \
  esp_err_t nvs_set_##SUF(nvs_handle_t h, const char* k, T v) { return setRaw(h, k, TYPE, &v, sizeof v); }
ZGW_NUM(u8, uint8_t, NVS_TYPE_U8)
ZGW_NUM(i8, int8_t, NVS_TYPE_I8)
ZGW_NUM(u16, uint16_t, NVS_TYPE_U16)
ZGW_NUM(i16, int16_t, NVS_TYPE_I16)
ZGW_NUM(u32, uint32_t, NVS_TYPE_U32)
ZGW_NUM(i32, int32_t, NVS_TYPE_I32)
ZGW_NUM(u64, uint64_t, NVS_TYPE_U64)
ZGW_NUM(i64, int64_t, NVS_TYPE_I64)
esp_err_t nvs_set_str(nvs_handle_t h, const char* k, const char* v) {
  return setRaw(h, k, NVS_TYPE_STR, v, strlen(v) + 1);
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char* k, const void* v, size_t n) { return setRaw(h, k, NVS_TYPE_BLOB, v, n); }
static esp_err_t getVar(nvs_handle_t h, const char* k, nvs_type_t t, void* out, size_t* len) {
  std::vector<uint8_t> v;
  esp_err_t e = getRaw(h, k, t, &v);
  if (e != ESP_OK) return e;
  if (!out) { *len = v.size(); return ESP_OK; }
  if (*len < v.size()) { *len = v.size(); return ESP_ERR_NVS_INVALID_LENGTH; }
  memcpy(out, v.data(), v.size());
  *len = v.size();
  return ESP_OK;
}
esp_err_t nvs_get_str(nvs_handle_t h, const char* k, char* out, size_t* len) { return getVar(h, k, NVS_TYPE_STR, out, len); }
esp_err_t nvs_get_blob(nvs_handle_t h, const char* k, void* out, size_t* len) { return getVar(h, k, NVS_TYPE_BLOB, out, len); }

struct nvs_opaque_iterator_t {
  std::vector<nvs_entry_info_t> items;
  size_t i = 0;
};
esp_err_t nvs_entry_find(const char*, const char* ns, nvs_type_t type, nvs_iterator_t* out) {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  load();
  auto* it = new nvs_opaque_iterator_t();
  for (auto& n : g_db) {
    if (ns && n.first != ns) continue;
    for (auto& kv : n.second) {
      if (type != NVS_TYPE_ANY && kv.second.type != type) continue;
      nvs_entry_info_t e;
      memset(&e, 0, sizeof e);
      snprintf(e.namespace_name, sizeof e.namespace_name, "%s", n.first.c_str());
      snprintf(e.key, sizeof e.key, "%s", kv.first.c_str());
      e.type = kv.second.type;
      it->items.push_back(e);
    }
  }
  if (it->items.empty()) { delete it; *out = nullptr; return ESP_ERR_NVS_NOT_FOUND; }
  *out = it;
  return ESP_OK;
}
esp_err_t nvs_entry_next(nvs_iterator_t* it) {
  if (!it || !*it) return ESP_ERR_INVALID_ARG;
  if (++(*it)->i >= (*it)->items.size()) { delete *it; *it = nullptr; return ESP_ERR_NVS_NOT_FOUND; }
  return ESP_OK;
}
esp_err_t nvs_entry_info(const nvs_iterator_t it, nvs_entry_info_t* out) {
  if (!it) return ESP_ERR_INVALID_ARG;
  *out = it->items[it->i];
  return ESP_OK;
}
void nvs_release_iterator(nvs_iterator_t it) { delete it; }

// ---- Preferences (the Arduino core's: every put commits) -----------------------------------------------------------
namespace {
std::map<const Preferences*, nvs_handle_t> g_prefs;
nvs_handle_t ph(const Preferences* p) {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  auto it = g_prefs.find(p);
  return it == g_prefs.end() ? 0 : it->second;
}
}  // namespace
bool Preferences::begin(const char* name, bool readOnly, const char*) {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  if (g_prefs.count(this)) return false;
  nvs_handle_t h;
  // read-only on a namespace that does not exist yet: the Arduino core fails too (getX then returns defaults)
  if (nvs_open(name, readOnly ? NVS_READONLY : NVS_READWRITE, &h) != ESP_OK) return false;
  g_prefs[this] = h;
  return true;
}
void Preferences::end() {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  auto it = g_prefs.find(this);
  if (it == g_prefs.end()) return;
  nvs_commit(it->second);
  nvs_close(it->second);
  g_prefs.erase(it);
}
bool Preferences::clear() {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  auto it = g_handles.find(ph(this));
  if (it == g_handles.end() || it->second.second) return false;
  g_db[it->second.first].clear();
  g_dirty = true;
  save();
  return true;
}
bool Preferences::remove(const char* key) {
  nvs_handle_t h = ph(this);
  bool ok = nvs_erase_key(h, key) == ESP_OK;
  if (ok) nvs_commit(h);
  return ok;
}
#define ZGW_PUT(NAME, T, SUF) \
  size_t Preferences::NAME(const char* key, T value) { \
    nvs_handle_t h = ph(this); \
    if (nvs_set_##SUF(h, key, value) != ESP_OK || nvs_commit(h) != ESP_OK) return 0; \
    return sizeof(T); \
  }
ZGW_PUT(putChar, int8_t, i8)
ZGW_PUT(putUChar, uint8_t, u8)
ZGW_PUT(putUShort, uint16_t, u16)
ZGW_PUT(putUInt, uint32_t, u32)
size_t Preferences::putBool(const char* key, bool value) { return putUChar(key, value ? 1 : 0); }
size_t Preferences::putString(const char* key, const char* value) {
  nvs_handle_t h = ph(this);
  if (!value || nvs_set_str(h, key, value) != ESP_OK || nvs_commit(h) != ESP_OK) return 0;
  return strlen(value);
}
size_t Preferences::putString(const char* key, String value) { return putString(key, value.c_str()); }
size_t Preferences::putBytes(const char* key, const void* value, size_t len) {
  nvs_handle_t h = ph(this);
  if (!key || !value || !len || nvs_set_blob(h, key, value, len) != ESP_OK || nvs_commit(h) != ESP_OK) return 0;
  return len;
}
bool Preferences::isKey(const char* key) {
  std::lock_guard<zstd::recursive_mutex> g(g_mx);
  auto it = g_handles.find(ph(this));
  if (it == g_handles.end()) return false;
  auto ns = g_db.find(it->second.first);
  return ns != g_db.end() && ns->second.count(key);
}
#define ZGW_GET(NAME, T, SUF) \
  T Preferences::NAME(const char* key, T dflt) { \
    T v = dflt; \
    if (nvs_get_##SUF(ph(this), key, &v) != ESP_OK) return dflt; \
    return v; \
  }
ZGW_GET(getChar, int8_t, i8)
ZGW_GET(getUChar, uint8_t, u8)
ZGW_GET(getUShort, uint16_t, u16)
ZGW_GET(getUInt, uint32_t, u32)
bool Preferences::getBool(const char* key, bool dflt) { return getUChar(key, dflt ? 1 : 0) == 1; }
size_t Preferences::getString(const char* key, char* value, size_t maxLen) {
  size_t len = 0;
  nvs_handle_t h = ph(this);
  if (!key || !value || !maxLen || nvs_get_str(h, key, nullptr, &len) != ESP_OK || len > maxLen) return 0;
  if (nvs_get_str(h, key, value, &len) != ESP_OK) return 0;
  return len;
}
String Preferences::getString(const char* key, String dflt) {
  size_t len = 0;
  nvs_handle_t h = ph(this);
  if (!key || nvs_get_str(h, key, nullptr, &len) != ESP_OK || !len) return dflt;
  std::string b(len, '\0');
  if (nvs_get_str(h, key, &b[0], &len) != ESP_OK) return dflt;
  return String(b.c_str());
}
size_t Preferences::getBytesLength(const char* key) {
  size_t len = 0;
  if (!key || nvs_get_blob(ph(this), key, nullptr, &len) != ESP_OK) return 0;
  return len;
}
size_t Preferences::getBytes(const char* key, void* buf, size_t maxLen) {
  size_t len = getBytesLength(key);
  if (!len || !buf || !maxLen || len > maxLen) return 0;
  if (nvs_get_blob(ph(this), key, buf, &len) != ESP_OK) return 0;
  return len;
}
