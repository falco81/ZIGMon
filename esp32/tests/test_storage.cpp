// Native unit tests of the flash partitions' portable parts (firmware 1.1.1, core_partlogic.h):
// type and subtype names, the kinds, the app image's size from its headers (made-up images and,
// when run.sh passes one, the released esp32/dist/ image), an app slot's state, the flash mode,
// percentages. Run with esp32/tests/run.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include <algorithm>

#include "../ZigmonGateway/core_partlogic.h"
#include "../ZigmonGateway/core_saf.h"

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
  m.b.resize(0x600000, 0xFF);                            // in its 6 MB slot (partitions.csv: app0/app1 0x600000)
  CHECK(fileSize > 100000);
  CHECK(imageSize(memRead, &m, 0x600000) == fileSize);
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

// ---- (1.3.0) the bootloader's flash header, the marker, downloads, the core dump's words, store-and-forward ----

static void testFlashHeader() {
  printf("the flash as the bootloader set it up\n");
  const uint8_t qio80[4] = {0xE9, 0x03, 0x00, 0x4F}, dio80[4] = {0xE9, 0x03, 0x02, 0x4F}, dio40_8m[4] = {0xE9, 0x02, 0x02, 0x30};
  FlashHeader f = flashHeader(qio80);
  CHECK(f.ok && f.mode == 0 && f.speedHz == 80000000u && f.sizeBytes == 16u * 1024 * 1024);
  CHECK_STR(flashModeName(f.mode), "QIO");
  f = flashHeader(dio80);
  CHECK(f.ok && f.mode == 2 && f.speedHz == 80000000u);
  CHECK_STR(flashModeName(f.mode), "DIO");
  f = flashHeader(dio40_8m);
  CHECK(f.ok && f.speedHz == 40000000u && f.sizeBytes == 8u * 1024 * 1024);
  const uint8_t bad1[4] = {0xE8, 0x03, 0x02, 0x4F}, bad2[4] = {0xE9, 0x03, 0x07, 0x4F}, bad3[4] = {0xE9, 0x03, 0x02, 0x45};
  CHECK(!flashHeader(bad1).ok && !flashHeader(bad2).ok && !flashHeader(bad3).ok);
}

static bool readVec(void* ctx, uint32_t off, void* buf, size_t n) {
  std::vector<uint8_t>* v = (std::vector<uint8_t>*)ctx;
  if (off + n > v->size()) return false;
  memcpy(buf, v->data() + off, n);
  return true;
}

static void testMarker() {
  printf("our firmware or another one in a slot (the ZGWFW1 marker)\n");
  std::vector<uint8_t> img(5000, 0xAA);
  CHECK(!hasMarker(readVec, &img, (uint32_t)img.size()));
  // across the 1 KB reads' boundary, at the very end, at the start
  for (size_t at : {(size_t)1021, (size_t)1024, (size_t)0, (size_t)4993}) {
    std::vector<uint8_t> x(img);
    memcpy(x.data() + at, "ZGWFW1|", 7);
    CHECK(hasMarker(readVec, &x, (uint32_t)x.size()));
  }
  std::vector<uint8_t> y(img);
  memcpy(y.data() + 3000, "ZGWFW1", 6);   // no '|': not the marker
  CHECK(!hasMarker(readVec, &y, (uint32_t)y.size()));
  // a marker past the image's length is not looked at
  std::vector<uint8_t> z(img);
  memcpy(z.data() + 4000, "ZGWFW1|", 7);
  CHECK(!hasMarker(readVec, &z, 3000));
}

static void testDownloadNames() {
  printf("download file names, the stream with the NVS zeroed\n");
  char b[64];
  imageFileName(true, "1.3.0", "slzb-06mg26u", "app0", b, sizeof b);
  CHECK_STR(b, "ZigmonGateway-1.3.0-slzb-06mg26u-app0.bin");
  imageFileName(false, "vb01dda1", "slzb-06mg26u", "app1", b, sizeof b);
  CHECK_STR(b, "other-firmware-app1.bin");
  imageFileName(true, "", "", "app0", b, sizeof b);
  CHECK_STR(b, "ZigmonGateway-unknown-generic-app0.bin");
  partFileName("zigmon-gw-d4e5f6", "nvs", b, sizeof b);
  CHECK_STR(b, "zigmon-gw-d4e5f6-nvs.bin");
  partFileName("a b/c", "x", b, sizeof b);
  CHECK_STR(b, "a-b-c-x.bin");
  flashFileName("zigmon-gw-d4e5f6", 1795900000u, false, b, sizeof b);   // 2026-11-28
  CHECK_STR(b, "zigmon-gw-d4e5f6-flash-20261128.bin");
  flashFileName("zigmon-gw-d4e5f6", 1795900000u, true, b, sizeof b);
  CHECK_STR(b, "zigmon-gw-d4e5f6-flash-20261128-nonvs.bin");
  flashFileName("gw", 0, false, b, sizeof b);
  CHECK_STR(b, "gw-flash.bin");
  flashFileName("gw", 951782400u, false, b, sizeof b);   // 2000-02-29
  CHECK_STR(b, "gw-flash-20000229.bin");
  // the whole flash in 4 KB pieces, NVS (0x9000, 0x5000) zeros: nothing missed, nothing twice
  Range nvs[1] = {{0x9000, 0x5000}};
  Streamer s(0x20000, 4096, nvs, 1);
  uint32_t off, len, at = 0, zeros = 0;
  bool z, ok = true;
  int steps = 0;
  while (s.next(&off, &len, &z)) {
    ok = ok && off == at && len > 0 && len <= 4096;
    bool inNvs = off >= 0x9000 && off < 0xE000;
    ok = ok && z == inNvs && (!z || off + len <= 0xE000);
    if (z) zeros += len;
    at += len;
    steps++;
  }
  CHECK(ok && at == 0x20000 && zeros == 0x5000 && s.sent() == 0x20000);
  // a zero range that starts inside a piece cuts it there
  Range odd[1] = {{0x1800, 0x100}};
  Streamer t(0x3000, 0x2000, odd, 1);
  CHECK(t.next(&off, &len, &z) && off == 0 && len == 0x1800 && !z);
  CHECK(t.next(&off, &len, &z) && off == 0x1800 && len == 0x100 && z);
  CHECK(t.next(&off, &len, &z) && off == 0x1900 && !z);
  Streamer u(0, 4096, nullptr, 0);
  CHECK(!u.next(&off, &len, &z));
}

static void testCoredumpWords() {
  printf("a core dump's summary in words\n");
  CHECK_STR(excCauseName(28), "LoadProhibited");
  CHECK_STR(excCauseName(29), "StoreProhibited");
  CHECK_STR(excCauseName(0), "IllegalInstruction");
  CHECK_STR(excCauseName(6), "IntegerDivideByZero");
  CHECK_STR(excCauseName(99), "");
  const uint32_t pcs[3] = {0x42001234, 0x4037ABCD, 0x42005678};
  char b[96];
  backtraceText(pcs, 3, false, b, sizeof b);
  CHECK_STR(b, "0x42001234 0x4037abcd 0x42005678");
  backtraceText(pcs, 2, true, b, sizeof b);
  CHECK_STR(b, "0x42001234 0x4037abcd |<-CORRUPTED");
  char tiny[14];
  backtraceText(pcs, 3, false, tiny, sizeof tiny);
  CHECK(strlen(tiny) < sizeof tiny);
  backtraceText(pcs, 0, false, b, sizeof b);
  CHECK_STR(b, "");
}

// The queue's file in memory.
class MemBackend : public gw::saf::Backend {
 public:
  std::string d;
  bool failAppend = false;
  size_t size() override { return d.size(); }
  size_t read(size_t off, char* buf, size_t n) override {
    if (off >= d.size()) return 0;
    size_t k = std::min(n, d.size() - off);
    memcpy(buf, d.data() + off, k);
    return k;
  }
  bool append(const char* data, size_t n) override {
    if (failAppend) return false;
    d.append(data, n);
    return true;
  }
  bool keepFrom(size_t off) override {
    d = off >= d.size() ? std::string() : d.substr(off);
    return true;
  }
  void clear() override { d.clear(); }
};

struct Got {
  std::vector<uint32_t> rids;
  std::vector<std::string> json;
};
static void gotOne(uint32_t rid, const char* json, void* ctx) {
  Got* g = (Got*)ctx;
  g->rids.push_back(rid);
  g->json.push_back(json);
}

static void testStoreForward() {
  printf("store-and-forward: the queue's order, acknowledgement, restart, a full file\n");
  using gw::saf::Queue;
  MemBackend m;
  Queue q;
  q.open(&m, 4096);
  CHECK(q.count() == 0 && q.lastRid() == 0);
  char ev[96];
  for (int i = 1; i <= 10; i++) {
    snprintf(ev, sizeof ev, "{\"seq\":%d,\"entity\":\"blesense.hall\",\"what\":\"state\",\"at\":%d}", i, 1795900000 + i);
    CHECK(q.push(ev) == (uint32_t)i);
  }
  CHECK(q.count() == 10 && q.firstRid() == 1 && q.lastRid() == 10);
  Got g;
  bool more = false;
  CHECK(q.read(0, 4, gotOne, &g, &more) == 4 && more);
  CHECK(g.rids == std::vector<uint32_t>({1, 2, 3, 4}) && g.json[0].find("\"seq\":1,") != std::string::npos);
  g = Got();
  CHECK(q.read(4, 100, gotOne, &g, &more) == 6 && !more && g.rids.front() == 5 && g.rids.back() == 10);
  // in order, oldest first, each once
  bool inOrder = true;
  for (size_t i = 1; i < g.rids.size(); i++) inOrder = inOrder && g.rids[i] == g.rids[i - 1] + 1;
  CHECK(inOrder);
  q.ack(4);
  CHECK(q.count() == 6 && q.firstRid() == 5);
  g = Got();
  CHECK(q.read(0, 100, gotOne, &g, &more) == 6 && g.rids.front() == 5);
  // a restart: the rid goes on from the file's last line
  Queue q2;
  q2.open(&m, 4096);
  CHECK(q2.count() == 6 && q2.firstRid() == 5 && q2.lastRid() == 10);
  CHECK(q2.push("{\"seq\":1,\"what\":\"state\"}") == 11);
  q2.ack(11);
  CHECK(q2.count() == 0 && m.d.empty());
  CHECK(q2.push("{\"seq\":2,\"what\":\"state\"}") == 12);   // never a rid again
  // not JSON, a newline, too long: refused
  CHECK(q2.push("not json") == 0 && q2.push("{\"a\":\"b\n\"}") == 0 && q2.push("") == 0);
  std::string big = "{\"x\":\"" + std::string(Queue::MAX_LINE, 'y') + "\"}";
  CHECK(q2.push(big.c_str()) == 0);
  // a torn last line (power lost mid-write) is skipped; what came before stays
  m.d += "13\t{\"seq\":3,\"wh";
  Queue q3;
  q3.open(&m, 4096);
  CHECK(q3.count() == 1 && q3.lastRid() == 12);
  // full: the oldest quarter goes, the newest stays
  MemBackend f;
  Queue qf;
  qf.open(&f, 2000);
  uint32_t last = 0;
  for (int i = 0; i < 200; i++) {
    snprintf(ev, sizeof ev, "{\"seq\":%d,\"what\":\"state\",\"entity\":\"x\"}", i);
    uint32_t r = qf.push(ev);
    if (r) last = r;
  }
  CHECK(last == 200 && qf.lastRid() == 200 && qf.dropped() > 0 && f.d.size() <= 2000);
  g = Got();
  qf.read(0, 1000, gotOne, &g, &more);
  CHECK(!g.rids.empty() && g.rids.back() == 200 && g.rids.size() == qf.count());
  // what is kept for a replay
  CHECK(gw::saf::keep("state") && gw::saf::keep("result") && gw::saf::keep("press") && gw::saf::keep("ir_received") &&
        gw::saf::keep("lr_received") && !gw::saf::keep("busy") && !gw::saf::keep("added") && !gw::saf::keep("removed") &&
        !gw::saf::keep("fw_request") && !gw::saf::keep(nullptr));
  uint32_t rid;
  const char* j;
  size_t jl;
  CHECK(gw::saf::parseLine("7\t{}", 4, &rid, &j, &jl) && rid == 7 && jl == 2);
  CHECK(!gw::saf::parseLine("x\t{}", 4, &rid, &j, &jl) && !gw::saf::parseLine("0\t{}", 4, &rid, &j, &jl) &&
        !gw::saf::parseLine("7 {}", 4, &rid, &j, &jl) && !gw::saf::parseLine("7\t{", 3, &rid, &j, &jl));
}

int main(int argc, char** argv) {
  testNames();
  testImageSize();
  testAppState();
  testPercent();
  testFlashHeader();
  testMarker();
  testDownloadNames();
  testCoredumpWords();
  testStoreForward();
  for (int k = 1; k < argc; k++) testReleasedImage(argv[k]);
  printf("\nstorage: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
