// Native tests of the EFR32 second radio's portable parts (PROTOCOL.md 14): the ESP32's protocol code
// (efr_link) against the EFR32 firmware's own (efr32/src, compiled here for x86 with its host HAL), the
// XMODEM-CRC sender against a simulated Gecko bootloader, the banner, the ASH/HDLC detection, .gbl
// checks, the spectrum, and the Light remotes module's EFR32 backend (lr_radio). Run by run.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/efr_boot.h"
#include "../ZigmonGateway/efr_link.h"
#include "../ZigmonGateway/efr_spectrum.h"
#include "../ZigmonGateway/lr_model.h"
#include "../ZigmonGateway/lr_proto.h"
#include "../ZigmonGateway/lr_radio.h"

extern "C" {
#include "../../efr32/src/zr_app.h"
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
  CHECK(efr::PROTO_VERSION == ZR_PROTO_VERSION && efr::INFO_LEN == ZR_INFO_LEN && efr::TIMEOUT_MS == ZR_TIMEOUT_MS);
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
    if (f.type == efr::answerOf(type) && f.seq == (uint8_t)(g_seq - 1)) return &f;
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
  zr_on_ble(39, -48, pdu, 11);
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
static std::vector<uint8_t> makeGbl(size_t imageLen, uint32_t addr, uint32_t appType, const char* product, bool bootloaderTag = false) {
  std::vector<uint8_t> g;
  auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) g.push_back((uint8_t)(v >> (8 * i))); };
  u32(0x03A617EB); u32(8); u32(0x03000000); u32(0);
  u32(0xF40A0AF4); u32(28); u32(appType); u32(0x00010000); u32(0);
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
  FILE* f = fopen(ESP_TESTS_DIR "/../../efr32/dist/zigmon-radio-1.0.0.gbl", "rb");
  if (f) {
    std::vector<uint8_t> d(200000);
    size_t n = fread(d.data(), 1, d.size(), f);
    fclose(f);
    CHECK(efr::gblCheck(d.data(), n, &gi) == nullptr && gi.kind == efr::GBL_ZIGMON && gi.appVersion == 0x00010000 &&
          std::string(gi.product) == "ZIGMon radio");
    printf("  efr32/dist/zigmon-radio-1.0.0.gbl: %zu bytes, OK\n", n);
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

int main(int argc, char** argv) {
  if (argc > 1 && !strcmp(argv[1], "--drive")) return drive();
  testConstants();
  testFramesCross();
  testEndToEnd();
  testGbl();
  testXmodem();
  testDetect();
  testSpectrum();
  testLrBackend();
  printf("\nEFR32: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
