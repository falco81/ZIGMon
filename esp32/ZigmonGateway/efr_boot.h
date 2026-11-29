// ZIGMon ESP32 Gateway - talking to the EFR32's Gecko bootloader, and telling what runs on the EFR32
// (PROTOCOL.md 14.7). Portable: unit-tested natively against a simulated bootloader
// (esp32/tests/test_efr32.cpp).
//
// The Gecko bootloader with its UART XMODEM interface ("bootloader-uart-xmodem", which SMLIGHT's
// EFR32 images use) starts instead of the application when its BOOT pin is low at reset. At
// 115200 8N1 a newline makes it print its menu:
//     Gecko Bootloader v2.04.02
//     1. upload gbl
//     2. run
//     3. ebl info
//     BL >
// "1" starts an XMODEM-CRC receive ("begin upload", then 'C' about once a second); after the
// transfer it prints "Serial upload complete" or "Serial upload aborted" with an error, then the
// menu again. "2" runs the application. The bootloader itself is never written: a .gbl that carries
// a bootloader (or a Secure Engine) upgrade is refused here (gblCheck).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace efr {

// ---- the bootloader's text --------------------------------------------------------------------------
struct Banner {
  bool gecko;            // "Gecko Bootloader" seen
  bool menu;             // "1. upload gbl" seen
  bool prompt;           // "BL >" seen (it waits for a key)
  char version[16];      // "2.04.02", "" when not seen
};
// Accumulates: call with the whole text received so far (NUL-terminated, may hold binary noise).
void parseBanner(const char* text, Banner* out);
enum UploadResult : uint8_t { UP_NONE = 0, UP_COMPLETE, UP_ABORTED };
// "Serial upload complete" / "Serial upload aborted" (*code: the hex error after it, or 0)
UploadResult parseUploadResult(const char* text, uint32_t* code);

// ---- XMODEM-CRC, the sender (128-byte blocks) ----------------------------------------------------------
// Feed it every byte the receiver sends and call tick() regularly; write out whatever it returns.
class Xmodem {
 public:
  enum State : uint8_t { IDLE = 0, WAIT_C, SENDING, EOT_SENT, DONE, FAILED };
  static const uint8_t SOH = 0x01, EOT = 0x04, ACK = 0x06, NAK = 0x15, CAN = 0x18, CRC_C = 'C';
  static const size_t BLOCK = 128, PACKET = 3 + BLOCK + 2;
  static const uint8_t MAX_RETRIES = 10;
  static const uint32_t START_TIMEOUT_MS = 15000;   // the bootloader sends 'C' about every second
  static const uint32_t ACK_TIMEOUT_MS = 2000;      // a block's answer (a flash page erase is slow)

  void begin(const uint8_t* data, size_t len, uint32_t nowMs);
  // One byte from the receiver: the bytes to send now (into out, at least PACKET), their count.
  size_t onByte(uint8_t b, uint32_t nowMs, uint8_t* out);
  // Timeouts: a repeat, or FAILED.
  size_t tick(uint32_t nowMs, uint8_t* out);
  State state() const { return st_; }
  const char* error() const { return err_; }
  size_t sentBytes() const;          // acknowledged
  uint32_t blocks() const { return (uint32_t)((len_ + BLOCK - 1) / BLOCK); }
  uint32_t retries() const { return totalRetries_; }
  static uint16_t crc(const uint8_t* p, size_t n);   // CRC-16/XMODEM (0x1021, start 0)

 private:
  size_t packet(uint8_t* out);
  size_t fail(const char* why);
  const uint8_t* data_ = nullptr;
  size_t len_ = 0;
  uint32_t block_ = 0;               // the block being sent (0-based)
  uint32_t at_ = 0;                  // when the last packet went out (or begin)
  uint8_t retries_ = 0, cans_ = 0;
  uint32_t totalRetries_ = 0;
  State st_ = IDLE;
  const char* err_ = "";
};

// ---- what runs on the EFR32 -------------------------------------------------------------------------------
enum Firmware : uint8_t {
  FW_UNKNOWN = 0,   // not looked at yet
  FW_NONE,          // nothing answers
  FW_ZIGMON,        // our ZIGMon radio (a PING answered)
  FW_EZSP,          // an EmberZNet NCP (Zigbee): ASH frames, an RSTACK to our RST
  FW_SPINEL,        // an RCP (OpenThread / multiprotocol): HDLC-lite frames with a valid FCS
  FW_BOOTLOADER,    // the Gecko bootloader's menu
  FW_OTHER,         // bytes, but none of these
};
const char* firmwareName(int f);     // "none", "zigmon", "ezsp", "spinel", "bootloader", "other", "unknown"
const char* firmwareLabel(int f);    // "ZIGMon radio", "Zigbee NCP (EmberZNet, EZSP/ASH)", ...

// The ASH reset the probe sends (CANCEL, RST frame, FLAG) and what an NCP answers to it
static const uint8_t ASH_RST[] = {0x1A, 0xC0, 0x38, 0xBC, 0x7E};
// True when rx holds an ASH RSTACK (0xC1) or ERROR (0xC2) frame with a valid CRC.
bool looksAsh(const uint8_t* rx, size_t n);
// True when rx holds an HDLC-lite frame (0x7E ... 0x7E, 0x7D escapes) of at least 3 bytes whose
// FCS-16 (CRC-16/X-25) is valid.
bool looksHdlc(const uint8_t* rx, size_t n);
// What `rx` (all bytes heard after the probes at 115200 baud) says. ZIGMon radio is told by its PING
// answer at its own speed, before this.
Firmware classify115k(const uint8_t* rx, size_t n);

// ---- .gbl files -----------------------------------------------------------------------------------------------
enum GblKind : uint8_t { GBL_OTHER = 0, GBL_ZIGMON, GBL_ZIGBEE, GBL_THREAD, GBL_BLUETOOTH };
struct GblInfo {
  uint32_t size;
  bool signedImage, encrypted;
  bool bootloaderUpgrade, seUpgrade;
  bool haveApp;
  uint32_t appType, appVersion;
  char product[17];      // the product id, printable
  uint32_t start;        // the lowest PROG address
  uint32_t progBytes;
  uint8_t kind;          // GblKind
};
uint32_t crc32(const uint8_t* p, size_t n, uint32_t crc = 0);   // zlib's
// Parses the file: its tags, the END CRC. nullptr when it is fine to send to the bootloader, else why
// (malformed, a wrong CRC, a bootloader or SE upgrade inside, not for the application area).
const char* gblCheck(const uint8_t* d, size_t n, GblInfo* out);
const char* gblKindName(int k);       // "zigmon", "zigbee", "thread", "bluetooth", "other"
// The application start of this board's EFR32 (behind its 24 KB bootloader)
static const uint32_t APP_START = 0x08006000;

}  // namespace efr
}  // namespace gw
