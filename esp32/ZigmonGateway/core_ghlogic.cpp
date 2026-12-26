// ZIGMon ESP32 Gateway - updates from GitHub: the portable rules (see core_ghlogic.h).
#include "core_ghlogic.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "core_board.h"
#include "core_otalogic.h"

namespace gw {
namespace gh {

// deploy/release-keys/zigmon-release-1.pub (esp32/tests/run.sh checks it is that key)
const uint8_t RELEASE_KEY[32] = {0x12, 0xb8, 0xec, 0x9b, 0xab, 0xee, 0xf8, 0x3f, 0xd7, 0xb9, 0x6c,
                                 0xfb, 0xed, 0x96, 0x03, 0xd1, 0x08, 0x88, 0x70, 0x03, 0x7f, 0x4c,
                                 0xd4, 0xa1, 0x51, 0xb7, 0x06, 0xad, 0x42, 0x5b, 0x84, 0xc7};

namespace {

void say(char* why, size_t cap, const char* fmt, const char* a = "") {
  if (why && cap) snprintf(why, cap, fmt, a);
}

bool fileOk(const char* f) {
  size_t n = f ? strlen(f) : 0;
  if (n < 1 || n > 80 || f[0] == '.') return false;
  for (size_t i = 0; i < n; i++) {
    char c = f[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
          c == '-'))
      return false;
  }
  return true;
}

bool chipOk(const char* s) {
  size_t n = s ? strlen(s) : 0;
  if (n < 3 || n > 11) return false;
  for (size_t i = 0; i < n; i++)
    if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'z'))) return false;
  return true;
}

bool hex64(char* s) {
  if (strlen(s) != 64) return false;
  for (int i = 0; i < 64; i++) {
    char c = s[i];
    if (c >= 'A' && c <= 'F') s[i] = c = (char)(c - 'A' + 'a');
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

// ---- a small, strict JSON reader: just what firmware.json needs ---------------------------------
struct Reader {
  const char* p;
  const char* end;

  void ws() {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
  }
  bool eat(char c) {
    ws();
    if (p < end && *p == c) {
      p++;
      return true;
    }
    return false;
  }
  char peek() {
    ws();
    return p < end ? *p : 0;
  }
  // A string into out (truncated to cap-1: *fits false then). \u escapes outside ASCII become '?'.
  bool str(char* out, size_t cap, bool* fits) {
    size_t n = 0;
    if (fits) *fits = true;
    if (!eat('"')) return false;
    while (p < end) {
      char c = *p++;
      if (c == '"') {
        if (out && cap) out[n < cap ? n : cap - 1] = 0;
        return true;
      }
      if ((unsigned char)c < 0x20) return false;
      if (c == '\\') {
        if (p >= end) return false;
        char e = *p++;
        switch (e) {
          case '"': case '\\': case '/': c = e; break;
          case 'b': c = '\b'; break;
          case 'f': c = '\f'; break;
          case 'n': c = '\n'; break;
          case 'r': c = '\r'; break;
          case 't': c = '\t'; break;
          case 'u': {
            if (end - p < 4) return false;
            unsigned v = 0;
            for (int i = 0; i < 4; i++) {
              char h = *p++;
              v <<= 4;
              if (h >= '0' && h <= '9') v |= (unsigned)(h - '0');
              else if (h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
              else if (h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
              else return false;
            }
            c = (v >= 0x20 && v < 0x7f) ? (char)v : '?';
            break;
          }
          default: return false;
        }
      }
      if (out && cap) {
        if (n + 1 < cap) out[n] = c;
        else if (fits) *fits = false;
      }
      n++;
    }
    return false;
  }
  // A number; *u its value when it is a whole number 0..2^32-1 (*isU), whatever else it is.
  bool num(uint32_t* u, bool* isU) {
    ws();
    const char* s = p;
    bool neg = false, frac = false;
    uint64_t v = 0;
    bool big = false;
    if (p < end && *p == '-') { neg = true; p++; }
    if (p >= end || *p < '0' || *p > '9') return false;
    if (*p == '0' && p + 1 < end && p[1] >= '0' && p[1] <= '9') return false;   // no leading zeros
    while (p < end && *p >= '0' && *p <= '9') {
      v = v * 10 + (uint64_t)(*p - '0');
      if (v > 0xFFFFFFFFULL) big = true;
      p++;
    }
    if (p < end && *p == '.') {
      frac = true;
      p++;
      if (p >= end || *p < '0' || *p > '9') return false;
      while (p < end && *p >= '0' && *p <= '9') p++;
    }
    if (p < end && (*p == 'e' || *p == 'E')) {
      frac = true;
      p++;
      if (p < end && (*p == '+' || *p == '-')) p++;
      if (p >= end || *p < '0' || *p > '9') return false;
      while (p < end && *p >= '0' && *p <= '9') p++;
    }
    *isU = !neg && !frac && !big && p > s;
    if (*isU) *u = (uint32_t)v;
    return true;
  }
  bool word(const char* w) {
    ws();
    size_t n = strlen(w);
    if ((size_t)(end - p) < n || strncmp(p, w, n) != 0) return false;
    p += n;
    return true;
  }
  bool skip(int depth) {
    if (depth > 16) return false;
    char c = peek();
    if (c == '"') return str(nullptr, 0, nullptr);
    if (c == '{') {
      p++;
      if (eat('}')) return true;
      do {
        if (!str(nullptr, 0, nullptr) || !eat(':') || !skip(depth + 1)) return false;
      } while (eat(','));
      return eat('}');
    }
    if (c == '[') {
      p++;
      if (eat(']')) return true;
      do {
        if (!skip(depth + 1)) return false;
      } while (eat(','));
      return eat(']');
    }
    if (c == 't') return word("true");
    if (c == 'f') return word("false");
    if (c == 'n') return word("null");
    uint32_t u;
    bool isU;
    return num(&u, &isU);
  }
};

// One entry of "builds".
bool readBuild(Reader& r, Build* b, char* why, size_t cap) {
  memset(b, 0, sizeof *b);
  bool hasChip = false, hasFile = false, hasSize = false, hasSha = false;
  if (!r.eat('{')) { say(why, cap, "firmware.json: a build is not an object"); return false; }
  if (!r.eat('}')) {
    do {
      char key[24];
      bool fits;
      if (!r.str(key, sizeof key, &fits) || !r.eat(':')) { say(why, cap, "firmware.json does not read"); return false; }
      if (strcmp(key, "chip") == 0) {
        if (!r.str(b->chip, sizeof b->chip, &fits) || !fits || !chipOk(b->chip)) {
          say(why, cap, "firmware.json: a build's chip is not valid");
          return false;
        }
        hasChip = true;
      } else if (strcmp(key, "file") == 0) {
        if (!r.str(b->file, sizeof b->file, &fits) || !fits || !fileOk(b->file)) {
          say(why, cap, "firmware.json: a build's file name is not valid");
          return false;
        }
        hasFile = true;
      } else if (strcmp(key, "sha256") == 0) {
        if (!r.str(b->sha256, sizeof b->sha256, &fits) || !fits || !hex64(b->sha256)) {
          say(why, cap, "firmware.json: a build's sha256 is not 64 hex digits");
          return false;
        }
        hasSha = true;
      } else if (strcmp(key, "board") == 0 && (r.ws(), r.p < r.end && *r.p == '"')) {
        // (Ethernet) the board id; an object here is the Arduino IDE words of older manifests
        if (!r.str(b->board, sizeof b->board, &fits) || !fits || !board::normKey(b->board) || !b->board[0]) {
          say(why, cap, "firmware.json: a build's board is not valid");
          return false;
        }
      } else if (strcmp(key, "size") == 0 || strcmp(key, "build") == 0) {
        uint32_t u = 0;
        bool isU = false;
        if (!r.num(&u, &isU) || !isU) {
          say(why, cap, "firmware.json: a build's %s is not a whole number", key);
          return false;
        }
        if (key[0] == 's') {
          b->size = u;
          hasSize = true;
        } else {
          b->build = u;
        }
      } else if (!r.skip(1)) {
        say(why, cap, "firmware.json does not read");
        return false;
      }
    } while (r.eat(','));
    if (!r.eat('}')) { say(why, cap, "firmware.json does not read"); return false; }
  }
  if (!hasChip || !hasFile || !hasSize || !hasSha || b->size == 0) {
    say(why, cap, "firmware.json: a build lacks its chip, file, size or sha256");
    return false;
  }
  if (!b->board[0]) snprintf(b->board, sizeof b->board, "%s", board::GENERIC);
  return true;
}

// (1.3.0) One entry of "radio_builds".
bool readRadio(Reader& r, RadioBuild* b, char* why, size_t cap) {
  memset(b, 0, sizeof *b);
  bool hasTarget = false, hasFile = false, hasSize = false, hasSha = false, hasVer = false;
  if (!r.eat('{')) { say(why, cap, "firmware.json: a radio build is not an object"); return false; }
  if (!r.eat('}')) {
    do {
      char key[24];
      bool fits;
      if (!r.str(key, sizeof key, &fits) || !r.eat(':')) { say(why, cap, "firmware.json does not read"); return false; }
      if (strcmp(key, "target") == 0) {
        if (!r.str(b->target, sizeof b->target, &fits) || !fits || !chipOk(b->target)) {
          say(why, cap, "firmware.json: a radio build's target is not valid");
          return false;
        }
        hasTarget = true;
      } else if (strcmp(key, "board") == 0) {
        if (!r.str(b->board, sizeof b->board, &fits) || !fits || !board::normKey(b->board) || !b->board[0]) {
          say(why, cap, "firmware.json: a radio build's board is not valid");
          return false;
        }
      } else if (strcmp(key, "file") == 0) {
        if (!r.str(b->file, sizeof b->file, &fits) || !fits || !fileOk(b->file)) {
          say(why, cap, "firmware.json: a radio build's file name is not valid");
          return false;
        }
        hasFile = true;
      } else if (strcmp(key, "version") == 0) {
        if (!r.str(b->version, sizeof b->version, &fits) || !fits || !ota::parseVersion(b->version, nullptr)) {
          say(why, cap, "firmware.json: a radio build's version is not x.y.z");
          return false;
        }
        hasVer = true;
      } else if (strcmp(key, "sha256") == 0) {
        if (!r.str(b->sha256, sizeof b->sha256, &fits) || !fits || !hex64(b->sha256)) {
          say(why, cap, "firmware.json: a radio build's sha256 is not 64 hex digits");
          return false;
        }
        hasSha = true;
      } else if (strcmp(key, "size") == 0) {
        bool isU = false;
        if (!r.num(&b->size, &isU) || !isU) {
          say(why, cap, "firmware.json: a radio build's size is not a whole number");
          return false;
        }
        hasSize = true;
      } else if (!r.skip(1)) {
        say(why, cap, "firmware.json does not read");
        return false;
      }
    } while (r.eat(','));
    if (!r.eat('}')) { say(why, cap, "firmware.json does not read"); return false; }
  }
  if (!hasTarget || !hasFile || !hasSize || !hasSha || !hasVer || b->size < 64 || b->size > RADIO_MAX) {
    say(why, cap, "firmware.json: a radio build lacks its target, file, version, size or sha256");
    return false;
  }
  if (!b->board[0]) snprintf(b->board, sizeof b->board, "%s", board::GENERIC);
  return true;
}

}  // namespace

const char* urlProblem(const char* url) {
  size_t n = url ? strlen(url) : 0;
  if (n == 0) return "a URL is needed";
  if (n > URL_MAX) return "at most 160 characters";
  if (strncmp(url, "https://", 8) != 0) return "it must start with https://";
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)url[i];
    if (c <= 0x20 || c >= 0x7f || c == '"' || c == '\'' || c == '<' || c == '>' || c == '\\' || c == '`' || c == '#' ||
        c == '?')
      return "no spaces, quotes, ?, # or other special characters";
  }
  const char* host = url + 8;
  const char* slash = strchr(host, '/');
  if (!slash || slash == host) return "it needs a host, then a path";
  for (const char* c = host; c < slash; c++)
    if (*c == '@') return "no user name or password in it";
  if (url[n - 1] != '/') return "it must end with / (the folder that holds firmware.json)";
  return nullptr;
}

const char* radioSource(const char* gwUrl, const char* radioUrl) {
  return radioUrl && *radioUrl && !urlProblem(radioUrl) ? radioUrl : gwUrl;
}

const char* radioUrlAsked(const char* in, char* out, size_t cap) {
  if (!out || !cap) return "no room";
  out[0] = 0;
  if (!in || !*in || strcmp(in, "default") == 0) return nullptr;
  const char* why = urlProblem(in);
  if (why) return why;
  if (strlen(in) >= cap) return "at most 160 characters";
  memcpy(out, in, strlen(in) + 1);
  return nullptr;
}

bool joinUrl(const char* base, const char* file, char* out, size_t cap) {
  if (!out || !cap) return false;
  out[0] = 0;
  if (urlProblem(base) || !fileOk(file)) return false;
  int k = snprintf(out, cap, "%s%s", base, file);
  if (k < 0 || (size_t)k >= cap) {
    out[0] = 0;
    return false;
  }
  return true;
}

void urlHost(const char* url, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (!url || strncmp(url, "https://", 8) != 0) return;
  const char* h = url + 8;
  size_t n = 0;
  while (h[n] && h[n] != '/' && h[n] != ':' && n + 1 < cap) {
    out[n] = h[n];
    n++;
  }
  out[n] = 0;
}

bool parseManifest(const char* json, size_t n, const char* chip, Manifest* out, char* why, size_t cap) {
  return parseManifest(json, n, chip, board::GENERIC, out, why, cap);
}

bool parseManifest(const char* json, size_t n, const char* chip, const char* boardId, Manifest* out, char* why,
                   size_t cap) {
  memset(out, 0, sizeof *out);
  if (!json || n == 0 || n > MANIFEST_MAX) {
    say(why, cap, "firmware.json is empty or too big");
    return false;
  }
  Reader r{json, json + n};
  bool product = false, name = false, version = false, builds = false;
  if (!r.eat('{')) { say(why, cap, "firmware.json is not a JSON object"); return false; }
  if (!r.eat('}')) {
    do {
      char key[24];
      bool fits;
      if (!r.str(key, sizeof key, &fits) || !r.eat(':')) { say(why, cap, "firmware.json does not read"); return false; }
      if (strcmp(key, "product") == 0 || strcmp(key, "name") == 0) {
        char v[32];
        if (!r.str(v, sizeof v, &fits)) { say(why, cap, "firmware.json does not read"); return false; }
        if (key[0] == 'p') product = strcmp(v, "ZIGMon Gateway") == 0;
        else name = strcmp(v, "ZigmonGateway") == 0;
      } else if (strcmp(key, "version") == 0) {
        if (!r.str(out->version, sizeof out->version, &fits) || !fits || !ota::parseVersion(out->version, nullptr)) {
          say(why, cap, "firmware.json: the version is not x.y.z");
          return false;
        }
        version = true;
      } else if (strcmp(key, "proto") == 0) {
        bool isU = false;
        if (!r.num(&out->proto, &isU) || !isU) { say(why, cap, "firmware.json: proto is not a number"); return false; }
      } else if (strcmp(key, "builds") == 0 || strcmp(key, "board_builds") == 0 ||
                 strcmp(key, "large_builds") == 0) {   // (1.14.0) builds over 4 MB (the Core2's)
        if (!r.eat('[')) { say(why, cap, "firmware.json: builds is not a list"); return false; }
        builds = builds || strcmp(key, "builds") == 0;
        if (!r.eat(']')) {
          do {
            Build b;
            if (!readBuild(r, &b, why, cap)) return false;
            if (out->builds == 32) { say(why, cap, "firmware.json lists too many builds"); return false; }
            out->builds++;
            if (chip && strcmp(b.chip, chip) == 0 && board::sameBoard(b.board, boardId)) {
              if (out->hasBuild) {
                say(why, cap, "firmware.json lists two builds for %s", chip);
                return false;
              }
              out->build = b;
              out->hasBuild = true;
            }
          } while (r.eat(','));
          if (!r.eat(']')) { say(why, cap, "firmware.json does not read"); return false; }
        }
      } else if (!r.skip(1)) {
        say(why, cap, "firmware.json does not read");
        return false;
      }
    } while (r.eat(','));
    if (!r.eat('}')) { say(why, cap, "firmware.json does not read"); return false; }
  }
  r.ws();
  if (r.p != r.end) { say(why, cap, "firmware.json has more after its end"); return false; }
  if (!product || !name) { say(why, cap, "firmware.json is not of the ZIGMon Gateway"); return false; }
  if (!version || !builds) { say(why, cap, "firmware.json lacks its version or builds"); return false; }
  return true;
}

Offer offerOf(const char* latest, const char* running) {
  ota::Version a, b;
  if (!ota::parseVersion(latest, &a) || !ota::parseVersion(running, &b)) return Offer::Invalid;
  int c = ota::compare(a, b);
  return c > 0 ? Offer::Newer : c == 0 ? Offer::Same : Offer::Older;
}

const char* offerName(Offer o) {
  switch (o) {
    case Offer::Newer: return "newer";
    case Offer::Same: return "same";
    case Offer::Older: return "older";
    case Offer::Invalid: break;
  }
  return "invalid";
}

const char* installProblem(const Manifest& m, const char* chip, const char* running, bool downgradeOk,
                           uint32_t maxSize, bool* downgradeRequired) {
  return installProblem(m, chip, board::GENERIC, running, downgradeOk, maxSize, downgradeRequired);
}

const char* installProblem(const Manifest& m, const char* chip, const char* boardId, const char* running,
                           bool downgradeOk, uint32_t maxSize, bool* downgradeRequired) {
  if (downgradeRequired) *downgradeRequired = false;
  if (!m.hasBuild) return "GitHub has no build of this version for this chip and board";
  if (!chip || strcmp(m.build.chip, chip) != 0) return "the build is for another chip";
  if (!board::sameBoard(m.build.board, boardId)) return "the build is for another board";   // (Ethernet)
  if (m.build.size < 64 || (maxSize && m.build.size > maxSize)) return "the image does not fit the app partition";
  switch (offerOf(m.version, running)) {
    case Offer::Newer: return nullptr;
    case Offer::Same: return "this version is already running";
    case Offer::Older:
      if (downgradeOk) return nullptr;
      if (downgradeRequired) *downgradeRequired = true;
      return "the version on GitHub is older than the running one: a downgrade must be confirmed";
    case Offer::Invalid: break;
  }
  return "the version does not read";
}

namespace {

// printable ASCII, no quotes or backslashes (it is shown on the pages), at least one character
bool textOk(const char* t) {
  if (!t || !*t) return false;
  for (; *t; t++)
    if ((unsigned char)*t < 32 || (unsigned char)*t > 126 || *t == '"' || *t == '\\' || *t == '<' || *t == '>') return false;
  return true;
}

bool httpsOk(const char* u) {
  if (strncmp(u, "https://", 8) != 0 || strlen(u) < 12) return false;
  for (const char* p = u; *p; p++)
    if ((unsigned char)*p <= 32 || (unsigned char)*p > 126 || *p == '"' || *p == '\\' || *p == '<' || *p == '>') return false;
  return true;
}

bool thirdPartyMode(const char* m) {
  return !strcmp(m, "zigbee_ncp") || !strcmp(m, "zigbee_router") || !strcmp(m, "thread_rcp");
}

// (1.8.0) ti: an entry of "radio_ti" (the TI CC2652P's Z-Stack images: modes coordinator and router, a .bin or .hex)
bool readThirdParty(Reader& r, efr::ThirdParty* t, char* why, size_t cap, bool ti = false) {
  memset(t, 0, sizeof *t);
  bool hasSize = false;
  if (!r.eat('{')) { say(why, cap, "firmware.json: a third-party radio image is not an object"); return false; }
  if (!r.eat('}')) {
    do {
      char key[24];
      bool fits = true;
      if (!r.str(key, sizeof key, &fits) || !r.eat(':')) { say(why, cap, "firmware.json does not read"); return false; }
      struct { const char* k; char* dst; size_t cap; } S[] = {
          {"mode", t->mode, sizeof t->mode},          {"target", t->target, sizeof t->target},
          {"board", t->board, sizeof t->board},       {"product", t->product, sizeof t->product},
          {"version", t->version, sizeof t->version}, {"file", t->file, sizeof t->file},
          {"kind", t->kind, sizeof t->kind},
          {"url", t->url, sizeof t->url},             {"sha256", t->sha256, sizeof t->sha256},
          {"source", t->source, sizeof t->source},    {"license", t->license, sizeof t->license},
          {"variant", t->variant, sizeof t->variant}, {"variant_label", t->label, sizeof t->label}};
      bool done = false;
      for (auto& f : S) {
        if (strcmp(key, f.k) != 0) continue;
        if (!r.str(f.dst, f.cap, &fits) || !fits) {
          say(why, cap, "firmware.json: a third-party radio image's %s does not read (or is too long)", f.k);
          return false;
        }
        done = true;
      }
      if (done) continue;
      if (strcmp(key, "size") == 0) {
        bool isU = false;
        if (!r.num(&t->size, &isU) || !isU) {
          say(why, cap, "firmware.json: a third-party radio image's size is not a whole number");
          return false;
        }
        hasSize = true;
      } else if (!r.skip(1)) {
        say(why, cap, "firmware.json does not read");
        return false;
      }
    } while (r.eat(','));
    if (!r.eat('}')) { say(why, cap, "firmware.json does not read"); return false; }
  }
  if (ti ? (strcmp(t->mode, "coordinator") && strcmp(t->mode, "router") && strcmp(t->mode, "thread_rcp") && strcmp(t->mode, "zigmon"))
         : !thirdPartyMode(t->mode)) {
    say(why, cap, "firmware.json: a third-party radio image is for no known radio mode");
    return false;
  }
  if (!chipOk(t->target)) { say(why, cap, "firmware.json: a third-party radio image's target is not valid"); return false; }
  if (!t->board[0]) snprintf(t->board, sizeof t->board, "%s", board::GENERIC);
  if (!board::normKey(t->board)) { say(why, cap, "firmware.json: a third-party radio image's board is not valid"); return false; }
  // no url: the image is shipped beside firmware.json (fetched from the same source)
  if (!fileOk(t->file) || (t->url[0] && !httpsOk(t->url)) || !hex64(t->sha256) || !hasSize || t->size < 64 ||
      t->size > RADIO_MAX) {
    say(why, cap, "firmware.json: a third-party radio image lacks a valid file, size or sha256 (or its URL is not https)");
    return false;
  }
  // the kind as tools/esp32_fw_dist.py names it (efr::thirdPartyKind; not linked here: the host tests build this alone)
  const char* wantKind = ti ? (!strcmp(t->mode, "coordinator") ? "zstack_coordinator" : !strcmp(t->mode, "router") ? "zstack_router"
                               : !strcmp(t->mode, "zigmon") ? "zigmon_radio" : "openthread_rcp")
                            : !strcmp(t->mode, "thread_rcp") ? "openthread_rcp" : t->mode;
  if (t->kind[0] && strcmp(t->kind, wantKind) != 0) {
    say(why, cap, "firmware.json: a third-party radio image is of another kind than its mode %s", t->mode);
    return false;
  }
  if (!textOk(t->product) || !textOk(t->version) || !textOk(t->source) || !textOk(t->license)) {
    say(why, cap, "firmware.json: a third-party radio image lacks its product, version, source or licence");
    return false;
  }
  // (variants) ZIGMon's own build of the mode: its name checked, its label (else the name); the standard build has none
  if (!variantOk(t->variant)) { say(why, cap, "firmware.json: a third-party radio image's variant is not valid"); return false; }
  if (!t->variant[0]) t->label[0] = 0;
  else if (!t->label[0]) snprintf(t->label, sizeof t->label, "%s", t->variant);
  else if (!textOk(t->label)) { say(why, cap, "firmware.json: a third-party radio image's variant_label is not valid"); return false; }
  return true;
}

}  // namespace

bool variantOk(const char* v) {
  if (!v) return false;
  size_t n = strlen(v);
  if (n == 0) return true;
  if (n > 23 || v[0] == '_' || v[0] == '-') return false;
  for (const char* p = v; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-')) return false;
  return true;
}

int parseRadioThirdParty(const char* json, size_t n, const char* target, const char* boardId, efr::ThirdParty* out, int max,
                         char* why, size_t cap) {
  if (!json || n == 0 || n > MANIFEST_MAX) {
    say(why, cap, "firmware.json is empty or too big");
    return -1;
  }
  Reader r{json, json + n};
  int count = 0;
  bool product = false;
  if (!r.eat('{')) { say(why, cap, "firmware.json is not a JSON object"); return -1; }
  if (!r.eat('}')) {
    do {
      char key[24];
      bool fits;
      if (!r.str(key, sizeof key, &fits) || !r.eat(':')) { say(why, cap, "firmware.json does not read"); return -1; }
      if (strcmp(key, "product") == 0) {
        char v[32];
        if (!r.str(v, sizeof v, &fits)) { say(why, cap, "firmware.json does not read"); return -1; }
        product = strcmp(v, "ZIGMon Gateway") == 0;
      } else if (strcmp(key, "radio_third_party") == 0) {
        if (!r.eat('[')) { say(why, cap, "firmware.json: radio_third_party is not a list"); return -1; }
        int listed = 0;
        if (!r.eat(']')) {
          do {
            efr::ThirdParty t;
            if (!readThirdParty(r, &t, why, cap)) return -1;
            if (++listed > 32) { say(why, cap, "firmware.json lists too many third-party radio images"); return -1; }
            if (!target || strcmp(t.target, target) != 0 || !board::sameBoard(t.board, boardId)) continue;
            for (int i = 0; i < count; i++)
              if (!strcmp(out[i].mode, t.mode) && !strcmp(out[i].variant, t.variant)) {
                char what[64];
                snprintf(what, sizeof what, "%s%s%s", t.mode, t.variant[0] ? ", variant " : "", t.variant);
                say(why, cap, "firmware.json lists two third-party images for the mode %s", what);
                return -1;
              }
            if (count < max) out[count++] = t;
          } while (r.eat(','));
          if (!r.eat(']')) { say(why, cap, "firmware.json does not read"); return -1; }
        }
      } else if (!r.skip(1)) {
        say(why, cap, "firmware.json does not read");
        return -1;
      }
    } while (r.eat(','));
    if (!r.eat('}')) { say(why, cap, "firmware.json does not read"); return -1; }
  }
  r.ws();
  if (r.p != r.end) { say(why, cap, "firmware.json has more after its end"); return -1; }
  if (!product) { say(why, cap, "firmware.json is not of the ZIGMon Gateway"); return -1; }
  return count;
}

// (1.8.0) firmware.json's "radio_ti": the TI radio's pinned Z-Stack images (see core_ghlogic.h)
int parseRadioTi(const char* json, size_t n, const char* target, const char* boardId, efr::ThirdParty* out, int max,
                         char* why, size_t cap) {
  if (!json || n == 0 || n > MANIFEST_MAX) {
    say(why, cap, "firmware.json is empty or too big");
    return -1;
  }
  Reader r{json, json + n};
  int count = 0;
  bool product = false;
  if (!r.eat('{')) { say(why, cap, "firmware.json is not a JSON object"); return -1; }
  if (!r.eat('}')) {
    do {
      char key[24];
      bool fits;
      if (!r.str(key, sizeof key, &fits) || !r.eat(':')) { say(why, cap, "firmware.json does not read"); return -1; }
      if (strcmp(key, "product") == 0) {
        char v[32];
        if (!r.str(v, sizeof v, &fits)) { say(why, cap, "firmware.json does not read"); return -1; }
        product = strcmp(v, "ZIGMon Gateway") == 0;
      } else if (strcmp(key, "radio_ti") == 0) {
        if (!r.eat('[')) { say(why, cap, "firmware.json: radio_ti is not a list"); return -1; }
        int listed = 0;
        if (!r.eat(']')) {
          do {
            efr::ThirdParty t;
            if (!readThirdParty(r, &t, why, cap, true)) return -1;
            if (++listed > 32) { say(why, cap, "firmware.json lists too many third-party radio images"); return -1; }
            if (!target || strcmp(t.target, target) != 0 || !board::sameBoard(t.board, boardId)) continue;
            for (int i = 0; i < count; i++)
              if (!strcmp(out[i].mode, t.mode) && !strcmp(out[i].variant, t.variant)) {
                char what[64];
                snprintf(what, sizeof what, "%s%s%s", t.mode, t.variant[0] ? ", variant " : "", t.variant);
                say(why, cap, "firmware.json lists two third-party images for the mode %s", what);
                return -1;
              }
            if (count < max) out[count++] = t;
          } while (r.eat(','));
          if (!r.eat(']')) { say(why, cap, "firmware.json does not read"); return -1; }
        }
      } else if (!r.skip(1)) {
        say(why, cap, "firmware.json does not read");
        return -1;
      }
    } while (r.eat(','));
    if (!r.eat('}')) { say(why, cap, "firmware.json does not read"); return -1; }
  }
  r.ws();
  if (r.p != r.end) { say(why, cap, "firmware.json has more after its end"); return -1; }
  if (!product) { say(why, cap, "firmware.json is not of the ZIGMon Gateway"); return -1; }
  return count;
}

bool parseRadioManifest(const char* json, size_t n, const char* target, const char* boardId, RadioManifest* out,
                        char* why, size_t cap) {
  memset(out, 0, sizeof *out);
  if (!json || n == 0 || n > MANIFEST_MAX) {
    say(why, cap, "firmware.json is empty or too big");
    return false;
  }
  Reader r{json, json + n};
  bool product = false, name = false;
  if (!r.eat('{')) { say(why, cap, "firmware.json is not a JSON object"); return false; }
  if (!r.eat('}')) {
    do {
      char key[24];
      bool fits;
      if (!r.str(key, sizeof key, &fits) || !r.eat(':')) { say(why, cap, "firmware.json does not read"); return false; }
      if (strcmp(key, "product") == 0 || strcmp(key, "name") == 0) {
        char v[32];
        if (!r.str(v, sizeof v, &fits)) { say(why, cap, "firmware.json does not read"); return false; }
        if (key[0] == 'p') product = strcmp(v, "ZIGMon Gateway") == 0;
        else name = strcmp(v, "ZigmonGateway") == 0;
      } else if (strcmp(key, "version") == 0) {
        if (!r.str(out->version, sizeof out->version, &fits) || !fits || !ota::parseVersion(out->version, nullptr)) {
          say(why, cap, "firmware.json: the version is not x.y.z");
          return false;
        }
      } else if (strcmp(key, "radio_builds") == 0) {
        if (!r.eat('[')) { say(why, cap, "firmware.json: radio_builds is not a list"); return false; }
        if (!r.eat(']')) {
          do {
            RadioBuild b;
            if (!readRadio(r, &b, why, cap)) return false;
            if (out->builds == 16) { say(why, cap, "firmware.json lists too many radio builds"); return false; }
            out->builds++;
            if (target && strcmp(b.target, target) == 0 && board::sameBoard(b.board, boardId)) {
              if (out->hasBuild) {
                say(why, cap, "firmware.json lists two radio builds for %s", target);
                return false;
              }
              out->build = b;
              out->hasBuild = true;
            }
          } while (r.eat(','));
          if (!r.eat(']')) { say(why, cap, "firmware.json does not read"); return false; }
        }
      } else if (!r.skip(1)) {
        say(why, cap, "firmware.json does not read");
        return false;
      }
    } while (r.eat(','));
    if (!r.eat('}')) { say(why, cap, "firmware.json does not read"); return false; }
  }
  r.ws();
  if (r.p != r.end) { say(why, cap, "firmware.json has more after its end"); return false; }
  if (!product || !name) { say(why, cap, "firmware.json is not of the ZIGMon Gateway"); return false; }
  return true;
}

const char* radioInstallProblem(const RadioManifest& m, const char* target, const char* boardId, const char* running,
                                bool downgradeOk, bool* downgradeRequired) {
  if (downgradeRequired) *downgradeRequired = false;
  if (!m.hasBuild) return "GitHub has no radio firmware for this board's radio";
  if (!target || strcmp(m.build.target, target) != 0) return "the radio firmware is for another radio chip";
  if (!board::sameBoard(m.build.board, boardId)) return "the radio firmware is for another board";
  if (m.build.size < 64 || m.build.size > RADIO_MAX) return "the radio firmware's size is not plausible";
  if (!running || !*running) return nullptr;   // another firmware runs (Zigbee): ours is no downgrade of it
  switch (offerOf(m.build.version, running)) {
    case Offer::Newer: return nullptr;
    case Offer::Same: return "this radio firmware version is already running";
    case Offer::Older:
      if (downgradeOk) return nullptr;
      if (downgradeRequired) *downgradeRequired = true;
      return "the radio firmware on GitHub is older than the running one: a downgrade must be confirmed";
    case Offer::Invalid: break;
  }
  return "the version does not read";
}


// ---- (1.3.0) why an HTTPS GET failed ----------------------------------------------------------------------
namespace {
const char* mbedtlsWhat(int code) {
  switch (code < 0 ? -code : code) {
    case 0x7880: return "the server ended the TLS session";
    case 0x7F00: return "out of memory";
    case 0x7780: return "the server sent a fatal TLS alert";
    case 0x7200: return "a TLS record did not read";
    case 0x7100: return "a TLS record is too big";
    case 0x0050: return "connection reset";
    case 0x004C: return "receiving failed";
    case 0x004E: return "sending failed";
    case 0x6800: return "a TLS read timed out";
  }
  return nullptr;
}
const char* errnoWhat(int e) {
  switch (e) {
    case ECONNRESET: return "connection reset";
    case ECONNABORTED: return "connection aborted";
    case ETIMEDOUT: return "timed out";
    case ENOTCONN: return "not connected";
    case EHOSTUNREACH: return "host unreachable";
    case ENETUNREACH: return "network unreachable";
    case ENOMEM: return "out of memory";
    case ENOBUFS: return "no network buffers";
    case EPIPE: return "broken pipe";
    case EAGAIN: return "would block";
  }
  return nullptr;
}
bool has(const char* s, const char* sub) { return s && sub && strstr(s, sub); }
bool named(const char* s) { return s && *s && strcmp(s, "ESP_OK") != 0; }
void cat(char* out, size_t cap, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
void cat(char* out, size_t cap, const char* fmt, ...) {
  size_t n = strlen(out);
  if (n + 1 >= cap) return;
  va_list a;
  va_start(a, fmt);
  vsnprintf(out + n, cap - n, fmt, a);
  va_end(a);
}
// " (mbedTLS -0x7F00: out of memory; errno 104: connection reset; ESP_ERR_...)": what the client captured
void details(const GetFailure& f, char* out, size_t cap, const char* name) {
  bool open = false;
  if (named(name)) {
    cat(out, cap, " (%s", name);
    open = true;
  }
  if (f.tlsCode) {
    int c = f.tlsCode < 0 ? -f.tlsCode : f.tlsCode;
    const char* w = mbedtlsWhat(c);
    cat(out, cap, "%smbedTLS -0x%04X%s%s", open ? "; " : " (", c, w ? ": " : "", w ? w : "");
    open = true;
  }
  if (f.sockErrno) {
    const char* w = f.tlsCode ? nullptr : errnoWhat(f.sockErrno);   // the mbedTLS reason says it already
    cat(out, cap, "%serrno %d%s%s", open ? "; " : " (", f.sockErrno, w ? ": " : "", w ? w : "");
    open = true;
  }
  if (open) cat(out, cap, ")");
}
}  // namespace

void getFailureText(const GetFailure& f, const char* host, unsigned timeoutS, char* out, size_t cap) {
  if (!out || !cap) return;
  out[0] = 0;
  const char* h = host && *host ? host : "the server";
  switch (f.stage) {
    case GetStage::Status:
      cat(out, cap, "HTTP %d%s", f.status,
          f.status >= 300 && f.status < 400 ? " (a redirect: not followed)" : f.status == 404 ? " (not found)" : "");
      return;
    case GetStage::Connect:
      if (f.oom) {
        cat(out, cap, "no memory for the TLS session (mbedTLS -0x7F00): see `mem`");
      } else {
        cat(out, cap, "no connection to %s", h);
        details(f, out, cap, named(f.lastName) ? f.lastName : f.retName);
      }
      break;
    case GetStage::Headers:
    case GetStage::Body: {
      if (f.stage == GetStage::Body) cat(out, cap, "the connection to %s broke during the answer", h);
      else cat(out, cap, "no answer from %s", h);
      const char* name = f.lastName;
      if (f.stage == GetStage::Headers && f.ret == -HTTP_EAGAIN && !f.tlsCode) {
        cat(out, cap, ": nothing within %u s", timeoutS);
        name = nullptr;
      } else if (has(f.lastName, "TCP_CLOSED_FIN")) {
        cat(out, cap, ": it closed the connection");
        name = nullptr;
      } else if (has(f.lastName, "CONNECTION_TIMEOUT")) {
        cat(out, cap, ": nothing within %u s", timeoutS);
        name = nullptr;
      } else if (f.oom || f.tlsCode) {
        cat(out, cap, ": TLS read failed");
        name = nullptr;   // ESP_ERR_MBEDTLS_SSL_READ_FAILED says the same
      } else if (f.sockErrno) {
        cat(out, cap, ": the socket failed");
      } else if (!named(f.lastName)) {
        cat(out, cap, ": the read failed (ESP_FAIL, no cause given)");
      }
      details(f, out, cap, name);
      break;
    }
  }
  if (f.intFree)
    cat(out, cap, "; RAM free %lu KB, block %lu KB", (unsigned long)(f.intFree / 1024), (unsigned long)(f.intLargest / 1024));
}

uint32_t getRetryMs(const GetFailure& f, int tries, bool oomRetried, bool* dropSessions) {
  if (dropSessions) *dropSessions = false;
  if (tries >= GET_ATTEMPTS) return 0;
  if (f.oom) {
    if (oomRetried) return 0;
    if (dropSessions) *dropSessions = true;
    return GET_OOM_RETRY_MS;
  }
  // one retry for a broken connection (an out-of-memory retry made before does not count)
  int brokenTries = oomRetried ? tries - 1 : tries;
  if (brokenTries >= 2) return 0;
  switch (f.stage) {
    case GetStage::Connect: return f.tlsFlags ? 0 : GET_RETRY_MS;   // a refused certificate stays refused
    case GetStage::Headers:
    case GetStage::Body: return GET_RETRY_MS;
    case GetStage::Status: return f.status >= 500 && f.status <= 599 ? GET_RETRY_MS : 0;
  }
  return 0;
}

}  // namespace gh
}  // namespace gw
