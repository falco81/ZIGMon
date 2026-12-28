// ZIGMon ESP32 Gateway - several Wi-Fi networks (see core_wifimulti.h).
#include "core_wifimulti.h"
#include "gw_config.h"

#include <Preferences.h>
#include <WiFi.h>

#include "core_config.h"
#include "core_json.h"
#include "core_log.h"
#include "core_net.h"
#include "core_sys.h"
#include "core_util.h"
#include "irrf_common.h"
#include "wifimulti_logic.h"

namespace gw {
namespace wifimulti {

namespace {

const char* const NS = "zgw_wifi";
const size_t N_EXTRA = MAX_NETS - 1;

struct Extra {
  char ssid[33];
  char pass[65];
  uint8_t prio;
};

Extra g_x[N_EXTRA];
uint8_t g_mainPrio = 1;
bool g_switchBack = true;
uint16_t g_switchMin = 5;
Selector g_sel;
int8_t g_slot[MAX_NETS];   // selector index -> 0 (network 1) or 1..4 (fallback)
size_t g_n = 0;
int g_cur = -1;            // the selector index being joined / joined
bool g_wasUp = false, g_scanning = false;
char g_mainSsid[33] = "";

void rebuild() {
  Cand c[MAX_NETS];
  g_n = 0;
  NetConfig& n = config::net();
  copyStr(g_mainSsid, sizeof g_mainSsid, n.ssid);
  if (n.ssid[0]) {
    g_slot[g_n] = 0;
    c[g_n++] = Cand{g_mainPrio, 0};
  }
  for (size_t i = 0; i < N_EXTRA; i++)
    if (g_x[i].ssid[0]) {
      g_slot[g_n] = (int8_t)(i + 1);
      c[g_n++] = Cand{g_x[i].prio, 0};
    }
  g_sel.begin(c, g_n, monoS());
  g_cur = -1;
  g_scanning = false;
}

const char* ssidOf(int slot) { return slot == 0 ? config::net().ssid : g_x[slot - 1].ssid; }
const char* passOf(int slot) { return slot == 0 ? config::net().pass : g_x[slot - 1].pass; }

void save() {
  Preferences p;
  if (!p.begin(NS, false)) return;
  p.putUChar("mp", g_mainPrio);
  p.putBool("sb", g_switchBack);
  p.putUShort("sbm", g_switchMin);
  for (size_t i = 0; i < N_EXTRA; i++) {
    char k[4];
    snprintf(k, sizeof k, "s%u", (unsigned)(i + 2));
    p.putString(k, g_x[i].ssid);
    k[0] = 'p';
    if (g_x[i].pass[0]) p.putString(k, g_x[i].pass);
    else if (p.isKey(k)) p.remove(k);
    k[0] = 'r';
    p.putUChar(k, g_x[i].prio);
  }
  p.end();
}

}  // namespace

void begin() {
  memset(g_x, 0, sizeof g_x);
  Preferences p;
  if (p.begin(NS, true)) {
    g_mainPrio = p.getUChar("mp", 1);
    g_switchBack = p.getBool("sb", true);
    g_switchMin = p.getUShort("sbm", 5);
    for (size_t i = 0; i < N_EXTRA; i++) {
      char k[4];
      snprintf(k, sizeof k, "s%u", (unsigned)(i + 2));
      if (p.isKey(k)) p.getString(k, g_x[i].ssid, sizeof g_x[i].ssid);
      k[0] = 'p';
      if (p.isKey(k)) p.getString(k, g_x[i].pass, sizeof g_x[i].pass);
      k[0] = 'r';
      g_x[i].prio = p.getUChar(k, (uint8_t)(i + 2));
    }
    p.end();
  }
  if (g_mainPrio < 1 || g_mainPrio > 5) g_mainPrio = 1;
  if (g_switchMin < 1 || g_switchMin > 1440) g_switchMin = 5;
  rebuild();
  if (active()) {
    size_t k = 0;
    for (size_t i = 0; i < N_EXTRA; i++) k += g_x[i].ssid[0] != 0;
    LOGI("wifi", "%u fallback network(s) set", (unsigned)k);
  }
}

bool active() {
  for (size_t i = 0; i < N_EXTRA; i++)
    if (g_x[i].ssid[0]) return true;
  return false;
}

int current() { return g_cur >= 0 && (size_t)g_cur < g_n ? g_slot[g_cur] : -1; }

bool choose(const char** ssid, const char** pass, bool* main) {
  if (strcmp(g_mainSsid, config::net().ssid) != 0) rebuild();   // network 1 changed on the Wi-Fi page
  if (!g_n) return false;
  uint32_t now = monoS();
  int i = g_sel.pick(now);
  if (i < 0) return false;
  g_cur = i;
  g_sel.joining(i, now);
  int slot = g_slot[i];
  *ssid = ssidOf(slot);
  const char* pw = passOf(slot);
  *pass = pw[0] ? pw : nullptr;
  *main = slot == 0;
  return true;
}

bool tick(bool connected) {
  if (!active() || !g_n) return false;
  uint32_t now = monoS();
  if (connected && !g_wasUp && g_cur >= 0) {
    g_sel.connected(g_cur, now);
    LOGI("wifi", "on network %d (\"%s\")", g_slot[g_cur] + 1, ssidOf(g_slot[g_cur]));
  } else if (!connected && g_wasUp) {
    g_sel.disconnected(now);
  }
  g_wasUp = connected;
  if (g_sel.timedOut(connected, now)) {
    int slot = g_cur >= 0 ? g_slot[g_cur] : 0;
    LOGW("wifi", "network %d (\"%s\") did not join: trying the next", slot + 1, ssidOf(slot));
    return true;
  }
  if (connected && g_switchBack && !g_scanning && g_sel.wantScan(now, (uint32_t)g_switchMin * 60u)) g_scanning = net::scanStart();
  if (g_scanning && !net::scanRunning()) {
    JsonDocument d(jsonAlloc());
    JsonArray a = d.to<JsonArray>();
    if (!net::scanGet(a)) return false;
    g_scanning = false;
    int8_t rssi[MAX_NETS] = {0};
    for (size_t i = 0; i < g_n; i++)
      for (JsonObject o : a)
        if (!strcmp(o["ssid"] | "", ssidOf(g_slot[i]))) rssi[i] = (int8_t)(o["rssi"] | 0);
    g_sel.seen(rssi, g_n);
    int b = g_sel.better();
    if (b >= 0) {
      LOGI("wifi", "network %d (\"%s\") is back in range: switching back", g_slot[b] + 1, ssidOf(g_slot[b]));
      WiFi.disconnect(false, false);
      g_wasUp = false;
      return true;
    }
  }
  return false;
}

// ---- settings ------------------------------------------------------------------------------------------
void schema(JsonObject s) {
  JsonArray f = s["settings"].to<JsonArray>();
  JsonObject o = irrf::fieldOut(f, "main_priority", "Network 1's priority", "number",
                                "Network 1 is the one on the Wi-Fi page; 1 = the most preferred");
  o["min"] = 1;
  o["max"] = 5;
  for (size_t i = 0; i < N_EXTRA; i++) {
    char k[16], l[32];
    snprintf(k, sizeof k, "net%u_ssid", (unsigned)(i + 2));
    snprintf(l, sizeof l, "Network %u: name", (unsigned)(i + 2));
    o = irrf::fieldOut(f, k, l, "text", i == 0 ? "A fallback network (DHCP). Empty = none" : nullptr);
    o["max"] = 32;
    snprintf(k, sizeof k, "net%u_password", (unsigned)(i + 2));
    snprintf(l, sizeof l, "Network %u: password", (unsigned)(i + 2));
    o = irrf::fieldOut(f, k, l, "secret", nullptr);
    o["max"] = 64;
    snprintf(k, sizeof k, "net%u_priority", (unsigned)(i + 2));
    snprintf(l, sizeof l, "Network %u: priority", (unsigned)(i + 2));
    o = irrf::fieldOut(f, k, l, "number", nullptr);
    o["min"] = 1;
    o["max"] = 5;
  }
  irrf::fieldOut(f, "switch_back", "Switch back", "bool", "On a fallback, look for a more preferred network and go back to it");
  o = irrf::fieldOut(f, "switch_back_min", "Look every", "number", nullptr);
  o["min"] = 1;
  o["max"] = 1440;
  o["unit"] = "min";
}

void get(JsonObject v) {
  v["main_priority"] = g_mainPrio;
  for (size_t i = 0; i < N_EXTRA; i++) {
    char k[16], m[20];
    snprintf(k, sizeof k, "net%u_ssid", (unsigned)(i + 2));
    v[k] = g_x[i].ssid;
    snprintf(k, sizeof k, "net%u_password", (unsigned)(i + 2));
    v[k] = maskSecret(g_x[i].pass, m, sizeof m);
    snprintf(k, sizeof k, "net%u_priority", (unsigned)(i + 2));
    v[k] = g_x[i].prio;
  }
  v["switch_back"] = g_switchBack;
  v["switch_back_min"] = g_switchMin;
}

int set(JsonObjectConst in, const char* by, String& err) {
  Extra x[N_EXTRA];
  memcpy(x, g_x, sizeof x);
  uint8_t mp = g_mainPrio;
  bool sb = g_switchBack;
  uint16_t sbm = g_switchMin;
  long n;
  if (!in["main_priority"].isNull()) {
    if (!irrf::jsonLong(in["main_priority"], &n) || n < 1 || n > 5) { err = "main_priority: 1 to 5"; return 400; }
    mp = (uint8_t)n;
  }
  for (size_t i = 0; i < N_EXTRA; i++) {
    char k[16];
    snprintf(k, sizeof k, "net%u_ssid", (unsigned)(i + 2));
    if (!in[k].isNull()) {
      const char* s = in[k] | "";
      if (!in[k].is<const char*>() || strlen(s) > 32 || !isCleanText(s, 32)) { err = String(k) + ": up to 32 characters"; return 400; }
      if (strcmp(s, x[i].ssid) != 0 && !s[0]) x[i].pass[0] = 0;   // a removed network takes its password along
      copyStr(x[i].ssid, sizeof x[i].ssid, s);
    }
    snprintf(k, sizeof k, "net%u_password", (unsigned)(i + 2));
    if (!in[k].isNull()) {
      const char* s = in[k] | "";
      size_t l = strlen(s);
      if (!in[k].is<const char*>() || (l && (l < 8 || l > 63))) { err = String(k) + ": 8 to 63 characters (empty = open)"; return 400; }
      copyStr(x[i].pass, sizeof x[i].pass, s);
    }
    snprintf(k, sizeof k, "net%u_priority", (unsigned)(i + 2));
    if (!in[k].isNull()) {
      if (!irrf::jsonLong(in[k], &n) || n < 1 || n > 5) { err = String(k) + ": 1 to 5"; return 400; }
      x[i].prio = (uint8_t)n;
    }
  }
  if (!in["switch_back"].isNull()) {
    if (!in["switch_back"].is<bool>()) { err = "switch_back: true or false"; return 400; }
    sb = in["switch_back"].as<bool>();
  }
  if (!in["switch_back_min"].isNull()) {
    if (!irrf::jsonLong(in["switch_back_min"], &n) || n < 1 || n > 1440) { err = "switch_back_min: 1 to 1440"; return 400; }
    sbm = (uint16_t)n;
  }
  for (size_t i = 0; i < N_EXTRA; i++)
    for (size_t k = 0; k < i; k++)
      if (x[i].ssid[0] && !strcmp(x[i].ssid, x[k].ssid)) { err = String("net") + (unsigned)(i + 2) + "_ssid: the same network twice"; return 400; }
  memcpy(g_x, x, sizeof x);
  secureZero(x, sizeof x);
  g_mainPrio = mp;
  g_switchBack = sb;
  g_switchMin = sbm;
  save();
  rebuild();
  LOGI("wifi", "networks changed by %s", by ? by : "?");   // never the passwords
  return 0;
}

void status(JsonObject out) {
  get(out["settings"].to<JsonObject>());
  JsonArray a = out["networks"].to<JsonArray>();
  uint32_t now = monoS();
  int cur = current();
  for (size_t i = 0; i < g_n; i++) {
    int slot = g_slot[i];
    JsonObject o = a.add<JsonObject>();
    o["n"] = slot + 1;
    o["ssid"] = ssidOf(slot);
    o["priority"] = slot == 0 ? g_mainPrio : g_x[slot - 1].prio;
    char m[20];
    o["password"] = maskSecret(passOf(slot), m, sizeof m);
    o["main"] = slot == 0;
    o["current"] = slot == cur && net::wifiConnected();
    o["joining"] = slot == cur && g_sel.joiningNow();
    o["fails"] = g_sel.fails((int)i);
    uint32_t r = g_sel.retryAt((int)i);
    o["retry_in"] = r > now ? r - now : 0;
  }
  out["active"] = active();
}

}  // namespace wifimulti
}  // namespace gw
