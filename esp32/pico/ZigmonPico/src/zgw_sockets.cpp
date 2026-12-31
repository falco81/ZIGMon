// (Pico) zgw_sockets.h: BSD sockets over lwIP's raw API.
//
// lwIP's callbacks run in arduino-pico's lwIP task; every lwIP call made here is posted to it by the core's wrappers.
// Socket state is shared through a short critical section, and never held across an lwIP call (the lwIP task may be
// waiting for it). A blocking call sleeps in small steps until its socket changes (a tick or two at most).
#include "zgw_sockets.h"

#include <FreeRTOS.h>
#include <task.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lwip/dns.h"
#include "lwip/ip4_addr.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/udp.h"
#include <functional>

void lwip_callback(std::function<void(void)> cb);   // arduino-pico's lwip_wrap.h (its Arduino.h clashes with ours here): runs cb in the lwIP task, back when done

extern "C" int _close(int fd);

namespace {

enum Kind : uint8_t { K_FREE = 0, K_TCP, K_UDP };

struct Dgram {
  pbuf* p;
  ip_addr_t from;
  uint16_t port;
};

constexpr int ACCEPTQ = 4;
constexpr size_t UDP_MOST = 65507;   // the most one IPv4 datagram carries (65535 - IP and UDP headers)
constexpr int DGRAMQ = 6;

struct Sock {
  Kind kind;
  tcp_pcb* pcb;
  udp_pcb* upcb;
  // TCP: received data not read yet (a pbuf chain) and how much of its first pbuf was read
  pbuf* rx;
  uint16_t rxOff;
  bool fin;              // the peer closed its side
  bool listening;
  bool connecting;
  bool connected;
  bool nonblock;
  bool reuse;
  int err;               // a pending error (ECONNRESET, ECONNREFUSED ...), reported once
  int acceptQ[ACCEPTQ];
  uint8_t aqLen;
  Dgram dq[DGRAMQ];
  uint8_t dqHead, dqLen;
  uint32_t rcvTimeoutMs, sndTimeoutMs;
  uint16_t boundPort;
  ip_addr_t boundIp;
  bool noDelay;
  bool keepAlive;
  uint32_t kaIdleS, kaIntvlS, kaCnt;
};

Sock g_s[ZS_MAX_SOCKETS];

inline void lockS() { taskENTER_CRITICAL(); }
inline void unlockS() { taskEXIT_CRITICAL(); }

Sock* get(int fd) {
  int i = fd - ZS_FD_BASE;
  if (i < 0 || i >= ZS_MAX_SOCKETS || g_s[i].kind == K_FREE) return nullptr;
  return &g_s[i];
}
int idx(Sock* s) { return (int)(s - g_s); }
int fdOf(Sock* s) { return ZS_FD_BASE + idx(s); }

int alloc(Kind k) {
  lockS();
  for (int i = 0; i < ZS_MAX_SOCKETS; i++) {
    if (g_s[i].kind == K_FREE) {
      memset(&g_s[i], 0, sizeof g_s[i]);
      g_s[i].kind = k;
      unlockS();
      return ZS_FD_BASE + i;
    }
  }
  unlockS();
  return -1;
}

int fail(int e) {
  errno = e;
  return -1;
}

uint32_t nowMs() { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }
void nap() { vTaskDelay(1); }

void fromSockaddr(const sockaddr* a, ip_addr_t* ip, uint16_t* port) {
  const sockaddr_in* in = (const sockaddr_in*)a;
  ip_addr_set_ip4_u32(ip, in->sin_addr.s_addr);
  *port = lwip_ntohs(in->sin_port);
}
void toSockaddr(const ip_addr_t* ip, uint16_t port, sockaddr* a, socklen_t* len) {
  if (!a || !len) return;
  sockaddr_in in;
  memset(&in, 0, sizeof in);
  in.sin_len = sizeof in;
  in.sin_family = AF_INET;
  in.sin_port = lwip_htons(port);
  in.sin_addr.s_addr = ip_addr_get_ip4_u32(ip);
  socklen_t n = *len < sizeof in ? *len : sizeof in;
  memcpy(a, &in, n);
  *len = sizeof in;
}

// ---- lwIP callbacks (the lwIP task) -------------------------------------------------------------------------------

err_t onRecv(void* arg, tcp_pcb* pcb, pbuf* p, err_t err) {
  Sock* s = (Sock*)arg;
  if (!s) {
    if (p) pbuf_free(p);
    return ERR_OK;
  }
  if (!p) {
    lockS();
    s->fin = true;
    unlockS();
    return ERR_OK;
  }
  lockS();
  if (s->rx) pbuf_cat(s->rx, p);   // pbuf_cat only links (no lwIP state): safe here
  else s->rx = p;
  unlockS();
  return ERR_OK;
}

void onErr(void* arg, err_t err) {
  Sock* s = (Sock*)arg;
  if (!s) return;
  lockS();
  s->pcb = nullptr;   // lwIP has freed it
  s->connected = false;
  s->connecting = false;
  s->err = err == ERR_RST ? ECONNRESET : err == ERR_ABRT ? ECONNABORTED : err == ERR_CLSD ? ENOTCONN : ECONNREFUSED;
  s->fin = true;
  unlockS();
}

err_t onConnected(void* arg, tcp_pcb* pcb, err_t err) {
  Sock* s = (Sock*)arg;
  if (!s) return ERR_OK;
  lockS();
  s->connecting = false;
  s->connected = err == ERR_OK;
  if (err != ERR_OK) s->err = ECONNREFUSED;
  unlockS();
  return ERR_OK;
}

void setupPcb(Sock* s, tcp_pcb* pcb) {
  tcp_arg(pcb, s);
  tcp_recv(pcb, onRecv);
  tcp_err(pcb, onErr);
}

err_t onAccept(void* arg, tcp_pcb* npcb, err_t err) {
  Sock* ls = (Sock*)arg;
  if (!ls || err != ERR_OK || !npcb) return ERR_VAL;
  lockS();
  bool full = ls->aqLen >= ACCEPTQ;
  unlockS();
  if (full) {
    tcp_abort(npcb);
    return ERR_ABRT;
  }
  int fd = alloc(K_TCP);
  if (fd < 0) {
    tcp_abort(npcb);
    return ERR_ABRT;
  }
  Sock* s = get(fd);
  s->pcb = npcb;
  s->connected = true;
  setupPcb(s, npcb);
  tcp_backlog_delayed(npcb);   // counted until accept() takes it
  lockS();
  ls->acceptQ[ls->aqLen++] = fd;
  unlockS();
  return ERR_OK;
}

void onUdp(void* arg, udp_pcb* pcb, pbuf* p, const ip_addr_t* addr, u16_t port) {
  Sock* s = (Sock*)arg;
  if (!s || !p) {
    if (p) pbuf_free(p);
    return;
  }
  lockS();
  if (s->dqLen >= DGRAMQ) {
    unlockS();
    pbuf_free(p);
    return;
  }
  Dgram& d = s->dq[(s->dqHead + s->dqLen) % DGRAMQ];
  d.p = p;
  ip_addr_copy(d.from, *addr);
  d.port = port;
  s->dqLen++;
  unlockS();
}

// ---- a socket's PCB, only ever used in the lwIP task ----------------------------------------------------------------
// A PCB belongs to lwIP: it frees one on a reset or a timeout (onErr), and one in TIME-WAIT without a word to anybody -
// after our shutdown(), when its time is up or when a new connection needs its place (there are only 5). A task that
// read s->pcb and then posted a call could so hand lwIP a freed PCB, or one that is somebody else's by now: its lists
// got tied in a knot (a panic in tcp_input(), or the lwIP task walking a ring for ever, core 0 with it). So the check
// and every call that uses the PCB run as one piece in the lwIP task.
template <class F>
void inLwip(F&& f) {
  auto* fp = &f;
  lwip_callback(std::function<void(void)>([fp] { (*fp)(); }));   // one pointer: std::function allocates nothing
}
bool inList(tcp_pcb* l, tcp_pcb* p) {
  for (; l; l = l->next)
    if (l == p) return true;
  return false;
}
// (in the lwIP task) the socket's PCB if lwIP still has it for this socket, else nullptr and the socket is told
tcp_pcb* live(Sock* s) {
  tcp_pcb* p = s->pcb;
  if (!p) return nullptr;
  if ((inList(tcp_active_pcbs, p) || inList(tcp_tw_pcbs, p) || inList(tcp_listen_pcbs.pcbs, p) || inList(tcp_bound_pcbs, p)) &&
      p->callback_arg == s)
    return p;
  lockS();
  s->pcb = nullptr;
  s->connected = false;
  s->fin = true;
  unlockS();
  return nullptr;
}

// ---- helpers ------------------------------------------------------------------------------------------------------

bool readable(Sock* s) {
  if (s->kind == K_UDP) return s->dqLen > 0;
  if (s->listening) return s->aqLen > 0;
  return s->rx != nullptr || s->fin || s->err;
}
bool writable(Sock* s) {
  if (s->kind == K_UDP) return true;
  if (s->connecting) return false;
  if (!s->connected || !s->pcb) return true;   // writing then fails at once
  return tcp_sndbuf(s->pcb) > 0;
}

// wait until cond() or the timeout (0 = forever); false on timeout
template <class F>
bool waitFor(F cond, uint32_t timeoutMs) {
  uint32_t t0 = nowMs();
  for (;;) {
    lockS();
    bool ok = cond();
    unlockS();
    if (ok) return true;
    if (timeoutMs && nowMs() - t0 >= timeoutMs) return false;
    nap();
  }
}

void freeRx(Sock* s) {
  pbuf* p = s->rx;
  s->rx = nullptr;
  if (p) pbuf_free(p);
  while (s->dqLen) {
    pbuf* d = s->dq[s->dqHead].p;
    s->dqHead = (s->dqHead + 1) % DGRAMQ;
    s->dqLen--;
    if (d) pbuf_free(d);
  }
}

}  // namespace

extern "C" {

int zs_is_socket(int s) { return get(s) != nullptr; }

int zs_open_count(void) {
  int n = 0;
  for (auto& s : g_s) n += s.kind != K_FREE;
  return n;
}

int socket(int domain, int type, int protocol) {
  if (domain != AF_INET) return fail(EAFNOSUPPORT);
  if (type == SOCK_STREAM) {
    int fd = alloc(K_TCP);
    if (fd < 0) return fail(ENFILE);
    return fd;
  }
  if (type == SOCK_DGRAM) {
    int fd = alloc(K_UDP);
    if (fd < 0) return fail(ENFILE);
    udp_pcb* u = udp_new();
    if (!u) {
      g_s[fd - ZS_FD_BASE].kind = K_FREE;
      return fail(ENOMEM);
    }
    Sock* s = get(fd);
    s->upcb = u;
    udp_recv(u, onUdp, s);
    return fd;
  }
  return fail(EPROTOTYPE);
}

int bind(int fd, const sockaddr* name, socklen_t namelen) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  if (!name || namelen < sizeof(sockaddr_in)) return fail(EINVAL);
  ip_addr_t ip;
  uint16_t port;
  fromSockaddr(name, &ip, &port);
  if (s->kind == K_UDP) {
    if (udp_bind(s->upcb, &ip, port) != ERR_OK) return fail(EADDRINUSE);
    return 0;
  }
  s->boundIp = ip;
  s->boundPort = port;
  return 0;
}

int listen(int fd, int backlog) {
  Sock* s = get(fd);
  if (!s || s->kind != K_TCP) return fail(EBADF);
  if (backlog < 1) backlog = 1;
  if (backlog > ACCEPTQ) backlog = ACCEPTQ;
  int e = 0;
  inLwip([&] {
    tcp_pcb* p = tcp_new();
    if (!p) { e = ENOMEM; return; }
    if (s->reuse) ip_set_option(p, SOF_REUSEADDR);
    if (tcp_bind(p, &s->boundIp, s->boundPort) != ERR_OK) {
      tcp_close(p);
      e = EADDRINUSE;
      return;
    }
    tcp_pcb* l = tcp_listen_with_backlog(p, (u8_t)backlog);
    if (!l) {
      tcp_close(p);
      e = ENOMEM;
      return;
    }
    tcp_arg(l, s);
    tcp_accept(l, onAccept);
    s->pcb = l;
    s->listening = true;
  });
  return e ? fail(e) : 0;
}

int accept(int fd, sockaddr* addr, socklen_t* addrlen) {
  Sock* s = get(fd);
  if (!s || !s->listening) return fail(EBADF);
  if (!waitFor([&] { return s->aqLen > 0 || s->kind == K_FREE; }, s->nonblock ? 1 : s->rcvTimeoutMs)) {
    return fail(s->nonblock ? EAGAIN : ETIMEDOUT);
  }
  lockS();
  if (s->aqLen == 0) {
    unlockS();
    return fail(EAGAIN);
  }
  int nfd = s->acceptQ[0];
  memmove(s->acceptQ, s->acceptQ + 1, sizeof(int) * (ACCEPTQ - 1));
  s->aqLen--;
  unlockS();
  Sock* n = get(nfd);
  if (n)
    inLwip([&] {
      tcp_pcb* p = live(n);
      if (!p) return;   // gone already: the first recv() says so
      tcp_backlog_accepted(p);
      if (addr && addrlen) toSockaddr(&p->remote_ip, p->remote_port, addr, addrlen);
    });
  return nfd;
}

int connect(int fd, const sockaddr* name, socklen_t namelen) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  if (!name || namelen < sizeof(sockaddr_in)) return fail(EINVAL);
  ip_addr_t ip;
  uint16_t port;
  fromSockaddr(name, &ip, &port);
  if (s->kind == K_UDP) {
    if (udp_connect(s->upcb, &ip, port) != ERR_OK) return fail(EINVAL);
    return 0;
  }
  if (s->connected) return fail(EISCONN);
  if (s->connecting) return fail(EALREADY);
  int ce = 0;
  inLwip([&] {
    tcp_pcb* p = tcp_new();
    if (!p) { ce = ENOMEM; return; }
    setupPcb(s, p);
    if (s->boundPort) tcp_bind(p, &s->boundIp, s->boundPort);
    s->pcb = p;
    s->connecting = true;
    s->err = 0;
    if (tcp_connect(p, &ip, port, onConnected) != ERR_OK) {
      s->connecting = false;
      s->pcb = nullptr;
      tcp_arg(p, nullptr);
      tcp_err(p, nullptr);
      tcp_abort(p);
      ce = ECONNREFUSED;
    }
  });
  if (ce) return fail(ce);
  if (s->nonblock) return fail(EINPROGRESS);
  waitFor([&] { return !s->connecting; }, s->sndTimeoutMs ? s->sndTimeoutMs : 20000);
  lockS();
  bool ok = s->connected;
  int e = s->err;
  unlockS();
  if (!ok) {
    if (s->connecting) {   // timed out
      inLwip([&] {
        tcp_pcb* q = live(s);
        s->connecting = false;
        s->pcb = nullptr;
        if (q) {
          tcp_arg(q, nullptr);
          tcp_err(q, nullptr);
          tcp_abort(q);
        }
      });
      return fail(ETIMEDOUT);
    }
    s->err = 0;
    return fail(e ? e : ECONNREFUSED);
  }
  if (s->noDelay)
    inLwip([&] { if (tcp_pcb* p = live(s)) tcp_nagle_disable(p); });
  return 0;
}

ssize_t send(int fd, const void* data, size_t size, int flags) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  if (s->kind == K_UDP) {
    if (size > UDP_MOST) return fail(EMSGSIZE);   // (u16_t)size would allocate less than the memcpy writes
    pbuf* p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)size, PBUF_RAM);
    if (!p) return fail(ENOMEM);
    memcpy(p->payload, data, size);
    err_t e = udp_send(s->upcb, p);
    pbuf_free(p);
    return e == ERR_OK ? (ssize_t)size : fail(EIO);
  }
  const uint8_t* b = (const uint8_t*)data;
  size_t done = 0;
  bool nb = s->nonblock || (flags & MSG_DONTWAIT);
  uint32_t t0 = nowMs();
  while (done < size) {
    enum { SENT, FULL, GONE, FAILED } r = GONE;
    size_t n = 0;
    inLwip([&] {
      tcp_pcb* p = live(s);
      if (!p || !s->connected) return;
      size_t room = tcp_sndbuf(p);
      if (room == 0 || tcp_sndqueuelen(p) >= TCP_SND_QUEUELEN - 1) {
        tcp_output(p);
        r = FULL;
        return;
      }
      n = size - done;
      if (n > room) n = room;
      if (n > 0xffff) n = 0xffff;
      err_t we = tcp_write(p, b + done, (u16_t)n, TCP_WRITE_FLAG_COPY);
      r = we == ERR_OK ? SENT : we == ERR_MEM ? FULL : FAILED;
      if (we == ERR_OK || we == ERR_MEM) tcp_output(p);
    });
    if (r == SENT) {
      done += n;
      t0 = nowMs();
      continue;
    }
    if (done && (r != FULL || nb)) return (ssize_t)done;
    if (r == GONE) return fail(s->err ? s->err : EPIPE);
    if (r == FAILED) return fail(EIO);
    if (nb) return fail(EAGAIN);
    if (s->sndTimeoutMs && nowMs() - t0 > s->sndTimeoutMs) return done ? (ssize_t)done : fail(EAGAIN);
    nap();
  }
  return (ssize_t)done;
}

ssize_t recv(int fd, void* mem, size_t len, int flags) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  if (s->kind == K_UDP) return recvfrom(fd, mem, len, flags, nullptr, nullptr);
  bool nb = s->nonblock || (flags & MSG_DONTWAIT);
  if (!waitFor([&] { return s->rx != nullptr || s->fin || s->err; }, nb ? 1 : s->rcvTimeoutMs)) {
    return fail(EAGAIN);
  }
  lockS();
  pbuf* p = s->rx;
  if (!p) {
    int e = s->err;
    bool fin = s->fin;
    unlockS();
    if (e && e != ENOTCONN) {
      if (e == ECONNRESET) return fail(ECONNRESET);
    }
    if (fin) return 0;
    return fail(EAGAIN);
  }
  // copy from the chain, starting rxOff into the first pbuf; free what is used up
  size_t got = 0;
  uint8_t* out = (uint8_t*)mem;
  pbuf* freeList = nullptr;
  bool peek = flags & MSG_PEEK;
  uint16_t off = s->rxOff;
  pbuf* q = p;
  while (q && got < len) {
    size_t avail = q->len - off;
    size_t n = len - got < avail ? len - got : avail;
    memcpy(out + got, (uint8_t*)q->payload + off, n);
    got += n;
    off += (uint16_t)n;
    if (off >= q->len) {
      q = q->next;
      off = 0;
    }
  }
  if (!peek) {
    // detach the fully read pbufs from the head of the chain
    pbuf* head = s->rx;
    pbuf* last = nullptr;
    pbuf* cur = head;
    while (cur != q) {
      last = cur;
      cur = cur->next;
    }
    if (last) {
      last->next = nullptr;
      // keep tot_len consistent for the rest: it is only used by us through ->len
      freeList = head;
      s->rx = q;
    }
    s->rxOff = off;
  }
  unlockS();
  if (freeList) {
    // the detached part: free each pbuf separately (their refs are one each in a cat chain)
    pbuf* c = freeList;
    while (c) {
      pbuf* nx = c->next;
      c->next = nullptr;
      c->tot_len = c->len;
      pbuf_free(c);
      c = nx;
    }
  }
  if (!peek && got)
    inLwip([&] {
      tcp_pcb* t = live(s);
      if (t && t->state != TIME_WAIT) tcp_recved(t, (u16_t)got);
    });
  return (ssize_t)got;
}

ssize_t sendto(int fd, const void* data, size_t size, int flags, const sockaddr* to, socklen_t tolen) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  if (s->kind != K_UDP || !to) return send(fd, data, size, flags);
  ip_addr_t ip;
  uint16_t port;
  fromSockaddr(to, &ip, &port);
  if (size > UDP_MOST) return fail(EMSGSIZE);
  pbuf* p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)size, PBUF_RAM);
  if (!p) return fail(ENOMEM);
  memcpy(p->payload, data, size);
  err_t e = udp_sendto(s->upcb, p, &ip, port);
  pbuf_free(p);
  return e == ERR_OK ? (ssize_t)size : fail(EIO);
}

ssize_t recvfrom(int fd, void* mem, size_t len, int flags, sockaddr* from, socklen_t* fromlen) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  if (s->kind != K_UDP) {
    ssize_t n = recv(fd, mem, len, flags);
    if (n >= 0 && from && fromlen)
      inLwip([&] { if (tcp_pcb* p = live(s)) toSockaddr(&p->remote_ip, p->remote_port, from, fromlen); });
    return n;
  }
  bool nb = s->nonblock || (flags & MSG_DONTWAIT);
  if (!waitFor([&] { return s->dqLen > 0; }, nb ? 1 : s->rcvTimeoutMs)) return fail(EAGAIN);
  lockS();
  Dgram d = s->dq[s->dqHead];
  if (!(flags & MSG_PEEK)) {
    s->dqHead = (s->dqHead + 1) % DGRAMQ;
    s->dqLen--;
  }
  unlockS();
  size_t n = pbuf_copy_partial(d.p, mem, (u16_t)(len < 0xffff ? len : 0xffff), 0);
  if (from && fromlen) toSockaddr(&d.from, d.port, from, fromlen);
  if (!(flags & MSG_PEEK)) pbuf_free(d.p);
  return (ssize_t)n;
}

int shutdown(int fd, int how) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  lockS();
  if (how == SHUT_RD || how == SHUT_RDWR) s->fin = true;   // a reader blocked on it wakes (as on Linux)
  if (how == SHUT_RDWR) s->connected = false;
  unlockS();
  if (s->kind == K_TCP && !s->listening && (how == SHUT_WR || how == SHUT_RDWR))
    inLwip([&] {
      tcp_pcb* p = live(s);
      if (p && p->state != TIME_WAIT) tcp_shutdown(p, 0, 1);
    });
  return 0;
}

int close(int fd) {
  Sock* s = get(fd);
  if (!s) return _close(fd);
  int pending[ACCEPTQ];
  int np = 0;
  inLwip([&] {   // one piece: nothing of lwIP's runs between the check, the callbacks taken off and the close
    tcp_pcb* p = live(s);
    udp_pcb* u = s->upcb;
    lockS();
    np = s->aqLen;
    memcpy(pending, s->acceptQ, sizeof pending);
    s->aqLen = 0;
    s->pcb = nullptr;
    s->upcb = nullptr;
    unlockS();
    if (p) {
      tcp_arg(p, nullptr);
      if (p->state == LISTEN) {
        tcp_accept(p, nullptr);
        tcp_close(p);
      } else if (p->state != TIME_WAIT) {   // (TIME-WAIT: lwIP's alone from here)
        tcp_recv(p, nullptr);
        tcp_err(p, nullptr);
        if (tcp_close(p) != ERR_OK) tcp_abort(p);
      }
    }
    if (u) udp_remove(u);
  });
  for (int i = 0; i < np; i++) close(pending[i]);
  freeRx(s);
  lockS();
  s->kind = K_FREE;
  unlockS();
  return 0;
}

int setsockopt(int fd, int level, int optname, const void* optval, socklen_t optlen) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  int v = (optval && optlen >= sizeof(int)) ? *(const int*)optval : 0;
  if (level == SOL_SOCKET) {
    switch (optname) {
      case SO_REUSEADDR: s->reuse = v != 0; return 0;
      case SO_KEEPALIVE:
        s->keepAlive = v != 0;
        inLwip([&] {
          tcp_pcb* p = s->listening ? nullptr : live(s);
          if (!p) return;
          if (v) ip_set_option(p, SOF_KEEPALIVE);
          else ip_reset_option(p, SOF_KEEPALIVE);
        });
        return 0;
      case SO_RCVTIMEO:
      case SO_SNDTIMEO: {
        const timeval* tv = (const timeval*)optval;
        uint32_t ms = tv ? (uint32_t)(tv->tv_sec * 1000 + tv->tv_usec / 1000) : 0;
        if (optname == SO_RCVTIMEO) s->rcvTimeoutMs = ms;
        else s->sndTimeoutMs = ms;
        return 0;
      }
      default: return 0;
    }
  }
  if (level == IPPROTO_TCP) {
    switch (optname) {
      case TCP_NODELAY:
        s->noDelay = v != 0;
        inLwip([&] {
          tcp_pcb* p = s->listening ? nullptr : live(s);
          if (!p) return;
          if (v) tcp_nagle_disable(p);
          else tcp_nagle_enable(p);
        });
        return 0;
      case TCP_KEEPIDLE: inLwip([&] { tcp_pcb* p = s->listening ? nullptr : live(s); if (p) p->keep_idle = (u32_t)v * 1000u; }); return 0;
      case TCP_KEEPINTVL: inLwip([&] { tcp_pcb* p = s->listening ? nullptr : live(s); if (p) p->keep_intvl = (u32_t)v * 1000u; }); return 0;
      case TCP_KEEPCNT: inLwip([&] { tcp_pcb* p = s->listening ? nullptr : live(s); if (p) p->keep_cnt = (u32_t)v; }); return 0;
      default: return 0;
    }
  }
  return 0;
}

int getsockopt(int fd, int level, int optname, void* optval, socklen_t* optlen) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  if (level == SOL_SOCKET && optname == SO_ERROR && optval && optlen && *optlen >= sizeof(int)) {
    lockS();
    int e = s->err;
    if (!e && !s->connected && !s->connecting && s->kind == K_TCP && !s->listening) e = ECONNREFUSED;
    s->err = 0;
    unlockS();
    *(int*)optval = e;
    *optlen = sizeof(int);
    return 0;
  }
  if (optval && optlen && *optlen >= sizeof(int)) {
    *(int*)optval = 0;
    *optlen = sizeof(int);
  }
  return 0;
}

int getpeername(int fd, sockaddr* name, socklen_t* namelen) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  if (s->kind != K_TCP) return fail(ENOTCONN);
  bool ok = false;
  inLwip([&] {
    tcp_pcb* p = live(s);
    if (!p) return;
    toSockaddr(&p->remote_ip, p->remote_port, name, namelen);
    ok = true;
  });
  return ok ? 0 : fail(ENOTCONN);
}

int getsockname(int fd, sockaddr* name, socklen_t* namelen) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  bool done = false;
  if (s->kind == K_TCP)   // the PCB read in the lwIP task, only while lwIP still has it for this socket
    inLwip([&] {
      tcp_pcb* p = live(s);
      if (!p) return;
      toSockaddr(&p->local_ip, p->local_port, name, namelen);
      done = true;
    });
  if (done) return 0;
  if (s->kind == K_UDP && s->upcb) toSockaddr(&s->upcb->local_ip, s->upcb->local_port, name, namelen);
  else toSockaddr(&s->boundIp, s->boundPort, name, namelen);
  return 0;
}

int fcntl(int fd, int cmd, ...) {
  Sock* s = get(fd);
  if (!s) return fail(EBADF);
  va_list ap;
  va_start(ap, cmd);
  int arg = cmd == F_SETFL ? va_arg(ap, int) : 0;
  va_end(ap);
  if (cmd == F_GETFL) return s->nonblock ? O_NONBLOCK : 0;
  if (cmd == F_SETFL) {
    s->nonblock = (arg & O_NONBLOCK) != 0;
    return 0;
  }
  return 0;
}

int select(int maxfdp1, fd_set* rs, fd_set* ws, fd_set* es, timeval* tv) {
  uint32_t timeout = tv ? (uint32_t)(tv->tv_sec * 1000 + tv->tv_usec / 1000) : UINT32_MAX;
  uint32_t t0 = nowMs();
  fd_set r0, w0;
  FD_ZERO(&r0);
  FD_ZERO(&w0);
  if (rs) r0 = *rs;
  if (ws) w0 = *ws;
  for (;;) {
    int n = 0;
    fd_set ro, wo;
    FD_ZERO(&ro);
    FD_ZERO(&wo);
    lockS();
    for (int fd = ZS_FD_BASE; fd < maxfdp1 && fd < ZS_FD_BASE + ZS_MAX_SOCKETS; fd++) {
      Sock* s = get(fd);
      if (!s) continue;
      if (rs && FD_ISSET(fd, &r0) && readable(s)) { FD_SET(fd, &ro); n++; }
      if (ws && FD_ISSET(fd, &w0) && writable(s)) { FD_SET(fd, &wo); n++; }
    }
    unlockS();
    if (n || (timeout != UINT32_MAX && nowMs() - t0 >= timeout)) {
      if (rs) *rs = ro;
      if (ws) *ws = wo;
      if (es) FD_ZERO(es);
      return n;
    }
    nap();
  }
}

int poll(pollfd* fds, nfds_t nfds, int timeout) {
  uint32_t t0 = nowMs();
  for (;;) {
    int n = 0;
    lockS();
    for (nfds_t i = 0; i < nfds; i++) {
      fds[i].revents = 0;
      Sock* s = get(fds[i].fd);
      if (!s) {
        fds[i].revents = POLLNVAL;
        n++;
        continue;
      }
      if ((fds[i].events & POLLIN) && readable(s)) fds[i].revents |= POLLIN;
      if ((fds[i].events & POLLOUT) && writable(s)) fds[i].revents |= POLLOUT;
      if (s->kind == K_TCP && !s->listening && (s->err || (s->fin && !s->rx))) fds[i].revents |= POLLHUP;
      if (fds[i].revents) n++;
    }
    unlockS();
    if (n || (timeout >= 0 && nowMs() - t0 >= (uint32_t)timeout)) return n;
    nap();
  }
}

// ---- names --------------------------------------------------------------------------------------------------------

namespace {
struct DnsWait {
  volatile int done;   // 0 waiting, 1 found, -1 failed
  ip_addr_t ip;
};
void onDns(const char* name, const ip_addr_t* ip, void* arg) {
  DnsWait* w = (DnsWait*)arg;
  if (ip) {
    w->ip = *ip;
    w->done = 1;
  } else {
    w->done = -1;
  }
}
}  // namespace

int getaddrinfo(const char* node, const char* serv, const addrinfo* hints, addrinfo** res) {
  if (!res) return EAI_FAIL;
  *res = nullptr;
  ip_addr_t ip;
  if (!node) {
    ip_addr_set_any(false, &ip);
  } else if (!ipaddr_aton(node, &ip)) {
    if (hints && (hints->ai_flags & AI_NUMERICHOST)) return EAI_NONAME;
    // the callback may come after a timeout: the wait object lives on the heap, leaked rather than freed under it
    DnsWait* w = (DnsWait*)calloc(1, sizeof(DnsWait));
    if (!w) return EAI_MEMORY;
    err_t e = dns_gethostbyname(node, &w->ip, onDns, w);
    if (e == ERR_OK) {
      ip = w->ip;
      free(w);
    } else if (e == ERR_INPROGRESS) {
      uint32_t t0 = nowMs();
      while (!w->done && nowMs() - t0 < 10000) nap();
      if (w->done != 1) {
        if (w->done == -1) free(w);
        return EAI_NONAME;
      }
      ip = w->ip;
      free(w);
    } else {
      free(w);
      return EAI_NONAME;
    }
  }
  uint16_t port = serv ? (uint16_t)atoi(serv) : 0;
  struct Both {
    addrinfo ai;
    sockaddr_in sa;
  };
  Both* b = (Both*)calloc(1, sizeof(Both));
  if (!b) return EAI_MEMORY;
  b->sa.sin_len = sizeof b->sa;
  b->sa.sin_family = AF_INET;
  b->sa.sin_port = lwip_htons(port);
  b->sa.sin_addr.s_addr = ip_addr_get_ip4_u32(&ip);
  b->ai.ai_family = AF_INET;
  b->ai.ai_socktype = hints && hints->ai_socktype ? hints->ai_socktype : SOCK_STREAM;
  b->ai.ai_protocol = hints ? hints->ai_protocol : 0;
  b->ai.ai_addrlen = sizeof b->sa;
  b->ai.ai_addr = (sockaddr*)&b->sa;
  *res = &b->ai;
  return 0;
}

void freeaddrinfo(addrinfo* ai) { free(ai); }   // one block: the addrinfo and its address

const char* inet_ntop(int af, const void* src, char* dst, socklen_t size) {
  if (af != AF_INET || !src || !dst) return nullptr;
  const uint8_t* b = (const uint8_t*)src;
  int n = snprintf(dst, size, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
  return (n > 0 && (socklen_t)n < size) ? dst : nullptr;
}

int inet_pton(int af, const char* src, void* dst) {
  if (af != AF_INET) return -1;
  ip4_addr_t a;
  if (!ip4addr_aton(src, &a)) return 0;
  memcpy(dst, &a.addr, 4);
  return 1;
}

}  // extern "C"
