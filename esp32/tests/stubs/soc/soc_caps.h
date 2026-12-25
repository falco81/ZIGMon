// stub: soc_caps.h (the parts used)
#pragma once
#if defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32C3)
#define SOC_TEMP_SENSOR_SUPPORTED 1
#endif
// (1.12.0) the I2S controllers (the audio module): one on the C5, two on the S3, the classic ESP32
#if defined(CONFIG_IDF_TARGET_ESP32C5) || defined(CONFIG_IDF_TARGET_ESP32C3)
#define SOC_I2S_NUM 1
#else
#define SOC_I2S_NUM 2
#endif
