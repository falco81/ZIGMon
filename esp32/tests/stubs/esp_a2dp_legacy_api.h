// stub: ESP-IDF 5 esp_a2dp_legacy_api.h (PCM in and out, Bluedroid's own SBC codec)
#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef void (*esp_a2d_sink_data_cb_t)(const uint8_t* buf, uint32_t len);
typedef int32_t (*esp_a2d_source_data_cb_t)(uint8_t* buf, int32_t len);
esp_err_t esp_a2d_sink_register_data_callback(esp_a2d_sink_data_cb_t callback);
esp_err_t esp_a2d_source_register_data_callback(esp_a2d_source_data_cb_t callback);
