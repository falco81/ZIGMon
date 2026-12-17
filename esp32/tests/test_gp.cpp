// ZIGMon ESP32 Gateway - (1.5.0) native tests: Zigbee Green Power frames (gp_logic) - the GPDF read, its MIC and
// decryption (vectors made with Python's cryptography AESCCM, an implementation other than ours), the commissioning
// command and its key encrypted with ZigBeeAlliance09, the repeats and replays, the command names.
#include <stdio.h>
#include <string.h>

#include <string>

#include "../ZigmonGateway/gp_logic.h"

using namespace gw;

static int g_fail, g_pass;
#define CHECK(c)                                                         \
  do {                                                                   \
    if (c) g_pass++;                                                     \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } \
  } while (0)

// key 00 01 .. 0f, SrcID 0x01510A2B: level 3 "toggle" (counter 0x105), level 2 "8-bit vector press 0x05" (counter 0x106)
static const uint8_t F3[] = {0x01, 0x08, 0x2A, 0xFF, 0xFF, 0xFF, 0xFF, 0x8C, 0x38, 0x2B, 0x0A, 0x51, 0x01, 0x05, 0x01, 0x00, 0x00, 0x92, 0x56, 0xED, 0xCB, 0xAC};
static const uint8_t F2[] = {0x01, 0x08, 0x2A, 0xFF, 0xFF, 0xFF, 0xFF, 0x8C, 0x30, 0x2B, 0x0A, 0x51, 0x01, 0x06, 0x01, 0x00, 0x00, 0x69, 0x05, 0x1E, 0x52, 0x0F, 0xAD};
// commissioning: on/off switch, the key a0..af encrypted with the default TC-LK (the SrcID as additional data), counter 0x200
static const uint8_t COMM[] = {0x02, 0x81, 0xF3, 0xA0, 0x96, 0x4B, 0x4A, 0xD2, 0x56, 0x89, 0xDD, 0xC1, 0xDA, 0x40, 0x97, 0x8E, 0x6A, 0x6D, 0x8E, 0x5F, 0x96, 0xFC, 0xCD, 0x00, 0x02, 0x00, 0x00};

int main() {
  printf("Green Power: GPDFs read, MIC and decryption, commissioning with its key, repeats and replays, names\n");
  uint8_t key[16];
  for (int i = 0; i < 16; i++) key[i] = (uint8_t)i;
  gp::Frame f;
  CHECK(gp::parse(F3, sizeof F3, &f) && f.srcId == 0x01510A2Bu && f.secLevel == 3 && f.individualKey && f.counter == 0x105 &&
        f.cmdLen == 1 && f.macSeq == 0x2A && f.hdrLen == 10);
  uint8_t out[32];
  CHECK(gp::open(F3, f, key, out) && out[0] == 0x22);
  uint8_t wrong[16];
  memcpy(wrong, key, 16);
  wrong[0] ^= 1;
  CHECK(!gp::open(F3, f, wrong, out) && !gp::open(F3, f, nullptr, out));
  uint8_t forged[sizeof F3];
  memcpy(forged, F3, sizeof F3);
  forged[13] ^= 1;   // the counter changed: its MIC no longer fits
  gp::Frame ff;
  CHECK(gp::parse(forged, sizeof forged, &ff) && !gp::open(forged, ff, key, out));
  CHECK(gp::parse(F2, sizeof F2, &f) && f.secLevel == 2 && f.counter == 0x106 && f.cmdLen == 2);
  CHECK(gp::open(F2, f, key, out) && out[0] == 0x69 && out[1] == 0x05 && !gp::open(F2, f, wrong, out));
  char name[24];
  gp::commandName(out[0], out + 1, 1, name, sizeof name);
  CHECK(std::string(name) == "press_a0_b0");
  // a level-0 frame (a Hue Tap): no extended frame control, the SrcID, the command
  const uint8_t f0[] = {0x01, 0x08, 0x10, 0xFF, 0xFF, 0xFF, 0xFF, 0x0C, 0x78, 0x56, 0x34, 0x12, 0x10};
  CHECK(gp::parse(f0, sizeof f0, &f) && f.secLevel == 0 && f.srcId == 0x12345678u && gp::open(f0, f, nullptr, out) && out[0] == 0x10);
  gp::commandName(0x10, nullptr, 0, name, sizeof name);
  CHECK(std::string(name) == "scene_0" && gp::isPress(0x10) && !gp::isPress(0x6A) && !gp::isPress(0xE0));
  // not ours: a Zigbee NWK frame, a GPDF to the GPD, a maintenance frame, a short one, SrcID 0
  const uint8_t zig[] = {0x41, 0x88, 1, 0x62, 0x1A, 0xFF, 0xFF, 0, 0, 0x08, 0x02, 0xFC, 0xFF, 0, 0, 30, 1};
  const uint8_t toGpd[] = {0x01, 0x08, 0x10, 0xFF, 0xFF, 0xFF, 0xFF, 0x8C, 0x80, 0x78, 0x56, 0x34, 0x12, 0xF0};
  const uint8_t maint[] = {0x01, 0x08, 0x10, 0xFF, 0xFF, 0xFF, 0xFF, 0x0D, 0xE3, 0x00};
  const uint8_t zero[] = {0x01, 0x08, 0x10, 0xFF, 0xFF, 0xFF, 0xFF, 0x0C, 0, 0, 0, 0, 0x22};
  CHECK(!gp::parse(zig, sizeof zig, &f) && !gp::parse(toGpd, sizeof toGpd, &f) && !gp::parse(maint, sizeof maint, &f) &&
        !gp::parse(f0, 10, &f) && !gp::parse(zero, sizeof zero, &f));
  // commissioning: its key decrypted and confirmed, the counter
  gp::Commissioning c;
  CHECK(gp::parseCommissioning(0x01510A2Bu, COMM, sizeof COMM, &c) && c.deviceId == 0x02 && c.hasKey && c.keyEncrypted && c.keyOk &&
        c.hasCounter && c.counter == 0x200);
  bool keyRight = true;
  for (int i = 0; i < 16; i++) keyRight &= c.key[i] == 0xA0 + i;
  CHECK(keyRight);
  // the same frame for another SrcID: its MIC does not fit; the key comes out wrong and is not confirmed
  CHECK(gp::parseCommissioning(0x01510A2Cu, COMM, sizeof COMM, &c) && c.hasKey && !c.keyOk);
  const uint8_t plain[] = {0x07, 0x81, 0x20 | 0x03, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  CHECK(gp::parseCommissioning(1, plain, sizeof plain, &c) && c.hasKey && !c.keyEncrypted && c.keyOk && c.key[0] == 1 && c.key[15] == 16 &&
        !c.hasCounter && std::string(gp::deviceName(c.deviceId)) == "generic switch");
  const uint8_t noExt[] = {0x02, 0x01};
  CHECK(gp::parseCommissioning(1, noExt, 2, &c) && !c.hasKey && !gp::parseCommissioning(1, plain, 10, &c));
  // repeats and replays
  gp::Seen s = {};
  gp::Frame a;
  gp::parse(F3, sizeof F3, &a);
  CHECK(gp::fresh(&s, a, 1000) && !gp::fresh(&s, a, 1001));   // the same counter again: a repeat
  gp::Frame b = a;
  b.counter = 0x104;
  CHECK(!gp::fresh(&s, b, 5000));   // an older counter: a replay
  b.counter = 0x106;
  CHECK(gp::fresh(&s, b, 5000));
  gp::Seen z = {};
  gp::Frame l0;
  gp::parse(f0, sizeof f0, &l0);
  CHECK(gp::fresh(&z, l0, 100) && !gp::fresh(&z, l0, 900) && gp::fresh(&z, l0, 3000));   // level 0: by MAC seq and time
  l0.macSeq++;
  CHECK(gp::fresh(&z, l0, 3100));
  // keys as text
  CHECK(gp::parseKey("00:01:02:03:04:05:06:07:08:09:0a:0b:0c:0d:0e:0f", out) && out[15] == 15 && !gp::parseKey("0011", out));
  printf("\nGreen Power: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
