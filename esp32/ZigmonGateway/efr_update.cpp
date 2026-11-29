// ZIGMon ESP32 Gateway - updating the EFR32's radio firmware safely (see efr_update.h).
#include "efr_update.h"

#include <stdio.h>
#include <string.h>

#include "core_ed25519.h"

namespace gw {
namespace efr {

namespace {

bool parse3(const char* s, unsigned v[3]) {
  if (!s || !*s) return false;
  for (int i = 0; i < 3; i++) {
    if (*s < '0' || *s > '9') return false;
    unsigned x = 0;
    int digits = 0;
    while (*s >= '0' && *s <= '9') {
      x = x * 10 + (unsigned)(*s - '0');
      if (++digits > 5) return false;
      s++;
    }
    v[i] = x;
    if (i < 2) {
      if (*s != '.') return false;
      s++;
    }
  }
  return *s == 0;
}

// appends s to out (cap bytes, NUL-terminated), cut where it does not fit
void cat(char* out, size_t cap, const char* s) {
  if (!out || !cap || !s) return;
  size_t n = strlen(out);
  while (*s && n + 1 < cap) out[n++] = *s++;
  out[n] = 0;
}

}  // namespace

void versionText(uint32_t v, char* out, size_t cap) {
  if (out && cap) snprintf(out, cap, "%u.%u.%u", (unsigned)((v >> 16) & 0xFFFF), (unsigned)((v >> 8) & 0xFF), (unsigned)(v & 0xFF));
}

void versionText3(const uint8_t ver[3], char* out, size_t cap) {
  if (out && cap) snprintf(out, cap, "%u.%u.%u", ver[0], ver[1], ver[2]);
}

int versionCmp(const char* a, const char* b) {
  unsigned x[3], y[3];
  bool ka = parse3(a, x), kb = parse3(b, y);
  if (!ka || !kb) return ka == kb ? 0 : ka ? 1 : -1;
  for (int i = 0; i < 3; i++)
    if (x[i] != y[i]) return x[i] > y[i] ? 1 : -1;
  return 0;
}

const char* describe(const uint8_t* d, size_t n, const char* source, Image* out) {
  memset(out, 0, sizeof *out);
  out->data = d;
  out->n = n;
  out->source = source ? source : "";
  GblInfo gi;
  const char* why = gblCheck(d, n, &gi);
  out->kind = gi.kind;
  if (gi.kind == GBL_ZIGMON) versionText(gi.appVersion, out->version, sizeof out->version);
  return why;
}

const Image* pickFallback(const char* running, const Image* kept, const Image* builtin) {
  bool ours = running && *running;
  if (ours && kept && kept->kind == GBL_ZIGMON && strcmp(kept->version, running) == 0) return kept;
  if (ours && builtin && strcmp(builtin->version, running) == 0) return builtin;
  if (kept && kept->kind == GBL_ZIGMON) return kept;
  return builtin;
}

Outcome installSafe(Flasher& f, const Image& next, const Image* fallback, uint32_t verifyMs) {
  Outcome o;
  memset(&o, 0, sizeof o);
  char tx[120] = {0};
  uint8_t ver[3] = {0, 0, 0};
  bool ours = next.kind == GBL_ZIGMON;
  f.phase("writing");
  Flasher::Tx t = f.flash(next.data, next.n, tx, sizeof tx);
  if (t == Flasher::TX_NOT_STARTED) {
    // nothing written: whatever ran runs on
    f.phase("checking");
    if (f.bootOurs(verifyMs, ver)) versionText3(ver, o.running, sizeof o.running);
    cat(o.msg, sizeof o.msg, "nothing was written: ");
    cat(o.msg, sizeof o.msg, tx[0] ? tx : "the Gecko bootloader did not answer");
    return o;
  }
  o.wrote = true;
  if (t == Flasher::TX_DONE) {
    if (!ours && next.expect == FW_UNKNOWN) {
      // another firmware (Zigbee): not ours to ping - confirmed by typing, detected afterwards
      o.ok = true;
      cat(o.msg, sizeof o.msg, tx[0] ? tx : "written");
      return o;
    }
    if (!ours) {
      // (radio modes) a coordinator or an RCP: it must answer as one, else what ran before goes back
      f.phase("checking");
      if (f.bootForeign(next.expect, verifyMs)) {
        o.ok = true;
        cat(o.msg, sizeof o.msg, tx[0] ? tx : "written");
        cat(o.msg, sizeof o.msg, "; ");
        cat(o.msg, sizeof o.msg, firmwareLabel(next.expect));
        cat(o.msg, sizeof o.msg, " answers");
        return o;
      }
    }
    f.phase("checking");
    if (f.bootOurs(verifyMs, ver)) {
      versionText3(ver, o.running, sizeof o.running);
      if (!next.version[0] || strcmp(o.running, next.version) == 0) {
        o.ok = true;
        cat(o.msg, sizeof o.msg, "ZIGMon radio ");
        cat(o.msg, sizeof o.msg, o.running);
        cat(o.msg, sizeof o.msg, " installed and answering");
        return o;
      }
      // ours answers, but not the version written: the bootloader kept what was there
      cat(o.msg, sizeof o.msg, "the bootloader did not take ");
      cat(o.msg, sizeof o.msg, next.version);
      cat(o.msg, sizeof o.msg, ": ZIGMon radio ");
      cat(o.msg, sizeof o.msg, o.running);
      cat(o.msg, sizeof o.msg, " still runs");
      return o;
    }
  }
  // it broke, or it does not come up: what ran before goes back
  char first[160] = {0};
  if (t == Flasher::TX_BROKEN) {
    cat(first, sizeof first, "the transfer of ");
    cat(first, sizeof first, ours ? next.version : "the image");
    cat(first, sizeof first, " failed (");
    cat(first, sizeof first, tx);
    cat(first, sizeof first, ")");
  } else {
    char secs[12];
    snprintf(secs, sizeof secs, "%u", (unsigned)(verifyMs / 1000));
    if (ours) {
      cat(first, sizeof first, "ZIGMon radio ");
      cat(first, sizeof first, next.version);
    } else {
      cat(first, sizeof first, "it was written, but ");
      cat(first, sizeof first, firmwareLabel(next.expect));
    }
    cat(first, sizeof first, " did not answer within ");
    cat(first, sizeof first, secs);
    cat(first, sizeof first, " s");
  }
  cat(o.msg, sizeof o.msg, first);
  if (!fallback || !fallback->data || !fallback->n) {
    o.lost = true;
    cat(o.msg, sizeof o.msg, ", and there is nothing to go back to: install a firmware again");
    return o;
  }
  f.phase("restoring");
  char tx2[120] = {0};
  Flasher::Tx t2 = f.flash(fallback->data, fallback->n, tx2, sizeof tx2);
  bool back = false;
  if (t2 == Flasher::TX_DONE) {
    if (fallback->kind == GBL_ZIGMON) {
      f.phase("checking");
      back = f.bootOurs(verifyMs, ver);
      if (back) versionText3(ver, o.running, sizeof o.running);
    } else {
      back = true;
    }
  }
  const char* which = strcmp(fallback->source, "builtin") == 0 ? "the one built into this gateway firmware" : "the one that ran before";
  if (back) {
    o.restored = true;
    cat(o.msg, sizeof o.msg, ": ZIGMon radio ");
    cat(o.msg, sizeof o.msg, fallback->version);
    cat(o.msg, sizeof o.msg, " (");
    cat(o.msg, sizeof o.msg, which);
    cat(o.msg, sizeof o.msg, ") installed again");
    return o;
  }
  o.lost = true;
  cat(o.msg, sizeof o.msg, ", and putting back ");
  cat(o.msg, sizeof o.msg, which);
  cat(o.msg, sizeof o.msg, " failed too (");
  cat(o.msg, sizeof o.msg, tx2[0] ? tx2 : "no answer");
  cat(o.msg, sizeof o.msg, "): install a firmware again");
  return o;
}

const char* checkSignedRadio(const char* man, size_t manLen, const uint8_t* sig, size_t sigLen, const uint8_t key[32],
                             const char* target, const char* board, gh::RadioManifest* m, char* why, size_t cap) {
  if (!man || !manLen) return "firmware.json is empty";
  if (!sig || sigLen != gh::SIG_LEN) return "firmware.json.sig is not a signature (64 bytes)";
  if (!ed25519::verify(sig, key, (const uint8_t*)man, manLen)) return "firmware.json is not signed by the ZIGMon release key: refused";
  if (!gh::parseRadioManifest(man, manLen, target, board, m, why, cap)) return why && *why ? why : "firmware.json does not read";
  if (!m->hasBuild) return "firmware.json has no radio firmware for this board's radio";
  return nullptr;
}

const char* checkRadioImage(const gh::RadioBuild& b, const uint8_t* d, size_t n, const uint8_t sha[32]) {
  if (n != b.size) return "the radio image is not the size firmware.json names: refused";
  static const char* const HEX = "0123456789abcdef";
  for (int i = 0; i < 32; i++)
    if (b.sha256[2 * i] != HEX[sha[i] >> 4] || b.sha256[2 * i + 1] != HEX[sha[i] & 15])
      return "the radio image's SHA-256 is not the one firmware.json names: refused";
  Image im;
  const char* why = describe(d, n, "github", &im);
  if (why) return why;
  if (im.kind != GBL_ZIGMON) return "the radio image is not ZIGMon radio: refused";
  if (strcmp(im.version, b.version) != 0) return "the radio image carries another version than firmware.json names: refused";
  return nullptr;
}

}  // namespace efr
}  // namespace gw
