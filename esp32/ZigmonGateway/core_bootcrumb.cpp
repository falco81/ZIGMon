// ZIGMon Gateway - boot crumbs, the hardware watchdog and rescue mode (core_bootcrumb.h).
#include "core_bootcrumb.h"

#include <esp_system.h>

#include "core_log.h"
#include "gw_config.h"

#if GW_IS_PICO
#include <FreeRTOS.h>
#include <hardware/structs/watchdog.h>
#include <hardware/watchdog.h>
#include <task.h>

#include "pico_platform.h"
#endif

namespace gw {
namespace bootcrumb {

namespace {
Crumbs g_c;                      // this start's crumbs (written through to the scratch registers on the Pico)
Decision g_d;                    // what begin() decided
bool g_valid = false;            // the last start's crumbs were there
const char* g_how = "power on";  // how the last start ended
volatile uint32_t g_beat = 0;    // millis() of the last step
volatile bool g_setupDone = false;
bool g_stable = false;
uint32_t g_setupMs = 0;
bool g_watchdog = false;
char g_sum[260];
char g_crash[96];                // (Pico) what the crash handler kept: "a hard fault at 0x...", "a stack overflow in ..."

#if GW_IS_PICO
const uint32_t WD_MS = 8000;             // the hardware watchdog
const uint32_t STEP_SETUP_MS = 90000;    // the longest one setup() step may take (the first start's key pair, Wi-Fi)
const uint32_t STEP_LOOP_MS = 60000;     // the longest one loop() step may take
void put() {
  watchdog_hw->scratch[0] = packW0(g_c);
  watchdog_hw->scratch[1] = g_c.skip;
}
// Feeds the watchdog while the main task moves. Its tick waits stop with a core stuck in a fault handler (the kernel's
// lock held, or core 0's tick gone), so a crash resets in about 8 s; a step that hangs, after STEP_*_MS.
void feeder(void*) {
  for (;;) {
    gwPicoFed();   // (1.16.3) the freeze watch: this task still runs
    uint32_t lim = g_setupDone ? STEP_LOOP_MS : STEP_SETUP_MS;
    if (millis() - g_beat < lim) watchdog_update();
    vTaskDelay(pdMS_TO_TICKS(500));
  }
}
#else
void put() {}
#endif

StartKind kindOf(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_SW: g_how = "a restart"; return SK_SOFTWARE;
    case ESP_RST_PANIC: g_how = "a crash (panic)"; return SK_CRASH;
    case ESP_RST_INT_WDT: g_how = "the interrupt watchdog"; return SK_CRASH;
    case ESP_RST_TASK_WDT: g_how = "the task watchdog"; return SK_CRASH;
    case ESP_RST_WDT: g_how = "the watchdog (a hang or a crash)"; return SK_CRASH;
    case ESP_RST_EXT: g_how = "the reset pin"; return SK_POWER;
    case ESP_RST_BROWNOUT: g_how = "a brown-out"; return SK_POWER;
    default: g_how = "power on"; return SK_POWER;
  }
}

void buildSummary() {
  g_sum[0] = 0;
  size_t u = 0;
  if (g_d.stoppedAt)
    u = (size_t)snprintf(g_sum, sizeof g_sum, "the last start stopped at %s (%s%s%s; %u in a row)", stageName(g_d.stoppedAt),
                         g_how, g_crash[0] ? ": " : "", g_crash, (unsigned)g_d.repeat);
  else if (g_crash[0])
    u = (size_t)snprintf(g_sum, sizeof g_sum, "the last start ended by %s", g_crash);
  if (u >= sizeof g_sum) u = sizeof g_sum - 1;
  if (g_c.skip && u < sizeof g_sum) {
    char names[120];
    skippedNames(g_c.skip, names, sizeof names);
    snprintf(g_sum + u, sizeof g_sum - u, "%sRESCUE MODE: skipped %s (`boot normal` or a power cycle leaves it)",
             u ? "; " : "", names);
  }
}
}  // namespace

void begin() {
  static bool done = false;   // (Pico) called again by setup() in its own task
  if (done) return;
  done = true;
  g_beat = millis();
#if GW_IS_PICO
  Crumbs last;
  g_valid = unpack(watchdog_hw->scratch[0], watchdog_hw->scratch[1], &last);
  StartKind k = kindOf(esp_reset_reason());
  g_d = onStart(g_valid, last, k);
  uint32_t ck = 0, pc = 0, lr = 0;
  char task[32];
  if (gwPicoLastCrash(&ck, &pc, &lr, task, sizeof task) && k == SK_CRASH) {
    if (ck == GW_PICO_CRASH_STACK) snprintf(g_crash, sizeof g_crash, "a stack overflow in the task \"%s\"", task);
    else if (ck == GW_PICO_CRASH_HANG)
      snprintf(g_crash, sizeof g_crash, "a freeze of %lu ms: the cores ran \"%s\"", (unsigned long)pc, task);
    else if (ck == GW_PICO_CRASH_PANIC) snprintf(g_crash, sizeof g_crash, "a panic \"%s\" called from 0x%08lx", task, (unsigned long)lr);
    else snprintf(g_crash, sizeof g_crash, "a hard fault at pc 0x%08lx, lr 0x%08lx", (unsigned long)pc, (unsigned long)lr);
  }
  g_c = g_d.now;
  put();
  // pause_on_debug: a debugger's halt does not reset it
  watchdog_enable(WD_MS, true);
  g_watchdog = true;
  TaskHandle_t h = nullptr;
  xTaskCreate(feeder, "wdfeed", 1024, nullptr, configMAX_PRIORITIES - 3, &h);   // bytes (zgw_pico.h); on either core
  gwPicoHangWatch();
#else
  kindOf(esp_reset_reason());
#endif
  buildSummary();
}

void stage(uint8_t s) {
  g_beat = millis();
  if (g_c.cur == s) return;
  g_c.cur = s;
  put();
#if GW_IS_PICO
  if (!g_setupDone) {   // (Pico) how far a start gets, on the USB console even when nothing else comes out
    Serial.printf("[boot %lu ms] %s\r\n", (unsigned long)millis(), stageName(s));
    Serial.flush();
  }
#endif
}

bool skipped(uint8_t s) { return isSetupStage(s) && (g_c.skip >> s & 1u); }
bool rescue() { return g_c.skip != 0; }

void report() {
  if (g_sum[0]) {
    Serial.printf("\r\n*** %s\r\n", g_sum);
    Serial.flush();
    LOGW("boot", "%s", g_sum);
  }
  if (g_watchdog) LOGI("boot", "the hardware watchdog is on (8 s; one step of the start may take 90 s, of the loop 60 s)");
}

void setupDone() {
  g_setupMs = millis();
  g_setupDone = true;
#if GW_IS_PICO
  Serial.printf("[boot %lu ms] setup done%s\r\n", (unsigned long)g_setupMs, g_c.skip ? " (RESCUE MODE: see `boot`)" : "");
  Serial.flush();
#endif
}

void loop() {
  if (g_stable || millis() - g_setupMs < 60000) return;
  g_stable = true;
  g_c.repeat = 0;   // this start ran: an old stop no longer counts toward rescue mode
  put();
}

void command(int argc, char** argv, Print& out) {
  if (argc >= 2 && strcmp(argv[1], "normal") == 0) {
    g_c = Crumbs();
    put();
    out.println("rescue mode left: restarting normally");
    out.flush();
    delay(100);
    esp_restart();
    return;
  }
#if GW_IS_PICO
  // tests of the watchdog itself: the main task stuck (reset after 60 s + 8 s) or a crash (the fault handler resets)
  if (argc >= 2 && strcmp(argv[1], "hang") == 0) {
    out.println("hanging the main task: the watchdog resets the gateway in about 70 s");
    out.flush();
    for (;;) {}
  }
  if (argc >= 2 && strcmp(argv[1], "fault") == 0) {
    out.println("crashing (a hard fault): the gateway resets at once and says so at its next start");
    out.flush();
    delay(200);
    __builtin_trap();
  }
#endif
  if (argc >= 2) {
    out.println("usage: boot | boot normal"
#if GW_IS_PICO
                " | boot hang | boot fault"
#endif
    );
    return;
  }
  out.printf("last start ended by %s%s\r\n", g_how, g_valid ? "" : " (no crumbs from it)");
  if (g_crash[0]) out.printf("  the crash:      %s\r\n", g_crash);
  if (g_d.stoppedAt) out.printf("  it stopped at:  %s (%u start(s) in a row stopped there)\r\n", stageName(g_d.stoppedAt), (unsigned)g_d.repeat);
  else out.println("  it did not stop at a step of the start (or nothing was kept)");
  if (g_c.skip) {
    char names[160];
    skippedNames(g_c.skip, names, sizeof names);
    out.printf("  RESCUE MODE:    skipped %s\r\n  `boot normal` (or a power cycle) starts normally again\r\n", names);
  } else {
    out.printf("  normal start; rescue mode comes after %u starts in a row stopped at the same step\r\n", (unsigned)RESCUE_AFTER);
  }
  out.printf("  now at:         %s; setup took %lu ms; watchdog %s\r\n", stageName(g_c.cur), (unsigned long)g_setupMs,
             g_watchdog ? "on (8 s)" : "not used on this board");
}

void toJson(JsonObject o) {
  o["last_reset"] = g_how;
  o["stopped_at"] = stageKey(g_d.stoppedAt);
  if (g_d.stoppedAt) o["stopped_at_name"] = stageName(g_d.stoppedAt);
  o["repeat"] = g_d.repeat;
  o["rescue"] = g_c.skip != 0;
  JsonArray a = o["skipped"].to<JsonArray>();
  for (uint8_t s = S_EARLY; s <= S_SETUP_LAST; s++)
    if (g_c.skip >> s & 1u) a.add(stageKey(s));
  o["stage"] = stageKey(g_c.cur);
  o["setup_ms"] = g_setupMs;
  o["watchdog"] = g_watchdog;
  if (g_crash[0]) o["crash"] = (const char*)g_crash;
#if GW_IS_PICO
  o["rtos_alloc_fails"] = gwPicoRtosAllocFails();
#endif
  if (g_sum[0]) o["summary"] = (const char*)g_sum;
}

const char* summary() { return g_sum; }

}  // namespace bootcrumb
}  // namespace gw
