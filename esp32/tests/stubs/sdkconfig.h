// stub: the target comes from -DCONFIG_IDF_TARGET_<X>=1 (tests/run.sh)
#pragma once
#define CONFIG_BT_ENABLED 1
#if defined(CONFIG_IDF_TARGET_ESP32S3)
#define CONFIG_IDF_TARGET "esp32s3"
// Arduino's S3 build with PSRAM; -DSTUB_NO_PSRAM_STACKS checks the other branch.
#define CONFIG_SPIRAM 1
#if !defined(STUB_NO_PSRAM_STACKS)
#define CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY 1
#endif
#elif defined(CONFIG_IDF_TARGET_ESP32C5)
#define CONFIG_IDF_TARGET "esp32c5"
// (1.7.4) Arduino's C5 build: single core, PSRAM, stacks allowed in it
#define CONFIG_FREERTOS_UNICORE 1
#define CONFIG_SPIRAM 1
#define CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY 1
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
#define CONFIG_IDF_TARGET "esp32c3"
#define CONFIG_FREERTOS_UNICORE 1
#else
#define CONFIG_IDF_TARGET "esp32"
#endif
// (Ethernet) the core's ESP-IDF has the W5500 driver; -DSTUB_NO_ETH=1 checks a core without it
#if !defined(STUB_NO_ETH)
#define CONFIG_ETH_ENABLED 1
#define CONFIG_ETH_SPI_ETHERNET_W5500 1
#endif
// (1.3.0) the core's prebuilt libs keep a core dump in flash (ELF, CRC32)
#ifndef CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
#define CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH 1
#define CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF 1
#endif
