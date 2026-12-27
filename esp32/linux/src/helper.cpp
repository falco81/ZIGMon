// (Pi) Asking the root helper (esp32/linux/pi/zigmon-gw-helper.py) for one of its fixed few things: a request file
// in $ZGW_DATA/helper (zigmon-gw-helper.path starts it as root), its answer read back. The gateway itself stays
// unprivileged.
#include <Arduino.h>
#include <ArduinoJson.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <string>

#include "linux_platform.h"
#include "core_sys.h"
#include "core_log.h"
#include "core_ghlogic.h"
#include "core_ghupdate.h"

#include <thread>
#include <vector>

// (1.15.0) one request file, so one call at a time: two at once (a host name and a time zone from the same settings
// save, the Wi-Fi watchdog, the Bluetooth unblock) overwrote each other's request or deleted each other's answer
static std::mutex g_helperMu;
static std::atomic<unsigned> g_helperSeq{0};

bool gwLinuxHelper(const char* verb, JsonObjectConst args, bool* reboot, char* why, size_t cap, int timeoutS, JsonDocument* data) {
  gw::Unguard ug;   // (1.15.0) first: the gateway lock goes before the helper's, and comes back after it
  std::lock_guard<std::mutex> lk(g_helperMu);
  if (reboot) *reboot = false;
  std::string dir = std::string(gwLinuxDataDir()) + "/helper";
  mkdir(dir.c_str(), 0700);
  std::string req = dir + "/request.json", res = dir + "/result.json";
  unlink(res.c_str());
  char id[32];
  snprintf(id, sizeof id, "%08lx%04lx%04x", (unsigned long)time(nullptr), (unsigned long)(millis() & 0xFFFF),
           (unsigned)(++g_helperSeq & 0xFFFF));
  JsonDocument d;
  d["id"] = id;
  d["verb"] = verb;
  d["args"] = args;
  std::string body;
  serializeJson(d, body);
  std::string tmp = req + ".tmp";
  int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);   // it may hold a password: the owner only
  FILE* f = fd >= 0 ? fdopen(fd, "w") : nullptr;
  if (!f) { if (fd >= 0) close(fd); snprintf(why, cap, "cannot write the helper's request"); return false; }
  fputs(body.c_str(), f);
  fclose(f);
  rename(tmp.c_str(), req.c_str());
  for (int i = 0; i < timeoutS * 10; i++) {
    delay(100);
    FILE* r = fopen(res.c_str(), "r");
    if (!r) continue;
    std::string b;
    char chunk[4096];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, r)) > 0 && b.size() < 262144) b.append(chunk, n);
    fclose(r);
    JsonDocument a;
    if (deserializeJson(a, b) || strcmp(a["id"] | "", id) != 0) continue;
    if (data && !a["data"].isNull()) data->set(a["data"]);
    unlink(res.c_str());
    if (reboot) *reboot = a["reboot"] | false;
    if (!(a["ok"] | false)) {
      const char* e = a["error"] | "the helper refused it";
      // (1.15.0) an update brings the program only: an older helper does not know a newer verb
      if (strcmp(e, "not something the helper does") == 0)
        snprintf(why, cap, "the root helper is older than this firmware (it does not know \"%s\"): run install.sh from "
                 "the newest bundle once", verb);
      else
        snprintf(why, cap, "%s", e);
      return false;
    }
    return true;
  }
  unlink(req.c_str());
  snprintf(why, cap, "the root helper did not answer (zigmon-gw-helper.path: is it installed and enabled?)");
  return false;
}

// (1.15.0) the helper's version against the one this firmware was built with: an update over the air replaces the
// program only, the helper stays as install.sh left it. -1: no answer (none installed).
int gwLinuxHelperVersion() {
  JsonDocument a, data;
  char why[160];
  if (!gwLinuxHelper("version", a.to<JsonObject>(), nullptr, why, sizeof why, 5, &data))
    // (1.15.0, the third bug hunt) a helper from before the version verb answers, but does not know it: version 1
    return strstr(why, "is older than this firmware") ? 1 : -1;
  return data["version"] | 0;
}

// ---- (helper 3) the system bundle ------------------------------------------------------------------------------------
// The root helper, its units, the first start reader and the BlueZ policy are compiled into this program
// (esp32/linux/pi/sysbundle.py); an update over the air brings them and the helper puts them in place (verb
// system-update): it reads the program itself, checks its SHA-256 against the signed firmware.json kept beside the slot
// (gwLinuxStashSigned: from ZIGMon's update, or GitHub's) and writes each file to its fixed place. A helper older than 3
// cannot: then the System page says how to put the new one in once, by hand.
extern "C" {
extern const unsigned char zgw_sysbundle[];
extern const unsigned int zgw_sysbundle_len;
extern const int zgw_sysbundle_helper;
extern const char zgw_sysbundle_id[];
}

namespace {
std::mutex g_sysMu;
struct SysState {
  int helper = -2;          // -2: not asked yet, -1: no helper answered
  std::string installed;    // the bundle id the helper last put in place
  std::string state = "unknown";   // unknown, checking, current, updated, failed, old, none, newer
  std::string error, from, slot;
  std::vector<std::string> changed;
  time_t at = 0;
} g_sys;
std::atomic<bool> g_sysBusy{false};

void sysVersion(int* v, std::string* bundle) {
  JsonDocument a, data;
  char why[200];
  *v = -1;
  bundle->clear();
  if (!gwLinuxHelper("version", a.to<JsonObject>(), nullptr, why, sizeof why, 5, &data)) {
    if (strstr(why, "is older than this firmware")) *v = 1;
    return;
  }
  *v = data["version"] | 0;
  *bundle = (const char*)(data["bundle"] | "");
}
}  // namespace

bool gwLinuxSystemSyncNow(char* why, size_t cap) {
  if (g_sysBusy.exchange(true)) { snprintf(why, cap, "a system update is going on already"); return false; }
  int v;
  std::string bundle;
  sysVersion(&v, &bundle);
  std::string slot = gwLinuxRunningSlotName();
  {
    std::lock_guard<std::mutex> lk(g_sysMu);
    g_sys.helper = v;
    g_sys.installed = bundle;
    g_sys.slot = slot;
    g_sys.at = time(nullptr);
  }
  bool ok = true;
  auto set = [](const char* st, const std::string& err) {
    std::lock_guard<std::mutex> lk(g_sysMu);
    g_sys.state = st;
    g_sys.error = err;
  };
  if (v < 0) {
    set("none", "no root helper answered (zigmon-gw-helper.path: is it installed and enabled?)");
    ok = false;
  } else if (v < 3) {
    set("old", "the root helper is version " + std::to_string(v) + ": it cannot take the system files from an update - "
               "put the new one in once by hand");
    ok = false;
  } else if (bundle == zgw_sysbundle_id) {
    set("current", "");
  } else if (v > zgw_sysbundle_helper) {
    set("newer", "");   // a newer helper (put in by hand, or a rollback): it stays
  } else {
    JsonDocument a, data;
    a["slot"] = slot;
    char err[300];
    if (gwLinuxHelper("system-update", a.as<JsonObjectConst>(), nullptr, err, sizeof err, 60, &data)) {
      std::lock_guard<std::mutex> lk(g_sysMu);
      g_sys.state = "updated";
      g_sys.error.clear();
      g_sys.from = (const char*)(data["from"] | "");
      g_sys.installed = (const char*)(data["bundle"] | "");
      g_sys.helper = data["helper_version"] | v;
      g_sys.changed.clear();
      for (JsonVariantConst c : data["changed"].as<JsonArrayConst>()) g_sys.changed.push_back(c | "");
      std::string list;
      for (auto& c : g_sys.changed) list += (list.empty() ? "" : ", ") + c;
      LOGI("system", "the root helper put in the system files of this program (%s): %s", g_sys.from.c_str(),
           list.empty() ? "nothing had changed" : list.c_str());
    } else {
      set("failed", err);
      LOGW("system", "system files not updated: %s", err);
      ok = false;
    }
  }
  if (!ok) {
    std::lock_guard<std::mutex> lk(g_sysMu);
    snprintf(why, cap, "%s", g_sys.error.c_str());
  }
  g_sysBusy = false;
  return ok;
}

void gwLinuxSystemSyncStart() {
  std::thread([] {
    sleep(getenv("ZGW_SYSSYNC_DELAY") ? atoi(getenv("ZGW_SYSSYNC_DELAY")) : 15);   // after the start's own helper calls (Bluetooth, the time zone, the modules)
    char why[300];
    if (!gwLinuxSystemSyncNow(why, sizeof why)) {
      std::lock_guard<std::mutex> lk(g_sysMu);
      if (g_sys.state == "old") LOGW("system", "%s", why);
    }
  }).detach();
}

// the new helper's address beside the firmware the gateway updates from: .../esp32/dist/ -> .../esp32/linux/pi/
static std::string gwLinuxHelperUrl() {
  char u[300];
  gw::ghupdate::sourceUrl(u, sizeof u);
  std::string s = u;
  const std::string tail = "esp32/dist/";
  if (s.size() < tail.size() || s.compare(s.size() - tail.size(), tail.size(), tail) != 0) s = gw::gh::DEFAULT_URL;
  return s.substr(0, s.size() - tail.size()) + "esp32/linux/pi/zigmon-gw-helper.py";
}

void gwLinuxSystemJson(JsonObject o) {
  std::lock_guard<std::mutex> lk(g_sysMu);
  o["helper"] = g_sys.helper;
  o["bundled"] = zgw_sysbundle_helper;
  o["bundle_id"] = zgw_sysbundle_id;
  o["installed"] = g_sys.installed;
  o["state"] = g_sysBusy ? "checking" : g_sys.state;
  if (!g_sys.error.empty()) o["error"] = g_sys.error;
  if (!g_sys.from.empty()) o["from"] = g_sys.from;
  o["slot"] = g_sys.slot;
  if (g_sys.at) o["at"] = (long long)g_sys.at;
  JsonArray ch = o["changed"].to<JsonArray>();
  for (auto& c : g_sys.changed) ch.add(c);
  // the one-time step for a helper that cannot do it itself: the new helper from where updates come from, then a
  // restart of the gateway, which then puts the rest in place
  if (g_sys.state == "old" || g_sys.state == "none")
    o["command"] = std::string("sudo curl -fsSL -o /opt/zigmon-gw/zigmon-gw-helper.py ") + gwLinuxHelperUrl() +
                   " && sudo systemctl restart zigmon-gw";
}
