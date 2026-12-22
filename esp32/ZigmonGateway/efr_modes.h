// ZIGMon ESP32 Gateway - the EFR32's radio modes (PROTOCOL.md 14.8): which firmware the board's EFR32 runs and what the
// gateway does with it. Portable: unit-tested natively (esp32/tests/test_efr32modes.cpp).
//
//   zigmon         ZIGMon radio (ours, efr32/): BLE receive/send, GFSK, the spectrum - as before
//   zigbee_ncp     a Zigbee coordinator: an EmberZNet NCP (EZSP over ASH, 115200 8N1, software flow control as SMLIGHT's
//                  build); the ESP32 bridges its UART to a TCP port (6638) for Zigbee2MQTT / ZHA
//   zigbee_router  an EmberZNet standalone router (SoC): it joins a Zigbee network by itself; nothing is bridged
//   thread_rcp     an OpenThread RCP (Spinel over HDLC-lite, 460800 8N1, no flow control); bridged to TCP 6639 for an
//                  OpenThread border router on a host
//
// Every mode is installed the same way (a .gbl over the Gecko bootloader, PROTOCOL.md 14.6-14.7; the bootloader is never
// written). The images of the three Silicon Labs stacks are not ours (the community builder's, shipped beside firmware.json
// in the release folder): they come pinned (size, SHA-256) in the signed firmware.json's "radio_third_party" and are fetched
// from the same source, sent by ZIGMon (its repository), or uploaded by hand; nothing third-party is built into the gateway
// firmware.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "efr_boot.h"

namespace gw {
namespace efr {

enum Mode : uint8_t { MODE_ZIGMON = 0, MODE_ZIGBEE_NCP, MODE_ZIGBEE_ROUTER, MODE_THREAD_RCP, MODE_COUNT };

struct ModeInfo {
  const char* id;           // "zigmon", "zigbee_ncp", "zigbee_router", "thread_rcp"
  const char* label;        // "Zigbee coordinator (EmberZNet NCP)"
  const char* product;      // what the image is: "ZIGMon radio", "EmberZNet NCP", ...
  uint32_t baud;            // its UART (0: not used by the gateway)
  bool swFlow;              // XON/XOFF from the EFR32 (SMLIGHT's NCP build)
  bool bridge;              // its UART goes to a TCP port
  uint16_t defaultPort;     // that port (6638 / 6639), 0 for none
  uint8_t expect;           // the Firmware detection finds when it runs (FW_UNKNOWN: it cannot be told apart)
  uint8_t gblKind;          // the GblKind its .gbl carries (GBL_OTHER: none checked)
  bool thirdParty;          // not ours: pinned in firmware.json or uploaded
};
const ModeInfo& modeInfo(int m);               // MODE_ZIGMON for an unknown m
int modeFromId(const char* id);                // -1 when unknown
static const uint16_t PORT_ZIGBEE = 6638;      // the convention of SLZB OS and Zigbee2MQTT ("tcp://<host>:6638")
static const uint16_t PORT_THREAD = 6639;      // ours for the RCP (nothing standard; documented in PROTOCOL.md 14.8)
static const uint32_t BAUD_NCP = 115200, BAUD_RCP = 460800;

// ---- detection (14.6, extended) ----------------------------------------------------------------------------------------
// Spinel: the request the gateway sends to an RCP at 460800 - CMD_PROP_VALUE_GET(PROP_NCP_VERSION), HDLC-lite with its FCS.
// Into out (at least 16 bytes); its length.
size_t spinelVersionRequest(uint8_t tid, uint8_t* out, size_t cap);
// An HDLC-lite frame's payload (unescaped, FCS checked) out of rx: the first good one at or after *from (updated past it).
// Its length, 0 when there is none.
size_t hdlcFrame(const uint8_t* rx, size_t n, size_t* from, uint8_t* out, size_t cap);
// The RCP's answer to the request: CMD_PROP_VALUE_IS(PROP_NCP_VERSION) "<string>" into ver (printable, cut to cap). True
// when rx holds one; a boot notice (PROP_LAST_STATUS, a reset) counts as an RCP too (*reset true, ver "").
bool spinelVersion(const uint8_t* rx, size_t n, char* ver, size_t cap, bool* reset);
// An ASH RSTACK's reset code (0x0B power-on, 0x0C watchdog, ...; -1 when none) and the ASH version byte.
int ashResetCode(const uint8_t* rx, size_t n, uint8_t* ashVersion);
// A text console (a router image's CLI): mostly printable text with a line end that is not the bootloader's menu.
bool looksCli(const uint8_t* rx, size_t n);

// ---- the state machine: what the mode wants, against what runs ----------------------------------------------------------
enum ModeState : uint8_t {
  MS_RUNNING = 0,     // the mode's firmware runs (and is bridged / left to run)
  MS_ASSUMED,         // a router image cannot be told apart: assumed running (no other firmware answered)
  MS_NEEDS_IMAGE,     // another firmware runs: switch (install the mode's image)
  MS_BOOTLOADER,      // only the bootloader: install a firmware
  MS_NO_ANSWER,       // nothing answers
};
const char* modeStateName(int s);   // "running", "assumed", "needs_image", "bootloader", "no_answer"
struct Decision {
  uint8_t state;      // ModeState
  bool run;           // let the EFR32 run (false: held in reset, as a firmware that is no use to the mode)
  bool bridge;        // open the TCP bridge
  bool uart;          // the gateway keeps the UART open (ZIGMon radio, the bridge)
};
// fw: what the detection found (Firmware); cli: a text console answered (a router image, most likely).
Decision decide(int mode, int fw, bool cli);

// ---- switching -----------------------------------------------------------------------------------------------------------
// Whether an image may be installed for mode: nullptr or why not. kind: its GblKind (efr::gblCheck); a ZIGMon radio image
// only for zigmon, a Zigbee one only for zigbee_*, a Thread one only for thread_rcp; an image of no known kind (GBL_OTHER)
// only for a third-party mode, uploaded by hand (allowOther).
const char* imageForMode(int mode, int kind, bool allowOther);
// The warning when the switch leaves fromMode, "" when none: the coordinator's Zigbee network stops, Thread's too.
const char* leaveWarning(int fromMode, int toMode);
static const char* const CONFIRM_SWITCH = "REPLACE";   // the typed confirm of every switch that writes the EFR32

// ---- the third-party images (firmware.json "radio_third_party", efr32/third_party_images.json) ----------------------------
struct ThirdParty {
  char mode[16];        // a Mode id (not zigmon)
  char target[17];      // "efr32mg26"
  char board[17];       // "slzb-06mg26u"
  char product[40];     // "EmberZNet NCP"
  char version[24];     // the stack's version, free form ("8.0.2.0")
  char kind[24];        // what the image is: "zigbee_ncp", "zigbee_router", "openthread_rcp", (1.8.0) "zstack_coordinator" ("" when not named)
  char file[81];        // its file name: fetched from the folder of firmware.json when it has no url
  char url[200];        // https:// where it is fetched from when not beside firmware.json ("" for the shipped ones)
  uint32_t size;
  char sha256[65];
  char source[80];      // who built it ("darkxst/silabs-firmware-builder")
  char license[80];     // "Silicon Labs MSLA (binary redistribution)"
  char variant[24];     // (variants) "" the standard build of the mode, else ZIGMon's variant of it ("64children")
  char label[32];       // the variant in words ("64 children"; "" for the standard build)
};
// (variants) at most this many pins per target and board are kept (one per mode and variant)
static const int MAX_THIRD_PARTY = 8;
// The kind a third-party mode's image is ("zigbee_ncp", "zigbee_router", "openthread_rcp"; "" for zigmon or unknown).
const char* thirdPartyKind(int mode);
// The checks of a fetched (or uploaded) image against its pin: exactly the size, the SHA-256 (sha: computed as it came),
// for this target, a .gbl efr::gblCheck takes, of the mode's kind. nullptr or why.
const char* checkThirdParty(const ThirdParty& t, const char* target, const char* board, const uint8_t* d, size_t n,
                            const uint8_t sha[32]);

// ---- the image a switch installed (NVS "img" of the efr32radio module) ---------------------------------------------------------
// "mode|product|version|file|variant|label|sha256": what the last switch wrote, to name the running image ("EmberZNet router
// 8.0.3.0 (64 children)") and to tell which build of the mode runs. Records from before (1.3.2) have four fields (before
// variants) or six (no SHA-256); every field may be empty but the mode.
struct ImageRecord {
  char mode[16];
  char product[40];
  char version[24];
  char file[84];
  char variant[24];     // "" the standard build (or, with buildKnown false, not known)
  char label[32];       // the variant in words
  char sha256[65];      // lowercase hex of the image written ("" not known)
};
static const size_t IMAGE_RECORD_MAX = 300;   // the record's text, its terminator included
// Fills r (only file-name characters kept in the text fields; a variant only as firmware.json may name one, a SHA-256 only
// as 64 hex digits). mode: a Mode.
void makeImageRecord(ImageRecord* r, int mode, const char* product, const char* version, const char* file, const char* variant,
                     const char* label, const char* sha256);
// The record as kept ("mode|...|sha256"); its length (cut to cap - 1).
size_t formatImageRecord(const ImageRecord& r, char* out, size_t cap);
// A kept record (any of its three forms) into r; false when it names no mode (empty, or not a record).
bool parseImageRecord(const char* s, ImageRecord* r);
// (1.3.2) which build of its mode the record is, also when the variant was not recorded (a record from before variants, an
// uploaded file, a switch that lost it): a pin of the same mode whose SHA-256 is the recorded one (preferred when the record
// has one), else whose file name is the recorded file's, gives its variant (and fills the version, the file, the SHA-256
// and the label left empty). A recorded variant stays unless the recorded SHA-256 is another pin's. *known (may be null):
// whether the build is known - recorded, matched, or a record that names its image (a version, a file or a SHA-256) when no
// variant pin of the mode matched it; false for a record that names nothing. True when r was changed.
bool resolveImageRecord(ImageRecord* r, const ThirdParty* pins, int n, bool* known);

}  // namespace efr
}  // namespace gw
