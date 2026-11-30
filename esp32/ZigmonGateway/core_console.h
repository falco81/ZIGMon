// ZIGMon ESP32 Gateway - the web console's rules (portable, unit-tested): what a CLI line may do when it comes from
// the web UI (POST /api/console, PROTOCOL.md 11.12), the bounded capture of its output, and the rate limit.
//
// The web console costs nothing while it is not used: no task, no timer, nothing allocated at boot. Each command
// allocates its capture buffer (PSRAM first, bigAlloc) and frees it once the answer is built; between commands only
// the busy flag (core_cli.cpp) and the rate limit's two numbers stay.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace console {

const size_t OUT_CAP = 32 * 1024;          // the output kept of one command; the rest is cut with a note
const uint32_t TIME_LIMIT_MS = 10000;      // a command that runs longer: its output so far is answered
const char* const TRUNC_NOTE = "\n[... output cut at 32 KB ...]\n";
const char* const WITHHELD = "[private key withheld: not shown over the web]";
// The only line the gateway logs about a command (never the command or its output: they may hold keys).
const char* const LOG_TAG = "console";
const char* const LOG_FMT = "a command ran (by %s)";   // logged as "console: a command ran (by admin)"

enum class Kind : uint8_t {
  Plain,          // runs, its output is the answer
  Waits,          // starts a network test: the answer waits for its result (within the time limit)
  Reboot,         // `reboot`: answered, then restarted (after the answer)
  FactoryReset,   // `factory-reset`: answered, then erased and restarted; asks the admin password too
};

struct Policy {
  Kind kind;
  const char* refuse;     // non-null: not over the web, and why (shown to the user)
  const char* confirm;    // non-null: the word the user must type first (the answer is 428 until then)
  bool password;          // the admin password is asked too (factory-reset)
};

// The rule for a tokenized line (argv as cli::tokenize makes it). argc 0 is Plain.
Policy classify(int argc, char* const* argv);

// The typed confirmation: exact, case-sensitive.
bool confirmed(const Policy& p, const char* typed);

// ---- the capture: bounded, PSRAM, one per command -------------------------------------------------------------
class Capture {
 public:
  Capture() : buf_(nullptr), len_(0), cap_(0), cut_(false) {}
  ~Capture() { end(); }
  bool begin(size_t cap = OUT_CAP);     // allocates cap + 1 bytes (bigAlloc); false when out of memory
  void end();                           // wipes and frees the buffer
  void write(const char* s, size_t n);  // keeps what fits; the rest is dropped and marked cut
  // The text, ending in TRUNC_NOTE when cut; PEM private-key blocks replaced by WITHHELD (scrub()).
  const char* finish();
  const char* text() const { return buf_ ? buf_ : ""; }
  size_t length() const { return len_; }
  bool cut() const { return cut_; }
  bool active() const { return buf_ != nullptr; }
  void swap(Capture& o);                // exchanges the buffers (the web console hands the output over)
  static int live();                    // capture buffers allocated and not yet freed (the tests' leak check)

 private:
  Capture(const Capture&);
  Capture& operator=(const Capture&);
  char* buf_;
  size_t len_, cap_;
  bool cut_;
};

// Replaces every "-----BEGIN ... PRIVATE KEY-----" ... "-----END ... PRIVATE KEY-----" block in s (in place) by
// WITHHELD; a block without its END line is withheld to the end. s has room for cap bytes + its NUL (the note may be
// longer than a cut block). Returns the new length.
size_t scrub(char* s, size_t len, size_t cap);

// ---- the rate limit: a token bucket -----------------------------------------------------------------------------
struct Rate {
  uint32_t atMs = 0;
  uint8_t tokens = 0;
  bool started = false;
};
const uint8_t RATE_BURST = 8;              // commands in a row
const uint32_t RATE_REFILL_MS = 500;       // then one every half second
bool rateTake(Rate& r, uint32_t nowMs);

// ---- the request's gate, in order: 401 (no session), 403 (bad CSRF), 429 (too fast) -----------------------------
// (Every web UI session is the admin's: the gateway has one account, PROTOCOL.md 2. ZIGMon's signed API has no
// console: /zigmon/v1/console answers 403.)
int gate(bool session, bool csrfOk, Rate& r, uint32_t nowMs, const char** err);

}  // namespace console
}  // namespace gw
