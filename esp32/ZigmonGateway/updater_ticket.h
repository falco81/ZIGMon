// ZIGMon ESP32 Gateway - the hand-over to the updater (firmware 1.12.0, PROTOCOL.md 24.7): portable, shared by the app
// (core_ota.cpp) and the updater (esp32/ZigmonUpdater), unit-tested in esp32/tests/test_audio.cpp.
//
// A board whose flash holds ONE app slot (the ESP32-WROOM-32: 4 MB, partitions_esp32-wroom32.csv) cannot write a new app
// while it runs from that slot. Asked to update (ZIGMon's /firmware/begin, the web UI's upload, a GitHub update), the app
// checks what it can (the size, the SHA-256's form, the version and the downgrade rule, the chip), writes this ticket
// to NVS (namespace "zgw_upd", key "t"), makes the updater (the factory partition) the boot partition and restarts. The
// updater reads the ticket and takes the image (ZIGMon's chunks, the browser's, or the download it names), checks the
// SHA-256 and the marker (chip, board, version, downgrade) as the app's own OTA does, writes the app slot and boots it
// (on trial: the app goes back to the updater unless it is confirmed). The updater never erases itself: a failed update
// leaves it running, with a status page and a retry.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace gw {
namespace upd {

static const char* const NS = "zgw_upd";
static const char* const KEY = "t";
static const uint32_t TTL_S = 3600;          // a ticket is good for an hour (then the updater boots the app again)
static const uint32_t IDLE_S = 600;          // no data for 10 min: the updater gives up (the app is booted when intact)

enum By : uint8_t { BY_ZIGMON = 0, BY_WEB = 1, BY_GITHUB = 2 };

struct Ticket {
  uint8_t ver;            // 1
  uint8_t by;             // By
  uint8_t downgrade;      // a downgrade was asked for
  uint8_t pad;
  uint32_t size;          // the image's bytes
  uint32_t at;            // Unix s when it was written (0: the clock was not set)
  char sha256[65];        // 64 lowercase hex
  char version[18];       // the new version
  char from[18];          // the app's version that wrote it (the downgrade rule)
  char token[33];         // BY_WEB: 32 hex the browser sends along (X-Upd-Token); "" otherwise
  char url[256];          // BY_GITHUB: where the image is (its SHA-256 and size from the signed firmware.json)
};

// nullptr when the ticket is well-formed, else why. maxSize: the app slot's size.
inline const char* problem(const Ticket& t, uint32_t maxSize) {
  if (t.ver != 1) return "not a ticket (version)";
  if (t.by > BY_GITHUB) return "unknown source";
  if (t.size < 4096 || t.size > maxSize) return "size out of range";
  if (strnlen(t.sha256, sizeof t.sha256) != 64) return "sha256: 64 hex";
  for (int i = 0; i < 64; i++) {
    char c = t.sha256[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return "sha256: lowercase hex";
  }
  if (!t.version[0] || strnlen(t.version, sizeof t.version) >= sizeof t.version) return "version";
  if (strnlen(t.from, sizeof t.from) >= sizeof t.from) return "from";
  if (strnlen(t.token, sizeof t.token) >= sizeof t.token) return "token";
  if (t.by == BY_WEB && strlen(t.token) != 32) return "a web upload needs its token";
  if (strnlen(t.url, sizeof t.url) >= sizeof t.url) return "url";
  if (t.by == BY_GITHUB && strncmp(t.url, "https://", 8) != 0 && strncmp(t.url, "http://", 7) != 0) return "url: http(s)://";
  return nullptr;
}

// The ticket expired (by its time, when both clocks are known)?
inline bool expired(const Ticket& t, uint32_t now) { return t.at && now >= 1700000000UL && now - t.at > TTL_S; }

// Constant-time token check (the browser's X-Upd-Token against the ticket's).
inline bool tokenOk(const Ticket& t, const char* given) {
  size_t n = strlen(t.token);
  if (n != 32 || !given || strlen(given) != n) return false;
  uint8_t d = 0;
  for (size_t i = 0; i < n; i++) d |= (uint8_t)(t.token[i] ^ given[i]);
  return d == 0;
}

}  // namespace upd
}  // namespace gw
