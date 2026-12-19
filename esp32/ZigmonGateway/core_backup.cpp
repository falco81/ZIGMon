// ZIGMon ESP32 Gateway - the configuration backup and restore (see core_backup.h).
#include "core_backup.h"

#include <vector>

#include "backup_logic.h"
#include "core_board.h"
#include "core_config.h"
#include "core_crypto.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_registry.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"
#include "led_logic.h"
#include "nvs.h"

namespace gw {
namespace backup {

namespace {

struct Ent {
  char ns[16];
  char key[16];
  uint8_t type;            // backup::Type
  std::vector<uint8_t> v;  // the value: little-endian integers, a string's bytes, a blob
};

int typeOfNvs(nvs_type_t t) {
  switch (t) {
    case NVS_TYPE_U8: return T_U8;
    case NVS_TYPE_I8: return T_I8;
    case NVS_TYPE_U16: return T_U16;
    case NVS_TYPE_I16: return T_I16;
    case NVS_TYPE_U32: return T_U32;
    case NVS_TYPE_I32: return T_I32;
    case NVS_TYPE_U64: return T_U64;
    case NVS_TYPE_I64: return T_I64;
    case NVS_TYPE_STR: return T_STR;
    case NVS_TYPE_BLOB: return T_BLOB;
    default: return -1;
  }
}

size_t intWidth(uint8_t t) {
  switch (t) {
    case T_U8: case T_I8: return 1;
    case T_U16: case T_I16: return 2;
    case T_U32: case T_I32: return 4;
    case T_U64: case T_I64: return 8;
    default: return 0;
  }
}

bool readValue(nvs_handle_t h, const char* key, uint8_t t, std::vector<uint8_t>& out) {
  size_t w = intWidth(t);
  if (w) {
    uint8_t b[8] = {0};
    esp_err_t e = ESP_FAIL;
    switch (t) {
      case T_U8: e = nvs_get_u8(h, key, (uint8_t*)b); break;
      case T_I8: e = nvs_get_i8(h, key, (int8_t*)b); break;
      case T_U16: e = nvs_get_u16(h, key, (uint16_t*)b); break;
      case T_I16: e = nvs_get_i16(h, key, (int16_t*)b); break;
      case T_U32: e = nvs_get_u32(h, key, (uint32_t*)b); break;
      case T_I32: e = nvs_get_i32(h, key, (int32_t*)b); break;
      case T_U64: e = nvs_get_u64(h, key, (uint64_t*)b); break;
      case T_I64: e = nvs_get_i64(h, key, (int64_t*)b); break;
    }
    if (e != ESP_OK) return false;
    out.assign(b, b + w);   // the ESP32 is little endian
    return true;
  }
  size_t len = 0;
  if (t == T_STR) {
    if (nvs_get_str(h, key, nullptr, &len) != ESP_OK || !len) return false;
    out.resize(len);
    if (nvs_get_str(h, key, (char*)out.data(), &len) != ESP_OK) return false;
    out.resize(len ? len - 1 : 0);   // without the NUL
    return true;
  }
  if (nvs_get_blob(h, key, nullptr, &len) != ESP_OK) return false;
  out.resize(len);
  return !len || nvs_get_blob(h, key, out.data(), &len) == ESP_OK;
}

// Every entry of the namespaces a backup includes (NVS is safe to read from any task).
void readAll(std::vector<Ent>& out) {
  nvs_iterator_t it = nullptr;
  esp_err_t e = nvs_entry_find(NVS_DEFAULT_PART_NAME, nullptr, NVS_TYPE_ANY, &it);
  char openNs[16] = "";
  nvs_handle_t h = 0;
  bool open = false;
  while (e == ESP_OK && it) {
    nvs_entry_info_t info;
    nvs_entry_info(it, &info);
    int t = typeOfNvs(info.type);
    if (t >= 0 && namespaceIncluded(info.namespace_name) && classify(info.namespace_name, info.key) != C_NEVER) {
      if (!open || strcmp(openNs, info.namespace_name) != 0) {
        if (open) nvs_close(h);
        open = nvs_open(info.namespace_name, NVS_READONLY, &h) == ESP_OK;
        copyStr(openNs, sizeof openNs, info.namespace_name);
      }
      Ent x;
      copyStr(x.ns, sizeof x.ns, info.namespace_name);
      copyStr(x.key, sizeof x.key, info.key);
      x.type = (uint8_t)t;
      if (open && readValue(h, info.key, x.type, x.v)) out.push_back(x);
    }
    e = nvs_entry_next(&it);
  }
  if (open) nvs_close(h);
  if (it) nvs_release_iterator(it);
}

// The value as JSON: a number, a string (u64/i64 as decimal text), a blob as Base64.
void valueOut(const Ent& x, JsonObject o) {
  o["k"] = x.key;
  o["t"] = typeName(x.type);
  uint64_t u = 0;
  for (size_t i = 0; i < x.v.size() && i < 8; i++) u |= (uint64_t)x.v[i] << (8 * i);
  char buf[24];
  switch (x.type) {
    case T_U8: case T_U16: case T_U32: o["v"] = (uint32_t)u; break;
    case T_I8: o["v"] = (int8_t)u; break;
    case T_I16: o["v"] = (int16_t)u; break;
    case T_I32: o["v"] = (int32_t)u; break;
    case T_U64: snprintf(buf, sizeof buf, "%llu", (unsigned long long)u); o["v"] = buf; break;
    case T_I64: snprintf(buf, sizeof buf, "%lld", (long long)(int64_t)u); o["v"] = buf; break;
    case T_STR: o["v"] = std::string(x.v.begin(), x.v.end()).c_str(); break;
    default: {
      String b64;
      b64.reserve(b64Len(x.v.size()) + 1);
      std::vector<char> t(b64Len(x.v.size()) + 1);
      b64Encode(x.v.data(), x.v.size(), t.data(), t.size());
      o["v"] = t.data();
    }
  }
}

bool valueIn(JsonVariantConst o, Ent* x) {
  int t = parseType(o["t"] | "");
  const char* k = o["k"] | "";
  if (t < 0 || !*k || strlen(k) > 15) return false;
  copyStr(x->key, sizeof x->key, k);
  x->type = (uint8_t)t;
  x->v.clear();
  size_t w = intWidth(x->type);
  JsonVariantConst v = o["v"];
  if (w) {
    uint64_t u;
    if (x->type == T_U64 || x->type == T_I64) {
      const char* s = v | "";
      if (!*s) return false;
      u = x->type == T_U64 ? (uint64_t)strtoull(s, nullptr, 10) : (uint64_t)strtoll(s, nullptr, 10);
    } else {
      if (!v.is<long long>()) return false;
      u = (uint64_t)v.as<long long>();
    }
    for (size_t i = 0; i < w; i++) x->v.push_back((uint8_t)(u >> (8 * i)));
    return true;
  }
  const char* s = v | (const char*)nullptr;
  if (!s) return false;
  if (x->type == T_STR) {
    x->v.assign(s, s + strlen(s));
    return true;
  }
  size_t n = strlen(s), got = 0;
  x->v.resize(n / 4 * 3 + 3);
  if (!b64Decode(s, n, x->v.data(), x->v.size(), &got)) return false;
  x->v.resize(got);
  return true;
}

bool writeValue(nvs_handle_t h, const Ent& x) {
  uint64_t u = 0;
  for (size_t i = 0; i < x.v.size() && i < 8; i++) u |= (uint64_t)x.v[i] << (8 * i);
  switch (x.type) {
    case T_U8: return nvs_set_u8(h, x.key, (uint8_t)u) == ESP_OK;
    case T_I8: return nvs_set_i8(h, x.key, (int8_t)u) == ESP_OK;
    case T_U16: return nvs_set_u16(h, x.key, (uint16_t)u) == ESP_OK;
    case T_I16: return nvs_set_i16(h, x.key, (int16_t)u) == ESP_OK;
    case T_U32: return nvs_set_u32(h, x.key, (uint32_t)u) == ESP_OK;
    case T_I32: return nvs_set_i32(h, x.key, (int32_t)u) == ESP_OK;
    case T_U64: return nvs_set_u64(h, x.key, u) == ESP_OK;
    case T_I64: return nvs_set_i64(h, x.key, (int64_t)u) == ESP_OK;
    case T_STR: return nvs_set_str(h, x.key, std::string(x.v.begin(), x.v.end()).c_str()) == ESP_OK;
    default: return nvs_set_blob(h, x.key, x.v.data(), x.v.size()) == ESP_OK;
  }
}

// The module a namespace belongs to ("m_ir" -> ir), or nullptr.
Module* moduleOf(const char* ns) {
  if (strncmp(ns, "m_", 2) != 0) return nullptr;
  return registry::find(ns + 2);
}

const char* titleOf(const char* ns) {
  const char* t = sectionTitle(ns);
  if (t) return t;
  Module* m = moduleOf(ns);
  return m ? m->name() : ns;
}

// The pins a module's settings use: number fields of -1/0..48, and each item's "pin" (the schema says
// which fields are pins). Under the gateway lock.
void modulePins(Module* m, JsonArray out) {
  JsonDocument sd(jsonAlloc()), vd(jsonAlloc());
  registry::schemaOf(m, sd.to<JsonObject>());
  registry::settingsOf(m, vd.to<JsonObject>());
  auto isPin = [](JsonVariantConst f) {
    return !strcmp(f["type"] | "", "number") && (f["max"] | 0) == 48 && ((f["min"] | 1) == -1 || (f["min"] | 1) == 0);
  };
  for (JsonVariantConst f : sd["settings"].as<JsonArrayConst>()) {
    const char* key = f["key"] | "";
    if (isPin(f)) {
      int p = vd[key] | -1;
      if (p >= 0) {
        JsonObject o = out.add<JsonObject>();
        o["pin"] = p;
        o["role"] = f["label"] | key;
      }
    } else if (!strcmp(f["type"] | "", "objects")) {
      for (JsonVariantConst itf : f["item_fields"].as<JsonArrayConst>()) {
        if (!isPin(itf)) continue;
        const char* ik = itf["key"] | "";
        for (JsonVariantConst item : vd[key].as<JsonArrayConst>()) {
          int p = item[ik] | -1;
          if (p < 0) continue;
          JsonObject o = out.add<JsonObject>();
          o["pin"] = p;
          o["role"] = item["name"] | (item["id"] | ik);
        }
      }
    }
  }
}

String aadOf(const char* id, uint32_t created) { return String("zgw-backup-1|") + id + "|" + created; }

// ---- the upload ---------------------------------------------------------------------------------------------
uint8_t* g_up = nullptr;
size_t g_upLen = 0;

// Parses the upload, opens the sealed part when pass is given. secrets: "none" | "locked" | "open" | "wrong".
bool load(JsonDocument& doc, const char* pass, std::vector<Ent>& sealed, const char** secrets, String& err) {
  sealed.clear();
  *secrets = "none";
  if (!g_up || !g_upLen) { err = "upload a backup first"; return false; }
  DeserializationError e = deserializeJson(doc, (const char*)g_up, g_upLen, DeserializationOption::NestingLimit(8));
  if (e) { err = String("not a backup: ") + e.c_str(); return false; }
  if ((doc["zgw_backup"] | 0) != 1) { err = "not a gateway backup (no \"zgw_backup\": 1)"; return false; }
  // (1.6.1) a plain export: its secrets as they are, no passphrase
  if (doc["secrets_plain"].is<JsonArrayConst>()) {
    for (JsonVariantConst v : doc["secrets_plain"].as<JsonArrayConst>()) {
      Ent x;
      copyStr(x.ns, sizeof x.ns, v["ns"] | "");
      if (valueIn(v, &x) && namespaceIncluded(x.ns) && classify(x.ns, x.key) == C_SECRET) sealed.push_back(x);
    }
    *secrets = "open";
    LOGW("backup", "a plain (unencrypted) export uploaded for a restore: %u secret(s)", (unsigned)sealed.size());
    return true;
  }
  JsonObjectConst s = doc["sealed"].as<JsonObjectConst>();
  if (s.isNull()) return true;
  *secrets = "locked";
  if (!pass || !*pass) return true;
  Envelope env;
  size_t n;
  const char* salt = s["salt"] | "";
  const char* iv = s["iv"] | "";
  const char* tag = s["tag"] | "";
  const char* data = s["data"] | "";
  env.rounds = s["rounds"] | 0u;
  if (!b64Decode(salt, strlen(salt), env.salt, SALT_LEN, &n) || n != SALT_LEN || !b64Decode(iv, strlen(iv), env.iv, IV_LEN, &n) ||
      n != IV_LEN || !b64Decode(tag, strlen(tag), env.tag, TAG_LEN, &n) || n != TAG_LEN) {
    err = "the sealed part is damaged";
    return false;
  }
  size_t dl = strlen(data);
  uint8_t* buf = (uint8_t*)bigAlloc(dl / 4 * 3 + 4);
  if (!buf) { err = "no memory"; return false; }
  size_t bl = 0;
  if (!b64Decode(data, dl, buf, dl / 4 * 3 + 3, &bl)) { bigFree(buf); err = "the sealed part is damaged"; return false; }
  String aad = aadOf(doc["gateway"]["id"] | "", doc["created"] | 0u);
  bool ok = open(pass, (const uint8_t*)aad.c_str(), aad.length(), buf, bl, env);
  if (!ok) {
    secureZero(buf, bl);
    bigFree(buf);
    *secrets = "wrong";
    return true;
  }
  JsonDocument sd(jsonAlloc());
  if (deserializeJson(sd, (const char*)buf, bl) || !sd.is<JsonArray>()) {
    secureZero(buf, bl);
    bigFree(buf);
    err = "the sealed part is damaged";
    return false;
  }
  for (JsonVariantConst v : sd.as<JsonArrayConst>()) {
    Ent x;
    copyStr(x.ns, sizeof x.ns, v["ns"] | "");
    if (valueIn(v, &x) && namespaceIncluded(x.ns)) sealed.push_back(x);
  }
  secureZero(buf, bl);
  bigFree(buf);
  *secrets = "open";
  return true;
}

const Ent* findEnt(const std::vector<Ent>& v, const char* ns, const char* key) {
  for (const Ent& x : v)
    if (!strcmp(x.ns, ns) && !strcmp(x.key, key)) return &x;
  return nullptr;
}

}  // namespace

void configHash(char out[65]) {
  std::vector<Ent> all;
  readAll(all);
  uint8_t acc[32] = {0};
  for (const Ent& x : all) {
    if (classify(x.ns, x.key) == C_STATE) continue;
    crypto::Sha256 h;
    h.begin();
    h.update(x.ns, strlen(x.ns) + 1);
    h.update(x.key, strlen(x.key) + 1);
    h.update(&x.type, 1);
    if (!x.v.empty()) h.update(x.v.data(), x.v.size());
    uint8_t d[32];
    h.finish(d);
    for (int i = 0; i < 32; i++) acc[i] ^= d[i];   // the order NVS lists them in does not matter
  }
  uint8_t fin[32];
  crypto::Sha256 h;
  h.begin();
  h.update("zgw-config-1", 12);
  h.update(acc, 32);
  h.finish(fin);
  toHex(fin, 32, out);
  for (Ent& x : all) secureZero(x.v.data(), x.v.size());
}

size_t entryCount(size_t* moduleEntries) {
  std::vector<Ent> all;
  readAll(all);
  size_t n = all.size();
  if (moduleEntries) {
    // a module's own settings (its switch alone, "enabled", is not one)
    *moduleEntries = 0;
    for (const Ent& x : all)
      if (!strncmp(x.ns, "m_", 2) && strcmp(x.key, "enabled") != 0) (*moduleEntries)++;
  }
  for (Ent& x : all) secureZero(x.v.data(), x.v.size());
  return n;
}

int exportJson(bool secrets, const char* pass, String& out, String& err, bool plain) {
  if (plain) secrets = true;
  if (secrets && !plain && !passphraseOk(pass)) { err = "passphrase: 8 to 64 characters (or ZIGMon's key)"; return 400; }
  JsonDocument doc(jsonAlloc());
  uint32_t created = nowUnix();
  doc["zgw_backup"] = FORMAT;
  JsonObject g = doc["gateway"].to<JsonObject>();
  {
    Guard lock;
    g["id"] = gatewayId();
    g["name"] = config::net().name;
    g["fw"] = GW_FW_VERSION;
    g["board"] = board::key();
    g["chip"] = chipModel();
  }
  doc["created"] = created;
  char hash[65];
  configHash(hash);
  doc["config_hash"] = hash;
  doc["secrets"] = secrets;
  std::vector<Ent> all;
  readAll(all);
  JsonArray secs = doc["sections"].to<JsonArray>();
  JsonDocument sealed(jsonAlloc());
  JsonArray sa = sealed.to<JsonArray>();
  size_t nSecret = 0;
  for (const Ent& x : all) {
    uint8_t c = classify(x.ns, x.key);
    if (c == C_SECRET) {
      nSecret++;
      if (!secrets) continue;
      JsonObject o = sa.add<JsonObject>();
      o["ns"] = x.ns;
      valueOut(x, o);
      continue;
    }
    JsonObject sec;
    for (JsonObject s : secs)
      if (!strcmp(s["id"] | "", x.ns)) { sec = s; break; }
    if (sec.isNull()) {
      sec = secs.add<JsonObject>();
      sec["id"] = x.ns;
      sec["title"] = titleOf(x.ns);
      Module* m = moduleOf(x.ns);
      if (m) {
        sec["module"] = m->id();
        Guard lock;
        modulePins(m, sec["pins"].to<JsonArray>());
      }
      sec["entries"].to<JsonArray>();
    }
    valueOut(x, sec["entries"].as<JsonArray>().add<JsonObject>());
  }
  doc["secret_entries"] = nSecret;
  if (plain) {
    // (1.6.1) the gateway's own secrets in words: its Wi-Fi networks with their passwords, its ZIGMon pairing key
    JsonArray gw = doc["readable"]["gateway"].to<JsonArray>();
    auto str = [&](const char* ns, const char* key) -> std::string {
      const Ent* e = nullptr;
      for (const Ent& x : all)
        if (!strcmp(x.ns, ns) && !strcmp(x.key, key)) e = &x;
      if (!e) return std::string();
      if (e->type == T_STR) return std::string(e->v.begin(), e->v.end());
      static const char* hx = "0123456789abcdef";
      std::string h;
      for (uint8_t b : e->v) { h += hx[b >> 4]; h += hx[b & 15]; }
      return h;
    };
    std::string ss = str("zgw", "w_ssid");
    if (!ss.empty()) {
      JsonObject w = gw.add<JsonObject>();
      w["item"] = "Wi-Fi";
      w["ssid"] = ss.c_str();
      w["password"] = str("zgw", "w_pass").c_str();
    }
    for (int i = 2; i <= 9; i++) {
      char ks[4], kp[4];
      snprintf(ks, sizeof ks, "s%d", i);
      snprintf(kp, sizeof kp, "p%d", i);
      std::string s2 = str("zgw_wifi", ks);
      if (s2.empty()) continue;
      JsonObject w = gw.add<JsonObject>();
      w["item"] = String("Wi-Fi network ") + i;
      w["ssid"] = s2.c_str();
      w["password"] = str("zgw_wifi", kp).c_str();
    }
    std::string zk = str("zgw", "z_key");
    if (!zk.empty()) {
      JsonObject z = gw.add<JsonObject>();
      z["item"] = "ZIGMon pairing";
      z["key"] = zk.c_str();
      z["zigmon"] = str("zgw", "z_name").c_str();
    }
    if (!gw.size()) doc["readable"].as<JsonObject>().remove("gateway");
  }
  for (Ent& x : all) secureZero(x.v.data(), x.v.size());
  if (plain) {
    // (1.6.1) not sealed: every secret as it is stored, and each module's secrets in words
    doc["plain"] = true;
    doc["warning"] = "This file holds the gateway's passwords and keys unencrypted. Anybody who has it can join its Wi-Fi, "
                     "pair with it and open its locks. Keep it safe; delete it when done.";
    doc["secrets_plain"] = sealed.as<JsonArray>();
    JsonObject rd = doc["readable"].is<JsonObject>() ? doc["readable"].as<JsonObject>() : doc["readable"].to<JsonObject>();
    Guard lock;
    for (size_t i = 0; i < registry::count(); i++) {
      Module* m = registry::at(i);
      JsonArray a = rd[m->id()].to<JsonArray>();
      m->secretsReadable(a);
      if (!a.size()) rd.remove(m->id());
    }
  } else if (secrets) {
    String plain;
    serializeJson(sealed, plain);
    std::vector<uint8_t> buf((const uint8_t*)plain.c_str(), (const uint8_t*)plain.c_str() + plain.length());
    for (unsigned i = 0; i < plain.length(); i++) plain.setCharAt(i, 0);
    Envelope env;
    String aad = aadOf(g["id"] | "", created);
    if (!seal(pass, (const uint8_t*)aad.c_str(), aad.length(), buf.data(), buf.size(), &env)) {
      err = "could not encrypt";
      return 500;
    }
    JsonObject s = doc["sealed"].to<JsonObject>();
    s["cipher"] = "aes-256-gcm";
    s["kdf"] = "pbkdf2-sha256";
    s["rounds"] = env.rounds;
    char b[64];
    b64Encode(env.salt, SALT_LEN, b, sizeof b);
    s["salt"] = b;
    b64Encode(env.iv, IV_LEN, b, sizeof b);
    s["iv"] = b;
    b64Encode(env.tag, TAG_LEN, b, sizeof b);
    s["tag"] = b;
    std::vector<char> t(b64Len(buf.size()) + 1);
    b64Encode(buf.data(), buf.size(), t.data(), t.size());
    s["data"] = t.data();
  }
  serializeJson(doc, out);
  LOGI("backup", "exported, %u bytes%s", (unsigned)out.length(), secrets ? ", secrets sealed" : ", without secrets");
  return 0;
}

size_t uploadCap() { return board::scaled(96 * 1024, 64 * 1024); }

int uploadChunk(uint32_t offset, const uint8_t* data, size_t n, uint32_t* total, String& err) {
  if (offset == 0) uploadClear();
  if (offset != g_upLen) { *total = (uint32_t)g_upLen; err = "wrong offset"; return 409; }
  if (g_upLen + n > uploadCap()) { err = String("a backup is at most ") + (unsigned)(uploadCap() / 1024) + " KB"; return 413; }
  uint8_t* p = (uint8_t*)bigRealloc(g_up, g_upLen + n + 1);
  if (!p) { err = "no memory"; return 503; }
  g_up = p;
  memcpy(g_up + g_upLen, data, n);
  g_upLen += n;
  g_up[g_upLen] = 0;
  *total = (uint32_t)g_upLen;
  return 0;
}

void uploadClear() {
  if (g_up) secureZero(g_up, g_upLen);
  bigFree(g_up);
  g_up = nullptr;
  g_upLen = 0;
}

int preview(const char* pass, JsonObject out, String& err) {
  JsonDocument doc(jsonAlloc());
  std::vector<Ent> sealed;
  const char* sec = "none";
  if (!load(doc, pass, sealed, &sec, err)) return 400;
  std::vector<Ent> cur;
  readAll(cur);
  JsonObjectConst gwi = doc["gateway"].as<JsonObjectConst>();
  JsonObject src = out["source"].to<JsonObject>();
  src["id"] = gwi["id"];
  src["name"] = gwi["name"];
  src["fw"] = gwi["fw"];
  src["board"] = gwi["board"];
  src["created"] = doc["created"];
  {
    Guard lock;
    out["same_gateway"] = strcmp(gwi["id"] | "", gatewayId()) == 0;
    out["board"] = board::key();
  }
  out["same_board"] = board::sameBoard(gwi["board"] | "", board::key());
  out["secrets"] = sec;
  out["secret_entries"] = doc["secret_entries"] | 0;
  if (doc["secrets_plain"].is<JsonArrayConst>()) out["plain"] = true;   // (1.6.1) an unencrypted export
  JsonArray so = out["sections"].to<JsonArray>();
  uint8_t target = led::buildTarget();
  uint8_t boardId = board::current().id;
  bool pairing = false;
  for (JsonObjectConst s : doc["sections"].as<JsonArrayConst>()) {
    const char* ns = s["id"] | "";
    if (!namespaceIncluded(ns)) continue;
    JsonObject o = so.add<JsonObject>();
    o["id"] = ns;
    o["title"] = titleOf(ns);
    Module* m = moduleOf(ns);
    o["module"] = m ? m->id() : (s["module"] | (const char*)nullptr);
    o["here"] = !strncmp(ns, "m_", 2) ? m != nullptr : true;
    size_t cnt[4] = {0}, nEnt = 0, nSec = 0;
    std::vector<std::string> seen;
    auto cmp = [&](const Ent& x) {
      const Ent* c = findEnt(cur, x.ns, x.key);
      cnt[compare(true, x.v.data(), x.v.size(), c != nullptr, c ? c->v.data() : nullptr, c ? c->v.size() : 0)]++;
      seen.push_back(x.key);
    };
    for (JsonVariantConst e : s["entries"].as<JsonArrayConst>()) {
      Ent x;
      copyStr(x.ns, sizeof x.ns, ns);
      if (!valueIn(e, &x) || classify(ns, x.key) == C_NEVER) continue;
      nEnt++;
      cmp(x);
    }
    for (const Ent& x : sealed) {
      if (strcmp(x.ns, ns) != 0) continue;
      if (isPairingKey(x.ns, x.key)) { pairing = true; continue; }
      nSec++;
      cmp(x);
    }
    if (strncmp(ns, "m_", 2) == 0) {   // a module's own keys that the backup has not: removed by a restore
      for (const Ent& c : cur) {
        if (strcmp(c.ns, ns) != 0) continue;
        bool in = false;
        for (const std::string& k : seen) in = in || k == c.key;
        bool keep = classify(ns, c.key) == C_SECRET && strcmp(sec, "open") != 0;
        if (!in && !keep) cnt[D_GONE]++;
      }
    }
    o["entries"] = nEnt;
    o["secrets"] = nSec;
    JsonObject d = o["diff"].to<JsonObject>();
    for (uint8_t k = 0; k < 4; k++) d[diffName(k)] = cnt[k];
    o["changes"] = cnt[D_CHANGED] + cnt[D_NEW] + cnt[D_GONE];
    JsonArray fp = o["pins"].to<JsonArray>();
    bool flagged = false;
    for (JsonObjectConst p : s["pins"].as<JsonArrayConst>()) {
      int pin = p["pin"] | -1;
      const char* why = pinFlag(pin, target, boardId);
      JsonObject x = fp.add<JsonObject>();
      x["pin"] = pin;
      x["role"] = p["role"];
      if (why) { x["problem"] = why; flagged = true; }
    }
    o["flagged"] = flagged;
  }
  for (const Ent& x : sealed) pairing = pairing || isPairingKey(x.ns, x.key);
  if (pairing || !strcmp(sec, "locked")) {
    JsonObject o = so.add<JsonObject>();
    o["id"] = "zigmon";
    o["title"] = "The ZIGMon pairing";
    o["here"] = true;
    o["entries"] = 0;
    o["secrets"] = pairing ? 2 : 0;
    o["pairing"] = true;
    o["locked"] = !pairing;
  }
  for (Ent& x : cur) secureZero(x.v.data(), x.v.size());
  for (Ent& x : sealed) secureZero(x.v.data(), x.v.size());
  return 0;
}

int apply(JsonArrayConst chosen, const char* pass, const char* confirm, JsonObject out, String& err) {
  if (!confirm || strcmp(confirm, "restore") != 0) { err = "confirm: type restore"; return 400; }
  if (chosen.isNull() || !chosen.size()) { err = "sections: choose at least one"; return 400; }
  JsonDocument doc(jsonAlloc());
  std::vector<Ent> sealed;
  const char* sec = "none";
  if (!load(doc, pass, sealed, &sec, err)) return 400;
  if (!strcmp(sec, "wrong")) { err = "passphrase: wrong (or the file was changed)"; return 400; }
  bool open = !strcmp(sec, "open");
  auto isChosen = [&](const char* id) {
    for (JsonVariantConst v : chosen)
      if (!strcmp(v | "", id)) return true;
    return false;
  };
  bool pairing = isChosen("zigmon") && open;
  std::vector<Ent> cur;
  readAll(cur);
  size_t written = 0, removed = 0, failed = 0;
  JsonArray done = out["applied"].to<JsonArray>();
  for (JsonObjectConst s : doc["sections"].as<JsonArrayConst>()) {
    const char* ns = s["id"] | "";
    bool sel = isChosen(ns);
    if (!namespaceIncluded(ns) || !sel) continue;
    std::vector<Ent> want;
    for (JsonVariantConst e : s["entries"].as<JsonArrayConst>()) {
      Ent x;
      copyStr(x.ns, sizeof x.ns, ns);
      if (valueIn(e, &x) && applyAction(ns, x.key, true, open) == A_WRITE && !isPairingKey(ns, x.key)) want.push_back(x);
    }
    for (const Ent& x : sealed)
      if (!strcmp(x.ns, ns) && !isPairingKey(x.ns, x.key) && applyAction(ns, x.key, true, open) == A_WRITE) want.push_back(x);
    nvs_handle_t h;
    if (nvs_open(ns, NVS_READWRITE, &h) != ESP_OK) { failed++; continue; }
    if (!strncmp(ns, "m_", 2)) {
      // a module's section is the backup's: its other keys go (its secrets stay when the backup has none open)
      for (const Ent& c : cur) {
        if (strcmp(c.ns, ns) != 0 || findEnt(want, ns, c.key)) continue;
        if (classify(ns, c.key) == C_SECRET && !open) continue;
        if (nvs_erase_key(h, c.key) == ESP_OK) removed++;
      }
    }
    for (const Ent& x : want) {
      // a key whose type changed must go first (NVS refuses a set of another type)
      const Ent* c = findEnt(cur, ns, x.key);
      if (c && c->type != x.type) nvs_erase_key(h, x.key);
      if (writeValue(h, x)) written++;
      else failed++;
    }
    nvs_commit(h);
    nvs_close(h);
    done.add(ns);
  }
  if (pairing) {
    nvs_handle_t h;
    if (nvs_open("zgw", NVS_READWRITE, &h) == ESP_OK) {
      for (const Ent& x : sealed)
        if (isPairingKey(x.ns, x.key) && writeValue(h, x)) written++;
      nvs_commit(h);
      nvs_close(h);
      done.add("zigmon");
    }
  }
  for (Ent& x : cur) secureZero(x.v.data(), x.v.size());
  for (Ent& x : sealed) secureZero(x.v.data(), x.v.size());
  uploadClear();
  out["written"] = written;
  out["removed"] = removed;
  out["failed"] = failed;
  out["reboot"] = true;
  LOGW("backup", "restored %u section(s): %u entries written, %u removed%s; restarting", (unsigned)done.size(),
       (unsigned)written, (unsigned)removed, failed ? ", some failed" : "");
  {
    Guard lock;
    defer(Deferred::Reboot, 2000);
  }
  return 0;
}

}  // namespace backup
}  // namespace gw
