// ZIGMon ESP32 Gateway - the web console's rules (see core_console.h).
#include "core_console.h"

#include <string.h>

#include "core_mem.h"
#include "core_util.h"

namespace gw {
namespace console {

namespace {

bool is(const char* a, const char* b) { return a && strcmp(a, b) == 0; }

int g_live = 0;

Policy plain() { return Policy{Kind::Plain, nullptr, nullptr, false}; }
Policy refused(const char* why) { return Policy{Kind::Plain, why, nullptr, false}; }
Policy confirm(Kind k, const char* word) { return Policy{k, nullptr, word, false}; }

}  // namespace

Policy classify(int argc, char* const* argv) {
  if (argc <= 0) return plain();
  const char* c = argv[0];
  const char* a1 = argc >= 2 ? argv[1] : "";
  const char* a2 = argc >= 3 ? argv[2] : "";
  // First run only, and interactive: never over the web.
  if (is(c, "webinit"))
    return refused("webinit re-opens the first-run password page of a new gateway: it is for the serial console only");
  if (is(c, "password"))
    return refused("password asks for the new password on the serial console: change it on System > Password");
  if (is(c, "yeelock") && is(a1, "fetch"))
    return refused("yeelock fetch asks for the Yeelock account password: use Import from the Yeelock cloud on the Yeelock page");
  // (secret dumps) nothing of the CLI prints a key in full (they are masked as on the web UI); a command that would
  // print the TLS private key or a module's keys is refused here by name, and scrub() withholds a PEM private key
  if ((is(c, "cert") || is(c, "tls")) && (is(a1, "key") || is(a1, "export") || is(a1, "private")))
    return refused("the TLS private key never leaves the gateway");
  if (is(a1, "export") || is(a1, "dump") || (is(a1, "key") && (is(a2, "show") || is(a2, "export"))))
    return refused("keys are not shown over the web: the web UI's pages show what can be shown (masked)");
  // Restarts and erasures: a typed confirmation first; the answer goes out before the gateway restarts.
  if (is(c, "reboot")) return confirm(Kind::Reboot, "reboot");
  if (is(c, "factory-reset")) {
    Policy p = confirm(Kind::FactoryReset, "FACTORY RESET");
    p.password = true;
    return p;
  }
  if (is(c, "fw") && is(a1, "rollback")) return confirm(Kind::Plain, "rollback");
  if (is(c, "fw") && is(a1, "boot-other")) return confirm(Kind::Plain, "boot-other");
  if (is(c, "fw") && is(a1, "github") && is(a2, "install")) return confirm(Kind::Plain, "install");
  if (is(c, "datafs") && is(a1, "on")) return confirm(Kind::Plain, "erase");
  if (is(c, "wifi") && is(a1, "forget")) return confirm(Kind::Plain, "forget");
  if (is(c, "unpair")) return confirm(Kind::Plain, "unpair");
  // Network tests: started here, their result follows (core_nettest): the answer waits for it.
  if (is(c, "net") && ((is(a1, "test") && argc >= 3 && !is(a2, "last")) || is(a1, "ping") || (is(a1, "ntp") && is(a2, "sync"))))
    return Policy{Kind::Waits, nullptr, nullptr, false};
  return plain();
}

bool confirmed(const Policy& p, const char* typed) {
  if (!p.confirm) return true;
  return typed && strcmp(typed, p.confirm) == 0;
}

// ---- the capture ----------------------------------------------------------------------------------------------

bool Capture::begin(size_t cap) {
  end();
  buf_ = (char*)bigAlloc(cap + 1);
  if (!buf_) return false;
  g_live++;
  cap_ = cap;
  len_ = 0;
  cut_ = false;
  return true;
}

void Capture::end() {
  if (!buf_) return;
  secureZero(buf_, cap_ + 1);
  bigFree(buf_);
  buf_ = nullptr;
  g_live--;
  len_ = cap_ = 0;
  cut_ = false;
}

void Capture::write(const char* s, size_t n) {
  if (!buf_ || !s) return;
  size_t room = cap_ - len_;
  if (n > room) {
    cut_ = true;
    n = room;
  }
  memcpy(buf_ + len_, s, n);
  len_ += n;
  buf_[len_] = 0;
}

const char* Capture::finish() {
  if (!buf_) return "";
  len_ = scrub(buf_, len_, cap_);
  if (cut_) {
    size_t nl = strlen(TRUNC_NOTE);
    size_t at = len_ + nl > cap_ ? cap_ - nl : len_;
    memcpy(buf_ + at, TRUNC_NOTE, nl);
    len_ = at + nl;
    buf_[len_] = 0;
  }
  return buf_;
}

void Capture::swap(Capture& o) {
  char* b = buf_; size_t l = len_, c = cap_; bool u = cut_;
  buf_ = o.buf_; len_ = o.len_; cap_ = o.cap_; cut_ = o.cut_;
  o.buf_ = b; o.len_ = l; o.cap_ = c; o.cut_ = u;
}

int Capture::live() { return g_live; }

size_t scrub(char* s, size_t len, size_t cap) {
  static const char BEGIN[] = "-----BEGIN ";
  static const char END[] = "-----END ";
  static const char PK[] = "PRIVATE KEY-----";
  const size_t wl = strlen(WITHHELD);
  size_t i = 0;
  while (i < len) {
    char* b = strstr(s + i, BEGIN);
    if (!b || (size_t)(b - s) >= len) break;
    size_t at = (size_t)(b - s);
    // the BEGIN line must name a private key
    char* eol = strchr(b, '\n');
    size_t lineEnd = eol ? (size_t)(eol - s) : len;
    bool pk = false;
    for (size_t k = at; k + sizeof PK - 1 <= lineEnd; k++)
      if (memcmp(s + k, PK, sizeof PK - 1) == 0) { pk = true; break; }
    if (!pk) { i = at + 1; continue; }
    // up to the end of the END line (or the end of the text)
    size_t stop = len;
    char* e = strstr(b + 1, END);
    if (e && (size_t)(e - s) < len) {
      char* e2 = strstr(e, PK);
      if (e2) stop = (size_t)(e2 - s) + sizeof PK - 1;
      if (stop > len) stop = len;
    }
    // the block replaced by the note: in place, growing into the room the buffer has (a short, cut block)
    size_t blk = stop - at;
    secureZero(s + at, blk);
    if (wl <= blk || len - blk + wl <= cap) {
      memmove(s + at + wl, s + stop, len - stop);
      memcpy(s + at, WITHHELD, wl);
      len = len - blk + wl;
      i = at + wl;
    } else {   // no room for the note: the block is dropped
      memmove(s + at, s + stop, len - stop);
      len -= blk;
      i = at;
    }
    s[len] = 0;
  }
  return len;
}

// ---- the rate limit and the gate -------------------------------------------------------------------------------

bool rateTake(Rate& r, uint32_t nowMs) {
  if (!r.started) {
    r.started = true;
    r.tokens = RATE_BURST;
    r.atMs = nowMs;
  }
  uint32_t el = nowMs - r.atMs;
  if (el >= RATE_REFILL_MS) {
    uint32_t add = el / RATE_REFILL_MS;
    uint32_t t = r.tokens + add;
    r.tokens = (uint8_t)(t > RATE_BURST ? RATE_BURST : t);
    r.atMs += add * RATE_REFILL_MS;
    if (r.tokens == RATE_BURST) r.atMs = nowMs;
  }
  if (!r.tokens) return false;
  r.tokens--;
  return true;
}

int gate(bool session, bool csrfOk, Rate& r, uint32_t nowMs, const char** err) {
  const char* dummy;
  if (!err) err = &dummy;
  if (!session) { *err = "log in first"; return 401; }
  if (!csrfOk) { *err = "bad CSRF token: reload the page"; return 403; }
  if (!rateTake(r, nowMs)) { *err = "too many commands: wait a moment"; return 429; }
  *err = nullptr;
  return 0;
}

}  // namespace console
}  // namespace gw
