// ZIGMon ESP32 Gateway - (sdcard 1.1.0) the microSD card's file manager (see core_sdfm.h).
#include "core_sdfm.h"

#include "backup_logic.h"
#include "core_download.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sdcard.h"
#include "core_util.h"
#include "irrf_common.h"
#include "sd_logic.h"

#if GW_WITH_SDCARD
#include <dirent.h>
#include <stdio.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/unistd.h>
#endif

namespace gw {
namespace sdfm {

namespace {

#if GW_WITH_SDCARD
const char* const TAG = "sdcard";

void answer(https::Response& r, JsonDocument& d) {
  if (d["ok"].isNull()) d["ok"] = true;
  serializeJson(d, r.body);
}

constexpr size_t LIST_MAX = 1000;          // entries in one answer (a folder with more says "more")
constexpr size_t READ_MAX = 12288;         // a read's bytes (16 KB of base64)
constexpr uint32_t PIECE_MAX = 16384;      // an upload's piece
constexpr uint32_t DELETE_BUDGET_MS = 20000;

// The card for a file-manager call: leased (mounted within 3 s), or why not
bool card(https::Response& r) {
  if (sdcard::lease(3000)) return true;
  JsonDocument d(jsonAlloc());
  sdcard::status(d.to<JsonObject>());
  String w = String("no microSD card to use: ") + (d["why"] | (d["busy"].is<const char*>() ? "it is being formatted" : "not mounted"));
  https::error(r, 409, w.c_str());
  return false;
}

// A clean card path from a call's field, or 400
bool pathOf(JsonObjectConst in, const char* key, char* out, size_t cap, https::Response& r, bool allowRoot = true) {
  const char* p = in[key] | "";
  if (sdlogic::fmClean(p, out, cap, allowRoot)) return true;
  String e = String(key) + ": a path on the card (\"/folder/name\"), names of up to 99 bytes without \\ : * ? \" < > |, "
             "no \"..\", 199 bytes at most" + (allowRoot ? "" : ", not the card's root");
  https::error(r, 400, e.c_str());
  return false;
}

bool statOf(const char* path, struct stat* st) {
  char f[sdlogic::FM_PATH + 8];
  sdcard::fullAny(path, f, sizeof f);
  return stat(f, st) == 0;
}

// ---- the download the web page streams (core_download.h "sdcard") ---------------------------------------------------
char g_pick[sdlogic::FM_PATH] = "";
sdcard::Hold* g_dlHold = nullptr;
FILE* g_dlF = nullptr;
bool dlOpen(char* name, size_t cap, uint32_t* len, String& err) {
  if (!g_pick[0]) { err = "no file picked"; return false; }
  if (g_dlF) { err = "a download from the card runs"; return false; }
  g_dlHold = new sdcard::Hold();
  struct stat st;
  bool ok = g_dlHold->ok() && statOf(g_pick, &st) && S_ISREG(st.st_mode);
  char f[sdlogic::FM_PATH + 8];
  sdcard::fullAny(g_pick, f, sizeof f);
  g_dlF = ok ? fopen(f, "rb") : nullptr;
  if (!g_dlF) {
    delete g_dlHold;
    g_dlHold = nullptr;
    err = "the file is not on the card";
    return false;
  }
  copyStr(name, cap, sdlogic::fmBase(g_pick));
  *len = (uint32_t)st.st_size;
  return true;
}
size_t dlRead(uint32_t off, uint8_t* buf, size_t n) {
  if (!g_dlF || fseek(g_dlF, (long)off, SEEK_SET) != 0) return 0;
  return fread(buf, 1, n, g_dlF);
}
void dlClose() {
  if (g_dlF) fclose(g_dlF);
  g_dlF = nullptr;
  delete g_dlHold;
  g_dlHold = nullptr;
  g_pick[0] = 0;
}
const download::Source kSource = {"sdcard", false, "application/octet-stream", dlOpen, dlRead, dlClose};
bool g_srcAdded = false;

// ---- the calls ----------------------------------------------------------------------------------------------------
void info(https::Response& r) {
  sdcard::lease(0);   // the page looks: the card is wanted (it mounts in a moment, the page polls)
  JsonDocument d(jsonAlloc());
  JsonObject c = d["card"].to<JsonObject>();
  sdcard::status(c);
  sdcard::info(d["layout"].to<JsonObject>());
  d["upload_max"] = PIECE_MAX;
  d["read_max"] = (uint32_t)READ_MAX;
  answer(r, d);
}

void list(JsonObjectConst in, https::Response& r) {
  char path[sdlogic::FM_PATH];
  if (!pathOf(in, "path", path, sizeof path, r)) return;
  if (!card(r)) return;
  sdcard::Hold h;
  if (!h.ok()) { https::error(r, 409, "no microSD card"); return; }
  char full[sdlogic::FM_PATH + 8];
  sdcard::fullAny(path, full, sizeof full);
  DIR* dp = opendir(full);
  if (!dp) {
    struct stat st;
    https::error(r, statOf(path, &st) ? 400 : 404, statOf(path, &st) ? "not a folder" : "no such folder on the card");
    return;
  }
  JsonDocument d(jsonAlloc());
  d["path"] = path;
  JsonArray a = d["entries"].to<JsonArray>();
  size_t n = 0, files = 0, dirs = 0;
  uint64_t bytes = 0;
  bool more = false;
  char fp[sdlogic::FM_PATH + 8 + 260];   // a name readdir gives (made elsewhere) may be up to 255 bytes
  while (struct dirent* e = readdir(dp)) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    if (n >= LIST_MAX) { more = true; break; }
    snprintf(fp, sizeof fp, "%s/%s", full, e->d_name);
    struct stat st;
    if (stat(fp, &st) != 0) continue;
    JsonObject o = a.add<JsonObject>();
    o["name"] = (const char*)e->d_name;
    bool dir = S_ISDIR(st.st_mode);
    o["dir"] = dir;
    if (!dir) {
      o["size"] = (uint32_t)st.st_size;
      bytes += (uint64_t)st.st_size;
      files++;
    } else {
      dirs++;
    }
    o["mtime"] = (uint32_t)st.st_mtime;
    if (!sdlogic::fmName(e->d_name)) o["odd"] = true;   // a name the manager cannot change (made elsewhere)
    n++;
  }
  closedir(dp);
  d["files"] = (uint32_t)files;
  d["dirs"] = (uint32_t)dirs;
  d["bytes"] = bytes;
  d["more"] = more;
  if (d.overflowed()) { https::error(r, 503, "the folder's list does not fit in memory"); return; }
  answer(r, d);
}

void mkdirCall(JsonObjectConst in, const char* who, https::Response& r) {
  char path[sdlogic::FM_PATH];
  if (!pathOf(in, "path", path, sizeof path, r, false)) return;
  if (!card(r)) return;
  sdcard::Hold h;
  struct stat st;
  if (statOf(path, &st)) { https::error(r, 409, S_ISDIR(st.st_mode) ? "that folder is there already" : "a file of that name is there"); return; }
  char parent[sdlogic::FM_PATH];
  sdlogic::fmParent(path, parent, sizeof parent);
  if (!statOf(parent, &st) || !S_ISDIR(st.st_mode)) { https::error(r, 404, "the folder it goes in is not on the card"); return; }
  char f[sdlogic::FM_PATH + 8];
  sdcard::fullAny(path, f, sizeof f);
  if (mkdir(f, 0775) != 0) { sdcard::ioFailed(); https::error(r, 500, "the card did not make the folder"); return; }
  sdcard::changed();
  LOGI(TAG, "folder %s made (%s)", path, who);
  JsonDocument d(jsonAlloc());
  d["path"] = path;
  answer(r, d);
}

void renameCall(JsonObjectConst in, const char* who, https::Response& r) {
  char from[sdlogic::FM_PATH], to[sdlogic::FM_PATH];
  if (!pathOf(in, "path", from, sizeof from, r, false) || !pathOf(in, "to", to, sizeof to, r, false)) return;
  if (!strcmp(from, to)) { JsonDocument d(jsonAlloc()); d["path"] = to; answer(r, d); return; }
  if (strcasecmp(from, to) && sdlogic::fmInside(from, to)) { https::error(r, 400, "a folder cannot go into itself"); return; }
  if (!card(r)) return;
  if (sdcard::inUse(from)) { https::error(r, 409, "it plays or records now: stop it first"); return; }
  sdcard::Hold h;
  struct stat st;
  if (!statOf(from, &st)) { https::error(r, 404, "not on the card"); return; }
  bool caseOnly = !strcasecmp(from, to);   // FAT's names ignore case: "a.txt" -> "A.txt" is the same file
  struct stat st2;
  if (!caseOnly && statOf(to, &st2)) { https::error(r, 409, "something of that name is there already"); return; }
  char parent[sdlogic::FM_PATH];
  sdlogic::fmParent(to, parent, sizeof parent);
  if (!statOf(parent, &st2) || !S_ISDIR(st2.st_mode)) { https::error(r, 404, "the folder it goes to is not on the card"); return; }
  char a[sdlogic::FM_PATH + 8], b[sdlogic::FM_PATH + 8];
  sdcard::fullAny(from, a, sizeof a);
  sdcard::fullAny(to, b, sizeof b);
  if (::rename(a, b) != 0) { sdcard::ioFailed(); https::error(r, 500, "the card refused the new name"); return; }
  sdcard::changed();
  LOGI(TAG, "%s renamed to %s (%s)", from, to, who);
  JsonDocument d(jsonAlloc());
  d["path"] = to;
  answer(r, d);
}

// Everything under a folder, then the folder: one entry at a time (no recursion: a fixed buffer, any depth), within a
// time budget - the rest goes with the next call ("partial": true)
bool rmTree(const char* root, uint32_t* files, uint32_t* dirs, bool* partial) {
  char* p = (char*)bigAlloc(sdlogic::FM_PATH + 8 + 2 * sdlogic::FM_NAME);
  if (!p) return false;
  const size_t cap = sdlogic::FM_PATH + 8 + 2 * sdlogic::FM_NAME;
  sdcard::fullAny(root, p, cap);
  const size_t rootLen = strlen(p);
  uint32_t t0 = millis();
  bool ok = true;
  while (ok) {
    if (millis() - t0 > DELETE_BUDGET_MS) { *partial = true; break; }
    DIR* dp = opendir(p);
    if (!dp) { ok = false; break; }
    struct dirent* e;
    bool descended = false, removedOne = false;
    while ((e = readdir(dp))) {
      if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
      size_t l = strlen(p);
      if (l + 1 + strlen(e->d_name) + 1 > cap) { ok = false; break; }   // deeper than the buffer: left alone
      p[l] = '/';
      strcpy(p + l + 1, e->d_name);
      struct stat st;
      if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) { descended = true; break; }
      if (unlink(p) == 0) { (*files)++; removedOne = true; }
      else ok = false;
      p[l] = 0;
      if (!ok) break;
    }
    closedir(dp);
    if (!ok) break;
    if (descended || removedOne) continue;   // into the sub-folder / the same folder again (readdir after unlink)
    // empty: the folder goes, then its parent again (until the root of the delete)
    if (rmdir(p) != 0) { ok = false; break; }
    (*dirs)++;
    if (strlen(p) <= rootLen) break;
    *strrchr(p, '/') = 0;
  }
  bigFree(p);
  return ok;
}

void deleteCall(JsonObjectConst in, const char* who, https::Response& r) {
  char path[sdlogic::FM_PATH];
  if (!pathOf(in, "path", path, sizeof path, r, false)) return;
  bool recursive = in["recursive"] | false;
  if (!card(r)) return;
  if (sdcard::inUse(path)) { https::error(r, 409, "it plays or records now: stop it first"); return; }
  sdcard::Hold h;
  struct stat st;
  if (!statOf(path, &st)) { https::error(r, 404, "not on the card"); return; }
  char f[sdlogic::FM_PATH + 8];
  sdcard::fullAny(path, f, sizeof f);
  JsonDocument d(jsonAlloc());
  if (!S_ISDIR(st.st_mode)) {
    if (unlink(f) != 0) { sdcard::ioFailed(); https::error(r, 500, "the card did not delete it"); return; }
    d["files"] = 1;
  } else if (!recursive) {
    if (rmdir(f) != 0) { https::error(r, 409, "the folder is not empty: delete it with everything in it"); return; }
    d["dirs"] = 1;
  } else {
    uint32_t files = 0, dirs = 0;
    bool partial = false;
    bool ok = rmTree(path, &files, &dirs, &partial);
    sdcard::changed();
    LOGI(TAG, "%s deleted with %lu file(s) and %lu folder(s)%s (%s)", path, (unsigned long)files, (unsigned long)dirs,
         partial ? " so far" : "", who);
    if (!ok) { https::error(r, 500, "the card did not delete everything in it (a name too long, or the card stopped)"); return; }
    d["files"] = files;
    d["dirs"] = dirs;
    d["partial"] = partial;   // more left: call again
    answer(r, d);
    return;
  }
  sdcard::changed();
  LOGI(TAG, "%s deleted (%s)", path, who);
  answer(r, d);
}

void formatCall(JsonObjectConst in, const char* who, https::Response& r) {
  if (!sdlogic::formatConfirmed(in["confirm"] | "")) { https::error(r, 400, "confirm: type FORMAT (every file on the card is lost)"); return; }
  sdcard::lease(0);
  String err;
  int st = sdcard::format(err);
  if (st) { https::error(r, st, err.c_str()); return; }
  LOGW(TAG, "the microSD card is being formatted (FAT32) from %s", who);
  JsonDocument d(jsonAlloc());
  d["busy"] = "formatting";
  answer(r, d);
}

// (ZIGMon) a piece of a file: {size, offset, length, data (base64), eof}
void readCall(JsonObjectConst in, https::Response& r) {
  char path[sdlogic::FM_PATH];
  if (!pathOf(in, "path", path, sizeof path, r, false)) return;
  long off = 0, len = (long)READ_MAX;
  if (!in["offset"].isNull() && (!irrf::jsonLong(in["offset"], &off) || off < 0)) { https::error(r, 400, "offset: 0 or more"); return; }
  if (!in["length"].isNull() && (!irrf::jsonLong(in["length"], &len) || len < 1)) { https::error(r, 400, "length: 1 or more"); return; }
  if (len > (long)READ_MAX) len = (long)READ_MAX;
  if (!card(r)) return;
  sdcard::Hold h;
  struct stat st;
  if (!statOf(path, &st) || !S_ISREG(st.st_mode)) { https::error(r, 404, "no such file on the card"); return; }
  char f[sdlogic::FM_PATH + 8];
  sdcard::fullAny(path, f, sizeof f);
  FILE* fp = fopen(f, "rb");
  uint8_t* buf = (uint8_t*)bigAlloc(READ_MAX);
  char* b64 = (char*)bigAlloc(backup::b64Len(READ_MAX) + 1);
  size_t got = 0;
  bool ok = fp && buf && b64 && (off == 0 || fseek(fp, off, SEEK_SET) == 0);
  if (ok && off < (long)st.st_size) got = fread(buf, 1, (size_t)len, fp);
  if (ok && ferror(fp)) ok = false;
  if (fp) fclose(fp);
  if (!ok) {
    if (buf) bigFree(buf);
    if (b64) bigFree(b64);
    if (!fp) sdcard::ioFailed();
    https::error(r, fp ? 500 : 404, fp ? "the card stopped answering" : "the file did not open");
    return;
  }
  backup::b64Encode(buf, got, b64, backup::b64Len(READ_MAX) + 1);
  {
    JsonDocument d(jsonAlloc());
    d["size"] = (uint32_t)st.st_size;
    d["offset"] = (uint32_t)off;
    d["length"] = (uint32_t)got;
    d["mtime"] = (uint32_t)st.st_mtime;
    d["data"] = (const char*)b64;
    d["eof"] = (uint64_t)off + got >= (uint64_t)st.st_size;
    answer(r, d);
  }
  bigFree(buf);
  bigFree(b64);
}

// (the web page) the file the next POST /api/dl {"what": "sdcard"} streams
void pickCall(JsonObjectConst in, https::Response& r) {
  char path[sdlogic::FM_PATH];
  if (!pathOf(in, "path", path, sizeof path, r, false)) return;
  if (!card(r)) return;
  sdcard::Hold h;
  struct stat st;
  if (!statOf(path, &st) || !S_ISREG(st.st_mode)) { https::error(r, 404, "no such file on the card"); return; }
  // (an earlier pick whose link was never fetched kept its file open: every later pick was refused until a restart)
  if (g_dlF && g_srcAdded) download::dropUnfetched(&kSource);
  if (g_dlF) { https::error(r, 409, "a download from the card runs: one at a time"); return; }
  if (!g_srcAdded) g_srcAdded = download::addSource(&kSource);
  if (!g_srcAdded) { https::error(r, 503, "no room for another download source"); return; }
  copyStr(g_pick, sizeof g_pick, path);
  JsonDocument d(jsonAlloc());
  d["what"] = "sdcard";
  d["size"] = (uint32_t)st.st_size;
  answer(r, d);
}

// A query value, url-decoded
bool queryStr(httpd_req_t* req, const char* key, char* out, size_t cap) {
  size_t ql = httpd_req_get_url_query_len(req);
  if (!ql || ql > 600) return false;
  char* q = (char*)bigAlloc(ql + 1);
  char* raw = (char*)bigAlloc(ql + 1);
  bool ok = q && raw && httpd_req_get_url_query_str(req, q, ql + 1) == ESP_OK &&
            httpd_query_key_value(q, key, raw, ql + 1) == ESP_OK && sdlogic::fmUrlDecode(raw, strlen(raw), out, cap);
  if (q) bigFree(q);
  if (raw) bigFree(raw);
  return ok;
}
bool queryNum(httpd_req_t* req, const char* key, uint32_t* v) {
  char s[16];
  if (!queryStr(req, key, s, sizeof s) || !s[0]) return false;
  char* end = nullptr;
  unsigned long x = strtoul(s, &end, 10);
  if (!end || *end) return false;
  *v = (uint32_t)x;
  return true;
}
#endif

}  // namespace

bool route(const char* sub, bool post, JsonObjectConst in, const char* who, https::Response& r) {
#if GW_WITH_SDCARD
  if (!*sub && !post) { info(r); return true; }
  if (!post) return false;
  if (!strcmp(sub, "/list")) list(in, r);
  else if (!strcmp(sub, "/mkdir")) mkdirCall(in, who, r);
  else if (!strcmp(sub, "/rename")) renameCall(in, who, r);
  else if (!strcmp(sub, "/delete")) deleteCall(in, who, r);
  else if (!strcmp(sub, "/format")) formatCall(in, who, r);
  else if (!strcmp(sub, "/read")) readCall(in, r);
  else if (!strcmp(sub, "/pick")) pickCall(in, r);
  else return false;
  return true;
#else
  (void)sub; (void)post; (void)in; (void)who;
  https::error(r, 404, "this board has no microSD slot");
  return true;
#endif
}

void upload(httpd_req_t* req, const uint8_t* data, size_t n, const char* who, https::Response& r) {
#if GW_WITH_SDCARD
  char raw[sdlogic::FM_PATH + 8], path[sdlogic::FM_PATH];
  uint32_t off = 0, total = 0, rep = 0;
  if (!queryStr(req, "path", raw, sizeof raw) || !sdlogic::fmClean(raw, path, sizeof path, false)) {
    https::error(r, 400, "path: the file's path on the card (?path=/folder/name, url-encoded)");
    return;
  }
  if (!queryNum(req, "offset", &off) || !queryNum(req, "total", &total)) { https::error(r, 400, "offset, total: numbers (?offset=N&total=T)"); return; }
  queryNum(req, "replace", &rep);
  if (n > PIECE_MAX) { https::error(r, 413, "a piece is at most 16 KB"); return; }
  if ((uint64_t)off + n > total) { https::error(r, 400, "the piece goes past total"); return; }
  if (!n && total) { https::error(r, 400, "an empty piece"); return; }
  if (!card(r)) return;
  if (sdcard::inUse(path)) { https::error(r, 409, "that file plays now: stop it first"); return; }
  sdcard::Hold h;
  if (!h.ok()) { https::error(r, 409, "no microSD card"); return; }
  char part[sdlogic::FM_PATH + 8];
  snprintf(part, sizeof part, "%s%s", path, sdlogic::FM_PART);
  char fpart[sdlogic::FM_PATH + 16], fdst[sdlogic::FM_PATH + 8];
  sdcard::fullAny(part, fpart, sizeof fpart);
  sdcard::fullAny(path, fdst, sizeof fdst);
  struct stat st;
  if (off == 0) {
    if (statOf(path, &st)) {
      if (S_ISDIR(st.st_mode)) { https::error(r, 409, "a folder of that name is there"); return; }
      if (!rep) { https::error(r, 409, "a file of that name is there already"); return; }
    }
    char parent[sdlogic::FM_PATH];
    sdlogic::fmParent(path, parent, sizeof parent);
    if (!statOf(parent, &st) || !S_ISDIR(st.st_mode)) { https::error(r, 404, "the folder it goes in is not on the card"); return; }
    if (sdlogic::cardFull(sdcard::freeBytes(), total)) { https::error(r, 507, "the microSD card has no room for it"); return; }
  } else {
    // the pieces in order: the card's ".part" must be exactly as long as this piece's offset (else: from where it is)
    long have = stat(fpart, &st) == 0 ? (long)st.st_size : -1;
    if (have != (long)off) {
      JsonDocument d(jsonAlloc());
      d["ok"] = false;
      d["error"] = have < 0 ? "no upload of that file runs: start again at offset 0" : "a piece out of order: go on from have";
      d["have"] = have < 0 ? 0 : have;
      r.status = 409;
      serializeJson(d, r.body);
      return;
    }
  }
  FILE* fp = fopen(fpart, off == 0 ? "wb" : "ab");
  bool ok = fp && (!n || fwrite(data, 1, n, fp) == n);
  if (fp) ok = fclose(fp) == 0 && ok;
  if (!ok) {
    sdcard::ioFailed();
    unlink(fpart);
    https::error(r, 500, "the card stopped writing (full, or taken out?)");
    return;
  }
  JsonDocument d(jsonAlloc());
  d["got"] = off + (uint32_t)n;
  if (off + n == total) {
    if (rep) unlink(fdst);   // FatFs does not rename over a file
    if (::rename(fpart, fdst) != 0) { unlink(fpart); https::error(r, 500, "the card refused the file's name"); return; }
    sdcard::changed();
    LOGI(TAG, "%s uploaded (%lu bytes, %s)", path, (unsigned long)total, who);
    d["done"] = true;
    d["path"] = path;
  }
  answer(r, d);
#else
  (void)req; (void)data; (void)n; (void)who;
  https::error(r, 404, "this board has no microSD slot");
#endif
}

}  // namespace sdfm
}  // namespace gw
