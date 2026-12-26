// (Pi) Asking the root helper (esp32/linux/pi/zigmon-gw-helper.py) for one of its fixed few things: a request file
// in $ZGW_DATA/helper (zigmon-gw-helper.path starts it as root), its answer read back. The gateway itself stays
// unprivileged.
#include <Arduino.h>
#include <ArduinoJson.h>

#include <sys/stat.h>
#include <unistd.h>

#include <string>

#include "linux_platform.h"

bool gwLinuxHelper(const char* verb, JsonObjectConst args, bool* reboot, char* why, size_t cap, int timeoutS) {
  if (reboot) *reboot = false;
  std::string dir = std::string(gwLinuxDataDir()) + "/helper";
  mkdir(dir.c_str(), 0700);
  std::string req = dir + "/request.json", res = dir + "/result.json";
  unlink(res.c_str());
  char id[24];
  snprintf(id, sizeof id, "%08lx%04lx", (unsigned long)time(nullptr), (unsigned long)(millis() & 0xFFFF));
  JsonDocument d;
  d["id"] = id;
  d["verb"] = verb;
  d["args"] = args;
  std::string body;
  serializeJson(d, body);
  std::string tmp = req + ".tmp";
  FILE* f = fopen(tmp.c_str(), "w");
  if (!f) { snprintf(why, cap, "cannot write the helper's request"); return false; }
  fputs(body.c_str(), f);
  fclose(f);
  rename(tmp.c_str(), req.c_str());
  for (int i = 0; i < timeoutS * 10; i++) {
    delay(100);
    FILE* r = fopen(res.c_str(), "r");
    if (!r) continue;
    char b[1024];
    size_t n = fread(b, 1, sizeof b - 1, r);
    fclose(r);
    b[n] = 0;
    JsonDocument a;
    if (deserializeJson(a, b) || strcmp(a["id"] | "", id) != 0) continue;
    unlink(res.c_str());
    if (reboot) *reboot = a["reboot"] | false;
    if (!(a["ok"] | false)) { snprintf(why, cap, "%s", a["error"] | "the helper refused it"); return false; }
    return true;
  }
  unlink(req.c_str());
  snprintf(why, cap, "the root helper did not answer (zigmon-gw-helper.path: is it installed and enabled?)");
  return false;
}
