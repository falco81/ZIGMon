// (1.15.5) Native tests of a deck tile's picture from ZIGMon (deck_image.h, PROTOCOL.md 25.4): the rows in pieces,
// raw and packed, kept per tile and shown only whole and only for its tile; pieces out of order, too many rows, a
// broken packing and no room refused; the blit centred and cut in the tile's place.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "../ZigmonGateway/deck_image.h"

using namespace gw;
using namespace gw::deckimg;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

static size_t g_live = 0;
static void* tAlloc(size_t n) {
  g_live++;
  return calloc(1, n);
}
static void tFree(void* p) {
  if (p) g_live--;
  free(p);
}

static std::vector<uint8_t> le(const std::vector<uint16_t>& px) {
  std::vector<uint8_t> o;
  for (uint16_t v : px) { o.push_back((uint8_t)(v & 0xFF)); o.push_back((uint8_t)(v >> 8)); }
  return o;
}

static std::vector<uint16_t> picture(int w, int h, uint16_t seed) {
  std::vector<uint16_t> px((size_t)w * h);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) px[(size_t)y * w + x] = (uint16_t)(x < w / 2 ? seed : seed + y);   // runs and changes
  return px;
}

static void testFormats() {
  printf("the formats\n");
  CHECK(fmtOf("rgb565le") == F_RAW && fmtOf("") == F_RAW && fmtOf(nullptr) == F_RAW);
  CHECK(fmtOf("rgb565le-rle") == F_RLE && fmtOf("png") == F_BAD);
  std::vector<uint16_t> px = {1, 1, 1, 2, 3, 4, 4, 0xFFFF, 0x1234};
  for (int i = 0; i < 300; i++) px.push_back(7);   // a run longer than one packet
  for (int i = 0; i < 300; i++) px.push_back((uint16_t)i);   // literals longer than one packet
  uint8_t buf[4096];
  size_t n = rleEncode(px.data(), px.size(), buf, sizeof buf);
  CHECK(n > 0 && n < px.size() * 2);
  std::vector<uint16_t> back(px.size());
  CHECK(rleDecode(buf, n, back.data(), back.size()) && back == px);
  // one pixel too few or too many: refused
  CHECK(!rleDecode(buf, n, back.data(), back.size() + 1));
  CHECK(!rleDecode(buf, n, back.data(), back.size() - 1));
  CHECK(!rleDecode(buf, n - 1, back.data(), back.size()));   // cut short
  uint8_t bad[] = {0x05, 0x01};                              // six literals promised, one byte given
  CHECK(!rleDecode(bad, sizeof bad, back.data(), 6));
  CHECK(rleEncode(px.data(), px.size(), buf, 4) == 0);       // no room: nothing
  std::vector<uint8_t> raw = le({0xF800, 0x07E0, 0x001F});
  uint16_t three[3];
  CHECK(rawDecode(raw.data(), raw.size(), three, 3) && three[0] == 0xF800 && three[1] == 0x07E0 && three[2] == 0x001F);
  CHECK(!rawDecode(raw.data(), raw.size() - 1, three, 3) && !rawDecode(raw.data(), raw.size(), three, 2));
}

static void testStore() {
  printf("the pictures, kept per tile\n");
  {
    Store st(tAlloc, tFree, 1 << 20);
    const char* err = "";
    bool done = false;
    const int W = 98, H = 101;
    std::vector<uint16_t> px = picture(W, H, 0x1111);
    CHECK(st.image(0, 0, "Lampa") == nullptr && st.count() == 0);
    // three pieces: raw, packed, raw - the picture is the tile's only with the last row
    std::vector<uint16_t> a(px.begin(), px.begin() + 40 * W), b(px.begin() + 40 * W, px.begin() + 80 * W), c(px.begin() + 80 * W, px.end());
    std::vector<uint8_t> ra = le(a), rc = le(c);
    std::vector<uint8_t> pb(b.size() * 3);
    size_t nb = rleEncode(b.data(), b.size(), pb.data(), pb.size());
    CHECK(st.put(0, 2, "Lampa", 7, W, H, 0, 40, F_RAW, ra.data(), ra.size(), &err, &done) == 0 && !done);
    CHECK(st.image(0, 2, "Lampa") == nullptr);
    CHECK(st.put(0, 2, "Lampa", 7, W, H, 40, 40, F_RLE, pb.data(), nb, &err, &done) == 0 && !done);
    CHECK(st.put(0, 2, "Lampa", 7, W, H, 80, 21, F_RAW, rc.data(), rc.size(), &err, &done) == 0 && done);
    const Image* im = st.image(0, 2, "Lampa");
    CHECK(im && im->w == W && im->h == H && im->img == 7 && memcmp(im->px, px.data(), px.size() * 2) == 0);
    CHECK(st.count() == 1 && st.bytes() == (size_t)W * H * 2);
    // another tile's id at that place: not shown (the layout moved it); another place: nothing
    CHECK(st.image(0, 2, "Garage") == nullptr && st.image(0, 3, "Lampa") == nullptr && st.image(1, 2, "Lampa") == nullptr);
    // a new picture coming: the old one stays shown until the new one is whole
    std::vector<uint16_t> px2 = picture(W, H, 0x2222);
    std::vector<uint8_t> r2 = le(std::vector<uint16_t>(px2.begin(), px2.begin() + 50 * W));
    CHECK(st.put(0, 2, "Lampa", 8, W, H, 0, 50, F_RAW, r2.data(), r2.size(), &err, &done) == 0 && !done);
    CHECK(st.image(0, 2, "Lampa") && st.image(0, 2, "Lampa")->img == 7);
    // out of order: another picture's piece, a gap, another size - 409, and the coming one is untouched
    std::vector<uint8_t> r3 = le(std::vector<uint16_t>(px2.begin() + 50 * W, px2.end()));
    CHECK(st.put(0, 2, "Lampa", 9, W, H, 50, 51, F_RAW, r3.data(), r3.size(), &err, &done) == 409);
    CHECK(st.put(0, 2, "Lampa", 8, W, H, 60, 41, F_RAW, r3.data(), (size_t)41 * W * 2, &err, &done) == 409);
    CHECK(st.put(0, 2, "Lampa", 8, W + 1, H, 50, 51, F_RAW, r3.data(), r3.size(), &err, &done) == 409);
    CHECK(st.put(0, 2, "Lampa", 8, W, H, 50, 51, F_RAW, r3.data(), r3.size(), &err, &done) == 0 && done);
    CHECK(st.image(0, 2, "Lampa")->img == 8 && memcmp(st.image(0, 2, "Lampa")->px, px2.data(), px2.size() * 2) == 0);
    CHECK(st.count() == 1 && st.bytes() == (size_t)W * H * 2);   // the old one freed
    // wrong pieces: 400, nothing kept of them
    CHECK(st.put(0, 3, "Lampa", 1, W, H, 0, 10, F_RAW, r3.data(), 10, &err, &done) == 400);    // not 10 rows of data
    CHECK(st.put(0, 3, "Lampa", 1, W, H, 0, H + 1, F_RAW, r3.data(), 10, &err, &done) == 400);  // more rows than h
    CHECK(st.put(0, 3, "Lampa", 1, 0, H, 0, 1, F_RAW, r3.data(), 10, &err, &done) == 400);
    CHECK(st.put(0, 3, "Lampa", 1, 400, H, 0, 1, F_RAW, r3.data(), 10, &err, &done) == 400);
    CHECK(st.put(8, 0, "Lampa", 1, W, H, 0, 1, F_RAW, r3.data(), 10, &err, &done) == 400);
    CHECK(st.put(0, 12, "Lampa", 1, W, H, 0, 1, F_RAW, r3.data(), 10, &err, &done) == 400);
    CHECK(st.put(0, 3, "bad id!", 1, W, H, 0, 1, F_RAW, r3.data(), (size_t)W * 2, &err, &done) == 400);
    CHECK(st.put(0, 3, "Lampa", 1, W, H, 0, 1, F_BAD, r3.data(), (size_t)W * 2, &err, &done) == 400);
    CHECK(st.count() == 1 && st.bytes() == (size_t)W * H * 2);
    // cleared: drawn the own way again
    st.clear(0, 2);
    CHECK(st.image(0, 2, "Lampa") == nullptr && st.count() == 0 && st.bytes() == 0);
  }
  CHECK(g_live == 0);   // everything freed with the store
  {
    // the budget: a picture that does not fit is refused (507), the others stay
    Store st(tAlloc, tFree, 100 * 100 * 2 + 10);
    const char* err = "";
    bool done = false;
    std::vector<uint8_t> row = le(std::vector<uint16_t>(100 * 100, 0x1234));
    CHECK(st.put(0, 0, "a", 1, 100, 100, 0, 100, F_RAW, row.data(), row.size(), &err, &done) == 0 && done);
    CHECK(st.put(0, 1, "b", 1, 100, 100, 0, 100, F_RAW, row.data(), row.size(), &err, &done) == 507);
    CHECK(st.image(0, 0, "a") != nullptr && st.image(0, 1, "b") == nullptr);
    st.clearAll();
    CHECK(st.count() == 0 && st.put(0, 1, "b", 1, 100, 100, 0, 100, F_RAW, row.data(), row.size(), &err, &done) == 0);
  }
  CHECK(g_live == 0);
}

static void testBlit() {
  printf("the blit\n");
  Store st(tAlloc, tFree, 1 << 20);
  const char* err = "";
  bool done = false;
  // a 4 x 4 picture into an 8 x 6 tile at (10, 20): centred, nothing outside the tile
  std::vector<uint16_t> px(16);
  for (int i = 0; i < 16; i++) px[i] = (uint16_t)(i + 1);
  std::vector<uint8_t> raw = le(px);
  CHECK(st.put(1, 4, "x", 1, 4, 4, 0, 4, F_RAW, raw.data(), raw.size(), &err, &done) == 0 && done);
  static uint16_t screen[40][40];
  memset(screen, 0, sizeof screen);
  int n = 0;
  blit(*st.image(1, 4, "x"), 10, 20, 8, 6, [&](int x, int y, uint16_t v) { screen[y][x] = v; n++; });
  CHECK(n == 16);
  CHECK(screen[21][12] == 1 && screen[21][15] == 4 && screen[24][12] == 13 && screen[24][15] == 16);
  CHECK(screen[20][12] == 0 && screen[21][11] == 0 && screen[25][12] == 0 && screen[21][16] == 0);
  // larger than the tile: cut to it, centred
  memset(screen, 0, sizeof screen);
  n = 0;
  blit(*st.image(1, 4, "x"), 5, 5, 2, 2, [&](int x, int y, uint16_t v) {
    CHECK(x >= 5 && x < 7 && y >= 5 && y < 7);
    screen[y][x] = v;
    n++;
  });
  CHECK(n == 4 && screen[5][5] == 6 && screen[6][6] == 11);
}

int main() {
  testFormats();
  testStore();
  testBlit();
  printf("deck pictures: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
