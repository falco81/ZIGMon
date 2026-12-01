// (PROTOCOL.md 11.12) The web console's rules (core_console.cpp): what a CLI line from the web UI may do, the bounded
// capture of its output (and that no buffer stays allocated after a command), private keys withheld, the rate limit
// and the gate (the admin's session and CSRF token only). Every key here is made up.
#include <stdio.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

#include "../ZigmonGateway/core_cliline.h"
#include "../ZigmonGateway/core_console.h"

using namespace gw;

// (AddressSanitizer) the out-of-memory test asks for more than any heap: NULL, as on the gateway, not an abort
extern "C" const char* __asan_default_options() { return "allocator_may_return_null=1"; }

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

static console::Policy pol(const char* line) {
  static char buf[GW_CLI_LINE_MAX + 1];
  snprintf(buf, sizeof buf, "%s", line);
  char* argv[GW_CLI_MAX_ARGS];
  int argc = cli::tokenize(buf, argv, GW_CLI_MAX_ARGS);
  return console::classify(argc < 0 ? 0 : argc, argv);
}

static void testRules() {
  printf("the web console's rules\n");
  // first run only / interactive: never over the web
  CHECK(pol("webinit").refuse && strstr(pol("webinit").refuse, "serial console"));
  CHECK(pol("password").refuse && strstr(pol("password").refuse, "System > Password"));
  CHECK(pol("yeelock fetch 420 123456789").refuse);
  // secret dumps
  CHECK(pol("cert key").refuse && strstr(pol("cert key").refuse, "private key"));
  CHECK(pol("tls export").refuse);
  CHECK(pol("yeelock export").refuse);
  CHECK(pol("blesense dump").refuse);
  CHECK(pol("yeelock key show front").refuse);
  // what the CLI already masks runs (the key typed in is the request's, never printed back)
  CHECK(!pol("blesense key s1 00112233445566778899aabbccddeeff").refuse);
  CHECK(!pol("yeelock key front 0011223344556677").refuse && !pol("yeelock key front 0011223344556677").confirm);
  CHECK(!pol("yeelock list").refuse);
  // plain commands
  for (const char* l : {"help", "status", "efr32radio status", "mem", "net", "fw", "log", "modules", "", "fingerprint"}) {
    console::Policy p = pol(l);
    CHECK(!p.refuse && !p.confirm && p.kind == console::Kind::Plain);
  }
  // restarts and erasures: a typed word first
  console::Policy r = pol("reboot");
  CHECK(r.kind == console::Kind::Reboot && r.confirm && !strcmp(r.confirm, "reboot") && !r.password);
  CHECK(!console::confirmed(r, nullptr) && !console::confirmed(r, "") && !console::confirmed(r, "Reboot") && console::confirmed(r, "reboot"));
  console::Policy f = pol("factory-reset");
  CHECK(f.kind == console::Kind::FactoryReset && f.password && !strcmp(f.confirm, "FACTORY RESET"));
  CHECK(pol("factory-reset YES").kind == console::Kind::FactoryReset);   // the serial two-step is not a way round
  CHECK(!console::confirmed(f, "factory reset") && console::confirmed(f, "FACTORY RESET"));
  CHECK(!strcmp(pol("fw rollback").confirm, "rollback") && !strcmp(pol("fw boot-other").confirm, "boot-other"));
  CHECK(!strcmp(pol("fw github install").confirm, "install") && !pol("fw github check").confirm);
  CHECK(!strcmp(pol("datafs on erase").confirm, "erase") && !pol("datafs").confirm);
  CHECK(!strcmp(pol("wifi forget").confirm, "forget") && !pol("wifi scan").confirm && !strcmp(pol("unpair").confirm, "unpair"));
  CHECK(console::confirmed(pol("status"), nullptr));
  // network tests: the answer waits for the result
  CHECK(pol("net test dns example.org").kind == console::Kind::Waits);
  CHECK(pol("net ping").kind == console::Kind::Waits && pol("net ntp sync").kind == console::Kind::Waits);
  CHECK(pol("net test last").kind == console::Kind::Plain && pol("net ntp interval 60").kind == console::Kind::Plain);
}

static void testCapture() {
  printf("the capture: bounded, PSRAM, freed after the command\n");
  CHECK(console::Capture::live() == 0);
  {
    console::Capture c;
    CHECK(!c.active() && !strcmp(c.text(), "") && !strcmp(c.finish(), ""));
    c.write("lost", 4);   // before begin: nothing
    CHECK(c.begin());
    CHECK(console::Capture::live() == 1);
    c.write("zgw status\n", 11);
    c.write(nullptr, 3);
    CHECK(!strcmp(c.text(), "zgw status\n") && !c.cut());
    c.end();
    CHECK(console::Capture::live() == 0 && !c.active());
    // a command that prints more than the cap: cut, with the note, never longer than the cap
    CHECK(c.begin(64));
    std::string big(200, 'x');
    for (int i = 0; i < 5; i++) c.write(big.c_str(), big.size());
    CHECK(c.cut() && c.length() == 64);
    const char* t = c.finish();
    CHECK(strstr(t, "output cut at 32 KB") && strlen(t) <= 64 && c.length() == strlen(t));
    // the web console's hand-over: the job's capture swapped into the answer's, then the job freed
    console::Capture answer;
    answer.swap(c);
    CHECK(!c.active() && answer.active() && console::Capture::live() == 1);
    c.end();
    answer.end();
    CHECK(console::Capture::live() == 0);
    // the default cap is 32 KB
    CHECK(c.begin());
    std::string kb(1024, 'y');
    for (int i = 0; i < 40; i++) c.write(kb.c_str(), kb.size());
    c.finish();
    CHECK(c.cut() && c.length() <= console::OUT_CAP);
  }   // the destructor frees too
  CHECK(console::Capture::live() == 0);
}

static void testScrub() {
  printf("private keys withheld from the output\n");
  console::Capture c;
  CHECK(c.begin());
  const char* pem = "before\n-----BEGIN PRIVATE KEY-----\nMC4CAQAwBQYDK2VwBCIEINOTAREALKEYNOTAREALKEYNOTAREALKEY00\n-----END PRIVATE KEY-----\nafter\n";
  c.write(pem, strlen(pem));
  std::string t = c.finish();
  CHECK(t.find("NOTAREALKEY") == std::string::npos);
  CHECK(t.find(console::WITHHELD) != std::string::npos && t.find("before\n") == 0 && t.find("\nafter\n") != std::string::npos);
  c.end();
  // an EC key, and one cut before its END line; a certificate stays
  char b[512];
  snprintf(b, sizeof b, "-----BEGIN CERTIFICATE-----\nPUBLICPART\n-----END CERTIFICATE-----\n-----BEGIN EC PRIVATE KEY-----\nSECRETPART");
  size_t n = console::scrub(b, strlen(b), sizeof b - 1);
  CHECK(n == strlen(b) && strstr(b, "PUBLICPART") && !strstr(b, "SECRETPART") && strstr(b, console::WITHHELD));
  snprintf(b, sizeof b, "-----BEGIN RSA PRIVATE KEY-----\nAAAA\n-----END RSA PRIVATE KEY-----x-----BEGIN PRIVATE KEY-----\nBBBB\n-----END PRIVATE KEY-----");
  console::scrub(b, strlen(b), sizeof b - 1);
  CHECK(!strstr(b, "AAAA") && !strstr(b, "BBBB") && strstr(b, "x"));
  CHECK(console::Capture::live() == 0);
}

static void testGate() {
  printf("the gate: the admin's session and CSRF token, the rate limit\n");
  console::Rate r;
  const char* err = nullptr;
  CHECK(console::gate(false, true, r, 1000, &err) == 401 && err);
  CHECK(console::gate(true, false, r, 1000, &err) == 403 && strstr(err, "CSRF"));
  CHECK(!r.started);   // refused requests cost no token
  int ok = 0;
  for (int i = 0; i < 20; i++) ok += console::gate(true, true, r, 1000, &err) == 0;
  CHECK(ok == console::RATE_BURST);
  CHECK(console::gate(true, true, r, 1000, &err) == 429 && strstr(err, "too many"));
  CHECK(console::gate(true, true, r, 1000 + console::RATE_REFILL_MS, &err) == 0);
  CHECK(console::gate(true, true, r, 1000 + console::RATE_REFILL_MS + 10, &err) == 429);
  // after a pause the burst is back, never more
  ok = 0;
  for (int i = 0; i < 20; i++) ok += console::gate(true, true, r, 600000, &err) == 0;
  CHECK(ok == console::RATE_BURST);
  // millis() wrapping
  console::Rate w;
  CHECK(console::rateTake(w, 0xFFFFFF00u));
  for (int i = 0; i < 7; i++) console::rateTake(w, 0xFFFFFF00u);
  CHECK(!console::rateTake(w, 0xFFFFFF00u) && console::rateTake(w, 0xFFFFFF00u + console::RATE_REFILL_MS));
}

static void testLogLine() {
  printf("the log line: no content\n");
  CHECK(!strcmp(console::LOG_TAG, "console"));
  // one %s (who), nothing else to fill in: the line and the output have no way into it
  const char* f = console::LOG_FMT;
  int pct = 0;
  for (const char* p = f; *p; p++) pct += *p == '%';
  CHECK(pct == 1 && strstr(f, "%s") && strstr(f, "a command ran (by "));
}

// ---- the hand-off between the two tasks, simulated by two threads ------------------------------------------------
// The "loop task" below does what core_cli.cpp's webStep() does (pending, waiting, take, the dispatcher, finish), and
// names its steps as ZigmonGateway.ino's loop() does; the test's own thread is the HTTPS task (console::submit).
struct FakeLoop {
  std::atomic<bool> stop{false}, stuck{false};
  std::atomic<uint32_t> result{0};   // the "network test"'s result counter (nettest::seq)
  std::thread t;
  void start() {
    t = std::thread([this] {
      while (!stop) {
        console::loopStage("cli");
        step();
        console::loopStage("efr32radio");   // a module's loop(): stuck = it does not return
        while (stuck && !stop) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        console::loopStage("idle");
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
    });
  }
  void end() {
    stop = true;
    if (t.joinable()) t.join();
  }
  static void say(const char* s) { console::print(s, strlen(s)); }
  void step() {
    if (!console::pending()) return;
    uint32_t tag = 0;
    bool ab = false;
    if (console::Job* w = console::waiting(&tag, &ab)) {
      if (!ab && result == tag) return;   // still running
      if (!ab) say("test: ok\n");
      console::finish(w, false);
      return;
    }
    char line[GW_CLI_LINE_MAX + 1];
    console::Job* j = console::take(line, sizeof line);
    if (!j) return;
    if (!strcmp(line, "help")) say("help  every command, one line each\n");
    else if (!strcmp(line, "slow")) {
      say("slow: started\n");
      std::this_thread::sleep_for(std::chrono::milliseconds(400));
      say("slow: the end\n");
    } else if (!strcmp(line, "net test")) {
      say("testing...\n");
      console::waitFor(j, result, false);
      std::thread([this] { std::this_thread::sleep_for(std::chrono::milliseconds(60)); result++; }).detach();
      return;
    } else if (!strcmp(line, "ask")) {
      console::finish(j, true);
      return;
    } else say("unknown command\n");
    console::finish(j, false);
  }
};

static void testHandoff() {
  printf("the hand-off: the HTTPS task queues, the loop task runs it\n");
  FakeLoop lp;
  lp.start();
  console::Capture out;
  bool to = false, asked = false;
  console::Why why;
  CHECK(console::submit("help", 2000, out, &to, &asked, &why) == 200);
  CHECK(strstr(out.text(), "every command") && !to && !asked && why.fail == console::Fail::None);
  out.end();
  CHECK(!console::pending() && console::Capture::live() == 0);
  // a command that waits for a result (a network test): answered with it
  CHECK(console::submit("net test", 2000, out, &to, &asked, &why) == 200);
  CHECK(strstr(out.text(), "testing...") && strstr(out.text(), "test: ok") && !to);
  out.end();
  CHECK(console::submit("ask", 2000, out, &to, &asked, &why) == 200 && asked);
  out.end();
  // still running at the limit: its output so far, the rest dropped; the loop task frees the job when it ends,
  // and until then another line is 409
  CHECK(console::submit("slow", 150, out, &to, &asked, &why) == 200);
  CHECK(to && strstr(out.text(), "slow: started") && !strstr(out.text(), "the end"));
  out.end();
  console::Capture o2;
  CHECK(console::submit("help", 50, o2, &to, &asked, &why) == 409 && !o2.active());
  for (int i = 0; i < 200 && console::pending(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  CHECK(!console::pending() && console::Capture::live() == 0);
  lp.end();
}

// The user's 503: the loop task never took the line. It is told apart from the rest and says where the loop was.
static void testLoopLate() {
  printf("the loop task did not take the line: told apart, with what it was busy in\n");
  FakeLoop lp;
  lp.stuck = true;
  lp.start();
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  console::Capture out;
  bool to = false, asked = false;
  console::Why why;
  CHECK(console::submit("help", 300, out, &to, &asked, &why) == 503);
  CHECK(why.fail == console::Fail::LoopLate && why.stage && !strcmp(why.stage, "efr32radio") && why.stageMs >= 280);
  CHECK(!out.active() && !console::pending() && console::Capture::live() == 0);   // taken back, freed
  char t[200];
  console::failText(why, 10000, nullptr, t, sizeof t);
  CHECK(strstr(t, "main loop did not pick the command up within 10 s") && strstr(t, "busy: efr32radio"));
  why.stageMs = 10000;
  console::failText(why, 10000, "it was blocked (waiting for a lock, a delay or a driver)", t, sizeof t);
  CHECK(strstr(t, "busy: efr32radio, the whole time; it was blocked"));
  // once the loop moves on, the next line runs: nothing stale was left behind
  lp.stuck = false;
  CHECK(console::submit("help", 2000, out, &to, &asked, &why) == 200 && strstr(out.text(), "every command"));
  out.end();
  lp.end();
  // no loop task at all
  console::loopStage(nullptr);
  CHECK(console::submit("help", 60, out, &to, &asked, &why) == 503 && why.fail == console::Fail::LoopLate && !why.stage);
  console::failText(why, 10000, nullptr, t, sizeof t);
  CHECK(strstr(t, "busy: not known"));
  CHECK(console::Capture::live() == 0);
}

static void testNoMemory() {
  printf("out of memory: told apart, with the size\n");
  console::Capture out;
  bool to = false, asked = false;
  console::Why why;
  const size_t huge = (size_t)1 << 46;   // more than any heap: the capture cannot be allocated
  CHECK(console::submit("help", 100, out, &to, &asked, &why, huge) == 503);
  CHECK(why.fail == console::Fail::NoMemory && why.bytes == huge + 1 && !console::pending() && console::Capture::live() == 0);
  char t[200];
  console::failText(why, 10000, nullptr, t, sizeof t);
  char want[64];
  snprintf(want, sizeof want, "could not allocate %zu bytes", huge + 1);
  CHECK(strstr(t, "out of memory") && strstr(t, want));
  // the generic "busy (or low on memory)" is gone: every 503 says which
  console::Why none;
  console::failText(none, 10000, nullptr, t, sizeof t);
  CHECK(t[0] == 0);
}

int main() {
  testRules();
  testCapture();
  testScrub();
  testGate();
  testLogLine();
  testHandoff();
  testLoopLate();
  testNoMemory();
  printf("web console: %d passed, %d FAIL\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
