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
