// (Pi) The Arduino core calls the firmware makes, on Linux: String, Print, the serial console (stdin/stdout), time,
// the GPIO calls (no-ops here: the 40-pin header is a later milestone), EspClass, IPAddress, I2C (later), mDNS (avahi
// announces the host name by itself on Raspberry Pi OS) and the Ethernet class (no Ethernet on the Zero 2 W).
#include <Arduino.h>
#include <ESPmDNS.h>
#include <ETH.h>
#include <WiFi.h>
#include <Wire.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <mutex>
#include <string>

#include "gw_config.h"
#include "linux_platform.h"

// ---- String --------------------------------------------------------------------------------------------------------
static std::string numStr(unsigned long long v, unsigned base, bool neg) {
  if (base < 2 || base > 36) base = 10;
  std::string s;
  do {
    unsigned d = (unsigned)(v % base);
    s.push_back((char)(d < 10 ? '0' + d : 'a' + d - 10));
    v /= base;
  } while (v);
  if (neg) s.push_back('-');
  std::reverse(s.begin(), s.end());
  return s;
}
static std::string sNum(long long v, unsigned base) {
  return base == 10 && v < 0 ? numStr(0ULL - (unsigned long long)v, 10, true) : numStr((unsigned long long)v, base, false);
}
static std::string fltStr(double v, unsigned dec) {
  char b[64];
  snprintf(b, sizeof b, "%.*f", (int)dec, v);
  return b;
}
String::String(unsigned char v, unsigned char base) : s_(numStr(v, base, false)) {}
String::String(int v, unsigned char base) : s_(base == 10 ? sNum(v, 10) : numStr((unsigned)v, base, false)) {}
String::String(unsigned int v, unsigned char base) : s_(numStr(v, base, false)) {}
String::String(long v, unsigned char base) : s_(base == 10 ? sNum(v, 10) : numStr((unsigned long)v, base, false)) {}
String::String(unsigned long v, unsigned char base) : s_(numStr(v, base, false)) {}
String::String(float v, unsigned int dec) : s_(fltStr(v, dec)) {}
String::String(double v, unsigned int dec) : s_(fltStr(v, dec)) {}
String::String(long long v, unsigned char base) : s_(base == 10 ? sNum(v, 10) : numStr((unsigned long long)v, base, false)) {}
String::String(unsigned long long v, unsigned char base) : s_(numStr(v, base, false)) {}
String& String::operator=(StringSumHelper&& rval) { s_ = rval.str(); return *this; }
bool String::equalsIgnoreCase(const String& o) const {
  if (s_.size() != o.s_.size()) return false;
  for (size_t i = 0; i < s_.size(); i++)
    if (tolower((unsigned char)s_[i]) != tolower((unsigned char)o.s_[i])) return false;
  return true;
}
String String::substring(unsigned int b, unsigned int e) const {
  if (b > e) std::swap(b, e);
  if (b >= s_.size()) return String();
  if (e > s_.size()) e = (unsigned)s_.size();
  return String(s_.substr(b, e - b));
}
void String::replace(const String& f, const String& r) {
  if (f.s_.empty()) return;
  size_t p = 0;
  while ((p = s_.find(f.s_, p)) != std::string::npos) { s_.replace(p, f.s_.size(), r.s_); p += r.s_.size(); }
}
void String::toLowerCase() { for (auto& c : s_) c = (char)tolower((unsigned char)c); }
void String::toUpperCase() { for (auto& c : s_) c = (char)toupper((unsigned char)c); }
void String::trim() {
  size_t a = 0, b = s_.size();
  while (a < b && isspace((unsigned char)s_[a])) a++;
  while (b > a && isspace((unsigned char)s_[b - 1])) b--;
  s_ = s_.substr(a, b - a);
}
#define ZGW_SUM(T, EXPR) \
  StringSumHelper& operator+(const StringSumHelper& l, T r) { auto& a = const_cast<StringSumHelper&>(l); a.concat(EXPR); return a; }
ZGW_SUM(const String&, r)
ZGW_SUM(const char*, r)
ZGW_SUM(char, r)
ZGW_SUM(unsigned char, String(r))
ZGW_SUM(int, String(r))
ZGW_SUM(unsigned int, String(r))
ZGW_SUM(long, String(r))
ZGW_SUM(unsigned long, String(r))
ZGW_SUM(float, String(r))
ZGW_SUM(double, String(r))

// ---- Print / Stream ------------------------------------------------------------------------------------------------
size_t Print::write(const uint8_t* b, size_t n) { size_t k = 0; while (n--) k += write(*b++); return k; }
size_t Print::write(const char* s) { return s ? write((const uint8_t*)s, strlen(s)) : 0; }
size_t Print::write(const char* b, size_t n) { return write((const uint8_t*)b, n); }
size_t Print::printf(const char* fmt, ...) {
  char small[256];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(small, sizeof small, fmt, ap);
  va_end(ap);
  if (n < 0) return 0;
  if ((size_t)n < sizeof small) return write((const uint8_t*)small, (size_t)n);
  std::string big((size_t)n + 1, '\0');
  va_start(ap, fmt);
  vsnprintf(&big[0], big.size(), fmt, ap);
  va_end(ap);
  return write((const uint8_t*)big.data(), (size_t)n);
}
size_t Print::print(const String& s) { return write(s.c_str(), s.length()); }
size_t Print::print(const char s[]) { return write(s); }
size_t Print::print(char c) { return write((uint8_t)c); }
size_t Print::print(unsigned char v, int b) { return print(String(v, (unsigned char)b)); }
size_t Print::print(int v, int b) { return print(String(v, (unsigned char)b)); }
size_t Print::print(unsigned int v, int b) { return print(String(v, (unsigned char)b)); }
size_t Print::print(long v, int b) { return print(String(v, (unsigned char)b)); }
size_t Print::print(unsigned long v, int b) { return print(String(v, (unsigned char)b)); }
size_t Print::print(double v, int d) { return print(String(v, (unsigned)d)); }
size_t Print::println(void) { return write("\r\n"); }
size_t Print::println(const String& s) { return print(s) + println(); }
size_t Print::println(const char s[]) { return print(s) + println(); }
size_t Print::println(char c) { return print(c) + println(); }
size_t Print::println(unsigned char v, int b) { return print(v, b) + println(); }
size_t Print::println(int v, int b) { return print(v, b) + println(); }
size_t Print::println(unsigned int v, int b) { return print(v, b) + println(); }
size_t Print::println(long v, int b) { return print(v, b) + println(); }
size_t Print::println(unsigned long v, int b) { return print(v, b) + println(); }
size_t Print::println(double v, int d) { return print(v, d) + println(); }
size_t Stream::readBytes(char* buf, size_t len) {
  size_t n = 0;
  unsigned long t0 = millis();
  while (n < len && millis() - t0 < timeout_) {
    int c = read();
    if (c < 0) { delay(1); continue; }
    buf[n++] = (char)c;
  }
  return n;
}

// ---- the serial console: stdin/stdout, and the USB gadget's serial port when ZGW_CONSOLE names one ----------------
// The service runs with stdin /dev/null and stdout the journal; ZGW_CONSOLE=/dev/ttyGS0 (g_serial) is opened when it
// appears (raw, no echo: the CLI echoes) and tried again every 3 s while it is not there. The output goes to both.
HardwareSerial Serial;
static int g_peek = -1;
static std::mutex g_outMx;
static int g_con = -1;
static unsigned long g_conTry = 0;
static void conPoll() {
  const char* path = getenv("ZGW_CONSOLE");
  if (!path || !*path || g_con >= 0) return;
  unsigned long now = millis();
  if (g_conTry && now - g_conTry < 3000) return;
  g_conTry = now ? now : 1;
  int fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return;
  struct termios t;
  if (tcgetattr(fd, &t) == 0) {
    cfmakeraw(&t);
    t.c_oflag |= OPOST | ONLCR;
    tcsetattr(fd, TCSANOW, &t);
  }
  g_con = fd;
}
static int inFd() { conPoll(); return g_con >= 0 ? g_con : 0; }
void HardwareSerial::begin(unsigned long) {
  int fl = fcntl(0, F_GETFL);
  if (fl >= 0) fcntl(0, F_SETFL, fl | O_NONBLOCK);
  conPoll();
}
int HardwareSerial::available() {
  if (g_peek >= 0) return 1;
  struct pollfd p = {inFd(), POLLIN, 0};
  return poll(&p, 1, 0) > 0 && (p.revents & POLLIN) ? 1 : 0;
}
int HardwareSerial::read() {
  if (g_peek >= 0) { int c = g_peek; g_peek = -1; return c; }
  unsigned char c;
  int fd = inFd();
  ssize_t n = ::read(fd, &c, 1);
  if (fd == g_con && (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK))) {   // the PC went away
    close(g_con);
    g_con = -1;
  }
  return n == 1 ? c : -1;
}
int HardwareSerial::peek() {
  if (g_peek < 0) g_peek = read();
  return g_peek;
}
void HardwareSerial::flush() { fflush(stdout); }
size_t HardwareSerial::write(uint8_t c) { return write(&c, 1); }
size_t HardwareSerial::write(const uint8_t* b, size_t n) {
  std::lock_guard<std::mutex> g(g_outMx);
  // (Pi) stdout is the journal, not a terminal: plain text lines - no '\r', no colour codes (ESC [ ... letter), no
  // other control bytes, or journald stores each line as "[NN B blob data]". The USB console gets them as they are.
  static int tty = -1;
  if (tty < 0) tty = isatty(STDOUT_FILENO) ? 1 : 0;
  size_t k = n;
  if (tty) {
    k = fwrite(b, 1, n, stdout);
  } else {
    static int esc = 0;   // 0 text, 1 after ESC, 2 inside ESC [ ...
    char out[512];
    size_t m = 0;
    for (size_t i = 0; i < n; i++) {
      unsigned char c = b[i];
      if (esc == 1) { esc = c == '[' ? 2 : 0; continue; }
      if (esc == 2) { if (c >= 0x40 && c <= 0x7E) esc = 0; continue; }
      if (c == 0x1B) { esc = 1; continue; }
      if (c < 0x20 && c != '\n' && c != '\t') continue;
      if (c == 0x7F) continue;
      out[m++] = (char)c;
      if (m == sizeof out) { fwrite(out, 1, m, stdout); m = 0; }
    }
    if (m) fwrite(out, 1, m, stdout);
  }
  fflush(stdout);
  if (g_con >= 0 && ::write(g_con, b, n) < 0 && errno != EAGAIN) { close(g_con); g_con = -1; }
  return k;
}
HardwareSerial::operator bool() const { return true; }
bool HardwareSerial::setPins(int8_t, int8_t, int8_t, int8_t) { return true; }

// ---- time ----------------------------------------------------------------------------------------------------------
static uint64_t monoUs() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}
static const uint64_t g_t0 = monoUs();
unsigned long millis() { return (unsigned long)((monoUs() - g_t0) / 1000ULL); }
unsigned long micros() { return (unsigned long)(monoUs() - g_t0); }
void delay(uint32_t ms) { usleep((useconds_t)ms * 1000u); }
void delayMicroseconds(uint32_t us) { usleep(us); }
int64_t gwLinuxUptimeUs() { return (int64_t)(monoUs() - g_t0); }
void configTime(long, int, const char*, const char*, const char*) {}   // the system's clock: systemd-timesyncd keeps it
void configTzTime(const char* tz, const char*, const char*, const char*) {
  if (tz && *tz) { setenv("TZ", tz, 1); tzset(); }
}

// ---- GPIO and friends: not driven yet on Linux (the 40-pin header is a later milestone) -----------------------------
// the ACT LED (GW_PI_ACT_LED): taken from the kernel's trigger (mmc activity) the first time it is written
static int g_actFd = -1;
static void actWrite(bool on) {
  if (g_actFd == -2) return;
  if (g_actFd < 0) {
    const char* dir = getenv("ZGW_ACT_LED");   // tests: a folder standing for /sys/class/leds/ACT
    std::string d = dir && *dir ? dir : "/sys/class/leds/ACT";
    FILE* t = fopen((d + "/trigger").c_str(), "w");
    if (t) { fputs("none", t); fclose(t); }
    g_actFd = open((d + "/brightness").c_str(), O_WRONLY | O_CLOEXEC);
    if (g_actFd < 0) { g_actFd = -2; return; }
  }
  const char* v = on ? "1\n" : "0\n";
  if (pwrite(g_actFd, v, 2, 0) < 0) {}
}
void pinMode(uint8_t, uint8_t) {}
void digitalWrite(uint8_t pin, uint8_t val) {
  if (pin == GW_PI_ACT_LED) actWrite(val == HIGH);
}
int digitalRead(uint8_t) { return 0; }
void attachInterruptArg(uint8_t, void (*)(void*), void*, int) {}
void detachInterrupt(uint8_t) {}
uint32_t analogReadMilliVolts(uint8_t) { return 0; }
bool ledcAttach(uint8_t, uint32_t, uint8_t) { return false; }
bool ledcWrite(uint8_t, uint32_t) { return false; }
bool ledcDetach(uint8_t) { return true; }
float temperatureRead() {
  FILE* f = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
  if (!f) return NAN;
  long mc = 0;
  int ok = fscanf(f, "%ld", &mc);
  fclose(f);
  return ok == 1 ? mc / 1000.0f : NAN;
}
#if ESP_ARDUINO_VERSION_MAJOR > 3 || (ESP_ARDUINO_VERSION_MAJOR == 3 && ESP_ARDUINO_VERSION_MINOR >= 1)
void rgbLedWrite(uint8_t, uint8_t, uint8_t, uint8_t) {}
#else
void neopixelWrite(uint8_t, uint8_t, uint8_t, uint8_t) {}
#endif

// ---- EspClass ------------------------------------------------------------------------------------------------------
EspClass ESP;
void EspClass::restart() { gwLinuxRestart(); }
uint32_t EspClass::getFreeHeap() { return (uint32_t)std::min<uint64_t>(gwLinuxMemAvailable(), 0xFFFFFFFFu); }
uint32_t EspClass::getMinFreeHeap() { return getFreeHeap(); }
uint32_t EspClass::getFlashChipSize() { return 0; }
uint32_t EspClass::getFlashChipSpeed() { return 0; }
FlashMode_t EspClass::getFlashChipMode() { return FM_UNKNOWN; }
uint32_t EspClass::getPsramSize() { return 0; }
const char* EspClass::getSdkVersion() { return gwLinuxKernel(); }
uint64_t EspClass::getEfuseMac() {
  uint8_t m[6];
  gwLinuxMac(m);
  uint64_t v = 0;
  for (int i = 5; i >= 0; i--) v = v << 8 | m[i];
  return v;
}

// ---- IPAddress -----------------------------------------------------------------------------------------------------
String IPAddress::toString() const {
  char b[16];
  snprintf(b, sizeof b, "%u.%u.%u.%u", (*this)[0], (*this)[1], (*this)[2], (*this)[3]);
  return String(b);
}
bool IPAddress::fromString(const char* s) {
  struct in_addr a;
  if (!s || inet_pton(AF_INET, s, &a) != 1) return false;
  a_ = a.s_addr;
  return true;
}

// ---- mDNS: avahi-daemon announces <hostname>.local on Raspberry Pi OS ----------------------------------------------
MDNSResponder MDNS;
bool MDNSResponder::begin(const String&) { return true; }
void MDNSResponder::end() {}
bool MDNSResponder::addService(const char*, const char*, uint16_t) { return true; }
bool MDNSResponder::addServiceTxt(const char*, const char*, const char*, const char*) { return true; }

// ---- Ethernet: the Zero 2 W has none (a USB adapter shows up as an interface Linux manages) -------------------------
ETHClass ETH;
bool ETHClass::begin(eth_phy_type_t, int32_t, int, int, int, spi_host_device_t, int, int, int, uint8_t) { return false; }
void ETHClass::end() {}
bool ETHClass::fullDuplex() const { return false; }
uint16_t ETHClass::linkSpeed() const { return 0; }
bool NetworkInterface::config(IPAddress, IPAddress, IPAddress, IPAddress, IPAddress, IPAddress) { return false; }
bool NetworkInterface::dnsIP(uint8_t, IPAddress) { return false; }
const char* NetworkInterface::getHostname() const { return ""; }
bool NetworkInterface::setHostname(const char*) const { return false; }
bool NetworkInterface::started() const { return false; }
bool NetworkInterface::connected() const { return false; }
bool NetworkInterface::hasIP() const { return false; }
bool NetworkInterface::linkUp() const { return false; }
bool NetworkInterface::setDefault() { return false; }
bool NetworkInterface::isDefault() const { return false; }
String NetworkInterface::macAddress() const { return String("00:00:00:00:00:00"); }
IPAddress NetworkInterface::localIP() const { return IPAddress(); }
IPAddress NetworkInterface::subnetMask() const { return IPAddress(); }
IPAddress NetworkInterface::gatewayIP() const { return IPAddress(); }
IPAddress NetworkInterface::dnsIP(uint8_t) const { return IPAddress(); }

// ---- I2C: /dev/i2c-1 is a later milestone; for now no device answers ------------------------------------------------
TwoWire Wire(0);
TwoWire Wire1(1);
TwoWire::TwoWire(uint8_t) {}
bool TwoWire::begin(int, int, uint32_t) { return false; }
bool TwoWire::end() { return true; }
bool TwoWire::setClock(uint32_t) { return false; }
void TwoWire::setTimeOut(uint16_t) {}
void TwoWire::beginTransmission(uint8_t) {}
uint8_t TwoWire::endTransmission(bool) { return 2; }   // 2 = address NACK: nothing there
uint8_t TwoWire::endTransmission() { return 2; }
size_t TwoWire::requestFrom(uint8_t, size_t, bool) { return 0; }
uint8_t TwoWire::requestFrom(uint8_t, uint8_t) { return 0; }
size_t TwoWire::write(uint8_t) { return 0; }
size_t TwoWire::write(const uint8_t*, size_t) { return 0; }
int TwoWire::available() { return 0; }
int TwoWire::read() { return -1; }
int TwoWire::peek() { return -1; }
void TwoWire::flush() {}
