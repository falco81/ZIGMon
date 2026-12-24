// ZIGMon ESP32 Gateway - everything one Bluetooth advertisement says (see ble_decode.h). Written from the public
// format descriptions: Ruuvi's "Data format 5 (RAWv2)" and "Data format 3 (RAWv1)", Google's Eddystone protocol
// specification (UID, URL, TLM, EID), Apple's iBeacon specification, the Bluetooth Core Supplement (AD types, flags);
// the sensor formats are blesense_parse.h's.
#include "ble_decode.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ble_ident.h"
#include "blepresence_logic.h"
#include "blesense_parse.h"

namespace gw {
namespace bdecode {

using bleadv::Ad;
using bleadv::Advert;
using bleadv::be16;

// ---- the writer ------------------------------------------------------------------------------------------------
Json::Json(char* buf, size_t cap) : b_(buf), cap_(cap) {
  if (cap_) b_[0] = 0;
  else ok_ = false;
}
void Json::putc(char c) {
  if (!ok_) return;
  if (n_ + 1 >= cap_) { ok_ = false; return; }
  b_[n_++] = c;
  b_[n_] = 0;
}
void Json::put(const char* s) {
  while (*s && ok_) putc(*s++);
}
void Json::quoted(const char* s) {
  putc('"');
  for (const unsigned char* p = (const unsigned char*)s; *p && ok_; p++) {
    if (*p == '"' || *p == '\\') { putc('\\'); putc((char)*p); }
    else if (*p < 0x20 || *p == 0x7F) {
      char e[8];
      snprintf(e, sizeof e, "\\u%04x", *p);
      put(e);
    } else putc((char)*p);
  }
  putc('"');
}
void Json::sep(const char* key) {
  if (depth_) {
    if (!first_[depth_ - 1]) putc(',');
    first_[depth_ - 1] = false;
  }
  if (key) {
    quoted(key);
    putc(':');
  }
}
void Json::obj(const char* key) {
  sep(key);
  putc('{');
  if (depth_ >= sizeof first_) { ok_ = false; return; }
  first_[depth_] = true;
  close_[depth_++] = '}';
}
void Json::arr(const char* key) {
  sep(key);
  putc('[');
  if (depth_ >= sizeof first_) { ok_ = false; return; }
  first_[depth_] = true;
  close_[depth_++] = ']';
}
void Json::end() {
  if (!depth_) { ok_ = false; return; }
  putc(close_[--depth_]);
}
void Json::str(const char* key, const char* v) {
  sep(key);
  if (v) quoted(v);
  else put("null");
}
void Json::num(const char* key, double v, int decimals) {
  sep(key);
  if (isnan(v) || isinf(v)) { put("null"); return; }
  char t[32];
  snprintf(t, sizeof t, "%.*f", decimals < 0 ? 0 : decimals > 6 ? 6 : decimals, v);
  if (!strcmp(t, "-0") || !strcmp(t, "-0.0") || !strcmp(t, "-0.00")) memmove(t, t + 1, strlen(t));
  put(t);
}
void Json::integer(const char* key, long long v) {
  sep(key);
  char t[24];
  snprintf(t, sizeof t, "%lld", v);
  put(t);
}
void Json::boolean(const char* key, bool v) {
  sep(key);
  put(v ? "true" : "false");
}
void Json::hex(const char* key, const uint8_t* p, size_t n) {
  sep(key);
  putc('"');
  static const char* const H = "0123456789ABCDEF";
  for (size_t i = 0; i < n && ok_; i++) {
    putc(H[p[i] >> 4]);
    putc(H[p[i] & 15]);
  }
  putc('"');
}

namespace {

// ---- formats -----------------------------------------------------------------------------------------------------
bool hasService(const Advert& a, uint16_t uuid) {
  const uint8_t* p;
  size_t n;
  return bleadv::serviceData16(a, uuid, &p, &n);
}

bool inkbirdName(const Advert& a, bool* withHum) {
  char nm[8];
  if (!bleadv::name(a, nm, sizeof nm)) return false;
  if (!strcmp(nm, "sps")) { *withHum = true; return true; }
  if (!strcmp(nm, "tps")) { *withHum = false; return true; }
  return false;
}

// a reading worth keeping: something in it, or an encrypted frame (it says so)
bool sensorFrame(const Advert& a) {
  blesense::Reading r;
  if (!blesense::parse(a, &r, false, nullptr)) return false;
  return r.have || r.binHave || r.nButtons || r.hasDimmer || r.hasCommand || r.encrypted || r.deviceType || r.fwVersion;
}

const char* appleType(uint8_t t) {
  switch (t) {
    case 0x02: return "iBeacon";
    case 0x03: return "AirPrint";
    case 0x05: return "AirDrop";
    case 0x06: return "HomeKit";
    case 0x07: return "Proximity pairing (AirPods / Beats)";
    case 0x08: return "Hey Siri";
    case 0x09: return "AirPlay target";
    case 0x0A: return "AirPlay source";
    case 0x0B: return "Magic Switch (Apple Watch)";
    case 0x0C: return "Handoff";
    case 0x0D: return "Instant Hotspot (target)";
    case 0x0E: return "Instant Hotspot (source)";
    case 0x0F: return "Nearby action";
    case 0x10: return "Nearby info";
    case 0x12: return "Find My";
    default: return nullptr;
  }
}

const char* flagWord(int bit) {
  switch (bit) {
    case 0: return "LE limited discoverable";
    case 1: return "LE general discoverable";
    case 2: return "BR/EDR not supported";
    case 3: return "LE and BR/EDR (controller)";
    case 4: return "LE and BR/EDR (host)";
    default: return nullptr;
  }
}

void fwText(uint32_t v, char* out, size_t cap) {
  if (v >> 24) snprintf(out, cap, "%u.%u.%u.%u", (unsigned)(v >> 24), (unsigned)((v >> 16) & 0xFF), (unsigned)((v >> 8) & 0xFF), (unsigned)(v & 0xFF));
  else snprintf(out, cap, "%u.%u.%u", (unsigned)((v >> 16) & 0xFF), (unsigned)((v >> 8) & 0xFF), (unsigned)(v & 0xFF));
}

void uuidHex(char* out, size_t cap, uint16_t u) { snprintf(out, cap, "0x%04X", (unsigned)u); }

// ---- the readings ------------------------------------------------------------------------------------------------
void value(Json& j, const char* key, const char* label, double v, const char* unit, int dec) {
  j.obj();
  j.str("k", key);
  j.str("label", label);
  j.num("v", v, dec);
  if (unit && *unit) j.str("unit", unit);
  j.integer("d", dec);
  j.end();
}

const char* encName(uint8_t format) {
  return format == blesense::F_BTHOME ? "BTHome" : format == blesense::F_MIBEACON ? "MiBeacon" : "custom firmware";
}

void sensorJson(Json& j, const Advert& a, const blesense::Reading& r, const uint8_t* key) {
  j.obj("readings");
  j.str("source", blesense::formatName(r.format));
  j.str("source_words", r.format == blesense::F_BTHOME ? "BTHome v2" : blesense::formatLabel(r.format));
  if (r.model[0]) j.str("model", r.model);
  bool enc = r.encrypted || r.decrypted;
  if (enc) {
    j.str("encryption", encName(r.format));
    j.boolean("key_on_gateway", key != nullptr && r.keyable);
  }
  const char* state = r.decrypted ? "decrypted" : !r.encrypted ? "plain" : !r.keyable ? "unreadable" : r.keyFailed ? "key_failed" : "encrypted";
  j.str("state", state);
  if (!r.encrypted) {
    j.arr("values");
    for (int i = 0; i < blesense::N_QUANTITIES; i++) {
      if (!(r.have & blesense::qbit(i))) continue;
      int d = blesense::quantityDecimals(i);
      value(j, blesense::quantityKey(i), blesense::quantityLabel(i), r.v[i], blesense::quantityUnit(i), d > 3 ? 3 : d);
    }
    j.end();
    if (r.binHave) {
      j.arr("binary");
      for (int b = 0; b < blesense::N_BINARY; b++) {
        if (!(r.binHave & (1u << b))) continue;
        j.obj();
        j.str("k", blesense::binaryKey(b));
        j.str("label", blesense::binaryLabel(b));
        j.boolean("on", (r.binVal & (1u << b)) != 0);
        j.end();
      }
      j.end();
    }
    if (r.nButtons || r.hasDimmer || r.hasCommand) {
      j.arr("events");
      for (int k = 0; k < r.nButtons && k < blesense::MAX_BUTTONS; k++) {
        j.obj();
        j.str("k", "button");
        j.integer("n", k + 1);
        j.str("v", blesense::pressName(r.button[k]) ? blesense::pressName(r.button[k]) : "none");
        j.end();
      }
      if (r.hasDimmer) {
        j.obj();
        j.str("k", "dimmer");
        j.str("v", blesense::dimmerName(r.dimmer) ? blesense::dimmerName(r.dimmer) : "none");
        j.integer("steps", r.dimmerSteps);
        j.end();
      }
      if (r.hasCommand) {
        j.obj();
        j.str("k", "command");
        j.str("v", blesense::commandName(r.command) ? blesense::commandName(r.command) : "unknown");
        j.end();
      }
      j.end();
    }
    if (r.hasPacketId) j.integer("packet_id", r.packetId);
    if (r.deviceType) {
      char t[8];
      uuidHex(t, sizeof t, r.deviceType);
      j.str("device_type", t);
    }
    if (r.fwVersion) {
      char t[20];
      fwText(r.fwVersion, t, sizeof t);
      j.str("fw", t);
    }
    if (r.text[0]) j.str("text", r.text);
  }
  if (enc && r.counter) j.integer("counter", (long long)r.counter);
  j.end();
  (void)a;
}

void ruuviJson(Json& j, const Ruuvi& r) {
  j.obj("readings");
  j.str("source", "ruuvi");
  j.str("source_words", r.format == 5 ? "Ruuvi RAWv2 (format 5)" : "Ruuvi RAWv1 (format 3)");
  j.str("model", "RuuviTag");
  j.str("state", "plain");
  j.arr("values");
  if (r.hasT) value(j, "temperature", "Temperature", r.t, "\xC2\xB0" "C", 2);
  if (r.hasH) value(j, "humidity", "Humidity", r.h, "%", r.format == 5 ? 2 : 1);
  if (r.hasP) value(j, "pressure", "Pressure", r.p, "hPa", 2);
  if (r.hasBatt) value(j, "voltage", "Battery", r.batt, "V", 3);
  if (r.hasAcc) {
    value(j, "accel_x", "Acceleration X", r.ax, "g", 3);
    value(j, "accel_y", "Acceleration Y", r.ay, "g", 3);
    value(j, "accel_z", "Acceleration Z", r.az, "g", 3);
  }
  if (r.hasTx) value(j, "tx_power", "TX power", r.tx, "dBm", 0);
  if (r.hasMove) value(j, "movement", "Movements", r.move, "", 0);
  j.end();
  if (r.hasSeq) j.integer("packet_id", r.seq);
  j.end();
}

void inkbirdJson(Json& j, const Inkbird& k) {
  j.obj("readings");
  j.str("source", "inkbird");
  j.str("source_words", "Inkbird");
  j.str("model", k.model);
  j.str("state", "plain");
  j.arr("values");
  value(j, "temperature", k.external ? "Temperature (probe)" : "Temperature", k.t, "\xC2\xB0" "C", 2);
  if (k.hasH) value(j, "humidity", "Humidity", k.h, "%", 2);
  value(j, "battery", "Battery", k.batt, "%", 0);
  j.end();
  j.end();
}

void beaconJson(Json& j, const Advert& a) {
  blepresence::Ibeacon ib;
  if (blepresence::parseIbeacon(a, &ib)) {
    char u[37];
    blepresence::uuidStr(ib.uuid, u);
    j.obj("beacon");
    j.str("type", "ibeacon");
    j.str("words", "iBeacon");
    j.str("uuid", u);
    j.integer("major", ib.major);
    j.integer("minor", ib.minor);
    j.integer("power", ib.txPower);
    j.end();
    return;
  }
  Eddystone e;
  if (!eddystone(a, &e)) return;
  j.obj("beacon");
  switch (e.frame) {
    case E_UID:
      j.str("type", "eddystone_uid");
      j.str("words", "Eddystone UID");
      j.hex("namespace", e.ns, sizeof e.ns);
      j.hex("instance", e.inst, sizeof e.inst);
      j.integer("tx0", e.tx);
      break;
    case E_URL:
      j.str("type", "eddystone_url");
      j.str("words", "Eddystone URL");
      j.str("url", e.url);
      j.integer("tx0", e.tx);
      break;
    case E_TLM:
      j.str("type", "eddystone_tlm");
      j.str("words", "Eddystone TLM (telemetry)");
      j.arr("values");
      if (e.mv) value(j, "voltage", "Battery", e.mv / 1000.0, "V", 2);
      if (e.hasTemp) value(j, "temperature", "Temperature", e.temp, "\xC2\xB0" "C", 1);
      value(j, "adverts", "Adverts sent", (double)e.advCount, "", 0);
      value(j, "uptime", "Uptime", e.uptime10 / 10.0, "s", 0);
      j.end();
      break;
    case E_ETLM:
      j.str("type", "eddystone_etlm");
      j.str("words", "Eddystone TLM, encrypted");
      j.str("state", "unreadable");
      break;
    case E_EID:
      j.str("type", "eddystone_eid");
      j.str("words", "Eddystone EID (rotating id)");
      j.hex("eid", e.eid, sizeof e.eid);
      j.integer("tx0", e.tx);
      break;
    default:
      j.str("type", "eddystone");
      j.str("words", "Eddystone");
      break;
  }
  j.end();
}

void advJson(Json& j, const char* key, const Advert& a, uint32_t ago) {
  j.obj(key);
  j.integer("ago", ago);
  j.integer("len", a.len);
  j.hex("hex", a.data, a.len);
  char nm[bleid::IDENT_NAME_MAX + 1];
  bool complete = false;
  if (bleid::localName(a, nm, sizeof nm, &complete)) {
    j.str("name", nm);
    j.boolean("name_complete", complete);
  }
  size_t pos = 0;
  Ad ad;
  bool sd = false, mf = false, sv = false, other = false, u128 = false;
  // the flags, the TX power, the appearance first (one each)
  while (bleadv::next(a.data, a.len, &pos, &ad)) {
    if (ad.type == 0x01 && ad.n >= 1) {
      j.obj("flags");
      j.integer("v", ad.p[0]);
      j.arr("words");
      for (int b = 0; b < 5; b++)
        if (ad.p[0] & (1 << b)) j.str(nullptr, flagWord(b));
      j.end();
      j.end();
    } else if (ad.type == 0x0A && ad.n >= 1) {
      j.integer("tx", (int8_t)ad.p[0]);
    } else if (ad.type == 0x19 && ad.n >= 2) {
      uint16_t ap = bleadv::le16(ad.p);
      const char* w = bleid::appearanceName(ap);
      j.obj("appearance");
      j.integer("v", ap);
      if (w) j.str("words", w);
      j.end();
    }
    sd = sd || (ad.type == 0x16 && ad.n >= 2);
    mf = mf || (ad.type == 0xFF && ad.n >= 2);
    sv = sv || ad.type == 0x02 || ad.type == 0x03;
    u128 = u128 || ad.type == 0x06 || ad.type == 0x07;
    other = other || !(ad.type == 0x01 || ad.type == 0x0A || ad.type == 0x19 || ad.type == 0x16 || ad.type == 0xFF ||
                       ad.type == 0x02 || ad.type == 0x03 || ad.type == 0x06 || ad.type == 0x07 || ad.type == 0x08 ||
                       ad.type == 0x09);
  }
  char u[8];
  if (sv) {
    j.arr("services");
    for (pos = 0; bleadv::next(a.data, a.len, &pos, &ad);)
      if (ad.type == 0x02 || ad.type == 0x03)
        for (uint8_t i = 0; i + 2 <= ad.n; i += 2) {
          uint16_t id = bleadv::le16(ad.p + i);
          j.obj();
          uuidHex(u, sizeof u, id);
          j.str("uuid", u);
          if (bleid::serviceName(id)) j.str("name", bleid::serviceName(id));
          j.end();
        }
    j.end();
  }
  if (u128) {
    j.arr("services128");
    for (pos = 0; bleadv::next(a.data, a.len, &pos, &ad);)
      if (ad.type == 0x06 || ad.type == 0x07)
        for (uint8_t i = 0; i + 16 <= ad.n; i += 16) {
          char s[40];
          const uint8_t* q = ad.p + i;   // little-endian on air
          snprintf(s, sizeof s, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", q[15], q[14], q[13],
                   q[12], q[11], q[10], q[9], q[8], q[7], q[6], q[5], q[4], q[3], q[2], q[1], q[0]);
          j.str(nullptr, s);
        }
    j.end();
  }
  if (sd) {
    j.arr("service_data");
    for (pos = 0; bleadv::next(a.data, a.len, &pos, &ad);) {
      if (ad.type != 0x16 || ad.n < 2) continue;
      uint16_t id = bleadv::le16(ad.p);
      j.obj();
      uuidHex(u, sizeof u, id);
      j.str("uuid", u);
      if (bleid::serviceName(id)) j.str("name", bleid::serviceName(id));
      j.hex("hex", ad.p + 2, ad.n - 2);
      j.end();
    }
    j.end();
  }
  if (mf) {
    j.arr("manufacturer");
    for (pos = 0; bleadv::next(a.data, a.len, &pos, &ad);) {
      if (ad.type != 0xFF || ad.n < 2) continue;
      uint16_t co = bleadv::le16(ad.p);
      j.obj();
      uuidHex(u, sizeof u, co);
      j.str("company", u);
      if (bleid::companyName(co)) j.str("vendor", bleid::companyName(co));
      j.hex("hex", ad.p + 2, ad.n - 2);
      j.end();
    }
    j.end();
  }
  if (other) {
    j.arr("other");
    for (pos = 0; bleadv::next(a.data, a.len, &pos, &ad);) {
      switch (ad.type) {
        case 0x01: case 0x0A: case 0x19: case 0x16: case 0xFF: case 0x02: case 0x03: case 0x06: case 0x07: case 0x08: case 0x09:
          continue;
        default: break;
      }
      j.obj();
      char t[8];
      snprintf(t, sizeof t, "0x%02X", ad.type);
      j.str("type", t);
      j.hex("hex", ad.p, ad.n);
      j.end();
    }
    j.end();
  }
  j.end();
}

void put(char* out, size_t cap, size_t* len, double v, int dec, const char* unit) {
  if (*len + 1 >= cap) return;
  int k = snprintf(out + *len, cap - *len, "%s%.*f%s%s", *len ? " \xC2\xB7 " : "", dec, v, *unit ? " " : "", unit);
  if (k > 0) *len = *len + (size_t)k >= cap ? cap - 1 : *len + (size_t)k;
}

}  // namespace

// ---- the formats ---------------------------------------------------------------------------------------------------
bool ruuvi(const Advert& a, Ruuvi* r) {
  uint16_t co;
  const uint8_t* p;
  size_t n;
  if (!bleadv::manufacturer(a, &co, &p, &n) || co != 0x0499 || n < 1) return false;
  memset(r, 0, sizeof *r);
  if (p[0] == 5 && n >= 24) {
    r->format = 5;
    int16_t t = (int16_t)be16(p + 1);
    uint16_t h = be16(p + 3), pr = be16(p + 5), pw = be16(p + 13), sq = be16(p + 16);
    if ((r->hasT = t != (int16_t)0x8000)) r->t = t * 0.005f;
    if ((r->hasH = h != 0xFFFF)) r->h = h * 0.0025f;
    if ((r->hasP = pr != 0xFFFF)) r->p = (pr + 50000) / 100.0f;
    int16_t x = (int16_t)be16(p + 7), y = (int16_t)be16(p + 9), z = (int16_t)be16(p + 11);
    if ((r->hasAcc = x != (int16_t)0x8000 && y != (int16_t)0x8000 && z != (int16_t)0x8000)) {
      r->ax = x / 1000.0f;
      r->ay = y / 1000.0f;
      r->az = z / 1000.0f;
    }
    if ((r->hasBatt = (pw >> 5) != 2047)) r->batt = ((pw >> 5) + 1600) / 1000.0f;
    if ((r->hasTx = (pw & 0x1F) != 31)) r->tx = (int8_t)(-40 + 2 * (pw & 0x1F));
    if ((r->hasMove = p[15] != 0xFF)) r->move = p[15];
    if ((r->hasSeq = sq != 0xFFFF)) r->seq = sq;
    memcpy(r->mac, p + 18, 6);
    r->hasMac = true;
    return true;
  }
  if (p[0] == 3 && n >= 14) {
    r->format = 3;
    r->hasH = true;
    r->h = p[1] * 0.5f;
    r->hasT = true;
    float t = (float)(p[2] & 0x7F) + p[3] / 100.0f;
    r->t = (p[2] & 0x80) ? -t : t;
    r->hasP = true;
    r->p = (be16(p + 4) + 50000) / 100.0f;
    r->hasAcc = true;
    r->ax = (int16_t)be16(p + 6) / 1000.0f;
    r->ay = (int16_t)be16(p + 8) / 1000.0f;
    r->az = (int16_t)be16(p + 10) / 1000.0f;
    r->hasBatt = true;
    r->batt = be16(p + 12) / 1000.0f;
    return true;
  }
  return false;
}

bool inkbird(const Advert& a, Inkbird* k) {
  bool hum = false;
  uint16_t co;
  const uint8_t* p;
  size_t n;
  if (!inkbirdName(a, &hum) || !bleadv::manufacturer(a, &co, &p, &n) || n != 7) return false;
  memset(k, 0, sizeof *k);
  k->t = (int16_t)co / 100.0f;   // the "company id" is the temperature
  k->hasH = hum;
  k->h = bleadv::le16(p) / 100.0f;
  k->external = p[2] == 1;
  k->batt = p[5] > 100 ? 100 : p[5];
  snprintf(k->model, sizeof k->model, "%s", hum ? "IBS-TH" : "IBS-TH2");
  return true;
}

bool eddystone(const Advert& a, Eddystone* e) {
  const uint8_t* p;
  size_t n;
  if (!bleadv::serviceData16(a, 0xFEAA, &p, &n) || n < 1) return false;
  memset(e, 0, sizeof *e);
  switch (p[0]) {
    case 0x00:
      if (n < 18) break;
      e->frame = E_UID;
      e->tx = (int8_t)p[1];
      memcpy(e->ns, p + 2, 10);
      memcpy(e->inst, p + 12, 6);
      return true;
    case 0x10: {
      if (n < 3) break;
      static const char* const scheme[] = {"http://www.", "https://www.", "http://", "https://"};
      static const char* const exp[] = {".com/", ".org/", ".edu/", ".net/", ".info/", ".biz/", ".gov/",
                                        ".com", ".org", ".edu", ".net", ".info", ".biz", ".gov"};
      e->frame = E_URL;
      e->tx = (int8_t)p[1];
      size_t o = p[2] < 4 ? (size_t)snprintf(e->url, sizeof e->url, "%s", scheme[p[2]]) : 0;
      for (size_t i = 3; i < n && o + 1 < sizeof e->url; i++) {
        uint8_t c = p[i];
        if (c < 14) {
          int k = snprintf(e->url + o, sizeof e->url - o, "%s", exp[c]);
          if (k > 0) o += (size_t)k;
          if (o >= sizeof e->url) o = sizeof e->url - 1;
        } else {
          e->url[o++] = (c > 0x20 && c < 0x7F) ? (char)c : '?';
          e->url[o] = 0;
        }
      }
      return true;
    }
    case 0x20:
      if (n >= 2 && p[1] == 0x01) { e->frame = E_ETLM; return true; }
      if (n < 14 || p[1] != 0x00) break;
      e->frame = E_TLM;
      e->mv = be16(p + 2);
      {
        int16_t t = (int16_t)be16(p + 4);
        if ((e->hasTemp = t != (int16_t)0x8000)) e->temp = t / 256.0f;
      }
      e->advCount = ((uint32_t)p[6] << 24) | ((uint32_t)p[7] << 16) | ((uint32_t)p[8] << 8) | p[9];
      e->uptime10 = ((uint32_t)p[10] << 24) | ((uint32_t)p[11] << 16) | ((uint32_t)p[12] << 8) | p[13];
      return true;
    case 0x30:
      if (n < 10) break;
      e->frame = E_EID;
      e->tx = (int8_t)p[1];
      memcpy(e->eid, p + 2, 8);
      return true;
    default: break;
  }
  e->frame = E_NONE;
  return true;
}

size_t appleTypes(const Advert& a, const char** out, size_t max) {
  uint16_t co;
  const uint8_t* p;
  size_t n;
  if (!bleadv::manufacturer(a, &co, &p, &n) || co != 0x004C) return 0;
  size_t k = 0;
  for (size_t i = 0; i + 2 <= n && k < max;) {
    uint8_t t = p[i], len = p[i + 1];
    if (i + 2 + len > n) break;
    const char* w = appleType(t);
    bool dup = false;
    for (size_t q = 0; q < k; q++) dup = dup || out[q] == w;
    if (w && !dup) out[k++] = w;
    i += 2 + len;
  }
  return k;
}

bool carries(const Advert& a) {
  uint16_t co;
  const uint8_t* p;
  size_t n;
  if (hasService(a, 0xFEAA)) return true;   // Eddystone
  if (bleadv::manufacturer(a, &co, &p, &n)) {
    if (co == 0x0499 && n >= 1 && (p[0] == 5 || p[0] == 3)) return true;     // Ruuvi
    if (co == 0x004C && n >= 2 && p[0] == 0x02 && p[1] == 0x15) return true;  // iBeacon
    bool h;
    if (n == 7 && inkbirdName(a, &h)) return true;                            // Inkbird
  }
  // the sensor formats: only a frame that says something
  bool govee = bleadv::manufacturer(a, &co, &p, &n) && (co == 0xEC88 || co == 0x0001);
  if (govee || hasService(a, 0xFCD2) || hasService(a, 0xFE95) || hasService(a, 0x181A) || hasService(a, 0x0D00) ||
      hasService(a, 0xFD3D))
    return sensorFrame(a);
  return false;
}

void summary(const Advert& a, const uint8_t* key, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  blesense::Reading r;
  if (blesense::parse(a, &r, false, key)) {
    if (r.encrypted) {
      snprintf(out, cap, "%s", r.keyFailed ? "encrypted (the key does not fit)" : "encrypted");
      return;
    }
    blesense::summary(r, out, cap);
    if (!strcmp(out, "no readings in this packet")) out[0] = 0;
    return;
  }
  size_t len = 0;
  Ruuvi rv;
  if (ruuvi(a, &rv)) {
    if (rv.hasT) put(out, cap, &len, rv.t, 2, "\xC2\xB0" "C");
    if (rv.hasH) put(out, cap, &len, rv.h, 1, "%");
    if (rv.hasP) put(out, cap, &len, rv.p, 1, "hPa");
    return;
  }
  Inkbird ik;
  if (inkbird(a, &ik)) {
    put(out, cap, &len, ik.t, 2, "\xC2\xB0" "C");
    if (ik.hasH) put(out, cap, &len, ik.h, 1, "%");
    put(out, cap, &len, ik.batt, 0, "%");
    return;
  }
  blepresence::Ibeacon ib;
  if (blepresence::parseIbeacon(a, &ib)) {
    snprintf(out, cap, "iBeacon %u / %u", ib.major, ib.minor);
    return;
  }
  Eddystone e;
  if (eddystone(a, &e)) {
    if (e.frame == E_TLM) {
      if (e.mv) put(out, cap, &len, e.mv / 1000.0, 2, "V");
      if (e.hasTemp) put(out, cap, &len, e.temp, 1, "\xC2\xB0" "C");
    } else if (e.frame == E_URL) {
      snprintf(out, cap, "%s", e.url);
    } else if (e.frame == E_ETLM) {
      snprintf(out, cap, "encrypted");
    }
  }
}

size_t detail(const Advert* last, uint32_t lastAgo, const Advert* data, uint32_t dataAgo, const uint8_t* key,
              char* out, size_t cap) {
  Json j(out, cap);
  j.obj();
  const Advert* src = data ? data : last;
  // what ble_ident makes of it (both advertisements merged: a name in one, the kind in the other)
  bleid::Ident id;
  bleid::reset(&id);
  if (last) bleid::identify(*last, &id);
  if (data) bleid::identify(*data, &id);
  j.obj("ident");
  if (id.what[0]) j.str("what", id.what);
  j.str("category", bleid::catName(id.cat));
  if (id.flags & bleid::F_APPEARANCE) {
    const char* w = bleid::appearanceName(id.appearance);
    if (w) j.str("appearance", w);
  }
  const char* mk = bleid::maker(id);
  if (mk) j.str("maker", mk);
  j.end();
  if (src) {
    blesense::Reading r;
    Ruuvi rv;
    Inkbird ik;
    if (blesense::parse(*src, &r, false, key)) sensorJson(j, *src, r, key);
    else if (ruuvi(*src, &rv)) ruuviJson(j, rv);
    else if (inkbird(*src, &ik)) inkbirdJson(j, ik);
    beaconJson(j, *src);
    const char* ap[16];
    size_t na = appleTypes(*src, ap, 16);
    if (na) {
      j.arr("apple");
      for (size_t i = 0; i < na; i++) j.str(nullptr, ap[i]);
      j.end();
    }
  }
  if (last) advJson(j, "adv", *last, lastAgo);
  if (data && (!last || data->len != last->len || memcmp(data->data, last->data, data->len) != 0))
    advJson(j, "data_adv", *data, dataAgo);
  j.end();
  if (!j.ok()) {
    if (cap) out[0] = 0;
    return 0;
  }
  return j.len();
}

}  // namespace bdecode
}  // namespace gw
