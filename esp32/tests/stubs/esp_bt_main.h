// stub: ESP-IDF 5 esp_bt_main.h (Bluedroid's start)
#pragma once
#include "esp_err.h"
typedef enum { ESP_BLUEDROID_STATUS_UNINITIALIZED = 0, ESP_BLUEDROID_STATUS_INITIALIZED, ESP_BLUEDROID_STATUS_ENABLED } esp_bluedroid_status_t;
esp_bluedroid_status_t esp_bluedroid_get_status(void);
esp_err_t esp_bluedroid_init(void);
esp_err_t esp_bluedroid_enable(void);
