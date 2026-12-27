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
[[noreturn]] void gwLinuxRestart();  // a clean restart: settings flushed, the process replaced by itself - or, when
                                     // asked for below and the service allows it (ZGW_REBOOT_SYSTEM=1), the whole Pi
// What the next restart does (the gateway's Reboot, ZIGMon's Restart, Shut down): the whole Raspberry Pi through
// logind (`systemctl reboot` / `poweroff`, a polkit rule allows the zigmon-gw user), or only this service.
enum class LinuxRestart : uint8_t { Service = 0, Reboot = 1, PowerOff = 2 };
void gwLinuxNextRestart(LinuxRestart how);
bool gwLinuxCanReboot();             // the service may reboot the Pi (ZGW_REBOOT_SYSTEM=1)
[[noreturn]] void gwLinuxQuit();     // out at once: settings flushed, the display dark, no destructors
void gwLinuxForgetWifi(bool on);
bool gwLinuxStartSlot(char** argv);  // main(): the update slot $ZGW_DATA/fw/boot names, exec'd (returns when none)     // a factory reset deletes Raspberry Pi OS's Wi-Fi profiles too
#include <ArduinoJson.h>
class Print;
void gwLinuxHostJson(JsonObject o);  // the Pi: model, RAM, temperature, SD card, uptime (src/hostinfo.cpp)
void gwLinuxMemText(Print& p);       // the CLI's `mem` on the Pi
// one of the root helper's fixed few things (pirate-audio, timezone: esp32/linux/pi/zigmon-gw-helper.py)
bool gwLinuxHelper(const char* verb, JsonObjectConst args, bool* reboot, char* why, size_t cap, int timeoutS = 15,
                   JsonDocument* data = nullptr);
// (1.15.0) the installed helper's version (-1: none answered); GW_PI_HELPER_VERSION is the one this firmware needs
int gwLinuxHelperVersion();
#define GW_PI_HELPER_VERSION 3
// (helper 3) the system bundle in this program (esp32/linux/pi/sysbundle.py), put in place by the root helper
// (system-update): once at start when the installed one differs, and on request (the System page)
void gwLinuxSystemSyncStart();
bool gwLinuxSystemSyncNow(char* why, size_t cap);
void gwLinuxSystemJson(JsonObject o);
const char* gwLinuxRunningSlotName();   // app0, app1 or base (the installed program)
// firmware.json and its signature naming an image (sha256, hex): kept beside the slots for the helper
void gwLinuxStashSigned(const uint8_t* man, size_t manLen, const uint8_t* sig, size_t sigLen, const char* sha);
   // data: what the helper answers with (ssh-status)
void gwLinuxNvsFlush();
int gwLinuxPortSecure(int dflt);     // ZGW_HTTPS_PORT (tests, an unprivileged run), default 443
int gwLinuxPortPlain(int dflt);      // ZGW_HTTP_PORT, default 80 (0 = no redirect server)
#include <string>
#include <vector>
// a program run with these arguments (no shell), its output (stdout and stderr) back; killed after timeoutS
std::string gwLinuxRun(const std::vector<std::string>& argv, int* rc = nullptr, int timeoutS = 30);
std::string gwLinuxRunIn(const std::vector<std::string>& argv, const char* input, int* rc = nullptr, int timeoutS = 30);
