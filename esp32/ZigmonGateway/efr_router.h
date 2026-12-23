// ZIGMon ESP32 Gateway - (radio modes, PROTOCOL.md 14.8) the console of the Zigbee router image (an EmberZNet SoC router:
// darkxst/silabs-firmware-builder src/zigbee_router, Simplicity SDK 2024.6.x): what the gateway sends it and how its answers
// read. Portable: unit-tested natively (esp32/tests/test_efr32modes.cpp) on samples written from the SDK's printf formats.
//
// The router's CLI (USART0, 115200 8N1, no flow control) has no local echo (SL_CLI_LOCAL_ECHO 0): an empty line gets NO
// answer at all - not even the prompt, which the CLI prints only after it ran a command - so a probe of "\r\n" heard
// nothing and the gateway "assumed" the router. It is asked a real command ("version") instead; every command's answer
// ends with the prompt "> ". The commands used (zigbee_core_cli, zigbee_stack_diagnostics, zigbee_counters,
// zigbee_network_steering, zigbee_zcl_framework_core, zigbee_identify; the 2024.6 and 2025.6 command tables agree):
//   info                                       node [(>)EUI64] chan [N] pwr [N] / panID [0x....] nodeID [0x....] xpan
//                                              [0x(>)....] / parentID [0x....] parentRssi [N] / stack ver. [...] /
//                                              nodeType [0x..] / network state [..]
//   plugin stack-diagnostics child-table       N: <type> 0x<id> (>)<eui64> ... / "U of S entries used."
//   plugin stack-diagnostics neighbor-table    N: 0x<id> <lqi> <in> <out> <age> ... 0x<fc> (>)<eui64>
//   plugin counters simple-print               N) <name>: <value>
//   plugin network-steering start 0            join an open network (the image also starts it by itself when it has none)
//   network leave                              leave the network
//   write 1 0x0003 0x0000 1 0x21 {0A00}        the Identify time of endpoint 1 = 10 s: the image blinks its LED
// Nothing read from the UART is trusted: answers are cut to printable ASCII and bounded before they are parsed.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace efr {

static const char* const RT_PROBE = "\r\nversion\r\n";   // the line end first: whatever half a line the image holds runs empty
static const char* const RT_CMD_INFO = "info";
static const char* const RT_CMD_CHILDREN = "plugin stack-diagnostics child-table";
static const char* const RT_CMD_NEIGHBORS = "plugin stack-diagnostics neighbor-table";
static const char* const RT_CMD_COUNTERS = "plugin counters simple-print";
// (1.10.4) ZIGMon's Z-Stack router build only: "zt mem heap <total> <free> <largest> stack <size> <used> ram <kb> flash <kb>"
static const char* const RT_CMD_MEM = "zigmon mem";
struct RtMem {
  bool have;
  uint32_t heapTotal, heapFree, heapLargest, stackSize, stackUsed;
  uint16_t ramKb, flashKb;
};
bool parseRouterMem(const char* t, RtMem* o);
static const char* const RT_CMD_JOIN = "plugin network-steering start 0";
static const char* const RT_CMD_LEAVE = "network leave";
static const char* const RT_CMD_IDENTIFY = "write 1 0x0003 0x0000 1 0x21 {0A00}";
static const char* const RT_CONFIRM_LEAVE = "LEAVE";   // the typed confirm of "Leave network"

static const int RT_CHILD_MAX = 64;      // the router image's child table (SL_ZIGBEE_CHILD_TABLE_SIZE at most 64)
static const int RT_NEIGHBOR_MAX = 26;   // SL_ZIGBEE_MAX_NEIGHBOR_TABLE_SIZE
static const int RT_COUNTER_MAX = 48;
static const size_t RT_LINE_MAX = 120;   // a console line the gateway sends (the CLI's input buffer is 128)
static const size_t RT_ANSWER_MAX = 8192;   // an answer read (a full child table of 64 is about 6 KB)

struct RtInfo {
  bool have;
  char eui[17];          // upper-case hex, big-endian as printed
  int16_t channel;       // -1 not known
  int16_t power;         // dBm as the stack says
  uint16_t panId, nodeId;
  char xpan[17];
  bool haveParent;
  uint16_t parentId;
  int16_t parentRssi;
  char stack[40];        // "8.0.3.0 GA build 413"
  int16_t nodeType;      // 2 router, -1 not known
  int16_t netState;      // sl_zigbee_network_status_t: 0 none, 1 joining, 2 joined, 3 joined without a parent, 4 leaving; -1
  char mfg[33];          // "MFG String: ..."
};
struct RtChild {
  uint8_t index;
  char type[10];         // "Sleepy", "RxOn", "Router", ...
  uint16_t id;
  char eui[17];
};
static const uint8_t RT_AGE_UNKNOWN = 0xFF;
static const int16_t RT_RSSI_UNKNOWN = -32768;   // (1.10.0) the parent's RSSI not printed ("-": the CC2652P router)   // (1.10.0) "-" in the table: the stack keeps no age (the CC2652P router)
struct RtNeighbor {
  uint8_t index;
  uint16_t id;
  uint8_t lqi, inCost, outCost, age;
  char eui[17];
};
struct RtCounter {
  char name[32];
  uint32_t value;
};

// Printable ASCII and '\n' of in into out ('\r', NUL and every other byte dropped; NUL-terminated, cut to cap). Its length.
size_t cliText(const uint8_t* in, size_t n, char* out, size_t cap);
// Whether a probe's answer is the router image's console (its "version" answer, the prompt after a command, "No command
// found"); its stack version into stack ("" when not printed). The Gecko bootloader's menu is not it.
bool routerAnswer(const uint8_t* rx, size_t n, char* stack, size_t cap);
// Whether an answer is complete: it ends with the prompt ("> " after a line end, or alone).
bool answerDone(const char* t, size_t n);
// "info" into o (false: none of it read). Fields not printed keep -1 / "".
bool parseRouterInfo(const char* t, RtInfo* o);
// The child table: the entries (at most max) and "U of S entries used.". The count of entries read, -1 when it is not one.
int parseChildren(const char* t, RtChild* out, int max, int* used, int* size);
int parseNeighbors(const char* t, RtNeighbor* out, int max, int* used, int* size);
int parseCounters(const char* t, RtCounter* out, int max);
const char* netStateName(int s);   // "no_network", "joining", "joined", "joined_no_parent", "leaving", "unknown"
// nullptr when line may go to the console (1..RT_LINE_MAX printable ASCII characters, not only spaces), else why.
const char* consoleLineProblem(const char* line);
// (diagnostics) The raw UART listen: what the EFR32 sent, at most RT_RAW_MAX bytes - as hex ("3E 20 0A", into hex) and as text
// (printable ASCII as it is, '\n' kept, every other byte '.', into ascii). Both NUL-terminated and cut to their cap; the
// count of bytes shown.
static const size_t RT_RAW_MAX = 256;
static const uint32_t RT_RAW_MS = 5000;   // how long it listens
size_t rawDump(const uint8_t* in, size_t n, char* hex, size_t hcap, char* ascii, size_t acap);
// (diagnostics, 1.3.1) A line's level as the raw listen measures it: read once with the ESP32's pull-down and once with
// its pull-up - the same both times: something drives it; else it floats.
enum LineLevel : uint8_t { LINE_NONE = 0, LINE_HIGH, LINE_LOW, LINE_FLOAT };
LineLevel lineLevel(bool highWithPullDown, bool highWithPullUp);
const char* lineLevelName(LineLevel l);   // "driven high", "driven low", "floating", "no pin"
// What the lines say when nothing was heard: the EFR32's TX (our RX) and its RESET (released: high) after the listen.
// nullptr when bytes were heard (nothing to explain).
const char* silentLineHint(uint32_t bytes, LineLevel efrTx, int resetLevel);
// (1.3.2, diagnostics) The ESP32's other lines to the EFR32 - its TX (the EFR32's RX), its RTS and CTS - released to inputs
// during the raw listen and watched: their levels (as lineLevel), how often they changed (sampled), and the bytes the UART
// decoded with its RX moved onto a line that changed (after a second reset). An image whose UART is on other EFR32 pins
// than the board wires to the ESP32's RX (made for another board: TX and RX swapped, or on the flow-control lines) is seen
// there.
enum WatchRole : uint8_t { WATCH_ESP_TX = 0, WATCH_ESP_RTS, WATCH_ESP_CTS, WATCH_COUNT };
struct LineWatch {
  int8_t gpio;        // the ESP32's GPIO, -1 none
  uint8_t before;     // LineLevel before the reset, with the line released
  uint8_t after;      // ... after the listen
  uint32_t edges;     // level changes seen while sampling it
  bool tried;         // the UART's RX was moved onto it (it changed)
  uint32_t bytes;     // what the UART decoded there
};
const char* watchRoleKey(int role);    // "esp_tx", "esp_rts", "esp_cts"
const char* watchRoleName(int role);   // "the ESP's TX line", ...
// Whether the line changed enough to look for bytes on it.
bool watchActive(const LineWatch& w);
static const uint32_t WATCH_DECODE_MS = 1500;   // the second listen, the UART's RX on a line that changed
// What the watched lines say of the image's UART: "" when nothing points away from the ESP32's RX (rxBytes: heard there).
// Into out (cut to cap); its length.
size_t lineWatchHint(const LineWatch* w, int n, uint32_t rxBytes, uint32_t baud, char* out, size_t cap);
// (1.3.2) the UART pins the third-party images of a board use, as their manifests name them (the community builder's
// manifests for the SLZB-06Mg26: USART0 TX PA05, RX PA06): false when not known. Pins as efr::pinName takes them (port << 4
// | pin).
bool imagePins(int mode, const char* board, uint8_t* efrRx, uint8_t* efrTx);
// ZIGMon radio's pins (found by discovery: the EFR32's RX is the one the ESP32's TX reaches, its TX the one the ESP32's RX
// listens on) against the image's: "" when they fit, else what does not fit. Into out; its length.
size_t pinsHint(uint8_t zigRx, uint8_t zigTx, uint8_t imgRx, uint8_t imgTx, char* out, size_t cap);
// ---- (1.3.2) the UART layout: which ESP32 GPIO talks to which EFR32 pin, per board and image ------------------------------------
// The board's wiring: the EFR32 pin each ESP32 UART line reaches (pins as pinName takes them). The SLZB-06Mg26U: the
// ESP32's RX (GPIO 18) <- PA06, its TX (GPIO 17) -> PA05, its CTS (GPIO 15) <- PB00, its RTS (GPIO 14) -> PB01 - the
// EFR32's USART0 is TX PA06, RX PA05, CTS PB01, RTS PB00 there (SMLIGHT's own images, and ZIGMon radio's discovery).
struct BoardUart {
  uint8_t toEspRx;     // the EFR32 pin wired to the ESP32's RX
  uint8_t fromEspTx;   // ... to the ESP32's TX
  uint8_t toEspCts;    // ... to the ESP32's CTS
  uint8_t fromEspRts;  // ... to the ESP32's RTS
};
bool boardUart(const char* board, BoardUart* out);   // false: a board without an EFR32 (or not known)
// The ESP32's side of the UART for what the EFR32 runs: its GPIOs (-1: not used, left an input - never driven).
struct UartLayout {
  int8_t tx, rx, rts, cts;
  bool swapped;        // the image's TX and RX are the other way round than the board's own UART: ESP RX on its TX GPIO
};
// The layout for a mode's image on a board, from the ESP32's own wiring (espTx/espRx/espRts/espCts GPIOs): bootloader (an
// install) and ZIGMon radio (its pins found by discovery) always the board's own; a third-party image's own pins (imagePins:
// its manifest) against the board's wiring - its TX on the pin wired to the ESP32's TX and its RX on the one wired to the
// ESP32's RX: swapped (ESP RX on the TX GPIO, TX on the RX GPIO; no RTS/CTS driven - the router and the RCP use no flow
// control, the NCP software flow control); else the board's own.
UartLayout uartLayout(int mode, const char* board, bool bootloader, int8_t espTx, int8_t espRx, int8_t espRts, int8_t espCts);
// A reset's steps: the ESP32's UART pins change only while RESET is held (never while the image may drive a line).
enum ResetStep : uint8_t { RS_BOOT_PIN = 1, RS_HOLD, RS_LAYOUT, RS_WAIT, RS_RELEASE };
// Into out (at most cap); their count. layoutChanges: the UART's pins change with this reset.
size_t resetSteps(bool layoutChanges, uint8_t* out, size_t cap);
// The layout in words for the page: "image TX PA05 -> ESP GPIO 17 (swapped for this board)"; "" for the board's own.
size_t layoutWords(const UartLayout& l, int mode, const char* board, char* out, size_t cap);
// Whether an answer to show may hold key material (a "keys print" / "security" command): the log never gets it.
bool sensitiveCommand(const char* line);

}  // namespace efr
}  // namespace gw
