// ZIGMon ESP32 Gateway - the BLE HID remote's scheduling (see hid_sched.h). Portable.
#include "hid_sched.h"

#include <string.h>

namespace gw {
namespace hidsched {

AdvPlan advertising(const In& in) {
  if (!in.enabled) return AdvPlan{ADV_NONE, 0, 0, 0, "off"};
  if (in.jobRunning) return AdvPlan{ADV_NONE, 0, 0, 0, "a BLE job has the radio"};
  if (in.pairingLeftMs) {
    // pairing: fast and discoverable (20-30 ms), so a TV's or a phone's search finds it at once
    return AdvPlan{ADV_PAIRING, 32, 48, 0x06, "pairing"};
  }
  if (in.connected) return AdvPlan{ADV_NONE, 0, 0, 0, "a host is connected"};
  if (!in.bonded) return AdvPlan{ADV_NONE, 0, 0, 0, "no host paired"};
  // bonded hosts reconnect: 30-50 ms for 30 s after a link ends, then 250-312.5 ms (the Bluetooth HID guidance:
  // fast first, then slow enough to stay out of Wi-Fi's way)
  if (in.idleMs < RECONNECT_FAST_MS) return AdvPlan{ADV_RECONNECT_FAST, 48, 80, 0x04, "reconnecting"};
  return AdvPlan{ADV_RECONNECT_SLOW, 400, 500, 0x04, "reconnecting"};
}

const char* advWord(uint8_t m) {
  return m == ADV_PAIRING ? "pairing" : m == ADV_RECONNECT_FAST || m == ADV_RECONNECT_SLOW ? "reconnecting" : "off";
}

bleduty::Duty scanDuty(const bleduty::Duty& base, bool linkUp) {
  if (!linkUp) return base;
  bleduty::Duty d = base;
  // the share the window may have: 30 % beside Wi-Fi, 60 % of the whole radio
  uint16_t most = (uint16_t)(base.intervalMs * (base.windowMs >= base.intervalMs ? 60u : 30u) / 100u);
  if (d.windowMs > most) {
    d.windowMs = most;
    d.why = "hid link";
  }
  d.pct = (uint8_t)(d.windowMs * 100u / (d.intervalMs ? d.intervalMs : 1));
  return d;
}

namespace {
const ConnParams PARAMS[N_PROFILES] = {
    {24, 40, 4, 500},    // balanced: 30-50 ms, 4, 5 s
    {12, 24, 0, 400},    // fast: 15-30 ms, 0, 4 s
    {40, 80, 9, 600},    // saver: 50-100 ms, 9, 6 s
};
const char* const NAMES[N_PROFILES] = {"balanced", "fast", "saver"};
}  // namespace

ConnParams connParams(uint8_t p) { return PARAMS[p < N_PROFILES ? p : 0]; }
const char* profileName(uint8_t p) { return NAMES[p < N_PROFILES ? p : 0]; }
int profileOf(const char* n) {
  for (int i = 0; n && i < N_PROFILES; i++)
    if (strcmp(n, NAMES[i]) == 0) return i;
  return -1;
}

bool connParamsValid(const ConnParams& p) {
  if (p.minUnits < 6 || p.maxUnits > 3200 || p.minUnits > p.maxUnits) return false;
  if (p.latency > 499 || p.timeoutUnits < 10 || p.timeoutUnits > 3200) return false;
  // timeout (10 ms units) > (1 + latency) * max interval (1.25 ms units) * 2, in 0.25 ms: 40 * t > 10 * (1+l) * max
  return (uint32_t)p.timeoutUnits * 40u > (1u + p.latency) * (uint32_t)p.maxUnits * 10u;
}

uint8_t accept(int known, bool pairing, bool switching, int preferred, bool unencrypted) {
  if (unencrypted) return known >= 0 ? REJECT_NOT_PREFERRED : REJECT_UNKNOWN;
  if (known < 0) return pairing ? ACCEPT_NEW : REJECT_UNKNOWN;
  if (switching && preferred >= 0 && known != preferred && !pairing) return REJECT_NOT_PREFERRED;
  return ACCEPT;
}

const char* acceptWord(uint8_t a) {
  switch (a) {
    case ACCEPT: return "accepted";
    case ACCEPT_NEW: return "paired";
    case REJECT_UNKNOWN: return "not paired with this gateway (pair it first)";
    case REJECT_NOT_PREFERRED: return "another host was chosen";
    default: return "no room";
  }
}

uint8_t advData(uint8_t flags, const char* name, uint8_t out[31]) {
  uint8_t n = 0;
  out[n++] = 2; out[n++] = 0x01; out[n++] = flags;                                   // flags
  out[n++] = 3; out[n++] = 0x19; out[n++] = (uint8_t)(APPEARANCE_KEYBOARD & 0xFF);   // appearance
  out[n++] = (uint8_t)(APPEARANCE_KEYBOARD >> 8);
  out[n++] = 3; out[n++] = 0x03; out[n++] = 0x12; out[n++] = 0x18;                   // complete 16-bit UUIDs: HID
  size_t len = name ? strlen(name) : 0;
  size_t room = 31 - n - 2;
  if (len) {
    bool cut = len > room;
    if (cut) {
      len = room;
      while (len && ((unsigned char)name[len] & 0xC0) == 0x80) len--;   // not in the middle of a UTF-8 character
    }
    out[n++] = (uint8_t)(len + 1);
    out[n++] = cut ? 0x08 : 0x09;                                                     // shortened / complete name
    memcpy(out + n, name, len);
    n = (uint8_t)(n + len);
  }
  return n;
}

}  // namespace hidsched
}  // namespace gw
