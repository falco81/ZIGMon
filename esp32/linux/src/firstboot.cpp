// (Pi) The gateway's part of the SD card's first start settings: zigmon-gw-firstboot.py (root) checked
// zigmon-gw.txt, applied the system's part (Wi-Fi, host name, time zone, SSH) and left the gateway's own values in
// $ZGW_DATA/firstboot.json (0600). Read once after setup(): the name, host name, Wi-Fi name (NetworkManager has the
// password), admin password, ZIGMon's address ("Tell ZIGMon where I am") and the time zone; what was applied and what
// was not goes to the log (never a secret). The file is overwritten and deleted.
#include <Arduino.h>
#include <ArduinoJson.h>

#include <fcntl.h>
#include <unistd.h>

#include <string>

#include "core_announce.h"
#include "core_auth.h"
#include "core_config.h"
#include "core_log.h"
#include "core_net.h"
#include "linux_platform.h"

static void copy(char* dst, size_t cap, const char* s) { snprintf(dst, cap, "%s", s ? s : ""); }

void gwLinuxFirstboot() {
  std::string path = std::string(gwLinuxDataDir()) + "/firstboot.json";
  FILE* f = fopen(path.c_str(), "r");
  if (!f) return;
  std::string body;
  char b[1024];
  size_t n;
  while ((n = fread(b, 1, sizeof b, f)) > 0 && body.size() < 65536) body.append(b, n);
  fclose(f);
  JsonDocument d;
  bool okJson = !deserializeJson(d, body.c_str());
  // the file goes first, whatever it held: it may carry the admin password
  int fd = open(path.c_str(), O_WRONLY | O_CLOEXEC);
  if (fd >= 0) {
    std::string zero(body.size(), '\0');
    if (::write(fd, zero.data(), zero.size()) < 0) {}
    fsync(fd);
    close(fd);
  }
  unlink(path.c_str());
  for (size_t i = 0; i < body.size(); i++) body[i] = 0;
  if (!okJson) { LOGW("setup", "the SD card's settings (firstboot.json) could not be read"); return; }
  for (JsonVariantConst s : d["applied"].as<JsonArrayConst>()) LOGI("setup", "from the SD card: %s", s.as<const char*>());
  for (JsonVariantConst s : d["problems"].as<JsonArrayConst>()) LOGW("setup", "from the SD card, NOT applied: %s", s.as<const char*>());
  bool net = false;
  gw::NetConfig& c = gw::config::net();
  if (const char* v = d["name"]) { copy(c.name, sizeof c.name, v); net = true; LOGI("setup", "name: %s", c.name); }
  if (const char* v = d["hostname"]) { copy(c.hostname, sizeof c.hostname, v); net = true; LOGI("setup", "host name: %s", c.hostname); }
  if (const char* v = d["wifi_ssid"]) { copy(c.ssid, sizeof c.ssid, v); net = true; }   // the password is NetworkManager's
  if (net) gw::config::saveNet();
  if (const char* v = d["tz_posix"]) {
    copy(gw::config::timeCfg().tz, sizeof gw::config::timeCfg().tz, v);
    gw::config::saveTime();
    gw::net::applyTime();
    LOGI("setup", "time zone: %s", d["timezone"] | "");
  }
  if (const char* v = d["admin_password"]) {
    String err;
    if (gw::auth::setPassword(v, err)) LOGI("setup", "the admin password set from the SD card");
    else LOGW("setup", "the admin password from the SD card was refused: %s", err.c_str());
  }
  if (const char* v = d["zigmon_address"]) {
    String err;
    if (gw::announce::set(true, v, err)) LOGI("setup", "ZIGMon told where this gateway is: %s", v);
    else LOGW("setup", "ZIGMon's address from the SD card was refused: %s", err.c_str());
  }
  // the password's copy in the document is cleared with it
  d.clear();
}
