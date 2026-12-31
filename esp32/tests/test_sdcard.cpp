// (audio 1.3.0, deck 1.4.0, screen 1.5.0) Native tests of the microSD card's portable logic (sd_logic.h): WAV headers
// written and read back (and the ones that do not play refused), the mono mix, MP3 recognised, the names and paths a
// card file may have (no "..", no other folder, length limits), where a recording goes, FORMAT typed, the CRC, the
// cache's file heads, which page leaves PSRAM and which come back first, the deck store's SHA, spill and adopt
// (deck_image.h), and the IMU's pick-up / shake detector.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/deck_image.h"
#include "../ZigmonGateway/sd_logic.h"

using namespace gw;
using namespace gw::sdlogic;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

static void testWav() {
  uint8_t h[WAV_HEAD];
  wavHeader(h, 16000, 1, 16, 32000);
  CHECK(!memcmp(h, "RIFF", 4) && rd32(h + 4) == 36 + 32000 && !memcmp(h + 8, "WAVEfmt ", 8));
  CHECK(rd16(h + 20) == 1 && rd16(h + 22) == 1 && rd32(h + 24) == 16000 && rd32(h + 28) == 32000);
  CHECK(rd16(h + 32) == 2 && rd16(h + 34) == 16 && !memcmp(h + 36, "data", 4) && rd32(h + 40) == 32000);
  WavInfo w;
  CHECK(wavParse(h, sizeof h, 44 + 32000, &w) == nullptr);
  CHECK(w.rate == 16000 && w.channels == 1 && w.bits == 16 && w.align == 2 && w.dataAt == 44 && w.dataLen == 32000);
  CHECK(wavMs(w) == 1000);
  // a recording cut off (the power went before its header was patched): the data length 0 -> what the file holds
  wavHeader(h, 16000, 1, 16, 0);
  CHECK(wavParse(h, sizeof h, 44 + 16001, &w) == nullptr && w.dataLen == 16000 && wavMs(w) == 500);
  // longer than the file: cut to it
  wavHeader(h, 22050, 2, 16, 1000000);
  CHECK(wavParse(h, sizeof h, 44 + 8820, &w) == nullptr && w.dataLen == 8820 && wavMs(w) == 100);
  // a LIST chunk before fmt and data (as many editors write)
  std::vector<uint8_t> f;
  auto put = [&](const char* s, size_t n) { f.insert(f.end(), (const uint8_t*)s, (const uint8_t*)s + n); };
  auto p32 = [&](uint32_t v) { uint8_t b[4]; le32(b, v); f.insert(f.end(), b, b + 4); };
  put("RIFF", 4); p32(0); put("WAVE", 4);
  put("LIST", 4); p32(5); put("INFOx", 5); f.push_back(0);   // odd: padded
  wavHeader(h, 8000, 2, 8, 400);
  f.insert(f.end(), h + 12, h + 44);
  CHECK(wavParse(f.data(), f.size(), (uint32_t)f.size() + 400, &w) == nullptr && w.dataAt == f.size() && w.align == 2 &&
        w.rate == 8000 && w.bits == 8 && w.channels == 2 && w.dataLen == 400);
  // refused: not RIFF, compressed, 24 bit, 96 kHz, 6 channels, no data in the head
  CHECK(wavParse((const uint8_t*)"ID3\x04\0\0\0\0\0\0\0\0", 12, 1000, &w) != nullptr);
  wavHeader(h, 16000, 1, 16, 10);
  le16(h + 20, 2);   // ADPCM
  CHECK(wavParse(h, sizeof h, 100, &w) != nullptr);
  wavHeader(h, 16000, 1, 24, 10);
  CHECK(wavParse(h, sizeof h, 100, &w) != nullptr);
  wavHeader(h, 96000, 1, 16, 10);
  CHECK(wavParse(h, sizeof h, 100, &w) != nullptr);
  wavHeader(h, 16000, 6, 16, 10);
  CHECK(wavParse(h, sizeof h, 100, &w) != nullptr);
  CHECK(wavParse(h, 36, 100, &w) != nullptr);
  // WAVE_FORMAT_EXTENSIBLE with the PCM sub-format plays
  std::vector<uint8_t> e;
  auto ep = [&](const char* s, size_t n) { e.insert(e.end(), (const uint8_t*)s, (const uint8_t*)s + n); };
  auto e16 = [&](uint16_t v) { uint8_t b[2]; le16(b, v); e.insert(e.end(), b, b + 2); };
  auto e32 = [&](uint32_t v) { uint8_t b[4]; le32(b, v); e.insert(e.end(), b, b + 4); };
  ep("RIFF", 4); e32(0); ep("WAVE", 4); ep("fmt ", 4); e32(40);
  e16(0xFFFE); e16(2); e32(44100); e32(44100 * 4); e16(4); e16(16); e16(22); e16(16); e32(3);
  e16(1); e.insert(e.end(), 14, 0);   // the sub-format GUID: PCM
  ep("data", 4); e32(4);
  CHECK(wavParse(e.data(), e.size(), (uint32_t)e.size() + 4, &w) == nullptr && w.rate == 44100 && w.channels == 2);
  // the mono mix: 16-bit stereo averaged, 8-bit unsigned centred
  uint8_t st[8];
  le16(st, (uint16_t)1000); le16(st + 2, (uint16_t)3000); le16(st + 4, (uint16_t)-2000); le16(st + 6, (uint16_t)0);
  WavInfo s16{44100, 2, 16, 4, 44, 8};
  int16_t m[2];
  toMono(st, 2, s16, m);
  CHECK(m[0] == 2000 && m[1] == -1000);
  uint8_t u8[3] = {128, 255, 0};
  WavInfo s8{8000, 1, 8, 1, 44, 3};
  int16_t m8[3];
  toMono(u8, 3, s8, m8);
  CHECK(m8[0] == 0 && m8[1] == 127 * 256 && m8[2] == -128 * 256);
}

static void testMp3() {
  uint8_t id3[10] = {'I', 'D', '3', 4, 0, 0, 0, 0, 2, 1};   // 2 * 128 + 1 = 257 bytes of tag
  CHECK(id3Skip(id3, 10) == 10 + 257);
  id3[5] = 0x10;   // a footer
  CHECK(id3Skip(id3, 10) == 20 + 257);
  CHECK(id3Skip((const uint8_t*)"RIFFxxxxxx", 10) == 0);
  uint8_t bad[10] = {'I', 'D', '3', 4, 0, 0, 0x80, 0, 0, 0};
  CHECK(id3Skip(bad, 10) == 0);
  uint32_t kbps = 0, rate = 0;
  const uint8_t f1[4] = {0xFF, 0xFB, 0x90, 0x64};   // MPEG1 Layer III, 128 kbit/s, 44.1 kHz
  CHECK(mp3Frame(f1, &kbps, &rate) && kbps == 128 && rate == 44100);
  const uint8_t f2[4] = {0xFF, 0xF3, 0x80, 0x00};   // MPEG2 Layer III, 64 kbit/s, 22.05 kHz
  CHECK(mp3Frame(f2, &kbps, &rate) && kbps == 64 && rate == 22050);
  const uint8_t l2[4] = {0xFF, 0xFD, 0x90, 0x00};   // Layer II: not played
  CHECK(!mp3Frame(l2, &kbps, &rate));
  const uint8_t no[4] = {'R', 'I', 'F', 'F'};
  CHECK(!mp3Frame(no, &kbps, &rate));
}

static void testNames() {
  CHECK(validName("doorbell.wav") && validName("Bell (2) + echo.MP3") && validName("a.wav") && validName("x-y_z.wave"));
  CHECK(!validName("") && !validName(nullptr) && !validName(".wav") && !validName(".hidden.wav") && !validName("a.txt"));
  CHECK(!validName("../x.wav") && !validName("a/b.wav") && !validName("a\\b.wav") && !validName("x..wav"));
  CHECK(!validName(" a.wav") && !validName("a.wav ") && !validName("a:b.wav") && !validName("caf\xc3\xa9.wav"));
  std::string longest(NAME_LEN - 1 - 4, 'a');
  CHECK(validName((longest + ".wav").c_str()));
  CHECK(!validName((longest + "a.wav").c_str()));   // 64 characters: one too many
  CHECK(kindOf("x.WAV") == K_WAV && kindOf("x.mp3") == K_MP3 && kindOf("x.ogg") == K_NONE);
  char out[PATH_LEN];
  Dir d = D_BAD;
  CHECK(cleanPath("/sounds/bell.wav", out, sizeof out, &d) && !strcmp(out, "/sounds/bell.wav") && d == D_SOUNDS);
  CHECK(cleanPath("sd:/rec/rec-1.wav", out, sizeof out, &d) && !strcmp(out, "/rec/rec-1.wav") && d == D_REC);
  CHECK(cleanPath("rec/a.mp3", out, sizeof out) && !strcmp(out, "/rec/a.mp3"));
  CHECK(!cleanPath("/sounds/../zigmon/deck.bin", out, sizeof out) && out[0] == 0);
  CHECK(!cleanPath("/sounds/../../etc.wav", out, sizeof out));
  CHECK(!cleanPath("/zigmon/deck/p0-0.pic", out, sizeof out));
  CHECK(!cleanPath("/sounds/sub/x.wav", out, sizeof out));
  CHECK(!cleanPath("/sounds/", out, sizeof out) && !cleanPath("", out, sizeof out) && !cleanPath(nullptr, out, sizeof out));
  CHECK(!cleanPath("/Sounds/x.wav", out, sizeof out));
  CHECK(!cleanPath("/sounds/bell.wav", out, 20));   // too small a buffer: refused, not cut
  CHECK(cleanPath(("/sounds/" + longest + ".wav").c_str(), out, sizeof out) && strlen(out) == 8 + NAME_LEN - 1);
}

static void testRecording() {
  CHECK(recToOf("zigmon") == RT_ZIGMON && recToOf("sd") == RT_SD && recToOf("both") == RT_BOTH && recToOf("card") < 0);
  CHECK(!strcmp(recToName(RT_BOTH), "both") && !strcmp(recToName(RT_SD), "sd") && !strcmp(recToName(RT_ZIGMON), "zigmon"));
  RecPlan p = recPlan(RT_ZIGMON, false, false, true);
  CHECK(p.upload && !p.card);
  p = recPlan(RT_SD, false, false, true);
  CHECK(!p.upload && p.card);
  p = recPlan(RT_BOTH, false, false, true);
  CHECK(p.upload && p.card);
  p = recPlan(RT_SD, true, false, true);    // live listening: always ZIGMon (and not onto the card for "sd")
  CHECK(p.upload && p.card);
  p = recPlan(RT_SD, false, false, false);  // no card: to ZIGMon as before
  CHECK(p.upload && !p.card);
  p = recPlan(RT_BOTH, false, false, false);
  CHECK(p.upload && !p.card);
  p = recPlan(RT_ZIGMON, false, true, true);   // the page's own recording: the card only
  CHECK(!p.upload && p.card);
  p = recPlan(RT_ZIGMON, false, true, false);
  CHECK(!p.upload && !p.card);
  char n[40];
  recName(n, sizeof n, 1798657502, 10);   // 2026-12-30 19:05:02 UTC
  CHECK(!strcmp(n, "rec-20261230-190502.wav") && validName(n));
  recName(n, sizeof n, 951782400, 10);    // 2000-02-29 (before 2020: the clock not set) -> the uptime
  CHECK(!strcmp(n, "rec-up10.wav") && validName(n));
  recName(n, sizeof n, 1709164800, 0);    // 2024-02-29 00:00:00
  CHECK(!strcmp(n, "rec-20240229-000000.wav"));
  CHECK(cardFull(CARD_RESERVE + 1000, 2000) && !cardFull(CARD_RESERVE + 3000, 2000) && cardFull(0, 0));
  CHECK(formatConfirmed("FORMAT") && !formatConfirmed("format") && !formatConfirmed("FORMAT ") && !formatConfirmed("") &&
        !formatConfirmed(nullptr) && !formatConfirmed("ERASE"));
}

static void testCache() {
  CHECK(crc32("123456789", 9) == 0xCBF43926u);
  CHECK(crc32("", 0) == 0);
  uint8_t body[100];
  for (int i = 0; i < 100; i++) body[i] = (uint8_t)(i * 7);
  BlobHead h = blobHead(1, 42, body, sizeof body);
  CHECK(blobHeadOk(h, 1, sizeof body) && blobBodyOk(h, body) && h.rev == 42);
  CHECK(!blobHeadOk(h, 2, sizeof body) && !blobHeadOk(h, 1, sizeof body + 1));   // another kind, another build's size
  body[50] ^= 1;
  CHECK(!blobBodyOk(h, body));   // a torn write
  h.magic ^= 1;
  CHECK(!blobHeadOk(h, 1, sizeof body));
  PicHead p;
  memset(&p, 0, sizeof p);
  p.magic = PIC_MAGIC; p.ver = CACHE_VER; p.page = 2; p.tile = 5; p.w = 76; p.h = 60; p.rev = 9; p.img = 3;
  strcpy(p.id, "light:kitchen");
  strcpy(p.sha, "0123abcd");
  uint32_t len = (uint32_t)sizeof(PicHead) + 76 * 60 * 2;
  CHECK(picHeadOk(p, 9, 2, 5, "light:kitchen", len, 320));
  CHECK(!picHeadOk(p, 10, 2, 5, "light:kitchen", len, 320));   // another layout
  CHECK(!picHeadOk(p, 9, 2, 6, "light:kitchen", len, 320));    // another place
  CHECK(!picHeadOk(p, 9, 2, 5, "light:hall", len, 320));       // another tile there now
  CHECK(!picHeadOk(p, 9, 2, 5, "light:kitchen", len - 2, 320));   // cut short
  p.w = 400;
  CHECK(!picHeadOk(p, 9, 2, 5, "light:kitchen", (uint32_t)sizeof(PicHead) + 400 * 60 * 2, 320));
  p.w = 76;
  memset(p.id, 'x', sizeof p.id);   // no NUL
  CHECK(!picHeadOk(p, 9, 2, 5, "light:kitchen", len, 320));
  char path[48];
  picPath(path, sizeof path, 7, 11);
  CHECK(!strcmp(path, "/zigmon/deck/p7-11.pic"));
  CHECK(validSha("0123456789abcdef") && !validSha("ABCDEF12") && !validSha("12") && !validSha(nullptr) &&
        !validSha(std::string(65, 'a').c_str()) && validSha(std::string(64, 'a').c_str()));
  // which page leaves PSRAM: the furthest from the one shown (round the deck), never the shown nor the one coming
  uint32_t b[8] = {10, 10, 10, 10, 10, 10, 10, 10};
  CHECK(evictPage(b, 8, 0, 0) == 4);
  CHECK(evictPage(b, 8, 1, 1) == 5);
  CHECK(evictPage(b, 8, 0, 4) == 5);    // 4 is the page the new picture is for: the next furthest (the later on a tie)
  b[4] = 0;
  CHECK(evictPage(b, 8, 0, 0) == 5);
  uint32_t one[3] = {10, 0, 0};
  CHECK(evictPage(one, 3, 0, 1) == -1);   // only the shown one holds pictures
  uint32_t two[2] = {10, 10};
  CHECK(evictPage(two, 2, 0, 0) == 1 && evictPage(two, 2, 1, 0) == -1);
  int o[8];
  int n = prefetchOrder(0, 8, o, 8);
  CHECK(n == 7 && o[0] == 1 && o[1] == 7 && o[2] == 2 && o[3] == 6 && o[4] == 3 && o[5] == 5 && o[6] == 4);
  n = prefetchOrder(2, 3, o, 8);
  CHECK(n == 2 && o[0] == 0 && o[1] == 1);
  CHECK(prefetchOrder(0, 1, o, 8) == 0 && prefetchOrder(5, 3, o, 8) == 0);
}

static size_t g_live = 0;
static void* tAlloc(size_t n) { g_live++; return calloc(1, n); }
static void tFree(void* p) { if (p) g_live--; free(p); }

static void putPic(deckimg::Store& s, int page, int tile, const char* id, uint32_t img, int w, int h, const char* sha,
                   int* st) {
  std::vector<uint8_t> raw((size_t)w * h * 2, 0x11);
  const char* err = "";
  bool done = false;
  *st = s.put(page, tile, id, img, w, h, 0, h, deckimg::F_RAW, raw.data(), raw.size(), &err, &done, sha);
}

static void testStore() {
  {
    // the SHA kept with the picture and listed; a bad one not kept
    deckimg::Store s(&tAlloc, &tFree, 1u << 20);
    int st;
    putPic(s, 0, 0, "a", 1, 10, 10, "00ff00ff", &st);
    CHECK(st == 0);
    putPic(s, 0, 1, "b", 2, 10, 10, "NOT-HEX", &st);
    CHECK(st == 0);
    std::vector<std::string> held;
    s.held([&](const deckimg::Held& h) { held.push_back(std::to_string(h.page) + "/" + std::to_string(h.tile) + "/" + h.sha); });
    CHECK(held.size() == 1 && held[0] == "0/0/00ff00ff");
    s.clear(0, 0);
    held.clear();
    s.held([&](const deckimg::Held& h) { held.push_back(h.sha); });
    CHECK(held.empty());
  }
  CHECK(g_live == 0);
  {
    // no room: refused without spill; with spill the far page's pictures (on the card) leave PSRAM, the near stay
    const int W = 100, H = 100;   // 20 000 bytes each
    deckimg::Store s(&tAlloc, &tFree, 3 * 20000);
    int st;
    putPic(s, 0, 0, "p0", 1, W, H, "aa000001", &st);
    putPic(s, 1, 0, "p1", 2, W, H, "aa000002", &st);
    putPic(s, 4, 0, "p4", 3, W, H, "aa000004", &st);
    CHECK(st == 0 && s.count() == 3);
    putPic(s, 2, 0, "p2", 4, W, H, "aa000005", &st);
    CHECK(st == 507);   // no spill: as before
    s.spill(true);
    s.shown(0);
    putPic(s, 2, 0, "p2", 4, W, H, "aa000005", &st);
    CHECK(st == 507);   // spill on, but nothing is on the card yet: nothing may go
    s.onCard(4, 0, 3);
    s.onCard(1, 0, 2);
    s.onCard(4, 0, 99);   // another picture's number: ignored
    putPic(s, 2, 0, "p2", 4, W, H, "aa000005", &st);
    CHECK(st == 0);
    int miss[12];
    CHECK(s.missing(4, miss, 12) == 1 && miss[0] == 0);   // page 4 (the furthest from 0) went to the card
    CHECK(s.missing(1, miss, 12) == 0 && s.spilledCount() == 1);
    CHECK(s.image(4, 0, "p4") == nullptr && s.image(1, 0, "p1") != nullptr && s.image(2, 0, "p2") != nullptr);
    std::vector<int> held;
    s.held([&](const deckimg::Held& h) { held.push_back(h.page); });
    CHECK(held.size() == 4);   // the spilled one is still the gateway's (on the card): listed for ZIGMon
    // page 4 shown: its picture back from the card (adopt), another page leaving for it
    s.shown(4);
    s.onCard(2, 0, 4);
    uint16_t* px = (uint16_t*)tAlloc((size_t)W * H * 2);
    CHECK(s.adopt(4, 0, "p4", 3, W, H, "aa000004", px));
    CHECK(s.image(4, 0, "p4") != nullptr && s.spilledCount() == 1 && s.missing(1, miss, 12) == 1);   // page 1: the furthest on the card
    // adopt refused: the place has a newer picture from ZIGMon, a bad size
    uint16_t* px2 = (uint16_t*)tAlloc((size_t)W * H * 2);
    CHECK(!s.adopt(1, 0, "p1", 1, W, H, "aa000002", px2));
    uint16_t* px3 = (uint16_t*)tAlloc(4);
    CHECK(!s.adopt(5, 0, "p5", 1, 400, 1, "", px3));
    CHECK(s.bytes() <= 3 * 20000);
  }
  CHECK(g_live == 0);
  {
    // a picture adopted at boot into an empty store, then ZIGMon's newer one for the place wins
    deckimg::Store s(&tAlloc, &tFree, 1u << 20);
    uint16_t* px = (uint16_t*)tAlloc(8);
    CHECK(s.adopt(0, 3, "t", 7, 2, 2, "abcdef01", px) && s.image(0, 3, "t") != nullptr && s.image(0, 3, "u") == nullptr);
    int st;
    putPic(s, 0, 3, "t", 8, 2, 2, "abcdef02", &st);
    CHECK(st == 0 && s.image(0, 3, "t")->img == 8);
    std::string sha;
    s.held([&](const deckimg::Held& h) { sha = h.sha; });
    CHECK(sha == "abcdef02");
  }
  CHECK(g_live == 0);
}

static void testMotion() {
  Motion m;
  // at rest, flat (1 g down z), a little noise: never
  bool any = false;
  for (int i = 0; i < 200; i++) any |= m.feed((i % 3) * 8 - 8, (i % 5) * 6 - 12, 1000 + (i % 7) * 5);
  CHECK(!any && m.settled());
  // a single knock on the desk (one sample): not a shake
  CHECK(!m.feed(0, 0, 1600));
  for (int i = 0; i < 5; i++) CHECK(!m.feed(0, 0, 1000));
  // a shake: two big samples in a row
  CHECK(!m.feed(600, -300, 1200));
  CHECK(m.feed(-700, 400, 800));
  CHECK(!m.settled());   // starts over after a motion
  // picked up and turned 22 degrees, held (no jolt: under 400 mg off the baseline): three samples
  Motion t;
  for (int i = 0; i < 10; i++) t.feed(0, 0, 1000);
  CHECK(!t.feed(0, 375, 927) && !t.feed(0, 375, 927));
  CHECK(t.feed(0, 375, 927));
  // turned 40 degrees at once: a jolt as well - the second sample
  Motion t2;
  for (int i = 0; i < 10; i++) t2.feed(0, 0, 1000);
  CHECK(!t2.feed(0, 643, 766) && t2.feed(0, 643, 766));
  // a slow tilt of 10 degrees: not a pick-up
  Motion s;
  for (int i = 0; i < 10; i++) s.feed(0, 0, 1000);
  any = false;
  for (int i = 0; i < 30; i++) any |= s.feed(0, 174, 985);
  CHECK(!any);
  // turned upside down: the dot product below zero
  Motion u;
  for (int i = 0; i < 10; i++) u.feed(0, 0, 1000);
  CHECK(!u.feed(0, 0, -1000) && u.feed(0, 0, -1000));   // also a jolt: the second sample decides
  // no reading (0, 0, 0) or nonsense: counted as bad, never a motion
  Motion z;
  any = false;
  for (int i = 0; i < 60; i++) any |= z.feed(0, 0, 0);
  CHECK(!any && z.badRun() == 60 && !z.settled());
  z.feed(0, 0, 1000);
  CHECK(z.badRun() == 0);
  CHECK(!z.feed(9000, 9000, 9000) && z.badRun() == 1);
  // the chips
  CHECK(imuFrom(0x19, -1) == IMU_MPU6886 && imuFrom(0x00, 0x24) == IMU_BMI270 && imuFrom(-1, -1) == IMU_NONE &&
        imuFrom(0x71, 0x00) == IMU_NONE);
  const uint8_t mpu[6] = {0x10, 0x00, 0xF0, 0x00, 0x00, 0x00};   // +1 g x, -1 g y at 4096 LSB/g, big-endian
  int32_t x, y, zz;
  imuAccel(IMU_MPU6886, mpu, &x, &y, &zz);
  CHECK(x == 1000 && y == -1000 && zz == 0);
  const uint8_t bmi[6] = {0x00, 0x20, 0x00, 0xE0, 0x00, 0x10};   // little-endian at 8192 LSB/g
  imuAccel(IMU_BMI270, bmi, &x, &y, &zz);
  CHECK(x == 1000 && y == -1000 && zz == 500);
  CHECK(!strcmp(imuName(IMU_MPU6886), "MPU6886") && !strcmp(imuName(IMU_NONE), "none"));
}

// (sdcard 1.1.0) the System page's file manager: any path, made canonical; what is refused
static void testFmPaths() {
  printf("the file manager's paths\n");
  char o[FM_PATH];
  CHECK(fmClean("/", o, sizeof o) && !strcmp(o, "/") && fmIsRoot(o));
  CHECK(fmClean("", o, sizeof o) && !strcmp(o, "/"));
  CHECK(!fmClean("/", o, sizeof o, false) && !o[0]);
  CHECK(fmClean("a//b/", o, sizeof o) && !strcmp(o, "/a/b"));
  CHECK(fmClean("sd:/Music/Holiday 2026 (best).mp3", o, sizeof o) && !strcmp(o, "/Music/Holiday 2026 (best).mp3"));
  CHECK(fmClean("/photos/\xc5\xbelut\xc3\xbd k\xc5\xaf\xc5\x88.jpg", o, sizeof o));   // UTF-8 names kept
  CHECK(fmClean("/.hidden/x", o, sizeof o) && !strcmp(o, "/.hidden/x"));             // a dot first is a name
  for (const char* bad : {"/..", "/a/../b", "../x", "/a/./b", "/a/b.", "/a/b ", "/a\\b", "/a:b", "/a*b", "/a?b",
                          "/a\"b", "/a<b", "/a>b", "/a|b", "/a\x01" "b", "/a\x7f"}) {
    CHECK(!fmClean(bad, o, sizeof o) && !o[0]);
  }
  CHECK(!fmClean(nullptr, o, sizeof o));
  std::string longName(FM_NAME, 'x');
  CHECK(!fmClean(("/" + longName).c_str(), o, sizeof o));                              // a name of FM_NAME bytes: too long
  CHECK(fmClean(("/" + longName.substr(1)).c_str(), o, sizeof o));                     // FM_NAME - 1: fine
  std::string deep;
  while (deep.size() < FM_PATH) deep += "/abcdefghij";
  CHECK(!fmClean(deep.c_str(), o, sizeof o));                                          // the whole path too long
  char small[8];
  CHECK(!fmClean("/abcdefgh", small, sizeof small) && !small[0]);                      // not in the buffer
  CHECK(!strcmp(fmBase("/a/b/c.txt"), "c.txt") && !strcmp(fmBase("/"), ""));
  fmParent("/a/b/c.txt", o, sizeof o);
  CHECK(!strcmp(o, "/a/b"));
  fmParent("/a", o, sizeof o);
  CHECK(!strcmp(o, "/"));
  CHECK(fmJoin("/", "x.bin", o, sizeof o) && !strcmp(o, "/x.bin"));
  CHECK(fmJoin("/rec", "a.wav", o, sizeof o) && !strcmp(o, "/rec/a.wav"));
  CHECK(!fmJoin("/rec", "../a.wav", o, sizeof o) && !fmJoin("/rec", "a/b", o, sizeof o) && !fmJoin("/rec", "", o, sizeof o));
  char u[64];
  const char* q = "%2Fmusic%2FHoliday%20(best)+1.mp3";
  CHECK(fmUrlDecode(q, strlen(q), u, sizeof u) && !strcmp(u, "/music/Holiday (best) 1.mp3"));
  q = "%C5%BElut%C3%BD";
  CHECK(fmUrlDecode(q, strlen(q), u, sizeof u) && !strcmp(u, "\xc5\xbelut\xc3\xbd"));
  CHECK(!fmUrlDecode("%2", 2, u, sizeof u) && !fmUrlDecode("%zz", 3, u, sizeof u) && !fmUrlDecode("a%00b", 5, u, sizeof u));
  CHECK(!fmUrlDecode("abcdefgh", 8, u, 8) && fmUrlDecode("abcdefg", 7, u, 8));
  CHECK(fmInside("/a", "/a") && fmInside("/a", "/a/x") && !fmInside("/a", "/ab") && !fmInside("/a/x", "/a") && fmInside("/", "/q"));
  // a recording into /rec after the file manager deleted that folder: it is made again first
  char dd[64];
  CHECK(openNeedsDir("/rec/rec-1.wav", "wb", dd, sizeof dd) && !strcmp(dd, "/rec"));
  CHECK(openNeedsDir("/zigmon/deck/p1.bin.tmp", "ab", dd, sizeof dd) && !strcmp(dd, "/zigmon/deck"));
  CHECK(!openNeedsDir("/rec/rec-1.wav", "rb", dd, sizeof dd) && !dd[0]);
  CHECK(!openNeedsDir("/top.wav", "wb", dd, sizeof dd) && !dd[0]);
  // FAT ignores case: "/Music" moved to "/music/x" is a folder into itself
  CHECK(fmInside("/Music", "/music/x") && fmInside("/music", "/MUSIC") && !fmInside("/Music", "/musicx") && !fmInside("/Music", "/mus"));
}

// (sdcard 1.1.0) the card's first sector: an MBR with partitions, a FAT volume without one, a GPT, nothing
static void testMbr() {
  printf("the partitions\n");
  uint8_t s[512];
  Part p[4];
  int n = -1;
  memset(s, 0, sizeof s);
  CHECK(parseMbr(s, 1000, p, &n) == MBR_NONE && n == 0);                               // no signature
  s[510] = 0x55; s[511] = 0xAA;
  // one FAT32 partition from 8192, 31 116 288 sectors (as a 16 GB card comes)
  uint8_t* e = s + 446;
  e[0] = 0x00; e[4] = 0x0C; le32(e + 8, 8192); le32(e + 12, 31116288);
  CHECK(parseMbr(s, 31124480, p, &n) == MBR_TABLE && n == 1 && p[0].type == 0x0C && p[0].lba == 8192 && p[0].sectors == 31116288 && !p[0].boot);
  CHECK(!strcmp(partTypeName(p[0].type), "FAT32") && !strcmp(mbrKindName(MBR_TABLE), "mbr"));
  // a second, Linux, bootable
  e = s + 446 + 16;
  e[0] = 0x80; e[4] = 0x83; le32(e + 8, 31124480 - 100000); le32(e + 12, 100000);
  CHECK(parseMbr(s, 31124480, p, &n) == MBR_TABLE && n == 2 && p[1].boot && !strcmp(partTypeName(p[1].type), "Linux"));
  // a broken status byte: not a partition table
  s[446 + 32] = 0x12;
  CHECK(parseMbr(s, 31124480, p, &n) == MBR_TABLE && n == 2);                          // the two before it
  s[446] = 0x33;
  CHECK(parseMbr(s, 31124480, p, &n) == MBR_NONE);
  // GPT: the protective entry
  memset(s, 0, 510);
  e = s + 446; e[4] = 0xEE; le32(e + 8, 1); le32(e + 12, 0xFFFFFFFF);
  CHECK(parseMbr(s, 1000, p, &n) == MBR_GPT && n == 1 && !strcmp(partTypeName(0xEE), "GPT"));
  // a FAT32 volume at sector 0 (no partition table: "superfloppy")
  memset(s, 0, 510);
  s[0] = 0xEB; memcpy(s + 82, "FAT32   ", 8); le32(s + 32, 7744512);
  CHECK(parseMbr(s, 7744512, p, &n) == MBR_SUPERFLOPPY && n == 1 && p[0].lba == 0 && p[0].sectors == 7744512 && p[0].type == 0x0C);
  // exFAT at sector 0: none (it is not FAT)
  memset(s, 0, 510);
  s[0] = 0xEB; memcpy(s + 3, "EXFAT   ", 8);
  CHECK(parseMbr(s, 1000, p, &n) == MBR_NONE && n == 0);
  CHECK(!strcmp(partTypeName(0x07), "exFAT / NTFS") && !strcmp(partTypeName(0x42), "other"));
}

// (sdcard 1.1.0) the format's progress: the FAT's size as f_mkfs reckons it, the phases, the percentage
static void testFmtProgress() {
  printf("the format's progress\n");
  CHECK(mkfsCluster(31116288) == 64 && mkfsCluster(4000000) == 32 && mkfsCluster(0x20000) == 2 && mkfsCluster(100000) == 1);
  // 16 GB: 31 116 288 / 64 = 486 192 clusters, 4 bytes each -> 3799 sectors
  CHECK(mkfsFatSectors(31116288) == (486192u * 4 + 8 + 511) / 512 && mkfsFatSectors(31116288) == 3799);
  FmtProgress f;
  CHECK(!f.running() && f.pct() == 0 && !strcmp(fmtPhaseName(f.phase), "idle"));
  f.begin(1000);
  CHECK(f.running() && f.phase == FP_UNMOUNT && f.pct() == 2 && f.elapsed(1500) == 500);
  f.to(FP_START);
  CHECK(f.pct() == 5);
  f.card(31116288);
  CHECK(f.phase == FP_FAT && f.fat == 3799 && f.root == 64 && f.pct() == 6);
  f.wrote(2);
  f.wrote(1900);
  CHECK(f.phase == FP_FAT && f.pct() > 45 && f.pct() < 50);
  int last = f.pct();
  for (int i = 0; i < 30; i++) {
    f.wrote(64);
    CHECK(f.pct() >= last);   // never backwards
    last = f.pct();
  }
  CHECK(f.phase == FP_ROOT && f.pct() == 93);
  f.wrote(64);
  CHECK(f.phase == FP_ROOT);
  f.to(FP_REMOUNT);
  CHECK(f.pct() == 97 && !strcmp(fmtPhaseWords(f.phase), "Mounting the new file system"));
  f.end(true, 4000);
  CHECK(!f.running() && f.pct() == 100 && f.elapsed(9000) == 3000 && !strcmp(fmtPhaseName(f.phase), "done"));
  f.begin(10);
  f.end(false, 20);
  CHECK(f.phase == FP_FAILED && !f.running() && !strcmp(fmtPhaseName(f.phase), "failed"));
}

int main() {
  testFmPaths();
  testMbr();
  testFmtProgress();
  testWav();
  testMp3();
  testNames();
  testRecording();
  testCache();
  testStore();
  testMotion();
  printf("sd_logic: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
