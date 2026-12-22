// ZIGMon ESP32 Gateway - (1.5.0) the `blelr` submodule of the EFR32 radio: Bluetooth long range.
//
// The EFR32 (ZIGMon radio 1.1.0) follows extended advertising (an ADV_EXT_IND's AuxPtr to its AUX_ADV_IND and chain,
// on 1M, 2M or the coded PHY) and, when asked, listens on the coded PHY too (LE long range: 125 kbit/s, up to four
// times the reach). What it hears goes to the shared BLE scanner like any advertisement (BLE sensors, BLE presence),
// cut to what the scanner holds; here every extended advertiser is listed with its PHYs, signal and data. Entity:
//   blelr.advertisers  sensor: extended advertisers heard within 10 minutes; attrs coded (of them on the coded PHY)
#include "mod_blelr.h"

#if GW_WITH_EFR32

#include <Preferences.h>

#include "ble_adv.h"
#include "core_events.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_registry.h"
#include "core_sys.h"
#include "radio_sub.h"

namespace gw {
namespace {

const char* const MOD = "blelr";
const char* const NVS = "m_blelr";
const char* const E_ADV = "blelr.advertisers";
const size_t MAX_ADV = 64;

struct Adv {
  uint8_t mac[6], addrType;
  uint8_t primPhy, secPhy, props, n;
  int16_t rssi8;
  int8_t txPower, rssiMax;
  uint16_t adi;
  uint32_t count, cut, partial, firstS, lastS;
  char name[24];
  uint8_t data[32];   // the first bytes, for a look
};
struct Set {
  uint8_t ver = 1;
  bool coded = true;
  int8_t rssiMin = -110;
};

class Blelr : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Bluetooth long range"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "longrange"; }
  const char* parent() const override { return "efr32radio"; }
  const char* description() const override {
    return "Bluetooth 5 advertising the ESP32 does not hear: extended advertisements (long data, 2M) and the coded PHY "
           "(long range), into the BLE sensors and presence like any other.";
  }

  void begin() override {
    Preferences p;
    if (p.begin(NVS, true)) {
      Set s;
      if (p.getBytesLength("set") == sizeof s && p.getBytes("set", &s, sizeof s) == sizeof s && s.ver == 1) set_ = s;
      p.end();
    }
    efr32radioAddUser(&Blelr::needs);
  }
  bool start() override {
    nAdv_ = 0;
    cursor_ = 0;
    total_ = coded_ = 0;
    efr32radioRefresh();
    return true;
  }
  bool stop() override {
    efr32radioRefresh();
    return true;
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
    // (1.5.5) only while it is on: a module switched off says nothing of the radio
    const char* before = why_;
    if (enabled()) radiosub::logWhyText(MOD, whyNow(), why_);
    else why_ = nullptr;
    // (1.5.5) waiting or running again: ZIGMon hears it now, not up to a minute later
    if (enabled() && why_ != before && before) events::emitEntity(E_ADV, "state");
    if (now - tickAt_ < 250) return;
    tickAt_ = now;
    static efr::AdvExt buf[8];
    size_t n = efr32::extRead(&cursor_, buf, sizeof buf / sizeof buf[0]);
    Guard g;
    if (!enabled()) return;
    uint32_t s = nowS();
    for (size_t i = 0; i < n; i++) take(buf[i], s);
    if (now - stateAt_ >= 60000) {
      stateAt_ = now;
      events::emitEntity(E_ADV, "state");
    }
  }

  void describe(JsonArray out) override {
    JsonObject e = radiosub::entity(out, E_ADV, MOD, "sensor", "Bluetooth 5 advertisers");
    e["unit"] = "devices";
    JsonArray a = e["attrs"].to<JsonArray>();
    radiosub::attr(a, "coded", "On the coded PHY", "number");
    radiosub::attr(a, "per_min", "Advertisements a minute", "number");
  }
  void state(JsonObject out) override { fill(out[E_ADV].to<JsonObject>()); }
  bool stateOf(const char* eid, JsonObject out) override {
    if (strcmp(eid, E_ADV)) return false;
    fill(out);
    return true;
  }
  CommandResult command(const char*, const char*, JsonObjectConst) override { return CommandResult::fail(400, "it only listens"); }

  void overview(JsonObject out) override {
    const char* why = whyNow();
    char t[120];
    if (*why) { snprintf(t, sizeof t, "Waiting: %s", why); out["level"] = "warn"; }
    else {
      Counts c = counts();
      snprintf(t, sizeof t, "%u Bluetooth 5 advertisers%s", (unsigned)c.recent, c.coded ? " (some on long range)" : "");
      out["level"] = "ok";
    }
    out["text"] = t;
  }

  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    irrf::fieldOut(f, "coded", "Long range (coded PHY)", "bool",
                   "Also listen on the coded PHY, every other turn on each advertising channel. Off: the BLE receiver keeps its "
                   "time on 1M (extended advertising on 1M and 2M is followed either way).");
    radiosub::numField(f, "rssi_min", "Weakest listed", "Advertisers weaker than this are not listed here (the BLE receiver's own floor still applies).", -120, -30, "dBm");
  }
  void settingsGet(JsonObject v) override {
    v["coded"] = set_.coded;
    v["rssi_min"] = set_.rssiMin;
  }
  bool settingsSet(JsonObjectConst in, String& err) override {
    Set s = set_;
    long x = 0;
    radiosub::readBool(in, "coded", &s.coded, err);
    if (radiosub::readLong(in, "rssi_min", -120, -30, &x, err)) s.rssiMin = (int8_t)x;
    if (err.length()) return false;
    set_ = s;
    Preferences p;
    if (p.begin(NVS, false)) {
      p.putBytes("set", &set_, sizeof set_);
      p.end();
    }
    efr32radioRefresh();
    return true;
  }

  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (!strcmp(nm, "status")) { statusJson(out); return 200; }
    if (post && !strcmp(nm, "clear")) { nAdv_ = 0; total_ = coded_ = 0; return 200; }
    err = "unknown call";
    return 404;
  }

  static void needs(RadioNeeds& n);
  // (1.5.4, radio_clash.h) what keeps it from listening: the radio's state, or the Zigbee monitor / Green Power on
  const char* whyNow() {
    Module* c = registry::yields(this) ? registry::clashWith(this) : nullptr;
    if (c) {
      snprintf(waitWhy_, sizeof waitWhy_, "%s needs the %s's receiver nearly all the time - switch it off to run this",
               c->name(), GW_RADIO_CHIP);
      return waitWhy_;
    }
    return radiosub::whyText(efr::CAP_BLE_EXT);
  }
  char waitWhy_[120] = "";

 private:
  Set set_;
  size_t nAdv_ = 0;
  uint32_t cursor_ = 0, tickAt_ = 0, stateAt_ = 0, total_ = 0, coded_ = 0;
  const char* why_ = nullptr;   // (1.5.1) what the log said last about the radio
  uint32_t minS_ = 0, minN_ = 0, perMin_ = 0;

  static Adv* advs() {
    static Adv* p = (Adv*)bigAlloc(MAX_ADV * sizeof(Adv));
    return p;
  }
  static uint32_t nowS() { uint32_t u = nowUnix(); return clockSet() ? u : monoS(); }

  void take(const efr::AdvExt& x, uint32_t s) {
    total_++;
    if (x.primPhy == efr::PHY_CODED || x.secPhy == efr::PHY_CODED) coded_++;
    if (s - minS_ >= 60) { perMin_ = minN_; minN_ = 0; minS_ = s; }
    minN_++;
    if (x.rssi < set_.rssiMin || !advs()) return;
    Adv* a = nullptr;
    for (size_t i = 0; i < nAdv_ && !a; i++)
      if (!memcmp(advs()[i].mac, x.mac, 6) && advs()[i].addrType == x.addrType) a = &advs()[i];
    if (!a) {
      if (nAdv_ < MAX_ADV) a = &advs()[nAdv_++];
      else {   // the one heard longest ago goes
        a = &advs()[0];
        for (size_t i = 1; i < nAdv_; i++)
          if (advs()[i].lastS < a->lastS) a = &advs()[i];
      }
      memset(a, 0, sizeof *a);
      memcpy(a->mac, x.mac, 6);
      a->addrType = x.addrType;
      a->firstS = s;
      a->rssi8 = (int16_t)(x.rssi * 8);
      a->rssiMax = -128;
    }
    a->rssi8 = (int16_t)(a->rssi8 + (x.rssi * 8 - a->rssi8) / 4);
    if (x.rssi > a->rssiMax) a->rssiMax = x.rssi;
    a->primPhy = x.primPhy;
    a->secPhy = x.secPhy;
    a->props = x.props;
    a->adi = x.adi;
    a->txPower = x.txPower;
    a->n = x.n;
    a->count++;
    if (x.props & 0x80) a->cut++;
    if (x.props & 0x40) a->partial++;
    a->lastS = s;
    memcpy(a->data, x.data, x.n < sizeof a->data ? x.n : sizeof a->data);
    // its name, from the whole data (the Complete or Shortened Local Name)
    size_t pos = 0;
    bleadv::Ad ad;
    while (bleadv::next(x.data, x.n, &pos, &ad))
      if ((ad.type == 0x09 || ad.type == 0x08) && ad.n) {
        size_t k = ad.n < sizeof a->name - 1 ? ad.n : sizeof a->name - 1;
        for (size_t i = 0; i < k; i++) a->name[i] = ad.p[i] >= 0x20 && ad.p[i] < 0x7F ? (char)ad.p[i] : '?';
        a->name[k] = 0;
        if (ad.type == 0x09) break;
      }
  }

  struct Counts { uint16_t recent, coded; };
  Counts counts() const {
    Counts c = {0, 0};
    uint32_t s = nowS();
    for (size_t i = 0; i < nAdv_; i++) {
      if (s - advs()[i].lastS > 600) continue;
      c.recent++;
      if (advs()[i].primPhy == efr::PHY_CODED || advs()[i].secPhy == efr::PHY_CODED) c.coded++;
    }
    return c;
  }
  void fill(JsonObject st) {
    bool ok = !*whyNow();
    Counts c = counts();
    st["available"] = true;   // (1.5.5) a listener, not a device: waiting (the radio busy, searching, another submodule) is no value, never offline
    st["busy"] = false;
    if (ok) st["value"] = c.recent;
    else st["value"] = nullptr;
    JsonObject a = st["attrs"].to<JsonObject>();
    a["coded"] = c.coded;
    a["per_min"] = perMin_;
    st["last"] = nullptr;
  }
  static const char* phyName(uint8_t p) { return p == efr::PHY_CODED ? "coded" : p == efr::PHY_2M ? "2M" : "1M"; }
  void statusJson(JsonObject o) {
    o["why"] = whyNow();
    o["coded_on"] = set_.coded && (efr32::caps() & efr::CAP_BLE_CODED);
    o["coded_can"] = (efr32::caps() & efr::CAP_BLE_CODED) != 0;
    o["total"] = total_;
    o["coded_total"] = coded_;
    o["per_min"] = perMin_;
    efr32::Status es = efr32::status();
    // (1.5.5) what the receiver hears of Bluetooth at all: the classic advertisements (forwarded, filtered out or
    // repeats) and the extended ones, so an empty list says whether it listens and nobody uses extended advertising
    if (es.haveInfo) {
      o["heard_classic"] = es.info.rxAdv + es.info.filtered + es.info.dupes;
      if (es.info.hasExt2) o["heard_ext"] = es.info.rxExt;
    }
    if (es.haveInfo && es.info.hasExt2) {
      o["aux_followed"] = es.info.auxScheduled;
      o["aux_missed"] = es.info.auxMissed;
      o["ext_partial"] = es.info.extPartial;
      o["phy_now"] = es.info.blePhy ? phyName(es.info.blePhy) : "";
    }
    uint32_t s = nowS();
    JsonArray as = o["advertisers"].to<JsonArray>();
    for (size_t i = 0; i < nAdv_; i++) {
      const Adv& a = advs()[i];
      JsonObject x = as.add<JsonObject>();
      char m[18];
      bleadv::macStr(a.mac, m);
      x["mac"] = m;
      x["random"] = a.addrType == 1;
      if (a.name[0]) x["name"] = a.name;
      x["primary"] = phyName(a.primPhy);
      x["secondary"] = phyName(a.secPhy);
      x["rssi"] = (a.rssi8 >= 0 ? a.rssi8 + 4 : a.rssi8 - 4) / 8;
      x["rssi_max"] = a.rssiMax;
      if (a.txPower != 127) x["tx_power"] = a.txPower;
      x["connectable"] = (a.props & 1) != 0;
      x["scannable"] = (a.props & 2) != 0;
      x["bytes"] = a.n;
      x["count"] = a.count;
      x["cut"] = a.cut;
      x["partial"] = a.partial;
      x["ago"] = s - a.lastS;
      if (a.adi != 0xFFFF) x["sid"] = a.adi >> 12;
      char hex[2 * sizeof a.data + 1];
      size_t k = a.n < sizeof a.data ? a.n : sizeof a.data;
      for (size_t j = 0; j < k; j++) snprintf(hex + 2 * j, 3, "%02x", a.data[j]);
      hex[2 * k] = 0;
      x["data"] = hex;
    }
  }
};

Blelr& blelrMod() {
  static Blelr* m = bigStatic<Blelr>();
  return *m;
}

void Blelr::needs(RadioNeeds& n) {
  Blelr& b = blelrMod();
  if (!b.enabled() || registry::yields(&b)) return;   // (1.5.4) waits while the Zigbee monitor / Green Power run
  n.bleExt |= (uint8_t)(1 | (b.set_.coded ? 2 : 0));
}

}  // namespace

Module* blelrModule() { return &blelrMod(); }

}  // namespace gw
#endif
