// ZIGMon ESP32 Gateway - the EFR32's radio modes (see efr_modes.h, PROTOCOL.md 14.8).
#include "efr_modes.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace efr {

namespace {

const ModeInfo MODES[MODE_COUNT] = {
    {"zigmon", "ZIGMon radio", "ZIGMon radio", 460800, false, false, 0, FW_ZIGMON, GBL_ZIGMON, false},
    {"zigbee_ncp", "Zigbee coordinator (EmberZNet NCP)", "EmberZNet NCP", BAUD_NCP, true, true, PORT_ZIGBEE, FW_EZSP, GBL_ZIGBEE, true},
    {"zigbee_router", "Zigbee router (EmberZNet)", "EmberZNet router", 115200, false, false, 0, FW_UNKNOWN, GBL_ZIGBEE, true},
    {"thread_rcp", "Thread RCP (OpenThread)", "OpenThread RCP", BAUD_RCP, false, true, PORT_THREAD, FW_SPINEL, GBL_THREAD, true},
};

uint16_t fcs16(const uint8_t* p, size_t n) {   // CRC-16/X-25, the HDLC FCS
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    c ^= p[i];
    for (int b = 0; b < 8; b++) c = (uint16_t)((c & 1) ? (c >> 1) ^ 0x8408u : c >> 1);
  }
  return (uint16_t)~c;
}

uint16_t crcCcitt(const uint8_t* p, size_t n) {   // ASH's CRC (CRC-16/CCITT-FALSE)
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    c ^= (uint16_t)(p[i] << 8);
    for (int b = 0; b < 8; b++) c = (uint16_t)((c & 0x8000u) ? ((unsigned)c << 1) ^ 0x1021u : (unsigned)c << 1);
  }
  return c;
}

bool hdlcEscaped(uint8_t b) { return b == 0x7E || b == 0x7D || b == 0x11 || b == 0x13 || b == 0xF8; }

const uint8_t SPINEL_CMD_PROP_VALUE_GET = 2, SPINEL_CMD_PROP_VALUE_IS = 6;
const uint8_t SPINEL_PROP_LAST_STATUS = 0, SPINEL_PROP_NCP_VERSION = 2;

}  // namespace

const ModeInfo& modeInfo(int m) { return MODES[m >= 0 && m < MODE_COUNT ? m : MODE_ZIGMON]; }

int modeFromId(const char* id) {
  if (!id) return -1;
  for (int m = 0; m < MODE_COUNT; m++)
    if (!strcmp(id, MODES[m].id)) return m;
  return -1;
}

// ---- detection -------------------------------------------------------------------------------------------------------------
size_t spinelVersionRequest(uint8_t tid, uint8_t* out, size_t cap) {
  uint8_t raw[5] = {(uint8_t)(0x80 | (tid & 0x0F ? tid & 0x0F : 1)), SPINEL_CMD_PROP_VALUE_GET, SPINEL_PROP_NCP_VERSION, 0, 0};
  uint16_t c = fcs16(raw, 3);
  raw[3] = (uint8_t)c;
  raw[4] = (uint8_t)(c >> 8);
  size_t o = 0;
  if (cap < 2 + 2 * sizeof raw) return 0;
  out[o++] = 0x7E;
  for (uint8_t b : raw) {
    if (hdlcEscaped(b)) { out[o++] = 0x7D; out[o++] = (uint8_t)(b ^ 0x20); }
    else out[o++] = b;
  }
  out[o++] = 0x7E;
  return o;
}

size_t hdlcFrame(const uint8_t* rx, size_t n, size_t* from, uint8_t* out, size_t cap) {
  size_t i = from ? *from : 0, k = 0;
  bool open = false, esc = false, over = false;
  for (; i < n; i++) {
    uint8_t b = rx[i];
    if (b == 0x7E) {
      if (open && !over && k >= 3 && fcs16(out, k - 2) == (uint16_t)(out[k - 2] | (out[k - 1] << 8))) {
        if (from) *from = i;   // its closing flag opens the next one
        return k - 2;
      }
      open = true;
      k = 0;
      esc = over = false;
      continue;
    }
    if (!open) continue;
    if (b == 0x7D) { esc = true; continue; }
    if (esc) { b ^= 0x20; esc = false; }
    if (k < cap) out[k++] = b;
    else over = true;
  }
  if (from) *from = n;
  return 0;
}

bool spinelVersion(const uint8_t* rx, size_t n, char* ver, size_t cap, bool* reset) {
  if (ver && cap) ver[0] = 0;
  if (reset) *reset = false;
  bool any = false;
  size_t at = 0;
  uint8_t f[160];
  for (;;) {
    size_t k = hdlcFrame(rx, n, &at, f, sizeof f);
    if (!k) break;
    if (k < 3 || (f[0] & 0xC0) != 0x80 || f[1] != SPINEL_CMD_PROP_VALUE_IS) continue;
    if (f[2] == SPINEL_PROP_NCP_VERSION) {
      size_t o = 0;
      for (size_t i = 3; i < k && f[i] && ver && o + 1 < cap; i++) ver[o++] = f[i] >= 32 && f[i] < 127 ? (char)f[i] : '?';
      if (ver && cap) ver[o] = 0;
      return true;
    }
    if (f[2] == SPINEL_PROP_LAST_STATUS && k >= 4 && f[3] >= 112 && f[3] <= 127) {   // STATUS_RESET_*
      if (reset) *reset = true;
      any = true;
    }
  }
  return any;
}

int ashResetCode(const uint8_t* rx, size_t n, uint8_t* ashVersion) {
  uint8_t f[16];
  size_t k = 0;
  bool esc = false;
  for (size_t i = 0; i < n; i++) {
    uint8_t b = rx[i];
    if (b == 0x7E) {
      if (k == 5 && f[0] == 0xC1) {
        uint16_t c = crcCcitt(f, 3);
        if (f[3] == (uint8_t)(c >> 8) && f[4] == (uint8_t)c) {
          if (ashVersion) *ashVersion = f[1];
          return f[2];
        }
      }
      k = 0;
      esc = false;
      continue;
    }
    if (b == 0x1A) { k = 0; esc = false; continue; }
    if (b == 0x11 || b == 0x13) continue;
    if (b == 0x7D) { esc = true; continue; }
    if (esc) { b ^= 0x20; esc = false; }
    if (k < sizeof f) f[k++] = b;
    else k = sizeof f;   // too long for an RSTACK: never matches
  }
  return -1;
}

bool looksCli(const uint8_t* rx, size_t n) {
  if (n < 2) return false;
  size_t printable = 0;
  bool eol = false;
  for (size_t i = 0; i < n; i++) {
    uint8_t b = rx[i];
    if (b == '\r' || b == '\n') { eol = true; printable++; }
    else if (b == '\t' || (b >= 32 && b < 127)) printable++;
  }
  if (!eol || printable * 10 < n * 9) return false;
  if (classify115k(rx, n) == FW_BOOTLOADER) return false;
  return printable > 2;
}

// ---- the state machine -------------------------------------------------------------------------------------------------------
const char* modeStateName(int s) {
  switch (s) {
    case MS_RUNNING: return "running";
    case MS_ASSUMED: return "assumed";
    case MS_NEEDS_IMAGE: return "needs_image";
    case MS_BOOTLOADER: return "bootloader";
    default: return "no_answer";
  }
}

Decision decide(int mode, int fw, bool cli) {
  Decision d = {MS_NO_ANSWER, false, false, false};
  const ModeInfo& mi = modeInfo(mode);
  if (fw == FW_BOOTLOADER) {
    d.state = MS_BOOTLOADER;
    d.run = true;   // nothing runs to quieten: the bootloader waits (as before)
    return d;
  }
  if (mi.expect != FW_UNKNOWN) {
    if (fw == mi.expect) {
      d.state = MS_RUNNING;
      d.run = true;
      d.bridge = mi.bridge;
      d.uart = true;
      return d;
    }
    d.state = fw == FW_NONE || fw == FW_UNKNOWN ? MS_NO_ANSWER : MS_NEEDS_IMAGE;
    return d;   // held in reset: no use to this mode
  }
  // the router: it says nothing of its own over the UART. Another firmware we know answering means it is not the router.
  if (fw == FW_ZIGMON || fw == FW_EZSP || fw == FW_SPINEL) {
    d.state = MS_NEEDS_IMAGE;
    return d;
  }
  d.state = cli ? MS_RUNNING : MS_ASSUMED;
  d.run = true;   // it is a Zigbee router of a network: it must run
  return d;
}

// ---- switching -----------------------------------------------------------------------------------------------------------------
const char* imageForMode(int mode, int kind, bool allowOther) {
  if (mode < 0 || mode >= MODE_COUNT) return "an unknown radio mode";
  const ModeInfo& mi = modeInfo(mode);
  if (kind == GBL_ZIGMON) return mode == MODE_ZIGMON ? nullptr : "this is a ZIGMon radio image: it is for the mode ZIGMon radio";
  if (mode == MODE_ZIGMON) return "the mode ZIGMon radio installs ZIGMon radio only";
  if (kind == mi.gblKind) return nullptr;
  if (kind == GBL_OTHER) return allowOther ? nullptr : "the image does not say what it is (no application type): upload it by hand";
  if (kind == GBL_ZIGBEE) return "this is a Zigbee image: it is for the Zigbee coordinator or router mode";
  if (kind == GBL_THREAD) return "this is a Thread image: it is for the Thread RCP mode";
  return "this is a Bluetooth image: no radio mode takes it";
}

const char* leaveWarning(int fromMode, int toMode) {
  if (fromMode == toMode) return "";
  switch (fromMode) {
    case MODE_ZIGBEE_NCP:
      return "This stops the Zigbee network the coordinator runs: Zigbee2MQTT / ZHA lose their adapter, and the network's "
             "devices stay without a coordinator until it is back (its network keys are in the NCP's flash, which a switch "
             "overwrites - back it up in Zigbee2MQTT first).";
    case MODE_ZIGBEE_ROUTER: return "This takes the router out of its Zigbee network: devices routed through it look for another way.";
    case MODE_THREAD_RCP: return "This stops the Thread network the border router runs through this RCP.";
    default: return "";
  }
}

// ---- third-party images ----------------------------------------------------------------------------------------------------
const char* thirdPartyKind(int mode) {
  switch (mode) {
    case MODE_ZIGBEE_NCP: return "zigbee_ncp";
    case MODE_ZIGBEE_ROUTER: return "zigbee_router";
    case MODE_THREAD_RCP: return "openthread_rcp";
    default: return "";
  }
}

const char* checkThirdParty(const ThirdParty& t, const char* target, const char* board, const uint8_t* d, size_t n,
                            const uint8_t sha[32]) {
  int m = modeFromId(t.mode);
  if (m <= MODE_ZIGMON) return "the pinned image is for no third-party radio mode";
  if (t.kind[0] && strcmp(t.kind, thirdPartyKind(m))) return "the pinned image is of another kind than its mode";
  if (!target || strcmp(t.target, target)) return "the pinned image is for another radio chip";
  if (!board || strcmp(t.board, board)) return "the pinned image is for another board";
  if (n != t.size) return "the image is not the size its pin names: refused";
  static const char* const HEX = "0123456789abcdef";
  for (int i = 0; i < 32; i++)
    if (t.sha256[2 * i] != HEX[sha[i] >> 4] || t.sha256[2 * i + 1] != HEX[sha[i] & 15])
      return "the image's SHA-256 is not the one its pin names: refused";
  GblInfo gi;
  const char* why = gblCheck(d, n, &gi);
  if (why) return why;
  // pinned by its SHA-256 in a signed manifest: an image without an application type is taken for the mode it is pinned for
  return imageForMode(m, gi.kind, true);
}

}  // namespace efr
}  // namespace gw
