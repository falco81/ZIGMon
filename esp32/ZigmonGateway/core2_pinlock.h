// ZIGMon ESP32 Gateway - (screen 1.4.0) the M5Stack Core2's screen lock with a PIN (PROTOCOL.md 26.5): its states,
// the keypad's and the lock menu's layout on the 320 x 240 screen, the tries and the wait after too many, the salted
// hash of the PIN. No hardware here: mod_screen.cpp draws it, reads the touch panel and keeps the record in NVS.
// Unit-tested in esp32/tests/test_core2lock.cpp.
//
// Off by default: the setting "Lock with a PIN" (pin_lock) and a PIN stored. Both needed for the lock to engage
// (engaged()). The states:
//   UI_OPEN    the normal pages (no lock, or unlocked until the display next sleeps)
//   UI_LOCKED  the display slept: only the clock with "Tap to unlock" - a tap opens the keypad, nothing else runs
//   UI_PAD     the keypad: unlocking (PU_UNLOCK), the current PIN before a change (PU_CHECK), a new one (PU_NEW, PU_AGAIN)
//   UI_MENU    the lock's own page (from the Gateway page's "Screen lock" button or a long press on the clock):
//              the switch, Set / Change PIN, Remove PIN, Lock now, Back
// sleep() (the display dimmed or went dark) ends a menu or a keypad and, while engaged(), locks.
//
// Only the HMAC-SHA256 of the PIN under a random 16-byte salt of this device is kept; compared in constant time;
// typed digits are wiped as soon as they are checked. Five wrong tries free, then a wait: 30 s, doubling each further
// wrong try, at most 10 minutes. The count of wrong tries is kept (NVS), so a restart does not skip the wait.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "core2_logic.h"
#include "core_crypto.h"
#include "core_util.h"

namespace gw {
namespace core2lock {

constexpr int PIN_MIN = 4;
constexpr int PIN_MAX = 8;
constexpr size_t SALT_LEN = 16;
constexpr size_t HASH_LEN = crypto::SHA256_LEN;
constexpr uint8_t FREE_TRIES = 5;           // wrong tries before the first wait
constexpr uint32_t WAIT_FIRST_S = 30;
constexpr uint32_t WAIT_MAX_S = 600;
constexpr uint32_t LONG_PRESS_MS = 1500;    // a long press on the Home page's clock opens the lock's page
constexpr uint32_t SHAKE_MS = 500;          // a wrong PIN: the dots shake red this long
constexpr uint32_t MSG_MS = 5000;           // a message on the lock's page shows this long

// the wait after `fails` wrong tries: 0 for the first FREE_TRIES - 1, then 30 s, 60 s, 120 s ... at most 600 s
inline uint32_t waitS(uint32_t fails) {
  if (fails < FREE_TRIES) return 0;
  uint32_t n = fails - FREE_TRIES;
  if (n >= 5) return WAIT_MAX_S;           // 30 << 5 = 960 > 600
  uint32_t s = WAIT_FIRST_S << n;
  return s > WAIT_MAX_S ? WAIT_MAX_S : s;
}

// HMAC-SHA256(salt, "zgw-screen-pin\n" + digits)
inline void hashPin(const uint8_t salt[SALT_LEN], const char* digits, size_t n, uint8_t out[HASH_LEN]) {
  crypto::HmacSha256 h;
  h.begin(salt, SALT_LEN);
  h.update("zgw-screen-pin\n");
  h.update(digits, n);
  h.finish(out);
}

// "0".."9", 4..8 of them
inline bool validPin(const char* s, size_t n) {
  if ((int)n < PIN_MIN || (int)n > PIN_MAX) return false;
  for (size_t i = 0; i < n; i++)
    if (s[i] < '0' || s[i] > '9') return false;
  return true;
}

// ---- the layout --------------------------------------------------------------------------------------------------
// The keypad: the left side (x 0..127) the lock, the title, the dots, a message and Cancel; the right side (x 128..319)
// twelve round keys in 3 x 4 cells of 64 x 60: 1 2 3 / 4 5 6 / 7 8 9 / back 0 OK.
enum Key : int8_t { KEY_NONE = -1, KEY_BACK = 10, KEY_OK = 11, KEY_CANCEL = 12 };
constexpr int PAD_X = 128;
constexpr int PAD_CW = 64;
constexpr int PAD_CH = 60;
constexpr int KEY_R = 25;
constexpr core2::Rect CANCEL_RECT = {10, 196, 108, 34};
// the key in cell i (0..11)
inline int keyOfCell(int i) { return i < 9 ? i + 1 : i == 9 ? KEY_BACK : i == 10 ? 0 : i == 11 ? KEY_OK : KEY_NONE; }
inline int keyCx(int i) { return PAD_X + PAD_CW / 2 + (i % 3) * PAD_CW; }
inline int keyCy(int i) { return PAD_CH / 2 + (i / 3) * PAD_CH; }
inline int cellOfKey(int k) {
  for (int i = 0; i < 12; i++)
    if (keyOfCell(i) == k) return i;
  return -1;
}
// what a finger at (x, y) is on: a key, Cancel, or nothing (the buttons under the display are nothing here)
inline int keyAt(int x, int y) {
  if (core2::inside(CANCEL_RECT, x, y)) return KEY_CANCEL;
  if (x < PAD_X || x >= core2::SCREEN_W || y < 0 || y >= 4 * PAD_CH) return KEY_NONE;
  return keyOfCell((y / PAD_CH) * 3 + (x - PAD_X) / PAD_CW);
}

// The lock's page: under the status bar a card with the switch, then Set / Change PIN and Remove PIN, a message
// line, then Lock now and Back.
enum MenuItem : int8_t { MI_NONE = -1, MI_TOGGLE = 0, MI_CHANGE, MI_REMOVE, MI_LOCKNOW, MI_BACK };
constexpr core2::Rect MENU_TOGGLE = {8, 32, 304, 58};
constexpr core2::Rect MENU_CHANGE = {8, 100, 148, 42};
constexpr core2::Rect MENU_REMOVE = {164, 100, 148, 42};
constexpr core2::Rect MENU_LOCKNOW = {8, 184, 148, 42};
constexpr core2::Rect MENU_BACK = {164, 184, 148, 42};
inline int menuAt(int x, int y) {
  if (core2::inside(MENU_TOGGLE, x, y)) return MI_TOGGLE;
  if (core2::inside(MENU_CHANGE, x, y)) return MI_CHANGE;
  if (core2::inside(MENU_REMOVE, x, y)) return MI_REMOVE;
  if (core2::inside(MENU_LOCKNOW, x, y)) return MI_LOCKNOW;
  if (core2::inside(MENU_BACK, x, y)) return MI_BACK;
  return MI_NONE;
}
// The Gateway page's button that opens it
constexpr core2::Rect GATEWAY_LOCK_BTN = {14, 198, 292, 28};
// the Home page's clock (a long press there opens it too)
constexpr core2::Rect HOME_CLOCK = {40, 40, 240, 84};

// ---- the state machine -------------------------------------------------------------------------------------------
enum Ui : uint8_t { UI_OPEN = 0, UI_LOCKED, UI_PAD, UI_MENU };
enum Purpose : uint8_t { PU_UNLOCK = 0, PU_CHECK, PU_NEW, PU_AGAIN };
enum Action : uint8_t { A_NONE = 0, A_CHANGE, A_TURN_ON, A_TURN_OFF, A_REMOVE };
enum Msg : uint8_t { MSG_NONE = 0, MSG_WRONG, MSG_MISMATCH, MSG_SHORT, MSG_SAVED, MSG_ON, MSG_OFF, MSG_REMOVED,
                     MSG_NEED_PIN };
// what changed in the record (the caller writes it to NVS)
enum Changed : uint8_t { CH_ON = 1, CH_PIN = 2, CH_FAILS = 4 };
// what a step did (the caller buzzes, logs)
enum Result : uint8_t { R_NONE = 0, R_TYPED, R_UNLOCKED, R_WRONG, R_SAVED, R_ON, R_OFF, R_REMOVED, R_MISMATCH,
                        R_CANCEL, R_SHORT, R_WAIT };

inline const char* msgText(Msg m) {
  switch (m) {
    case MSG_WRONG: return "Wrong PIN";
    case MSG_MISMATCH: return "Not the same - again";
    case MSG_SHORT: return "4 to 8 digits";
    case MSG_SAVED: return "PIN saved";
    case MSG_ON: return "Lock on: it locks when the display sleeps";
    case MSG_OFF: return "Lock off";
    case MSG_REMOVED: return "PIN removed, lock off";
    case MSG_NEED_PIN: return "Set a PIN first";
    default: return "";
  }
}

class Lock {
 public:
  // ---- the record (NVS) ----
  bool on = false;                 // the setting "Lock with a PIN"
  bool have = false;               // a PIN stored
  uint8_t salt[SALT_LEN] = {0};
  uint8_t hash[HASH_LEN] = {0};
  uint8_t fails = 0;               // wrong tries in a row
  // ---- this run ----
  Ui ui = UI_OPEN;
  Purpose pu = PU_UNLOCK;
  Action act = A_NONE;
  Msg msg = MSG_NONE;
  uint32_t msgAt = 0, shakeAt = 0;
  bool shaking = false;
  uint8_t changed = 0;             // Changed bits not yet written
  uint8_t n = 0;                   // digits typed
  char typed[PIN_MAX + 1] = {0};

  ~Lock() { wipe(); secureZero(first_, sizeof first_); }

  bool engaged() const { return on && have; }
  // the normal pages take no touch (locked, or the keypad that unlocks)
  bool blocks() const { return ui == UI_LOCKED || (ui == UI_PAD && pu == PU_UNLOCK); }
  // the screen draws the lock's pages (not the normal ones)
  bool overlay() const { return ui != UI_OPEN; }

  // after the record was read: locked from the start when engaged; a wait still due after a restart starts again
  void boot(uint32_t now) {
    if (fails > 250) fails = 250;
    armWait(now);
    ui = engaged() ? UI_LOCKED : UI_OPEN;
  }
  // the display dimmed or went dark
  void sleep() {
    wipe();
    secureZero(first_, sizeof first_);
    firstN_ = 0;
    ui = engaged() ? UI_LOCKED : UI_OPEN;
  }
  // the wait after too many wrong tries: left in ms (0 = none)
  uint32_t waitLeftMs(uint32_t now) const {
    if (!waitArmed_) return 0;
    int32_t d = (int32_t)(waitUntil_ - now);
    return d > 0 ? (uint32_t)d : 0;
  }
  bool waiting(uint32_t now) const { return waitLeftMs(now) > 0; }
  // tries left before a wait (0 while waiting or after five)
  int triesLeft() const { return fails >= FREE_TRIES ? 0 : FREE_TRIES - fails; }
  bool shakeOn(uint32_t now) {
    if (shaking && now - shakeAt >= SHAKE_MS) shaking = false;
    return shaking;
  }
  // a horizontal offset for the shaking dots
  int shakeDx(uint32_t now) {
    if (!shakeOn(now)) return 0;
    static const int8_t D[] = {10, -10, 7, -7, 4, -4, 0};
    uint32_t i = (now - shakeAt) / 75;
    return i < sizeof D ? D[i] : 0;
  }
  bool msgOn(uint32_t now) const { return msg != MSG_NONE && now - msgAt < MSG_MS; }

  // a tap on the locked clock: the keypad
  void tapLocked() {
    if (ui == UI_LOCKED) openPad(PU_UNLOCK, A_NONE);
  }
  // the lock's page, from the normal pages
  void openMenu() {
    if (ui == UI_OPEN) ui = UI_MENU;
  }
  // lock now (the lock's page): only while engaged
  bool lockNow() {
    if (!engaged()) return false;
    sleep();
    return true;
  }

  Result menu(int item, uint32_t now) {
    if (ui != UI_MENU) return R_NONE;
    switch (item) {
      case MI_TOGGLE:
        if (on) {
          if (have) openPad(PU_CHECK, A_TURN_OFF);
          else { on = false; changed |= CH_ON; say(MSG_OFF, now); return R_OFF; }
        } else {
          if (have) openPad(PU_CHECK, A_TURN_ON);
          else openPad(PU_NEW, A_TURN_ON);
        }
        return R_NONE;
      case MI_CHANGE:
        if (have) openPad(PU_CHECK, A_CHANGE);
        else openPad(PU_NEW, A_TURN_ON);   // "Set a PIN": the lock on with it
        return R_NONE;
      case MI_REMOVE:
        if (have) openPad(PU_CHECK, A_REMOVE);
        else say(MSG_NEED_PIN, now);
        return R_NONE;
      case MI_LOCKNOW:
        if (!lockNow()) say(on ? MSG_NEED_PIN : MSG_OFF, now);   // nothing to lock with
        return R_NONE;
      case MI_BACK:
        ui = UI_OPEN;
        return R_NONE;
      default:
        return R_NONE;
    }
  }

  // a key on the keypad (KEY_CANCEL included)
  Result key(int k, uint32_t now) {
    if (ui != UI_PAD) return R_NONE;
    if (k == KEY_CANCEL) {
      wipe();
      secureZero(first_, sizeof first_);
      firstN_ = 0;
      ui = pu == PU_UNLOCK ? UI_LOCKED : UI_MENU;
      if (ui == UI_LOCKED && !engaged()) ui = UI_OPEN;
      return R_CANCEL;
    }
    bool checks = pu == PU_UNLOCK || pu == PU_CHECK;
    if (checks && waiting(now)) return R_WAIT;   // the keys rest while the wait runs
    if (k >= 0 && k <= 9) {
      if (n >= PIN_MAX) return R_NONE;
      typed[n++] = (char)('0' + k);
      typed[n] = 0;
      return R_TYPED;
    }
    if (k == KEY_BACK) {
      if (n) typed[--n] = 0;
      return R_TYPED;
    }
    if (k == KEY_OK) return submit(now);
    return R_NONE;
  }

  // the web page: the administrator removes the PIN (a forgotten one) - the lock off, the record gone
  void webRemove() {
    on = false;
    have = false;
    secureZero(salt, sizeof salt);
    secureZero(hash, sizeof hash);
    fails = 0;
    waitArmed_ = false;
    changed |= CH_ON | CH_PIN | CH_FAILS;
    sleep();   // the keypad or the lock's page closed, unlocked
  }
  // (1.16.1) the web page's administrator sets (or replaces) the PIN: 4-8 digits, hashed under a new salt, the lock on;
  // the digits are not kept. False when they are not a PIN.
  bool webSetPin(const char* digits, size_t n) {
    if (!validPin(digits, n)) return false;
    crypto::randomBytes(salt, sizeof salt);
    hashPin(salt, digits, n, hash);
    have = true;
    on = true;
    fails = 0;
    waitArmed_ = false;
    changed |= CH_ON | CH_PIN | CH_FAILS;
    return true;
  }
  // the web page's switch: off always; on only with a PIN stored (false = refused)
  bool webSetOn(bool v) {
    if (v && !have) return false;
    if (v != on) changed |= CH_ON;
    on = v;
    if (!engaged() && (ui == UI_LOCKED || (ui == UI_PAD && pu == PU_UNLOCK))) sleep();
    return true;
  }

  // the title over the dots
  const char* title() const {
    if (pu == PU_NEW) return "New PIN";
    if (pu == PU_AGAIN) return "Again";
    if (pu == PU_CHECK) return "Current PIN";
    return "Enter PIN";
  }

 private:
  void say(Msg m, uint32_t now) { msg = m; msgAt = now; }
  void wipe() {
    secureZero(typed, sizeof typed);
    n = 0;
  }
  void openPad(Purpose p, Action a) {
    wipe();
    pu = p;
    act = a;
    msg = MSG_NONE;
    ui = UI_PAD;
  }
  void armWait(uint32_t now) {
    uint32_t s = waitS(fails);
    waitArmed_ = s > 0;
    waitUntil_ = now + s * 1000u;
  }
  void shake(uint32_t now) { shaking = true; shakeAt = now; }

  Result submit(uint32_t now) {
    if (!validPin(typed, n)) { say(MSG_SHORT, now); shake(now); return R_SHORT; }
    if (pu == PU_NEW) {
      memcpy(first_, typed, sizeof first_);
      firstN_ = n;
      wipe();
      pu = PU_AGAIN;
      msg = MSG_NONE;
      return R_TYPED;
    }
    if (pu == PU_AGAIN) {
      bool same = firstN_ == n && ctEqual(first_, typed, PIN_MAX);
      if (!same) {
        wipe();
        secureZero(first_, sizeof first_);
        firstN_ = 0;
        pu = PU_NEW;
        say(MSG_MISMATCH, now);
        shake(now);
        return R_MISMATCH;
      }
      crypto::randomBytes(salt, sizeof salt);
      hashPin(salt, typed, n, hash);
      wipe();
      secureZero(first_, sizeof first_);
      firstN_ = 0;
      have = true;
      if (act == A_TURN_ON) on = true;
      fails = 0;
      waitArmed_ = false;
      changed |= CH_PIN | CH_ON | CH_FAILS;
      ui = UI_MENU;
      say(on ? MSG_ON : MSG_SAVED, now);
      return R_SAVED;
    }
    // PU_UNLOCK, PU_CHECK: the PIN stored
    uint8_t h[HASH_LEN];
    hashPin(salt, typed, n, h);
    bool good = have && ctEqual(h, hash, HASH_LEN);
    secureZero(h, sizeof h);
    wipe();
    if (!good) {
      if (fails < 250) fails++;
      changed |= CH_FAILS;
      armWait(now);
      say(MSG_WRONG, now);
      shake(now);
      return R_WRONG;
    }
    if (fails) changed |= CH_FAILS;
    fails = 0;
    waitArmed_ = false;
    msg = MSG_NONE;
    if (pu == PU_UNLOCK) { ui = UI_OPEN; return R_UNLOCKED; }
    ui = UI_MENU;
    switch (act) {
      case A_CHANGE: openPad(PU_NEW, A_CHANGE); return R_TYPED;
      case A_TURN_ON: on = true; changed |= CH_ON; say(MSG_ON, now); return R_ON;
      case A_TURN_OFF: on = false; changed |= CH_ON; say(MSG_OFF, now); return R_OFF;
      case A_REMOVE:
        on = false;
        have = false;
        secureZero(salt, sizeof salt);
        secureZero(hash, sizeof hash);
        changed |= CH_ON | CH_PIN;
        say(MSG_REMOVED, now);
        return R_REMOVED;
      default: return R_NONE;
    }
  }

  char first_[PIN_MAX + 1] = {0};   // the new PIN's first entry, until "Again"
  uint8_t firstN_ = 0;
  bool waitArmed_ = false;
  uint32_t waitUntil_ = 0;
};

}  // namespace core2lock
}  // namespace gw
