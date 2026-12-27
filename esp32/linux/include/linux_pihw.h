// (Pi) The Pimoroni Pirate Audio HAT's hardware for the pirateaudio module: its four buttons (GPIO 5, 6, 16 and 24 or
// 20, active low, through the kernel's GPIO character device), its ST7789 240x240 display (SPI0 CE1 = /dev/spidev0.1,
// D/C GPIO 9, backlight GPIO 13) and whether the HAT's DAC is there (an ALSA card from dtoverlay=hifiberry-dac).
// Tests: ZGW_PI_FAKE=<dir> - the frames go to <dir>/frame.rgb565 (240x240, big-endian, as the panel takes them), the
// backlight to <dir>/backlight, and button edges are read from <dir>/buttons ("a 1", "a 0" lines appended).
#pragma once
#include <cmath>
#include <stddef.h>
#include <stdint.h>

bool pihwOpen(int yGpio, char* why, size_t cap);   // the display and the buttons; yGpio 24 or 20 (0 = both, either works)
void pihwClose();
bool pihwOpened();
// the next button edge (0..3 = a, b, x, y), waiting up to timeoutMs; false = none
bool pihwButton(int* btn, bool* down, int timeoutMs);
void pihwBacklight(bool on);
// (1.15.3) the backlight's duty for a brightness, in parts per 10000: a perceptual curve (gamma 2.4), so the low end
// goes down to barely lit and every step looks alike; 1 % lit is never 0 (0 is off), 100 % is full
inline long pihwDutyOf(int pct) {
  if (pct <= 0) return 0;
  if (pct >= 100) return 10000;
  long d = (long)(std::pow(pct / 100.0, 2.4) * 10000.0 + 0.5);
  return d < 4 ? 4 : d;
}
void pihwBacklightLevel(int pct);   // 0-100: PWM when GPIO 13 is the PWM's (dtoverlay=pwm,pin=13,func=4), else on/off
bool pihwPwm();                     // the brightness can be set (hardware or software PWM), not only on and off
const char* pihwBacklightMode();    // (1.15.1) "pwm" (GPIO 13 the SoC's PWM), "soft" (PWM by a thread on the line), "onoff", "off"
const char* pihwPwmProblem();       // why the hardware PWM is not used ("" when it is)
// the frame: 240x240 RGB565 (host order), turned by rotation (0, 90, 180, 270) on the way to the panel
bool pihwFlush(const uint16_t* fb, int rotation);
// the HAT's DAC as an ALSA card, and its lines in config.txt
bool pihwDacCard();
bool pihwConfigured();   // the lines zigmon-gw-helper writes (with SPI's MISO freed for the D/C pin)
bool pihwConfiguredPwm();   // and the backlight's PWM line (dtoverlay=pwm,pin=13,func=4)
bool pihwSpiPresent();   // the display's SPI device, /dev/spidev0.1
