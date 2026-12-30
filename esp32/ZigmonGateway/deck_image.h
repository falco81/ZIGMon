// ZIGMon ESP32 Gateway - (1.15.5, PROTOCOL.md 25.4) a deck tile's picture from ZIGMon: the Stream Deck plugin's key,
// drawn by ZIGMon for this tile at its size, sent as RGB565 rows (POST /zigmon/v1/m/deck/image) and kept here per
// tile, then blitted in the tile's place by the Core2's screen and the Pirate Audio HAT's (the highlight drawn on
// top). A tile without a picture - none sent yet, a ZIGMon too old to send one, one ZIGMon cleared - is drawn the
// gateway's own way, as before. Portable: no hardware, no Arduino; unit-tested in esp32/tests/test_deckimg.cpp.
//
// The rows come in pieces (a body is at most 8 KB on an ESP32): {page, tile, id, img, w, h, y, rows, fmt, data}. The
// piece at y = 0 starts the picture "img" (a number ZIGMon counts up), the others add rows to it in order; the last
// row makes it the tile's picture, at once and whole - the screen never shows half of one. fmt "rgb565le": 2 bytes a
// pixel, low byte first; "rgb565le-rle": the same pixels PackBits-packed per piece - a byte c, then c < 128: c + 1
// pixels as they are, c >= 128: c - 126 times the one pixel after it (2..129).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "core2_logic.h"
#include "sd_logic.h"

namespace gw {
namespace deckimg {

constexpr int MAX_SIDE = 320;   // larger than any tile of a 320 x 240 or a 240 x 240 screen

enum Fmt : uint8_t { F_RAW = 0, F_RLE = 1, F_BAD = 255 };
inline Fmt fmtOf(const char* s) {
  if (!s || !*s || !strcmp(s, "rgb565le")) return F_RAW;
  if (!strcmp(s, "rgb565le-rle")) return F_RLE;
  return F_BAD;
}

// `n` bytes of little-endian RGB565 into exactly `px` pixels; false when they are not exactly that many.
inline bool rawDecode(const uint8_t* in, size_t n, uint16_t* out, size_t px) {
  if (n != px * 2) return false;
  for (size_t i = 0; i < px; i++) out[i] = (uint16_t)(in[2 * i] | (in[2 * i + 1] << 8));
  return true;
}

// PackBits of 16-bit pixels into exactly `px` pixels; false on anything short, long or broken.
inline bool rleDecode(const uint8_t* in, size_t n, uint16_t* out, size_t px) {
  size_t i = 0, o = 0;
  while (i < n) {
    uint8_t c = in[i++];
    if (c < 128) {
      size_t k = (size_t)c + 1;
      if (o + k > px || i + 2 * k > n) return false;
      for (size_t j = 0; j < k; j++, i += 2) out[o++] = (uint16_t)(in[i] | (in[i + 1] << 8));
    } else {
      size_t k = (size_t)c - 126;
      if (o + k > px || i + 2 > n) return false;
      uint16_t v = (uint16_t)(in[i] | (in[i + 1] << 8));
      i += 2;
      for (size_t j = 0; j < k; j++) out[o++] = v;
    }
  }
  return o == px;
}

// The packer ZIGMon uses (zigmon.py esp_deck_rle), here for the tests: the bytes written, 0 when `cap` is too small.
inline size_t rleEncode(const uint16_t* px, size_t n, uint8_t* out, size_t cap) {
  size_t i = 0, o = 0;
  while (i < n) {
    size_t run = 1;
    while (i + run < n && run < 129 && px[i + run] == px[i]) run++;
    if (run >= 2) {
      if (o + 3 > cap) return 0;
      out[o++] = (uint8_t)(run + 126);
      out[o++] = (uint8_t)(px[i] & 0xFF);
      out[o++] = (uint8_t)(px[i] >> 8);
      i += run;
      continue;
    }
    size_t lit = 1;   // up to the next run of two, at most 128
    while (i + lit < n && lit < 128 && !(i + lit + 1 < n && px[i + lit] == px[i + lit + 1])) lit++;
    if (o + 1 + 2 * lit > cap) return 0;
    out[o++] = (uint8_t)(lit - 1);
    for (size_t j = 0; j < lit; j++) {
      out[o++] = (uint8_t)(px[i + j] & 0xFF);
      out[o++] = (uint8_t)(px[i + j] >> 8);
    }
    i += lit;
  }
  return o;
}

struct Image {
  uint16_t* px = nullptr;
  uint16_t w = 0, h = 0;
  uint32_t img = 0;   // ZIGMon's number of this picture
};

// (deck 1.4.0) A picture as the deck status lists it: ZIGMon's SHA of the key, so after a restart it does not send
// again what the card brought back.
struct Held {
  int page, tile;
  const char* id;
  const char* sha;
  uint16_t w, h;
};

typedef void* (*AllocFn)(size_t);
typedef void (*FreeFn)(void*);

// Every tile's picture: the one shown and the one coming. Not thread-safe: the deck module holds its lock round it.
class Store {
 public:
  Store(AllocFn a, FreeFn f, size_t budget) : alloc_(a), free_(f), budget_(budget) {}
  ~Store() { clearAll(); }
  Store(const Store&) = delete;
  Store& operator=(const Store&) = delete;

  // One piece of ZIGMon's rows. 0 when taken (*done: it was the last, the picture is the tile's now), else an HTTP
  // status with *err in words: 400 a piece that is wrong, 409 out of order (start again at y = 0), 507 no room.
  // (deck 1.4.0) sha: ZIGMon's SHA-256 of the key (hex, may be empty), kept with the picture. With spill() on (a card
  // holds the pictures already written there), a picture that finds no room makes it: the pictures of the page
  // furthest from the one shown leave PSRAM (they stay on the card, loaded again by adopt()).
  int put(int page, int tile, const char* id, uint32_t img, int w, int h, int y, int rows, Fmt fmt, const uint8_t* data,
          size_t len, const char** err, bool* done, const char* sha = nullptr) {
    *done = false;
    if (page < 0 || page >= core2::DECK_MAX_PAGES || tile < 0 || tile >= core2::DECK_MAX_TILES) return fail(err, "page, tile: out of the deck", 400);
    if (w < 1 || h < 1 || w > MAX_SIDE || h > MAX_SIDE) return fail(err, "w, h: 1-320", 400);
    if (y < 0 || rows < 1 || y + rows > h) return fail(err, "y, rows: inside h", 400);
    if (fmt == F_BAD) return fail(err, "fmt: rgb565le or rgb565le-rle", 400);
    if (!core2::validTileId(id)) return fail(err, "id: a tile's id", 400);
    Slot& s = slots_[page][tile];
    if (y == 0) {
      drop(s.next);
      size_t need = (size_t)w * (size_t)h * 2;
      if (!makeRoom(need, page)) return fail(err, "no room for more pictures", 507);
      s.next.px = (uint16_t*)alloc_(need);
      if (!s.next.px) return fail(err, "no memory for the picture", 507);
      s.next.w = (uint16_t)w;
      s.next.h = (uint16_t)h;
      s.next.img = img;
      s.rowsDone = 0;
      strncpy(s.id, id, sizeof s.id - 1);
      s.id[sizeof s.id - 1] = 0;
      copySha(s.nextSha, sha);
    } else if (!s.next.px || s.next.img != img || s.next.w != w || s.next.h != h || s.rowsDone != y || strcmp(s.id, id)) {
      return fail(err, "a piece out of order: start again at y 0", 409);
    }
    uint16_t* at = s.next.px + (size_t)y * (size_t)w;
    size_t px = (size_t)rows * (size_t)w;
    bool ok = fmt == F_RLE ? rleDecode(data, len, at, px) : rawDecode(data, len, at, px);
    if (!ok) {
      drop(s.next);
      return fail(err, "data: not the rows said", 400);
    }
    s.rowsDone = (uint16_t)(y + rows);
    if (s.rowsDone == h) {   // the last row: the picture is the tile's now
      drop(s.cur);
      s.cur = s.next;
      s.next = Image{};
      memcpy(s.curId, s.id, sizeof s.curId);
      memcpy(s.curSha, s.nextSha, sizeof s.curSha);
      s.onCard = false;
      s.spilled = false;
      *done = true;
    }
    return 0;
  }
  void clear(int page, int tile) {
    if (page < 0 || page >= core2::DECK_MAX_PAGES || tile < 0 || tile >= core2::DECK_MAX_TILES) return;
    Slot& s = slots_[page][tile];
    drop(s.cur);
    drop(s.next);
    s.curSha[0] = 0;
    s.curId[0] = 0;
    s.onCard = s.spilled = false;
  }
  void clearAll() {
    for (int p = 0; p < core2::DECK_MAX_PAGES; p++)
      for (int t = 0; t < core2::DECK_MAX_TILES; t++) clear(p, t);
  }
  // The picture shown for a tile, only while it is the one of the tile with this id (nullptr: none - drawn the own way).
  const Image* image(int page, int tile, const char* id) const {
    if (page < 0 || page >= core2::DECK_MAX_PAGES || tile < 0 || tile >= core2::DECK_MAX_TILES) return nullptr;
    const Slot& s = slots_[page][tile];
    if (!s.cur.px || !id || strcmp(s.curId, id)) return nullptr;
    return &s.cur;
  }
  // ---- (deck 1.4.0) the card behind PSRAM ----------------------------------------------------------------------
  void spill(bool on) { spill_ = on; }
  void shown(int page) { shown_ = page; }
  // The picture of this tile was written to the card (only while it is still the one shown: img the same).
  void onCard(int page, int tile, uint32_t img) {
    if (!in(page, tile)) return;
    Slot& s = slots_[page][tile];
    if ((s.cur.px || s.spilled) && s.cur.img == img) s.onCard = true;
  }
  // A picture read back from the card, its pixels allocated by alloc (taken over: freed here). false: no room, the
  // place taken by a newer one, or bad - then px is freed.
  bool adopt(int page, int tile, const char* id, uint32_t img, int w, int h, const char* sha, uint16_t* px) {
    if (!in(page, tile) || !px || w < 1 || h < 1 || w > MAX_SIDE || h > MAX_SIDE || !core2::validTileId(id)) {
      if (px) free_(px);
      return false;
    }
    Slot& s = slots_[page][tile];
    bool back = s.spilled && s.cur.img == img && !strcmp(s.curId, id);   // a spilled one coming back
    if ((s.cur.px || s.spilled) && !back) {   // ZIGMon sent this place one already: it wins
      free_(px);
      return false;
    }
    if (!makeRoom((size_t)w * h * 2, page)) {
      free_(px);
      return false;
    }
    s.cur.px = px;
    s.cur.w = (uint16_t)w;
    s.cur.h = (uint16_t)h;
    s.cur.img = img;
    strncpy(s.curId, id, sizeof s.curId - 1);
    s.curId[sizeof s.curId - 1] = 0;
    copySha(s.curSha, sha);
    s.onCard = true;
    s.spilled = false;
    return true;
  }
  // The tiles of a page whose pictures are on the card but not in PSRAM (spilled): their numbers into out.
  int missing(int page, int* out, int cap) const {
    if (page < 0 || page >= core2::DECK_MAX_PAGES) return 0;
    int n = 0;
    for (int t = 0; t < core2::DECK_MAX_TILES && n < cap; t++)
      if (slots_[page][t].spilled) out[n++] = t;
    return n;
  }
  uint32_t imgOf(int page, int tile) const { return in(page, tile) ? slots_[page][tile].cur.img : 0; }
  // Every picture the gateway has for a tile (in PSRAM or on the card): fn(Held) each.
  template <class Fn>
  void held(Fn fn) const {
    for (int p = 0; p < core2::DECK_MAX_PAGES; p++)
      for (int t = 0; t < core2::DECK_MAX_TILES; t++) {
        const Slot& s = slots_[p][t];
        if (!(s.cur.px || s.spilled) || !s.curSha[0]) continue;
        fn(Held{p, t, s.curId, s.curSha, s.cur.w, s.cur.h});
      }
  }
  int spilledCount() const {
    int n = 0;
    for (int p = 0; p < core2::DECK_MAX_PAGES; p++)
      for (int t = 0; t < core2::DECK_MAX_TILES; t++) n += slots_[p][t].spilled;
    return n;
  }
  size_t budget() const { return budget_; }

  size_t bytes() const {
    size_t n = 0;
    for (int p = 0; p < core2::DECK_MAX_PAGES; p++)
      for (int t = 0; t < core2::DECK_MAX_TILES; t++) {
        const Slot& s = slots_[p][t];
        n += (size_t)s.cur.w * s.cur.h * 2 * (s.cur.px != nullptr) + (size_t)s.next.w * s.next.h * 2 * (s.next.px != nullptr);
      }
    return n;
  }
  int count() const {
    int n = 0;
    for (int p = 0; p < core2::DECK_MAX_PAGES; p++)
      for (int t = 0; t < core2::DECK_MAX_TILES; t++) n += slots_[p][t].cur.px != nullptr;
    return n;
  }

 private:
  struct Slot {
    Image cur, next;
    uint16_t rowsDone = 0;
    char id[core2::DECK_ID] = {0};      // the tile the coming picture is for
    char curId[core2::DECK_ID] = {0};   // the tile the shown one is for
    char curSha[sdlogic::SHA_LEN] = {0};
    char nextSha[sdlogic::SHA_LEN] = {0};
    bool onCard = false;    // (deck 1.4.0) the shown picture is on the card too
    bool spilled = false;   // ... and only there now (its px freed to make room; cur keeps its w, h, img)
  };
  static bool in(int page, int tile) {
    return page >= 0 && page < core2::DECK_MAX_PAGES && tile >= 0 && tile < core2::DECK_MAX_TILES;
  }
  static void copySha(char* dst, const char* sha) {
    if (sha && sdlogic::validSha(sha)) {
      strncpy(dst, sha, sdlogic::SHA_LEN - 1);
      dst[sdlogic::SHA_LEN - 1] = 0;
    } else {
      dst[0] = 0;
    }
  }
  // Room for `need` more bytes: within the budget, or (spill on) by letting the pictures of far pages go to the card.
  bool makeRoom(size_t need, int forPage) {
    while (bytes() + need > budget_) {
      if (!spill_) return false;
      uint32_t per[core2::DECK_MAX_PAGES] = {0};
      for (int p = 0; p < core2::DECK_MAX_PAGES; p++)
        for (int t = 0; t < core2::DECK_MAX_TILES; t++) {
          const Slot& s = slots_[p][t];
          if (s.cur.px && s.onCard) per[p] += (uint32_t)s.cur.w * s.cur.h * 2;
        }
      int v = sdlogic::evictPage(per, core2::DECK_MAX_PAGES, shown_, forPage);
      if (v < 0) return false;
      for (int t = 0; t < core2::DECK_MAX_TILES; t++) {
        Slot& s = slots_[v][t];
        if (!s.cur.px || !s.onCard) continue;
        free_(s.cur.px);
        s.cur.px = nullptr;   // w, h, img, id and sha stay: it comes back from the card
        s.spilled = true;
      }
    }
    return true;
  }
  static int fail(const char** err, const char* why, int st) {
    *err = why;
    return st;
  }
  void drop(Image& im) {
    if (im.px) free_(im.px);
    im = Image{};
  }
  AllocFn alloc_;
  FreeFn free_;
  size_t budget_;
  bool spill_ = false;
  int shown_ = 0;
  Slot slots_[core2::DECK_MAX_PAGES][core2::DECK_MAX_TILES];
};

// Where a picture goes in a tile's (x, y, w, h): centred, cut to the tile when larger. put(x, y, rgb565) per pixel.
template <class Put>
void blit(const Image& im, int x, int y, int w, int h, Put put) {
  int ox = x + (w - (int)im.w) / 2, oy = y + (h - (int)im.h) / 2;
  for (int j = 0; j < im.h; j++) {
    int yy = oy + j;
    if (yy < y || yy >= y + h) continue;
    const uint16_t* row = im.px + (size_t)j * im.w;
    for (int i = 0; i < im.w; i++) {
      int xx = ox + i;
      if (xx < x || xx >= x + w) continue;
      put(xx, yy, row[i]);
    }
  }
}

}  // namespace deckimg
}  // namespace gw
