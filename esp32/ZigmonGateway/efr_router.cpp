// ZIGMon ESP32 Gateway - the Zigbee router image's console (see efr_router.h).
#include "efr_router.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "efr_boot.h"

namespace gw {
namespace efr {

namespace {

void put(char* dst, size_t cap, const char* s, size_t n) {
  if (!cap) return;
  if (n >= cap) n = cap - 1;
  memcpy(dst, s, n);
  dst[n] = 0;
}

bool isHex(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'); }

// the text right after key (nullptr when key is not in t)
const char* after(const char* t, const char* key) {
  const char* p = strstr(t, key);
  return p ? p + strlen(key) : nullptr;
}

// "(>)" then 16 hex digits, or 16 hex digits: into out (upper case). The end, or nullptr.
const char* eui(const char* p, char out[17]) {
  if (!p) return nullptr;
  if (!strncmp(p, "(>)", 3)) p += 3;
  for (int i = 0; i < 16; i++)
    if (!isHex(p[i])) return nullptr;
  for (int i = 0; i < 16; i++) out[i] = (char)(p[i] >= 'a' ? p[i] - 32 : p[i]);
  out[16] = 0;
  return p + 16;
}

bool hex16(const char* p, uint16_t* v) {
  if (!p) return false;
  char* e = nullptr;
  unsigned long x = strtoul(p, &e, 16);
  if (e == p || x > 0xFFFF) return false;
  *v = (uint16_t)x;
  return true;
}

bool dec(const char* p, long* v) {
  if (!p) return false;
  char* e = nullptr;
  long x = strtol(p, &e, 10);
  if (e == p) return false;
  *v = x;
  return true;
}

// the next line of t at *p (without '\n') into line; false at the end
bool nextLine(const char** p, char* line, size_t cap) {
  if (!**p) return false;
  const char* e = strchr(*p, '\n');
  size_t n = e ? (size_t)(e - *p) : strlen(*p);
  put(line, cap, *p, n);
  *p += n + (e ? 1 : 0);
  return true;
}

const char* skipWs(const char* p) {
  while (*p == ' ' || *p == '\t') p++;
  return p;
}

// "U of S entries used." anywhere in t
void usedOf(const char* t, int* used, int* size) {
  const char* p = strstr(t, " entries used.");
  if (!p) return;
  const char* s = p;
  while (s > t && s[-1] != '\n') s--;
  long u = 0, z = 0;
  if (sscanf(s, "%ld of %ld", &u, &z) == 2 && u >= 0 && z >= 0 && u <= 255 && z <= 255) {
    if (used) *used = (int)u;
    if (size) *size = (int)z;
  }
}

}  // namespace

size_t cliText(const uint8_t* in, size_t n, char* out, size_t cap) {
  if (!cap) return 0;
  size_t k = 0;
  for (size_t i = 0; i < n && k + 1 < cap; i++) {
    uint8_t b = in[i];
    if (b == '\n' || b == '\t' || (b >= 32 && b < 127)) out[k++] = (char)b;
  }
  out[k] = 0;
  return k;
}

bool answerDone(const char* t, size_t n) {
  if (n < 2 || t[n - 1] != ' ' || t[n - 2] != '>') return false;
  // "> " alone, after a line end, or a word prompt ("zigbee_router> ") at a line's start
  size_t i = n - 2;
  while (i > 0 && t[i - 1] != '\n' && t[i - 1] != ' ' && t[i - 1] != '(') i--;
  if (i > 0 && t[i - 1] == '(') return false;   // "(>)" of an EUI64, never the prompt
  return i == 0 || t[i - 1] == '\n';
}

bool routerAnswer(const uint8_t* rx, size_t n, char* stack, size_t cap) {
  if (stack && cap) stack[0] = 0;
  if (n < 2) return false;
  if (classify115k(rx, n) == FW_BOOTLOADER) return false;   // "BL > " is the bootloader's prompt, not the router's
  char t[1024];
  size_t k = cliText(rx, n, t, sizeof t);
  const char* v = after(t, "stack ver. [");
  if (v) {
    const char* e = strchr(v, ']');
    if (stack && cap) put(stack, cap, v, e ? (size_t)(e - v) : strlen(v));
    return true;
  }
  if (strstr(t, "No command found") || strstr(t, "Incorrect number of arguments")) return true;
  // the prompt after the command ran (an image without the version command)
  return answerDone(t, k) && strstr(t, "BL >") == nullptr;
}

bool parseRouterInfo(const char* t, RtInfo* o) {
  RtInfo r = {};
  r.channel = r.power = -1;
  r.nodeType = r.netState = -1;
  r.parentRssi = 0;
  bool any = false;
  long x = 0;
  if (eui(after(t, "node ["), r.eui)) any = true;
  if (dec(after(t, "chan ["), &x) && x >= 0 && x <= 255) { r.channel = (int16_t)x; any = true; }
  if (dec(after(t, "pwr ["), &x) && x >= -128 && x <= 127) r.power = (int16_t)x;
  if (hex16(after(t, "panID [0x"), &r.panId)) any = true;
  if (hex16(after(t, "nodeID [0x"), &r.nodeId)) any = true;
  eui(after(t, "xpan [0x"), r.xpan);
  if (hex16(after(t, "parentID [0x"), &r.parentId)) {
    r.haveParent = true;
    if (dec(after(t, "parentRssi ["), &x) && x >= -128 && x <= 127) r.parentRssi = (int16_t)x;
  }
  const char* v = after(t, "stack ver. [");
  if (v) {
    const char* e = strchr(v, ']');
    put(r.stack, sizeof r.stack, v, e ? (size_t)(e - v) : strcspn(v, "\n"));
    any = true;
  }
  uint16_t nt = 0;
  if (hex16(after(t, "nodeType [0x"), &nt) && nt <= 255) r.nodeType = (int16_t)nt;
  uint16_t ns = 0;
  if (hex16(after(t, "network state ["), &ns) && ns <= 255) { r.netState = (int16_t)ns; any = true; }
  const char* m = after(t, "MFG String: ");
  if (m) put(r.mfg, sizeof r.mfg, m, strcspn(m, "\n"));
  r.have = any;
  *o = r;
  return any;
}

int parseChildren(const char* t, RtChild* out, int max, int* used, int* size) {
  if (used) *used = -1;
  if (size) *size = -1;
  bool header = strstr(t, "#  type") != nullptr;
  int n = 0;
  const char* p = t;
  char line[200];
  while (nextLine(&p, line, sizeof line)) {
    // "%d: %s 0x%04X (>)EUI64 ..."; the type is padded ("Router ", "Sleepy ")
    const char* q = skipWs(line);
    char* e = nullptr;
    long idx = strtol(q, &e, 10);
    if (e == q || *e != ':' || idx < 0 || idx > 255) continue;
    q = skipWs(e + 1);
    const char* ts = q;
    while (*q && *q != ' ') q++;
    char type[10];
    put(type, sizeof type, ts, (size_t)(q - ts));
    q = skipWs(q);
    if (strncmp(q, "0x", 2)) continue;
    uint16_t id = 0;
    if (!hex16(q + 2, &id)) continue;
    q += 2;
    while (isHex(*q)) q++;
    q = skipWs(q);
    RtChild c = {};
    if (!eui(q, c.eui)) continue;
    c.index = (uint8_t)idx;
    c.id = id;
    put(c.type, sizeof c.type, type, strlen(type));
    if (n < max) out[n] = c;
    n++;
  }
  usedOf(t, used, size);
  if (!header && n == 0 && (!used || *used < 0)) return -1;
  return n < max ? n : max;
}

int parseNeighbors(const char* t, RtNeighbor* out, int max, int* used, int* size) {
  if (used) *used = -1;
  if (size) *size = -1;
  bool header = strstr(t, "#  id") != nullptr;
  int n = 0;
  const char* p = t;
  char line[200];
  while (nextLine(&p, line, sizeof line)) {
    // "%d: 0x%04X %d  %d   %d    %d    [rssi lqi] 0x%08X  (>)EUI64"
    const char* q = skipWs(line);
    char* e = nullptr;
    long idx = strtol(q, &e, 10);
    if (e == q || *e != ':' || idx < 0 || idx > 255) continue;
    q = skipWs(e + 1);
    if (strncmp(q, "0x", 2)) continue;
    RtNeighbor r = {};
    if (!hex16(q + 2, &r.id)) continue;
    q += 2;
    while (isHex(*q)) q++;
    long v[6];
    int k = 0;
    for (;;) {
      q = skipWs(q);
      if (!strncmp(q, "0x", 2) || !strncmp(q, "(>)", 3) || !*q) break;
      char* e2 = nullptr;
      long x = strtol(q, &e2, 10);
      if (e2 == q) break;
      if (k < 6) v[k++] = x;
      q = e2;
    }
    if (k < 4) continue;
    if (!strncmp(q, "0x", 2)) {   // the frame counter
      q += 2;
      while (isHex(*q)) q++;
      q = skipWs(q);
    }
    if (!eui(q, r.eui)) continue;
    auto u8 = [](long x) { return (uint8_t)(x < 0 ? 0 : x > 255 ? 255 : x); };
    r.index = (uint8_t)idx;
    r.lqi = u8(v[0]);
    r.inCost = u8(v[1]);
    r.outCost = u8(v[2]);
    r.age = u8(v[3]);
    if (n < max) out[n] = r;
    n++;
  }
  usedOf(t, used, size);
  if (!header && n == 0 && (!used || *used < 0)) return -1;
  return n < max ? n : max;
}

int parseCounters(const char* t, RtCounter* out, int max) {
  int n = 0;
  const char* p = t;
  char line[200];
  while (nextLine(&p, line, sizeof line) && n < max) {
    // "%u) %s: %u"
    const char* q = skipWs(line);
    char* e = nullptr;
    long idx = strtol(q, &e, 10);
    if (e == q || *e != ')' || idx < 0) continue;
    const char* name = skipWs(e + 1);
    const char* colon = strrchr(name, ':');
    if (!colon || colon == name) continue;
    char* e2 = nullptr;
    unsigned long v = strtoul(colon + 1, &e2, 10);
    if (e2 == colon + 1) continue;
    RtCounter c = {};
    put(c.name, sizeof c.name, name, (size_t)(colon - name));
    c.value = (uint32_t)v;
    out[n++] = c;
  }
  return n;
}

const char* netStateName(int s) {
  switch (s) {
    case 0: return "no_network";
    case 1: return "joining";
    case 2: return "joined";
    case 3: return "joined_no_parent";
    case 4: return "leaving";
    default: return "unknown";
  }
}

const char* consoleLineProblem(const char* line) {
  if (!line || !*line) return "a command: one line of text";
  size_t n = strlen(line);
  if (n > RT_LINE_MAX) return "at most 120 characters (the console's line)";
  bool text = false;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)line[i];
    if (c < 32 || c >= 127) return "printable ASCII only, one line";
    if (c != ' ') text = true;
  }
  return text ? nullptr : "a command: one line of text";
}

size_t rawDump(const uint8_t* in, size_t n, char* hex, size_t hcap, char* ascii, size_t acap) {
  static const char* const D = "0123456789ABCDEF";
  if (hcap) hex[0] = 0;
  if (acap) ascii[0] = 0;
  if (!in) n = 0;
  if (n > RT_RAW_MAX) n = RT_RAW_MAX;
  size_t shown = 0, h = 0, a = 0;
  for (size_t i = 0; i < n; i++) {
    if (h + 3 + (i ? 1 : 0) >= hcap || a + 2 > acap) break;
    if (i) hex[h++] = ' ';
    hex[h++] = D[in[i] >> 4];
    hex[h++] = D[in[i] & 15];
    hex[h] = 0;
    uint8_t b = in[i];
    ascii[a++] = (b == '\n' || (b >= 32 && b < 127)) ? (char)b : '.';
    ascii[a] = 0;
    shown++;
  }
  return shown;
}

bool sensitiveCommand(const char* line) {
  if (!line) return false;
  char t[RT_LINE_MAX + 1];
  size_t n = 0;
  for (; line[n] && n < RT_LINE_MAX; n++) t[n] = (char)(line[n] >= 'A' && line[n] <= 'Z' ? line[n] + 32 : line[n]);
  t[n] = 0;
  return strstr(t, "key") || strstr(t, "security") || strstr(t, "token") || strstr(t, "cert");
}

LineLevel lineLevel(bool highWithPullDown, bool highWithPullUp) {
  if (highWithPullDown && highWithPullUp) return LINE_HIGH;
  if (!highWithPullDown && !highWithPullUp) return LINE_LOW;
  if (!highWithPullDown && highWithPullUp) return LINE_FLOAT;
  return LINE_FLOAT;   // high with the pull-down, low with the pull-up: not a level anyone holds
}

const char* lineLevelName(LineLevel l) {
  switch (l) {
    case LINE_HIGH: return "driven high";
    case LINE_LOW: return "driven low";
    case LINE_FLOAT: return "floating";
    default: return "no pin";
  }
}

const char* silentLineHint(uint32_t bytes, LineLevel efrTx, int resetLevel) {
  if (bytes) return nullptr;
  if (resetLevel == 0) return "RESET is low: the EFR32 is held in reset, so it cannot send anything";
  switch (efrTx) {
    case LINE_HIGH:
      return "The EFR32 drives its TX at the UART's idle level but sent nothing: its UART is up on this pin and the image "
             "stays silent (no prompt, no answer)";
    case LINE_FLOAT:
      return "The EFR32's TX floats: nothing drives it - the image does not use this pin for its UART, or the chip does not run";
    case LINE_LOW:
      return "The EFR32's TX is held low: a UART line idles high - something holds it down (a break, the chip in reset, or "
             "another output on the line)";
    default:
      return "Nothing heard";
  }
}

}  // namespace efr
}  // namespace gw
