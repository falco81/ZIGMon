// The Bluetooth proxy's protocol (bleproxy_api) on a host TCP port, with a made-up radio: test/esp32_bleproxy.py drives
// it with aioesphomeapi - the library Home Assistant's ESPHome integration uses - so the wire format is checked
// against the real client. Every address and value here is made up.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../ZigmonGateway/bleproxy_api.h"

using namespace gw::bleproxy;

static const uint64_t DEV = 0xDC0000ABCDEFull;   // the made-up lock

struct Fake : Backend {
  Server* s = nullptr;
  bool scanning = false, notifying = false;
  int scans = 0;
  void scan(bool on, bool active) override {
    scanning = on;
    scans++;
    if (on) {
      const uint8_t mac[6] = {0xDC, 0x00, 0x00, 0xAB, 0xCD, 0xEF};
      const uint8_t ad[] = {0x02, 0x01, 0x06, 0x05, 0x09, 'L', 'O', 'C', 'K'};
      s->advert(mac, 1, -61, ad, sizeof ad);
      const uint8_t mac2[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
      const uint8_t ad2[] = {0x02, 0x01, 0x06};
      s->advert(mac2, 0, -90, ad2, sizeof ad2);
      s->flushAdverts();
      fprintf(stderr, "fake: scan %s\n", active ? "active" : "passive");
    }
  }
  void connect(uint64_t addr, int t) override {
    fprintf(stderr, "fake: connect %llx type %d\n", (unsigned long long)addr, t);
    s->onConnected(addr, addr == DEV, 247, addr == DEV ? 0 : 133);
  }
  void disconnect(uint64_t addr) override { s->onDisconnected(addr, 0x16); }
  void services(uint64_t addr) override {
    uint8_t u[16];
    s->servicesBegin(addr);
    uuid16(0x1910, u); s->service(u, 1);
    uuid16(0x2B10, u); s->characteristic(u, 2, 0x10);   // notify
    uuid16(0x2902, u); s->descriptor(u, 4);              // its CCCD
    uuid16(0x2B11, u); s->characteristic(u, 5, 0x0C);   // write, write without response
    const uint8_t custom[16] = {0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x10, 0x01, 0x80, 0x01, 0x00, 0x80, 0x5F, 0x9B, 0x07, 0xD0};
    uuid16(0xFD50, u); s->service(u, 10);
    s->characteristic(custom, 11, 0x0C);
    s->servicesDone(addr);
  }
  void read(uint64_t addr, uint16_t h, bool) override {
    if (h == 2 || h == 4) { const uint8_t v[] = {'h', 'i'}; s->onRead(addr, h, v, sizeof v); }
    else s->onError(addr, h, 0x0A);
  }
  void write(uint64_t addr, uint16_t h, bool desc, bool resp, const uint8_t* d, size_t n) override {
    fprintf(stderr, "fake: write %u %s %zu bytes%s\n", h, desc ? "descriptor" : "characteristic", n, resp ? " (response)" : "");
    if (resp || desc) s->onWritten(addr, h);
    if (!desc && h == 5 && notifying) {      // the lock answers on its notify characteristic
      uint8_t echo[64];
      size_t k = n > 60 ? 60 : n;
      echo[0] = 0xA5;
      memcpy(echo + 1, d, k);
      s->onNotifyData(addr, 2, echo, k + 1);
    }
  }
  void notify(uint64_t addr, uint16_t h, bool on) override {
    notifying = on;
    s->onNotifySet(addr, h);
  }
  void clientGone() override {}
};

int main(int argc, char** argv) {
  int port = argc > 1 ? atoi(argv[1]) : 16053;
  const char* pw = argc > 2 ? argv[2] : "";
  int ls = socket(AF_INET, SOCK_STREAM, 0);
  int one = 1;
  setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(ls, (sockaddr*)&a, sizeof a) || listen(ls, 1)) { perror("bind"); return 1; }
  printf("listening %d\n", port);
  fflush(stdout);
  for (int round = 0; round < 8; round++) {
    int c = accept(ls, nullptr, nullptr);
    if (c < 0) return 1;
    Fake fk;
    Info info = {"zigmon-gw-test", "ZIGMon gateway (test)", "AA:BB:CC:00:11:22", "AA:BB:CC:00:11:23",
                 "ZIGMon Gateway (host test)", "1.6.0", pw, 1};
    Server srv(&fk, info);
    fk.s = &srv;
    for (;;) {
      if (srv.out().size()) {
        ssize_t k = send(c, srv.out().data(), srv.out().size(), MSG_NOSIGNAL);
        if (k > 0) srv.out().drop((size_t)k);
      }
      if (srv.closing() && !srv.out().size()) break;
      pollfd p = {c, POLLIN, 0};
      if (poll(&p, 1, 200) <= 0) continue;
      uint8_t b[1024];
      ssize_t k = recv(c, b, sizeof b, 0);
      if (k <= 0) break;
      if (!srv.feed(b, (size_t)k)) {
        if (srv.out().size()) send(c, srv.out().data(), srv.out().size(), MSG_NOSIGNAL);
        break;
      }
    }
    close(c);
    fprintf(stderr, "fake: client gone\n");
  }
  return 0;
}
