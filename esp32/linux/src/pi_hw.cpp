// (Pi) The Pirate Audio HAT's buttons and display on Linux: the GPIO character device (v2 uAPI: lines asked for as
// inputs with pull-ups and both edges, or outputs), spidev for the ST7789 (Pimoroni's st7789 library's start-up
// sequence), and a fake for the tests (ZGW_PI_FAKE). See include/linux_pihw.h.
#include <Arduino.h>

#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/spi/spidev.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <dirent.h>
#include <time.h>

#include <atomic>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core_log.h"
#include "linux_pihw.h"

static const char* const MOD = "pirateaudio";

namespace {

int g_chip = -1, g_in = -1, g_dc = -1, g_bl = -1, g_spi = -1;
bool g_open = false;
std::string g_fake;
int g_fakeFd = -1;
std::string g_fakeLine;
int g_btnGpio[5] = {5, 6, 16, 24, 20};   // the fifth: Y on the older boards

bool fake() { return !g_fake.empty(); }
// the display: CE1 (GPIO 7) of SPI0
const char* spiDev() { return "/dev/spidev0.1"; }

// who holds a GPIO line, as the kernel says (" - held by spi0" or ""): for the messages above
const char* lineUser(unsigned off, char* out, size_t cap) {
  out[0] = 0;
  struct gpio_v2_line_info li;
  memset(&li, 0, sizeof li);
  li.offset = off;
  if (g_chip >= 0 && ioctl(g_chip, GPIO_V2_GET_LINEINFO_IOCTL, &li) == 0 && (li.flags & GPIO_V2_LINE_FLAG_USED))
    snprintf(out, cap, " - held by %s", li.consumer[0] ? li.consumer : "the kernel");
  return out;
}

int requestLines(const unsigned* offs, int n, bool out, bool pullUp, const char* label, bool debounce = true) {
  struct gpio_v2_line_request r;
  memset(&r, 0, sizeof r);
  for (int i = 0; i < n; i++) r.offsets[i] = offs[i];
  r.num_lines = (unsigned)n;
  snprintf(r.consumer, sizeof r.consumer, "%s", label);
  r.config.flags = out ? GPIO_V2_LINE_FLAG_OUTPUT
                       : (GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_RISING | GPIO_V2_LINE_FLAG_EDGE_FALLING |
                          (pullUp ? GPIO_V2_LINE_FLAG_BIAS_PULL_UP : 0));
  if (!out && debounce) {
    r.config.num_attrs = 1;
    r.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_DEBOUNCE;
    r.config.attrs[0].attr.debounce_period_us = 5000;
    r.config.attrs[0].mask = (1ULL << n) - 1;
  }
  if (ioctl(g_chip, GPIO_V2_GET_LINE_IOCTL, &r) < 0) return -1;
  return r.fd;
}
void setLine(int fd, bool v) {
  if (fd < 0) return;
  struct gpio_v2_line_values lv;
  lv.mask = 1;
  lv.bits = v ? 1 : 0;
  ioctl(fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &lv);
}
bool spiWrite(const uint8_t* b, size_t n) {
  while (n) {
    size_t k = n > 4096 ? 4096 : n;
    struct spi_ioc_transfer t;
    memset(&t, 0, sizeof t);
    t.tx_buf = (unsigned long)b;
    t.len = (uint32_t)k;
    t.speed_hz = 40000000;
    t.bits_per_word = 8;
    if (ioctl(g_spi, SPI_IOC_MESSAGE(1), &t) < 0) return false;
    b += k;
    n -= k;
  }
  return true;
}
void cmd(uint8_t c, std::initializer_list<uint8_t> data = {}) {
  setLine(g_dc, false);
  spiWrite(&c, 1);
  if (data.size()) {
    std::vector<uint8_t> d(data);
    setLine(g_dc, true);
    spiWrite(d.data(), d.size());
  }
}
// Pimoroni's st7789 (Python) library, ST7789.__init__ / _init for the 240x240 panel
void panelInit() {
  cmd(0x01); delay(150);                                  // SWRESET
  cmd(0x36, {0x70});                                      // MADCTL
  cmd(0xB2, {0x0C, 0x0C, 0x00, 0x33, 0x33});              // FRMCTR2
  cmd(0x3A, {0x05});                                      // COLMOD: 16 bits a pixel
  cmd(0xB7, {0x14});                                      // GCTRL
  cmd(0xBB, {0x37});                                      // VCOMS
  cmd(0xC0, {0x2C});                                      // LCMCTRL
  cmd(0xC2, {0x01});                                      // VDVVRHEN
  cmd(0xC3, {0x12});                                      // VRHS
  cmd(0xC4, {0x20});                                      // VDVS
  cmd(0xD0, {0xA4, 0xA1});                                // PWCTRL1
  cmd(0xC6, {0x0F});                                      // FRCTRL2
  cmd(0xE0, {0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F, 0x54, 0x4C, 0x18, 0x0D, 0x0B, 0x1F, 0x23});   // GMCTRP1
  cmd(0xE1, {0xD0, 0x04, 0x0C, 0x11, 0x13, 0x2C, 0x3F, 0x44, 0x51, 0x2F, 0x1F, 0x1F, 0x20, 0x23});   // GMCTRN1
  cmd(0x21);                                              // INVON (an IPS panel)
  cmd(0x11); delay(10);                                   // SLPOUT
  cmd(0x29); delay(100);                                  // DISPON
}

}  // namespace

namespace {
// (1.15.1) the PWM chip that drives GPIO 13: the SoC's own (its device is .../pwm@7e20c000 on the Zero 2 W), found by
// name, not assumed to be pwmchip0 (another PWM driver may be numbered first)
std::string g_pwmChip = "/sys/class/pwm/pwmchip0";
bool g_pwm = false;
std::string g_pwmWhy;   // why the hardware PWM is not used (for the module page)
// (1.15.1) without the hardware PWM (no dtoverlay=pwm yet, or no reboot since): the brightness by software PWM on the
// GPIO line, 250 Hz, so the slider works at once instead of only on and off
std::thread g_soft;
std::mutex g_softMx;
std::condition_variable g_softCv;
std::atomic<int> g_duty{10000};   // (1.15.3) parts per 10000 (pihwDutyOf)
std::atomic<bool> g_softStop{false};
bool g_softOn = false;
void softLoop() {
  const long periodUs = 4000;
  while (!g_softStop.load()) {
    int d = g_duty.load();
    if (d <= 0 || d >= 10000) {
      setLine(g_bl, d >= 10000);
      std::unique_lock<std::mutex> lk(g_softMx);
      g_softCv.wait_for(lk, std::chrono::milliseconds(500), [&] { return g_softStop.load() || (g_duty.load() > 0 && g_duty.load() < 10000); });
      continue;
    }
    long on = periodUs * d / 10000;
    if (on < 2) on = 2;   // the shortest pulse the thread can make
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    auto addUs = [](struct timespec& ts, long us) {
      ts.tv_nsec += us * 1000;
      while (ts.tv_nsec >= 1000000000L) { ts.tv_nsec -= 1000000000L; ts.tv_sec++; }
    };
    for (int i = 0; i < 25 && !g_softStop.load() && g_duty.load() == d; i++) {   // 0.1 s, then the duty read again
      setLine(g_bl, true);
      addUs(t, on);
      clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, nullptr);
      setLine(g_bl, false);
      addUs(t, periodUs - on);
      clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, nullptr);
    }
  }
}
void softStart() {
  if (g_softOn) return;
  g_softStop = false;
  g_soft = std::thread(softLoop);
  g_softOn = true;
}
void softStopNow() {
  if (!g_softOn) return;
  g_softStop = true;
  g_softCv.notify_all();
  if (g_soft.joinable()) g_soft.join();
  g_softOn = false;
}
std::string readSmall(const std::string& p) {
  FILE* f = fopen(p.c_str(), "r");
  if (!f) return "";
  char b[256] = "";
  size_t n = fread(b, 1, sizeof b - 1, f);
  fclose(f);
  b[n] = 0;
  return b;
}
// the SoC PWM's chip: the pwmchipN whose device is the BCM283x PWM (7e20c000) with two channels; else pwmchip0
std::string findPwmChip() {
  const char* base = "/sys/class/pwm";
  DIR* d = opendir(base);
  if (!d) return "";
  std::string first, soc;
  while (struct dirent* e = readdir(d)) {
    if (strncmp(e->d_name, "pwmchip", 7) != 0) continue;
    std::string c = std::string(base) + "/" + e->d_name;
    if (atoi(readSmall(c + "/npwm").c_str()) < 2) continue;
    if (first.empty() || c < first) first = c;
    char tgt[512] = "";
    ssize_t n = readlink((c + "/device").c_str(), tgt, sizeof tgt - 1);
    if (n > 0) { tgt[n] = 0; if (strstr(tgt, "20c000") || strstr(tgt, "pwm@7e20c000")) soc = c; }
  }
  closedir(d);
  return soc.empty() ? first : soc;
}
bool writeStr(const std::string& p, const std::string& v) {
  FILE* f = fopen(p.c_str(), "w");
  if (!f) return false;
  bool ok = fputs(v.c_str(), f) >= 0;
  return fclose(f) == 0 && ok;
}
bool pwmUp() {
  g_pwmWhy.clear();
  std::string chip = findPwmChip();
  if (chip.empty()) {
    g_pwmWhy = pihwConfiguredPwm() ? "the PWM line is in config.txt but the kernel has no PWM yet: reboot the Pi once"
                                   : "no PWM line in config.txt yet (the module writes it; then reboot once)";
    return false;
  }
  g_pwmChip = chip;
  std::string d = chip + "/pwm1";
  if (access(d.c_str(), F_OK) != 0) {
    if (!writeStr(chip + "/export", "1")) {
      g_pwmWhy = std::string("could not export PWM channel 1 of ") + chip + ": " + strerror(errno) +
                 (errno == EACCES ? " (the zigmon-gw user is not in the gpio group, or the udev rule for /sys/class/pwm is missing)" : "");
      return false;
    }
    for (int i = 0; i < 20 && access((d + "/period").c_str(), W_OK) != 0; i++) delay(50);   // udev sets the group
  }
  // the period first (duty 0), then on: with the old period a new one shorter than the duty is refused
  writeStr(d + "/enable", "0");
  writeStr(d + "/duty_cycle", "0");
  if (!writeStr(d + "/period", "1000000") || !writeStr(d + "/duty_cycle", "0") || !writeStr(d + "/enable", "1")) {
    g_pwmWhy = std::string("PWM channel 1 of ") + chip + " refused its settings: " + strerror(errno);
    return false;
  }
  return true;
}
}  // namespace
bool pihwOpen(int yGpio, char* why, size_t cap) {
  pihwClose();
  const char* f = getenv("ZGW_PI_FAKE");
  g_fake = f && *f ? f : "";
  if (fake()) {
    std::string p = g_fake + "/buttons";
    g_fakeFd = open(p.c_str(), O_RDONLY | O_CREAT | O_NONBLOCK | O_CLOEXEC, 0644);
    if (g_fakeFd >= 0) lseek(g_fakeFd, 0, SEEK_END);   // a reopen (another Y pin) does not replay the presses before it
    g_fakeLine.clear();
    g_open = true;
    return true;
  }
  g_chip = open("/dev/gpiochip0", O_RDWR | O_CLOEXEC);
  if (g_chip < 0) {
    int e = errno;
    if (e == EACCES) snprintf(why, cap, "permission denied on /dev/gpiochip0: the zigmon-gw user is not in the gpio group (sudo usermod -aG gpio zigmon-gw, then restart)");
    else snprintf(why, cap, "no /dev/gpiochip0 (%s)", strerror(e));
    return false;
  }
  // Y is GPIO 24 (GPIO 20 only on the boards from before 23 Jan 2020). Never both: GPIO 20 is also I2S's PCM_DIN, which
  // the DAC's overlay (hifiberry-dac) holds, so asking for it fails the whole request (EBUSY).
  unsigned btns[5] = {5, 6, 16, 24, 20};
  int nb = 4;
  if (yGpio == 20) btns[3] = 20;
  {
    struct gpiochip_info ci;
    memset(&ci, 0, sizeof ci);
    if (ioctl(g_chip, GPIO_GET_CHIPINFO_IOCTL, &ci) == 0) LOGI(MOD, "GPIO: /dev/gpiochip0 is %s (%s, %u lines)", ci.name, ci.label, ci.lines);
  }
  g_in = requestLines(btns, nb, false, true, "zigmon-gw buttons");
  int eIn = errno;
  if (g_in < 0) {   // the kernel may refuse the debounce: again without it
    g_in = requestLines(btns, nb, false, true, "zigmon-gw buttons", false);
    eIn = errno;
  }
  unsigned dc = 9, bl = 13;
  g_dc = requestLines(&dc, 1, true, false, "zigmon-gw lcd dc");
  int eDc = errno;
  // the backlight: PWM when the overlay gave GPIO 13 to it (then the line is the PWM's, not ours), else the GPIO line
  g_pwm = pwmUp();
  if (g_pwm) LOGI(MOD, "backlight: hardware PWM on GPIO 13 (%s, brightness in steps of 1 %%)", g_pwmChip.c_str());
  else LOGI(MOD, "backlight: software PWM on GPIO 13 (%s)", g_pwmWhy.c_str());
  g_bl = g_pwm ? -2 : requestLines(&bl, 1, true, false, "zigmon-gw lcd bl");
  int eBl = errno;
  const char* sd = spiDev();
  g_spi = open(sd, O_RDWR | O_CLOEXEC);
  int eSpi = errno;
  char who[48];
  LOGI(MOD, "GPIO: buttons %s, D/C (9) %s, backlight (13) %s; %s %s", g_in >= 0 ? "taken" : strerror(eIn), g_dc >= 0 ? "taken" : strerror(eDc),
       g_bl >= 0 ? "taken" : strerror(eBl), sd, g_spi >= 0 ? "open" : strerror(eSpi));
  if (g_in < 0 || g_dc < 0 || g_bl == -1 || g_spi < 0) {
    if (g_dc < 0) snprintf(why, cap, "GPIO 9 (the display's D/C): %s%s", strerror(eDc), lineUser(9, who, sizeof who));
    else if (g_bl == -1) snprintf(why, cap, "GPIO 13 (the backlight): %s%s", strerror(eBl), lineUser(13, who, sizeof who));
    else if (g_in < 0) {
      int busy = -1;
      for (int i = 0; i < nb && busy < 0; i++) if (lineUser(btns[i], who, sizeof who)[0]) busy = (int)btns[i];
      if (busy >= 0) snprintf(why, cap, "GPIO %d (a button): %s%s", busy, strerror(eIn), who);
      else snprintf(why, cap, "the buttons' GPIO 5, 6, 16, 20/24: %s", strerror(eIn));
    } else if (eSpi == ENOENT) snprintf(why, cap, "no %s: SPI is off (the module writes its lines to config.txt; reboot once)", sd);
    else if (eSpi == EACCES) snprintf(why, cap, "permission denied on %s: the zigmon-gw user is not in the spi group", sd);
    else snprintf(why, cap, "%s: %s", sd, strerror(eSpi));
    pihwClose();
    return false;
  }
  uint8_t mode = SPI_MODE_0, bits = 8;
  uint32_t speed = 40000000;
  ioctl(g_spi, SPI_IOC_WR_MODE, &mode);
  ioctl(g_spi, SPI_IOC_WR_BITS_PER_WORD, &bits);
  ioctl(g_spi, SPI_IOC_WR_MAX_SPEED_HZ, &speed);
  for (int i = 0; i < 5; i++) g_btnGpio[i] = (int)btns[i < nb ? i : 0];
  if (nb == 4) g_btnGpio[4] = -1;
  uint32_t got = 0;
  ioctl(g_spi, SPI_IOC_RD_MAX_SPEED_HZ, &got);
  LOGI(MOD, "SPI: %s mode 0, %lu Hz; the ST7789 started", sd, (unsigned long)got);
  panelInit();
  if (!g_pwm && g_bl >= 0) softStart();
  g_open = true;
  return true;
}
void pihwClose() {
  softStopNow();
  if (g_bl == -2) g_bl = -1;
  for (int* fd : {&g_in, &g_dc, &g_bl, &g_spi, &g_chip, &g_fakeFd}) if (*fd >= 0) { close(*fd); *fd = -1; }
  g_open = false;
}
bool pihwOpened() { return g_open; }

bool pihwButton(int* btn, bool* down, int timeoutMs) {
  if (!g_open) { delay(timeoutMs); return false; }
  if (fake()) {
    unsigned long t0 = millis();
    for (;;) {
      char c;
      while (::read(g_fakeFd, &c, 1) == 1) {
        if (c != '\n') { g_fakeLine += c; continue; }
        std::string l = g_fakeLine;
        g_fakeLine.clear();
        if (l.size() >= 3 && strchr("abxy", l[0])) {
          *btn = (int)(strchr("abxy", l[0]) - "abxy");
          *down = l[2] == '1';
          return true;
        }
      }
      if (millis() - t0 >= (unsigned long)timeoutMs) return false;
      delay(10);
    }
  }
  struct pollfd p = {g_in, POLLIN, 0};
  if (poll(&p, 1, timeoutMs) <= 0) return false;
  struct gpio_v2_line_event ev;
  if (::read(g_in, &ev, sizeof ev) != (ssize_t)sizeof ev) return false;
  int b = -1;
  for (int i = 0; i < 5; i++)
    if (g_btnGpio[i] >= 0 && (unsigned)g_btnGpio[i] == ev.offset) b = i == 4 ? 3 : i;
  if (b < 0) return false;
  *btn = b;
  *down = ev.id == GPIO_V2_LINE_EVENT_FALLING_EDGE;   // active low
  return true;
}

// (Pi) the backlight's brightness: GPIO 13 is PWM0 channel 1 with dtoverlay=pwm,pin=13,func=4 (the helper writes it):
// /sys/class/pwm/pwmchip0/pwm1 at 1 kHz, the duty cycle the level (Raspberry Pi OS's udev rule gives the gpio group
// the pwm files). Without it: on or off on the GPIO line.
// (1.15.1) without it, software PWM on the line: the brightness works either way
bool pihwPwm() { return pihwBacklightMode()[0] != 'o'; }
const char* pihwBacklightMode() {
  if (fake()) return access((g_fake + "/pwm").c_str(), F_OK) == 0 ? "pwm" : "soft";
  if (!g_open) return "off";
  return g_pwm ? "pwm" : g_softOn ? "soft" : "onoff";
}
const char* pihwPwmProblem() { return g_pwm ? "" : g_pwmWhy.c_str(); }
void pihwBacklightLevel(int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  if (fake()) {
    std::string p = g_fake + "/backlight";
    FILE* f = fopen(p.c_str(), "w");
    if (f) { fprintf(f, pct ? "1 %d\n" : "0\n", pct); fclose(f); }
    return;
  }
  if (g_pwm) {
    writeStr(g_pwmChip + "/pwm1/duty_cycle", std::to_string(pihwDutyOf(pct) * 100));   // ns of the 1 ms period
    return;
  }
  if (g_softOn) {
    g_duty = (int)pihwDutyOf(pct);
    g_softCv.notify_all();
    return;
  }
  setLine(g_bl, pct > 0);
}
void pihwBacklight(bool on) { pihwBacklightLevel(on ? 100 : 0); }

bool pihwFlush(const uint16_t* fb, int rotation) {
  if (!g_open) return false;
  static std::vector<uint8_t> out(240 * 240 * 2);
  for (int y = 0; y < 240; y++)
    for (int x = 0; x < 240; x++) {
      int sx = x, sy = y;   // the panel's (x, y) shows the frame's (sx, sy)
      if (rotation == 90) { sx = y; sy = 239 - x; }
      else if (rotation == 180) { sx = 239 - x; sy = 239 - y; }
      else if (rotation == 270) { sx = 239 - y; sy = x; }
      uint16_t c = fb[sy * 240 + sx];
      out[(y * 240 + x) * 2] = (uint8_t)(c >> 8);
      out[(y * 240 + x) * 2 + 1] = (uint8_t)c;
    }
  if (fake()) {
    std::string p = g_fake + "/frame.rgb565", tmp = p + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    fwrite(out.data(), 1, out.size(), f);
    fclose(f);
    rename(tmp.c_str(), p.c_str());
    return true;
  }
  cmd(0x2A, {0, 0, 0, 239});   // CASET
  cmd(0x2B, {0, 0, 0, 239});   // RASET
  cmd(0x2C);                   // RAMWR
  setLine(g_dc, true);
  return spiWrite(out.data(), out.size());
}

bool pihwDacCard() {
  const char* f = getenv("ZGW_PI_FAKE");
  std::string p = f && *f ? std::string(f) + "/asound-cards" : "/proc/asound/cards";
  FILE* fp = fopen(p.c_str(), "r");
  if (!fp) return false;
  char b[4096];
  size_t n = fread(b, 1, sizeof b - 1, fp);
  fclose(fp);
  b[n] = 0;
  return strstr(b, "hifiberry") || strstr(b, "HifiBerry") || strstr(b, "sndrpihifiberry");
}
// The display's SPI device: CE1 (GPIO 7), /dev/spidev0.1. GPIO 9, the ST7789's D/C pin, is SPI0's MISO: with the plain
// dtparam=spi=on the SPI driver holds it and the kernel refuses it to us (EBUSY); zigmon-gw-helper writes
// dtoverlay=spi0-2cs,no_miso instead, which leaves it free.
bool pihwSpiPresent() {
  const char* f = getenv("ZGW_PI_FAKE");
  if (f && *f) return true;
  return access("/dev/spidev0.1", F_OK) == 0;
}
// the backlight's PWM line too (written since pre4)
bool pihwConfiguredPwm() {
  const char* f = getenv("ZGW_PI_FAKE");
  std::string p = f && *f ? std::string(f) + "/config.txt"
                          : access("/boot/firmware/config.txt", F_OK) == 0 ? "/boot/firmware/config.txt" : "/boot/config.txt";
  FILE* fp = fopen(p.c_str(), "r");
  if (!fp) return false;
  char line[256];
  bool pwm = false;
  while (fgets(line, sizeof line, fp))
    if (!strncmp(line, "dtoverlay=pwm,pin=13,func=4", 27)) pwm = true;
  fclose(fp);
  return pwm;
}
bool pihwConfigured() {
  const char* f = getenv("ZGW_PI_FAKE");
  // Bookworm and Trixie: /boot/firmware; older images: /boot
  std::string p = f && *f ? std::string(f) + "/config.txt"
                          : access("/boot/firmware/config.txt", F_OK) == 0 ? "/boot/firmware/config.txt" : "/boot/config.txt";
  FILE* fp = fopen(p.c_str(), "r");
  if (!fp) return false;
  char line[256];
  bool dac = false, spi = false;
  while (fgets(line, sizeof line, fp)) {
    if (!strncmp(line, "dtoverlay=hifiberry-dac", 23)) dac = true;
    if (!strncmp(line, "dtoverlay=spi0-2cs,no_miso", 26)) spi = true;
  }
  fclose(fp);
  return dac && spi;
}
