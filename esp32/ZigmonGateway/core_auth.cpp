// ZIGMon ESP32 Gateway - web UI authentication.
#include "core_auth.h"

#include "core_authlogic.h"
#include "core_config.h"
#include "core_crypto.h"
#include "core_log.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"
#if GW_IS_LINUX
#include <fcntl.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "linux_platform.h"
#endif

namespace gw {
namespace auth {

static SessionTable g_sessions;
static LoginThrottle g_throttle;
static SsoTokens g_sso;   // (1.15.5) RAM only: never saved, never logged
static uint32_t g_firstRunUntil = 0;

#if GW_IS_LINUX
// (Pi) the sessions in the data folder (0600, the folder 0700): a service restart or an update keeps the web logins
static std::string sessFile() { return std::string(gwLinuxDataDir()) + "/sessions.bin"; }
static void saveSessions() {
  std::string p = sessFile(), tmp = p + ".tmp";
  int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) return;
  bool ok = write(fd, g_sessions.raw(), g_sessions.rawSize()) == (ssize_t)g_sessions.rawSize();
  close(fd);
  if (ok) rename(tmp.c_str(), p.c_str());
  else unlink(tmp.c_str());
}
static void loadSessions() {
  int fd = open(sessFile().c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return;
  std::vector<char> b(g_sessions.rawSize() + 1);
  ssize_t n = read(fd, b.data(), b.size());
  close(fd);
  if (n > 0) g_sessions.setRaw(b.data(), (size_t)n);
}
#else
static void saveSessions() {}
static void loadSessions() {}
#endif

void begin() {
  g_firstRunUntil = monoS() + GW_FIRSTRUN_WINDOW_S;
  loadSessions();
}

bool passwordSet() { return config::hasPassword(); }

bool firstRunOpen() { return !passwordSet() && monoS() < g_firstRunUntil; }
uint32_t firstRunLeft() { return firstRunOpen() ? g_firstRunUntil - monoS() : 0; }

void openFirstRun() {
  g_firstRunUntil = monoS() + GW_FIRSTRUN_WINDOW_S;
  LOGI("auth", "first-run page open for 10 minutes");
}

static bool validPassword(const char* pw, String& err) {
  size_t n = pw ? strlen(pw) : 0;
  if (n < GW_PASSWORD_MIN) { err = "the password needs at least 8 characters"; return false; }
  if (n > GW_PASSWORD_MAX) { err = "the password may have at most 64 characters"; return false; }
  if (!isCleanText(pw, GW_PASSWORD_MAX)) { err = "control characters are not allowed"; return false; }
  return true;
}

bool setPassword(const char* pw, String& err) {
  if (!validPassword(pw, err)) return false;
  uint8_t salt[GW_PBKDF2_SALT], dk[32];
  crypto::randomBytes(salt, sizeof salt);
  crypto::pbkdf2Sha256((const uint8_t*)pw, strlen(pw), salt, sizeof salt, GW_PBKDF2_ROUNDS, dk, 32);
  bool ok = config::setPassword(salt, dk, GW_PBKDF2_ROUNDS);
  secureZero(dk, sizeof dk);
  if (!ok) { err = "could not save to NVS"; return false; }
  g_sessions.clear();
  g_sso.clear();    // (1.15.5) a sign-in from ZIGMon asked for before the change is void too
  saveSessions();   // (1.15.0) the Pi keeps sessions in a file: cleared there too, or a restart brought them back
  g_throttle.reset();
  g_firstRunUntil = 0;
  LOGI("auth", "admin password changed; all sessions logged out");
  return true;
}

bool checkPassword(const char* pw) {
  if (!pw || !passwordSet()) return false;
  uint8_t salt[16], want[32], got[32];
  uint32_t rounds = GW_PBKDF2_ROUNDS;
  if (!config::getPassword(salt, want, &rounds)) return false;
  if (rounds < 1000 || rounds > 1000000) rounds = GW_PBKDF2_ROUNDS;
  size_t n = strlen(pw);
  const bool tooLong = n > GW_PASSWORD_MAX;     // never a match (the first 64 characters alone passed before)
  if (tooLong) n = GW_PASSWORD_MAX;  // the derivation still runs: same timing
  crypto::pbkdf2Sha256((const uint8_t*)pw, n, salt, 16, rounds, got, 32);
  bool ok = ctEqual(got, want, 32) && !tooLong;
  secureZero(got, sizeof got);
  secureZero(want, sizeof want);
  return ok;
}

Recheck recheck(const char* pw, uint32_t* waitS) {
  uint32_t w = 0;
  Recheck r = recheckPassword(g_throttle, monoS(), checkPassword, pw, &w);
  if (r == Recheck::Bad) LOGW("auth", "the admin password asked again was wrong (%lu in a row)", (unsigned long)g_throttle.fails());
  if (waitS) *waitS = w;
  return r;
}

Login login(const char* pw, char token[33], char csrfOut[33], uint32_t* waitS) {
  uint32_t now = monoS();
  *waitS = g_throttle.waitLeft(now);
  if (!passwordSet()) return Login::NoPassword;
  if (*waitS) return Login::Locked;
  if (!checkPassword(pw)) {
    g_throttle.failed(now);
    *waitS = g_throttle.waitLeft(now);
    LOGW("auth", "failed login (%lu in a row)", (unsigned long)g_throttle.fails());
    return Login::Bad;
  }
  g_throttle.succeeded();
  g_sessions.create(now, token, csrfOut);
  saveSessions();
  LOGI("auth", "web login");
  return Login::Ok;
}

bool ssoIssue(char out[44]) {
  if (!passwordSet()) return false;
  uint8_t rnd[32];
  crypto::randomBytes(rnd, sizeof rnd);
  g_sso.issue(monoS(), rnd, out);
  secureZero(rnd, sizeof rnd);
  return true;
}

Sso ssoLogin(const char* ssoToken, char token[33], char csrfOut[33], uint32_t* waitS) {
  uint32_t now = monoS();
  *waitS = g_throttle.waitLeft(now);
  if (!config::paired()) { g_sso.clear(); return Sso::NotPaired; }
  if (!passwordSet()) return Sso::NoPassword;
  if (*waitS) return Sso::Locked;
  if (!g_sso.consume(ssoToken, now)) {
    g_throttle.failed(now);   // counted like a wrong password
    *waitS = g_throttle.waitLeft(now);
    LOGW("auth", "failed login via ZIGMon: the sign-in expired, was used or is unknown (%lu in a row)",
         (unsigned long)g_throttle.fails());
    return Sso::Bad;
  }
  g_throttle.succeeded();   // as a password login
  g_sessions.create(now, token, csrfOut);
  saveSessions();
  LOGI("auth", "web login via ZIGMon");
  return Sso::Ok;
}

void ssoClear() { g_sso.clear(); }

void newSession(char token[33], char csrfOut[33]) { g_sessions.create(monoS(), token, csrfOut); saveSessions(); }

int session(const char* token) { return g_sessions.find(token, monoS()); }
bool csrfOk(int slot, const char* header) { return g_sessions.csrfOk(slot, header); }
const char* csrf(int slot) { return g_sessions.csrf(slot); }
void logout(int slot) { g_sessions.remove(slot); saveSessions(); }
void logoutAll() { g_sessions.clear(); saveSessions(); }
uint32_t lockoutLeft() { return g_throttle.waitLeft(monoS()); }

String cookieFor(const char* token) {
  String c = "gws=";
  c += token;
  c += "; Path=/; HttpOnly; Secure; SameSite=Strict; Max-Age=";
  c += String((unsigned long)GW_SESSION_TTL_S);
  return c;
}

String cookieClear() { return String("gws=; Path=/; HttpOnly; Secure; SameSite=Strict; Max-Age=0"); }

void tokenFromCookie(const char* hdr, char token[33]) {
  token[0] = 0;
  if (!hdr) return;
  const char* p = hdr;
  while (*p) {
    while (*p == ' ' || *p == ';') p++;
    if (strncmp(p, "gws=", 4) == 0) {
      p += 4;
      size_t n = 0;
      while (p[n] && p[n] != ';' && p[n] != ' ') n++;
      if (n == 32) {
        memcpy(token, p, 32);
        token[32] = 0;
        if (!isHex(token, 32, true)) token[0] = 0;
      }
      return;
    }
    while (*p && *p != ';') p++;
  }
}

}  // namespace auth
}  // namespace gw
