// ZIGMon ESP32 Gateway - the Tuya locks module (firmware 1.4.0).
//
// Drives Tuya BLE locks - the furniture and cabinet locks sold for the Smart Life / Tuya Smart app - up to MAX_LOCKS
// per gateway, locally: no Tuya cloud, no Tuya gateway. Each lock is one entity "tuyalock.<id>" of type "lock",
// like a Yeelock: ZIGMon and the Stream Deck's Control key treat both the same.
//
// What a lock needs: its uuid (the gateway reads it from the lock's advertisement), its local_key and its device id.
// The last two come from the Tuya cloud once (iot.tuya.com, a cloud project linked to the Smart Life account); the
// lock must stay paired in Smart Life. The protocol (tuyalock_proto.h) follows ha_tuya_ble; which datapoint opens a
// lock differs per product (the preset: ble_unlock_check, automatic_lock, or one set by hand).
//
// Never sent: unbind, reset, firmware updates (tuyalock::frameAllowed). The keys never leave the gateway and are
// never logged; the web UI shows a key's last two characters at most.
#include "gw_config.h"
// (1.12.0) BLE (NimBLE): not on a board without it (the WROOM-32, Bluetooth Classic there)
#if GW_WITH_BLEGATT

#include "mod_tuyalock.h"

#include <NimBLEDevice.h>
#include "core_nimble.h"
#include <Preferences.h>
#include <stddef.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "core_ble.h"
#include "core_crypto.h"
#include "core_events.h"
#include "core_jobs.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_sys.h"
#include "core_cli.h"
#include "core_util.h"
#include "backup_logic.h"
#include "tuyalock_proto.h"
#include "tuyalock_cloud.h"
#include "core_worker.h"
#include "lock_item_json.h"

namespace gw {
namespace {

using namespace tuyalock;

const char* const MOD_ID = "tuyalock";
const uint16_t kSvc = 0x1910;
const uint16_t kChrWrite = 0x2B11;
const uint16_t kChrNotify = 0x2B10;
// (1.5.8) protocol 4 (TuyaOS FD50 firmware): write and notify on the FD50 service
const char* const kChrWriteV4 = "00000001-0000-1001-8001-00805f9b07d0";
const char* const kChrNotifyV4 = "00000002-0000-1001-8001-00805f9b07d0";
const size_t MAX_LOCKS = 10;
const size_t MAX_FOUND = 16;
const uint32_t ANSWER_MS = 5000;     // each request's answer
const uint32_t REPORT_MS = 1500;     // the status the lock reports after DEVICE_STATUS
const uint32_t CLOUD_TRIES = 5;       // cloud fetches per 10 minutes
const uint32_t CLOUD_WINDOW_S = 600;
const uint32_t CLOUD_KEEP_S = 600;    // fetched or pasted keys are wiped from RAM after 10 min
const uint32_t OPEN_HOLD_MS = 5000;  // "open" on a lock that does not lock itself: unlocked this long, then locked
const uint32_t BATTERY_WAIT_MS = 6000;   // (1.6.1) after opening a self-locking lock: its battery report

enum Value : uint8_t { V_UNKNOWN = 0, V_LOCKED = 1, V_UNLOCKED = 2 };
enum Act : uint8_t { A_OPEN = 0, A_UNLOCK = 1, A_LOCK = 2, A_REFRESH = 3, A_CHECK = 4 };
const char* const kActNames[] = {"open", "unlock", "lock", "refresh", "check"};

enum Problem : uint8_t { P_NONE = 0, P_NOT_FOUND, P_CONNECT, P_WRONG_KEY, P_PROTOCOL, P_REFUSED };
const char* const kProblemNames[] = {"", "not_found", "connect", "wrong_key", "protocol", "refused"};

struct Custom {
  uint8_t unlockDp, lockDp, stateDp, batteryDp;
  uint8_t dpType;        // DT_BOOL, DT_VALUE or DT_ENUM, for both unlock and lock
  int32_t unlockVal, lockVal;
  bool stateReverse;
};

struct Lock {
  bool used;
  char id[24];
  char name[41];
  char uuid[33];
  char dev[33];
  char key[33];
  uint8_t preset;
  Custom custom;
  uint8_t u71;         // (1.5.8) what DP 71 carries (Unlock71)
  bool haveCheck;      // (1.5.8) the cloud's ble_unlock_check, decoded: a secret like the key
  uint8_t check[19];
  char sec[17];        // (1.5.9) the Security V2 key (sec_key): a secret like the key ("" = none)
  // runtime
  uint8_t decided;     // P_AUTO: what the lock's reports decided (0 = not yet)
  uint8_t proto;       // from its advertisement (0 unknown)
  char addr[18];
  uint8_t addrType;
  int battery;
  int batteryHeld;     // (1.16.2) a sudden low reading held back until the next one says the same (-1 none)
  int rssi;
  Value value;
  bool available;
  uint8_t pending;
  bool haveLast;
  uint8_t lastAct;
  bool lastOk;
  uint32_t lastAt;
  char lastMsg[120];
  Problem lastProblem;
  Problem problem;
  uint32_t lastBatteryMs;
  char heard[64];      // the datapoints it reported last ("8=95 47=1")
  bool secV2On;        // (1.5.8) its protocol-4 advertisement says Security V2 is on (a key the cloud import lacks)
  bool v2Seen;         // (1.6.4) secV2On comes from an advertisement heard since the start (not kept over a restart)
  char version[48];    // "device 1.2, protocol 3.1, Security V2"
  bool off;            // (1.3.0) switched off on its card: never reached, not described to ZIGMon (NVS "o<n>")
};

// (1.5.7) addrType of an address that came from the Tuya cloud or by hand: its type is not known yet, so a job
// scans for it (by the address) before it connects, and keeps the type the scan saw.
static const uint8_t ADDR_UNTYPED = 0xFF;

struct Persist {   // NVS, version 1
  uint8_t ver;
  char id[24];
  char name[41];
  char uuid[33];
  char dev[33];
  char key[33];
  uint8_t preset;
  Custom custom;
  uint8_t decided;
  uint8_t proto;
  char addr[18];
  uint8_t addrType;
};

struct Extra {     // (1.5.8) NVS "c<n>", beside the lock's "l<n>": what opens it by DP 71, with the cloud's check (sealed)
  uint8_t ver;
  uint8_t u71;
  uint8_t haveCheck;
  uint8_t check[19];
  char sec[17];    // (1.5.9) the Security V2 key; a 1.5.8 record ends before it
};
static const size_t EXTRA_V1 = offsetof(Extra, sec);

struct Settings {
  uint8_t ver;
  uint8_t scanS;
  uint8_t connS;
  uint8_t batteryH;
};

struct Found {
  char uuid[20];
  int rssi;
  char addr[18];
  uint8_t addrType;
  uint8_t proto;
  bool bound;
  bool secV2On;   // (1.5.8) protocol 4 with Security V2 switched on
};

struct Notif {
  uint8_t len;
  uint8_t data[24];
};

QueueHandle_t g_ntf = nullptr;

void onNotify(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
  Notif n;
  n.len = (uint8_t)(len > sizeof n.data ? sizeof n.data : len);
  memcpy(n.data, data, n.len);
  if (g_ntf) xQueueSend(g_ntf, &n, 0);
}

void randomIv(void* out, size_t n) { crypto::randomBytes(out, n); }

LocalTime localNow() {
  LocalTime t;
  memset(&t, 0, sizeof t);
  time_t now = (time_t)nowUnix();
  struct tm lt, ut;
  localtime_r(&now, &lt);
  gmtime_r(&now, &ut);
  lt.tm_isdst = 0;
  time_t a = mktime(&lt), b = mktime(&ut);
  localtime_r(&now, &lt);
  t.y = (uint8_t)(lt.tm_year % 100);
  t.mon = (uint8_t)(lt.tm_mon + 1);
  t.day = (uint8_t)lt.tm_mday;
  t.h = (uint8_t)lt.tm_hour;
  t.mi = (uint8_t)lt.tm_min;
  t.s = (uint8_t)lt.tm_sec;
  t.wday = (uint8_t)lt.tm_wday;
  t.tzHundredths = (int16_t)((long)(a - b) / 36);
  t.unixMs = (uint64_t)now * 1000ULL;
  return t;
}

class TuyaLock;
TuyaLock* g_self = nullptr;

class TuyaLock : public Module {
 public:
  const char* id() const override { return MOD_ID; }
  const char* name() const override { return "Tuya locks"; }
  const char* version() const override { return "1.3.0"; }
  const char* icon() const override { return "lock"; }
  const char* description() const override {
    return "Tuya BLE furniture and cabinet locks (Smart Life): open, unlock, lock, battery - locally, without the cloud.";
  }

  void begin() override {
    g_self = this;
    memset(locks_, 0, sizeof locks_);
    set_ = Settings{1, 8, 10, 12};
    load();
  }

  bool enabledByDefault() const override { return false; }   // a new module: off until switched on
  bool fitsToStart(char* why, size_t cap) override { return ble::up() || mem::fits(memwatch::C_NIMBLE, 0, why, cap); }
  bool start() override {
    if (!g_ntf) g_ntf = xQueueCreate(24, sizeof(Notif));
    if (!ble::begin()) LOGE(MOD_ID, "BLE is not available: locks can't be reached");
    return true;
  }

  void loop() override;

  // ---- entities ------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    for (auto& l : locks_) {
      if (!l.used || l.off) continue;   // (1.3.0) a lock switched off is not described at all
      JsonObject e = out.add<JsonObject>();
      e["id"] = entityId(l);
      e["module"] = MOD_ID;
      e["type"] = "lock";
      e["name"] = l.name;
      // (PROTOCOL.md 5.3) what the lock is, whatever it is called: its uuid - the same after a rename or when it is
      // deleted and added again under another name (a new entity id), so ZIGMon keeps its device
      e["uid"] = String("uuid:") + l.uuid;
      if (l.addr[0]) e["mac"] = l.addr;   // (1.11.2, PROTOCOL.md 11.11) ZIGMon tells the other gateways' sniffers it is yours
      // (1.6.1) a lock that locks itself again (no lock datapoint: unlock_check, as the JZ cabinet locks) has one
      // command - let the bolt go - so it offers Open only: Unlock did the same and read as "stays open"
      const bool selfLocks = !mapping(l).lockDp;
      JsonArray a = e["actions"].to<JsonArray>();
      a.add("open");
      if (!selfLocks) { a.add("unlock"); a.add("lock"); }
      a.add("refresh");
      JsonArray at = e["attrs"].to<JsonArray>();
      JsonObject b = at.add<JsonObject>();
      b["key"] = "battery"; b["label"] = "Battery"; b["type"] = "number"; b["unit"] = "%"; b["min"] = 0; b["max"] = 100;
      JsonObject r = at.add<JsonObject>();
      r["key"] = "rssi"; r["label"] = "Signal"; r["type"] = "number"; r["unit"] = "dBm";
      JsonArray c = e["confirm"].to<JsonArray>();
      c.add("open");
      if (!selfLocks) c.add("unlock");
    }
  }

  // (1.3.0, PROTOCOL.md 5.4) the locks switched off here: their entity ids only
  void describeOff(JsonArray out) override {
    for (auto& l : locks_)
      if (l.used && l.off) out.add(entityId(l));
  }

  void state(JsonObject out) override {
    for (auto& l : locks_)
      if (l.used && !l.off) fillState(l, out[entityId(l)].to<JsonObject>());
  }

  bool stateOf(const char* eid, JsonObject out) override {
    Lock* l = byEntity(eid);
    if (!l || l->off) return false;
    fillState(*l, out);
    return true;
  }

  CommandResult command(const char* eid, const char* action, JsonObjectConst) override {
    Lock* l = byEntity(eid);
    if (!l) return CommandResult::fail(404, "unknown entity");
    if (l->off) return CommandResult::fail(404, "unknown entity (this lock is switched off on the gateway)");
    int act = parseAction(action);
    if (act < 0) return CommandResult::fail(400, "unknown action (open, unlock, lock, refresh)");
    if (!l->key[0] || !l->dev[0]) return CommandResult::fail(409, "this lock has no local_key or device id");
    if (act == A_LOCK && !mapping(*l).lockDp)
      return CommandResult::fail(409, "this lock locks itself: it has no lock command (use open)");
    if (act == A_UNLOCK && !mapping(*l).lockDp) act = A_OPEN;   // (1.6.1) what a rule saved before still sends
    if (!ble::available()) return CommandResult::fail(409, "BLE is not available");
    char job[12];
    jobs::create(eid, kActNames[act], job);
    if (!submitAction(*l, (Act)act, job)) {
      jobs::finish(job, false, "busy");
      return CommandResult::fail(409, "busy: too many BLE jobs waiting");
    }
    return CommandResult::accepted(job);
  }

  void overview(JsonObject out) override {
    size_t n = 0, low = 0, off = 0, bad = 0, sw = 0;
    for (auto& l : locks_) {
      if (!l.used) continue;
      if (l.off) { sw++; continue; }   // (1.3.0) switched off: counted apart, never a warning
      n++;
      if (l.battery >= 0 && l.battery < 20) low++;
      if (!l.available) off++;
      if (l.problem == P_WRONG_KEY) bad++;
    }
    char t[80];
    if (!n && !sw) snprintf(t, sizeof t, "No locks yet");
    else if (!n) snprintf(t, sizeof t, "%u lock%s, all switched off", (unsigned)sw, sw == 1 ? "" : "s");
    else snprintf(t, sizeof t, "%u lock%s%s%s", (unsigned)n, n == 1 ? "" : "s",
                  bad ? ", wrong local_key" : off ? ", some unreachable" : low ? ", battery low" : "",
                  sw ? (sw == 1 ? ", 1 off" : ", some off") : "");
    out["text"] = t;
    out["level"] = !n ? "info" : (off || bad) ? "crit" : low ? "warn" : "ok";
    out["count"] = n;
  }

  // ---- settings ------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    field(f, "scan_s", "Scan time", "How long to look for a lock whose address is not known yet.", 3, 30, "s");
    field(f, "conn_s", "Connect timeout", "Give up connecting after this long.", 3, 30, "s");
    field(f, "battery_h", "Battery check", "Read every lock's battery this often when idle (0 = never).", 0, 168, "h");

    JsonObject c = s["collection"].to<JsonObject>();
    c["key"] = "locks";
    c["title"] = "Locks";
    c["item"] = "lock";
    c["max"] = MAX_LOCKS;
    c["entity_prefix"] = "tuyalock.";
    JsonArray it = c["fields"].to<JsonArray>();
    text(it, "name", "Name", 40, true, "Bedroom drawer", nullptr);
    JsonObject i = text(it, "id", "ID", 20, false, nullptr, "Part of the entity id tuyalock.<id>. Leave empty to derive it from the name.");
    i["type"] = "slug";
    i["create_only"] = true;
    text(it, "uuid", "UUID", 32, true, "tuya...",
         "The lock's uuid. Scan fills it in from the lock's advertisement; the Tuya cloud lists it too.");
    text(it, "mac", "Bluetooth address", 17, false, "aa:bb:cc:dd:ee:ff",
         "Optional: the lock's Bluetooth address (the Tuya cloud's \"mac\"; the import fills it in). With it the gateway "
         "finds the lock by its address, also when its advertisement does not give the uuid away.");
    JsonObject k = text(it, "local_key", "Local key", 32, true, nullptr,
                        "local_key from the Tuya cloud (iot.tuya.com: a cloud project linked to your Smart Life account). "
                        "Leave empty to keep the stored key.");
    k["type"] = "secret";
    JsonObject d = text(it, "device_id", "Device ID", 32, true, nullptr,
                        "The lock's device id (\"id\" in the Tuya cloud, \"Virtual ID\" in Smart Life). Leave empty to keep it.");
    d["type"] = "secret";
    JsonObject p = it.add<JsonObject>();
    p["key"] = "preset"; p["label"] = "Opens with"; p["type"] = "select";
    p["help"] = "Which datapoint opens the lock. Auto picks by what the lock reports when it is checked; a check shows "
                "the datapoints it heard.";
    JsonArray o = p["options"].to<JsonArray>();
    opt(o, "auto", "Auto (by what the lock reports)");
    opt(o, "unlock_check", "ble_unlock_check, DP 71 - furniture locks that lock themselves");
    opt(o, "automatic_lock", "automatic_lock, DP 33 (state DP 47) - locks that lock and unlock");
    opt(o, "custom", "Custom (the datapoints below)");
    JsonObject u7 = it.add<JsonObject>();
    u7["key"] = "unlock71"; u7["label"] = "DP 71 carries"; u7["type"] = "select";
    u7["help"] = "What ble_unlock_check (DP 71) sends to open the lock. Auto: the timed command built from the lock's "
                 "unlock check when it is known (the cloud import brings it), else no bytes. Other locks want the "
                 "check's stored key, and 1.5.7 and older sent a boolean.";
    JsonArray uo = u7["options"].to<JsonArray>();
    opt(uo, "auto", "Auto (timed check when known, else empty)");
    opt(uo, "empty", "Empty (no bytes)");
    opt(uo, "time", "Timed check (the check code + the time now)");
    opt(uo, "stored", "Stored check (the check code + its stored key)");
    opt(uo, "bool", "Boolean true (as up to 1.5.7)");
    JsonObject sk = text(it, "sec_key", "Security V2 key", 16, false, nullptr,
                         "sec_key: 16 characters. Only a lock with Tuya's Security V2 switched on needs it (the lock "
                         "card says so); Tuya's cloud projects do not hand it out - the Smart Life app's own account "
                         "data has it as secKey. Leave empty to keep it, \"-\" to forget it.");
    sk["type"] = "secret";
    JsonObject uc = text(it, "unlock_check", "Unlock check", 28, false, nullptr,
                         "The lock's ble_unlock_check from the Tuya cloud (28 characters of base64; the cloud import "
                         "fills it in). Leave empty to keep it, \"-\" to forget it.");
    uc["type"] = "secret";
    num(it, "unlock_dp", "Custom: unlock DP", 0, 255, "Only with Custom: the datapoint that opens the lock.");
    num(it, "unlock_value", "Custom: unlock value", -100000, 100000, "The value that opens it (bool: 1 true, 0 false).");
    num(it, "lock_dp", "Custom: lock DP", 0, 255, "The datapoint that locks it; 0 when it locks itself.");
    num(it, "lock_value", "Custom: lock value", -100000, 100000, nullptr);
    JsonObject ty = it.add<JsonObject>();
    ty["key"] = "dp_type"; ty["label"] = "Custom: DP type"; ty["type"] = "select";
    JsonArray to = ty["options"].to<JsonArray>();
    opt(to, "bool", "bool");
    opt(to, "value", "value");
    opt(to, "enum", "enum");
    num(it, "state_dp", "Custom: state DP", 0, 255, "A datapoint that says locked (true) or unlocked; 0 = none.");
    JsonObject rv = it.add<JsonObject>();
    rv["key"] = "state_reverse"; rv["label"] = "Custom: state reversed"; rv["type"] = "bool";
    rv["help"] = "The state datapoint is true when the lock is unlocked (as lock_motor_state).";
    num(it, "battery_dp", "Battery DP", 0, 255, "residual_electricity, usually 8; 0 = none.");
    lockitem::enabledField(it);   // (1.3.0) the lock's own on/off switch

    JsonObject dsc = c["discover"].to<JsonObject>();
    dsc["label"] = "Scan for locks";
    dsc["hint"] = "Nearby Tuya Bluetooth devices appear here with their uuid; pick one to fill it in. Touch the lock first "
                  "to wake it.";
    JsonObject ck = c["check"].to<JsonObject>();
    ck["call"] = "check";
    ck["label"] = "Check";
    ck["hint"] = "Connects, logs in with the keys and reads the battery and the datapoints: never unlocks.";
    lockitem::switchSchema(c);   // (1.3.0) the switch on each lock's card

    // (1.4.1) The ways to get a lock's keys besides typing them: the Tuya cloud project, or a key file.
    JsonArray ims = c["imports"].to<JsonArray>();
#if GW_TUYALOCK_CLOUD
    JsonObject im = ims.add<JsonObject>();
    im["call"] = "cloud";
    im["tab"] = "Tuya cloud";
    im["label"] = "Import from my Tuya cloud project";
    im["button"] = "Fetch my locks";
    im["help"] = "Make a cloud project at iot.tuya.com once (Cloud > Development, data centre as your Smart Life "
                 "account), link your account to it by scanning the QR code under Devices > Link App Account with "
                 "the Smart Life app, then copy the project's Access ID and Access Secret here. The gateway asks the "
                 "Tuya cloud (verified HTTPS) once for the locks and their keys; the secret is used for these "
                 "requests and never stored. The locks stay paired with Smart Life.";
    JsonArray imf = im["fields"].to<JsonArray>();
    JsonObject rg = imf.add<JsonObject>();
    rg["key"] = "region"; rg["label"] = "Data centre"; rg["type"] = "select";
    JsonArray ro = rg["options"].to<JsonArray>();
    opt(ro, "eu", "Central Europe");
    opt(ro, "we", "Western Europe");
    opt(ro, "us", "Western America");
    opt(ro, "ue", "Eastern America");
    opt(ro, "in", "India");
    opt(ro, "sg", "Singapore");
    opt(ro, "cn", "China");
    JsonObject ai = imf.add<JsonObject>();
    ai["key"] = "access_id"; ai["label"] = "Access ID"; ai["type"] = "text"; ai["required"] = true;
    ai["max"] = 64; ai["pattern"] = "^[A-Za-z0-9]{10,64}$";
    ai["help"] = "Cloud project > Overview > Authorization Key.";
    JsonObject as = imf.add<JsonObject>();
    as["key"] = "access_secret"; as["label"] = "Access Secret"; as["type"] = "password"; as["required"] = true;
    as["max"] = 64;
#endif
    JsonObject fi = ims.add<JsonObject>();
    fi["call"] = "keys";
    fi["tab"] = "Key file";
    fi["kind"] = "file";
    fi["label"] = "Import a key file";
    fi["button"] = "Read the file";
    fi["help"] = "A file with the locks' keys made on a computer: devices.json from `python -m tinytuya wizard`, the "
                 "JSON the Tuya API Explorer shows for your devices, the Tuya lock kit's cloud dump, Home Assistant's "
                 "export - or a key listing pasted as text (a name, then id, local_key, sec_key... indented). It is read "
                 "in this browser; only each device's name, id, keys, uuid, category and address go to the gateway.";
  }

  void settingsGet(JsonObject v) override {
    v["scan_s"] = set_.scanS;
    v["conn_s"] = set_.connS;
    v["battery_h"] = set_.batteryH;
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    Settings s = set_;
    if (!num8(in, "scan_s", 3, 30, &s.scanS, err) || !num8(in, "conn_s", 3, 30, &s.connS, err) ||
        !num8(in, "battery_h", 0, 168, &s.batteryH, err))
      return false;
    set_ = s;
    save();
    return true;
  }

  // (1.6.1) a plain export: each lock's keys in words (core_backup.h)
  void secretsReadable(JsonArray out) override {
    for (auto& l : locks_) {
      if (!l.used) continue;
      JsonObject o = out.add<JsonObject>();
      o["item"] = l.name;
      o["id"] = l.id;
      o["uuid"] = l.uuid;
      if (l.addr[0]) o["mac"] = l.addr;
      o["device_id"] = l.dev;
      o["local_key"] = l.key;
      if (l.sec[0]) o["sec_key"] = l.sec;
      if (l.haveCheck) {
        char b[32];
        if (backup::b64Encode(l.check, sizeof l.check, b, sizeof b)) o["ble_unlock_check"] = b;
        secureZero(b, sizeof b);
      }
      o["unlock71"] = unlock71Name(l.u71);
    }
  }

  // ---- items ---------------------------------------------------------------------------------
  void itemsGet(JsonArray out) override {
    for (auto& l : locks_) {
      if (!l.used) continue;
      JsonObject o = out.add<JsonObject>();
      o["id"] = l.id;
      o["name"] = l.name;
      o["uuid"] = l.uuid;
      if (l.addr[0]) o["mac"] = l.addr;
      char m[16];
      o["local_key"] = l.key[0] ? maskSecret(l.key, m, sizeof m) : "not set";
      char m2[16];
      o["device_id"] = l.dev[0] ? maskSecret(l.dev, m2, sizeof m2) : "not set";
      o["preset"] = presetName(l.preset);
      o["unlock_dp"] = l.custom.unlockDp;
      o["unlock_value"] = l.custom.unlockVal;
      o["lock_dp"] = l.custom.lockDp;
      o["lock_value"] = l.custom.lockVal;
      o["dp_type"] = l.custom.dpType == DT_VALUE ? "value" : l.custom.dpType == DT_ENUM ? "enum" : "bool";
      o["state_dp"] = l.custom.stateDp;
      o["state_reverse"] = l.custom.stateReverse;
      o["battery_dp"] = l.custom.batteryDp;
      o["unlock71"] = unlock71Name(l.u71);
      if (l.haveCheck) {   // (1.5.8) a secret: only that it is set, and its last two digits
        char cm[16];
        snprintf(cm, sizeof cm, "set (..%c%c)", (char)l.check[10], (char)l.check[11]);
        o["unlock_check"] = cm;
      } else {
        o["unlock_check"] = "not set";
      }
      if (l.secV2On) o["security_v2"] = true;
      char sm[16];
      o["sec_key"] = l.sec[0] ? maskSecret(l.sec, sm, sizeof sm) : "not set";
      o["entity"] = entityId(l);
      o["problem"] = kProblemNames[l.problem];
      o["in_range"] = foundUuid(l.uuid) != nullptr || foundAddr(l.addr) != nullptr;
      if (l.preset == P_AUTO && l.decided) o["decided"] = presetName(l.decided);
      if (l.heard[0]) o["heard"] = l.heard;
      if (l.version[0]) o["version"] = l.version;
      o["enabled"] = !l.off;   // (1.3.0)
    }
  }

  bool itemSave(const char* itemId, JsonObjectConst in, String& savedId, String& err) override {
    bool okN, okU, okK, okD, okI;
    const char* nm = jstr(in, "name", 40, &okN);
    const char* uuid = jstr(in, "uuid", 32, &okU);
    const char* key = jstr(in, "local_key", 32, &okK);
    const char* dev = jstr(in, "device_id", 32, &okD);
    const char* wantId = jstr(in, "id", 20, &okI);
    JsonVariantConst en = in["enabled"];   // (1.3.0) optional: its on/off switch
    if (!en.isNull() && !en.is<bool>()) { err = "enabled: true or false"; return false; }
    bool okM;
    const char* macIn = jstr(in, "mac", 17, &okM);
    char mac[18] = {0};
    if (!okM || (*macIn && !normMac(macIn, mac))) { err = "Bluetooth address: six hex bytes, as aa:bb:cc:dd:ee:ff"; return false; }
    if (!okN || !*nm || !isCleanText(nm, 40)) { err = "name: 1 to 40 characters"; return false; }
    if (!okU || !validUuid(uuid)) { err = "uuid: 4 to 32 characters, no spaces"; return false; }
    if (!okK || (*key && !validLocalKey(key))) { err = "local_key: 6 to 32 characters, no spaces"; return false; }
    if (!okD || (*dev && !validDevId(dev))) { err = "device id: 4 to 32 characters, no spaces"; return false; }
    int preset = P_AUTO;
    const char* ps = jstr(in, "preset", 20);
    if (*ps && (preset = presetFrom(ps)) < 0) { err = "preset: auto, unlock_check, automatic_lock or custom"; return false; }
    Lock* l;
    if (itemId) {
      l = byId(itemId);
      if (!l) { err = "no such lock"; return false; }
      if (in["preset"].isNull()) preset = l->preset;
    } else {
      if (!*key) { err = "local_key: required"; return false; }
      if (!*dev) { err = "device id: required"; return false; }
      l = freeSlot();
      if (!l) { err = "at most 10 locks per gateway"; return false; }
    }
    const char* useDev = *dev ? dev : l->dev;
    if (strlen(uuid) + 6 + strlen(useDev) > PAIR_LEN) { err = "uuid and device id: at most 38 characters together"; return false; }
    Custom c = itemId ? l->custom : Custom{0, 0, 0, 8, DT_BOOL, 1, 0, false};
    if (!cnum(in, "unlock_dp", 0, 255, &c.unlockDp, err) || !cnum(in, "lock_dp", 0, 255, &c.lockDp, err) ||
        !cnum(in, "state_dp", 0, 255, &c.stateDp, err) || !cnum(in, "battery_dp", 0, 255, &c.batteryDp, err) ||
        !cval(in, "unlock_value", &c.unlockVal, err) || !cval(in, "lock_value", &c.lockVal, err))
      return false;
    const char* ty = jstr(in, "dp_type", 8);
    if (*ty) c.dpType = strcmp(ty, "value") == 0 ? DT_VALUE : strcmp(ty, "enum") == 0 ? DT_ENUM : DT_BOOL;
    if (!in["state_reverse"].isNull()) c.stateReverse = in["state_reverse"].as<bool>();
    if (preset == P_CUSTOM && !c.unlockDp) { err = "custom: the unlock DP is required"; return false; }
    int u71 = itemId ? (int)l->u71 : (int)U71_AUTO;
    const char* u7 = jstr(in, "unlock71", 8);
    if (*u7 && (u71 = unlock71From(u7)) < 0) { err = "DP 71: auto, empty, time, stored or bool"; return false; }
    bool okC;
    const char* ckIn = jstr(in, "unlock_check", 40, &okC);
    uint8_t ck[19];
    bool newCheck = false, forget = false;
    if (!okC) { err = "unlock check: 28 characters of base64"; return false; }
    bool okS;
    const char* secIn = jstr(in, "sec_key", 32, &okS);
    if (!okS || (*secIn && strcmp(secIn, "-") != 0 && !validSecKey(secIn))) {
      err = "Security V2 key: 16 characters, no spaces";
      return false;
    }
    if (strcmp(ckIn, "-") == 0) forget = true;
    else if (*ckIn) {
      if (!decodeUnlockCheck(ckIn, ck)) { err = "unlock check: not a Tuya ble_unlock_check (28 characters of base64)"; return false; }
      newCheck = true;
    }
    for (auto& o : locks_) {
      if (o.used && &o != l && strcmp(o.uuid, uuid) == 0) { err = String("uuid already used by ") + o.name; return false; }
      if (o.used && &o != l && mac[0] && strcasecmp(o.addr, mac) == 0) { err = String("Bluetooth address already used by ") + o.name; return false; }
    }
    if (!itemId) {
      char id[24];
      if (*wantId) {
        if (!okI || !isSlug(wantId, 20)) { err = "id: a-z, 0-9, _ and -, up to 20"; return false; }
        if (byId(wantId)) { err = "id already used"; return false; }
        copyStr(id, sizeof id, wantId);
      } else {
        makeId(nm, id, sizeof id);
      }
      memset(l, 0, sizeof *l);
      l->used = true;
      copyStr(l->id, sizeof l->id, id);
      l->battery = -1;
      l->batteryHeld = -1;
      l->available = true;
      l->value = V_UNKNOWN;
    }
    bool keyChanged = *key || *dev || strcmp(l->uuid, uuid) != 0;
    if (strcmp(l->uuid, uuid) != 0) { l->addr[0] = 0; l->proto = 0; }
    if (mac[0] && strcasecmp(l->addr, mac) != 0) {   // (1.5.7) the address given: the next job looks for it
      copyStr(l->addr, sizeof l->addr, mac);
      l->addrType = ADDR_UNTYPED;
      keyChanged = true;
    }
    l->u71 = (uint8_t)u71;
    if (newCheck) { memcpy(l->check, ck, sizeof ck); l->haveCheck = true; }
    else if (forget) { secureZero(l->check, sizeof l->check); l->haveCheck = false; }
    if (strcmp(secIn, "-") == 0) { secureZero(l->sec, sizeof l->sec); keyChanged = true; }
    else if (*secIn && strcmp(secIn, l->sec) != 0) { copyStr(l->sec, sizeof l->sec, secIn); keyChanged = true; }
    secureZero(ck, sizeof ck);
    copyStr(l->name, sizeof l->name, nm);
    copyStr(l->uuid, sizeof l->uuid, uuid);
    if (*key) copyStr(l->key, sizeof l->key, key);
    if (*dev) copyStr(l->dev, sizeof l->dev, dev);
    if (l->preset != preset) l->decided = 0;
    l->preset = (uint8_t)preset;
    l->custom = c;
    if (keyChanged) l->problem = P_NONE;
    const bool wasOff = itemId && l->off;
    if (!en.isNull()) l->off = !en.as<bool>();
    save();
    savedId = l->id;
    // (1.6.1) what it has, never the keys themselves: a lock with Security V2 switched on needs the second one
    LOGI(MOD_ID, "lock %s %s (uuid %s; local_key %s, Security V2 key %s, unlock check %s)", l->id,
         itemId ? "updated" : "added", l->uuid, l->key[0] ? "set" : "none", l->sec[0] ? "set" : "none",
         l->haveCheck ? "set" : "none");
    // (1.3.0) switched off: ZIGMon is told it went, and nothing more; switched on again: it is back
    const char* what = lockitem::savedEvent(itemId != nullptr, wasOff, l->off);
    if (what) events::emitEntity(entityId(*l).c_str(), what);
    if (l->off) return true;
    if (!itemId || keyChanged) startCheck(*l, nullptr);
    return true;
  }

  // (1.3.0) A lock's own switch: off - the gateway never connects to it (no command, no battery check, no scan for it)
  // and ZIGMon is told it went ("removed"; describe lists its id under "off"); on - it is back ("added").
  bool setOn(Lock& l, bool on) {
    if (l.off == !on) return false;
    l.off = !on;
    save();
    LOGI(MOD_ID, "lock %s switched %s", l.id, on ? "on" : "off");
    events::emitEntity(entityId(l).c_str(), on ? "added" : "removed");
    return true;
  }

  bool startCheck(Lock& l, String* jobOut) {
    if (l.off || !ble::available() || !l.key[0] || !l.dev[0]) return false;
    char job[12];
    String eid = entityId(l);
    jobs::create(eid.c_str(), "check", job);
    if (!submitAction(l, A_CHECK, job)) {
      jobs::finish(job, false, "busy");
      return false;
    }
    if (jobOut) *jobOut = job;
    return true;
  }

  bool itemDelete(const char* itemId, String& err) override {
    Lock* l = byId(itemId);
    if (!l) { err = "no such lock"; return false; }
    String eid = entityId(*l);
    LOGI(MOD_ID, "lock %s deleted", l->id);
    secureZero(l, sizeof *l);
    save();
    events::emitEntity(eid.c_str(), "removed");
    return true;
  }

  bool discoverStart(String& err) override;

  void discoverGet(JsonObject out) override {
    out["running"] = scanning_;
    out["at"] = scanAt_;
    JsonArray r = out["results"].to<JsonArray>();
    for (size_t i = 0; i < nFound_; i++) {
      const Found& f = found_[i];
      JsonObject o = r.add<JsonObject>();
      o["sn"] = f.uuid[0] ? f.uuid : f.addr;
      o["label"] = f.uuid[0] ? f.uuid : "Tuya device (uuid not readable)";
      char d[48];
      snprintf(d, sizeof d, "%d dBm, protocol %u%s", f.rssi, f.proto, f.bound ? ", paired" : ", not paired");
      o["detail"] = d;
      o["rssi"] = f.rssi;
      Lock* l = f.uuid[0] ? byUuid(f.uuid) : nullptr;
      o["known"] = l != nullptr;
      if (l) o["known_as"] = l->name;
      if (f.uuid[0]) o["fill"].to<JsonObject>()["uuid"] = f.uuid;
    }
  }

  int webCall(const char* name, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (strcmp(name, "check") == 0 && post) {
      Lock* l = byId(jstr(in, "id", 23));
      if (!l) { err = "no such lock"; return 404; }
      if (l->off) { err = "this lock is switched off: switch it on first"; return 409; }
      String job;
      if (!startCheck(*l, &job)) { err = "not possible now (no keys, no BLE, or busy)"; return 409; }
      out["job"] = job;
      return 202;
    }
    if (strcmp(name, "enable") == 0 && post) {   // (1.3.0) {id, enabled}
      Lock* l = byId(jstr(in, "id", 23));
      if (!l) { err = "no such lock"; return 404; }
      if (!in["enabled"].is<bool>()) { err = "enabled: true or false"; return 400; }
      setOn(*l, in["enabled"].as<bool>());
      out["id"] = l->id;
      out["enabled"] = !l->off;
      return 200;
    }
    if (strcmp(name, "cloud") == 0) {
      if (post) {
        bool okS;
        const char* sec = jstr(in, "access_secret", 64, &okS);
        if (!okS) { err = "Access Secret: too long"; return 400; }
        if (!cloudStart(jstr(in, "region", 4), jstr(in, "access_id", 64), sec, err)) return err.startsWith("too many") ? 429 : 400;
        cloudJson(out);
        return 202;
      }
      cloudJson(out);
      return 200;
    }
    if (strcmp(name, "keys") == 0 && post) {
      if (cloudRunning_) { err = "a cloud import is running"; return 409; }
      if (cloudTake(in["devices"].as<JsonArrayConst>(), err) < 0) return 400;
      cloudJson(out);
      return 200;
    }
    if (strcmp(name, "cloud_import") == 0 && post) {
      const char* ids[CLOUD_MAX];
      size_t n = 0;
      for (JsonVariantConst v : in["sns"].as<JsonArrayConst>()) {
        const char* s = v.as<const char*>();
        if (s && n < CLOUD_MAX) ids[n++] = s;
      }
      if (!n) { err = "choose at least one lock"; return 400; }
      int added = cloudImport(ids, n, err);
      if (added < 0) return 409;
      out["added"] = added;
      if (err.length()) out["warning"] = err;
      err = "";
      return 200;
    }
    if (strcmp(name, "cloud_clear") == 0 && post) {
      Guard g;
      cloudWipe();
      return 200;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI -----------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("tuyalock list                                       the locks, with battery and last result");
    p.println("tuyalock add <name> <uuid> <device_id> <local_key>  add a lock (quote a name with spaces)");
    p.println("tuyalock del <id>                                   delete a lock");
    p.println("tuyalock scan                                       look for nearby Tuya devices (their uuids)");
    p.println("tuyalock do <id> open|unlock|lock|battery           run an action now");
    p.println("tuyalock check <id>                                 test reach + keys (reads, never unlocks)");
    p.println("tuyalock item <id> on|off                           switch a lock on or off (off: never reached, not in ZIGMon)");
  }

  bool cliCommand(Print& p, int argc, char** argv) override;

  const cli::SecretRule* cliSecrets(size_t* n) override {
    static const cli::SecretRule r[] = {{"tuyalock", "add", 4}, {"tuyalock", "add", 5}};
    *n = 2;
    return r;
  }

  // ---- called from the BLE jobs ----------------------------------------------------------------
  void runAction(const char* lockId, Act act, const char* job);
  void runScan(uint32_t seconds);
  void scanDone(const Found* f, size_t n);
  // (1.5.7) The Tuya devices the scans heard, into the log: which uuid each gave away (or none), its address.
  void logFound() {
    Guard g;
    if (!nFound_) { LOGI(MOD_ID, "no Tuya Bluetooth device heard nearby"); return; }
    for (size_t i = 0; i < nFound_; i++) {
      const Found& f = found_[i];
      Lock* l = f.uuid[0] ? byUuid(f.uuid) : nullptr;
      LOGI(MOD_ID, "heard a Tuya device: %s, uuid %s, rssi %d dBm, protocol %u%s%s", f.addr,
           f.uuid[0] ? f.uuid : "not readable", f.rssi, (unsigned)f.proto, l ? ", is " : "", l ? l->name : "");
    }
  }
  void emitValue(const char* lockId, Value v);

 private:
  Lock locks_[MAX_LOCKS];
  Settings set_;
  Found found_[MAX_FOUND];
  size_t nFound_ = 0;
  bool scanning_ = false;
  uint32_t scanAt_ = 0;
  uint32_t lastTick_ = 0;

  // (1.4.1) Imported devices (with their keys) live in RAM only, CLOUD_KEEP_S at most, then wiped.
  CloudDevice* cloud_ = nullptr;
  int nCloud_ = 0;            // -1 = the last fetch failed
  bool cloudRunning_ = false;
  uint32_t cloudAt_ = 0;
  String cloudErr_;
  const char* cloudFrom_ = "";
  uint16_t cloudGen_ = 0;     // the pick keys ("<gen>.<i>") name a device of one fetch, never its id
  uint32_t cloudTries_[CLOUD_TRIES] = {0};

 public:
  void cloudWipe() {
    if (cloud_) {
      secureZero(cloud_, sizeof(CloudDevice) * CLOUD_MAX);
      bigFree(cloud_);
      cloud_ = nullptr;
    }
    nCloud_ = 0;
    cloudErr_ = "";
  }
  void cloudFinished(CloudDevice* got, int n, const String& err);
  bool cloudStart(const char* region, const char* id, const char* secret, String& err);
  int cloudTake(JsonArrayConst devs, String& err);
  void cloudJson(JsonObject out);
  int cloudImport(const char* const* ids, size_t n, String& err);

 private:
  static String entityId(const Lock& l) { return String(MOD_ID) + "." + l.id; }

 public:
  static Mapping mapping(const Lock& l) {
    uint8_t p = l.preset == P_AUTO ? (l.decided ? l.decided : (uint8_t)P_UNLOCK_CHECK) : l.preset;
    if (p != P_CUSTOM) {
      Mapping m = presetMapping(p);
      m.batteryDp = l.custom.batteryDp;
      return m;
    }
    Mapping m;
    memset(&m, 0, sizeof m);
    m.unlockDp = l.custom.unlockDp;
    m.unlockType = l.custom.dpType;
    m.unlockVal = l.custom.unlockVal;
    m.lockDp = l.custom.lockDp;
    m.lockType = l.custom.dpType;
    m.lockVal = l.custom.lockVal;
    m.stateDp = l.custom.stateDp;
    m.stateReverse = l.custom.stateReverse;
    m.batteryDp = l.custom.batteryDp;
    return m;
  }

 private:
  const Found* foundAddr(const char* a) const {
    if (!a || !a[0]) return nullptr;
    for (size_t i = 0; i < nFound_; i++)
      if (strcasecmp(found_[i].addr, a) == 0) return &found_[i];
    return nullptr;
  }
  const Found* foundUuid(const char* u) const {
    for (size_t i = 0; i < nFound_; i++)
      if (found_[i].uuid[0] && strcmp(found_[i].uuid, u) == 0) return &found_[i];
    return nullptr;
  }

  static int parseAction(const char* a) {
    for (int i = 0; i < 4; i++)
      if (strcmp(a, kActNames[i]) == 0) return i;
    if (strcmp(a, "battery") == 0) return A_REFRESH;
    return -1;
  }

 public:
  Lock* byId(const char* id) {
    if (!id) return nullptr;
    for (auto& l : locks_)
      if (l.used && strcmp(l.id, id) == 0) return &l;
    return nullptr;
  }
  Lock* byUuid(const char* u) {
    if (!u || !u[0]) return nullptr;
    for (auto& l : locks_)
      if (l.used && strcmp(l.uuid, u) == 0) return &l;
    return nullptr;
  }

 private:
  Lock* byEntity(const char* eid) {
    size_t n = strlen(MOD_ID);
    if (!eid || strncmp(eid, MOD_ID, n) != 0 || eid[n] != '.') return nullptr;
    return byId(eid + n + 1);
  }
  Lock* freeSlot() {
    for (auto& l : locks_)
      if (!l.used) return &l;
    return nullptr;
  }

  void makeId(const char* name, char* out, size_t cap) {
    char base[21];
    size_t n = 0;
    bool us = false;
    for (const char* p = name; *p && n < 16; p++) {
      char c = *p;
      if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
      bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
      if (ok) { base[n++] = c; us = false; }
      else if (n && !us) { base[n++] = '_'; us = true; }
    }
    while (n && base[n - 1] == '_') n--;
    base[n] = 0;
    if (!n) copyStr(base, sizeof base, "lock");
    copyStr(out, cap, base);
    for (int i = 2; byId(out) && i < 100; i++) snprintf(out, cap, "%s_%d", base, i);
  }

  void fillState(const Lock& l, JsonObject st) {
    st["available"] = l.available;
    st["value"] = l.value == V_LOCKED ? "locked" : l.value == V_UNLOCKED ? "unlocked" : "unknown";
    st["busy"] = l.pending > 0;
    if (l.problem) st["problem"] = kProblemNames[l.problem];
    JsonObject a = st["attrs"].to<JsonObject>();
    if (l.battery >= 0) a["battery"] = l.battery; else a["battery"] = nullptr;
    if (l.rssi) a["rssi"] = l.rssi;
    if (l.haveLast) {
      JsonObject last = st["last"].to<JsonObject>();
      last["action"] = kActNames[l.lastAct];
      last["ok"] = l.lastOk;
      last["at"] = l.lastAt;
      last["msg"] = l.lastMsg;
      if (l.lastProblem) last["problem"] = kProblemNames[l.lastProblem];
    } else {
      st["last"] = nullptr;
    }
  }

  static void field(JsonArray f, const char* key, const char* label, const char* help, int mn, int mx, const char* unit) {
    JsonObject o = f.add<JsonObject>();
    o["key"] = key; o["label"] = label; o["type"] = "number"; o["help"] = help; o["min"] = mn; o["max"] = mx; o["unit"] = unit;
  }
  static JsonObject text(JsonArray f, const char* key, const char* label, int mx, bool req, const char* ph, const char* help) {
    JsonObject o = f.add<JsonObject>();
    o["key"] = key; o["label"] = label; o["type"] = "text"; o["max"] = mx;
    if (req) o["required"] = true;
    if (ph) o["placeholder"] = ph;
    if (help) o["help"] = help;
    return o;
  }
  static void num(JsonArray f, const char* key, const char* label, long mn, long mx, const char* help) {
    JsonObject o = f.add<JsonObject>();
    o["key"] = key; o["label"] = label; o["type"] = "number"; o["min"] = mn; o["max"] = mx;
    if (help) o["help"] = help;
  }
  static void opt(JsonArray o, const char* v, const char* label) {
    JsonObject x = o.add<JsonObject>();
    x["value"] = v;
    x["label"] = label;
  }

  static bool num8(JsonObjectConst in, const char* key, int mn, int mx, uint8_t* out, String& err) {
    JsonVariantConst v = in[key];
    if (v.isNull()) return true;
    if (!v.is<int>()) { err = String(key) + ": a number"; return false; }
    int x = v.as<int>();
    if (x < mn || x > mx) { err = String(key) + ": " + mn + " to " + mx; return false; }
    *out = (uint8_t)x;
    return true;
  }
  static bool cnum(JsonObjectConst in, const char* key, int mn, int mx, uint8_t* out, String& err) {
    return num8(in, key, mn, mx, out, err);
  }
  static bool cval(JsonObjectConst in, const char* key, int32_t* out, String& err) {
    JsonVariantConst v = in[key];
    if (v.isNull()) return true;
    if (!v.is<long>()) { err = String(key) + ": a number"; return false; }
    long x = v.as<long>();
    if (x < -100000 || x > 100000) { err = String(key) + ": -100000 to 100000"; return false; }
    *out = (int32_t)x;
    return true;
  }

  bool submitAction(Lock& l, Act act, const char* job);

  // ---- NVS -----------------------------------------------------------------------------------
  void load() {
    Preferences p;
    String ns = nvsNamespace();
    if (!p.begin(ns.c_str(), false)) return;
    if (p.getBytesLength("cfg") == sizeof(Settings)) {
      Settings s;
      p.getBytes("cfg", &s, sizeof s);
      if (s.ver == 1) set_ = s;
    }
    size_t n = 0;
    for (size_t i = 0; i < MAX_LOCKS; i++) {
      char k[4] = {'l', (char)('0' + i), 0};
      if (p.getBytesLength(k) != sizeof(Persist)) continue;
      Persist r;
      p.getBytes(k, &r, sizeof r);
      r.id[sizeof r.id - 1] = r.name[sizeof r.name - 1] = r.uuid[sizeof r.uuid - 1] = 0;
      r.dev[sizeof r.dev - 1] = r.key[sizeof r.key - 1] = r.addr[sizeof r.addr - 1] = 0;
      if (r.ver != 1 || !isSlug(r.id, 20) || r.preset > P_CUSTOM) { secureZero(&r, sizeof r); continue; }
      Lock& l = locks_[n++];
      l.used = true;
      copyStr(l.id, sizeof l.id, r.id);
      copyStr(l.name, sizeof l.name, r.name);
      copyStr(l.uuid, sizeof l.uuid, r.uuid);
      copyStr(l.dev, sizeof l.dev, r.dev);
      copyStr(l.key, sizeof l.key, r.key);
      l.preset = r.preset;
      l.custom = r.custom;
      l.decided = r.decided <= P_AUTO_LOCK ? r.decided : 0;
      l.proto = r.proto;
      copyStr(l.addr, sizeof l.addr, r.addr);
      l.addrType = r.addrType;
      l.battery = -1;
      l.batteryHeld = -1;
      // (1.10.5) the battery it last reported, kept across restarts: a lock that locks itself reports it only after
      // it opens, so after a restart it read "unknown" until the next Open
      char bk[4] = {'b', (char)('0' + i), 0};
      if (p.isKey(bk)) {
        int8_t b = p.getChar(bk, -1);
        if (b >= 0 && b <= 100) l.battery = b;
      }
      l.available = true;
      secureZero(&r, sizeof r);
      // (1.3.0) its switch: "o<n>" is there only while it is off (a lock from before is on)
      char okk[4] = {'o', (char)('0' + i), 0};
      l.off = p.isKey(okk) && p.getUChar(okk, 0) == 1;
      char ck[4] = {'c', (char)('0' + i), 0};
      size_t xl = p.getBytesLength(ck);
      if (xl == sizeof(Extra) || xl == EXTRA_V1) {
        Extra x;
        memset(&x, 0, sizeof x);
        p.getBytes(ck, &x, xl);
        x.sec[sizeof x.sec - 1] = 0;
        if (validSecKey(x.sec)) copyStr(l.sec, sizeof l.sec, x.sec);
        if (x.ver == 1 && x.u71 <= U71_BOOL) {
          l.u71 = x.u71;
          l.haveCheck = x.haveCheck != 0;
          if (l.haveCheck) memcpy(l.check, x.check, sizeof l.check);
        }
        secureZero(&x, sizeof x);
      }
    }
    p.end();
    LOGI(MOD_ID, "%u lock(s) configured", (unsigned)n);
  }

 public:
  void save() {
    Preferences p;
    String ns = nvsNamespace();
    if (!p.begin(ns.c_str(), false)) { LOGE(MOD_ID, "NVS open failed"); return; }
    p.putBytes("cfg", &set_, sizeof set_);
    size_t n = 0;
    for (auto& l : locks_) {
      if (!l.used) continue;
      Persist r;
      memset(&r, 0, sizeof r);
      r.ver = 1;
      copyStr(r.id, sizeof r.id, l.id);
      copyStr(r.name, sizeof r.name, l.name);
      copyStr(r.uuid, sizeof r.uuid, l.uuid);
      copyStr(r.dev, sizeof r.dev, l.dev);
      copyStr(r.key, sizeof r.key, l.key);
      r.preset = l.preset;
      r.custom = l.custom;
      r.decided = l.decided;
      r.proto = l.proto;
      copyStr(r.addr, sizeof r.addr, l.addr);
      r.addrType = l.addrType;
      char k[4] = {'l', (char)('0' + n), 0};
      p.putBytes(k, &r, sizeof r);
      secureZero(&r, sizeof r);
      char bk[4] = {'b', (char)('0' + n), 0};
      if (l.battery >= 0) { if (p.getChar(bk, -2) != l.battery) p.putChar(bk, (int8_t)l.battery); }
      else if (p.isKey(bk)) p.remove(bk);
      char okk[4] = {'o', (char)('0' + n), 0};
      if (l.off) p.putUChar(okk, 1);
      else if (p.isKey(okk)) p.remove(okk);
      char ck[4] = {'c', (char)('0' + n), 0};
      if (l.u71 || l.haveCheck || l.sec[0]) {
        Extra x;
        memset(&x, 0, sizeof x);
        x.ver = 1;
        x.u71 = l.u71;
        x.haveCheck = l.haveCheck;
        if (l.haveCheck) memcpy(x.check, l.check, sizeof x.check);
        copyStr(x.sec, sizeof x.sec, l.sec);
        p.putBytes(ck, &x, sizeof x);
        secureZero(&x, sizeof x);
      } else if (p.isKey(ck)) {
        p.remove(ck);
      }
      n++;
    }
    for (size_t i = n; i < MAX_LOCKS; i++) {
      char k[4] = {'l', (char)('0' + i), 0};
      if (p.isKey(k)) p.remove(k);
      char ck[4] = {'c', (char)('0' + i), 0};
      if (p.isKey(ck)) p.remove(ck);
      char bk[4] = {'b', (char)('0' + i), 0};
      if (p.isKey(bk)) p.remove(bk);
      char okk[4] = {'o', (char)('0' + i), 0};
      if (p.isKey(okk)) p.remove(okk);
    }
    p.end();
  }

  // (1.10.5) one lock's battery into NVS when it changed (its slot: its place among the locks in use, as save() writes)
  void saveBattery(const Lock& one) {
    size_t n = 0;
    for (auto& l : locks_) {
      if (!l.used) continue;
      if (&l == &one) break;
      n++;
    }
    if (one.battery < 0 || n >= MAX_LOCKS) return;
    Preferences p;
    String ns = nvsNamespace();
    if (!p.begin(ns.c_str(), false)) return;
    char bk[4] = {'b', (char)('0' + n), 0};
    if (p.getChar(bk, -2) != one.battery) p.putChar(bk, (int8_t)one.battery);
    p.end();
  }
};

// ---- BLE jobs ---------------------------------------------------------------------------------

class ActionJob : public ble::Job {
 public:
  ActionJob(const char* lockId, Act act, const char* job) : act_(act) {
    copyStr(lock_, sizeof lock_, lockId);
    copyStr(job_, sizeof job_, job);
  }
  void run() override { g_self->runAction(lock_, act_, job_); }

 private:
  char lock_[24];
  char job_[12];
  Act act_;
};

class ScanJob : public ble::Job {
 public:
  explicit ScanJob(uint32_t s) : s_(s) {}
  void run() override { g_self->runScan(s_); }

 private:
  uint32_t s_;
};

bool TuyaLock::submitAction(Lock& l, Act act, const char* job) {
  if (!ble::submit(new ActionJob(l.id, act, job))) return false;
  l.pending++;
  if (job && *job) events::emitEntity(entityId(l).c_str(), "busy", job);
  return true;
}

bool TuyaLock::discoverStart(String& err) {
  if (scanning_) return true;
  if (!ble::available()) { err = "BLE is not available"; return false; }
  uint32_t s = set_.scanS < 6 ? 6 : set_.scanS;
  if (!ble::submit(new ScanJob(s * 2))) { err = "busy: too many BLE jobs waiting"; return false; }
  scanning_ = true;
  return true;
}

void TuyaLock::loop() {
  if (nCloud_ && !cloudRunning_ && monoS() - cloudAt_ > CLOUD_KEEP_S) {
    Guard g;
    cloudWipe();
  }
  if (millis() - lastTick_ < 60000) return;
  lastTick_ = millis();
  Guard g;
  if (!set_.batteryH || ble::busy() || ble::queued()) return;
  uint32_t every = (uint32_t)set_.batteryH * 3600UL * 1000UL;
  for (auto& l : locks_) {
    if (!l.used || l.off || !l.key[0] || !l.dev[0] || l.pending || l.problem == P_WRONG_KEY) continue;
    bool due = l.lastBatteryMs == 0 ? millis() > 180000 : millis() - l.lastBatteryMs > every;
    if (!due) continue;
    l.lastBatteryMs = millis();
    submitAction(l, A_REFRESH, "");
    return;
  }
}

void TuyaLock::emitValue(const char* lockId, Value v) {
  Guard g;
  Lock* l = byId(lockId);
  if (!l || l->value == v) return;
  l->value = v;
  events::emitEntity(entityId(*l).c_str(), "state");
}

// Scans for Tuya advertisements; returns true when the lock with `wantUuid` (or at `knownAddr`) was heard.
static bool bleScan(TuyaLock* self, uint32_t seconds, const char* wantUuid, const char* knownAddr, Found* hit,
                    size_t* heard, size_t* tuyaHeard = nullptr) {
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  scan->setInterval(45);
  scan->setWindow(30);
  NimBLEScanResults res = nb::scanFor(scan, seconds);
  Found tmp[MAX_FOUND];
  size_t nt = 0;
  bool got = false;
  if (heard) *heard = (size_t)res.getCount();
  // (1.5.8) a lock looked for: every device heard is described, and when the lock is not among them they go to the
  // debug log, strongest first - standing by the lock, it is the one at the top, whatever it advertises
  struct Heard { int rssi; uint8_t type; char addr[18]; char desc[160]; };
  const size_t MAX_HEARD = 40;
  Heard* all = wantUuid ? (Heard*)malloc(sizeof(Heard) * MAX_HEARD) : nullptr;
  size_t nAll = 0;
  for (int i = 0; i < (int)res.getCount(); i++) {
    auto&& dev = res.getDevice(i);
    auto& d = nb::deref(dev);
    const uint8_t* p = nullptr;
    size_t n = 0;
    nb::payload(d, &p, &n, 0);
    Adv a = readAdvPayload(p, n);
    std::string ad = d.getAddress().toString();
    if (all && nAll < MAX_HEARD) {
      Heard& h = all[nAll++];
      h.rssi = d.getRSSI();
      h.type = d.getAddress().getType();
      copyStr(h.addr, sizeof h.addr, ad.c_str());
      describeAdv(p, n, h.desc, sizeof h.desc);
    }
    bool byAddr = knownAddr && knownAddr[0] && strcasecmp(ad.c_str(), knownAddr) == 0;
    if (!a.tuya && !byAddr) continue;
    Found f;
    memset(&f, 0, sizeof f);
    copyStr(f.uuid, sizeof f.uuid, a.uuid);
    f.rssi = d.getRSSI();
    copyStr(f.addr, sizeof f.addr, ad.c_str());
    f.addrType = d.getAddress().getType();
    f.proto = a.proto;
    f.bound = a.bound;
    f.secV2On = a.secV2On;
    if (wantUuid && !got && ((a.uuid[0] && strcmp(a.uuid, wantUuid) == 0) || byAddr)) {
      got = true;
      if (hit) *hit = f;
    }
    if ((a.tuya || byAddr) && nt < MAX_FOUND) tmp[nt++] = f;
  }
  if (tuyaHeard) *tuyaHeard = nt;
  if (all && !got) {
    LOGD(MOD_ID, "the lock (uuid %s%s%s) was not among the %u device(s) heard; all of them, strongest first:",
         wantUuid, knownAddr && knownAddr[0] ? ", address " : ", no address known", knownAddr ? knownAddr : "",
         (unsigned)nAll);
    for (size_t k = 0; k < nAll; k++) {
      size_t best = k;
      for (size_t j = k + 1; j < nAll; j++)
        if (all[j].rssi > all[best].rssi) best = j;
      if (best != k) { Heard t = all[k]; all[k] = all[best]; all[best] = t; }
      LOGD(MOD_ID, "  %d dBm %s (%s) %s", all[k].rssi, all[k].addr, all[k].type ? "random" : "public", all[k].desc);
    }
  }
  free(all);
  scan->clearResults();
  self->scanDone(tmp, nt);
  return got;
}

void TuyaLock::scanDone(const Found* f, size_t n) {
  Guard g;
  for (size_t i = 0; i < n; i++) {
    Lock* l = f[i].uuid[0] ? byUuid(f[i].uuid) : nullptr;
    for (auto& x : locks_)   // (1.5.7) or by the address the cloud gave
      if (!l && x.used && x.addr[0] && strcasecmp(x.addr, f[i].addr) == 0) l = &x;
    if (l && !l->off) {   // (1.3.0) one switched off: nothing of it is kept up to date
      copyStr(l->addr, sizeof l->addr, f[i].addr);
      l->addrType = f[i].addrType;
      l->rssi = f[i].rssi;
      if (f[i].proto) l->proto = f[i].proto;
      l->secV2On = f[i].secV2On;
      l->v2Seen = true;
    }
    size_t k = 0;
    while (k < nFound_ && strcmp(found_[k].addr, f[i].addr) != 0) k++;
    if (k == nFound_) {
      if (nFound_ >= MAX_FOUND) continue;
      nFound_++;
    }
    found_[k] = f[i];
  }
}

void TuyaLock::runScan(uint32_t seconds) {
  {
    Guard g;
    nFound_ = 0;
  }
  LOGI(MOD_ID, "scanning %lu s for Tuya devices...", (unsigned long)seconds);
  bleScan(this, seconds, nullptr, nullptr, nullptr, nullptr);
  Guard g;
  scanning_ = false;
  scanAt_ = nowUnix();
  LOGI(MOD_ID, "scan done: %u Tuya device(s) nearby", (unsigned)nFound_);
}

struct LockCopy {
  char name[41];
  char uuid[33], dev[33], key[33];
  char addr[18], known[18];
  uint8_t addrType, knownType, proto, preset;
  Mapping map;
  uint8_t scanS, connS;
  uint8_t u71;            // (1.5.8) what DP 71 carries, and the lock's cloud check (wiped after the job)
  bool haveCheck, secV2On, v2Seen;
  bool mapKnown;          // (1.6.2) the datapoints to send are known: no status request needed before a command
  uint8_t check[19];
  char sec[17];
};

// One job's connection: writes requests, waits for their answers, answers the lock, gathers its reports.
struct Talk {
  NimBLERemoteCharacteristic* w;
  bool resp;
  Session s;
  uint8_t ids[24];
  size_t nIds;
  int state;        // 1 locked, 0 unlocked, -1 not said
  int battery;
  Dp heard[12];
  size_t nHeard;
  const Mapping* map;
  const char* lockId;
  bool bad;         // a message that did not open (a wrong key)
  // (the BLE task's stack is 8 KB: the buffers of a connection live here, on the heap)
  Packets out, reply;
  Got got, ans, ans2;

  bool write(const Packets& p) {
    for (size_t i = 0; i < p.n; i++)
      if (!w->writeValue(p.pk[i], p.len[i], resp)) return false;
    return true;
  }
  void note(const Got& g) {
    for (int i = 0; i < g.nDps; i++) {
      const Dp& d = g.dps[i];
      bool seen = false;
      for (size_t k = 0; k < nIds; k++) seen |= ids[k] == d.id;
      if (!seen && nIds < sizeof ids) ids[nIds++] = d.id;
      size_t k = 0;
      while (k < nHeard && heard[k].id != d.id) k++;
      if (k < sizeof heard / sizeof heard[0]) {
        heard[k] = d;
        if (k == nHeard) nHeard++;
      }
      int st = stateFrom(*map, d);
      if (st >= 0) {
        state = st;
        g_self->emitValue(lockId, st ? V_LOCKED : V_UNLOCKED);
      }
      // (1.6.1) the highest of the job: a lock reports its battery a few times after an action, and one of them while
      // the motor runs reads low (a real lock: 100, 68, 100 within three seconds)
      int b = batteryFrom(*map, d);
      if (b >= 0 && b > battery) battery = b;
    }
  }
  // Writes `p` (when given) and waits up to `ms` for the answer to `seq` (0: just gathers reports for `ms`).
  bool exchange(const Packets* p, uint32_t seq, uint32_t ms, Got* ans) {
    if (p && !write(*p)) return false;
    uint32_t until = (uint32_t)millis() + ms;
    Notif n;
    while ((int32_t)(until - (uint32_t)millis()) > 0) {
      if (xQueueReceive(g_ntf, &n, pdMS_TO_TICKS(until - (uint32_t)millis())) != pdTRUE) break;
      got = s.feed(n.data, n.len, localNow(), &reply);
      const Got& g = got;
      if (reply.n) write(reply);
      if (g.kind == Got::BAD) bad = true;
      if (g.kind == Got::REPORT) note(g);
      if (g.kind == Got::ANSWER && seq && g.respTo == seq) {
        if (ans) *ans = g;
        return true;
      }
    }
    return seq == 0;
  }
};

void TuyaLock::runAction(const char* lockId, Act act, const char* job) {
  LockCopy lc;
  memset(&lc, 0, sizeof lc);
  {
    Guard g;
    Lock* l = byId(lockId);
    if (!l) {
      if (*job) jobs::finish(job, false, "the lock was deleted");
      return;
    }
    if (l->off) {   // (1.3.0) switched off while the job waited: no connect
      if (l->pending) l->pending--;
      if (*job) jobs::finish(job, false, "the lock is switched off");
      return;
    }
    copyStr(lc.name, sizeof lc.name, l->name);
    copyStr(lc.uuid, sizeof lc.uuid, l->uuid);
    copyStr(lc.dev, sizeof lc.dev, l->dev);
    copyStr(lc.key, sizeof lc.key, l->key);
    copyStr(lc.addr, sizeof lc.addr, l->addr);
    copyStr(lc.known, sizeof lc.known, l->addr);
    lc.addrType = lc.knownType = l->addrType;
    if (lc.addrType == ADDR_UNTYPED) lc.addr[0] = 0;   // (1.5.7) from the cloud: scan for it by the address first
    lc.proto = l->proto;
    lc.preset = l->preset;
    lc.map = mapping(*l);
    lc.mapKnown = l->preset != P_AUTO || l->decided != 0;
    lc.u71 = l->u71;
    lc.haveCheck = l->haveCheck;
    lc.secV2On = l->secV2On;
    lc.v2Seen = l->v2Seen;
    if (l->haveCheck) memcpy(lc.check, l->check, sizeof lc.check);
    copyStr(lc.sec, sizeof lc.sec, l->sec);
    lc.scanS = set_.scanS;
    lc.connS = set_.connS;
  }
  if (*job) jobs::started(job);
  const uint32_t t0 = (uint32_t)millis();
  bool ok = false, reached = false;
  String msg;
  Problem problem = P_NONE;
  int rssi = 0;
  uint8_t decided = 0;
  bool listenAfter = false;   // (1.6.2) the result is published as soon as the lock confirms; its reports follow
  Talk* t = new Talk;
  memset((void*)t, 0, sizeof *t);
  t->state = -1;
  t->battery = -1;
  t->lockId = lockId;
  NimBLEClient* cl = nullptr;
  char version[48] = {0}, heard[64] = {0};

  do {
    for (int attempt = 0; attempt < 2 && !cl; attempt++) {
      if (!lc.addr[0]) {
        Found f;
        size_t heardN = 0, tuyaN = 0;
        if (!bleScan(this, lc.scanS, lc.uuid, lc.known, &f, &heardN, &tuyaN)) {
          // (1.5.7) what the scan did hear says which way to look: no Tuya device at all is range or sleep
          msg = String("lock not found (heard ") + String((unsigned)heardN) + " Bluetooth devices, " +
                (tuyaN ? String((unsigned)tuyaN) + " of them Tuya, not this one: right uuid? Import it again (it brings "
                                                    "the lock's Bluetooth address), or pick it in Scan"
                       : String("none of them Tuya: in range (5-10 m)? awake - touch the lock, then try again")) +
                (lc.known[0] ? String("; looked for ") + lc.known
                             : String("; no Bluetooth address known for it - Import it again, or set it in Edit")) +
                "; every device heard is in the debug log)";
          logFound();
          problem = P_NOT_FOUND;
          break;
        }
        copyStr(lc.addr, sizeof lc.addr, f.addr);
        lc.addrType = f.addrType;
        if (f.proto) lc.proto = f.proto;
        lc.secV2On = f.secV2On;
        lc.v2Seen = true;
        rssi = f.rssi;
      }
      NimBLEClient* c = NimBLEDevice::createClient();
      nb::connectTimeout(c, lc.connS);
      NimBLEAddress addr(std::string(lc.addr), lc.addrType);
      if (!c->connect(addr)) {
        NimBLEDevice::deleteClient(c);
        msg = "could not connect (out of range, asleep, or the Smart Life app is connected)";
        problem = P_CONNECT;
        lc.addr[0] = 0;
        continue;
      }
      cl = c;
      reached = true;
      problem = P_NONE;
      if (!rssi) rssi = cl->getRssi();
    }
    if (!cl) break;

    NimBLERemoteCharacteristic *w = nullptr, *nt = nullptr;
    // (1.5.8) protocol 4: the FD50 service's own pair when the lock has both, else the classic one
    if (lc.proto >= 4) {
      NimBLERemoteService* s4 = cl->getService(NimBLEUUID((uint16_t)0xFD50));
      if (s4) {
        w = s4->getCharacteristic(NimBLEUUID(kChrWriteV4));
        nt = s4->getCharacteristic(NimBLEUUID(kChrNotifyV4));
        if (!w || !nt) w = nt = nullptr;
      }
      LOGD(MOD_ID, "%s: protocol 4, %s characteristics", lc.name, w ? "FD50" : "classic");
    }
    NimBLERemoteService* svc = (w && nt) ? nullptr : cl->getService(NimBLEUUID(kSvc));
    if (svc) {
      w = svc->getCharacteristic(NimBLEUUID(kChrWrite));
      nt = svc->getCharacteristic(NimBLEUUID(kChrNotify));
    }
    if (!w || !nt) {
      w = nt = nullptr;
      std::string sv;
      nb::findChars(cl, NimBLEUUID(kChrWrite), NimBLEUUID(kChrNotify), &w, &nt, &sv);
    }
    if (!w || !nt) { msg = "not a Tuya BLE device (its characteristics are missing)"; problem = P_PROTOCOL; break; }
    xQueueReset(g_ntf);
    if (!nt->subscribe(true, onNotify)) { msg = "could not subscribe to notifications"; problem = P_PROTOCOL; break; }
    t->w = w;
    t->resp = !w->canWriteNoResponse();
    t->map = &lc.map;
    // (1.5.9) Security V2 when the lock says it is on and its key is known (else the classic login: a lock that
    // only supports it keeps the classic one until the app provisions it). (1.6.4) With its key known and no
    // advertisement heard since the start (a known address connects without a scan; the flag is not kept over a
    // restart): V2 first - a V2 lock ignores the classic login and drops the connection before a second try
    bool useV2 = lc.sec[0] && (lc.secV2On || !lc.v2Seen);
    if (!t->s.begin(lc.uuid, lc.key, lc.dev, lc.proto ? lc.proto : 2, randomIv, useV2 ? lc.sec : nullptr)) {
      msg = "the uuid, device id or local_key can't be used";
      problem = P_WRONG_KEY;
      break;
    }
    Packets& p = t->out;
    uint32_t seq;
    Got& ans = t->ans;
    // 1. device info: the lock's random, the session key
    bool infoOk = t->s.info(&p, &seq) && t->exchange(&p, seq, ANSWER_MS, &ans) && t->s.haveSession();
    if (!infoOk && !t->bad && cl->isConnected()) {
      // (1.5.8) the second try: the request as the Tuya app sends it (marker 2, capacity 243), which TuyaOS lock
      // firmware answers when it ignores the first (ha_tuya_ble's "v2_app" profile, from app captures)
      LOGD(MOD_ID, "%s: no answer to device info (protocol %u, %s login), trying the app's request", lc.name,
           (unsigned)lc.proto, useV2 ? "Security V2" : "classic");
      infoOk = t->s.info(&p, &seq, true) && t->exchange(&p, seq, ANSWER_MS, &ans) && t->s.haveSession();
    }
    if (!infoOk && !t->bad && lc.sec[0] && cl->isConnected()) {
      // (1.5.9) a key known but the lock did not say V2 is on (no advertisement seen yet): the V2 login too.
      // (1.6.4) and the other way: V2 tried first on a lock not heard yet, the classic login after it
      useV2 = !useV2;
      LOGD(MOD_ID, "%s: no answer to the %s login, trying %s", lc.name, useV2 ? "classic" : "Security V2",
           useV2 ? "Security V2" : "the classic one");
      if (t->s.begin(lc.uuid, lc.key, lc.dev, lc.proto ? lc.proto : 2, randomIv, useV2 ? lc.sec : nullptr))
        infoOk = t->s.info(&p, &seq) && t->exchange(&p, seq, ANSWER_MS, &ans) && t->s.haveSession();
    }
    if (!infoOk) {
      msg = t->bad ? (useV2 ? "the lock answered, but not to these keys (WRONG local_key or Security V2 key?)"
                            : "the lock answered, but not to this local_key (WRONG local_key?)")
            : lc.secV2On && !lc.sec[0]
                ? "no answer: this lock has Tuya's Security V2 switched on - it needs its Security V2 key (sec_key) in Edit"
            : useV2 ? "no answer to the device info request (Security V2 login): is the Security V2 key right?"
                    : "no answer to the device info request";
      problem = t->bad ? P_WRONG_KEY : P_PROTOCOL;
      break;
    }
    const DeviceInfo& di = t->s.deviceInfo();
    snprintf(version, sizeof version, "device %u.%u, protocol %u.%u%s", di.devMajor, di.devMinor, di.protoMajor,
             di.protoMinor, useV2 ? ", Security V2" : "");
    // 2. pairing: uuid, the key's start and the device id prove who we are
    if (!t->s.pair(&p, &seq) || !t->exchange(&p, seq, ANSWER_MS, &ans)) {
      msg = t->bad ? "the lock rejected the keys (WRONG local_key?)" : "no answer to the pairing request";
      problem = t->bad ? P_WRONG_KEY : P_PROTOCOL;
      break;
    }
    if (ans.result != 0) {
      msg = String("the lock refused the pairing (") + ans.result + "): wrong device id or uuid, or it was unbound from Smart Life";
      problem = P_WRONG_KEY;
      break;
    }
    // 3. its status: the lock reports its datapoints (battery, state, ...). (1.6.2) Only for Check and Refresh, or
    // while an automatic lock's datapoints are not decided yet: a command goes straight after the pairing, as the
    // Tuya app sends it - the lock reports its state and battery after the action anyway (some 2 s saved)
    bool askStatus = act == A_CHECK || act == A_REFRESH || !lc.mapKnown;
    if (askStatus) {
      if (t->s.status(&p, &seq)) t->exchange(&p, seq, ANSWER_MS, &ans);
      t->exchange(nullptr, 0, REPORT_MS, nullptr);
    }
    if (askStatus && lc.preset == P_AUTO) {
      decided = decideAuto(t->ids, t->nIds);
      lc.map = presetMapping(decided);
      Guard g;
      Lock* l = byId(lockId);
      if (l) lc.map.batteryDp = l->custom.batteryDp;
    }
    dpsText(t->heard, t->nHeard, heard, sizeof heard);

    if (act == A_CHECK || act == A_REFRESH) {
      ok = true;
      msg = String("reachable, keys OK") + (t->battery >= 0 ? String(", battery ") + t->battery + " %" : String("")) +
            (heard[0] ? String("; reports ") + heard : String("; no datapoints reported")) +
            (lc.preset == P_AUTO ? String("; opens with ") + presetName(decided) : String(""));
      break;
    }
    // 4. the command
    auto send = [&](uint8_t dp, uint8_t type, int32_t v) -> bool {
      Dp d = makeDp(dp, type, v);
      if (type == DT_RAW) {
        // (1.5.8) DP 71's bytes: none, the timed or the stored check, or the old boolean (buildUnlock71)
        uint8_t b[19];
        int n = buildUnlock71(lc.u71, lc.check, lc.haveCheck, (uint32_t)time(nullptr), b);
        uint8_t mode = lc.u71 == U71_AUTO ? (uint8_t)(lc.haveCheck ? U71_TIME : U71_EMPTY) : lc.u71;
        if (n < 0) {
          msg = mode == U71_TIME && lc.haveCheck ? "the gateway's clock is not set yet (NTP): the timed check needs it"
                                                 : "DP 71 needs the lock's unlock check: import the lock again from the Tuya cloud";
          problem = P_REFUSED;
          secureZero(b, sizeof b);
          return false;
        }
        if (mode == U71_BOOL) d = makeDp(dp, DT_BOOL, 1);
        else { d.type = DT_RAW; d.len = (uint8_t)n; memcpy(d.val, b, n); }
        secureZero(b, sizeof b);
        LOGD(MOD_ID, "%s: DP %u as %s (%d bytes)", lc.name, (unsigned)dp, unlock71Name(mode), n);
      }
      Got& a = t->ans2;
      memset(&a, 0, sizeof a);
      bool built = t->s.setDps(&d, 1, &p, &seq);
      secureZero(d.val, sizeof d.val);
      if (!built || !t->exchange(&p, seq, ANSWER_MS, &a)) {
        msg = "no answer to the command";
        problem = P_PROTOCOL;
        return false;
      }
      if (a.result != 0) {
        msg = String("the lock refused the command (") + a.result + "): another datapoint may open it - see Check" +
              (type == DT_RAW ? ", or another \"DP 71 carries\" in Edit" : "");
        problem = P_REFUSED;
        return false;
      }
      return true;
    };
    if (act == A_LOCK) {
      if (!lc.map.lockDp) { msg = "this lock locks itself: it has no lock command"; problem = P_REFUSED; break; }
      if (!send(lc.map.lockDp, lc.map.lockType, lc.map.lockVal)) break;
      t->exchange(nullptr, 0, 2000, nullptr);
      ok = true;
      msg = "locked";
      if (t->state < 0) emitValue(lockId, V_LOCKED);
      break;
    }
    if (!send(lc.map.unlockDp, lc.map.unlockType, lc.map.unlockVal)) break;
    if (t->state < 0) emitValue(lockId, V_UNLOCKED);
    if (act == A_OPEN && lc.map.lockDp) {
      t->exchange(nullptr, 0, OPEN_HOLD_MS, nullptr);
      if (!send(lc.map.lockDp, lc.map.lockType, lc.map.lockVal)) { msg = "opened, but locking again failed: " + msg; break; }
      t->exchange(nullptr, 0, 1500, nullptr);
      if (t->state != 0) emitValue(lockId, V_LOCKED);
      ok = true;
      msg = "opened and locked again";
    } else {
      // (1.6.2) the lock said yes: the result goes out now (publish below); its reports after the action - the state,
      // the battery - are listened for afterwards, on the same connection
      ok = true;
      msg = lc.map.lockDp ? "unlocked" : "opened (it locks itself again)";
      listenAfter = true;
    }
  } while (false);

  secureZero(lc.key, sizeof lc.key);
  secureZero(lc.dev, sizeof lc.dev);
  secureZero(lc.check, sizeof lc.check);
  secureZero(lc.sec, sizeof lc.sec);

  // The result into the lock's record and out to whoever waits (the job, ZIGMon) - once. (1.6.2) `late`: only what
  // the lock reported after a result already published (its state, its battery).
  auto publish = [&](int battery, int state, bool late) {
    {
      Guard g;
      Lock* l = byId(lockId);
      if (!l) return;
      if (late) {
        if (battery >= 0) {
          int keep = batteryAccept(l->battery, battery, &l->batteryHeld);
          if (keep != battery) LOGI(MOD_ID, "%s: battery %d %% held back (was %d %%): taken when it reads so again", l->name, battery, l->battery);
          bool changed = l->battery != keep;
          l->battery = keep;
          l->lastBatteryMs = millis() ? millis() : 1;
          if (changed) saveBattery(*l);
        }
        if (state >= 0) l->value = state ? V_LOCKED : V_UNLOCKED;
        else if (!lc.map.lockDp) l->value = V_LOCKED;   // it has locked itself again by now
        if (heard[0]) copyStr(l->heard, sizeof l->heard, heard);
        events::emitEntity(entityId(*l).c_str(), "state");
        return;
      }
      if (l->pending) l->pending--;
      l->available = reached;
      bool save1 = false;
      if (reached && (strcmp(l->addr, lc.addr) != 0 || l->addrType != lc.addrType)) {
        copyStr(l->addr, sizeof l->addr, lc.addr);
        l->addrType = lc.addrType;
        save1 = true;
      }
      if (lc.proto && l->proto != lc.proto) { l->proto = lc.proto; save1 = true; }
      bool describedAgain = false;
      if (decided && l->preset == P_AUTO && l->decided != decided) {
        bool selfBefore = !mapping(*l).lockDp;
        l->decided = decided;
        save1 = true;
        describedAgain = selfBefore != !mapping(*l).lockDp;   // (1.6.1) its actions changed: ZIGMon describes it again
      }
      if (rssi) l->rssi = rssi;
      if (battery >= 0) {
        int keep = batteryAccept(l->battery, battery, &l->batteryHeld);
        if (keep != battery) LOGI(MOD_ID, "%s: battery %d %% held back (was %d %%): taken when it reads so again", l->name, battery, l->battery);
        bool changed = l->battery != keep;
        l->battery = keep;
        l->lastBatteryMs = millis() ? millis() : 1;
        if (changed) saveBattery(*l);
      }
      if (state >= 0) l->value = state ? V_LOCKED : V_UNLOCKED;
      else if (listenAfter && !lc.map.lockDp) l->value = V_UNLOCKED;   // (1.6.2) open now; locked again after (late)
      else if (ok && (act == A_LOCK || act == A_OPEN || (act == A_UNLOCK && !lc.map.lockDp))) l->value = V_LOCKED;
      // (1.10.5) Check and Refresh reached a lock that locks itself and says no state: locked - its bolt goes back by
      // itself a few seconds after it opens, so at rest it is locked (it was "unknown" until the next Open)
      else if (ok && (act == A_CHECK || act == A_REFRESH) && !lc.map.lockDp) l->value = V_LOCKED;
      else if (ok && act == A_UNLOCK) l->value = V_UNLOCKED;
      if (heard[0]) copyStr(l->heard, sizeof l->heard, heard);
      if (version[0]) copyStr(l->version, sizeof l->version, version);
      if (problem == P_WRONG_KEY || act == A_CHECK) l->problem = problem;
      else if (ok) l->problem = P_NONE;
      if (*job) {
        l->haveLast = true;
        l->lastAct = act;
        l->lastOk = ok;
        l->lastAt = nowUnix();
        l->lastProblem = problem;
        copyStr(l->lastMsg, sizeof l->lastMsg, msg.c_str());
      }
      if (save1) save();
      if (describedAgain) events::emitEntity(entityId(*l).c_str(), "described");
    }
    if (*job) jobs::finish(job, ok, msg.c_str());
    else {
      Guard g;
      Lock* l = byId(lockId);
      if (l) events::emitEntity(entityId(*l).c_str(), "state");
    }
  };
  auto took = [&]() {
    char b[24];
    snprintf(b, sizeof b, " (%.1f s)", ((uint32_t)millis() - t0) / 1000.0);
    return String(b);
  };

  bool published = false;
  if (listenAfter && cl && cl->isConnected()) {
    // (1.6.2) the lock confirmed: say so now, then listen for what it reports after the action
    msg += took();
    LOGI(MOD_ID, "%s %s: %s", lc.name, kActNames[act], msg.c_str());
    publish(t->battery, t->state, false);
    published = true;
    int batteryBefore = t->battery, stateBefore = t->state;
    t->exchange(nullptr, 0, 2000, nullptr);
    // (1.6.1) a lock that locks itself reports its battery only after an action, some 4 s after it: listen for it
    // (up to BATTERY_WAIT_MS more), then a moment for the readings after it - the highest is kept (note())
    if (!lc.map.lockDp && lc.map.batteryDp && t->battery < 0) {
      uint32_t until = (uint32_t)millis() + BATTERY_WAIT_MS;
      while (t->battery < 0 && (int32_t)(until - (uint32_t)millis()) > 0 && cl->isConnected()) t->exchange(nullptr, 0, 250, nullptr);
      if (t->battery >= 0) t->exchange(nullptr, 0, 700, nullptr);
    }
    dpsText(t->heard, t->nHeard, heard, sizeof heard);
    if (t->battery != batteryBefore || t->state != stateBefore || heard[0] || !lc.map.lockDp) publish(t->battery, t->state, true);
    if (t->battery >= 0) LOGD(MOD_ID, "%s: battery %d %% after the action%s", lc.name, t->battery, took().c_str());
  }
  if (cl) {
    if (cl->isConnected()) cl->disconnect();
    NimBLEDevice::deleteClient(cl);
  }
  int battery = t->battery, state = t->state;
  t->s.end();
  secureZero(t, sizeof *t);
  delete t;
  if (!published) {
    msg += took();
    LOGI(MOD_ID, "%s %s: %s", lc.name, kActNames[act], msg.c_str());
    publish(battery, state, false);
  }
}

// ---- (1.4.1) imports: the Tuya cloud project, a key file ------------------------------------------------

struct CloudReq {
  char region[8];
  char id[72];
  char secret[72];
};

static void cloudTask(void* arg) {
  CloudReq* r = (CloudReq*)arg;
  CloudDevice* got = (CloudDevice*)bigAlloc(sizeof(CloudDevice) * CLOUD_MAX);
  String err;
  int n = -1;
  if (got) n = tuyalock::cloudFetch(r->region, r->id, r->secret, got, CLOUD_MAX, err);
  else err = "out of memory";
  secureZero(r, sizeof *r);
  free(r);
  g_self->cloudFinished(got, n, err);   // takes got
}

bool TuyaLock::cloudStart(const char* region, const char* id, const char* secret, String& err) {
#if GW_TUYALOCK_CLOUD
  Guard g;
  if (cloudRunning_) { err = "an import is already running"; return false; }
  if (!cloudHost(region)) { err = "data centre: eu, we, us, ue, in, cn or sg"; return false; }
  if (!validAccessId(id)) { err = "Access ID: 10 to 64 letters and digits (cloud project > Overview)"; return false; }
  if (!validAccessSecret(secret)) { err = "Access Secret: 16 to 64 letters and digits (cloud project > Overview)"; return false; }
  uint32_t now = monoS();
  size_t recent = 0, oldest = 0;
  for (size_t i = 0; i < CLOUD_TRIES; i++) {
    if (cloudTries_[i] && now - cloudTries_[i] < CLOUD_WINDOW_S) recent++;
    if (cloudTries_[i] < cloudTries_[oldest]) oldest = i;
  }
  if (recent >= CLOUD_TRIES) {
    uint32_t left = CLOUD_WINDOW_S - (now - cloudTries_[oldest]);
    err = String("too many tries: wait ") + (left / 60 + 1) + " min";
    return false;
  }
  cloudTries_[oldest] = now;
  CloudReq* r = (CloudReq*)calloc(1, sizeof(CloudReq));
  if (!r) { err = "out of memory"; return false; }
  copyStr(r->region, sizeof r->region, region);
  copyStr(r->id, sizeof r->id, id);
  copyStr(r->secret, sizeof r->secret, secret);
  cloudWipe();
  cloudRunning_ = true;
  if (!worker::submit(cloudTask, r)) {
    secureZero(r, sizeof *r);
    free(r);
    cloudRunning_ = false;
    err = "could not start the import";
    return false;
  }
  LOGI(MOD_ID, "cloud import started (data centre %s)", region);   // never the ID or the secret
  return true;
#else
  err = "this firmware was built without the cloud import";
  return false;
#endif
}

void TuyaLock::cloudFinished(CloudDevice* got, int n, const String& err) {
  Guard g;
  cloudRunning_ = false;
  cloudWipe();
  cloudAt_ = monoS();
  cloudFrom_ = "cloud";
  if (n < 0 || !got) {
    if (got) { secureZero(got, sizeof(CloudDevice) * CLOUD_MAX); bigFree(got); }
    nCloud_ = -1;
    cloudErr_ = err.length() ? err : String("the import failed");
    return;
  }
  cloud_ = got;
  nCloud_ = n;
  cloudGen_++;
  int locks = 0;
  for (int i = 0; i < n; i++) locks += cloud_[i].lock;
  LOGI(MOD_ID, "cloud import: %d device(s), %d lock(s); keys kept in RAM %lu s", n, locks, (unsigned long)CLOUD_KEEP_S);
}

int TuyaLock::cloudTake(JsonArrayConst devs, String& err) {
  Guard g;
  CloudDevice* got = (CloudDevice*)bigAlloc(sizeof(CloudDevice) * CLOUD_MAX);
  if (!got) { err = "out of memory"; return -1; }
  int n = 0;
  for (JsonObjectConst o : devs) {
    if ((size_t)n >= CLOUD_MAX) break;
    if (cloudDevice(o["name"] | "", o["id"] | "", o["local_key"] | "", o["uuid"] | "", o["category"] | "", &got[n],
                    o["mac"] | "", o["ble_unlock_check"] | (const char*)nullptr)) {
      const char* sk = o["sec_key"] | "";
      if (validSecKey(sk)) copyStr(got[n].sec, sizeof got[n].sec, sk);
      n++;
    }
  }
  if (!n) {
    bigFree(got);
    err = "no device with an id in the file";
    return -1;
  }
  cloudWipe();
  cloud_ = got;
  nCloud_ = n;
  cloudGen_++;
  cloudAt_ = monoS();
  cloudFrom_ = "file";
  int secs = 0;
  for (int i = 0; i < n; i++) secs += got[i].sec[0] != 0;
  LOGI(MOD_ID, "key file: %d device(s), %d with a Security V2 key; keys kept in RAM %lu s", n, secs,
       (unsigned long)CLOUD_KEEP_S);
  return n;
}

void TuyaLock::cloudJson(JsonObject out) {
  Guard g;
  out["running"] = cloudRunning_;
  if (nCloud_ < 0) out["error"] = cloudErr_;
  out["from"] = cloudFrom_;
  out["age"] = cloudAt_ ? monoS() - cloudAt_ : 0;
  out["keep"] = CLOUD_KEEP_S;
  JsonArray r = out["results"].to<JsonArray>();
  // the locks first, then the rest
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < nCloud_ && cloud_; i++) {
      const CloudDevice& c = cloud_[i];
      if (c.lock != (pass == 0)) continue;
      JsonObject o = r.add<JsonObject>();
      char pk[24];
      snprintf(pk, sizeof pk, "%u.%d", (unsigned)cloudGen_, i);
      o["sn"] = pk;   // the pick key: never the device id (a secret, like the key)
      o["name"] = c.name;
      char m[16];
      o["key"] = maskSecret(c.key, m, sizeof m);
      o["uuid"] = c.uuid;
      o["category"] = c.category;
      o["lock"] = c.lock;
      o["has_key"] = c.key[0] && c.uuid[0];
      if (!c.key[0]) o["why"] = "no local_key";
      else if (!c.uuid[0]) o["why"] = "no uuid: scan for it, then add by hand";
      String sub = String(c.category[0] ? c.category : "?") + (c.lock ? " (lock)" : "") + " · " +
                   (c.uuid[0] ? c.uuid : "no uuid") + (c.mac[0] ? String(" · ") + c.mac : String("")) + " · key " + m +
                   (c.lock ? (c.check[0] ? " · unlock check" : " · no unlock check") : "") +
                   (c.lock ? (c.sec[0] ? " · Security V2 key" : " · no Security V2 key") : "");   // (1.6.1)
      if (c.mac[0]) o["mac"] = c.mac;
      o["sub"] = sub;
      Lock* l = c.uuid[0] ? byUuid(c.uuid) : nullptr;
      for (auto& x : locks_)
        if (!l && x.used && strcmp(x.dev, c.id) == 0) l = &x;
      o["known"] = l != nullptr;
      if (l) o["known_as"] = l->name;
      const Found* f = c.uuid[0] ? foundUuid(c.uuid) : nullptr;
      if (!f) f = foundAddr(c.mac);
      o["in_range"] = f != nullptr;
      if (f) o["rssi"] = f->rssi;
    }
  }
}

int TuyaLock::cloudImport(const char* const* ids, size_t n, String& err) {
  Guard g;
  if (nCloud_ <= 0 || !cloud_) { err = "nothing fetched (or it expired): fetch again"; return -1; }
  bool any = false;
  for (size_t k = 0; k < n && !any; k++) any = ids[k] && (unsigned)atoi(ids[k]) == cloudGen_;
  if (!any) { err = "the list changed (a newer fetch): choose again"; return -1; }
  int added = 0;
  for (int i = 0; i < nCloud_; i++) {
    CloudDevice& c = cloud_[i];
    char pk[24];
    snprintf(pk, sizeof pk, "%u.%d", (unsigned)cloudGen_, i);
    bool want = false;
    for (size_t k = 0; !want && k < n; k++) want = ids[k] && strcmp(ids[k], pk) == 0;
    if (!want) continue;
    if (!c.key[0] || !c.uuid[0]) {
      if (!err.length()) err = String(c.name) + ": " + (c.key[0] ? "no uuid (scan for it)" : "no local_key");
      continue;
    }
    Lock* l = byUuid(c.uuid);
    for (auto& x : locks_)
      if (!l && x.used && strcmp(x.dev, c.id) == 0) l = &x;
    JsonDocument d(jsonAlloc());
    d["name"] = l ? l->name : c.name;
    d["uuid"] = c.uuid;
    d["local_key"] = c.key;
    d["device_id"] = c.id;
    if (c.mac[0]) d["mac"] = c.mac;
    if (c.check[0]) d["unlock_check"] = c.check;   // (1.5.8) sealed in NVS like the key
    if (c.sec[0]) d["sec_key"] = c.sec;             // (1.5.9) the Security V2 key, the same
    String id, e;
    bool ok = itemSave(l ? l->id : nullptr, d.as<JsonObjectConst>(), id, e);
    d.clear();
    if (ok) added++;
    else if (!err.length()) err = String(c.name) + ": " + e;
  }
  if (added) cloudWipe();   // the ones we keep are in NVS now
  return added;
}

bool TuyaLock::cliCommand(Print& p, int argc, char** argv) {
  const char* sub = argv[1];
  if (strcmp(sub, "list") == 0) {
    size_t n = 0;
    for (auto& l : locks_) {
      if (!l.used) continue;
      n++;
      char bat[12], m[16];
      if (l.battery >= 0) snprintf(bat, sizeof bat, "%d%%", l.battery);
      else copyStr(bat, sizeof bat, "?");
      p.printf("  %-16s %-22s uuid %-20s key %-10s %s battery %-4s %s\n", l.id, l.name, l.uuid,
               l.key[0] ? maskSecret(l.key, m, sizeof m) : "not set", presetName(l.preset), bat,
               l.off ? "OFF" : l.value == V_LOCKED ? "locked" : l.value == V_UNLOCKED ? "unlocked" : "");
      if (l.heard[0]) p.printf("  %-16s reports: %s%s%s\n", "", l.heard, l.version[0] ? "; " : "", l.version);
      if (l.haveLast)
        p.printf("  %-16s last: %s %s - %s\n", "", kActNames[l.lastAct], l.lastOk ? "ok" : "FAILED", l.lastMsg);
    }
    if (!n) p.println("  no locks yet: tuyalock add <name> <uuid> <device_id> <local_key>");
    return true;
  }
  if (strcmp(sub, "add") == 0) {
    if (argc != 6) { p.println("usage: tuyalock add <name> <uuid> <device_id> <local_key>"); return true; }
    JsonDocument d(jsonAlloc());
    d["name"] = argv[2];
    d["uuid"] = argv[3];
    d["device_id"] = argv[4];
    d["local_key"] = argv[5];
    String id, err;
    bool ok = itemSave(nullptr, d.as<JsonObjectConst>(), id, err);
    secureZero(argv[4], strlen(argv[4]));
    secureZero(argv[5], strlen(argv[5]));
    d.clear();
    if (ok) p.printf("added: %s (entity tuyalock.%s); checking it now\n", id.c_str(), id.c_str());
    else p.println(err);
    return true;
  }
  if (strcmp(sub, "item") == 0) {   // (1.3.0) tuyalock item <id> on|off
    bool on = argc == 4 && strcmp(argv[3], "on") == 0, off = argc == 4 && strcmp(argv[3], "off") == 0;
    if (!on && !off) { p.println("usage: tuyalock item <id> on|off"); return true; }
    Lock* l = byId(argv[2]);
    if (!l) { p.println("no such lock (tuyalock list)"); return true; }
    bool changed = setOn(*l, on);
    p.printf("%s is %s%s\n", l->id, on ? "on" : "off (not reached, not described to ZIGMon)", changed ? "" : " (it was already)");
    return true;
  }
  if (strcmp(sub, "del") == 0) {
    if (argc != 3) { p.println("usage: tuyalock del <id>"); return true; }
    String err;
    if (itemDelete(argv[2], err)) p.println("deleted");
    else p.println(err);
    return true;
  }
  if (strcmp(sub, "scan") == 0) {
    String err;
    if (!discoverStart(err)) p.println(err);
    else p.println("scanning; the results follow in the log (and on the web UI)");
    return true;
  }
  if (strcmp(sub, "check") == 0) {
    if (argc != 3) { p.println("usage: tuyalock check <id>"); return true; }
    Lock* l = byId(argv[2]);
    if (!l) { p.println("no such lock (tuyalock list)"); return true; }
    String job;
    if (!startCheck(*l, &job)) p.println("not possible now (no keys, no BLE, or busy)");
    else p.printf("checking (job %s); the result follows in the log\n", job.c_str());
    return true;
  }
  if (strcmp(sub, "do") == 0) {
    if (argc != 4) { p.println("usage: tuyalock do <id> open|unlock|lock|battery"); return true; }
    String eid = String(MOD_ID) + "." + argv[2];
    CommandResult r = command(eid.c_str(), argv[3], JsonObjectConst());
    if (r.status == 202) p.printf("queued as job %s; the result follows in the log\n", r.job.c_str());
    else p.printf("refused (%d): %s\n", r.status, r.error.c_str());
    return true;
  }
  return false;
}

}  // namespace

Module* tuyalockModule() {
  return bigStatic<TuyaLock>();
}

}  // namespace gw

#endif  // GW_WITH_BLEGATT
