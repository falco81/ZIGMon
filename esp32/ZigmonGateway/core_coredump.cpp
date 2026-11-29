// ZIGMon ESP32 Gateway - the core dump (see core_coredump.h).
#include "core_coredump.h"

#include "sdkconfig.h"

#if __has_include("esp_core_dump.h") && defined(CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH) && CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
#  include "esp_core_dump.h"
#  define GW_COREDUMP 1
#  if defined(CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF) && CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF
#    define GW_COREDUMP_SUMMARY 1
#  else
#    define GW_COREDUMP_SUMMARY 0
#  endif
#else
#  define GW_COREDUMP 0
#  define GW_COREDUMP_SUMMARY 0
#endif
#if __has_include("esp_app_desc.h")
#  include "esp_app_desc.h"
#endif

#include "core_log.h"
#include "core_partlogic.h"

namespace gw {
namespace coredump {

bool where(uint32_t* addr, uint32_t* len) {
#if GW_COREDUMP
  if (esp_core_dump_image_check() != ESP_OK) return false;
  size_t a = 0, n = 0;
  if (esp_core_dump_image_get(&a, &n) != ESP_OK || !n) return false;
  *addr = (uint32_t)a;
  *len = (uint32_t)n;
  return true;
#else
  (void)addr;
  (void)len;
  return false;
#endif
}

bool present() {
  uint32_t a, n;
  return where(&a, &n);
}

void toJson(JsonObject o) {
  uint32_t a = 0, n = 0;
  o["supported"] = GW_COREDUMP == 1;
  if (!where(&a, &n)) {
    o["present"] = false;
    return;
  }
  o["present"] = true;
  o["size"] = n;
#if GW_COREDUMP_SUMMARY
  esp_core_dump_summary_t* s = (esp_core_dump_summary_t*)calloc(1, sizeof(esp_core_dump_summary_t));
  if (!s) return;
  if (esp_core_dump_get_summary(s) == ESP_OK) {
    char task[17];
    memcpy(task, s->exc_task, 16);
    task[16] = 0;
    o["task"] = task;
    char pc[12];
    snprintf(pc, sizeof pc, "0x%08lx", (unsigned long)s->exc_pc);
    o["pc"] = pc;
#  if !(defined(CONFIG_IDF_TARGET_ARCH_RISCV) && CONFIG_IDF_TARGET_ARCH_RISCV) && !defined(CONFIG_IDF_TARGET_ESP32C3)
    o["cause"] = s->ex_info.exc_cause;
    o["cause_name"] = part::excCauseName(s->ex_info.exc_cause);
    char va[12];
    snprintf(va, sizeof va, "0x%08lx", (unsigned long)s->ex_info.exc_vaddr);
    o["vaddr"] = va;
    char bt[16 * 11 + 16];
    size_t depth = s->exc_bt_info.depth > 16 ? 16 : s->exc_bt_info.depth;
    part::backtraceText(s->exc_bt_info.bt, depth, s->exc_bt_info.corrupted, bt, sizeof bt);
    o["backtrace"] = bt;
    o["bt_corrupted"] = s->exc_bt_info.corrupted;
#  else
    o["cause"] = s->ex_info.mcause;
    char va[12];
    snprintf(va, sizeof va, "0x%08lx", (unsigned long)s->ex_info.mtval);
    o["vaddr"] = va;
    char ra[12];
    snprintf(ra, sizeof ra, "0x%08lx", (unsigned long)s->ex_info.ra);
    o["backtrace"] = ra;   // RISC-V: no backtrace on the device, the return address
#  endif
    char sha[17];
    memcpy(sha, s->app_elf_sha256, 16);
    sha[16] = 0;
    o["app_sha"] = sha;
    char mine[17] = "";
#  if __has_include("esp_app_desc.h")
    esp_app_get_elf_sha256(mine, sizeof mine);
#  endif
    o["ours"] = mine[0] && strncmp(mine, sha, 16) == 0;
  }
  free(s);
  char reason[200];
  if (esp_core_dump_get_panic_reason(reason, sizeof reason) == ESP_OK) {
    reason[sizeof reason - 1] = 0;
    o["reason"] = reason;
  }
#endif
}

int erase(String& err) {
#if GW_COREDUMP
  if (esp_core_dump_image_erase() != ESP_OK) {
    err = "could not erase the core dump";
    return 500;
  }
  LOGI("coredump", "cleared");
  return 0;
#else
  err = "this build keeps no core dump";
  return 409;
#endif
}

}  // namespace coredump
}  // namespace gw
