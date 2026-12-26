// (Pi) What the Linux build's platform layer shares between its files (esp32/linux/src). Not used by the sketch.
#pragma once
#include <stddef.h>
#include <stdint.h>

int64_t gwLinuxUptimeUs();
uint64_t gwLinuxMemAvailable();      // bytes (/proc/meminfo MemAvailable)
uint64_t gwLinuxMemTotal();
const char* gwLinuxKernel();         // "Linux 6.6.51+rpt-rpi-v8"
void gwLinuxMac(uint8_t mac[6]);     // the Wi-Fi interface's address (else one derived from /etc/machine-id)
const char* gwLinuxDataDir();        // ZGW_DATA, default /var/lib/zigmon-gw
const char* gwLinuxIface();          // ZGW_IFACE, default wlan0 (else the default route's interface)
[[noreturn]] void gwLinuxRestart();  // a clean restart: settings flushed, the process replaced by itself
void gwLinuxNvsFlush();
int gwLinuxPortSecure(int dflt);     // ZGW_HTTPS_PORT (tests, an unprivileged run), default 443
int gwLinuxPortPlain(int dflt);      // ZGW_HTTP_PORT, default 80 (0 = no redirect server)
