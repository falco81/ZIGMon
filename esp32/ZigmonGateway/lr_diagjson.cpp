// ZIGMon ESP32 Gateway - the Light remotes module's radio diagnostics as JSON (lr_diagjson.h).
#include "lr_diagjson.h"

#if GW_WITH_LIGHTREMOTE

#include <WiFi.h>

#include "ble_adv.h"
#include "gw_config.h"
#if GW_IS_PICO
#  include "zgw_sockets.h"   // (Pico) arduino-pico builds lwIP without its socket layer: esp32/pico has one
#else
#  include "lwip/sockets.h"
#endif

namespace gw {
namespace lr {
namespace dg {

namespace {
void hexTo(JsonObject o, const char* key, const uint8_t* p, size_t n) {
  char hx[65];
  if (n > 32) n = 32;
  hexOut(p, n, hx);
  o[key] = hx;
}
void maskOut(JsonArray a, uint32_t m, size_t len) {
  for (size_t i = 0; i < len && i < 32; i++)
    if (m & (1u << i)) a.add(i);
}
const char* const REG_NAMES[0x1E] = {"CONFIG", "EN_AA", "EN_RXADDR", "SETUP_AW", "SETUP_RETR", "RF_CH", "RF_SETUP", "STATUS",
                                     "OBSERVE_TX", "RPD", nullptr, nullptr, "RX_ADDR_P2", "RX_ADDR_P3", "RX_ADDR_P4", "RX_ADDR_P5",
                                     nullptr, "RX_PW_P0", "RX_PW_P1", "RX_PW_P2", "RX_PW_P3", "RX_PW_P4", "RX_PW_P5", "FIFO_STATUS",
                                     nullptr, nullptr, nullptr, nullptr, "DYNPD", "FEATURE"};
}  // namespace

void regsOut(const RegDump& d, JsonObject o) {
  o["read"] = d.have;
  if (!d.have) return;
  o["after"] = varName(d.var);
  o["ch"] = d.ch;
  o["rate"] = rateName(d.rate);
  o["ok"] = d.bad == 0;
  if (d.bad) { o["wrong"] = d.bad; o["why"] = d.why; }
  JsonObject r = o["regs"].to<JsonObject>();
  char hx[4];
  for (uint8_t i = 0; i < 0x1E; i++) {
    if (!REG_NAMES[i]) continue;
    snprintf(hx, sizeof hx, "%02x", d.v[i]);
    r[REG_NAMES[i]] = hx;
  }
  hexTo(r, "RX_ADDR_P0", d.p0, 5);
  hexTo(r, "RX_ADDR_P1", d.p1, 5);
}

void activityOut(const Activity& a, JsonObject o, int ownWifi, uint16_t dwellUs, uint8_t measure) {
  o["phase"] = a.phase == PH_PRESS ? "press" : "base";
  o["measure"] = measureName(measure);   // rpd: the power detector; noise: promiscuous captures (an RPD-less clone)
  o["silent"] = allSilent(a);            // every channel 0 after the baseline: a deaf receiver
  JsonArray sw = o["sweeps"].to<JsonArray>();
  sw.add(a.sweeps[0]); sw.add(a.sweeps[1]);
  o["dwell_us"] = dwellUs;
  o["threshold_dbm"] = -64;
  JsonArray lv = o["level"].to<JsonArray>(), b = o["base"].to<JsonArray>(), p = o["press"].to<JsonArray>();
  char flags[NCH + 1];
  for (uint8_t c = 0; c < NCH; c++) {
    lv.add(a.level[c]);
    b.add(ratePm(a, PH_BASE, c));
    p.add(ratePm(a, PH_PRESS, c));
    flags[c] = "qbmp"[chFlag(a, c)];
  }
  flags[NCH] = 0;
  o["flags"] = flags;   // per channel: q quiet, b busy either way, m more while pressing, p only while pressing
  uint8_t top[8];
  size_t n = pressChannels(a, top, sizeof top);
  JsonArray t = o["channels"].to<JsonArray>();
  for (size_t i = 0; i < n; i++) {
    JsonObject x = t.add<JsonObject>();
    x["ch"] = top[i];
    x["mhz"] = 2400 + top[i];
    x["flag"] = flagName(chFlag(a, top[i]));
    x["base"] = ratePm(a, PH_BASE, top[i]);
    x["press"] = ratePm(a, PH_PRESS, top[i]);
    uint8_t w = 0;
    for (uint8_t k = 1; k <= 13 && !w; k++)
      if (wifiCovers(k, top[i]) && (k == 1 || k == 6 || k == 11 || k == ownWifi)) w = k;
    if (w) x["wifi"] = w;
    if (bleAdvAt(top[i])) x["ble_adv"] = bleAdvAt(top[i]);
  }
  JsonArray wf = o["wifi"].to<JsonArray>();
  for (uint8_t k : {1, 6, 11}) {
    JsonObject x = wf.add<JsonObject>();
    x["wifi"] = k; x["from"] = wifiCentre(k) - 11; x["to"] = wifiCentre(k) + 11; x["own"] = k == ownWifi;
  }
  if (ownWifi >= 1 && ownWifi <= 14 && ownWifi != 1 && ownWifi != 6 && ownWifi != 11) {
    JsonObject x = wf.add<JsonObject>();
    x["wifi"] = ownWifi; x["from"] = wifiCentre((uint8_t)ownWifi) - 11; x["to"] = wifiCentre((uint8_t)ownWifi) + 11; x["own"] = true;
  }
  JsonArray ba = o["ble_adv"].to<JsonArray>();
  ba.add(2); ba.add(26); ba.add(80);
}

void testOut(const RadioTest& t, JsonObject o) {
  o["done"] = t.done;
  if (!t.done) return;
  char b[320];
  o["ok"] = testSummary(t, b, sizeof b);
  o["text"] = b;
  JsonArray st = o["steps"].to<JsonArray>();
  for (int s = 0; s < N_STEPS; s++) {
    JsonObject x = st.add<JsonObject>();
    uint8_t lv = testStep(t, s, b, sizeof b);
    x["step"] = stepName(s);
    x["label"] = stepLabel(s);
    x["level"] = levelName(lv);
    x["text"] = b;
  }
  if (!t.spi) return;
  JsonObject tx = o["tx"].to<JsonObject>();
  tx["result"] = txName(t.tx.res);
  tx["ch"] = t.txCh;
  tx["us"] = t.tx.us;
  char hx[4];
  snprintf(hx, sizeof hx, "%02x", t.tx.status);
  tx["status"] = hx;
  snprintf(hx, sizeof hx, "%02x", t.tx.fifo);
  tx["fifo_status"] = hx;
  tx["ce"] = t.ce;
  JsonObject rx = o["rx"].to<JsonObject>();
  rx["verdict"] = rxvName(t.rxv);
  rx["wifi"] = t.wifi;
  rx["wifi_channel"] = t.wifiCh;
  rx["from"] = t.rx.from;
  rx["to"] = t.rx.to;
  rx["samples"] = t.rx.samples;
  rx["rpd_hits"] = t.rx.rpdHits;
  rx["noise"] = t.rx.pkts;
  rx["listen_ms"] = t.rx.listenUs / 1000;
  o["measure"] = measureName(measureFor(t.rxv));
}

int kickOpen() {
  if (WiFi.status() != WL_CONNECTED) return -1;
  uint32_t gwIp = (uint32_t)WiFi.gatewayIP();
  if (!gwIp) return -1;
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return -1;
  struct sockaddr_in to;
  memset(&to, 0, sizeof to);
  to.sin_family = AF_INET;
  to.sin_port = htons(9);   // discard
  to.sin_addr.s_addr = gwIp;
  if (connect(fd, (struct sockaddr*)&to, sizeof to) != 0) {
    close(fd);
    return -1;
  }
  return fd;
}

void kickSend(int fd) {
  static uint8_t junk[400];
  if (fd >= 0) send(fd, junk, sizeof junk, MSG_DONTWAIT);   // a full queue just drops it
}

void kickClose(int fd) {
  if (fd >= 0) close(fd);
}

void countsOut(const VarCounts& c, JsonArray a, bool plus) {
  for (uint8_t v = 0; v < V_COUNT; v++)
    for (uint8_t r = 0; r < (plus ? 3 : 2); r++) {
      if (!c.n[0][v][r] && !c.n[1][v][r]) continue;
      JsonObject x = a.add<JsonObject>();
      x["variant"] = varName(v);
      x["label"] = varLabel(v);
      x["rate"] = rateName(r);
      x["base"] = c.n[0][v][r];
      x["press"] = c.n[1][v][r];
      // per 10 s of listening in each window
      x["base_10s"] = c.ms[0] ? (uint32_t)((uint64_t)c.n[0][v][r] * 10000u / c.ms[0]) : 0;
      x["press_10s"] = c.ms[1] ? (uint32_t)((uint64_t)c.n[1][v][r] * 10000u / c.ms[1]) : 0;
    }
}

void rawOut(const RawRing& ring, JsonObject o, uint32_t nowMs, size_t maxRaw) {
  Group g[N_GROUP];
  size_t n = groupRaw(ring, g, N_GROUP);
  JsonArray ga = o["groups"].to<JsonArray>();
  for (size_t i = 0; i < n; i++) {
    JsonObject x = ga.add<JsonObject>();
    x["n"] = g[i].n;
    x["variant"] = varName(g[i].var);
    x["rate"] = rateName(g[i].rate);
    JsonArray ch = x["chs"].to<JsonArray>();
    for (uint8_t c = 0; c < NCH; c++)
      if (g[i].chMask[c >> 3] & (1u << (c & 7))) ch.add(c);
    x["count"] = g[i].count; x["press"] = g[i].press; x["base"] = g[i].base;
    x["stable"] = g[i].stable;
    x["real"] = groupReal(g[i]);
    hexTo(x, "data", g[i].d, g[i].len);
    if (g[i].var == V_XN297) {
      uint8_t d[32];
      xn297Descramble(g[i].d, g[i].len, 5, d);
      hexTo(x, "xn297", d, g[i].len);
    }
    Guess gs;
    if (classify(g[i].d, g[i].len, &gs)) {
      x["kind"] = kindName(gs.kind);
      if (gs.crcOk) x["crc_ok"] = true;
    }
  }
  // the bytes that change between the real groups of each variant and rate
  JsonArray ca = o["changes"].to<JsonArray>();
  for (uint8_t v = 0; v < V_COUNT; v++)
    for (uint8_t r = 0; r < 3; r++) {
      const uint8_t* ps[N_GROUP];
      size_t m = 0, len = 32;
      for (size_t i = 0; i < n; i++)
        if (g[i].var == v && g[i].rate == r && groupReal(g[i])) {
          ps[m++] = g[i].d;
          if (g[i].stable < len) len = g[i].stable;
        }
      if (m < 2) continue;
      JsonObject x = ca.add<JsonObject>();
      x["variant"] = varName(v);
      x["rate"] = rateName(r);
      x["packets"] = m;
      x["len"] = len;
      maskOut(x["bytes"].to<JsonArray>(), changeMask(ps, m, len), len);
    }
  if (!maxRaw) return;
  // the newest captures
  JsonArray ra = o["raw"].to<JsonArray>();
  uint32_t top = ring.next;
  for (uint32_t k = 0; k < N_RAW && ra.size() < maxRaw; k++) {
    if (top < 1 + k) break;
    const Raw& x = ring.r[(top - 1 - k) % N_RAW];
    if (!x.n || x.n != top - 1 - k) continue;
    JsonObject y = ra.add<JsonObject>();
    y["n"] = x.n;
    y["ago_ms"] = nowMs - x.ms;
    y["ch"] = x.ch;
    y["rate"] = rateName(x.rate);
    y["variant"] = varName(x.var);
    y["phase"] = x.phase == PH_PRESS ? "press" : "base";
    y["rpd"] = x.rpd;
    hexTo(y, "data", x.d, x.len);
  }
}

void burstsOut(const BleBursts& b, JsonArray a, uint32_t nowMs, bool all) {
  // bursts first, then (all) the rest by advert count
  const BleDev* order[N_BLE];
  size_t m = 0;
  for (const auto& d : b.d)
    if (d.n && (all || isBurst(b, d, nowMs))) order[m++] = &d;
  for (size_t i = 1; i < m; i++)
    for (size_t j = i; j > 0; j--) {
      const BleDev *x = order[j], *y = order[j - 1];
      bool xb = isBurst(b, *x, nowMs), yb = isBurst(b, *y, nowMs);
      bool before = xb != yb ? xb : (uint32_t)x->cnt[1] * 4 + x->cnt[0] > (uint32_t)y->cnt[1] * 4 + y->cnt[0];
      if (!before) break;
      order[j] = y; order[j - 1] = x;
    }
  for (size_t i = 0; i < m; i++) {
    const BleDev& d = *order[i];
    JsonObject x = a.add<JsonObject>();
    char mac[18];
    bleadv::macStr(d.mac, mac);
    x["n"] = d.n;
    x["mac"] = mac;
    x["random"] = d.addrType != 0;
    x["rssi"] = d.rssi;
    x["rssi_max"] = d.rssiMax;
    x["base"] = d.cnt[0];
    x["press"] = d.cnt[1];
    x["base_10s"] = rate10s(b, d, PH_BASE, nowMs);
    x["press_10s"] = rate10s(b, d, PH_PRESS, nowMs);
    x["burst"] = isBurst(b, d, nowMs);
    x["new"] = d.cnt[0] == 0 && d.cnt[1] > 0;
    x["ago_ms"] = nowMs - d.last;
    hexTo(x, "data", d.data, d.len);
    bleadv::Advert av;
    memset(&av, 0, sizeof av);
    av.len = d.len;
    memcpy(av.data, d.data, d.len);
    uint16_t company;
    const uint8_t* p;
    size_t pn;
    if (bleadv::manufacturer(av, &company, &p, &pn)) {
      char c[8];
      snprintf(c, sizeof c, "%04x", company);
      x["company"] = c;
      hexTo(x, "mfr", p, pn);
    }
    size_t pos = 0;
    bleadv::Ad ad;
    while (bleadv::next(av.data, av.len, &pos, &ad))
      if (ad.type == 0x16 && ad.n >= 2) {
        char u[8];
        snprintf(u, sizeof u, "%04x", bleadv::le16(ad.p));
        x["uuid"] = u;
        hexTo(x, "svc", ad.p + 2, ad.n - 2);
        break;
      }
    char nm[32];
    if (bleadv::name(av, nm, sizeof nm)) x["name"] = nm;
    JsonArray pl = x["payloads"].to<JsonArray>();
    char hx[65];
    const uint8_t* ps[4];
    size_t len = 31;
    for (uint8_t k = 0; k < d.np; k++) {
      hexOut(d.pl[k], d.plen[k], hx);
      pl.add(hx);
      ps[k] = d.pl[k];
      if (d.plen[k] < len) len = d.plen[k];
    }
    maskOut(x["changes"].to<JsonArray>(), changeMask(ps, d.np, len), len);
  }
}

void layoutOut(const Layout& l, JsonObject o) {
  o["len"] = l.len;
  maskOut(o["same"].to<JsonArray>(), l.same, l.len);
  maskOut(o["cmd"].to<JsonArray>(), l.cmd, l.len);
  o["counter"] = l.counter;
  o["id_from"] = l.idFrom;
  o["id_len"] = l.idLen;
  o["check"] = checkName(l.check);
  if (l.check) { o["check_from"] = l.checkFrom; o["check_at"] = l.checkAt; }
}

}  // namespace dg
}  // namespace lr
}  // namespace gw

#endif  // GW_WITH_LIGHTREMOTE
