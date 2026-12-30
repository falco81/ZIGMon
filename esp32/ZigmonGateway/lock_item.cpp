// ZIGMon ESP32 Gateway - the lock modules' shared item logic (see lock_item.h).
#include "lock_item.h"

#include <stdio.h>
#include <string.h>

#include "core_util.h"
#include "yeelock_proto.h"

namespace gw {
namespace lockitem {

const char* savedEvent(bool editing, bool wasOff, bool nowOff) {
  if (!editing) return nowOff ? nullptr : "added";
  if (wasOff && nowOff) return nullptr;
  if (wasOff) return "added";
  if (nowOff) return "removed";
  return "state";
}

static void say(char* why, size_t cap, const char* s) {
  if (why && cap) snprintf(why, cap, "%s", s);
}

bool yeelockKey(const char* name, const char* sn, const char* key, char* nameOut, size_t nameCap, char* snOut,
                size_t snCap, uint8_t* keyOut, uint8_t* keyLen, char* why, size_t whyCap) {
  if (nameOut && nameCap) nameOut[0] = 0;
  if (snOut && snCap) snOut[0] = 0;
  if (keyLen) *keyLen = 0;
  if (!nameOut || !snOut || !keyOut || !keyLen || nameCap < 41 || snCap < 21) { say(why, whyCap, "internal"); return false; }
  if (name && *name) {
    if (strlen(name) > 40 || !isCleanText(name, 40)) { say(why, whyCap, "name: at most 40 characters, no control characters"); return false; }
    copyStr(nameOut, nameCap, name);
  }
  if (!sn || !*sn) { say(why, whyCap, "no serial number (sn)"); return false; }
  if (strncmp(sn, "EL_", 3) == 0) sn += 3;
  if (!yeelock::isValidSn(sn)) { say(why, whyCap, "serial number: 4 to 20 letters and digits"); return false; }
  if (!key || !*key) { say(why, whyCap, "no sign key (sign_key)"); return false; }
  if (strlen(key) > 100) { say(why, whyCap, "sign key: hex of 8 to 32 bytes"); return false; }
  size_t kl = yeelock::parseSignKey(key, keyOut);
  if (!kl) { say(why, whyCap, "sign key: hex of 8 to 32 bytes"); return false; }
  copyStr(snOut, snCap, sn);
  *keyLen = (uint8_t)kl;
  return true;
}

}  // namespace lockitem
}  // namespace gw
