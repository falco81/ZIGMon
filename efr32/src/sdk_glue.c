/* ZIGMon radio - what the RAIL library links against that a full SLC project would get from SDK
 * services this firmware leaves out.
 *
 *  - sl_gpio_set_pin / sl_gpio_clear_pin: RAIL's packet trace (PTI) code drives pins with them.
 *    PTI is never configured here; they are implemented on emlib anyway, as the SDK's GPIO driver
 *    does (platform/driver/gpio: a port and a pin).
 *  - (1.0.1) sl_gpio_set_pin_mode: RAIL_ConfigAntenna's code (an RF switch's pins, none here) calls it; the mode
 *    numbers are the GPIO's own (as em_gpio's GPIO_Mode_TypeDef).
 *  - _write, _read, _close, _lseek: newlib-nano's stubs that --specs=nosys.specs would bring in
 *    with a link warning each; nothing here does file I/O. */
#include <stdbool.h>
#include <stdint.h>

#include "em_gpio.h"

typedef struct {
  uint8_t port;
  uint8_t pin;
} zr_sl_gpio_t;

uint32_t sl_gpio_set_pin(const zr_sl_gpio_t* gpio);
uint32_t sl_gpio_clear_pin(const zr_sl_gpio_t* gpio);
uint32_t sl_gpio_set_pin_mode(const zr_sl_gpio_t* gpio, unsigned mode, bool output_value);
int _write(int fd, const char* p, int n);
int _read(int fd, char* p, int n);
int _close(int fd);
int _lseek(int fd, int off, int whence);

uint32_t sl_gpio_set_pin(const zr_sl_gpio_t* gpio) {
  GPIO_PinOutSet((GPIO_Port_TypeDef)gpio->port, gpio->pin);
  return 0;
}

uint32_t sl_gpio_clear_pin(const zr_sl_gpio_t* gpio) {
  GPIO_PinOutClear((GPIO_Port_TypeDef)gpio->port, gpio->pin);
  return 0;
}

uint32_t sl_gpio_set_pin_mode(const zr_sl_gpio_t* gpio, unsigned mode, bool output_value) {
  GPIO_PinModeSet((GPIO_Port_TypeDef)gpio->port, gpio->pin, (GPIO_Mode_TypeDef)mode, output_value ? 1u : 0u);
  return 0;
}

int _write(int fd, const char* p, int n) { (void)fd; (void)p; return n; }
int _read(int fd, char* p, int n) { (void)fd; (void)p; (void)n; return 0; }
int _close(int fd) { (void)fd; return -1; }
int _lseek(int fd, int off, int whence) { (void)fd; (void)off; (void)whence; return 0; }
