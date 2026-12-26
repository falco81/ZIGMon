// (Pi) The Pirate Audio HAT's buttons and display on Linux: the GPIO character device (v2 uAPI: lines asked for as
// inputs with pull-ups and both edges, or outputs), spidev for the ST7789 (Pimoroni's st7789 library's start-up
// sequence), and a fake for the tests (ZGW_PI_FAKE). See include/linux_pihw.h.
#include <Arduino.h>

#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/spi/spidev.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstring>
#include <string>
#include <vector>

#include "linux_pihw.h"

namespace {

int g_chip = -1, g_in = -1, g_dc = -1, g_bl = -1, g_spi = -1;
bool g_open = false;
std::string g_fake;
int g_fakeFd = -1;
std::string g_fakeLine;
int g_btnGpio[5] = {5, 6, 16, 24, 20};   // the fifth: Y on the older boards

bool fake() { return !g_fake.empty(); }

int requestLines(const unsigned* offs, int n, bool out, bool pullUp, const char* label) {
  struct gpio_v2_line_request r;
  memset(&r, 0, sizeof r);
  for (int i = 0; i < n; i++) r.offsets[i] = offs[i];
  r.num_lines = (unsigned)n;
  snprintf(r.consumer, sizeof r.consumer, "%s", label);
  r.config.flags = out ? GPIO_V2_LINE_FLAG_OUTPUT
                       : (GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_RISING | GPIO_V2_LINE_FLAG_EDGE_FALLING |
                          (pullUp ? GPIO_V2_LINE_FLAG_BIAS_PULL_UP : 0));
  if (!out) {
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

bool pihwOpen(int yGpio, char* why, size_t cap) {
  pihwClose();
  const char* f = getenv("ZGW_PI_FAKE");
  g_fake = f && *f ? f : "";
  if (fake()) {
    std::string p = g_fake + "/buttons";
    g_fakeFd = open(p.c_str(), O_RDONLY | O_CREAT | O_NONBLOCK | O_CLOEXEC, 0644);
    g_open = true;
    return true;
  }
  g_chip = open("/dev/gpiochip0", O_RDWR | O_CLOEXEC);
  if (g_chip < 0) { snprintf(why, cap, "no /dev/gpiochip0 (is the zigmon-gw user in the gpio group?)"); return false; }
  unsigned btns[5] = {5, 6, 16, 24, 20};
  int nb = yGpio == 24 ? 4 : yGpio == 20 ? 4 : 5;
  if (yGpio == 20) btns[3] = 20;
  g_in = requestLines(btns, nb, false, true, "zigmon-gw buttons");
  unsigned dc = 9, bl = 13;
  g_dc = requestLines(&dc, 1, true, false, "zigmon-gw lcd dc");
  g_bl = requestLines(&bl, 1, true, false, "zigmon-gw lcd bl");
  g_spi = open("/dev/spidev0.1", O_RDWR | O_CLOEXEC);
  if (g_in < 0 || g_dc < 0 || g_bl < 0 || g_spi < 0) {
    snprintf(why, cap, "%s", g_spi < 0 ? "no /dev/spidev0.1 (SPI off? the module's switch turns it on: reboot once)"
                                       : "the HAT's GPIO lines could not be had (another program uses them?)");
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
  panelInit();
  g_open = true;
  return true;
}
void pihwClose() {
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

void pihwBacklight(bool on) {
  if (fake()) {
    std::string p = g_fake + "/backlight";
    FILE* f = fopen(p.c_str(), "w");
    if (f) { fputs(on ? "1\n" : "0\n", f); fclose(f); }
    return;
  }
  setLine(g_bl, on);
}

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
bool pihwConfigured() {
  const char* f = getenv("ZGW_PI_FAKE");
  std::string p = f && *f ? std::string(f) + "/config.txt" : "/boot/firmware/config.txt";
  FILE* fp = fopen(p.c_str(), "r");
  if (!fp) return false;
  char line[256];
  bool dac = false;
  while (fgets(line, sizeof line, fp))
    if (!strncmp(line, "dtoverlay=hifiberry-dac", 23)) dac = true;
  fclose(fp);
  return dac;
}
