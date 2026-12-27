// stub: lwIP ip_addr.h (dual stack, as in ESP-IDF 5)
#pragma once
#include <stdint.h>
typedef struct ip4_addr { uint32_t addr; } ip4_addr_t;
typedef struct ip6_addr { uint32_t addr[4]; uint8_t zone; } ip6_addr_t;
typedef struct ip_addr {
  union { ip6_addr_t ip6; ip4_addr_t ip4; } u_addr;
  uint8_t type;
} ip_addr_t;
int ipaddr_aton(const char* cp, ip_addr_t* addr);
