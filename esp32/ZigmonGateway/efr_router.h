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
// Whether an answer to show may hold key material (a "keys print" / "security" command): the log never gets it.
bool sensitiveCommand(const char* line);

}  // namespace efr
}  // namespace gw
