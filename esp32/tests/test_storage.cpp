// Native unit tests of the flash partitions' portable parts (firmware 1.1.1, core_partlogic.h):
// type and subtype names, the kinds, the app image's size from its headers (made-up images and,
// when run.sh passes one, the released esp32/dist/ image), an app slot's state, the flash mode,
// percentages. Run with esp32/tests/run.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/core_partlogic.h"

using namespace gw::part;

static int g_fail = 0, g_pass = 0;

#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

#define CHECK_STR(a, b)                                                                   \
  do {                                                                                    \
    std::string _a = (a), _b = (b);                                                       \
    if (_a == _b) g_pass++;                                                               \
    else { g_fail++; printf("  FAIL %s:%d: %s\n    got  %s\n    want %s\n", __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); } \
  } while (0)

static std::string sub(uint8_t t, uint8_t s) { char b[12]; subtypeName(t, s, b, sizeof b); return b; }
static std::string typ(uint8_t t) { char b[8]; typeName(t, b, sizeof b); return b; }

static void testNames() {
  CHECK_STR(typ(0x00), "app");
  CHECK_STR(typ(0x01), "data");
  CHECK_STR(typ(0x40), "0x40");
  CHECK_STR(sub(0x00, 0x00), "factory");
  CHECK_STR(sub(0x00, 0x10), "ota_0");
  CHECK_STR(sub(0x00, 0x11), "ota_1");
  CHECK_STR(sub(0x00, 0x1f), "ota_15");
  CHECK_STR(sub(0x00, 0x20), "test");
  CHECK_STR(sub(0x00, 0x30), "0x30");
  CHECK_STR(sub(0x01, 0x00), "ota");
  CHECK_STR(sub(0x01, 0x01), "phy");
  CHECK_STR(sub(0x01, 0x02), "nvs");
  CHECK_STR(sub(0x01, 0x03), "coredump");
  CHECK_STR(sub(0x01, 0x04), "nvs_keys");
  CHECK_STR(sub(0x01, 0x81), "fat");
  CHECK_STR(sub(0x01, 0x82), "spiffs");
  CHECK_STR(sub(0x01, 0x83), "littlefs");
  CHECK_STR(sub(0x01, 0x99), "0x99");
  CHECK_STR(sub(0x40, 0x02), "0x02");     // a custom type: no data names
  char tiny[3];
  subtypeName(0x00, 0x10, tiny, sizeof tiny);
  CHECK_STR(tiny, "ot");                   // cut, NUL-terminated
  CHECK(kind(0x00, 0x10) == Kind::App && kind(0x00, 0x00) == Kind::App);
  CHECK(kind(0x01, 0x02) == Kind::Nvs && kind(0x01, 0x00) == Kind::OtaData && kind(0x01, 0x03) == Kind::Coredump);
  CHECK(kind(0x01, 0x81) == Kind::Fs && kind(0x01, 0x82) == Kind::Fs && kind(0x01, 0x83) == Kind::Fs);
  CHECK(kind(0x01, 0x01) == Kind::Phy && kind(0x01, 0x04) == Kind::NvsKeys && kind(0x01, 0x06) == Kind::Other);
  CHECK(kind(0x40, 0x02) == Kind::Other);
  CHECK_STR(kindName(Kind::OtaData), "otadata");
  CHECK_STR(kindName(Kind::Fs), "fs");
  CHECK_STR(fsName(0x81), "FAT");
  CHECK_STR(fsName(0x82), "SPIFFS");
  CHECK_STR(fsName(0x83), "LittleFS");
  CHECK(fsName(0x02) == nullptr);
  CHECK_STR(flashModeName(0), "QIO");
  CHECK_STR(flashModeName(2), "DIO");
  CHECK_STR(flashModeName(5), "SLOW_READ");
  CHECK_STR(flashModeName(0xff), "");
}

// ---- app images -------------------------------------------------------------------------------------

struct Mem {
  std::vector<uint8_t> b;
  int reads = 0;
  bool fail = false;
};
static bool memRead(void* ctx, uint32_t off, void* buf, size_t n) {
  Mem* m = static_cast<Mem*>(ctx);
  m->reads++;
  if (m->fail || off + n > m->b.size()) return false;
  memcpy(buf, m->b.data() + off, n);
  return true;
}
static void put32(std::vector<uint8_t>& v, uint32_t x) {
  for (int k = 0; k < 4; k++) v.push_back((uint8_t)(x >> (8 * k)));
}
// An image as esptool writes it: the header, the segments, 0-15 padding bytes and the checksum so
// the length is a multiple of 16, then the SHA-256 when hashed. The partition is `slot` bytes (0xFF).
static Mem image(const std::vector<uint32_t>& segs, bool hashed, size_t slot) {
  std::vector<uint8_t> v = {0xE9, (uint8_t)segs.size(), 0x02, 0x4f};
  put32(v, 0x40375000);                                  // entry
  v.insert(v.end(), {0xee, 0, 0, 0, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});  // wp, drv, chip id 9 ...
  v.push_back(hashed ? 1 : 0);                           // byte 23: hash_appended
  for (uint32_t len : segs) {
    put32(v, 0x3c000020);
    put32(v, len);
    for (uint32_t k = 0; k < len; k++) v.push_back((uint8_t)(k * 7));
  }
  while ((v.size() + 1) % 16) v.push_back(0);
  v.push_back(0xEF);                                     // the checksum
  if (hashed) for (int k = 0; k < 32; k++) v.push_back((uint8_t)k);
  Mem m;
  m.b = v;
  if (slot > v.size()) m.b.resize(slot, 0xFF);
  return m;
}

static void testImageSize() {
  // 24 + (8+100) + (8+31) + (8+4) = 183 -> 192 with the checksum, + 32 hashed
  Mem a = image({100, 31, 4}, true, 4096);
  CHECK(imageSize(memRead, &a, 4096) == 224);
  CHECK(a.reads == 4);                                   // the header and three segment headers
  Mem b = image({100, 31, 4}, false, 4096);
  CHECK(imageSize(memRead, &b, 4096) == 192);
  Mem c = image({7}, false, 4096);                       // 24 + 15 = 39 -> 48
  CHECK(imageSize(memRead, &c, 4096) == 48);
  Mem d = image({8}, false, 4096);                       // 24 + 16 = 40 -> 48
  CHECK(imageSize(memRead, &d, 4096) == 48);
  Mem e = image({23}, false, 4096);                      // 24 + 31 = 55 -> 64 (55 + 1 = 56 -> 64)
  CHECK(imageSize(memRead, &e, 4096) == 64);
  Mem f = image({24}, false, 4096);                      // 24 + 32 = 56 -> 64
  CHECK(imageSize(memRead, &f, 4096) == 64);
  Mem g2 = image({39}, false, 4096);                     // 24 + 47 = 71, + 1 = 72 -> 80
  CHECK(imageSize(memRead, &g2, 4096) == 80);
  Mem g3 = image({40}, false, 4096);                     // 24 + 48 = 72, + 1 = 73 -> 80
  CHECK(imageSize(memRead, &g3, 4096) == 80);
  Mem g4 = image({16}, false, 4096);                     // 24 + 24 = 48, + 1 = 49 -> 64
  CHECK(imageSize(memRead, &g4, 4096) == 64);
  // an image that fills its slot exactly
  Mem full = image({100, 31, 4}, true, 0);
  CHECK(imageSize(memRead, &full, (uint32_t)full.b.size()) == full.b.size());
  CHECK(imageSize(memRead, &full, (uint32_t)full.b.size() - 1) == 0);     // the hash past the slot

  // no image: erased flash, another magic, no segments, 17 segments, a segment past the slot
  Mem erased;
  erased.b.assign(4096, 0xFF);
  CHECK(imageSize(memRead, &erased, 4096) == 0);
  Mem z = image({100}, false, 4096);
  z.b[0] = 0xE8;
  CHECK(imageSize(memRead, &z, 4096) == 0);
  z.b[0] = 0xE9;
  z.b[1] = 0;
  CHECK(imageSize(memRead, &z, 4096) == 0);
  z.b[1] = 17;
  CHECK(imageSize(memRead, &z, 4096) == 0);
  Mem big = image({100}, false, 4096);
  big.b[28] = 0x00; big.b[29] = 0x10; big.b[30] = 0; big.b[31] = 0;   // the segment says 4096 bytes
  CHECK(imageSize(memRead, &big, 4096) == 0);
  Mem huge = image({100}, false, 4096);
  huge.b[28] = huge.b[29] = huge.b[30] = huge.b[31] = 0xFF;            // no 32-bit wrap
  CHECK(imageSize(memRead, &huge, 4096) == 0);
  Mem bad = image({100}, false, 4096);
  bad.fail = true;
  CHECK(imageSize(memRead, &bad, 4096) == 0);
  CHECK(imageSize(nullptr, &bad, 4096) == 0);
  CHECK(imageSize(memRead, &a, 10) == 0);                // a slot smaller than the header
}

// The released image (esp32/dist/ZigmonGateway-<ver>-esp32s3.bin): its size from its headers is
// the file's size, as the System page shows it for the slot it is flashed into.
static void testReleasedImage(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) { printf("  (no released image at %s: skipped)\n", path); return; }
  Mem m;
  int c;
  while ((c = fgetc(f)) != EOF) m.b.push_back((uint8_t)c);
  fclose(f);
  const size_t fileSize = m.b.size();
  m.b.resize(0x300000, 0xFF);                            // in its 3 MB slot (app3M_fat9M_16MB)
  CHECK(fileSize > 100000);
  CHECK(imageSize(memRead, &m, 0x300000) == fileSize);
  printf("  released image %zu bytes: size from its headers OK (%d reads)\n", fileSize, m.reads);
}

static void testAppState() {
  CHECK_STR(appState(false, false, false, false, -1), "empty");
  CHECK_STR(appState(true, true, false, true, -1), "valid");          // running, no OTA data state
  CHECK_STR(appState(true, true, false, true, 2), "valid");
  CHECK_STR(appState(true, true, true, true, -1), "pending_verify");  // the NVS-flag rollback's trial
  CHECK_STR(appState(true, true, false, true, 1), "pending_verify");  // the bootloader's
  CHECK_STR(appState(true, false, false, true, -1), "valid");         // the other slot, recorded valid
  CHECK_STR(appState(true, false, false, false, -1), "invalid");      // ... recorded as failed
  CHECK_STR(appState(true, false, false, true, 3), "invalid");        // ESP_OTA_IMG_INVALID
  CHECK_STR(appState(true, false, false, true, 4), "invalid");        // ESP_OTA_IMG_ABORTED
  CHECK_STR(appState(true, false, false, true, 0), "new");            // written, not booted yet
  CHECK_STR(appState(true, true, false, true, 0), "valid");           // running it: not "new"
}

static void testPercent() {
  CHECK(percent(0, 0) == 0);
  CHECK(percent(5, 0) == 0);
  CHECK(percent(0, 100) == 0);
  CHECK(percent(1, 3) == 33);
  CHECK(percent(2, 3) == 67);
  CHECK(percent(1997472, 3145728) == 63);
  CHECK(percent(3, 3) == 100);
  CHECK(percent(7, 3) == 100);
  CHECK(percent(0xFFFFFFFFull, 0x1FFFFFFFEull) == 50);   // no overflow
}

int main(int argc, char** argv) {
  testNames();
  testImageSize();
  testAppState();
  testPercent();
  for (int k = 1; k < argc; k++) testReleasedImage(argv[k]);
  printf("\nstorage: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
