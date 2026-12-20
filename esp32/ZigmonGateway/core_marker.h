// ZIGMon ESP32 Gateway - the firmware marker (PROTOCOL.md 10.1), built at compile time.
//
//   ZGWFW1|<version>|<chip>|<protocol>|<build unix>|      e.g. ZGWFW1|1.0.3|esp32s3|1|1764400000|
//   ZGWFW1|<version>|<chip>|<protocol>|<build unix>|<board>|   (Ethernet) a board's own image, e.g.
//                                                  ZGWFW1|1.1.0|esp32s3|1|1795908796|slzb-06mg26u|
// The generic board's marker is as it always was (no sixth field): every reader that knows five
// fields still finds it, and "no board" means "generic" (core_board.h).
//
// core_ota.cpp keeps one instance in the image's rodata (__attribute__((used)) and referenced),
// so ZIGMon and the gateway find it by scanning the exported ZigmonGateway.ino.bin. The build
// time is __DATE__/__TIME__ read as UTC, unless the build defines GW_BUILD_UNIX. Portable: the
// native tests check the date arithmetic and that the result parses (core_otalogic.h).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "core_board.h"
#include "gw_config.h"

// The chip the sketch is built for, as the contract spells it.
#if defined(CONFIG_IDF_TARGET_ESP32S3)
#  define GW_CHIP_NAME "esp32s3"
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
#  define GW_CHIP_NAME "esp32c3"
#elif defined(CONFIG_IDF_TARGET_ESP32C5)
#  define GW_CHIP_NAME "esp32c5"
#elif defined(CONFIG_IDF_TARGET_ESP32)
#  define GW_CHIP_NAME "esp32"
#elif defined(CONFIG_IDF_TARGET)
#  define GW_CHIP_NAME CONFIG_IDF_TARGET
#else
#  define GW_CHIP_NAME "esp32"
#endif

namespace gw {
namespace marker {

static const size_t TEXT_MAX = 64;
struct Text {
  char s[TEXT_MAX];
};

constexpr bool same3(const char* a, const char* b) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; }

// "Jan".."Dec" -> 1..12 (0 if not a month)
constexpr unsigned monthOf(const char* m) {
  return same3(m, "Jan") ? 1 : same3(m, "Feb") ? 2 : same3(m, "Mar") ? 3 : same3(m, "Apr") ? 4
       : same3(m, "May") ? 5 : same3(m, "Jun") ? 6 : same3(m, "Jul") ? 7 : same3(m, "Aug") ? 8
       : same3(m, "Sep") ? 9 : same3(m, "Oct") ? 10 : same3(m, "Nov") ? 11 : same3(m, "Dec") ? 12 : 0;
}

constexpr unsigned digit(char c) { return (c >= '0' && c <= '9') ? (unsigned)(c - '0') : 0; }

// Days since 1970-01-01 of a civil date (Howard Hinnant's days_from_civil).
constexpr int64_t daysFromCivil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2 ? 1 : 0;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

// __DATE__ ("Nov 28 2026", the day space-padded) and __TIME__ ("12:34:56") as Unix seconds (UTC).
constexpr uint32_t unixOf(const char* date, const char* time) {
  return (uint32_t)(daysFromCivil(digit(date[7]) * 1000 + digit(date[8]) * 100 + digit(date[9]) * 10 + digit(date[10]),
                                  monthOf(date), digit(date[4]) * 10 + digit(date[5])) * 86400 +
                    (digit(time[0]) * 10 + digit(time[1])) * 3600 + (digit(time[3]) * 10 + digit(time[4])) * 60 +
                    digit(time[6]) * 10 + digit(time[7]));
}

// Appends s at t.s[at...]; returns the new end (never past TEXT_MAX - 1).
constexpr size_t put(Text& t, size_t at, const char* s) {
  for (size_t i = 0; s[i] && at < TEXT_MAX - 1; i++) t.s[at++] = s[i];
  return at;
}

constexpr size_t putNum(Text& t, size_t at, uint32_t v) {
  char d[11] = {};
  size_t n = 0;
  do { d[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 10);
  while (n && at < TEXT_MAX - 1) t.s[at++] = d[--n];
  return at;
}

constexpr Text make(const char* version, const char* chip, uint32_t protocol, uint32_t build, const char* board = "") {
  Text t = {};
  size_t at = put(t, 0, "ZGWFW1|");
  at = put(t, at, version);
  at = put(t, at, "|");
  at = put(t, at, chip);
  at = put(t, at, "|");
  at = putNum(t, at, protocol);
  at = put(t, at, "|");
  at = putNum(t, at, build);
  at = put(t, at, "|");
  if (board && board[0]) {   // (Ethernet) not for the generic board
    at = put(t, at, board);
    at = put(t, at, "|");
  }
  t.s[at] = 0;
  return t;
}

}  // namespace marker
}  // namespace gw

// (Ethernet) The board field of this build's marker: none for the generic board.
#if GW_BOARD == GW_BOARD_GENERIC_S3
#  define GW_MARKER_BOARD ""
#else
#  define GW_MARKER_BOARD GW_BOARD_KEY
#endif

#ifndef GW_BUILD_UNIX
#  define GW_BUILD_UNIX (::gw::marker::unixOf(__DATE__, __TIME__))
#endif
