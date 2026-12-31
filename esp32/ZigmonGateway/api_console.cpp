// ZIGMon ESP32 Gateway - (PROTOCOL.md 11.12) the web console: POST /api/console {line, confirm?, password?} runs ONE
// line of the serial CLI (core_cli.cpp, its own dispatcher, in the loop task) and answers its output; GET /api/console
// the command names for Tab completion.
//
// The admin's only (a web UI session and its CSRF token, as every /api POST; ZIGMon's signed API has no console);
// one command at a time (409), a rate limit (429); the rules of core_console.cpp (refused: webinit, password, secret
// dumps; a typed confirmation for restarts and erasures, the admin password too for factory-reset). The line and
// its output are never logged (they may hold keys): only "console: a command ran (by admin)".
#include "api.h"

#include "core_auth.h"
#include "core_cli.h"
#include "core_cliline.h"
#include "core_console.h"
#include "core_json.h"
#include "core_log.h"
#include "core_registry.h"
#include "core_util.h"
#include "gw_config.h"

namespace gw {
namespace api {

namespace {

console::Rate g_rate;   // the rate limit's state: two numbers (guarded by the gateway lock)

// {"ok":false,"error",...} with the line's secret offset, so the page masks it and keeps it out of its history
void fail(https::Response& r, int status, const char* msg, long secretFrom, const console::Policy* conf = nullptr) {
  JsonDocument d(jsonAlloc());
  d["ok"] = false;
  d["error"] = msg;
  d["secret_from"] = secretFrom;
  if (conf) {
    d["confirm"] = conf->confirm;
    d["password"] = conf->password;
  }
  r.status = status;
  serializeJson(d, r.body);
}

}  // namespace

void consoleGet(https::Response& r) {
  JsonDocument d(jsonAlloc());
  d["ok"] = true;
  cli::commandsJson(d["commands"].to<JsonArray>());
  d["limit_s"] = console::TIME_LIMIT_MS / 1000;
  d["cap"] = (uint32_t)console::OUT_CAP;
  cli::webStatus(d["status"].to<JsonObject>());   // ready / a serial prompt waits / the last failure
  serializeJson(d, r.body);
}

bool consolePrepare(JsonObjectConst in, bool session, bool csrfOk, ConsoleRun& run, https::Response& r) {
  run = ConsoleRun();
  const char* err = nullptr;
  int st = console::gate(session, csrfOk, g_rate, millis(), &err);
  if (st) { https::error(r, st, err); return false; }
  bool fits = true;
  const char* line = jstr(in, "line", GW_CLI_LINE_MAX, &fits);
  if (!fits) { https::error(r, 400, "the line is too long (256 characters at most)"); return false; }
  size_t n = 0;
  const cli::SecretRule* rules = registry::secretRules(&n);
  size_t sf = cli::secretFrom(line, strlen(line), rules, n);
  long secretFrom = sf == (size_t)-1 ? -1 : (long)sf;
  // what it is: tokenized on a copy (the dispatcher tokenizes its own)
  char copy[GW_CLI_LINE_MAX + 1];
  copyStr(copy, sizeof copy, line);
  char* argv[GW_CLI_MAX_ARGS];
  int argc = cli::tokenize(copy, argv, GW_CLI_MAX_ARGS);
  console::Policy p = console::classify(argc < 0 ? 0 : argc, argv);
  secureZero(copy, sizeof copy);
  if (p.refuse) { fail(r, 403, p.refuse, secretFrom); return false; }
  if (!console::confirmed(p, jstr(in, "confirm", 32))) {
    fail(r, 428, p.password ? "type FACTORY RESET and the admin password to confirm" : "type the confirmation word first", secretFrom, &p);
    return false;
  }
  if (p.password) {
    Recheck rc = auth::recheck(jstr(in, "password", 128));
    if (rc == Recheck::Locked) { fail(r, 429, "too many wrong passwords: wait a while", secretFrom); return false; }
    if (rc != Recheck::Ok) { fail(r, 403, "the password is wrong", secretFrom); return false; }
  }
  run.line = line;
  run.kind = p.kind;
  run.secretFrom = secretFrom;
  return true;
}

void consoleRun(ConsoleRun& run, https::Response& r) {
  cli::WebOut o;
  int st = cli::webRun(run.line, console::TIME_LIMIT_MS, o);
  if (st == 409) { fail(r, 409, "another console command is still running: wait for it", run.secretFrom); return; }
  // 503: out of memory (the size), or the loop task did not take the line in time (what it was busy in). (1.3.4) webRun
  // answers 200 when the line ran: 1.3.3 took any non-zero status for a failure, so every command said it could not run
  if (st != 200) { fail(r, 503, o.error ? o.error : "the console could not run the command: try again", run.secretFrom); return; }
  LOGI(console::LOG_TAG, console::LOG_FMT, "admin");   // never the line or its output
  JsonDocument d(jsonAlloc());
  d["ok"] = true;
  d["out"] = o.cap.text();
  d["cut"] = o.cap.cut();
  d["timed_out"] = o.timedOut;
  d["asked"] = o.asked;
  d["secret_from"] = run.secretFrom;
  if (run.kind == console::Kind::Reboot) d["restart"] = "reboot";
  else if (run.kind == console::Kind::FactoryReset) d["restart"] = "factory-reset";
  o.cap.end();   // the capture is freed before the answer is sent
  if (d.overflowed()) { fail(r, 503, "the gateway ran out of memory building the answer", run.secretFrom); return; }
  serializeJson(d, r.body);
}

}  // namespace api
}  // namespace gw
