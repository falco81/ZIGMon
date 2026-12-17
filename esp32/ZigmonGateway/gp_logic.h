// ZIGMon ESP32 Gateway - (1.5.0) Zigbee Green Power: the frames battery-less switches send (Philips Hue Tap, EnOcean
// PTM 215Z and the "Friends of Hue" switches built on it, other ZGP devices), read as the EFR32 radio hears them on the
// Zigbee channel. Zigbee Green Power Basic (docs-14-0563), annex A.1.4: the GPDF (a MAC data frame whose NWK frame
// control says protocol version 3), its extended frame control (the application id, the security level), the SrcID,
// the security frame counter, the GPD command and its payload, the MIC; A.1.5: the security (AES-CCM* with a 4-byte
// MIC, the nonce SrcID || SrcID || counter || 0x05), and the commissioning command (0xE0) that may carry the device's
// key (encrypted with the default trust-center link key, "ZigBeeAlliance09"). Nothing is sent: the gateway is a sink
// that only listens. Portable, unit-tested natively (esp32/tests/test_gp.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace gp {

static const uint8_t CMD_COMMISSIONING = 0xE0;
static const uint8_t CMD_DECOMMISSIONING = 0xE1;

struct Frame {
  uint32_t srcId;
  uint8_t frameType;         // 0 data, 1 maintenance
  uint8_t secLevel;          // 0 none, 2 MIC only, 3 encrypted
  bool individualKey;        // SecurityKey: the GPD's own key (else the shared one)
  bool autoCommissioning, rxAfterTx;
  uint32_t counter;          // the security frame counter (secLevel >= 2); 0 otherwise
  uint8_t macSeq;
  // the header the MIC covers, where the command and its payload start, and the MIC (all within the MPDU given)
  uint8_t hdrOff, hdrLen;    // NWK FC .. counter
  uint8_t cmdOff, cmdLen;    // GPD command id + payload (encrypted for level 3)
  uint8_t micOff;
};
// mpdu: the MAC frame without its FCS (as EV_ZB gives it). False: not a Green Power data frame we read (an IEEE-address
// GPD, a GPDF to a GPD, a length that does not fit).
bool parse(const uint8_t* mpdu, size_t n, Frame* f);

// The command and its payload in the clear: for level 0 as it came; for 2 and 3 after the MIC checks out with the
// key (out holds cmdLen bytes). False: no key, or a MIC that does not match (a wrong key, a forged frame).
bool open(const uint8_t* mpdu, const Frame& f, const uint8_t key[16], uint8_t* out);

// The commissioning command's payload (after the 0xE0)
struct Commissioning {
  uint8_t deviceId;          // 0x02 on/off switch, 0x07 generic switch, ...
  uint8_t options, extOptions;
  uint8_t secLevelCap, keyType;
  bool hasKey, keyEncrypted, keyOk;   // keyOk: the key is in the clear here (sent so, or decrypted and its MIC checked)
  uint8_t key[16];
  bool hasCounter;
  uint32_t counter;
};
bool parseCommissioning(uint32_t srcId, const uint8_t* p, size_t n, Commissioning* c);

// "on", "off", "toggle", "scene_3", "press_1_of_2", "press", "release", ... ; "cmd_0x41" for another
void commandName(uint8_t cmd, const uint8_t* payload, size_t n, char* out, size_t cap);
// "on/off switch", "generic switch", ... for the GPD Device ID
const char* deviceName(uint8_t id);
// what a press of this command is for ZIGMon: a press (true), or a release / something not pressed (false)
bool isPress(uint8_t cmd);

// A device's frames: the same one comes several times (a GPD repeats each frame, and on each channel it is set to);
// the security counter only grows (a frame with an older one is a replay). True: a new frame to act on.
struct Seen {
  uint32_t counter;          // the last security counter taken
  uint8_t macSeq;            // level 0: the last MAC sequence number
  uint32_t atMs;
  bool any;
};
bool fresh(Seen* s, const Frame& f, uint32_t nowMs);

// The 16-byte key as 32 hex digits, and back (spaces, ':' and '-' ignored)
bool parseKey(const char* hex, uint8_t out[16]);

}  // namespace gp
}  // namespace gw
