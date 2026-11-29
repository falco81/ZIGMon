// ZIGMon ESP32 Gateway - the core dump (1.3.0): what the last crash left in the coredump partition (the
// Arduino core writes one there on a panic: ELF, CRC32). The System page shows it - the task, the
// exception and its cause, the program counter, the backtrace's addresses (decode them with the ELF of the
// same build: `xtensa-esp32s3-elf-addr2line -pfiaC -e ZigmonGateway.ino.elf <addresses>`) - and offers it
// for download (the raw partition image, for `esp-coredump info_corefile`) and to clear it. A dump from
// another firmware (SLZB OS before ours) is said to be one: its app SHA-256 is not ours.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

namespace gw {
namespace coredump {

// {"present":bool, "size", "task", "pc", "cause", "cause_name", "vaddr", "backtrace":"0x... 0x...",
//  "bt_corrupted", "reason", "app_sha", "ours"} - a few flash reads; with the gateway lock or not.
void toJson(JsonObject o);
bool present();
// Where the dump is (for a download): its flash address and length. False when there is none.
bool where(uint32_t* addr, uint32_t* len);
int erase(String& err);   // 0 or the HTTP status

}  // namespace coredump
}  // namespace gw
