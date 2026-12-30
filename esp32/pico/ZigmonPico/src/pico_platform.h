// (Pico) What the platform layer shares between its files and with the gateway (as linux_platform.h does on the Pi).
#pragma once
#include <stddef.h>
#include <stdint.h>

[[noreturn]] void gwPicoRestart();     // settings flushed, then the RP2350's watchdog reboot
void gwPicoNvsFlush();                 // the settings file written now if changed
bool gwPicoFsBegin();                  // LittleFS mounted (formatted when empty), once
uint32_t gwPicoAppSlotSize();          // the flash the program may take (the build's sketch size)
uint32_t gwPicoFsSize();               // LittleFS's size, and free bytes in it
uint32_t gwPicoFsFree();
// the OTA staging (pico_ota.cpp): what is waiting to be installed at the next restart
bool gwPicoOtaPending();
// the BOOTSEL button (read through the bootrom: it is the flash chip's select line)
bool gwPicoBootsel();
// from the gateway (esp32/ZigmonGateway/core_pico.cpp): its version
const char* gwPicoFwVersion();
// why the last update image was refused (pico_ota.cpp's whole-image check), or nullptr
extern const char* gwPicoOtaLastProblem;
// (Pico) setup() and loop() in a task of their own: the core runs them in its "CORE0" task, whose stack is 4 KB - the
// start (the file system, the settings, printf, Mbed TLS's key pair) needs several times that, and an overflow there
// stops core 0 in the kernel's check, USB with it. Called first in setup(): true in the core's task (which then ends),
// false in the new one (go on). stackBytes: the new task's stack.
bool gwPicoMoveToMainTask(uint32_t stackBytes);
// (Pico) How the last start crashed, kept in RAM through the watchdog reset that follows (pico_platform.cpp): a hard
// fault (the instruction's address pc, lr), a task's stack overflow (its name). False when nothing was kept (a power
// cycle, a hang the watchdog reset, another program before). Read once: cleared by the read.
enum GwPicoCrashKind : uint32_t { GW_PICO_CRASH_FAULT = 1, GW_PICO_CRASH_STACK = 2, GW_PICO_CRASH_PANIC = 3, GW_PICO_CRASH_HANG = 4 };
// (1.16.3) the watchdog's feeder says it ran; a timer interrupt that finds it silent 5 s keeps which tasks each core
// was running (a freeze said nothing before the reset)
void gwPicoFed();
void gwPicoHangWatch();
bool gwPicoLastCrash(uint32_t* kind, uint32_t* pc, uint32_t* lr, char* task, size_t taskLen);
// FreeRTOS allocations that failed (a task or a queue not made): counted, no longer fatal
uint32_t gwPicoRtosAllocFails();
