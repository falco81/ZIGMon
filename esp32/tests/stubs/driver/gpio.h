#pragma once
// Host stub of ESP-IDF's driver/gpio.h: the calls the sketch makes (line levels for the EFR32 diagnostics)
typedef int gpio_num_t;
#define GPIO_NUM_NC (-1)   // (1.12.0) i2s_std.h's I2S_GPIO_UNUSED
typedef enum { GPIO_PULLUP_ONLY, GPIO_PULLDOWN_ONLY, GPIO_PULLUP_PULLDOWN, GPIO_FLOATING } gpio_pull_mode_t;
static inline int gpio_set_pull_mode(gpio_num_t, gpio_pull_mode_t) { return 0; }
static inline int gpio_get_level(gpio_num_t) { return 1; }
