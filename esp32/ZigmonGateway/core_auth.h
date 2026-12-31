// ZIGMon ESP32 Gateway - web UI authentication: the admin password, sessions, CSRF, lockout,
// and the first-run window (contract section 2).
#pragma once

#include <Arduino.h>

#include "core_authlogic.h"

namespace gw {
namespace auth {

void begin();

bool passwordSet();
// The first-run page (set the password) is reachable: no password yet, and within 10 min
// of boot or of the CLI `webinit`.
bool firstRunOpen();
uint32_t firstRunLeft();
void openFirstRun();   // CLI `webinit`

// Validates (length 8..64, printable) and stores PBKDF2(password); logs every session out.
bool setPassword(const char* pw, String& err);
bool checkPassword(const char* pw);   // constant-time compare of the derived key
// The password asked again by a logged-in session (core_authlogic.h, recheckPassword): throttled like a login, a wrong
// one counts as a failed login. Recheck::Locked: wait *waitS seconds.
Recheck recheck(const char* pw, uint32_t* waitS = nullptr);

enum class Login : uint8_t { Ok, Bad, Locked, NoPassword };
// On Ok writes the session cookie token and CSRF token (32 hex each).
Login login(const char* pw, char token[33], char csrf[33], uint32_t* waitS);
// Creates a session without a password check (right after first-run setup).
void newSession(char token[33], char csrf[33]);

// (1.15.5, PROTOCOL.md 27) single sign-on from ZIGMon. ssoIssue: a one-time token for POST /zigmon/v1/sso (false
// with no admin password set). ssoLogin: POST /api/sso - a live token makes the same session a password login makes,
// a wrong one counts as a wrong password. The tokens are in RAM only; unpairing and a new password drop them.
bool ssoIssue(char out[44]);
enum class Sso : uint8_t { Ok, Bad, Locked, NoPassword, NotPaired };
Sso ssoLogin(const char* ssoToken, char token[33], char csrf[33], uint32_t* waitS);
void ssoClear();

int session(const char* token);           // slot, or -1
bool csrfOk(int slot, const char* header);
const char* csrf(int slot);
void logout(int slot);
void logoutAll();
uint32_t lockoutLeft();

// "gws=<token>; Path=/; HttpOnly; Secure; SameSite=Strict; Max-Age=43200"
String cookieFor(const char* token);
String cookieClear();
// Extracts our token from a Cookie header ("" if absent).
void tokenFromCookie(const char* cookieHdr, char token[33]);

}  // namespace auth
}  // namespace gw
