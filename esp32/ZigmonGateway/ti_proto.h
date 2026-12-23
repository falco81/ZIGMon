// ZIGMon ESP32 Gateway - (1.8.0) the TI CC2652P next to the ESP32 (the SMLIGHT SLZB-06U's radio): what goes over its
// UART, portable and unit-tested natively (esp32/tests/test_ti.cpp).
//
//   * the ROM bootloader (TI's "serial bootloader", SWCU117 section 10; the cc2538-bsl tool speaks the same): entered by
//     holding the backdoor line (the SLZB's FLASH line, the CCFG's DIO) low through a reset; 0x55 0x55 to sync, then
//     packets [size][checksum][cmd][args...], each acknowledged 0x00 0xCC (0x00 0x33 = not); answers come back the same
//     way and are acknowledged by the host. It can never be erased: a failed install is always installed again.
//   * Z-Stack's MT protocol (the ZNP, what a coordinator image speaks at 115200 8N1): 0xFE len cmd0 cmd1 data fcs, the
//     FCS the XOR of len..data. SYS_PING and SYS_VERSION tell a coordinator and its version.
//   * an image: a whole-flash binary (0x00000 .. the flash's end, the CCFG in its last 88 bytes) whose CCFG keeps the
//     bootloader and its backdoor enabled - an image that would lock the chip out of its bootloader is refused, so the
//     gateway can always install another.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace ti {

// ---- the ROM bootloader ----------------------------------------------------------------------------------------------------
enum Cmd : uint8_t {
  CMD_PING = 0x20, CMD_DOWNLOAD = 0x21, CMD_GET_STATUS = 0x23, CMD_SEND_DATA = 0x24, CMD_RESET = 0x25,
  CMD_SECTOR_ERASE = 0x26, CMD_CRC32 = 0x27, CMD_GET_CHIP_ID = 0x28, CMD_MEMORY_READ = 0x2A, CMD_BANK_ERASE = 0x2C,
};
static const uint8_t ACK = 0xCC, NACK = 0x33;
static const uint8_t STATUS_SUCCESS = 0x40;
static const size_t SEND_CHUNK = 248;           // bytes of data per SEND_DATA (the ROM takes at most 252)
const char* statusName(uint8_t st);             // "success", "unknown command", "invalid command", "invalid address", "flash failed"

// A packet into out (at least 3 + 12 bytes for the commands below; SEND_DATA: 3 + n): its length, 0 when out is too small.
size_t packet(uint8_t cmd, const uint8_t* args, size_t n, uint8_t* out, size_t cap);
size_t cmdPlain(uint8_t cmd, uint8_t* out, size_t cap);                              // PING, GET_STATUS, GET_CHIP_ID, ...
size_t cmdAddrSize(uint8_t cmd, uint32_t addr, uint32_t size, uint8_t* out, size_t cap);   // DOWNLOAD
size_t cmdAddr(uint8_t cmd, uint32_t addr, uint8_t* out, size_t cap);               // SECTOR_ERASE
size_t cmdCrc32(uint32_t addr, uint32_t size, uint8_t* out, size_t cap);             // CC26xx: + read repeat count 0
size_t cmdMemRead32(uint32_t addr, uint8_t* out, size_t cap);                        // one 32-bit word
size_t cmdSendData(const uint8_t* data, size_t n, uint8_t* out, size_t cap);

// What came back after a command: 1 ACK, 0 NACK, -1 nothing yet (rx holds no 0x00 0xCC / 0x00 0x33 pair). *used: the
// bytes up to and including it.
int ackIn(const uint8_t* rx, size_t n, size_t* used);
// An answer packet [size][checksum][data...] at the start of rx: its data into out. 1 a good one (*used its length),
// 0 not complete yet, -1 a bad checksum or size (the host then sends NACK).
int answerIn(const uint8_t* rx, size_t n, uint8_t* out, size_t cap, size_t* outN, size_t* used);

// The answers: GET_CHIP_ID's 4 bytes (the two low ones the id), CRC32's 4 (little-endian), MEMORY_READ's 4 (as stored)
uint32_t chipId(const uint8_t* a);
uint32_t le32(const uint8_t* a);

// The chip, from what MEMORY_READ gives (ICEPICK_DEVICE_ID, FCFG1_USER_ID, FLASH_SIZE.SECTORS)
static const uint32_t ADDR_ICEPICK = 0x50001318, ADDR_USER_ID = 0x50001294, ADDR_FLASH_SIZE = 0x4003002C;
static const uint32_t ADDR_IEEE = 0x500012F0;   // the primary IEEE address, 8 bytes, its MSB at the high address
struct Chip {
  uint32_t waferId;     // 0xBB41: CC13x2/CC26x2 (the CC2652P among them)
  uint8_t pg;           // its revision
  uint8_t protocols;    // FCFG1_USER_ID.PROTOCOLS (bit 2: IEEE 802.15.4)
  uint8_t package;
  uint32_t flashBytes;  // sectors x page
  uint32_t pageBytes;   // 8 KB on a CC26x2
  char name[32];        // "CC26x2/CC13x2 (PG3)" - what can be told
};
// From the three words as read (each 4 bytes in the order MEMORY_READ gives them). False when the wafer is none of TI's
// CC13xx/CC26xx (the name says what was read then).
bool chipFrom(const uint8_t icepick[4], const uint8_t userId[4], const uint8_t flashSectors[4], Chip* c);

// ---- an image --------------------------------------------------------------------------------------------------------------
static const uint32_t CC2652_FLASH = 0x58000;   // 352 KB
static const uint32_t CCFG_LEN = 88;            // the CCFG: the flash's last 88 bytes
static const uint32_t CCFG_BL_CONFIG = 0x30;    // ... its BL_CONFIG word (offset in the CCFG)
static const uint32_t FINGERPRINT_LEN = 0x10000;   // the image's first 64 KB: code, never Z-Stack's NV pages
struct ImageInfo {
  uint32_t size;
  bool hasCcfg;            // the image reaches the flash's end
  bool bootloader;         // BL_CONFIG: the bootloader enabled (0xC5 .. 0xC5)
  bool backdoor;           // ... and its backdoor line
  uint8_t backdoorDio;     // that line (DIO number)
  bool backdoorHigh;       // ... active high
  uint32_t resetVector, stack;
  uint32_t crc;            // CRC-32 (zlib) of the whole image
  uint32_t fingerprint;    // CRC-32 of its first FINGERPRINT_LEN bytes (or all, when shorter)
};
// Whether an image may be written to a chip of flashBytes: nullptr, or why not (into why too). The image must be the whole
// flash (its CCFG at the end) or end before the last page (the CCFG left as it is); a CCFG that disables the bootloader or
// its backdoor is refused - the chip could never be installed again from here.
const char* imageCheck(const uint8_t* img, size_t n, uint32_t flashBytes, ImageInfo* info, char* why, size_t cap);

// CRC-32 as zlib (and the ROM's COMMAND_CRC32) computes it; crc32Update for chunks (start with 0).
uint32_t crc32(const uint8_t* p, size_t n);
uint32_t crc32Update(uint32_t crc, const uint8_t* p, size_t n);

// An Intel hex image into a whole-flash binary (gaps 0xFF). False with why when a line is bad or out of the flash.
bool hexToBin(const char* hex, size_t n, uint8_t* out, uint32_t flashBytes, uint32_t* top, char* why, size_t cap);

// ---- Z-Stack MT (the ZNP) --------------------------------------------------------------------------------------------------
static const uint8_t MT_SOF = 0xFE;
// A frame into out: its length (5 + n), 0 when out is too small.
size_t mtFrame(uint8_t cmd0, uint8_t cmd1, const uint8_t* data, size_t n, uint8_t* out, size_t cap);
inline size_t mtSysPing(uint8_t* out, size_t cap) { return mtFrame(0x21, 0x01, nullptr, 0, out, cap); }
inline size_t mtSysVersion(uint8_t* out, size_t cap) { return mtFrame(0x21, 0x02, nullptr, 0, out, cap); }
// The first good frame at or after *from in rx (FCS checked); *from moves past it. Its length, 0 when none.
struct MtFrame {
  uint8_t cmd0, cmd1, len;
  uint8_t data[250];
};
bool mtNext(const uint8_t* rx, size_t n, size_t* from, MtFrame* f);
inline uint8_t mtType(const MtFrame& f) { return f.cmd0 & 0xE0; }   // 0x20 SREQ, 0x40 AREQ, 0x60 SRSP
inline uint8_t mtSubsystem(const MtFrame& f) { return f.cmd0 & 0x1F; }
// SYS_VERSION's answer: transport, product (1 = Z-Stack 3.0.x, 2 = Z-Stack 3.x.0), major.minor.maint, revision (a
// Koenkk build's date, 20250321)
struct ZnpVersion {
  uint8_t transport, product, major, minor, maint;
  uint32_t revision;
};
bool mtVersion(const MtFrame& f, ZnpVersion* v);
bool mtPingAnswer(const MtFrame& f, uint16_t* caps);
// "Z-Stack 3.x.0 20250321" (product and revision)
void znpVersionText(const ZnpVersion& v, char* out, size_t cap);

// ---- what the radio runs, and what the gateway does with it -------------------------------------------------------------
enum Mode : uint8_t { MODE_OFF = 0, MODE_COORDINATOR, MODE_ROUTER, MODE_THREAD_RCP, MODE_ZIGMON, MODE_COUNT };
const char* modeId(int m);                 // "off", "coordinator", "router", "thread_rcp", (1.9.0) "zigmon"
int modeFromId(const char* id);            // -1 when unknown
const char* modeLabel(int m);              // "Zigbee coordinator (Z-Stack ZNP)", ...

enum Found : uint8_t {
  FOUND_NOTHING = 0,    // neither the firmware nor the bootloader answered
  FOUND_ZNP,            // a coordinator answered SYS_PING (a Z-Stack ZNP)
  FOUND_SILENT,         // the firmware says nothing, the bootloader answers: an image runs (a router, most likely)
  FOUND_EMPTY,          // the bootloader answers and the flash is empty
  FOUND_RCP,            // an OpenThread RCP answered Spinel (at 460800)
  FOUND_ZIGMON,         // (1.9.0) ZIGMon radio answered its PING (at 460800, esp32/PROTOCOL.md 14)
  FOUND_ROUTER_CLI,     // (1.10.0) ZIGMon's Z-Stack router build answered "version" on its console (115200)
};
static const uint32_t BAUD_ZNP = 115200, BAUD_RCP = 460800;   // Z-Stack's ZNP and the bootloader; SMLIGHT's OpenThread RCP
const char* foundName(int f);              // "nothing", "znp", "silent", "empty", "rcp", "zigmon"

enum ModeState : uint8_t { MS_RUNNING = 0, MS_ASSUMED, MS_NEEDS_IMAGE, MS_EMPTY, MS_NO_ANSWER, MS_OFF };
const char* modeStateName(int s);          // "running", "assumed", "needs_image", "empty", "no_answer", "off"

// (1.9.0) The SLZB-06U's radio page is the EFR32's: its modes under the EFR32 page's names, so the same page draws them.
//   coordinator -> "zigbee_ncp", router -> "zigbee_router", thread_rcp -> "thread_rcp", zigmon -> "zigmon"
const char* efrModeId(int m);              // "" for MODE_OFF
int modeFromEfrId(const char* id);         // the EFR32 page's id (or this file's own id) -> ti::Mode; -1 unknown
const char* modeProduct(int m);            // "Z-Stack coordinator", "Z-Stack router", "OpenThread RCP", "ZIGMon radio"
// the mode's state as the EFR32 page says it: "off", "starting" (looking or installing), "running", "assumed",
// "needs_image" (an empty flash too), "no_answer"
const char* efrModeState(int coreState, int modeState);   // coreState: tiradio::State (0 off, 1 looking, 5 flashing)
struct Decision {
  uint8_t state;
  bool run;       // let the chip run (false: held in reset)
  bool bridge;    // the TCP bridge (the coordinator, the RCP)
  bool handOver;  // (1.9.0) ZIGMon radio runs: its UART goes to the ZIGMon radio client (core_efr32); (1.10.0) so does a
                  // router whose console answers (ZIGMon's Z-Stack router build): the router cards are the client's
};
// knownRouter: the silent image's fingerprint is a router the gateway knows (installed from its pins, or ZIGMon's)
Decision decide(int mode, int found, bool knownRouter);

}  // namespace ti
}  // namespace gw
