// (Pi, 1.15.5) A deck tile's picture from ZIGMon (ZigmonGateway/deck_image.h, PROTOCOL.md 25.4) on the Pirate Audio
// display's canvas (src/pi_gfx.cpp), as the HAT's deck page draws it: the picture blitted centred in the tile's place
// (a 3 x 2 page's tile is 70 x 85), every pixel as ZIGMon sent it, nothing outside the tile touched; the cursor's ring
// drawn over it changes only its edge.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "deck_image.h"
#include "linux_gfx.h"

uint64_t gwLinuxMemAvailable() { return 0; }
const char* gwLinuxKernel() { return "test"; }
void gwLinuxMac(uint8_t mac[6]) { for (int i = 0; i < 6; i++) mac[i] = (uint8_t)i; }
void gwLinuxRestart() { abort(); }

using namespace gw;
static int bad = 0, checked = 0;
static void ok(bool c, const char* what) {
  checked++;
  if (!c) { bad++; printf("FAIL  %s\n", what); }
}
static gfx::Canvas cv;

int main() {
  deckimg::Store st(malloc, free, 1 << 20);
  const int W = 70, H = 85;   // a 3 x 2 page on the HAT: (224 - 12) / 3, (176 - 6) / 2
  std::vector<uint16_t> px((size_t)W * H);
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) px[(size_t)y * W + x] = (uint16_t)(0x0841 * ((x + y) % 31) + (y < 35 ? 0xF800 : 0));
  // sent as ZIGMon sends it: packed pieces of rows
  const char* err = "";
  bool done = false;
  for (int y = 0; y < H; y += 30) {
    int n = H - y < 30 ? H - y : 30;
    std::vector<uint8_t> pk((size_t)n * W * 3);
    size_t len = deckimg::rleEncode(px.data() + (size_t)y * W, (size_t)n * W, pk.data(), pk.size());
    ok(st.put(0, 1, "zb:0x01:light", 3, W, H, y, n, deckimg::F_RLE, pk.data(), len, &err, &done) == 0, "a piece taken");
  }
  ok(done, "the last piece completes it");
  cv.fill(gfx::BG);
  const int x0 = 8 + 1 * (W + 6), y0 = 32;   // the second tile of the first row
  const deckimg::Image* im = st.image(0, 1, "zb:0x01:light");
  ok(im != nullptr, "the tile's picture is there");
  if (im) deckimg::blit(*im, x0, y0, W, H, [](int x, int y, uint16_t v) { cv.px[y * gfx::W + x] = v; });
  int same = 0, outside = 0;
  for (int y = 0; y < gfx::H; y++)
    for (int x = 0; x < gfx::W; x++) {
      bool in = x >= x0 && x < x0 + W && y >= y0 && y < y0 + H;
      if (in) same += cv.px[y * gfx::W + x] == px[(size_t)(y - y0) * W + (x - x0)];
      else outside += cv.px[y * gfx::W + x] != gfx::BG;
    }
  ok(same == W * H, "every pixel as ZIGMon sent it");
  ok(outside == 0, "nothing outside the tile touched");
  // the cursor's ring over it: the middle of the picture stays
  cv.roundLine(x0 - 1, y0 - 1, W + 2, H + 2, 12, gfx::INFO);
  cv.roundLine(x0 - 2, y0 - 2, W + 4, H + 4, 13, gfx::INFO);
  int mid = 0;
  for (int y = y0 + 6; y < y0 + H - 6; y++)
    for (int x = x0 + 6; x < x0 + W - 6; x++) mid += cv.px[y * gfx::W + x] == px[(size_t)(y - y0) * W + (x - x0)];
  ok(mid == (W - 12) * (H - 12), "the highlight only on the edge");
  printf("deck picture on the Pirate canvas: %d checks, %d failed\n", checked, bad);
  return bad ? 1 : 0;
}
