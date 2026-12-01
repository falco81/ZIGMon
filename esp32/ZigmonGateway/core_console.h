// ZIGMon ESP32 Gateway - the web console's rules (portable, unit-tested): what a CLI line may do when it comes from
// the web UI (POST /api/console, PROTOCOL.md 11.12), the bounded capture of its output, and the rate limit.
//
// The web console costs nothing while it is not used: no task, no timer, nothing allocated at boot. Each command
// allocates its job and capture buffer (PSRAM first, bigAlloc) and frees them once the answer is built; between
// commands only the job pointer, the last failure's text (core_cli.cpp) and the rate limit's two numbers stay.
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

// ---- the hand-off: one line from the HTTPS task to the loop task (core_cli.cpp runs it there) ---------------------
// Portable (the tests run both sides in two threads). Between commands only the job pointer exists: the HTTPS task
// allocates a job per line (PSRAM first), the loop task checks one pointer per loop() and runs it like a typed line.
enum class Fail : uint8_t {
  None,
  NoMemory,   // the job or its capture could not be allocated (`bytes`)
  LoopLate,   // the loop task did not take the line within the time limit (`stage`: what it was in)
};
struct Why {
  Fail fail = Fail::None;
  size_t bytes = 0;              // NoMemory: the allocation that failed
  const char* stage = nullptr;   // LoopLate: the loop task's stage (loopStage) when the time was up, or null
  uint32_t stageMs = 0;          // ... how long of the wait it stayed in it
};
struct Job;
// The HTTPS task: queues the line and waits at most limitMs while the loop task runs it. 200: done (out holds its
// output), or *timedOut (still running: the output so far, the rest is dropped); 409: another line is queued or runs;
// 503: *why says why (out of memory, the loop task did not take it). capBytes: the capture's size.
int submit(const char* line, uint32_t limitMs, Capture& out, bool* timedOut, bool* asked, Why* why,
           size_t capBytes = OUT_CAP);
// The loop task's side (never blocks; nothing of it runs while no job is there):
bool pending();                                 // a job is there (queued, running or waiting): one pointer read
Job* take(char* line, size_t n);                // the queued job, now running, its line copied out (and wiped); or null
Job* waiting(uint32_t* tag, bool* abandoned);   // the job whose answer waits for a result (waitFor), or null
void print(const char* s, size_t n);            // into the running job's capture (dropped once the answer went out)
void waitFor(Job* j, uint32_t tag, bool asked); // its answer waits: the loop task calls finish() when the result is in
void finish(Job* j, bool asked);                // done: the answer goes out (or the job is freed, if it went already)
// One line for the answer and the System page (never the command line): why a command did not run.
// loopState: the loop task's scheduler state as text (core_cli.cpp), or null.
void failText(const Why& w, uint32_t limitMs, const char* loopState, char* out, size_t n);

// What the loop task is in: a core step's name or a module's id, set before each step of loop() (one pointer store).
// Read only by the web console when the loop task did not take a line in time ("busy: efr32radio").
extern const char* volatile g_loopStage;
inline void loopStage(const char* s) { g_loopStage = s; }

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
