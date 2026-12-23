// Native tests of the EFR32 second radio's portable parts (PROTOCOL.md 14): the ESP32's protocol code
// (efr_link) against the EFR32 firmware's own (efr32/src, compiled here for x86 with its host HAL), the
// XMODEM-CRC sender against a simulated Gecko bootloader, the banner, the ASH/HDLC detection, .gbl
// checks, the spectrum, and the Light remotes module's EFR32 backend (lr_radio). Run by run.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "../ZigmonGateway/core_ghlogic.h"
#include "../ZigmonGateway/efr_boot.h"
#include "../ZigmonGateway/efr_update.h"
#include "../ZigmonGateway/efr32_fw.h"   // EFR32_FW_VERSION: the radio image in efr32/dist
#include "../ZigmonGateway/efr_link.h"
#include "../ZigmonGateway/efr_spectrum.h"
#include "../ZigmonGateway/lr_model.h"
#include "../ZigmonGateway/lr_proto.h"
#include "../ZigmonGateway/lr_radio.h"

extern "C" {
#include "../../efr32/src/zr_app.h"
#include "../../efr32/src/zr_ext.h"
#include "../../efr32/src/zr_frame.h"
#include "../../efr32/src/zr_proto.h"
#include "../../efr32/tests/host_hal.h"
}

using namespace gw;

static int g_fail = 0, g_pass = 0;
#define CHECK(c)                                                         \
  do {                                                                   \
    if (c) g_pass++;                                                     \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } \
  } while (0)

// ---- the two sides agree -----------------------------------------------------------------------------
static void testConstants() {
  printf("efr_link.h and efr32/src/zr_proto.h agree\n");
  CHECK(efr::BAUD == ZR_BAUD && efr::MAX_PAYLOAD == ZR_MAX_PAYLOAD && efr::MAX_WIRE == ZR_MAX_WIRE);
  CHECK(efr::PROTO_VERSION == ZR_PROTO_VERSION && efr::INFO_LEN + efr::INFO_EXT2_LEN + efr::INFO_EXT3_LEN + efr::INFO_EXT4_LEN == ZR_INFO_LEN && efr::TIMEOUT_MS == ZR_TIMEOUT_MS);
  CHECK(efr::INFO_BASE_LEN == ZR_INFO_BASE_LEN && efr::SELFTEST == ZR_SELFTEST && efr::SELFTEST_LEN == ZR_SELFTEST_LEN &&
        efr::TX_UNSET == ZR_TX_UNSET);
  CHECK(efr::PING == ZR_PING && efr::INFO == ZR_INFO && efr::SET_RADIO == ZR_SET_RADIO && efr::STOP == ZR_STOP && efr::UART == ZR_UART);
  CHECK(efr::BLE_SCAN == ZR_BLE_SCAN && efr::BLE_ADV == ZR_BLE_ADV && efr::BLE_ADV_STOP == ZR_BLE_ADV_STOP);
  CHECK(efr::GFSK_CFG == ZR_GFSK_CFG && efr::GFSK_RX == ZR_GFSK_RX && efr::GFSK_TX == ZR_GFSK_TX && efr::ENERGY == ZR_ENERGY);
  CHECK(efr::EV_BOOT == ZR_EV_BOOT && efr::EV_ADV == ZR_EV_ADV && efr::EV_TXDONE == ZR_EV_TXDONE && efr::EV_GFSK == ZR_EV_GFSK &&
        efr::EV_ENERGY == ZR_EV_ENERGY && efr::EV_LOG == ZR_EV_LOG);
  CHECK(efr::ST_UNKNOWN == ZR_ST_UNKNOWN && efr::ST_RADIO == ZR_ST_RADIO && efr::CAP_TEMP == ZR_CAP_TEMP && efr::CAP_FLOW == ZR_CAP_FLOW);
  CHECK(efr::CH_MAX == ZR_CH_MAX && efr::MAX_FILTERS == ZR_MAX_FILTERS && efr::MAX_GFSK_CH == ZR_MAX_GFSK_CH &&
        efr::MAX_GFSK_LEN == ZR_MAX_GFSK_LEN && efr::ADV_SLOTS == ZR_ADV_SLOTS && efr::MAX_ADV_DATA == ZR_MAX_ADV_DATA);
  CHECK(efr::DISC_HZ_RX == ZR_DISC_HZ_RX && efr::DISC_HZ_TX == ZR_DISC_HZ_TX && efr::DISC_HZ_CTS == ZR_DISC_HZ_CTS &&
        efr::DISC_HZ_RTS == ZR_DISC_HZ_RTS);
}

static void testFramesCross() {
  printf("frames: the ESP32's and the EFR32's encoders and decoders are each other's inverse\n");
  srand(11);
  for (int t = 0; t < 3000; t++) {
    uint8_t p[efr::MAX_PAYLOAD], w1[efr::MAX_WIRE], w2[ZR_MAX_WIRE];
    size_t n = (size_t)(rand() % (efr::MAX_PAYLOAD + 1));
    for (size_t i = 0; i < n; i++) p[i] = (uint8_t)(rand() % 3 ? rand() : 0);
    uint8_t type = (uint8_t)rand(), seq = (uint8_t)rand();
    size_t a = efr::frameBuild(type, seq, p, n, w1, sizeof w1);
    size_t b = zr_frame_build(type, seq, p, n, w2, sizeof w2);
    CHECK(a == b && a && memcmp(w1, w2, a) == 0);
    zr_rx_t rx;
    zr_rx_init(&rx);
    zr_frame_t f;
    bool got = false;
    for (size_t i = 0; i < a; i++) got = zr_rx_byte(&rx, w1[i], &f);
    CHECK(got && f.type == type && f.seq == seq && f.len == n && memcmp(f.payload, p, n) == 0);
    efr::Decoder d;
    efr::Frame g;
    got = false;
    for (size_t i = 0; i < b; i++) got = d.feed(w2[i], g);
    CHECK(got && g.type == type && g.seq == seq && g.len == n && memcmp(g.payload, p, n) == 0);
  }
  CHECK(efr::crc16((const uint8_t*)"123456789", 9) == 0x29B1);
  efr::Decoder d;
  efr::Frame g;
  const uint8_t junk[] = {0x7E, 0xC1, 0x02, 0x0B, 0x0A, 0x52, 0x7E, 0x00};
  for (uint8_t b : junk) CHECK(!d.feed(b, g));
  CHECK(d.bad() == 1 && d.zeros() == 1);
}

// ---- the ESP32 driving the EFR32 firmware's protocol code (zr_app.c with the host HAL) -------------------
static uint8_t g_seq = 0;
static std::vector<efr::Frame> g_in;
static void pump() {   // what the EFR32 sent, decoded by the ESP32's decoder
  static efr::Decoder dec;
  efr::Frame f;
  for (size_t i = 0; i < H.outN; i++)
    if (dec.feed(H.out[i], f)) g_in.push_back(f);
  H.outN = 0;
}
static const efr::Frame* req(uint8_t type, const uint8_t* p, size_t n) {
  uint8_t w[efr::MAX_WIRE];
  size_t m = efr::frameBuild(type, g_seq++, p, n, w, sizeof w);
  for (size_t i = 0; i < m; i++) zr_uart_byte(w[i]);
  g_in.clear();
  pump();
  for (const auto& f : g_in)
    if (f.type == efr::answerOf(type) && f.seq == (uint8_t)(g_seq - 1)) {
      CHECK(!efr::isEvent(f.type));   // (1.5.2) the gateway's reader would take it for an event: the call never sees it
      return &f;
    }
  return nullptr;
}
static void tickMs(uint32_t ms) {
  for (uint32_t i = 0; i < ms; i++) { H.now++; zr_poll(); }
  pump();
}

static void testEndToEnd() {
  printf("end to end: the ESP32's requests into the EFR32 firmware's logic, its events back\n");
  memset(&H, 0, sizeof H);
  H.now = 5000;
  g_in.clear();
  zr_init();
  pump();
  efr::Boot boot;
  CHECK(g_in.size() == 1 && g_in[0].type == efr::EV_BOOT && efr::parseBoot(g_in[0].payload, g_in[0].len, &boot));
  CHECK(boot.ver[0] == ZR_VER_MAJOR && boot.pins[0] == 0x06 && boot.pins[1] == 0x05);
  const efr::Frame* a = req(efr::INFO, nullptr, 0);
  efr::Info info;
  CHECK(a && efr::parseInfo(a->payload, a->len, &info));
  CHECK(info.proto == 1 && info.tempC10 == 315 && info.flashKb == 3200 && (info.caps & efr::CAP_BLE_RX) && info.pins[3] == 0x03);
  // (1.0.1) no power set yet: "not set", never shown as a number; the extension read
  CHECK(info.txDdbm == efr::TX_UNSET && !efr::txKnown(info.txDdbm));
  CHECK(info.hasExt && info.cpuMhz == 39 && info.hfxo == 3 && info.bootBasepri == 0x60 && info.rssiValid == 1234 &&
        info.railEvents == 77 && info.txActual == 100 && info.lastError == 0x05000003u);
  CHECK(std::string(efr::railStep((uint8_t)(info.lastError >> 24))) == "RAIL_ConfigChannels");
  // (ZIGMon radio 1.1.5) the fourth extension: the memory; a 1.1.4 radio (no fourth) has none
  CHECK(info.hasMem && info.ramKb == 512 && info.ramUsed == 61234 && info.stackSize == 4096 && info.stackFree == 3000 &&
        info.imageBytes == 98765);
  {
    std::vector<uint8_t> v114(a->payload, a->payload + a->len - efr::INFO_EXT4_LEN);
    efr::Info i4;
    CHECK(efr::parseInfo(v114.data(), v114.size(), &i4) && i4.hasExt2 && !i4.hasMem);
  }
  // a 1.0.0 radio: the base only, RAIL's minimum (0x8000, "-3276.8 dBm") for its power
  {
    std::vector<uint8_t> old(a->payload, a->payload + 1 + efr::INFO_BASE_LEN);
    old[13] = 0x00; old[14] = 0x80;
    efr::Info oi;
    CHECK(efr::parseInfo(old.data(), old.size(), &oi) && !oi.hasExt && oi.txDdbm == efr::TX_UNSET && oi.flashKb == 3200);
    CHECK(!efr::parseInfo(old.data(), old.size() - 1, &oi));
  }
  CHECK(efr::txKnown(100) && efr::txKnown(-300) && !efr::txKnown((int16_t)0x8000));
  // (1.0.1) the radio self-test, through the EFR32 firmware's logic
  {
    uint8_t q[4];
    size_t qn = efr::buildSelfTest(40, 1000, q, sizeof q);
    CHECK(qn == 3 && efr::buildSelfTest(84, 1000, q, sizeof q) == 0 && efr::buildSelfTest(40, 2000, q, sizeof q) == 0);
    const efr::Frame* t = req(efr::SELFTEST, q, qn);
    efr::SelfTest st;
    CHECK(t && efr::parseSelfTest(t->payload, t->len, &st) && st.valid == 4000 && st.rssiMax == -41 && st.txDone == 1);
    char v[160];
    efr::selfTestVerdict(st, &info, v, sizeof v);
    CHECK(v[0] == 0);
    efr::SelfTest deaf = st;
    deaf.valid = 0;
    efr::selfTestVerdict(deaf, &info, v, sizeof v);
    CHECK(strstr(v, "no valid RSSI") && strstr(v, "our radio set-up"));
    deaf = st;
    deaf.txDone = 0;
    efr::selfTestVerdict(deaf, &info, v, sizeof v);
    CHECK(strstr(v, "no TX done event"));
    efr::Info bad = info;
    bad.railInit = 3;
    bad.lastError = 0x03000001u;
    efr::selfTestVerdict(st, &bad, v, sizeof v);
    CHECK(strstr(v, "step 3") && strstr(v, "RAIL_ConfigTxPower"));
    // (ZIGMon radio 1.0.2) the steps by name, a RAIL status (an sl_status_t) decoded: what the board showed as
    // "RAIL_StartRx 33" is RAIL_STATUS_INVALID_PARAMETER (0x21), and the set-up's step 4 RAIL_BLE_Init
    CHECK(t && t->len == 1 + efr::SELFTEST_LEN + efr::SELFTEST_EXT_LEN && st.hasExt && st.rxStep == 0 && st.txStep == 0);
    CHECK(std::string(efr::railStep(4)) == "RAIL_BLE_Init" && std::string(efr::railStep(10)) == "RAIL_BLE_ConfigPhy1MbpsViterbi" &&
          std::string(efr::railStep(12)) == "RAIL_BLE_ConfigChannelRadioParams" && std::string(efr::railStep(14)) == "RAIL_Init" &&
          std::string(efr::railStep(efr::STEP_LAST + 1)) == "");
    CHECK(efr::STEP_CONFIG_CHANNELS == ZR_STEP_CONFIG_CHANNELS && efr::STEP_START_RX == ZR_STEP_START_RX && efr::STEP_BLE_PHY == ZR_STEP_BLE_PHY &&
          efr::STEP_RAIL_INIT == ZR_STEP_RAIL_INIT && efr::STEP_LAST == ZR_STEP_SCHEDULE_RX && efr::SELFTEST_EXT_LEN == ZR_SELFTEST_EXT_LEN);
    CHECK(std::string(efr::railStatusName(33)) == "invalid parameter" && std::string(efr::railStatusName(0x0E)) == "not available" &&
          std::string(efr::railStatusName(2)) == "invalid state" && std::string(efr::railStatusName(0x77)) == "unknown status");
    char e[80];
    efr::railErrorText(0x08000021u, e, sizeof e);
    CHECK(std::string(e) == "RAIL_StartRx: invalid parameter (0x21)");
    efr::railErrorText(0x0A00000Eu, e, sizeof e);
    CHECK(std::string(e) == "RAIL_BLE_ConfigPhy1MbpsViterbi: not available (0x0E)");
    efr::railErrorText(0, e, sizeof e);
    CHECK(e[0] == 0);
    efr::SelfTest refused = st;
    refused.rxStatus = 0x21;
    refused.rxStep = efr::STEP_START_RX;
    efr::selfTestVerdict(refused, &info, v, sizeof v);
    CHECK(strstr(v, "RAIL_StartRx was refused (invalid parameter, 0x21)"));
    refused = st;
    refused.txStatus = 0xFF;
    refused.txStep = efr::STEP_BLE_PHY;
    efr::selfTestVerdict(refused, &info, v, sizeof v);
    CHECK(strstr(v, "BLE PHY did not load at RAIL_BLE_ConfigPhy1MbpsViterbi"));
    bad.railInit = 4;
    bad.lastError = 0x0400000Eu;
    efr::selfTestVerdict(st, &bad, v, sizeof v);
    CHECK(strstr(v, "step 4 (RAIL_BLE_Init)") && strstr(v, "not available (0x0E)"));
    // a 1.0.1 radio's answer: no steps
    std::vector<uint8_t> old(t->payload, t->payload + 1 + efr::SELFTEST_LEN);
    efr::SelfTest ot;
    CHECK(efr::parseSelfTest(old.data(), old.size(), &ot) && !ot.hasExt && ot.rxStep == 0 && ot.valid == 4000);
  }
  // (1.0.1) the link's counters: requests while it starts are not losses
  {
    efr::LinkStats ls;
    for (int i = 0; i < 4; i++) ls.count(true, i == 3);
    for (int i = 0; i < 20; i++) ls.count(false, i != 7);
    CHECK(ls.bootRequests == 4 && ls.bootTimeouts == 3 && ls.requests == 20 && ls.timeouts == 1);
    efr::PingStats ps;
    ps.add(true, 900, false);
    ps.add(true, 2100, true);
    ps.add(false, 0, true);
    CHECK(ps.sent == 3 && ps.answered == 2 && ps.retried == 2 && ps.minUs == 900 && ps.maxUs == 2100 && ps.avgUs() == 1500);
  }
  char pn[6];
  efr::pinName(info.pins[1], pn);
  CHECK(std::string(pn) == "PA05");
  efr::pinName(0x2B, pn);
  CHECK(std::string(pn) == "PC11");
  efr::pinName(efr::PIN_NONE, pn);
  CHECK(std::string(pn) == "-");
  // BLE scan with a filter, an advert heard, parsed on the ESP32
  efr::BleScan s = {};
  s.on = true; s.chmask = 7; s.dwellMs = 25; s.rssiMin = -100; s.dedupMs = 0; s.nf = 1; s.flen[0] = 2;
  s.fpre[0][0] = 0xA4; s.fpre[0][1] = 0xC1;
  uint8_t buf[256];
  size_t n = efr::buildBleScan(s, buf, sizeof buf);
  a = req(efr::BLE_SCAN, buf, n);
  CHECK(a && a->payload[0] == efr::ST_OK);
  uint8_t pdu[40] = {0x40, 6 + 3, 0x56, 0x34, 0x12, 0x38, 0xC1, 0xA4, 0x02, 0x01, 0x06};
  g_in.clear();
  zr_on_ble(39, ZR_PHY_1M, 0, -48, pdu, 11);
  pump();
  efr::Adv adv;
  CHECK(g_in.size() == 1 && efr::parseAdv(g_in[0].payload, g_in[0].len, &adv));
  CHECK(adv.ch == 39 && adv.rssi == -48 && adv.randomAddr && adv.pduType == 0 && adv.mac[0] == 0xA4 && adv.mac[5] == 0x56 && adv.n == 3);
  // GFSK: an nRF24 configuration through lr::nrfAsGfsk, a packet back
  lr::GfskCfg c;
  uint8_t lead, extra;
  const uint8_t addr[5] = {0x11, 0x22, 0x33, 0x44, 0x55};
  CHECK(lr::nrfAsGfsk(lr::RATE_2M, 5, addr, 10, &c, &lead, &extra));
  efr::GfskCfgReq gc = {c.rate, c.dev, c.syncBits, c.sync, c.len, c.flags, c.preamble};
  n = efr::buildGfskCfg(gc, buf, sizeof buf);
  a = req(efr::GFSK_CFG, buf, n);
  CHECK(a && a->payload[0] == efr::ST_OK && H.cfg.rate == ZR_RATE_2M && H.cfg.sync == 0x55443322u && H.cfg.len == 11);
  const uint8_t chs[] = {2, 40, 80};
  n = efr::buildGfskRx(5, chs, 3, buf, sizeof buf);
  a = req(efr::GFSK_RX, buf, n);
  CHECK(a && a->payload[0] == efr::ST_OK);
  uint8_t pkt[11] = {0x11, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  g_in.clear();
  zr_on_gfsk(40, -70, pkt, 11);
  pump();
  efr::Gfsk gp;
  CHECK(g_in.size() == 1 && efr::parseGfsk(g_in[0].payload, g_in[0].len, &gp) && gp.ch == 40 && gp.n == 11 && gp.data[0] == 0x11);
  // a send, its TX done
  n = efr::buildGfskTx(3, 0, chs, 3, pkt, 11, buf, sizeof buf);
  a = req(efr::GFSK_TX, buf, n);
  CHECK(a && a->payload[0] == efr::ST_OK);
  tickMs(1);
  efr::TxDone td;
  bool sawDone = false;
  for (const auto& f : g_in)
    if (f.type == efr::EV_TXDONE && efr::parseTxDone(f.payload, f.len, &td)) sawDone = td.kind == 3 && td.sent == 3 && td.status == 0;
  CHECK(sawDone && H.gfskTx == 9);
  // the energy sweep of the Zigbee channels, into the spectrum
  n = efr::buildEnergy(true, 5, 80, 5, 500, 0, buf, sizeof buf);
  a = req(efr::ENERGY, buf, n);
  CHECK(a && a->payload[0] == efr::ST_OK);
  tickMs(1);
  efr::Energy e;
  bool sawE = false;
  for (const auto& f : g_in)
    if (f.type == efr::EV_ENERGY) sawE = efr::parseEnergy(f.payload, f.len, &e);
  CHECK(sawE && e.n == 16 && e.start == 5 && e.step == 5);
  efr::Spectrum sp;
  sp.clear();
  sp.add(e, 100);
  CHECK(sp.zigbee(17) == -60 && sp.zigbee(11) == -95 && sp.bestZigbee() == 15);
  // (ZIGMon radio 1.0.2) the whole band, as the gateway asks for it (0..83, 1 MHz): every bin of the spectrum and of
  // each waterfall row filled, every Zigbee channel measured (1.0.1 on the board: nothing from 2440 MHz up)
  n = efr::buildEnergy(true, 0, efr::CH_MAX, 1, 400, 1000, buf, sizeof buf);
  a = req(efr::ENERGY, buf, n);
  CHECK(a && a->payload[0] == efr::ST_OK);
  sp.clear();
  for (int sweep = 0; sweep < 3; sweep++) {
    H.energyCalls = 0;
    g_in.clear();
    tickMs(1000);
    sawE = false;
    for (const auto& f : g_in)
      if (f.type == efr::EV_ENERGY && efr::parseEnergy(f.payload, f.len, &e)) { sawE = true; sp.add(e, 200 + sweep); }
    CHECK(sawE && e.n == efr::Spectrum::BINS && e.start == 0 && e.step == 1 && H.energyCalls == efr::Spectrum::BINS);
  }
  int filled = 0, wfFilled = 0;
  for (uint8_t b = 0; b < efr::Spectrum::BINS; b++) {
    filled += sp.level(b) > efr::Spectrum::FLOOR && sp.now(b) > efr::Spectrum::FLOOR;
    for (uint8_t r = 0; r < sp.rows(); r++) wfFilled += sp.cell(r, b) > efr::Spectrum::FLOOR;
  }
  CHECK(filled == efr::Spectrum::BINS && sp.rows() == 3 && wfFilled == 3 * efr::Spectrum::BINS);
  for (uint8_t ch = 11; ch <= 26; ch++) CHECK(sp.zigbee(ch) > efr::Spectrum::FLOOR);
  CHECK(sp.zigbee(26) == -95 && sp.wifi(13) == -95 && sp.level(83) == -95);
  n = efr::buildEnergy(false, 0, 0, 1, 400, 0, buf, sizeof buf);
  a = req(efr::ENERGY, buf, n);
  CHECK(a && a->payload[0] == efr::ST_OK);
  // radio settings; a bad request answered with its status
  n = efr::buildSetRadio(80, 0, buf, sizeof buf);
  a = req(efr::SET_RADIO, buf, n);
  CHECK(a && a->payload[0] == efr::ST_OK && (int16_t)(a->payload[1] | a->payload[2] << 8) == 80);
  uint8_t bad[] = {9};
  a = req(efr::UART, bad, 1);
  CHECK(a && a->payload[0] == efr::ST_BAD_ARG);
  CHECK(std::string(efr::statusName(efr::ST_BAD_ARG)) == "bad argument" && std::string(efr::statusName(-1)) == "no answer");
  // builders refuse what the EFR32 would refuse
  efr::BleAdv ba = {};
  ba.slot = 2; ba.chmask = 7;
  CHECK(efr::buildBleAdv(ba, buf, sizeof buf) == 0);
  ba.slot = 0; ba.n = 32;
  CHECK(efr::buildBleAdv(ba, buf, sizeof buf) == 0);
  CHECK(efr::buildGfskRx(5, (const uint8_t[]){84}, 1, buf, sizeof buf) == 0);
  CHECK(efr::buildEnergy(true, 10, 5, 1, 500, 0, buf, sizeof buf) == 0);
  CHECK(efr::buildEnergy(false, 0, 0, 0, 0, 0, buf, sizeof buf) == 8);
  CHECK(efr::lostBetween(4, 5) == 0 && efr::lostBetween(250, 3) == 8);
}

// ---- the Gecko bootloader, simulated -----------------------------------------------------------------------
struct GeckoSim {
  enum { MENU, RX } st = MENU;
  std::string out;                // what it printed / sent
  std::vector<uint8_t> got;       // the file received
  uint8_t pk[133];
  size_t pn = 0;
  uint8_t expect = 1;
  uint32_t lastC = 0;
  int nakBlock = 3, dropAckBlock = 5, garbleBlock = 7;   // faults, once each
  bool menuShown = false;
  int uploads = 0;
  void menu() {
    out += "\r\nGecko Bootloader v2.04.02\r\n1. upload gbl\r\n2. run\r\n3. ebl info\r\nBL > ";
    menuShown = true;
  }
  void byte(uint8_t b, uint32_t now) {
    if (st == MENU) {
      if (b == '\r' || b == '\n') menu();
      else if (b == '1') { out += "1\r\nbegin upload\r\n"; st = RX; got.clear(); expect = 1; pn = 0; lastC = now; out += 'C'; }
      return;
    }
    if (pn == 0 && b == efr::Xmodem::EOT) {
      out += (char)efr::Xmodem::ACK;
      st = MENU;
      uploads++;
      efr::GblInfo gi;
      // the bootloader's parser checks the file: here our own check stands in for it
      const char* why = efr::gblCheck(got.data(), got.size(), &gi);
      size_t real = got.size();
      // the padding after END: drop it as the parser does (it stops at END)
      (void)real;
      out += why && strstr(why, "CRC") ? "\r\nSerial upload aborted\r\nError 0x0F\r\n" : "\r\nSerial upload complete\r\n";
      menu();
      return;
    }
    pk[pn++] = b;
    if (pn < 133) return;
    pn = 0;
    bool ok = pk[0] == efr::Xmodem::SOH && (uint8_t)(pk[1] + pk[2]) == 0xFF;
    uint16_t c = efr::Xmodem::crc(pk + 3, 128);
    ok = ok && pk[131] == (uint8_t)(c >> 8) && pk[132] == (uint8_t)c;
    if (ok && pk[1] == expect && pk[1] == garbleBlock) { garbleBlock = -1; ok = false; }
    if (!ok || (pk[1] == expect && pk[1] == nakBlock)) {
      if (pk[1] == nakBlock) nakBlock = -1;
      out += (char)efr::Xmodem::NAK;
      return;
    }
    if (pk[1] == (uint8_t)(expect - 1)) { out += (char)efr::Xmodem::ACK; return; }   // a repeat of the last one
    if (pk[1] != expect) { out += (char)efr::Xmodem::CAN; out += (char)efr::Xmodem::CAN; st = MENU; return; }
    got.insert(got.end(), pk + 3, pk + 131);
    expect++;
    if (pk[1] == dropAckBlock) { dropAckBlock = -1; return; }   // the ACK is lost on the line
    out += (char)efr::Xmodem::ACK;
  }
  void tick(uint32_t now) {
    if (st == RX && got.empty() && pn == 0 && now - lastC >= 1000) { out += 'C'; lastC = now; }
  }
};

// a GBL like gbl.py writes it (HEADER, APPLICATION, PROG, END)
static std::vector<uint8_t> makeGbl(size_t imageLen, uint32_t addr, uint32_t appType, const char* product, bool bootloaderTag = false,
                                    uint32_t appVersion = 0x00010000) {
  std::vector<uint8_t> g;
  auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) g.push_back((uint8_t)(v >> (8 * i))); };
  u32(0x03A617EB); u32(8); u32(0x03000000); u32(0);
  u32(0xF40A0AF4); u32(28); u32(appType); u32(appVersion); u32(0);
  char pid[16] = {0};
  strncpy(pid, product, 16);
  g.insert(g.end(), pid, pid + 16);
  if (bootloaderTag) { u32(0xF50909F5); u32(12); u32(1); u32(0); u32(0); }
  u32(0xFE0101FE); u32((uint32_t)(4 + imageLen)); u32(addr);
  for (size_t i = 0; i < imageLen; i++) g.push_back((uint8_t)(i * 13 + 7));
  u32(0xFC0404FC); u32(4);
  u32(efr::crc32(g.data(), g.size()));
  return g;
}

static void testGbl() {
  printf(".gbl checks: kinds, CRC, refusals\n");
  efr::GblInfo gi;
  auto z = makeGbl(5000, 0x08006000, 4, "ZIGMon radio");
  CHECK(efr::gblCheck(z.data(), z.size(), &gi) == nullptr && gi.kind == efr::GBL_ZIGMON && gi.start == 0x08006000 &&
        gi.progBytes == 5000 && !gi.signedImage);
  auto zb = makeGbl(300000, 0x08006000, 1, "");
  CHECK(efr::gblCheck(zb.data(), zb.size(), &gi) == nullptr && gi.kind == efr::GBL_ZIGBEE && std::string(efr::gblKindName(gi.kind)) == "zigbee");
  auto bl = makeGbl(100, 0x08006000, 1, "", true);
  const char* why = efr::gblCheck(bl.data(), bl.size(), &gi);
  CHECK(why && strstr(why, "bootloader upgrade") && gi.bootloaderUpgrade);
  auto low = makeGbl(100, 0x08000000, 1, "");
  why = efr::gblCheck(low.data(), low.size(), &gi);
  CHECK(why && strstr(why, "below the application"));
  auto dmg = z;
  dmg[200] ^= 4;
  why = efr::gblCheck(dmg.data(), dmg.size(), &gi);
  CHECK(why && strstr(why, "CRC"));
  why = efr::gblCheck(z.data(), z.size() - 3, &gi);
  CHECK(why != nullptr);
  CHECK(efr::gblCheck((const uint8_t*)"hello world, not a gbl", 22, &gi) != nullptr);
  CHECK(efr::crc32((const uint8_t*)"123456789", 9) == 0xCBF43926u);
  // the real one, when built (efr32/dist)
  FILE* f = fopen(ESP_TESTS_DIR "/../../efr32/dist/zigmon-radio-" EFR32_FW_VERSION ".gbl", "rb");
  if (f) {
    std::vector<uint8_t> d(200000);
    size_t n = fread(d.data(), 1, d.size(), f);
    fclose(f);
    CHECK(efr::gblCheck(d.data(), n, &gi) == nullptr && gi.kind == efr::GBL_ZIGMON && gi.appVersion == ((uint32_t)ZR_VER_MAJOR << 16 | ZR_VER_MINOR << 8 | ZR_VER_PATCH) &&
          std::string(gi.product) == "ZIGMon radio");
    printf("  efr32/dist/zigmon-radio-%s.gbl: %zu bytes, OK\n", EFR32_FW_VERSION, n);
  }
}

static void testXmodem() {
  printf("XMODEM-CRC against a simulated Gecko bootloader: menu, 'C', blocks, NAK, a lost ACK, a garbled block, EOT\n");
  auto img = makeGbl(40000, 0x08006000, 4, "ZIGMon radio");
  GeckoSim bl;
  uint32_t now = 0;
  bl.byte('\r', now);
  efr::Banner b;
  efr::parseBanner(bl.out.c_str(), &b);
  CHECK(b.gecko && b.menu && b.prompt && std::string(b.version) == "2.04.02");
  bl.out.clear();
  bl.byte('1', now);
  efr::Xmodem x;
  x.begin(img.data(), img.size(), now);
  CHECK(x.state() == efr::Xmodem::WAIT_C && x.blocks() == (img.size() + 127) / 128);
  uint8_t out[efr::Xmodem::PACKET];
  size_t seen = 0;
  for (int step = 0; step < 200000 && x.state() != efr::Xmodem::DONE && x.state() != efr::Xmodem::FAILED; step++) {
    now += 1;
    bl.tick(now);
    while (seen < bl.out.size()) {
      size_t k = x.onByte((uint8_t)bl.out[seen++], now, out);
      for (size_t i = 0; i < k; i++) bl.byte(out[i], now);
    }
    size_t k = x.tick(now, out);
    for (size_t i = 0; i < k; i++) bl.byte(out[i], now);
  }
  CHECK(x.state() == efr::Xmodem::DONE);
  CHECK(x.retries() >= 3);   // the NAK, the garbled block, the lost ACK's timeout
  CHECK(bl.got.size() >= img.size() && memcmp(bl.got.data(), img.data(), img.size()) == 0);
  for (size_t i = img.size(); i < bl.got.size(); i++) CHECK(bl.got[i] == 0xFF);
  CHECK(x.sentBytes() == img.size());
  uint32_t code = 1;
  CHECK(efr::parseUploadResult(bl.out.c_str(), &code) == efr::UP_COMPLETE);
  // a damaged file: the bootloader aborts; its code is read
  auto bad = img;
  bad[1000] ^= 1;
  GeckoSim b2;
  b2.nakBlock = b2.dropAckBlock = b2.garbleBlock = -1;
  b2.byte('1', 0);
  efr::Xmodem x2;
  x2.begin(bad.data(), bad.size(), 0);
  seen = 0;
  now = 0;
  for (int step = 0; step < 100000 && x2.state() != efr::Xmodem::DONE && x2.state() != efr::Xmodem::FAILED; step++) {
    now++;
    while (seen < b2.out.size()) {
      size_t k = x2.onByte((uint8_t)b2.out[seen++], now, out);
      for (size_t i = 0; i < k; i++) b2.byte(out[i], now);
    }
  }
  CHECK(x2.state() == efr::Xmodem::DONE);
  CHECK(efr::parseUploadResult(b2.out.c_str(), &code) == efr::UP_ABORTED && code == 0x0F);
  // no 'C' at all: a timeout; a checksum-mode NAK: refused; CAN CAN: cancelled
  efr::Xmodem x3;
  x3.begin(img.data(), img.size(), 0);
  CHECK(x3.tick(efr::Xmodem::START_TIMEOUT_MS + 1, out) == 0 && x3.state() == efr::Xmodem::FAILED);
  x3.begin(img.data(), img.size(), 0);
  x3.onByte(efr::Xmodem::NAK, 1, out);
  CHECK(x3.state() == efr::Xmodem::FAILED && strstr(x3.error(), "checksum"));
  x3.begin(img.data(), img.size(), 0);
  CHECK(x3.onByte('C', 1, out) == efr::Xmodem::PACKET && out[0] == efr::Xmodem::SOH && out[1] == 1 && out[2] == 254);
  x3.onByte(efr::Xmodem::CAN, 2, out);
  CHECK(x3.state() == efr::Xmodem::SENDING);
  x3.onByte(efr::Xmodem::CAN, 3, out);
  CHECK(x3.state() == efr::Xmodem::FAILED);
  // a receiver that never answers a block: 10 retries, then failed
  x3.begin(img.data(), img.size(), 0);
  x3.onByte('C', 0, out);
  uint32_t t = 0;
  int resends = 0;
  while (x3.state() == efr::Xmodem::SENDING) { t += efr::Xmodem::ACK_TIMEOUT_MS; if (x3.tick(t, out)) resends++; }
  CHECK(resends == efr::Xmodem::MAX_RETRIES && x3.state() == efr::Xmodem::FAILED);
  // more than 255 blocks: the block number wraps
  auto big = makeGbl(40000, 0x08006000, 4, "ZIGMon radio");
  CHECK(big.size() / 128 > 255);
}

static void testDetect() {
  printf("what runs on the EFR32: the bootloader's menu, an EZSP NCP's RSTACK, an RCP's HDLC, noise\n");
  const char* menu = "\r\nGecko Bootloader v2.05.01\r\n1. upload gbl\r\n2. run\r\n3. ebl info\r\nBL > ";
  CHECK(efr::classify115k((const uint8_t*)menu, strlen(menu)) == efr::FW_BOOTLOADER);
  // EmberZNet's answer to the ASH RST: RSTACK, version 2, reset reason 0x0B (software) / 0x02 (power on)
  const uint8_t rstack[] = {0x1A, 0xC1, 0x02, 0x0B, 0x0A, 0x52, 0x7E};
  CHECK(efr::looksAsh(rstack, sizeof rstack) && efr::classify115k(rstack, sizeof rstack) == efr::FW_EZSP);
  const uint8_t rstack2[] = {0xC1, 0x02, 0x02, 0x9B, 0x7B, 0x7E};
  CHECK(efr::looksAsh(rstack2, sizeof rstack2));
  const uint8_t badAsh[] = {0xC1, 0x02, 0x0B, 0x0A, 0x53, 0x7E};
  CHECK(!efr::looksAsh(badAsh, sizeof badAsh));
  CHECK(efr::ASH_RST[1] == 0xC0 && efr::ASH_RST[4] == 0x7E);
  // an HDLC-lite frame: 7E, header 80, command 06, then the FCS (CRC-16/X-25, LSB first), 7E
  std::vector<uint8_t> h = {0x80, 0x06, 0x00, 0x7E};   // a 0x7E in the payload: escaped
  uint16_t c = 0xFFFF;
  for (uint8_t b : h) { c ^= b; for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0x8408 : c >> 1; }
  c = (uint16_t)~c;
  std::vector<uint8_t> w = {0x7E};
  auto put = [&](uint8_t b) { if (b == 0x7E || b == 0x7D) { w.push_back(0x7D); w.push_back(b ^ 0x20); } else w.push_back(b); };
  for (uint8_t b : h) put(b);
  put((uint8_t)c);
  put((uint8_t)(c >> 8));
  w.push_back(0x7E);
  CHECK(efr::looksHdlc(w.data(), w.size()) && efr::classify115k(w.data(), w.size()) == efr::FW_SPINEL);
  w[3] ^= 1;
  CHECK(!efr::looksHdlc(w.data(), w.size()));
  const uint8_t noise[] = {0x55, 0xAA, 0x31, 0x00, 0xF0};
  CHECK(efr::classify115k(noise, sizeof noise) == efr::FW_OTHER);
  CHECK(efr::classify115k(nullptr, 0) == efr::FW_NONE);
  CHECK(std::string(efr::firmwareName(efr::FW_EZSP)) == "ezsp" && strstr(efr::firmwareLabel(efr::FW_EZSP), "Zigbee"));
  efr::Banner b;
  efr::parseBanner("garbage\x01\x02Gecko Bootloader 1.12.00 \r\n", &b);
  CHECK(b.gecko && std::string(b.version) == "1.12.00" && !b.menu);
}

// ---- (1.3.0) updating the radio firmware safely: efr_update against the simulated bootloader and a mock EFR32 ----
// The mock EFR32: its application area holds what the simulated Gecko bootloader received last; it answers a PING
// when that is a ZIGMon radio .gbl whose version is not one of the "crashing" ones.
struct MockEfr : efr::Flasher {
  std::vector<uint8_t> app;          // the application area (what the bootloader wrote last)
  bool appBroken = false;            // an upload was cut short: nothing runs
  bool bootloaderDead = false;       // the bootloader does not answer: nothing written
  int breakAfter = -1;               // the line dies after this many blocks (once)
  bool keepOld = false;              // the bootloader says complete but keeps the old image (once)
  std::vector<std::string> crashing; // versions that do not start
  std::vector<std::string> phases;
  int flashes = 0, boots = 0;

  Tx flash(const uint8_t* d, size_t n, char* msg, size_t cap) override {
    flashes++;
    if (bootloaderDead) { snprintf(msg, cap, "the Gecko bootloader did not answer"); return TX_NOT_STARTED; }
    GeckoSim bl;
    bl.nakBlock = bl.dropAckBlock = bl.garbleBlock = -1;
    uint32_t now = 0;
    bl.byte('\r', now);
    bl.byte('1', now);
    efr::Xmodem x;
    x.begin(d, n, now);
    uint8_t out[efr::Xmodem::PACKET];
    size_t seen = 0;
    int cut = breakAfter;
    breakAfter = -1;
    for (int step = 0; step < 400000 && x.state() != efr::Xmodem::DONE && x.state() != efr::Xmodem::FAILED; step++) {
      now += 1;
      auto deadNow = [&]() { return cut >= 0 && bl.got.size() >= (size_t)cut * 128; };
      bool dead = deadNow();
      if (!dead) bl.tick(now);
      while (!(dead = deadNow()) && seen < bl.out.size()) {
        size_t k = x.onByte((uint8_t)bl.out[seen++], now, out);
        for (size_t i = 0; i < k; i++) bl.byte(out[i], now);
      }
      size_t k = x.tick(now, out);
      for (size_t i = 0; i < k && !dead; i++) bl.byte(out[i], now);
      if (dead) now += 50;   // the line is quiet: the sender's timeouts run
    }
    if (x.state() != efr::Xmodem::DONE) {
      appBroken = true;      // the bootloader had begun to write over the application
      snprintf(msg, cap, "%s", x.error());
      return TX_BROKEN;
    }
    uint32_t code = 0;
    if (efr::parseUploadResult(bl.out.c_str(), &code) == efr::UP_ABORTED) {
      appBroken = true;
      snprintf(msg, cap, "the bootloader refused the image (error 0x%02X)", (unsigned)code);
      return TX_BROKEN;
    }
    if (keepOld) { keepOld = false; snprintf(msg, cap, "%u KB written", (unsigned)(n / 1024)); return TX_DONE; }
    app = bl.got;
    appBroken = false;
    snprintf(msg, cap, "%u KB written", (unsigned)(n / 1024));
    return TX_DONE;
  }
  bool bootOurs(uint32_t ms, uint8_t ver[3]) override {
    boots++;
    if (appBroken || app.empty()) return false;
    efr::GblInfo gi;
    if (efr::gblCheck(app.data(), app.size(), &gi) || gi.kind != efr::GBL_ZIGMON) return false;
    char v[12];
    efr::versionText(gi.appVersion, v, sizeof v);
    for (auto& c : crashing)
      if (c == v) return false;
    ver[0] = (uint8_t)(gi.appVersion >> 16);
    ver[1] = (uint8_t)(gi.appVersion >> 8);
    ver[2] = (uint8_t)gi.appVersion;
    (void)ms;
    return true;
  }
  void phase(const char* what) override { phases.push_back(what); }
  std::string running() {
    uint8_t v[3];
    if (!bootOurs(0, v)) return "";
    boots--;
    char t[12];
    efr::versionText3(v, t, sizeof t);
    return t;
  }
};

static void testSafeInstall() {
  printf("radio firmware updates: verified after the install, the one before put back when it does not answer\n");
  char v[12];
  efr::versionText(0x00010203, v, sizeof v);
  CHECK(std::string(v) == "1.2.3");
  CHECK(efr::versionCmp("1.0.10", "1.0.9") > 0 && efr::versionCmp("1.0.0", "1.0.0") == 0 && efr::versionCmp("0.9.9", "1.0.0") < 0);
  CHECK(efr::versionCmp("", "1.0.0") < 0 && efr::versionCmp("1.0", "1.0.0") < 0);
  auto v100 = makeGbl(3000, 0x08006000, 4, "ZIGMon radio", false, 0x00010000);
  auto v110 = makeGbl(3400, 0x08006000, 4, "ZIGMon radio", false, 0x00010100);
  auto v120 = makeGbl(3800, 0x08006000, 4, "ZIGMon radio", false, 0x00010200);
  auto zig = makeGbl(9000, 0x08006000, 1, "");
  efr::Image b, i110, i120, iz;
  CHECK(efr::describe(v100.data(), v100.size(), "builtin", &b) == nullptr && b.kind == efr::GBL_ZIGMON && std::string(b.version) == "1.0.0");
  CHECK(efr::describe(v110.data(), v110.size(), "github", &i110) == nullptr && std::string(i110.version) == "1.1.0");
  CHECK(efr::describe(v120.data(), v120.size(), "zigmon", &i120) == nullptr && std::string(i120.version) == "1.2.0");
  CHECK(efr::describe(zig.data(), zig.size(), "upload", &iz) == nullptr && iz.kind == efr::GBL_ZIGBEE && !iz.version[0]);
  auto blt = makeGbl(100, 0x08006000, 1, "", true);
  efr::Image ib;
  CHECK(efr::describe(blt.data(), blt.size(), "upload", &ib) != nullptr);   // refused before anything else

  // which image goes back: the one running before
  CHECK(efr::pickFallback("1.1.0", &i110, &b) == &i110);       // the kept one runs
  CHECK(efr::pickFallback("1.0.0", &i110, &b) == &b);          // the built-in one runs
  CHECK(efr::pickFallback("", &i110, &b) == &i110);            // Zigbee ran: the newest known good one
  CHECK(efr::pickFallback("1.3.0", nullptr, &b) == &b);        // not kept (a restart, no data partition): the built-in one
  CHECK(efr::pickFallback("", nullptr, &b) == &b);

  {  // a good update: written, it answers with the version written
    MockEfr m;
    m.flash(v100.data(), v100.size(), v, sizeof v);
    efr::Outcome o = efr::installSafe(m, i110, efr::pickFallback("1.0.0", nullptr, &b));
    CHECK(o.ok && !o.restored && !o.lost && o.wrote && std::string(o.running) == "1.1.0" && strstr(o.msg, "1.1.0 installed"));
    CHECK(m.flashes == 2 && m.running() == "1.1.0");
    CHECK(m.phases.size() == 2 && m.phases[0] == "writing" && m.phases[1] == "checking");
  }
  {  // the new one does not start: the one before goes back, and answers
    MockEfr m;
    m.flash(v110.data(), v110.size(), v, sizeof v);
    m.crashing = {"1.2.0"};
    efr::Outcome o = efr::installSafe(m, i110.version[0] ? i120 : i120, efr::pickFallback("1.1.0", &i110, &b));
    CHECK(!o.ok && o.restored && !o.lost && std::string(o.running) == "1.1.0");
    CHECK(strstr(o.msg, "1.2.0 did not answer within 6 s") && strstr(o.msg, "1.1.0 (the one that ran before) installed again"));
    CHECK(m.running() == "1.1.0" && m.flashes == 3);
    CHECK(m.phases.back() == "checking" && std::find(m.phases.begin(), m.phases.end(), "restoring") != m.phases.end());
  }
  {  // nothing kept (the gateway restarted since): the built-in one goes back
    MockEfr m;
    m.flash(v110.data(), v110.size(), v, sizeof v);
    m.crashing = {"1.2.0"};
    efr::Outcome o = efr::installSafe(m, i120, efr::pickFallback("1.1.0", nullptr, &b));
    CHECK(!o.ok && o.restored && std::string(o.running) == "1.0.0" && strstr(o.msg, "built into this gateway firmware"));
  }
  {  // the line dies half-way: the application is damaged, the one before goes back
    MockEfr m;
    m.flash(v100.data(), v100.size(), v, sizeof v);
    m.breakAfter = 10;
    efr::Outcome o = efr::installSafe(m, i110, efr::pickFallback("1.0.0", nullptr, &b));
    CHECK(!o.ok && o.restored && o.wrote && std::string(o.running) == "1.0.0" && strstr(o.msg, "the transfer of 1.1.0 failed"));
  }
  {  // the bootloader does not answer: nothing written, nothing put back, what ran runs on
    MockEfr m;
    m.flash(v100.data(), v100.size(), v, sizeof v);
    m.bootloaderDead = true;
    efr::Outcome o = efr::installSafe(m, i110, &b);
    CHECK(!o.ok && !o.restored && !o.wrote && std::string(o.running) == "1.0.0" && strstr(o.msg, "nothing was written"));
    CHECK(m.flashes == 2);
  }
  {  // the bootloader says complete but keeps the old one: not installed, ours still runs - nothing to restore
    MockEfr m;
    m.flash(v100.data(), v100.size(), v, sizeof v);
    m.keepOld = true;
    efr::Outcome o = efr::installSafe(m, i110, &b);
    CHECK(!o.ok && !o.restored && !o.lost && std::string(o.running) == "1.0.0" && strstr(o.msg, "did not take 1.1.0"));
  }
  {  // a damaged image (the bootloader aborts on its CRC): put back
    MockEfr m;
    m.flash(v100.data(), v100.size(), v, sizeof v);
    auto bad = v110;
    bad[300] ^= 1;
    efr::Image ibad = i110;
    ibad.data = bad.data();
    efr::Outcome o = efr::installSafe(m, ibad, &b);
    CHECK(!o.ok && o.restored && strstr(o.msg, "refused the image"));
  }
  {  // neither starts: lost, said so (the bootloader still runs: install again)
    MockEfr m;
    m.flash(v100.data(), v100.size(), v, sizeof v);
    m.crashing = {"1.1.0", "1.0.0"};
    efr::Outcome o = efr::installSafe(m, i110, &b);
    CHECK(!o.ok && !o.restored && o.lost && strstr(o.msg, "failed too"));
    efr::Outcome o2 = efr::installSafe(m, i110, nullptr);
    CHECK(o2.lost && strstr(o2.msg, "nothing to go back to"));
  }
  {  // a foreign image (Restore Zigbee): written, not pinged
    MockEfr m;
    m.flash(v100.data(), v100.size(), v, sizeof v);
    efr::Outcome o = efr::installSafe(m, iz, &b);
    CHECK(o.ok && !o.restored && m.boots == 0 && m.running() == "");
    CHECK(std::find(m.phases.begin(), m.phases.end(), "checking") == m.phases.end());
    // ... cut short: ZIGMon radio goes back rather than leave nothing running
    MockEfr m2;
    m2.breakAfter = 20;
    efr::Outcome o2 = efr::installSafe(m2, iz, &b);
    CHECK(!o2.ok && o2.restored && m2.running() == "1.0.0");
  }
  // the real one, when built: what the gateway embeds
  FILE* f = fopen(ESP_TESTS_DIR "/../../efr32/dist/zigmon-radio-" EFR32_FW_VERSION ".gbl", "rb");
  if (f) {
    std::vector<uint8_t> d(200000);
    size_t n = fread(d.data(), 1, d.size(), f);
    fclose(f);
    efr::Image r;
    CHECK(efr::describe(d.data(), n, "builtin", &r) == nullptr && r.kind == efr::GBL_ZIGMON && std::string(r.version) == EFR32_FW_VERSION);
    MockEfr m;
    m.crashing = {EFR32_FW_VERSION};
    efr::Outcome o = efr::installSafe(m, r, nullptr);
    CHECK(o.lost && !o.ok);
    m.crashing.clear();
    o = efr::installSafe(m, r, nullptr);
    CHECK(o.ok && std::string(o.running) == EFR32_FW_VERSION);
  }
}

// (1.3.0) the radio firmware from GitHub, as the gateway checks it: firmware.json signed by the key (here a throwaway
// one run.sh made with OpenSSL, as make-release.sh signs with the release key), its radio build for this target and
// board, the image exactly as it names it. EFR_GH_DIR holds pub.hex, firmware.json, firmware.json.sig (radio_builds for
// efr32mg26/slzb-06mg26u = efr32/dist's image), other.json(.sig) (signed: a target and a board of no use here) and
// the image itself.
static std::vector<uint8_t> slurp(const std::string& p) {
  std::vector<uint8_t> d;
  FILE* f = fopen(p.c_str(), "rb");
  if (!f) return d;
  uint8_t b[4096];
  size_t k;
  while ((k = fread(b, 1, sizeof b, f)) > 0) d.insert(d.end(), b, b + k);
  fclose(f);
  return d;
}

#include "vendor/mini_sha.h"
static void sha256of(const uint8_t* d, size_t n, uint8_t out[32]) {
  mini::Sha256 s;
  s.init();
  s.update(d, n);
  s.final(out);
}

static void testGithubRadio() {
  const char* dir = getenv("EFR_GH_DIR");
  printf("radio firmware from GitHub: the signature, radio_builds by target and board, the image's size and SHA-256%s\n",
         dir ? "" : " (EFR_GH_DIR not set: left out)");
  if (!dir) return;
  std::string D = dir;
  auto hex = slurp(D + "/pub.hex");
  uint8_t key[32] = {0};
  for (int i = 0; i < 32 && hex.size() >= 64; i++) {
    auto nib = [](uint8_t c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    key[i] = (uint8_t)(nib(hex[2 * i]) << 4 | nib(hex[2 * i + 1]));
  }
  auto man = slurp(D + "/firmware.json"), sig = slurp(D + "/firmware.json.sig"), img = slurp(D + "/radio.gbl");
  CHECK(man.size() > 100 && sig.size() == 64 && img.size() > 1000);
  if (man.size() <= 100 || sig.size() != 64 || img.size() <= 1000) return;   // nothing to check against
  gh::RadioManifest m;
  char why[120] = {0};
  const char* bad = efr::checkSignedRadio((const char*)man.data(), man.size(), sig.data(), sig.size(), key, "efr32mg26",
                                          "slzb-06mg26u", &m, why, sizeof why);
  CHECK(bad == nullptr && m.hasBuild && std::string(m.build.file) == "zigmon-radio-" EFR32_FW_VERSION ".gbl" && m.build.size == img.size());
  uint8_t sha[32];
  sha256of(img.data(), img.size(), sha);
  CHECK(efr::checkRadioImage(m.build, img.data(), img.size(), sha) == nullptr);
  // the image: one byte changed, one byte short, another file of the right size
  auto t = img;
  t[500] ^= 1;
  uint8_t sha2[32];
  sha256of(t.data(), t.size(), sha2);
  CHECK(strstr(efr::checkRadioImage(m.build, t.data(), t.size(), sha2), "SHA-256"));
  sha256of(img.data(), img.size() - 1, sha2);
  CHECK(strstr(efr::checkRadioImage(m.build, img.data(), img.size() - 1, sha2), "size"));
  // the manifest: tampered after signing, another key, no signature
  auto tm = man;
  tm[tm.size() / 2] ^= 0x20;
  CHECK(strstr(efr::checkSignedRadio((const char*)tm.data(), tm.size(), sig.data(), sig.size(), key, "efr32mg26", "slzb-06mg26u",
                                     &m, why, sizeof why), "not signed"));
  uint8_t other[32];
  memcpy(other, key, 32);
  other[0] ^= 1;
  CHECK(efr::checkSignedRadio((const char*)man.data(), man.size(), sig.data(), sig.size(), other, "efr32mg26", "slzb-06mg26u", &m,
                              why, sizeof why) != nullptr);
  CHECK(strstr(efr::checkSignedRadio((const char*)man.data(), man.size(), sig.data(), 0, key, "efr32mg26", "slzb-06mg26u", &m, why,
                                     sizeof why), "not a signature"));
  // another radio chip, another board: no build for it, nothing to install
  CHECK(strstr(efr::checkSignedRadio((const char*)man.data(), man.size(), sig.data(), sig.size(), key, "efr32mg24", "slzb-06mg26u",
                                     &m, why, sizeof why), "no radio firmware"));
  CHECK(strstr(efr::checkSignedRadio((const char*)man.data(), man.size(), sig.data(), sig.size(), key, "efr32mg26", "generic", &m,
                                     why, sizeof why), "no radio firmware"));
  // a signed manifest whose only radio build is for another target and board: refused for this one
  auto om = slurp(D + "/other.json"), os = slurp(D + "/other.json.sig");
  bad = efr::checkSignedRadio((const char*)om.data(), om.size(), os.data(), os.size(), key, "efr32mg26", "slzb-06mg26u", &m, why, sizeof why);
  CHECK(bad && strstr(bad, "no radio firmware"));
  CHECK(gh::parseRadioManifest((const char*)om.data(), om.size(), "efr32mg21", "slzb-07", &m, why, sizeof why) && m.hasBuild);
  CHECK(strstr(gh::radioInstallProblem(m, "efr32mg26", "slzb-06mg26u", "1.0.0", false, nullptr), "another radio chip"));
  CHECK(strstr(gh::radioInstallProblem(m, "efr32mg21", "slzb-06mg26u", "1.0.0", false, nullptr), "another board"));
  // ... and its image, signed as it is, is not the one for this radio: a ZIGMon radio of another version is refused
  gh::RadioBuild rb = m.build;
  sha256of(img.data(), img.size(), sha);
  rb.size = (uint32_t)img.size();
  static const char* const HX = "0123456789abcdef";
  for (int i = 0; i < 32; i++) { rb.sha256[2 * i] = HX[sha[i] >> 4]; rb.sha256[2 * i + 1] = HX[sha[i] & 15]; }
  rb.sha256[64] = 0;
  snprintf(rb.version, sizeof rb.version, "9.9.9");
  CHECK(strstr(efr::checkRadioImage(rb, img.data(), img.size(), sha), "another version"));
  // a Zigbee image, signed and as described, is not taken from GitHub either
  auto zig = makeGbl(4000, 0x08006000, 1, "");
  sha256of(zig.data(), zig.size(), sha);
  rb.size = (uint32_t)zig.size();
  for (int i = 0; i < 32; i++) { rb.sha256[2 * i] = HX[sha[i] >> 4]; rb.sha256[2 * i + 1] = HX[sha[i] & 15]; }
  CHECK(strstr(efr::checkRadioImage(rb, zig.data(), zig.size(), sha), "not ZIGMon radio"));
  // the downgrade rule, as for the gateway's own
  gh::parseRadioManifest((const char*)man.data(), man.size(), "efr32mg26", "slzb-06mg26u", &m, why, sizeof why);
  bool need = false;
  CHECK(gh::radioInstallProblem(m, "efr32mg26", "slzb-06mg26u", "0.9.0", false, &need) == nullptr && !need);
  CHECK(gh::radioInstallProblem(m, "efr32mg26", "slzb-06mg26u", "", false, &need) == nullptr);   // Zigbee runs: an install
  CHECK(strstr(gh::radioInstallProblem(m, "efr32mg26", "slzb-06mg26u", EFR32_FW_VERSION, false, &need), "already running"));
  CHECK(gh::radioInstallProblem(m, "efr32mg26", "slzb-06mg26u", "1.2.0", false, &need) != nullptr && need);
  CHECK(gh::radioInstallProblem(m, "efr32mg26", "slzb-06mg26u", "1.2.0", true, &need) == nullptr);
}

static void testSpectrum() {
  printf("the spectrum: smoothing, peak hold, waterfall, Zigbee and Wi-Fi channels\n");
  efr::Spectrum s;
  s.clear();
  CHECK(s.level(10) == efr::Spectrum::FLOOR && s.bestZigbee() == 0 && s.bestWifi() == 0 && s.rows() == 0);
  efr::Energy e = {};
  e.start = 0; e.step = 1; e.n = 84;
  for (int i = 0; i < 84; i++) {
    int mhz = 2400 + i;
    bool wifi1 = mhz >= 2401 && mhz <= 2423, wifi11 = mhz >= 2451 && mhz <= 2473;
    e.avg[i] = (int8_t)(wifi1 ? -55 : wifi11 ? -70 : -97);
    e.peak[i] = (int8_t)(e.avg[i] + 10);
  }
  s.add(e, 10);
  CHECK(s.sweeps() == 1 && s.rows() == 1 && s.level(12) == -55 && s.peak(12) == -45 && s.cell(0, 12) == -55);
  CHECK(s.zigbee(11) == -55 && s.zigbee(15) == -97 && s.zigbee(22) == -70);
  CHECK(s.bestZigbee() == 15 || s.bestZigbee() == 20 || s.bestZigbee() == 25);
  CHECK(s.wifi(1) == -55 && s.wifi(6) < -80 && s.bestWifi() == 6);
  // a quieter sweep: the level moves a quarter of the way, the peak decays by 1 dB
  for (int i = 0; i < 84; i++) { e.avg[i] = -97; e.peak[i] = -95; }
  s.add(e, 11);
  CHECK(s.level(12) == -66 || s.level(12) == -65);
  CHECK(s.peak(12) == -46 && s.now(12) == -97 && s.cell(0, 12) == -97 && s.cell(1, 12) == -55);
  // a partial sweep (Zigbee centres only) leaves the other bins alone
  efr::Energy z = {};
  z.start = 5; z.step = 5; z.n = 16;
  for (int i = 0; i < 16; i++) z.avg[i] = z.peak[i] = -80;
  s.add(z, 12);
  CHECK(s.now(5) == -80 && s.now(6) == -97 && s.cell(0, 6) == efr::Spectrum::FLOOR);
  for (int i = 0; i < 100; i++) s.add(e, 13 + i);
  CHECK(s.rows() == efr::Spectrum::ROWS && s.level(12) >= -98 && s.level(12) <= -96);
  CHECK(efr::Spectrum::zigbeeMhz(26) == 2480 && efr::Spectrum::wifiMhz(13) == 2472);
}

// (PROTOCOL.md 18.6) the band's quiet floor for the Wi-Fi sniffer's jamming detector: Wi-Fi on 1 / 6 / 11 and a
// microwave oven leave the quiet gaps quiet; only a signal across the whole band raises it
static void testQuietFloor() {
  printf("the spectrum's quiet floor: Wi-Fi and a microwave oven leave it, a broadband jammer raises it\n");
  efr::Spectrum s;
  s.clear();
  CHECK(s.quietFloor() == efr::Spectrum::FLOOR);       // nothing measured
  efr::Energy e = {};
  e.start = 0; e.step = 1; e.n = 84;
  auto sweep = [&](int base, int wifi, int ovenLo, int ovenHi, int oven, int times) {
    for (int i = 0; i < 84; i++) {
      int mhz = 2400 + i;
      bool w = (mhz >= 2402 && mhz <= 2422) || (mhz >= 2427 && mhz <= 2447) || (mhz >= 2452 && mhz <= 2472);
      int v = w ? wifi : base;
      if (mhz >= ovenLo && mhz <= ovenHi && oven > v) v = oven;
      e.avg[i] = e.peak[i] = (int8_t)v;
    }
    for (int k = 0; k < times; k++) s.add(e, 100 + (uint32_t)k);
  };
  // Wi-Fi 1 / 6 / 11 loud, the gaps (Zigbee 15, 20, 25, 26) quiet: the floor is the gaps'
  sweep(-97, -55, 0, 0, 0, 12);
  CHECK(s.quietFloor() == -97);
  CHECK(s.zigbee(11) == -55 && s.zigbee(26) == -97);
  // a microwave oven at 2440-2475 MHz: louder there, the floor stays (the low gaps are quiet)
  sweep(-97, -55, 2440, 2475, -60, 12);
  CHECK(s.quietFloor() <= -95);
  // a broadband jammer: everything at -70 or louder - the floor rises 25+ dB
  sweep(-70, -55, 0, 0, 0, 20);
  CHECK(s.quietFloor() >= -72 && s.quietFloor() <= -70);
  // fewer than 8 Zigbee channels measured: no floor (a partial sweep must not decide)
  efr::Spectrum p;
  p.clear();
  efr::Energy z = {};
  z.start = 5; z.step = 5; z.n = 7;
  for (int i = 0; i < 7; i++) z.avg[i] = z.peak[i] = -90;
  p.add(z, 1);
  CHECK(p.quietFloor() == efr::Spectrum::FLOOR);
  z.n = 8;
  z.avg[7] = z.peak[7] = -90;
  p.add(z, 2);
  CHECK(p.quietFloor() == -90);
}

// ---- the Light remotes module's EFR32 backend ----------------------------------------------------------------
struct FakeLink : lr::GfskLink {
  bool up = true;
  lr::GfskCfg lastCfg = {};
  uint8_t lastCh = 0;
  int listens = 0, stops = 0, sends = 0;
  std::vector<uint8_t> sent;
  std::vector<uint8_t> sentCh;
  uint16_t sentRepeats = 0;
  std::vector<std::vector<uint8_t>> rx;
  bool ready() override { return up; }
  const char* problem() override { return up ? "" : "the EFR32 runs Zigbee, not ZIGMon radio"; }
  void listen(const lr::GfskCfg& c, uint8_t ch) override { lastCfg = c; lastCh = ch; listens++; }
  void stopListen() override { stops++; }
  bool send(const lr::GfskCfg& c, const uint8_t* chs, uint8_t nch, const uint8_t* d, uint8_t n, uint16_t repeats) override {
    lastCfg = c;
    sends++;
    sent.assign(d, d + n);
    sentCh.assign(chs, chs + nch);
    sentRepeats = repeats;
    return true;
  }
  bool poll(uint8_t* ch, int8_t* rssi, uint8_t* d, uint8_t cap, uint8_t* n) override {
    if (rx.empty()) return false;
    *ch = lastCh;
    *rssi = -60;
    *n = (uint8_t)rx.front().size();
    memcpy(d, rx.front().data(), *n < cap ? *n : cap);
    rx.erase(rx.begin());
    return true;
  }
};

static void testLrBackend() {
  printf("Light remotes: the EFR32 backend speaks nRF24 to the module, GFSK to the EFR32\n");
  lr::GfskCfg c;
  uint8_t lead, extra;
  // a Mi-Light radio (PL1167) as the module's nRF24 address: 4 bytes, register order
  const lr::Radio& mr = *lr::radioAt(0);
  uint8_t a4[5];
  lr::plAddress(mr, a4);
  CHECK(lr::nrfAsGfsk(lr::RATE_1M, lr::PL_AW, a4, (uint8_t)lr::plFrameLen(mr), &c, &lead, &extra));
  CHECK(c.rate == 1 && c.syncBits == 32 && extra == 0 && c.len == lr::plFrameLen(mr) && c.flags == 0);
  CHECK(c.sync == ((uint32_t)a4[3] << 24 | (uint32_t)a4[2] << 16 | (uint32_t)a4[1] << 8 | a4[0]));
  // the sniffer's 2-byte address (after the preamble: 00 AA)
  const uint8_t sn[2] = {0xAA, 0x00};
  CHECK(lr::nrfAsGfsk(lr::RATE_250K, 2, sn, 32, &c, &lead, &extra) && c.syncBits == 16 && c.sync == 0x00AA && c.rate == 0 && c.len == 32);
  CHECK(!lr::nrfAsGfsk(lr::RATE_1M, 1, sn, 32, &c, &lead, &extra));
  CHECK(!lr::nrfAsGfsk(lr::RATE_1M, 2, sn, 0, &c, &lead, &extra));
  const uint8_t a5[5] = {0xE7, 0xD3, 0xF0, 0x35, 0x77};
  CHECK(!lr::nrfAsGfsk(lr::RATE_1M, 5, a5, 63, &c, &lead, &extra));
  CHECK(lr::nrfAsGfsk(lr::RATE_1M, 5, a5, 32, &c, &lead, &extra) && extra == 1 && lead == 0xE7 && c.sync == 0x7735F0D3u && c.len == 33);

  FakeLink link;
  lr::EfrRadio r(&link);
  lr::Settings s = lr::settingsDefaults();
  char problem[96];
  link.up = false;
  CHECK(!r.start(s, problem, sizeof problem) && strstr(problem, "Zigbee"));
  link.up = true;
  CHECK(r.start(s, problem, sizeof problem) && !problem[0] && std::string(r.kind()) == "efr32" && r.plus());
  uint8_t buf[32];
  CHECK(!r.poll(buf, 10));                         // not listening
  r.listen(40, lr::RATE_1M, 5, a5, 10);
  CHECK(link.listens == 1 && link.lastCh == 40 && link.lastCfg.len == 11);
  link.rx.push_back({0xE7, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10});
  link.rx.push_back({0x00, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10});   // a wrong fifth address byte
  link.rx.push_back({0xE7, 1, 2});                              // a wrong length
  link.rx.push_back({0xE7, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9});
  CHECK(r.poll(buf, 10) && buf[0] == 1 && buf[9] == 10);
  CHECK(r.poll(buf, 10) && buf[0] == 9 && r.dropped() == 2);
  CHECK(!r.poll(buf, 10));
  const uint8_t chs[3] = {9, 40, 71};
  const uint8_t data[10] = {0xB0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
  r.send(chs, 3, lr::RATE_2M, 5, a5, data, 10, 20);
  CHECK(link.sends == 1 && link.sent.size() == 11 && link.sent[0] == 0xE7 && link.sent[1] == 0xB0 && link.sentRepeats == 20);
  CHECK(link.sentCh.size() == 3 && link.lastCfg.rate == 2 && link.lastCfg.dev == 320000);
  CHECK(!r.poll(buf, 10));                         // after a send: listen again first (as the nRF24)
  r.listen(9, lr::RATE_1M, 4, a4, 12);
  r.stop();
  CHECK(link.stops == 1);
  lr::GfskCfg x = c, y = c;
  CHECK(x == y);
  y.len++;
  CHECK(x != y);
}

// ---- --drive: the ESP32's protocol code against test/mockefr32.py over a pipe (lines of hex) ------------------
static std::vector<uint8_t> hexLine() {
  static char line[16384];
  std::vector<uint8_t> out;
  if (!fgets(line, sizeof line, stdin) || strncmp(line, "RX ", 3)) return out;
  for (const char* q = line + 3; q[0] && q[1] && q[0] != '\n'; q += 2) {
    unsigned v;
    if (sscanf(q, "%2x", &v) == 1) out.push_back((uint8_t)v);
  }
  return out;
}

static int drive() {
  efr::Decoder dec;
  std::vector<efr::Frame> evs;
  uint8_t seq = 0;
  auto take = [&](const std::vector<uint8_t>& rx, uint8_t wantType, uint8_t wantSeq, efr::Frame* ans) {
    bool got = false;
    efr::Frame f;
    for (uint8_t b : rx)
      if (dec.feed(b, f)) {
        if (efr::isEvent(f.type)) evs.push_back(f);
        else if (f.type == wantType && f.seq == wantSeq) { if (ans) *ans = f; got = true; }
      }
    return got;
  };
  auto call = [&](uint8_t type, const uint8_t* p, size_t n, efr::Frame* ans) -> int {
    uint8_t w[efr::MAX_WIRE];
    uint8_t s = seq++;
    size_t m = efr::frameBuild(type, s, p, n, w, sizeof w);
    printf("TX ");
    for (size_t i = 0; i < m; i++) printf("%02x", w[i]);
    printf("\n");
    fflush(stdout);
    efr::Frame a;
    if (!take(hexLine(), efr::answerOf(type), s, &a)) return -1;
    if (ans) *ans = a;
    return a.len ? a.payload[0] : -1;
  };
  auto tick = [&](int ms, bool adv) {
    printf("TICK %d%s\n", ms, adv ? " adv" : "");
    fflush(stdout);
    take(hexLine(), 0, 0, nullptr);
  };
  const char* fail = nullptr;
  tick(0, false);
  efr::Boot boot;
  if (evs.empty() || evs[0].type != efr::EV_BOOT || !efr::parseBoot(evs[0].payload, evs[0].len, &boot)) fail = "no boot event";
  efr::Frame a;
  const uint8_t hello[4] = {'Z', 'G', 'M', 'N'};
  if (!fail && (call(efr::PING, hello, 4, &a) != 0 || a.len != 5 || memcmp(a.payload + 1, hello, 4))) fail = "ping";
  efr::Info info;
  if (!fail && (call(efr::INFO, nullptr, 0, &a) != 0 || !efr::parseInfo(a.payload, a.len, &info) || info.ver[0] != 1)) fail = "info";
  efr::BleScan sc = {};
  sc.on = true; sc.chmask = 7; sc.dwellMs = 30; sc.rssiMin = -100; sc.nf = 1; sc.flen[0] = 3;
  sc.fpre[0][0] = 0xA4; sc.fpre[0][1] = 0xC1; sc.fpre[0][2] = 0x38;
  uint8_t p[256];
  size_t n = efr::buildBleScan(sc, p, sizeof p);
  if (!fail && call(efr::BLE_SCAN, p, n, nullptr) != 0) fail = "ble scan";
  evs.clear();
  tick(1, true);
  efr::Adv adv;
  if (!fail && (evs.size() != 1 || !efr::parseAdv(evs[0].payload, evs[0].len, &adv) || adv.mac[3] != 0xAA || adv.rssi != -55)) fail = "advert";
  lr::GfskCfg c;
  uint8_t lead, extra;
  const uint8_t addr[4] = {0x14, 0x7A, 0x25, 0x8C};
  lr::nrfAsGfsk(lr::RATE_1M, 4, addr, 9, &c, &lead, &extra);
  efr::GfskCfgReq gr = {c.rate, c.dev, c.syncBits, c.sync, c.len, c.flags, c.preamble};
  n = efr::buildGfskCfg(gr, p, sizeof p);
  if (!fail && (call(efr::GFSK_CFG, p, n, &a) != 0 || a.len != 6 || a.payload[1] != 1)) fail = "gfsk cfg";
  n = efr::buildEnergy(true, 0, efr::CH_MAX, 1, 400, 0, p, sizeof p);
  if (!fail && call(efr::ENERGY, p, n, nullptr) != 0) fail = "energy";
  evs.clear();
  tick(1, false);
  efr::Energy e;
  efr::Spectrum sp;
  sp.clear();
  if (!fail && (evs.size() != 1 || !efr::parseEnergy(evs[0].payload, evs[0].len, &e) || e.n != 84)) fail = "sweep";
  if (!fail) {
    sp.add(e, 1);
    if (sp.zigbee(15) > -70 || !sp.bestWifi()) fail = "spectrum";
  }
  uint8_t bad = 7;
  if (!fail && call(efr::UART, &bad, 1, nullptr) != efr::ST_BAD_ARG) fail = "bad request";
  printf("RESULT %s\n", fail ? fail : "OK");
  fflush(stdout);
  return fail ? 1 : 0;
}

// ---- (ZIGMon radio 1.1.0) the new receivers, both sides --------------------------------------------------
// (gateway firmware 1.5.1, ZIGMon radio 1.1.1) what ended the radio's run before: read from BOOT and INFO, in words
static void testRadioCrash() {
  printf("radio 1.1.1: the crash record from BOOT and INFO, its words for the log; none read as none\n");
  CHECK(efr::INFO_EXT3_LEN == ZR_INFO_EXT3_LEN && efr::CRASH_WATCHDOG == ZR_CRASH_WATCHDOG && efr::CRASH_BUS == ZR_CRASH_BUS);
  memset(&H, 0, sizeof H);
  H.now = 5000;
  g_in.clear();
  zr_init();
  pump();
  efr::Boot boot;
  CHECK(!g_in.empty() && efr::parseBoot(g_in[0].payload, g_in[0].len, &boot) && !boot.hasCrash);
  memset(&H, 0, sizeof H);
  H.now = 5000;
  H.crashKind = ZR_CRASH_BUS;
  H.crashPc = 0x0800F00Du;
  H.crashCrumb = ZR_CRUMB_REQUEST | ZR_SET_RADIO;
  H.crashCount = 2;
  g_in.clear();
  zr_init();
  pump();
  CHECK(!g_in.empty() && efr::parseBoot(g_in[0].payload, g_in[0].len, &boot) && boot.hasCrash && boot.crash.kind == efr::CRASH_BUS &&
        boot.crash.pc == 0x0800F00Du && boot.crash.count == 2);
  const efr::Frame* a = req(efr::INFO, nullptr, 0);
  efr::Info info;
  CHECK(a && efr::parseInfo(a->payload, a->len, &info) && info.hasExt2 && info.hasCrash && info.crash.kind == efr::CRASH_BUS &&
        info.crash.addr == 0x20090000u && info.crash.crumb == (ZR_CRUMB_REQUEST | ZR_SET_RADIO));
  char t[200];
  efr::crashText(info.crash, t, sizeof t);
  CHECK(strstr(t, "a bus fault at pc 0x0800F00D") && strstr(t, "while handling SET_RADIO") && strstr(t, "crash 2"));
  efr::Info::Crash w = {};
  w.kind = efr::CRASH_WATCHDOG;
  w.crumb = ZR_CRUMB_SWEEP;
  w.count = 1;
  efr::crashText(w, t, sizeof t);
  CHECK(strstr(t, "the watchdog") && strstr(t, "while an energy sweep") && !strstr(t, "pc 0x"));
  efr::resetCauseText(0x02, t, sizeof t);
  CHECK(strcmp(t, "pin") == 0);
  efr::resetCauseText(0x48, t, sizeof t);
  CHECK(strcmp(t, "watchdog, system request") == 0);
  // a 1.1.0 radio's INFO (no third extension): no crash, nothing else lost
  efr::Info old;
  CHECK(a && efr::parseInfo(a->payload, a->len - efr::INFO_EXT3_LEN, &old) && old.hasExt2 && !old.hasCrash);
  CHECK(strcmp(efr::requestName(efr::ZB_RX), "ZB_RX") == 0 && strcmp(efr::requestName(0x7E), "a request") == 0);
}

// (1.5.2) ZIGMon radio 1.1.0 / 1.1.1 answered ZB_RX (0x40) as 0xC0 - EV_BOOT's type: the gateway took the answer for the
// radio restarting, called ZB_RX unanswered and reset the radio over and over. Every request's answer now stays apart.
static void testAnswersApart() {
  printf("every request's answer apart from the events; 1.1.0 / 1.1.1's ZB_RX and RANGE never sent\n");
  const uint8_t types[] = {efr::PING, efr::INFO, efr::SET_RADIO, efr::STOP, efr::UART, efr::BLE_SCAN, efr::BLE_ADV, efr::BLE_ADV_STOP,
                           efr::GFSK_CFG, efr::GFSK_RX, efr::GFSK_TX, efr::ENERGY, efr::SELFTEST, efr::ZB_RX, efr::RANGE};
  for (uint8_t t : types) CHECK(efr::isRequest(t) && !efr::isEvent(efr::answerOf(t)));
  CHECK(efr::ZB_RX == 0x38 && efr::RANGE == 0x39);
  CHECK(!efr::isRequest(0x40) && !efr::isRequest(0x41) && efr::isEvent(efr::answerOf(0x40)));
  // a 1.1.0 / 1.1.1 radio says 0x0100 and 0x1000: neither counts as ZB_RX or RANGE here
  const uint16_t old = 0x0001 | 0x0002 | 0x0004 | 0x0008 | 0x0100 | 0x0200 | 0x0400 | 0x0800 | 0x1000;
  CHECK(!(old & efr::CAP_ZB_RX) && !(old & efr::CAP_RANGE) && (old & efr::CAP_OCCUPANCY));
  // ZIGMon radio itself: no answer to a request at 0x40 (what a 1.5.0 / 1.5.1 gateway sends as ZB_RX)
  memset(&H, 0, sizeof H);
  zr_init();
  g_in.clear();
  pump();
  const uint8_t zb[5] = {1, 100, 0, 1, 15};
  uint8_t w[efr::MAX_WIRE];
  size_t m = efr::frameBuild(0x40, g_seq++, zb, sizeof zb, w, sizeof w);
  for (size_t i = 0; i < m; i++) zr_uart_byte(w[i]);
  g_in.clear();
  pump();
  CHECK(g_in.empty());
  const efr::Frame* a = req(efr::ZB_RX, zb, sizeof zb);
  CHECK(a && a->type == 0xB8 && a->len == 1 && a->payload[0] == efr::ST_OK);
}

// (1.6.1, ZIGMon radio 1.1.4) the active survey's beacon request: both sides agree, the radio sends one and answers OK
static void testBeacon114() {
  printf("ZIGMon radio 1.1.4: the beacon request - both sides agree\n");
  CHECK(efr::ZB_BEACON == ZR_ZB_BEACON && efr::CAP_BEACON_REQ == ZR_CAP_BEACON_REQ);
  CHECK(efr::isRequest(efr::ZB_BEACON) && !efr::isEvent(efr::answerOf(efr::ZB_BEACON)));
  memset(&H, 0, sizeof H);
  zr_init();
  g_in.clear();
  pump();
  const uint8_t ch[1] = {25};
  const efr::Frame* a = req(efr::ZB_BEACON, ch, 1);
  CHECK(a && a->type == (uint8_t)(efr::ZB_BEACON | 0x80) && a->len == 1 && a->payload[0] == efr::ST_OK);
  CHECK(H.zbTx == 1 && H.lastZbCh == 25 && H.lastZbN == 8 && H.lastZb[7] == 0x07);
}

static void testRadio110() {
  printf("ZIGMon radio 1.1.0: 802.15.4, extended advertising, occupancy and the range test - both sides agree\n");
  CHECK(efr::ZB_RX == ZR_ZB_RX && efr::RANGE == ZR_RANGE && efr::EV_ZB == ZR_EV_ZB && efr::EV_ADV_EXT == ZR_EV_ADV_EXT &&
        efr::EV_RANGE == ZR_EV_RANGE);
  CHECK(efr::CAP_ZB_RX == ZR_CAP_ZB_RX && efr::CAP_OCCUPANCY == ZR_CAP_OCCUPANCY && efr::CAP_BLE_EXT == ZR_CAP_BLE_EXT &&
        efr::CAP_BLE_CODED == ZR_CAP_BLE_CODED && efr::CAP_RANGE == ZR_CAP_RANGE);
  CHECK(efr::INFO_EXT2_LEN == ZR_INFO_EXT2_LEN && efr::MAX_ZB_FRAME == ZR_MAX_ZB_FRAME && efr::MAX_EXT_DATA == ZR_MAX_EXT_DATA &&
        efr::MAX_ZB_CH == ZR_MAX_ZB_CH && efr::PHY_CODED == ZR_PHY_CODED);
  memset(&H, 0, sizeof H);
  zr_init();
  g_in.clear();
  pump();
  // INFO: the second extension read
  const efr::Frame* a = req(efr::INFO, nullptr, 0);
  efr::Info info;
  CHECK(a && efr::parseInfo(a->payload, a->len, &info) && info.hasExt && info.hasExt2 && info.zbFcsBad == 3 && info.auxScheduled == 40 &&
        info.auxMissed == 2 && (info.caps & efr::CAP_ZB_RX));
  // an INFO of 1.0.2 (no second extension) still reads
  if (a) CHECK(efr::parseInfo(a->payload, 1 + efr::INFO_LEN, &info) && info.hasExt && !info.hasExt2);
  // ZB_RX built here, taken there
  uint8_t p[32];
  const uint8_t ch[2] = {15, 25};
  size_t n = efr::buildZbRx(true, 80, ch, 2, false, p, sizeof p);
  CHECK(n == 7);
  a = req(efr::ZB_RX, p, n);
  CHECK(a && a->payload[0] == efr::ST_OK);
  const uint8_t bad[1] = {10};
  CHECK(efr::buildZbRx(true, 80, bad, 1, false, p, sizeof p) == 0 && efr::buildZbRx(true, 80, ch, 0, false, p, sizeof p) == 0);
  tickMs(5);
  CHECK(H.mode == 3 && (H.ch == 15 || H.ch == 25));
  const uint8_t mpdu[10] = {0x41, 0x88, 0x33, 0x62, 0x1A, 0xFF, 0xFF, 0x00, 0x00, 0x08};
  zr_on_154(15, -70, 181, true, 777u, mpdu, sizeof mpdu);
  g_in.clear();
  pump();
  efr::Zb z;
  bool got = false;
  for (const auto& f : g_in) if (f.type == efr::EV_ZB) got = efr::parseZb(f.payload, f.len, &z);
  CHECK(got && z.ch == 15 && z.rssi == -70 && z.lqi == 181 && z.fcsOk && z.timeUs == 777u && z.n == 10 && !memcmp(z.d, mpdu, 10));
  // BLE_SCAN with ext, an extended advertisement back
  efr::BleScan s = {};
  s.on = true; s.chmask = 7; s.dwellMs = 30; s.rssiMin = -127; s.ext = 1;
  n = efr::buildBleScan(s, p, sizeof p);
  CHECK(n == 9);
  a = req(efr::BLE_SCAN, p, n);
  CHECK(a && a->payload[0] == efr::ST_OK && H.ext);
  s.ext = 0;
  CHECK(efr::buildBleScan(s, p, sizeof p) == 8);   // a 1.0.x radio's request, as before
  uint8_t pdu[64] = {0x47, 0, (uint8_t)(0 << 6 | 9), 0x09};
  const uint8_t mac[6] = {0xC0, 1, 2, 3, 4, 5};
  for (int i = 0; i < 6; i++) pdu[4 + i] = mac[5 - i];
  pdu[10] = 0x34; pdu[11] = 0x12;
  const uint8_t ad[6] = {5, 0x09, 'L', 'o', 'n', 'g'};
  memcpy(pdu + 12, ad, 6);
  pdu[1] = (uint8_t)(1 + 9 + 6);
  zr_on_ble(39, ZR_PHY_CODED, 0, -93, pdu, (uint8_t)(2 + pdu[1]));
  g_in.clear();
  pump();
  efr::AdvExt x;
  got = false;
  for (const auto& f : g_in) if (f.type == efr::EV_ADV_EXT) got = efr::parseAdvExt(f.payload, f.len, &x);
  CHECK(got && x.ch == 39 && x.primPhy == efr::PHY_CODED && x.secPhy == efr::PHY_CODED && x.rssi == -93 && x.addrType == 1 &&
        !memcmp(x.mac, mac, 6) && x.adi == 0x1234 && x.txPower == 127 && x.n == 6 && !memcmp(x.data, ad, 6));
  // ENERGY with a busy threshold: the busy % after the bins
  n = efr::buildEnergy(true, 20, 45, 1, 400, 0, p, sizeof p, -80);
  CHECK(n == 9);
  a = req(efr::ENERGY, p, n);
  CHECK(a && a->payload[0] == efr::ST_OK);
  efr::Energy* e = new efr::Energy();
  got = false;
  for (int i = 0; i < 50 && !got; i++) {
    g_in.clear();
    tickMs(1);   // pumps into g_in
    for (const auto& f : g_in) if (f.type == efr::EV_ENERGY) got = efr::parseEnergy(f.payload, f.len, e);
  }
  CHECK(got && e->n == 26 && e->hasBusy && e->busy[17] == 62 && e->busy[0] == 1);
  CHECK(efr::buildEnergy(true, 0, 83, 1, 400, 0, p, sizeof p) == 8);
  // (1.1.1) the whole band with busy %: the bins in EV_ENERGY, the busy % in EV_BUSY right after - both reach the spectrum
  n = efr::buildEnergy(true, 0, 83, 1, 400, 0, p, sizeof p, -80);
  a = req(efr::ENERGY, p, n);
  CHECK(a && a->payload[0] == efr::ST_OK);
  bool gotE = false, gotB = false;
  efr::Energy* bz = new efr::Energy();
  for (int i = 0; i < 200 && !(gotE && gotB); i++) {
    g_in.clear();
    tickMs(1);
    for (const auto& f : g_in) {
      if (f.type == efr::EV_ENERGY) gotE = efr::parseEnergy(f.payload, f.len, e);
      if (f.type == efr::EV_BUSY) gotB = efr::parseBusy(f.payload, f.len, bz);
    }
  }
  CHECK(gotE && e->n == 84 && !e->hasBusy && gotB && bz->n == 84 && bz->hasBusy && bz->busy[37] == 62 && bz->busy[0] == 1);
  {
    efr::Spectrum sp;
    sp.add(*e, 1000);
    sp.addBusy(*bz);
    CHECK(sp.hasBusy() && sp.busy(37) > 0 && sp.busy(37) >= sp.busy(0));
  }
  delete bz;
  delete e;
  // RANGE: an answerer, a probe heard, its answer and the event back
  const uint8_t id[4] = {9, 8, 7, 6}, any[4] = {0, 0, 0, 0};
  n = efr::buildRange(2, 20, 0, 0, id, any, p, sizeof p);
  CHECK(n == 14);
  a = req(efr::RANGE, p, n);
  CHECK(a && a->payload[0] == efr::ST_OK);
  CHECK(efr::buildRange(1, 30, 1, 100, id, any, p, sizeof p) == 0);
  zr_rt_t pr = {ZR_RT_PROBE, {1, 2, 3, 4}, {9, 8, 7, 6}, 12, 127, 0, 50};
  uint8_t fr[40];
  uint8_t k = zr_rt_build(&pr, 1, fr, sizeof fr);
  zr_on_154(20, -80, 150, true, 0, fr, k);
  g_in.clear();
  pump();
  efr::RangeEv r;
  got = false;
  for (const auto& f : g_in) if (f.type == efr::EV_RANGE) got = efr::parseRange(f.payload, f.len, &r);
  CHECK(got && r.kind == 1 && r.n == 12 && r.rssi == -80 && r.lqi == 150 && !memcmp(r.id, pr.from, 4) && r.txFar == 50);
  CHECK(H.zbTx == 1);
  req(efr::STOP, nullptr, 0);
}

int main(int argc, char** argv) {
  if (argc > 1 && !strcmp(argv[1], "--drive")) return drive();
  testConstants();
  testFramesCross();
  testEndToEnd();
  testGbl();
  testXmodem();
  testDetect();
  testSafeInstall();
  testGithubRadio();
  testSpectrum();
  testQuietFloor();
  testLrBackend();
  testRadio110();
  testBeacon114();
  testAnswersApart();
  testRadioCrash();
  printf("\nEFR32: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
