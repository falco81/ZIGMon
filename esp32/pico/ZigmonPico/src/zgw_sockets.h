// (Pico) BSD sockets over lwIP's raw API, for the parts of the gateway written against sockets (the web server, the
// network tests, the Bluetooth proxy's ESPHome API, ZIGMon's address notice). arduino-pico builds lwIP without its
// socket layer (NO_SYS, every lwIP call posted to one lwIP task): this is a small one of our own, TCP and UDP over
// IPv4, blocking or non-blocking, with select() and poll(). Socket numbers are ZS_FD_BASE.. (below FD_SETSIZE).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/select.h>
#include "lwip/inet.h"
#include "lwip/ip_addr.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ZS_FD_BASE 40
#define ZS_MAX_SOCKETS 20

typedef uint32_t socklen_t;
typedef uint8_t sa_family_t;
typedef uint16_t in_port_t;

#ifndef AF_UNSPEC
#define AF_UNSPEC 0
#define AF_INET 2
#define AF_INET6 10
#define PF_INET AF_INET
#define PF_UNSPEC AF_UNSPEC
#endif
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_RAW 3
#define IPPROTO_IP 0
#define IPPROTO_ICMP 1
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define SOL_SOCKET 0xfff
#define SO_REUSEADDR 0x0004
#define SO_KEEPALIVE 0x0008
#define SO_BROADCAST 0x0020
#define SO_LINGER 0x0080
#define SO_SNDTIMEO 0x1005
#define SO_RCVTIMEO 0x1006
#define SO_ERROR 0x1007
#define TCP_NODELAY 0x01
#define TCP_KEEPALIVE 0x02
#define TCP_KEEPIDLE 0x03
#define TCP_KEEPINTVL 0x04
#define TCP_KEEPCNT 0x05
#define MSG_PEEK 0x01
#define MSG_DONTWAIT 0x08
#define MSG_NOSIGNAL 0x00
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#ifndef F_GETFL
#define F_GETFL 3
#define F_SETFL 4
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK 0x4000
#endif
#define INADDR_ANY_ZS 0u

struct sockaddr {
  uint8_t sa_len;
  sa_family_t sa_family;
  char sa_data[14];
};
struct sockaddr_in {
  uint8_t sin_len;
  sa_family_t sin_family;
  in_port_t sin_port;
  struct in_addr sin_addr;
  char sin_zero[8];
};
struct sockaddr_in6 {   // never produced here (IPv4 only); for code that also handles IPv6 peers
  uint8_t sin6_len;
  sa_family_t sin6_family;
  in_port_t sin6_port;
  uint32_t sin6_flowinfo;
  struct in6_addr sin6_addr;
  uint32_t sin6_scope_id;
};
struct sockaddr_storage {
  uint8_t s2_len;
  sa_family_t ss_family;
  char s2_data1[2];
  uint32_t s2_data2[3];
  uint32_t s2_data3[3];
};
struct linger { int l_onoff; int l_linger; };

struct addrinfo {
  int ai_flags;
  int ai_family;
  int ai_socktype;
  int ai_protocol;
  socklen_t ai_addrlen;
  struct sockaddr* ai_addr;
  char* ai_canonname;
  struct addrinfo* ai_next;
};
#define AI_PASSIVE 0x01
#define AI_CANONNAME 0x02
#define AI_NUMERICHOST 0x04
#define EAI_NONAME 200
#define EAI_SERVICE 201
#define EAI_FAIL 202
#define EAI_MEMORY 203
#define EAI_FAMILY 204

struct pollfd { int fd; short events; short revents; };
typedef unsigned int nfds_t;
#define POLLIN 0x1
#define POLLOUT 0x2
#define POLLERR 0x4
#define POLLHUP 0x10
#define POLLNVAL 0x20
#define POLLPRI 0x40

int socket(int domain, int type, int protocol);
int bind(int s, const struct sockaddr* name, socklen_t namelen);
int listen(int s, int backlog);
int accept(int s, struct sockaddr* addr, socklen_t* addrlen);
int connect(int s, const struct sockaddr* name, socklen_t namelen);
ssize_t send(int s, const void* data, size_t size, int flags);
ssize_t recv(int s, void* mem, size_t len, int flags);
ssize_t sendto(int s, const void* data, size_t size, int flags, const struct sockaddr* to, socklen_t tolen);
ssize_t recvfrom(int s, void* mem, size_t len, int flags, struct sockaddr* from, socklen_t* fromlen);
int shutdown(int s, int how);
int setsockopt(int s, int level, int optname, const void* optval, socklen_t optlen);
int getsockopt(int s, int level, int optname, void* optval, socklen_t* optlen);
int getpeername(int s, struct sockaddr* name, socklen_t* namelen);
int getsockname(int s, struct sockaddr* name, socklen_t* namelen);
int select(int maxfdp1, fd_set* readset, fd_set* writeset, fd_set* exceptset, struct timeval* timeout);
int poll(struct pollfd* fds, nfds_t nfds, int timeout);
int fcntl(int s, int cmd, ...);
int close(int s);                              // a socket, else the file system's _close()
int zs_is_socket(int s);
int getaddrinfo(const char* nodename, const char* servname, const struct addrinfo* hints, struct addrinfo** res);
void freeaddrinfo(struct addrinfo* ai);
const char* inet_ntop(int af, const void* src, char* dst, socklen_t size);
int inet_pton(int af, const char* src, void* dst);
// the stack's counters for the System page (open sockets)
int zs_open_count(void);

#ifdef __cplusplus
}
#endif
