// ZIGMon Gateway - boot crumbs and rescue mode: the decisions (boot_logic.h).
#include "boot_logic.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace bootcrumb {

namespace {
struct Info {
  uint8_t stage;
  const char* key;
  const char* name;
};
const Info kInfo[] = {
    {S_EARLY, "early", "board::earlyInit"},
    {S_LED, "led", "ledEarlyOff (the LED's settings, the file system's first mount)"},
    {S_MEM, "mem", "mem::begin"},
    {S_SERIAL, "serial", "Serial.begin (USB)"},
    {S_LOG, "log", "log::begin, the banner"},
    {S_CONFIG, "config", "config::begin (the settings, NVS)"},
    {S_HEALTH, "health", "health::begin"},
    {S_WIFIMULTI, "wifimulti", "wifimulti::begin"},
    {S_DATAFS, "datafs", "datafs::begin"},
    {S_BOARD, "board", "board::begin"},
    {S_CORE2, "core2", "core2hw::begin"},
    {S_OTA, "ota", "ota::begin"},
    {S_GHUPDATE, "ghupdate", "ghupdate::begin"},
    {S_EVENTS, "events", "events::begin"},
    {S_AUTH, "auth", "auth::begin"},
    {S_WORKER, "worker", "worker::begin"},
    {S_ANNOUNCE, "announce", "announce::begin"},
    {S_MODULES, "modules", "the modules' start (registry::beginAll, Bluetooth)"},
    {S_FALLBACK, "fallback", "fallback::begin"},
    {S_NET, "net", "net::begin (Wi-Fi)"},
    {S_CERT, "cert", "cert::ensure (the TLS key and certificate)"},
    {S_HTTPS, "https", "https::begin (the web server)"},
    {S_CLI, "cli", "cli::begin"},
    {S_L_CLI, "loop.cli", "loop: the console"},
    {S_L_NET, "loop.net", "loop: the network"},
    {S_L_BOARD, "loop.board", "loop: the board"},
    {S_L_OTA, "loop.ota", "loop: ota"},
    {S_L_MODULES, "loop.modules", "loop: the modules"},
    {S_L_CORE2, "loop.core2", "loop: core2hw"},
    {S_L_FALLBACK, "loop.fallback", "loop: fallback"},
    {S_L_HEALTH, "loop.health", "loop: health"},
    {S_L_DATAFS, "loop.datafs", "loop: datafs"},
    {S_L_ANNOUNCE, "loop.announce", "loop: announce"},
    {S_L_DEFERRED, "loop.deferred", "loop: deferred work"},
    {S_L_MEM, "loop.mem", "loop: mem"},
    {S_L_IDLE, "loop.idle", "loop: idle (another task was running)"},
};
const Info* find(uint8_t s) {
  for (const auto& i : kInfo)
    if (i.stage == s) return &i;
  return nullptr;
}
constexpr uint32_t B(uint8_t s) { return 1u << s; }
uint32_t range(uint8_t from, uint8_t to) {   // the setup stages from..to, the CLI never
  uint32_t m = 0;
  for (uint8_t s = from; s <= to; s++)
    if (s != S_CLI) m |= B(s);
  return m;
}
}  // namespace

const char* stageName(uint8_t s) {
  if (s == S_NONE) return "none";
  const Info* i = find(s);
  return i ? i->name : "?";
}
const char* stageKey(uint8_t s) {
  if (s == S_NONE) return "";
  const Info* i = find(s);
  return i ? i->key : "?";
}
bool isSetupStage(uint8_t s) { return s > S_NONE && s <= S_SETUP_LAST; }

uint8_t owner(uint8_t s) {
  if (isSetupStage(s)) return s;
  switch (s) {
    case S_L_NET: return S_NET;
    case S_L_BOARD: return S_BOARD;
    case S_L_OTA: return S_OTA;
    case S_L_MODULES: return S_MODULES;
    case S_L_CORE2: return S_CORE2;
    case S_L_FALLBACK: return S_FALLBACK;
    case S_L_HEALTH: return S_HEALTH;
    case S_L_DATAFS: return S_DATAFS;
    case S_L_ANNOUNCE: return S_ANNOUNCE;
    default: return S_NONE;   // the console, deferred work, mem, idle
  }
}

uint32_t skipMaskFor(uint8_t s) {
  switch (s) {
    case S_EARLY: case S_LED: case S_MEM: case S_HEALTH: case S_DATAFS: case S_CORE2: case S_GHUPDATE:
    case S_ANNOUNCE: case S_FALLBACK: case S_HTTPS:
      return B(s);
    case S_CONFIG: return range(S_CONFIG, S_HTTPS);   // everything after it keeps its settings there
    case S_EVENTS: return range(S_EVENTS, S_HTTPS);
    case S_WIFIMULTI: return B(S_WIFIMULTI) | B(S_NET) | B(S_ANNOUNCE) | B(S_GHUPDATE) | B(S_CERT) | B(S_HTTPS);
    case S_NET: return B(S_NET) | B(S_ANNOUNCE) | B(S_GHUPDATE) | B(S_CERT) | B(S_HTTPS);
    case S_BOARD: return B(S_BOARD) | B(S_CORE2) | B(S_MODULES) | B(S_FALLBACK);
    case S_OTA: return B(S_OTA) | B(S_GHUPDATE);
    case S_AUTH: return B(S_AUTH) | B(S_CERT) | B(S_HTTPS);
    case S_WORKER: return B(S_WORKER) | B(S_ANNOUNCE) | B(S_GHUPDATE) | B(S_CERT) | B(S_HTTPS);
    case S_MODULES: return B(S_MODULES) | B(S_FALLBACK);
    case S_CERT: return B(S_CERT) | B(S_HTTPS);
    default: return 0;   // the USB console's own stages (Serial, the log, the CLI) and loop stages without an owner
  }
}

uint32_t packW0(const Crumbs& c) {
  return MAGIC << 24 | (uint32_t)c.cur << 16 | (uint32_t)c.lastStop << 8 | (uint32_t)(c.repeat & 0x0f) << 4;
}

bool unpack(uint32_t w0, uint32_t w1, Crumbs* out) {
  if (w0 >> 24 != MAGIC || (w0 & 0x0f) != 0) return false;
  Crumbs c;
  c.cur = (uint8_t)(w0 >> 16);
  c.lastStop = (uint8_t)(w0 >> 8);
  c.repeat = (uint8_t)(w0 >> 4 & 0x0f);
  c.skip = w1;
  if (c.cur >= S_COUNT || c.lastStop >= S_COUNT) return false;
  // a mask of stages that do not exist, or of the console's own: not ours
  uint32_t all = range(S_EARLY, S_HTTPS);
  if (c.skip & ~all) return false;
  *out = c;
  return true;
}

Decision onStart(bool valid, const Crumbs& last, StartKind kind) {
  Decision d;
  if (!valid || kind != SK_CRASH) return d;   // a power cycle, a restart that was asked for: a normal start
  d.now = last;
  d.now.cur = S_NONE;
  uint8_t s = last.cur;
  if (s != S_NONE) {
    d.now.repeat = s == last.lastStop ? (uint8_t)(last.repeat < 15 ? last.repeat + 1 : 15) : 1;
    d.now.lastStop = s;
    d.stoppedAt = s;
    d.repeat = d.now.repeat;
    if (d.now.repeat >= RESCUE_AFTER) {
      d.newlySkipped = skipMaskFor(owner(s)) & ~last.skip;
      d.now.skip |= d.newlySkipped;
    }
  }
  d.rescue = d.now.skip != 0;
  return d;
}

void skippedNames(uint32_t mask, char* buf, size_t n) {
  if (!n) return;
  buf[0] = 0;
  size_t used = 0;
  for (uint8_t s = S_EARLY; s <= S_SETUP_LAST; s++) {
    if (!(mask & B(s))) continue;
    int w = snprintf(buf + used, n - used, "%s%s", used ? ", " : "", stageKey(s));
    if (w < 0 || (size_t)w >= n - used) break;
    used += (size_t)w;
  }
}

}  // namespace bootcrumb
}  // namespace gw
