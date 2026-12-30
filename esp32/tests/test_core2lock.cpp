// (screen 1.4.0) Native tests of the M5Stack Core2's screen lock with a PIN (core2_pinlock.h, PROTOCOL.md 26.5): off by
// default, the PIN set twice on the display, locked after the display sleeps, the keypad that unlocks, the tries and
// the growing wait (kept across a restart), the switch that needs the current PIN, change and remove, the web page's
// removal and switch, only a salted hash kept, the keypad's and the lock page's layout on 320 x 240.
#include <stdio.h>
#include <string.h>

#include "../ZigmonGateway/core2_pinlock.h"

using namespace gw::core2lock;
namespace core2 = gw::core2;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

static Result type(Lock& l, const char* digits, uint32_t now, bool ok = true) {
  Result r = R_NONE;
  for (const char* p = digits; *p; p++) r = l.key(*p - '0', now);
  if (ok) r = l.key(KEY_OK, now);
  return r;
}
static bool allZero(const void* p, size_t n) {
  const uint8_t* b = (const uint8_t*)p;
  for (size_t i = 0; i < n; i++)
    if (b[i]) return false;
  return true;
}
// a lock with the PIN 2580 set and on, back on the normal pages
static Lock withPin(uint32_t now = 1000) {
  Lock l;
  l.boot(now);
  l.openMenu();
  l.menu(MI_TOGGLE, now);
  type(l, "2580", now);
  type(l, "2580", now);
  l.menu(MI_BACK, now);
  l.changed = 0;
  return l;
}

static void testDefault() {
  printf("off by default\n");
  Lock l;
  l.boot(0);
  CHECK(!l.on && !l.have && !l.engaged() && l.ui == UI_OPEN && !l.blocks() && !l.overlay());
  l.sleep();   // the display sleeps: nothing locks
  CHECK(l.ui == UI_OPEN && !l.blocks());
  l.tapLocked();
  CHECK(l.ui == UI_OPEN);
  CHECK(!l.lockNow() && l.ui == UI_OPEN);
  // the switch on without a PIN: the keypad asks a new one
  l.openMenu();
  CHECK(l.ui == UI_MENU && l.overlay() && !l.blocks());
  l.menu(MI_TOGGLE, 0);
  CHECK(l.ui == UI_PAD && l.pu == PU_NEW && !l.on);
  CHECK(l.key(KEY_CANCEL, 0) == R_CANCEL && l.ui == UI_MENU && !l.on && !l.have);
  // the web page's switch cannot turn it on without a PIN
  CHECK(!l.webSetOn(true) && !l.on);
}

static void testSetPin() {
  printf("a new PIN, typed twice\n");
  Lock l;
  l.boot(0);
  l.openMenu();
  l.menu(MI_CHANGE, 0);   // "Set a PIN"
  CHECK(l.ui == UI_PAD && l.pu == PU_NEW && !strcmp(l.title(), "New PIN"));
  // too short: refused, no try counted
  CHECK(type(l, "123", 0) == R_SHORT && l.pu == PU_NEW && l.fails == 0 && l.msg == MSG_SHORT && l.shakeOn(10));
  for (int i = 0; i < 3; i++) l.key(KEY_BACK, 0);
  CHECK(l.n == 0);
  l.key(KEY_BACK, 0);   // nothing to take back
  CHECK(l.n == 0);
  // at most 8 digits
  for (int i = 0; i < 10; i++) l.key(7, 0);
  CHECK(l.n == PIN_MAX && !strcmp(l.typed, "77777777"));
  l.key(KEY_BACK, 0);
  CHECK(l.n == 7 && !strcmp(l.typed, "7777777"));
  for (int i = 0; i < 7; i++) l.key(KEY_BACK, 0);
  // the first entry, then a different one: back to the start, nothing stored
  CHECK(type(l, "1234", 0) == R_TYPED && l.pu == PU_AGAIN && !strcmp(l.title(), "Again") && l.n == 0 &&
        allZero(l.typed, sizeof l.typed));
  CHECK(type(l, "1235", 0) == R_MISMATCH && l.pu == PU_NEW && l.msg == MSG_MISMATCH && !l.have && !l.on);
  CHECK(type(l, "1234", 0) == R_TYPED && l.pu == PU_AGAIN);
  CHECK(type(l, "12345", 0) == R_MISMATCH && !l.have);   // a longer one is not the same either
  // twice the same: saved, the lock on, back on the lock's page
  type(l, "1234", 0);
  CHECK(type(l, "1234", 0) == R_SAVED);
  CHECK(l.have && l.on && l.engaged() && l.ui == UI_MENU && l.msg == MSG_ON);
  CHECK((l.changed & (CH_PIN | CH_ON)) == (CH_PIN | CH_ON));
  CHECK(l.n == 0 && allZero(l.typed, sizeof l.typed));
  // only a salted hash: neither the salt nor the hash are empty, the PIN's digits are nowhere in them
  CHECK(!allZero(l.salt, SALT_LEN) && !allZero(l.hash, HASH_LEN));
  uint8_t h[HASH_LEN];
  hashPin(l.salt, "1234", 4, h);
  CHECK(!memcmp(h, l.hash, HASH_LEN));
  hashPin(l.salt, "1235", 4, h);
  CHECK(memcmp(h, l.hash, HASH_LEN) != 0);
  CHECK(!memmem(l.hash, HASH_LEN, "1234", 4) && !memmem(l.salt, SALT_LEN, "1234", 4));
  // a second device (another salt): another hash for the same PIN
  Lock m;
  m.boot(0);
  m.openMenu();
  m.menu(MI_TOGGLE, 0);
  type(m, "1234", 0);
  type(m, "1234", 0);
  CHECK(m.have && memcmp(m.salt, l.salt, SALT_LEN) != 0 && memcmp(m.hash, l.hash, HASH_LEN) != 0);
  CHECK(validPin("0000", 4) && validPin("12345678", 8) && !validPin("123", 3) && !validPin("123456789", 9) &&
        !validPin("12a4", 4));
}

static void testLockUnlock() {
  printf("locked after the display sleeps, unlocked by the PIN\n");
  Lock l = withPin();
  CHECK(l.ui == UI_OPEN && !l.blocks());
  l.sleep();
  CHECK(l.ui == UI_LOCKED && l.blocks() && l.overlay());
  // the only thing a tap on the locked clock does: the keypad
  l.tapLocked();
  CHECK(l.ui == UI_PAD && l.pu == PU_UNLOCK && l.blocks() && !strcmp(l.title(), "Enter PIN"));
  // cancel: the locked clock again
  CHECK(l.key(KEY_CANCEL, 0) == R_CANCEL && l.ui == UI_LOCKED);
  // the menu cannot be opened while locked
  l.openMenu();
  CHECK(l.ui == UI_LOCKED);
  l.tapLocked();
  CHECK(type(l, "1111", 2000) == R_WRONG && l.fails == 1 && l.ui == UI_PAD && l.blocks() && l.msg == MSG_WRONG);
  CHECK((l.changed & CH_FAILS) && l.shakeOn(2100) && l.shakeDx(2000) != 0 && !l.shakeOn(2000 + SHAKE_MS));
  CHECK(l.triesLeft() == 4 && !l.waiting(2000) && l.n == 0 && allZero(l.typed, sizeof l.typed));
  CHECK(type(l, "2580", 3000) == R_UNLOCKED && l.ui == UI_OPEN && !l.blocks() && l.fails == 0);
  CHECK(l.n == 0 && allZero(l.typed, sizeof l.typed));
  // unlocked until the next sleep
  l.sleep();
  CHECK(l.ui == UI_LOCKED);
  // a sleep while the keypad is open: the digits typed go, locked again
  l.tapLocked();
  l.key(2, 0);
  l.key(5, 0);
  l.sleep();
  CHECK(l.ui == UI_LOCKED && l.n == 0 && allZero(l.typed, sizeof l.typed));
  // a sleep on the lock's page or while setting a PIN: locked, the first entry gone too
  l.tapLocked();
  type(l, "2580", 0);
  l.openMenu();
  l.menu(MI_CHANGE, 0);
  type(l, "2580", 0);   // the current
  CHECK(l.pu == PU_NEW);
  type(l, "4444", 0);
  CHECK(l.pu == PU_AGAIN);
  l.sleep();
  CHECK(l.ui == UI_LOCKED);
  l.tapLocked();
  CHECK(l.pu == PU_UNLOCK && type(l, "2580", 0) == R_UNLOCKED);   // the PIN unchanged
  // lock now
  l.openMenu();
  l.menu(MI_LOCKNOW, 0);
  CHECK(l.ui == UI_LOCKED);
  // a restart with the lock on: locked from the start
  Lock r;
  r.on = true;
  r.have = true;
  memcpy(r.salt, l.salt, SALT_LEN);
  memcpy(r.hash, l.hash, HASH_LEN);
  r.boot(0);
  CHECK(r.ui == UI_LOCKED);
  r.tapLocked();
  CHECK(type(r, "2580", 0) == R_UNLOCKED);
}

static void testWait() {
  printf("five wrong tries, then a growing wait (kept across a restart)\n");
  CHECK(waitS(0) == 0 && waitS(4) == 0 && waitS(5) == 30 && waitS(6) == 60 && waitS(7) == 120 && waitS(8) == 240 &&
        waitS(9) == 480 && waitS(10) == 600 && waitS(11) == 600 && waitS(200) == 600);
  Lock l = withPin();
  l.sleep();
  l.tapLocked();
  uint32_t t = 10000;
  for (int i = 0; i < 4; i++) CHECK(type(l, "0000", t) == R_WRONG && !l.waiting(t));
  CHECK(l.triesLeft() == 1);
  CHECK(type(l, "0000", t) == R_WRONG && l.fails == 5 && l.waiting(t) && l.waitLeftMs(t) == 30000);
  // while it waits the keys rest - even the right PIN does nothing
  CHECK(l.key(2, t + 1000) == R_WAIT && l.n == 0);
  CHECK(l.key(KEY_OK, t + 1000) == R_WAIT && l.ui == UI_PAD);
  CHECK(l.waitLeftMs(t + 29999) == 1 && !l.waiting(t + 30000));
  // the sixth wrong one: 60 s
  t += 30000;
  CHECK(type(l, "0000", t) == R_WRONG && l.fails == 6 && l.waitLeftMs(t) == 60000);
  // a restart (the count from NVS): the wait starts again from the boot, still locked
  Lock r;
  r.on = true;
  r.have = true;
  memcpy(r.salt, l.salt, SALT_LEN);
  memcpy(r.hash, l.hash, HASH_LEN);
  r.fails = l.fails;
  r.boot(5);
  CHECK(r.ui == UI_LOCKED && r.waiting(5) && r.waitLeftMs(5) == 60000);
  r.tapLocked();
  CHECK(r.key(2, 100) == R_WAIT);
  // after it, the right PIN: the count back to 0 (written)
  r.changed = 0;
  CHECK(type(r, "2580", 60005) == R_UNLOCKED && r.fails == 0 && (r.changed & CH_FAILS) && !r.waiting(60005));
  // cancel is always allowed, even while waiting
  r.sleep();
  r.fails = 5;
  r.boot(0);
  r.tapLocked();
  CHECK(r.key(KEY_CANCEL, 10) == R_CANCEL && r.ui == UI_LOCKED);
  // a millis() wrap: still the full wait
  Lock w = withPin();
  w.fails = 4;
  w.sleep();
  w.tapLocked();
  uint32_t nearWrap = 0xFFFFF000u;
  CHECK(type(w, "9999", nearWrap) == R_WRONG && w.waitLeftMs(nearWrap) == 30000 && w.waiting(nearWrap + 20000) &&
        !w.waiting(nearWrap + 30000));
  // the wrong tries counted when checking the current PIN on the lock's page too
  Lock c = withPin();
  c.openMenu();
  c.menu(MI_TOGGLE, 0);
  CHECK(c.pu == PU_CHECK);
  for (int i = 0; i < 5; i++) type(c, "1111", 0);
  CHECK(c.fails == 5 && c.waiting(0) && type(c, "2580", 100) == R_WAIT && c.on);
}

static void testSwitch() {
  printf("the switch on the display: off and on again ask the PIN, the PIN kept\n");
  Lock l = withPin();
  l.openMenu();
  CHECK(l.menu(MI_TOGGLE, 0) == R_NONE && l.ui == UI_PAD && l.pu == PU_CHECK && !strcmp(l.title(), "Current PIN"));
  CHECK(type(l, "1111", 0) == R_WRONG && l.on && l.ui == UI_PAD);
  CHECK(type(l, "2580", 0) == R_OFF && !l.on && l.have && l.ui == UI_MENU && l.msg == MSG_OFF && (l.changed & CH_ON));
  // off with a PIN stored: a sleep does not lock
  l.menu(MI_BACK, 0);
  l.sleep();
  CHECK(l.ui == UI_OPEN && !l.engaged());
  // on again: the PIN stored is asked (no new one)
  l.openMenu();
  l.menu(MI_TOGGLE, 0);
  CHECK(l.ui == UI_PAD && l.pu == PU_CHECK);
  CHECK(l.key(KEY_CANCEL, 0) == R_CANCEL && l.ui == UI_MENU && !l.on);
  l.menu(MI_TOGGLE, 0);
  CHECK(type(l, "2580", 0) == R_ON && l.on && l.engaged() && l.ui == UI_MENU);
  l.menu(MI_BACK, 0);
  l.sleep();
  CHECK(l.ui == UI_LOCKED);
}

static void testChangeRemove() {
  printf("change and remove the PIN on the display\n");
  Lock l = withPin();
  uint8_t oldHash[HASH_LEN];
  memcpy(oldHash, l.hash, HASH_LEN);
  l.openMenu();
  l.menu(MI_CHANGE, 0);
  CHECK(l.pu == PU_CHECK);
  CHECK(type(l, "0000", 0) == R_WRONG && l.pu == PU_CHECK);
  CHECK(type(l, "2580", 0) == R_TYPED && l.pu == PU_NEW && l.ui == UI_PAD);
  type(l, "13579", 0);
  CHECK(type(l, "13579", 0) == R_SAVED && l.on && l.have && memcmp(oldHash, l.hash, HASH_LEN) != 0);
  l.menu(MI_BACK, 0);
  l.sleep();
  l.tapLocked();
  CHECK(type(l, "2580", 0) == R_WRONG);
  CHECK(type(l, "13579", 0) == R_UNLOCKED);
  // remove: the current PIN first
  l.openMenu();
  l.menu(MI_REMOVE, 0);
  CHECK(l.pu == PU_CHECK);
  CHECK(type(l, "2580", 0) == R_WRONG && l.have);
  CHECK(type(l, "13579", 0) == R_REMOVED && !l.have && !l.on && allZero(l.hash, HASH_LEN) && allZero(l.salt, SALT_LEN));
  CHECK(l.ui == UI_MENU && l.msg == MSG_REMOVED);
  l.menu(MI_REMOVE, 100);
  CHECK(l.msg == MSG_NEED_PIN && l.ui == UI_MENU && l.msgOn(200) && !l.msgOn(100 + MSG_MS));
  l.menu(MI_BACK, 0);
  l.sleep();
  CHECK(l.ui == UI_OPEN);
}

static void testWeb() {
  printf("the web page: remove the PIN, the switch\n");
  Lock l = withPin();
  l.sleep();
  l.tapLocked();
  l.key(1, 0);
  for (int i = 0; i < 6; i++) type(l, "0000", 0);
  CHECK(l.waiting(0) && l.blocks());
  // the administrator turns the lock off (no PIN needed): unlocked, the PIN kept
  CHECK(l.webSetOn(false) && !l.on && l.have && l.ui == UI_OPEN && (l.changed & CH_ON));
  CHECK(l.webSetOn(true) && l.on && l.ui == UI_OPEN);   // on again with the PIN kept; locks at the next sleep
  l.sleep();
  CHECK(l.ui == UI_LOCKED);
  // removes the PIN (forgotten): all gone, unlocked, the tries forgotten
  l.changed = 0;
  l.webRemove();
  CHECK(!l.on && !l.have && l.fails == 0 && !l.waiting(0) && l.ui == UI_OPEN && !l.blocks());
  CHECK(allZero(l.salt, SALT_LEN) && allZero(l.hash, HASH_LEN) && l.changed == (CH_ON | CH_PIN | CH_FAILS));
  l.sleep();
  CHECK(l.ui == UI_OPEN);
  CHECK(!l.webSetOn(true) && !l.on);
  // (1.16.1) the administrator sets a PIN from the web page: not a PIN refused; one sets it and the lock on, the tries
  // forgotten, and that PIN unlocks after the next sleep
  CHECK(!l.webSetPin("12a4", 4) && !l.have && !l.webSetPin("123", 3) && !l.webSetPin("123456789", 9));
  l.changed = 0;
  CHECK(l.webSetPin("4821", 4) && l.have && l.on && l.fails == 0 && l.changed == (CH_ON | CH_PIN | CH_FAILS));
  CHECK(!allZero(l.hash, HASH_LEN));
  l.sleep();
  CHECK(l.ui == UI_LOCKED);
  l.tapLocked();
  CHECK(type(l, "4821", 0) == R_UNLOCKED && l.ui == UI_OPEN);
}

static void testLayout() {
  printf("the keypad and the lock's page on 320 x 240\n");
  // twelve keys: 1..9, back, 0, OK; each round key whole on the screen, right of the left panel
  int seen[13] = {0};
  for (int i = 0; i < 12; i++) {
    int k = keyOfCell(i);
    CHECK(k >= 0 && k <= KEY_OK);
    seen[k]++;
    int cx = keyCx(i), cy = keyCy(i);
    CHECK(cx - KEY_R >= PAD_X && cx + KEY_R < core2::SCREEN_W && cy - KEY_R >= 0 && cy + KEY_R < core2::SCREEN_H);
    CHECK(keyAt(cx, cy) == k && keyAt(cx - KEY_R + 2, cy) == k && keyAt(cx + KEY_R - 2, cy) == k);
    CHECK(cellOfKey(k) == i);
  }
  for (int k = 0; k <= KEY_OK; k++) CHECK(seen[k] == 1);
  CHECK(keyAt(160, 30) == 1 && keyAt(288, 30) == 3 && keyAt(160, 210) == KEY_BACK && keyAt(224, 210) == 0 &&
        keyAt(288, 210) == KEY_OK);
  // the left panel: nothing but Cancel
  CHECK(keyAt(60, 60) == KEY_NONE && keyAt(60, 210) == KEY_CANCEL);
  CHECK(CANCEL_RECT.x + CANCEL_RECT.w <= PAD_X && CANCEL_RECT.y + CANCEL_RECT.h <= core2::SCREEN_H);
  // the three buttons under the display (y 240..279) do nothing on the keypad
  for (int x = 0; x < 320; x += 20) CHECK(keyAt(x, 250) == KEY_NONE && keyAt(x, 279) == KEY_NONE);
  CHECK(keyAt(-1, 30) == KEY_NONE && keyAt(320, 30) == KEY_NONE);
  // the lock's page: five targets inside the screen, none overlapping
  const core2::Rect R[] = {MENU_TOGGLE, MENU_CHANGE, MENU_REMOVE, MENU_LOCKNOW, MENU_BACK};
  for (int i = 0; i < 5; i++) {
    CHECK(R[i].x >= 0 && R[i].y >= 25 && R[i].x + R[i].w <= core2::SCREEN_W && R[i].y + R[i].h <= core2::SCREEN_H);
    CHECK(R[i].h >= 34);   // a finger's size
    CHECK(menuAt(R[i].x + R[i].w / 2, R[i].y + R[i].h / 2) == i);
    for (int j = i + 1; j < 5; j++)
      CHECK(R[i].x + R[i].w <= R[j].x || R[j].x + R[j].w <= R[i].x || R[i].y + R[i].h <= R[j].y || R[j].y + R[j].h <= R[i].y);
  }
  CHECK(menuAt(160, 260) == MI_NONE && menuAt(160, 160) == MI_NONE);
  CHECK(GATEWAY_LOCK_BTN.y + GATEWAY_LOCK_BTN.h <= 228 && GATEWAY_LOCK_BTN.x + GATEWAY_LOCK_BTN.w <= core2::SCREEN_W);
  // the messages
  CHECK(!strcmp(msgText(MSG_WRONG), "Wrong PIN") && !*msgText(MSG_NONE));
}

int main() {
  printf("== the M5Stack Core2's screen lock (core2_pinlock.h)\n");
  testDefault();
  testSetPin();
  testLockUnlock();
  testWait();
  testSwitch();
  testChangeRemove();
  testWeb();
  testLayout();
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
