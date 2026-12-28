// stub: espcoredump (the summary)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#if defined(CONFIG_IDF_TARGET_ESP32C3)
typedef struct { uint8_t stackdump[1024]; uint32_t dump_size; } esp_core_dump_bt_info_t;
typedef struct { uint32_t mstatus, mtvec, mcause, mtval, ra, sp; uint32_t exc_a[8]; } esp_core_dump_summary_extra_info_t;
#else
typedef struct { uint32_t bt[16]; uint32_t depth; bool corrupted; } esp_core_dump_bt_info_t;
typedef struct { uint32_t exc_cause; uint32_t exc_vaddr; uint32_t exc_a[16]; uint32_t epcx[7]; uint8_t epcx_reg_bits; } esp_core_dump_summary_extra_info_t;
#endif
typedef struct {
  uint32_t exc_tcb;
  char exc_task[16];
  uint32_t exc_pc;
  esp_core_dump_bt_info_t exc_bt_info;
  uint32_t core_dump_version;
  uint8_t app_elf_sha256[16];
  esp_core_dump_summary_extra_info_t ex_info;
} esp_core_dump_summary_t;
esp_err_t esp_core_dump_image_check(void);
esp_err_t esp_core_dump_image_get(size_t* out_addr, size_t* out_size);
esp_err_t esp_core_dump_image_erase(void);
esp_err_t esp_core_dump_get_panic_reason(char* reason_buffer, size_t buffer_size);
esp_err_t esp_core_dump_get_summary(esp_core_dump_summary_t* summary);
