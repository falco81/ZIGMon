// Native tests of the TI CC2652P's side (1.8.0, the SLZB-06U): the ROM bootloader's packets (byte for byte as the
// cc2538-bsl tool sends them), its answers, the chip read back, an install against a simulated ROM (erase, write with the
// blank chunks skipped, the CRC-32 check, a NACK and a wrong CRC caught), the image checks (an image that would lock the
// bootloader out is refused), Intel hex, Z-Stack MT (SYS_PING, SYS_VERSION) and the mode decisions. Run by run.sh.
//
//   test_ti <image.bin> ...   also checks real images (esp32/dist's Z-Stack builds): each must pass imageCheck.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/ti_bsl.h"
#include "../ZigmonGateway/ti_proto.h"

using namespace gw;

static int g_fail = 0, g_pass = 0;
#define CHECK(c)                                                         \
  do {                                                                   \
    if (c) g_pass++;                                                     \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } \
  } while (0)

static std::vector<uint8_t> V(std::initializer_list<int> l) {
  std::vector<uint8_t> v;
  for (int x : l) v.push_back((uint8_t)x);
  return v;
}

// ---- a simulated CC2652P ROM bootloader ------------------------------------------------------------------------------------
struct Rom : ti::Link {
  std::vector<uint8_t> flash = std::vector<uint8_t>(ti::CC2652_FLASH, 0xFF);
  std::vector<uint8_t> in, out;   // what the host wrote (not yet taken), what the ROM answers
  bool synced = false;
  uint8_t lastStatus = ti::STATUS_SUCCESS;
  uint32_t dlAddr = 0, dlLeft = 0;
  int nackWriteAt = -1;     // the Nth SEND_DATA answered NACK
  int writes = 0;
  bool corrupt = false;     // a byte written wrong (the CRC must catch it)
  bool dead = false;        // no bootloader
  int erases = 0, sectorErases = 0, downloads = 0;
  std::vector<std::vector<uint8_t>> packets;   // every command packet as received

  void write(const uint8_t* p, size_t n) override {
    if (dead) return;
    in.insert(in.end(), p, p + n);
    process();
  }
  size_t read(uint8_t* p, size_t cap, uint32_t) override {
    size_t n = out.size() < cap ? out.size() : cap;
    if (n) memcpy(p, out.data(), n);
    out.erase(out.begin(), out.begin() + n);
    return n;
  }
  void drain() override { out.clear(); }
  void ack(bool ok = true) { out.push_back(0x00); out.push_back(ok ? ti::ACK : ti::NACK); }
  void answer(const std::vector<uint8_t>& d) {
    uint8_t s = 0;
    for (uint8_t b : d) s = (uint8_t)(s + b);
    out.push_back((uint8_t)(d.size() + 2));
    out.push_back(s);
    out.insert(out.end(), d.begin(), d.end());
  }
  static uint32_t be(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
  void process() {
    for (;;) {
      if (!synced) {
        size_t i = 0;
        while (i + 1 < in.size() && !(in[i] == 0x55 && in[i + 1] == 0x55)) i++;
        if (i + 1 >= in.size()) { if (in.size() > 64) in.clear(); return; }
        in.erase(in.begin(), in.begin() + i + 2);
        synced = true;
        ack();
        continue;
      }
      // the host's ACK of an answer
      while (in.size() >= 2 && in[0] == 0x00 && (in[1] == ti::ACK || in[1] == ti::NACK)) in.erase(in.begin(), in.begin() + 2);
      while (!in.empty() && in[0] == 0x00) in.erase(in.begin());
      if (in.size() < 3) return;
      size_t size = in[0];
      if (in.size() < size) return;
      std::vector<uint8_t> pkt(in.begin(), in.begin() + size);
      in.erase(in.begin(), in.begin() + size);
      uint8_t sum = 0;
      for (size_t k = 2; k < size; k++) sum = (uint8_t)(sum + pkt[k]);
      if (sum != pkt[1]) { ack(false); continue; }
      packets.push_back(pkt);
      handle(pkt[2], pkt.data() + 3, size - 3);
    }
  }
  void handle(uint8_t cmd, const uint8_t* a, size_t n) {
    switch (cmd) {
      case ti::CMD_PING: ack(); lastStatus = 0x40; break;
      case ti::CMD_GET_STATUS: ack(); answer({lastStatus}); break;
      case ti::CMD_GET_CHIP_ID: ack(); answer({0x00, 0x00, 0xF0, 0x00}); lastStatus = 0x40; break;
      case ti::CMD_MEMORY_READ: {
        uint32_t addr = be(a);
        ack();
        if (addr == ti::ADDR_ICEPICK) answer({0x2F, 0x10, 0xB4, 0x3B});        // wafer 0xBB41, PG 3
        else if (addr == ti::ADDR_USER_ID) answer({0x00, 0x40, 0x01, 0x00});   // IEEE, 5x5 mm? (package bits 1)
        else if (addr == ti::ADDR_FLASH_SIZE) answer({0x2C, 0x00, 0x00, 0x00}); // 44 sectors of 8 KB
        else if (addr == ti::ADDR_IEEE) answer({0x44, 0x33, 0x22, 0x11});
        else if (addr == ti::ADDR_IEEE + 4) answer({0x88, 0x77, 0x66, 0x55});
        else answer({0, 0, 0, 0});
        lastStatus = 0x40;
        break;
      }
      case ti::CMD_BANK_ERASE:
        ack(); erases++;
        std::fill(flash.begin(), flash.end(), 0xFF);
        lastStatus = 0x40;
        break;
      case ti::CMD_SECTOR_ERASE: {
        ack(); sectorErases++;
        uint32_t addr = be(a);
        if (addr % 8192 || addr >= flash.size()) { lastStatus = 0x43; break; }
        std::fill(flash.begin() + addr, flash.begin() + addr + 8192, 0xFF);
        lastStatus = 0x40;
        break;
      }
      case ti::CMD_DOWNLOAD:
        ack(); downloads++;
        dlAddr = be(a); dlLeft = be(a + 4);
        lastStatus = (dlAddr + dlLeft <= flash.size() && dlLeft % 4 == 0) ? 0x40 : 0x43;
        break;
      case ti::CMD_SEND_DATA: {
        writes++;
        if (writes == nackWriteAt) { ack(false); break; }
        ack();
        if (n > dlLeft) { lastStatus = 0x42; break; }
        for (size_t i = 0; i < n; i++) flash[dlAddr + i] &= a[i];   // flash bits only go 1 -> 0
        if (corrupt && writes == 3) flash[dlAddr] ^= 0x01;
        dlAddr += (uint32_t)n; dlLeft -= (uint32_t)n;
        lastStatus = 0x40;
        break;
      }
      case ti::CMD_CRC32: {
        uint32_t addr = be(a), size = be(a + 4);
        ack();
        uint32_t c = ti::crc32(flash.data() + addr, size);
        // as the real ROM (seen on an SLZB-06U, and cc2538-bsl): most significant byte first
        answer(std::vector<uint8_t>{(uint8_t)(c >> 24), (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c});
        lastStatus = 0x40;
        break;
      }
      case ti::CMD_RESET: ack(); synced = false; break;
      default: ack(); lastStatus = 0x41;
    }
  }
};

// an image as Koenkk builds them: SP in RAM, a thumb reset vector, code, a gap, the CCFG with the bootloader enabled
static std::vector<uint8_t> image(uint32_t blConfig = 0xC5FE0FC5u) {
  std::vector<uint8_t> img(ti::CC2652_FLASH, 0xFF);
  uint32_t w[2] = {0x20013000u, 0x00025579u};
  memcpy(img.data(), w, 8);
  for (size_t i = 8; i < 0x30000; i++) img[i] = (uint8_t)(i * 7 + 3);
  for (size_t i = 0x40000; i < 0x40100; i++) img[i] = (uint8_t)i;      // something after a blank stretch
  uint8_t* ccfg = img.data() + ti::CC2652_FLASH - ti::CCFG_LEN;
  for (size_t i = 0; i < ti::CCFG_LEN; i++) ccfg[i] = (uint8_t)(0xA0 + i);
  memcpy(ccfg + ti::CCFG_BL_CONFIG, &blConfig, 4);
  return img;
}

static void testPackets() {
  printf("packets (as cc2538-bsl sends them)\n");
  uint8_t b[300];
  size_t n = ti::cmdPlain(ti::CMD_PING, b, sizeof b);
  CHECK(std::vector<uint8_t>(b, b + n) == V({0x03, 0x20, 0x20}));
  n = ti::cmdPlain(ti::CMD_GET_CHIP_ID, b, sizeof b);
  CHECK(std::vector<uint8_t>(b, b + n) == V({0x03, 0x28, 0x28}));
  n = ti::cmdAddrSize(ti::CMD_DOWNLOAD, 0x00001000, 0x00000100, b, sizeof b);
  CHECK(std::vector<uint8_t>(b, b + n) == V({0x0B, 0x32, 0x21, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00}));
  n = ti::cmdCrc32(0, 0x58000, b, sizeof b);
  CHECK(n == 15 && b[0] == 15 && b[2] == 0x27 && b[1] == (uint8_t)(0x27 + 0x05 + 0x80));
  n = ti::cmdMemRead32(0x50001318, b, sizeof b);
  CHECK(std::vector<uint8_t>(b, b + n) == V({0x09, (0x2A + 0x50 + 0x13 + 0x18 + 1 + 1) & 0xFF, 0x2A, 0x50, 0x00, 0x13, 0x18, 1, 1}));
  uint8_t d[4] = {1, 2, 3, 4};
  n = ti::cmdSendData(d, 4, b, sizeof b);
  CHECK(std::vector<uint8_t>(b, b + n) == V({0x07, 0x24 + 10, 0x24, 1, 2, 3, 4}));
  CHECK(ti::cmdSendData(d, 0, b, sizeof b) == 0);
  CHECK(ti::packet(0x24, d, 4, b, 6) == 0);   // too small an out
  // answers
  size_t used = 0;
  CHECK(ti::ackIn(V({0x12, 0x00, 0xCC}).data(), 3, &used) == 1 && used == 3);
  CHECK(ti::ackIn(V({0x00, 0x33}).data(), 2, &used) == 0);
  CHECK(ti::ackIn(V({0x00}).data(), 1, &used) == -1);
  uint8_t o[8];
  size_t on = 0;
  auto ans = V({0x00, 0x06, 0x40 + 1 + 2 + 3, 0x40, 1, 2, 3});
  CHECK(ti::answerIn(ans.data(), ans.size(), o, sizeof o, &on, &used) == 1 && on == 4 && o[0] == 0x40 && used == ans.size());
  CHECK(ti::answerIn(ans.data(), 4, o, sizeof o, &on, &used) == 0);
  ans[2] ^= 1;
  CHECK(ti::answerIn(ans.data(), ans.size(), o, sizeof o, &on, &used) == -1);
  CHECK(strcmp(ti::statusName(0x44), "flash failed") == 0);
  // chip: wafer and size, as the cc2538-bsl decoding
  ti::Chip c;
  uint8_t ice[4] = {0x2F, 0x10, 0xB4, 0x3B}, user[4] = {0x00, 0x40, 0x01, 0x00}, fs[4] = {0x2C, 0, 0, 0};
  CHECK(ti::chipFrom(ice, user, fs, &c) && c.waferId == 0xBB41 && c.pg == 3 && c.pageBytes == 8192 && c.flashBytes == 0x58000);
  uint8_t odd[4] = {0x2F, 0x10, 0x00, 0x30};
  CHECK(!ti::chipFrom(odd, user, fs, &c) && strstr(c.name, "unknown"));
  // CRC-32 as zlib
  CHECK(ti::crc32((const uint8_t*)"123456789", 9) == 0xCBF43926u);
  CHECK(ti::crc32Update(ti::crc32((const uint8_t*)"1234", 4), (const uint8_t*)"56789", 5) == 0xCBF43926u);
}

static void testImages(int argc, char** argv) {
  printf("images\n");
  ti::ImageInfo info;
  char why[120];
  auto img = image();
  CHECK(ti::imageCheck(img.data(), img.size(), ti::CC2652_FLASH, &info, why, sizeof why) == nullptr);
  CHECK(info.hasCcfg && info.bootloader && info.backdoor && info.backdoorDio == 15 && !info.backdoorHigh);
  CHECK(info.crc == ti::crc32(img.data(), img.size()) && info.fingerprint == ti::crc32(img.data(), 0x10000));
  // a CCFG that turns the bootloader off, or its backdoor: refused
  auto off = image(0x00FE0FC5u);
  CHECK(ti::imageCheck(off.data(), off.size(), ti::CC2652_FLASH, &info, why, sizeof why) && strstr(why, "bootloader"));
  auto nobd = image(0xC5FE0F00u);
  CHECK(ti::imageCheck(nobd.data(), nobd.size(), ti::CC2652_FLASH, &info, why, sizeof why) && strstr(why, "backdoor"));
  // not a program; too big; odd size; reaching the CCFG page without being whole
  auto junk = std::vector<uint8_t>(0x1000, 0x41);
  CHECK(ti::imageCheck(junk.data(), junk.size(), ti::CC2652_FLASH, &info, why, sizeof why) != nullptr);
  auto big = image();
  big.resize(ti::CC2652_FLASH + 4, 0xFF);
  CHECK(ti::imageCheck(big.data(), big.size(), ti::CC2652_FLASH, &info, why, sizeof why) != nullptr);
  auto oddsz = image();
  oddsz.resize(0x30002);
  CHECK(ti::imageCheck(oddsz.data(), oddsz.size(), ti::CC2652_FLASH, &info, why, sizeof why) != nullptr);
  auto almost = image();
  almost.resize(ti::CC2652_FLASH - 0x100);
  CHECK(ti::imageCheck(almost.data(), almost.size(), ti::CC2652_FLASH, &info, why, sizeof why) != nullptr);
  auto part = image();
  part.resize(0x40100);
  CHECK(ti::imageCheck(part.data(), part.size(), ti::CC2652_FLASH, &info, why, sizeof why) == nullptr && !info.hasCcfg);
  // Intel hex
  const char* hex =
      ":020000040000FA\n"
      ":100000000030012001790200000000000000000023\n"
      ":040010001122334442\n"
      ":00000001FF\n";
  std::vector<uint8_t> bin(ti::CC2652_FLASH);
  uint32_t top = 0;
  CHECK(ti::hexToBin(hex, strlen(hex), bin.data(), ti::CC2652_FLASH, &top, why, sizeof why) && top == 0x14);
  CHECK(bin[0] == 0x00 && bin[1] == 0x30 && bin[3] == 0x20 && bin[0x10] == 0x11 && bin[0x13] == 0x44 && bin[0x14] == 0xFF);
  std::string badsum = hex;
  badsum[45] = badsum[45] == '0' ? '1' : '0';
  CHECK(!ti::hexToBin(badsum.data(), badsum.size(), bin.data(), ti::CC2652_FLASH, &top, why, sizeof why) && strstr(why, "line 2"));
  const char* outside = ":02000004000AF0\n:040000001122334452\n:00000001FF\n";   // 0xA0000: beyond 352 KB
  CHECK(!ti::hexToBin(outside, strlen(outside), bin.data(), ti::CC2652_FLASH, &top, why, sizeof why) && strstr(why, "outside"));
  // an extended address of 0xFFFF and a record at 0xFFF8: 0xFFFFFFF8 + 16 wraps to 8 in 32 bits - refused, nothing written
  const char* wrap = ":02000004FFFFFC\n:10FFF80011111111111111111111111111111111E9\n:00000001FF\n";
  CHECK(!ti::hexToBin(wrap, strlen(wrap), bin.data() + 16, ti::CC2652_FLASH - 16, &top, why, sizeof why) && strstr(why, "outside"));
  CHECK(bin[8] == 0xFF && bin[15] == 0xFF);
  // real images given on the command line (esp32/dist's)
  for (int i = 1; i < argc; i++) {
    FILE* f = fopen(argv[i], "rb");
    CHECK(f != nullptr);
    if (!f) continue;
    std::vector<uint8_t> b(ti::CC2652_FLASH + 16);
    size_t n = fread(b.data(), 1, b.size(), f);
    fclose(f);
    const char* bad = ti::imageCheck(b.data(), n, ti::CC2652_FLASH, &info, why, sizeof why);
    printf("  %s: %s (crc %08x, fingerprint %08x)\n", argv[i], bad ? bad : "ok", (unsigned)info.crc, (unsigned)info.fingerprint);
    CHECK(bad == nullptr && info.backdoorDio == 15 && !info.backdoorHigh);
  }
}

static void testInstall() {
  printf("install against a simulated ROM\n");
  auto img = image();
  {
    Rom rom;
    ti::Bsl bsl(rom);
    CHECK(bsl.sync());
    ti::Chip c;
    CHECK(bsl.chip(&c) && c.waferId == 0xBB41 && c.flashBytes == ti::CC2652_FLASH);
    uint8_t ieee[8];
    CHECK(bsl.ieee(ieee) && ieee[0] == 0x55 && ieee[3] == 0x88 && ieee[4] == 0x11 && ieee[7] == 0x44);
    char why[120] = "";
    // (1.10.2) the progress counts the bytes written, not the flash: the blank stretch is no part of it, it never goes
    // back, and it ends at its total (counting the flash, a router's half-blank image stopped the bar at ~53 %)
    struct P { uint32_t done = 0, total = 0, calls = 0; bool back = false; } pr;
    auto prog = [](void* ctx, uint32_t done, uint32_t total) {
      P* q = (P*)ctx;
      q->back = q->back || done < q->done || (q->total && total != q->total);
      q->done = done; q->total = total; q->calls++;
      return true;
    };
    CHECK(bsl.install(img.data(), img.size(), ti::CC2652_FLASH, prog, &pr, why, sizeof why));
    if (why[0]) printf("  %s\n", why);
    CHECK(rom.flash == img && rom.erases == 1);
    CHECK(pr.calls > 2 && !pr.back && pr.done == pr.total && pr.total <= img.size() - 0x10000);
    // the blank stretch (0x30000..0x40000) skipped: a new DOWNLOAD after it, and no SEND_DATA of all-0xFF
    CHECK(rom.downloads >= 3);
    bool blankSent = false;
    for (auto& p : rom.packets)
      if (p[2] == ti::CMD_SEND_DATA) {
        bool all = true;
        for (size_t k = 3; k < p.size(); k++) all = all && p[k] == 0xFF;
        blankSent = blankSent || all;
      }
    CHECK(!blankSent);
    CHECK(bsl.reset() && !rom.synced);
  }
  {
    // a partial image: only its pages erased, the CCFG kept
    Rom rom;
    auto ccfgBefore = std::vector<uint8_t>(rom.flash.end() - ti::CCFG_LEN, rom.flash.end());
    std::fill(rom.flash.end() - ti::CCFG_LEN, rom.flash.end(), 0x5A);
    auto part = image();
    part.resize(0x40100);
    ti::Bsl bsl(rom);
    char why[120] = "";
    CHECK(bsl.sync() && bsl.install(part.data(), part.size(), ti::CC2652_FLASH, nullptr, nullptr, why, sizeof why));
    CHECK(rom.erases == 0 && rom.sectorErases == 33 && rom.flash[ti::CC2652_FLASH - 1] == 0x5A);
    (void)ccfgBefore;
  }
  {
    // a NACK while writing: stopped, said
    Rom rom;
    rom.nackWriteAt = 5;
    ti::Bsl bsl(rom);
    char why[120] = "";
    CHECK(bsl.sync() && !bsl.install(img.data(), img.size(), ti::CC2652_FLASH, nullptr, nullptr, why, sizeof why));
    CHECK(strstr(why, "NACK") != nullptr);
  }
  {
    // a byte written wrong: the CRC-32 check catches it
    Rom rom;
    rom.corrupt = true;
    ti::Bsl bsl(rom);
    char why[120] = "";
    CHECK(bsl.sync() && !bsl.install(img.data(), img.size(), ti::CC2652_FLASH, nullptr, nullptr, why, sizeof why));
    CHECK(strstr(why, "CRC-32") != nullptr);
  }
  {
    // an image that locks the bootloader out: refused before anything is erased
    Rom rom;
    auto off = image(0x00FE0FC5u);
    ti::Bsl bsl(rom);
    char why[120] = "";
    CHECK(bsl.sync() && !bsl.install(off.data(), off.size(), ti::CC2652_FLASH, nullptr, nullptr, why, sizeof why));
    CHECK(rom.erases == 0 && rom.packets.empty());
  }
  {
    // stopped by the caller
    Rom rom;
    ti::Bsl bsl(rom);
    char why[120] = "";
    auto stop = [](void*, uint32_t done, uint32_t) { return done < 2000; };
    CHECK(bsl.sync() && !bsl.install(img.data(), img.size(), ti::CC2652_FLASH, stop, nullptr, why, sizeof why));
    CHECK(strcmp(why, "stopped") == 0);
  }
  {
    // no bootloader at all
    Rom rom;
    rom.dead = true;
    ti::Bsl bsl(rom);
    CHECK(!bsl.sync() && strstr(bsl.lastError(), "does not answer"));
  }
}

static void testMt() {
  printf("Z-Stack MT\n");
  uint8_t b[64];
  size_t n = ti::mtSysPing(b, sizeof b);
  CHECK(std::vector<uint8_t>(b, b + n) == V({0xFE, 0x00, 0x21, 0x01, 0x20}));
  n = ti::mtSysVersion(b, sizeof b);
  CHECK(std::vector<uint8_t>(b, b + n) == V({0xFE, 0x00, 0x21, 0x02, 0x23}));
  // a SYS_VERSION answer of a Koenkk 20250321 coordinator, with noise and a broken frame before it
  uint8_t ver[] = {0x02, 0x02, 0x02, 0x07, 0x01, 0xD1, 0xFE, 0x34, 0x01};   // rev 20250321 = 0x0134FED1
  uint8_t frame[32];
  size_t fn = ti::mtFrame(0x61, 0x02, ver, sizeof ver, frame, sizeof frame);
  std::vector<uint8_t> rx = V({0x00, 0xFE, 0x02, 0x61, 0x01, 0x59, 0x06, 0x00});   // a ping answer with a bad FCS
  rx.insert(rx.end(), frame, frame + fn);
  uint8_t ping[2] = {0x59, 0x06};
  fn = ti::mtFrame(0x61, 0x01, ping, 2, frame, sizeof frame);
  rx.insert(rx.end(), frame, frame + fn);
  size_t from = 0;
  ti::MtFrame f;
  ti::ZnpVersion v;
  CHECK(ti::mtNext(rx.data(), rx.size(), &from, &f) && ti::mtVersion(f, &v) && v.product == 2 && v.revision == 20250321u);
  char t[40];
  ti::znpVersionText(v, t, sizeof t);
  CHECK(strcmp(t, "Z-Stack 3.x.0 20250321") == 0);
  uint16_t caps = 0;
  CHECK(ti::mtNext(rx.data(), rx.size(), &from, &f) && ti::mtPingAnswer(f, &caps) && caps == 0x0659);
  CHECK(!ti::mtNext(rx.data(), rx.size(), &from, &f));
  // half a frame: not yet
  from = 0;
  CHECK(!ti::mtNext(frame, fn - 1, &from, &f));
}

static void testModes() {
  printf("modes\n");
  CHECK(ti::modeFromId("coordinator") == ti::MODE_COORDINATOR && ti::modeFromId("router") == ti::MODE_ROUTER);
  CHECK(ti::modeFromId("zigbee_ncp") == -1 && ti::modeFromId(nullptr) == -1);
  auto d = ti::decide(ti::MODE_COORDINATOR, ti::FOUND_ZNP, false);
  CHECK(d.state == ti::MS_RUNNING && d.run && d.bridge);
  d = ti::decide(ti::MODE_COORDINATOR, ti::FOUND_SILENT, true);
  CHECK(d.state == ti::MS_NEEDS_IMAGE && !d.run && !d.bridge);
  d = ti::decide(ti::MODE_ROUTER, ti::FOUND_SILENT, true);
  CHECK(d.state == ti::MS_RUNNING && d.run && !d.bridge);
  d = ti::decide(ti::MODE_ROUTER, ti::FOUND_SILENT, false);
  CHECK(d.state == ti::MS_ASSUMED && d.run);
  d = ti::decide(ti::MODE_ROUTER, ti::FOUND_ZNP, false);
  CHECK(d.state == ti::MS_NEEDS_IMAGE && !d.run);
  d = ti::decide(ti::MODE_ROUTER, ti::FOUND_EMPTY, false);
  CHECK(d.state == ti::MS_EMPTY && !d.run);
  d = ti::decide(ti::MODE_COORDINATOR, ti::FOUND_NOTHING, false);
  CHECK(d.state == ti::MS_NO_ANSWER && !d.run);
  // (Thread) an OpenThread RCP: bridged in its mode, an image to install in the others
  CHECK(ti::modeFromId("thread_rcp") == ti::MODE_THREAD_RCP && !strcmp(ti::foundName(ti::FOUND_RCP), "rcp"));
  d = ti::decide(ti::MODE_THREAD_RCP, ti::FOUND_RCP, false);
  CHECK(d.state == ti::MS_RUNNING && d.run && d.bridge);
  d = ti::decide(ti::MODE_THREAD_RCP, ti::FOUND_ZNP, false);
  CHECK(d.state == ti::MS_NEEDS_IMAGE && !d.run && !d.bridge);
  d = ti::decide(ti::MODE_ROUTER, ti::FOUND_RCP, true);
  CHECK(d.state == ti::MS_NEEDS_IMAGE && !d.run);
  d = ti::decide(ti::MODE_COORDINATOR, ti::FOUND_RCP, false);
  CHECK(d.state == ti::MS_NEEDS_IMAGE && !d.bridge);
  // (1.9.0) ZIGMon radio: handed over to the ZIGMon radio client when it answers; never bridged; others need its image
  CHECK(ti::modeFromId("zigmon") == ti::MODE_ZIGMON && !strcmp(ti::foundName(ti::FOUND_ZIGMON), "zigmon"));
  d = ti::decide(ti::MODE_ZIGMON, ti::FOUND_ZIGMON, false);
  CHECK(d.state == ti::MS_RUNNING && d.run && d.handOver && !d.bridge);
  d = ti::decide(ti::MODE_ZIGMON, ti::FOUND_ZNP, false);
  CHECK(d.state == ti::MS_NEEDS_IMAGE && !d.run && !d.handOver);
  // (1.10.0) ZIGMon's Z-Stack router build: its console answers - handed to the client (the router cards); Koenkk's plain
  // router says nothing: run, not handed; in another mode the router build is another firmware
  CHECK(!strcmp(ti::foundName(ti::FOUND_ROUTER_CLI), "router_cli"));
  d = ti::decide(ti::MODE_ROUTER, ti::FOUND_ROUTER_CLI, false);
  CHECK(d.state == ti::MS_RUNNING && d.run && d.handOver && !d.bridge);
  // (1.10.1) a silent router is handed over too: the page is the EFR32 router's, its console asked again
  d = ti::decide(ti::MODE_ROUTER, ti::FOUND_SILENT, true);
  CHECK(d.state == ti::MS_RUNNING && d.run && d.handOver && !d.bridge);
  d = ti::decide(ti::MODE_ROUTER, ti::FOUND_SILENT, false);
  CHECK(d.state == ti::MS_ASSUMED && d.run && d.handOver);
  d = ti::decide(ti::MODE_COORDINATOR, ti::FOUND_ROUTER_CLI, false);
  CHECK(d.state == ti::MS_NEEDS_IMAGE && !d.run && !d.handOver);
  d = ti::decide(ti::MODE_ZIGMON, ti::FOUND_ROUTER_CLI, false);
  CHECK(d.state == ti::MS_NEEDS_IMAGE && !d.handOver);
  d = ti::decide(ti::MODE_COORDINATOR, ti::FOUND_ZIGMON, false);
  CHECK(d.state == ti::MS_NEEDS_IMAGE && !d.handOver);
  d = ti::decide(ti::MODE_ROUTER, ti::FOUND_ZIGMON, true);
  CHECK(d.state == ti::MS_NEEDS_IMAGE && !d.run);
  d = ti::decide(ti::MODE_COORDINATOR, ti::FOUND_ZNP, false);
  CHECK(!d.handOver);
  d = ti::decide(ti::MODE_OFF, ti::FOUND_ZNP, false);
  CHECK(d.state == ti::MS_OFF && !d.run && !d.bridge);
}

// (1.9.0) the SLZB-06U's radio on the EFR32's page: its modes under that page's names, its states in its words
static void testEfrPage() {
  CHECK(!strcmp(ti::efrModeId(ti::MODE_COORDINATOR), "zigbee_ncp") && !strcmp(ti::efrModeId(ti::MODE_ROUTER), "zigbee_router"));
  CHECK(!strcmp(ti::efrModeId(ti::MODE_THREAD_RCP), "thread_rcp") && !strcmp(ti::efrModeId(ti::MODE_ZIGMON), "zigmon"));
  CHECK(!strcmp(ti::efrModeId(ti::MODE_OFF), "") && !strcmp(ti::efrModeId(99), ""));
  for (int m = ti::MODE_COORDINATOR; m < ti::MODE_COUNT; m++) {
    CHECK(ti::modeFromEfrId(ti::efrModeId(m)) == m);   // both ways
    CHECK(ti::modeFromEfrId(ti::modeId(m)) == m);      // the page of 1.8.0 (and ZIGMon's /ti-radio) say it so
    CHECK(*ti::modeProduct(m));
  }
  CHECK(ti::modeFromEfrId("off") == -1 && ti::modeFromEfrId("") == -1 && ti::modeFromEfrId(nullptr) == -1 && ti::modeFromEfrId("ember") == -1);
  CHECK(!strcmp(ti::modeProduct(ti::MODE_ROUTER), "Z-Stack router") && !strcmp(ti::modeProduct(ti::MODE_ZIGMON), "ZIGMon radio"));
  CHECK(!strcmp(ti::efrModeState(0, ti::MS_RUNNING), "off"));
  CHECK(!strcmp(ti::efrModeState(1, ti::MS_RUNNING), "starting") && !strcmp(ti::efrModeState(5, ti::MS_RUNNING), "starting"));
  CHECK(!strcmp(ti::efrModeState(2, ti::MS_RUNNING), "running") && !strcmp(ti::efrModeState(2, ti::MS_ASSUMED), "assumed"));
  CHECK(!strcmp(ti::efrModeState(3, ti::MS_NEEDS_IMAGE), "needs_image") && !strcmp(ti::efrModeState(4, ti::MS_EMPTY), "needs_image"));
  CHECK(!strcmp(ti::efrModeState(6, ti::MS_NO_ANSWER), "no_answer"));
}

int main(int argc, char** argv) {
  testPackets();
  testImages(argc, argv);
  testInstall();
  testMt();
  testModes();
  testEfrPage();
  printf("ti: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
