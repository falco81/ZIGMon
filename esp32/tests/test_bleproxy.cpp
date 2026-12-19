// The Bluetooth proxy's protocol (bleproxy_api): the framing, the login, what is refused - without a client library.
// The wire against Home Assistant's own client: test/esp32_bleproxy.py (aioesphomeapi). Every value here is made up.
#include <stdio.h>
#include <string.h>

#include <vector>

#include "../ZigmonGateway/bleproxy_api.h"

using namespace gw::bleproxy;

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

struct Nop : Backend {
  int connects = 0, scans = 0, gone = 0;
  void scan(bool, bool) override { scans++; }
  void connect(uint64_t, int) override { connects++; }
  void disconnect(uint64_t) override {}
  void services(uint64_t) override {}
  void read(uint64_t, uint16_t, bool) override {}
  void write(uint64_t, uint16_t, bool, bool, const uint8_t*, size_t) override {}
  void notify(uint64_t, uint16_t, bool) override {}
  void clientGone() override { gone++; }
};

static std::vector<uint8_t> frame(uint32_t type, const std::vector<uint8_t>& body) {
  Buf b;
  Pb p(&b);
  b.byte(0);
  p.varint(body.size());
  p.varint(type);
  b.put(body.data(), body.size());
  return std::vector<uint8_t>(b.data(), b.data() + b.size());
}

// the frames in out(): their types
static std::vector<uint32_t> types(Server& s) {
  std::vector<uint32_t> t;
  const uint8_t* d = s.out().data();
  size_t n = s.out().size(), pos = 0;
  while (pos < n && d[pos] == 0) {
    pos++;
    Field f;
    uint64_t len = 0, ty = 0;
    size_t q = 0;
    // varints by hand
    int sh = 0;
    while (pos + q < n) { uint8_t b = d[pos + q++]; len |= (uint64_t)(b & 0x7F) << sh; sh += 7; if (!(b & 0x80)) break; }
    pos += q; q = 0; sh = 0;
    while (pos + q < n) { uint8_t b = d[pos + q++]; ty |= (uint64_t)(b & 0x7F) << sh; sh += 7; if (!(b & 0x80)) break; }
    pos += q + len;
    t.push_back((uint32_t)ty);
    (void)f;
  }
  s.out().clear();
  return t;
}

static Info info(const char* pw) {
  return Info{"zigmon-gw-test", "Test", "AA:BB:CC:00:11:22", "AA:BB:CC:00:11:24", "Test", "1.6.0", pw, 2};
}

int main() {
  {  // hello first; a frame cut anywhere arrives whole
    Nop be;
    Server s(&be, info(""));
    auto hello = frame(M_HELLO_REQ, {});
    auto ping = frame(M_PING_REQ, {});
    std::vector<uint8_t> all = hello;
    all.insert(all.end(), ping.begin(), ping.end());
    for (size_t i = 0; i < all.size(); i++) CHECK(s.feed(&all[i], 1));
    auto t = types(s);
    CHECK(t.size() == 2 && t[0] == M_HELLO_RESP && t[1] == M_PING_RESP);
    CHECK(s.authed());
  }
  {  // nothing before hello
    Nop be;
    Server s(&be, info(""));
    auto f = frame(M_BT_SUBSCRIBE_ADV, {});
    CHECK(!s.feed(f.data(), f.size()) && s.closing() && be.scans == 0);
  }
  {  // the encrypted framing (0x01) is not spoken; an oversized frame closes
    Nop be;
    Server s(&be, info(""));
    uint8_t enc[] = {0x01, 0x00, 0x05};
    CHECK(!s.feed(enc, sizeof enc));
    Server s2(&be, info(""));
    uint8_t big[] = {0x00, 0xFF, 0xFF, 0x03, 0x01};
    CHECK(!s2.feed(big, sizeof big));
  }
  {  // a password: nothing but hello / device info / ping before it; a wrong one closes
    Nop be;
    Server s(&be, info("secret-pw"));
    auto h = frame(M_HELLO_REQ, {});
    CHECK(s.feed(h.data(), h.size()) && !s.authed());
    types(s);
    auto sub = frame(M_BT_SUBSCRIBE_ADV, {});
    CHECK(!s.feed(sub.data(), sub.size()) && be.scans == 0);
    Server s2(&be, info("secret-pw"));
    CHECK(s2.feed(h.data(), h.size()));
    std::vector<uint8_t> bad = {0x0A, 0x03, 'b', 'a', 'd'};
    auto a = frame(M_AUTH_REQ, bad);
    CHECK(!s2.feed(a.data(), a.size()));
    Server s3(&be, info("secret-pw"));
    CHECK(s3.feed(h.data(), h.size()));
    std::vector<uint8_t> good = {0x0A, 0x09, 's', 'e', 'c', 'r', 'e', 't', '-', 'p', 'w'};
    auto g = frame(M_AUTH_REQ, good);
    CHECK(s3.feed(g.data(), g.size()) && s3.authed());
    CHECK(s3.feed(sub.data(), sub.size()) && be.scans == 1);
  }
  {  // connections: at most the slots; a third is refused at once, without asking the radio
    Nop be;
    Server s(&be, info(""));
    auto h = frame(M_HELLO_REQ, {});
    s.feed(h.data(), h.size());
    for (uint8_t i = 1; i <= 3; i++) {
      std::vector<uint8_t> req = {0x08, i, 0x10, REQ_CONNECT_V3_NO_CACHE};
      auto f = frame(M_BT_DEVICE_REQ, req);
      CHECK(s.feed(f.data(), f.size()));
    }
    CHECK(be.connects == 2 && s.used() == 2);
    s.onConnected(1, false, 0, 133);
    CHECK(s.used() == 1);
    s.onDisconnected(2, 0x13);
    CHECK(s.used() == 0);
    // GATT for an address that is not connected: an error, the radio not asked
    std::vector<uint8_t> rd = {0x08, 0x05, 0x10, 0x02};
    auto r = frame(M_BT_READ, rd);
    types(s);
    CHECK(s.feed(r.data(), r.size()));
    auto t = types(s);
    CHECK(t.size() == 1 && t[0] == M_BT_ERROR);
  }
  {  // advertisements only while subscribed; batched at 16
    Nop be;
    Server s(&be, info(""));
    const uint8_t mac[6] = {1, 2, 3, 4, 5, 6}, d[3] = {2, 1, 6};
    s.advert(mac, 0, -50, d, 3);
    CHECK(s.pendingAdverts() == 0);
    auto h = frame(M_HELLO_REQ, {});
    auto sub = frame(M_BT_SUBSCRIBE_ADV, {});
    s.feed(h.data(), h.size());
    s.feed(sub.data(), sub.size());
    types(s);
    for (int i = 0; i < 17; i++) s.advert(mac, 0, -50, d, 3);
    CHECK(s.pendingAdverts() == 1);
    auto t = types(s);
    CHECK(t.size() == 1 && t[0] == M_BT_RAW_ADVS);
  }
  CHECK(macToAddr((const uint8_t[]){0xDC, 0x23, 0x53, 0x16, 0x5E, 0xAF}) == 0xDC2353165EAFull);
  printf("\nBluetooth proxy: %d checks passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
