// stub: ESP-IDF 5 esp_bt.h (the classic ESP32's controller)
#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef enum { ESP_BT_MODE_IDLE = 0, ESP_BT_MODE_BLE = 1, ESP_BT_MODE_CLASSIC_BT = 2, ESP_BT_MODE_BTDM = 3 } esp_bt_mode_t;
esp_err_t esp_bt_controller_mem_release(esp_bt_mode_t mode);
// (1.12.0) the audio module's Bluetooth Classic
typedef struct { uint8_t mode; uint16_t controller_task_stack_size; } esp_bt_controller_config_t;
#define BT_CONTROLLER_INIT_CONFIG_DEFAULT() {ESP_BT_MODE_BTDM, 4096}
typedef enum { ESP_BT_CONTROLLER_STATUS_IDLE = 0, ESP_BT_CONTROLLER_STATUS_INITED, ESP_BT_CONTROLLER_STATUS_ENABLED } esp_bt_controller_status_t;
esp_err_t esp_bt_controller_init(esp_bt_controller_config_t* cfg);
esp_err_t esp_bt_controller_enable(esp_bt_mode_t mode);
esp_bt_controller_status_t esp_bt_controller_get_status(void);
