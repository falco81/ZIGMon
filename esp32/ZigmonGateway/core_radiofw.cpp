// ZIGMon ESP32 Gateway - the second radio's firmware (see core_radiofw.h, PROTOCOL.md 14.7).
#include "core_radiofw.h"

#if GW_RADIO_FW

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "core_config.h"
#include "core_crypto.h"
#include "core_efr32.h"
#include "core_events.h"
#include "core_ghlogic.h"
#include "core_ghupdate.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_reqanswer.h"
#include "core_otalogic.h"
#include "core_sys.h"
#include "core_util.h"
#if GW_RADIO_TI
#  include "core_ti.h"
#  include "mod_tiradio.h"
#  include "ti_zigmon_fw.h"
#else
#  include "efr32_fw.h"
#endif
#include "efr_modes.h"
#include "efr_update.h"
#include "mod_efr32radio.h"

namespace gw {
namespace radiofw {

namespace {

const char* const TAG = "radiofw";

// ---- (1.10.0) the radio this runs for: the EFR32 (its XMODEM installs over the Gecko bootloader), or the SLZB-06U's
// CC2652P (installs over its ROM bootloader, through the tiradio part); everything else is the same for both
#if GW_RADIO_TI
const char* const CHIP = "CC2652P";
bool hwAvailable() { return tiradio::available(); }
bool hwOn() { return tiradio::running(); }
const char* hwBusy() {
  tiradio::State st = tiradio::state();
  return st == tiradio::S_FLASHING ? "installing" : nullptr;
}
void hwRunning(char* v, size_t cap) {
  v[0] = 0;
  if (tiradio::zigmonHanded()) efr32::runningVersion(v, cap);
}
#else
const char* const CHIP = "EFR32";
bool hwAvailable() { return efr32::available(); }
bool hwOn() { return efr32::running(); }
const char* hwBusy() {
  efr32::Status s = efr32::status();
  return s.state == efr32::S_FLASHING || s.state == efr32::S_STARTING ? efr32::stateName(s.state) : nullptr;
}
void hwRunning(char* v, size_t cap) { efr32::runningVersion(v, cap); }
#endif
const size_t OFFER_MAX = 20;
const size_t NOTES_MAX = 600;
const uint32_t IDLE_S = 60;          // an upload without a chunk this long is abandoned
const uint32_t REQUEST_S = 30 * 60;  // an install request is forgotten after this

struct Offer {
  char version[12];
  char board[17];
  uint32_t size;
  char sha[65];
  char notes[NOTES_MAX + 1];
};

// (1.3.2) a radio mode's image in ZIGMon's repository (its offer's "images"): listed on the page, sent when asked
const size_t MODE_OFFER_MAX = 8;
struct ModeOffer {
  char mode[16];
  char variant[24];
  char label[32];
  char product[40];
  char version[24];
  char board[17];
  uint32_t size;
  char sha[65];
};

SemaphoreHandle_t g_mx = nullptr;
struct Lock {
  Lock() {
    if (!g_mx) g_mx = xSemaphoreCreateMutex();
    xSemaphoreTake(g_mx, portMAX_DELAY);
  }
  ~Lock() { xSemaphoreGive(g_mx); }
};

Offer* g_offer = nullptr;
size_t g_offerN = 0;
ModeOffer* g_mOffer = nullptr;
size_t g_mOfferN = 0;
// (1.3.2) an install of a mode's image from ZIGMon, asked on the page: ZIGMon sends it (begin {mode, variant}) if it allows
bool g_mreq = false;
char g_mreqMode[16] = {0}, g_mreqVariant[24] = {0}, g_mreqSha[65] = {0}, g_mreqVersion[24] = {0};
uint32_t g_mreqAt = 0, g_mreqMono = 0;
char g_mreqLabel[32] = {0};   // the variant in words ("64 children"), as the offer said it
bool g_req = false;
char g_reqVersion[12] = {0};
uint32_t g_reqAt = 0, g_reqMono = 0;
// ZIGMon's answers to them (its offer's "request_answer" / "mode_request_answer", core_reqanswer.h)
reqans::Answer g_reqAns, g_mreqAns;
// the image ZIGMon sends
uint8_t* g_buf = nullptr;
uint32_t g_size = 0, g_got = 0, g_lastMono = 0;
char g_sha[65] = {0}, g_version[12] = {0};
bool g_downgrade = false;
int g_upMode = -1;   // (radio modes) the third-party mode the image ZIGMon sends switches to; -1: ZIGMon radio
char g_variant[24] = {0}, g_vlabel[32] = {0};   // (variants) which build of the mode it is ("": the standard one), in words
crypto::Sha256* g_hash = nullptr;
// the last outcome ZIGMon may ask about (also an upload refused before the EFR32 saw it)
bool g_lastOk = false;
char g_lastMsg[200] = {0};
uint32_t g_lastAt = 0;

void dropUpload() {
  if (g_buf) bigFree(g_buf);
  g_buf = nullptr;
  g_size = g_got = 0;
  g_upMode = -1;
  if (g_hash) {
    delete g_hash;
    g_hash = nullptr;
  }
}

void said(bool ok, const char* msg) {
  g_lastOk = ok;
  copyStr(g_lastMsg, sizeof g_lastMsg, msg);
  g_lastAt = clockSet() ? nowUnix() : 0;
}

bool hex64(const char* s) { return s && strlen(s) == 64 && isHex(s, 64); }

void json(https::Response& r, JsonDocument& d) {
  r.body = "";
  serializeJson(d, r.body);
}

int begin(JsonObjectConst in, String& err, bool* needDown) {
  *needDown = false;
  JsonVariantConst sz = in["size"], dg = in["downgrade"];
  const char* sha = in["sha256"] | (const char*)nullptr;
  const char* ver = in["version"] | (const char*)nullptr;
  const char* tgt = in["target"] | TARGET;
  const char* brd = in["board"] | GW_BOARD_KEY;
  // (radio modes, PROTOCOL.md 14.8) with "mode": a third-party mode's image from ZIGMon's repository (the shipped
  // community build), installed as a switch to that mode (core_efr32's switchMode: the same checks and refusals as an
  // upload on the page, the kind of the image the mode's); it wants the typed confirm as every switch does
  const char* modeId = in["mode"] | (const char*)nullptr;
  int upMode = -1;
  if (!hwAvailable()) { err = String("this board has no ") + CHIP; return 400; }
  // (variants) with "variant" ("64children"; "" or none the standard build) and "variant_label": which build of the mode
  const char* variant = in["variant"] | "";
  const char* vlabel = in["variant_label"] | "";
  if (!gh::variantOk(variant)) { err = "variant: 1-23 of a-z 0-9 _ - (64children), or none for the standard build"; return 400; }
  if (*variant && !modeId) { err = "variant: only with a mode"; return 400; }
  if (strlen(vlabel) >= sizeof g_vlabel) { err = "variant_label: at most 31 characters"; return 400; }
  if (modeId) {
    upMode = efr::modeFromId(modeId);
    if (upMode <= efr::MODE_ZIGMON) { err = "mode: zigbee_ncp, zigbee_router or thread_rcp (ZIGMon radio is sent without one)"; return 400; }
    if (strcmp(in["confirm"] | "", efr::CONFIRM_SWITCH) != 0) {
      err = String("confirm: type ") + efr::CONFIRM_SWITCH + " (this replaces the " + CHIP + "'s firmware)";
      return 400;
    }
  }
  if (!sz.is<uint32_t>() || sz.as<uint32_t>() < 64 || sz.as<uint32_t>() > MAX_SIZE) { err = "size: a radio image of at most 1 MB"; return 400; }
  if (!hex64(sha)) { err = "sha256: 64 hex digits"; return 400; }
  if (upMode < 0 && (!ota::parseVersion(ver, nullptr) || strlen(ver) >= sizeof g_version)) { err = "version: x.y.z"; return 400; }
  if (upMode >= 0 && (!ver || !*ver || strlen(ver) >= sizeof g_version || strspn(ver, "0123456789.") != strlen(ver))) {
    err = "version: the stack's version (8.0.3.0)";
    return 400;
  }
  if (!dg.isNull() && !dg.is<bool>()) { err = "downgrade: true or false"; return 400; }
  if (strcmp(tgt, TARGET) != 0) { err = String("the image is for the radio ") + tgt + ", this board's is " + TARGET; return 400; }
  if (!board::sameBoard(brd, GW_BOARD_KEY)) { err = String("the image is for the board ") + brd + ", this gateway is " + GW_BOARD_KEY; return 400; }
  if (!hwOn()) { err = String("the ") + CHIP + " radio module is off: switch it on first (Modules, " + CHIP + " radio)"; return 409; }
  if (const char* busy = hwBusy()) { err = String("the ") + CHIP + " is busy (" + busy + ")"; return 409; }
  char run[12];
  hwRunning(run, sizeof run);
  if (upMode < 0 && run[0] && efr::versionCmp(ver, run) < 0 && !(dg | false)) {
    *needDown = true;
    err = String("ZIGMon radio ") + ver + " is older than the running " + run + ": a downgrade must be confirmed";
    return 400;
  }
  Lock l;
  if (g_buf) { err = "an upload is already in progress"; return 409; }
  g_buf = (uint8_t*)bigAlloc(sz.as<uint32_t>());
  g_hash = new crypto::Sha256();
  if (!g_buf || !g_hash) { dropUpload(); err = "no memory for the image"; return 503; }
  g_hash->begin();
  g_size = sz.as<uint32_t>();
  g_got = 0;
  g_lastMono = monoS();
  for (int i = 0; i < 64; i++) g_sha[i] = (char)tolower((unsigned char)sha[i]);
  g_sha[64] = 0;
  copyStr(g_version, sizeof g_version, ver);
  g_downgrade = dg | false;
  g_upMode = upMode;
  copyStr(g_variant, sizeof g_variant, variant);
  copyStr(g_vlabel, sizeof g_vlabel, *variant ? vlabel : "");
  if (upMode >= 0) {
    g_mreq = false;   // (1.3.2) begin clears a mode's request too
    LOGI(TAG, "ZIGMon sends %s %s (%lu bytes): a switch to %s", efr::modeInfo(upMode).product, g_version, (unsigned long)g_size,
         efr::modeInfo(upMode).id);
    return 0;
  }
  g_req = false;   // begin clears the request
  LOGI(TAG, "ZIGMon sends ZIGMon radio %s (%lu bytes)%s", g_version, (unsigned long)g_size, g_downgrade ? ", a downgrade" : "");
  return 0;
}

int finish(String& err) {
  uint8_t* d;
  uint32_t n;
  int mode;
  char version[sizeof g_version], variant[sizeof g_variant], vlabel[sizeof g_vlabel], sha[sizeof g_sha];
  {
    Lock l;
    if (!g_buf) { err = "no update is in progress"; return 409; }
    if (g_got != g_size) {
      err = String("the image is short: ") + g_got + " of " + g_size + " bytes";
      dropUpload();
      said(false, err.c_str());
      return 400;
    }
    uint8_t dig[32];
    g_hash->finish(dig);
    char hex[65];
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", dig[i]);
    if (strcmp(hex, g_sha) != 0) {
      err = "the SHA-256 does not match";
      dropUpload();
      said(false, err.c_str());
      return 400;
    }
#if GW_RADIO_TI
    // (1.10.0) a CC2652P image: the whole flash (or less), checked as an upload is (never one that locks the ROM bootloader out)
    char whyBuf[96];
    ti::ImageInfo ii;
    const char* why = ti::imageCheck(g_buf, g_size, ti::CC2652_FLASH, &ii, whyBuf, sizeof whyBuf);
#else
    efr::Image im;
    const char* why = efr::describe(g_buf, g_size, "zigmon", &im);
    if (g_upMode >= 0) {   // (radio modes) a third-party mode's image: of the mode's kind (named, never "unknown")
      if (!why) why = efr::imageForMode(g_upMode, im.kind, false);
    } else {
      if (!why && im.kind != efr::GBL_ZIGMON) why = "it is not a ZIGMon radio image (ZIGMon sends only those)";
      if (!why && strcmp(im.version, g_version) != 0) why = "the image carries another version than announced";
    }
#endif
    if (why) {
      err = why;
      dropUpload();
      said(false, why);
      return 400;
    }
    d = g_buf;
    n = g_size;
    mode = g_upMode;
    copyStr(version, sizeof version, g_version);
    copyStr(variant, sizeof variant, g_variant);
    copyStr(vlabel, sizeof vlabel, g_vlabel);
    copyStr(sha, sizeof sha, g_sha);
    g_buf = nullptr;   // efr32 takes it over
    dropUpload();
    g_lastMsg[0] = 0;   // what the EFR32 says next is the outcome
  }
#if GW_RADIO_TI
  {   // (1.10.0) the CC2652P: written over its ROM bootloader as its own page's installs are, its mode set once it runs
    int tm = mode >= 0 ? ti::modeFromEfrId(efr::modeInfo(mode).id) : (int)ti::MODE_ZIGMON;
    char label[96];   // cut to the status's 48 there
    snprintf(label, sizeof label, "%s %s%s%s", mode >= 0 ? ti::modeProduct(tm) : "ZIGMon radio", version, *vlabel ? " " : "", vlabel);
    label[47] = 0;
    if (!tiradio::install(d, n, tm, "zigmon", label, err)) {   // takes d over
      Lock l;
      said(false, err.c_str());
      return 409;
    }
    {
      Guard gd;
      tiradioRecordSent(tm, mode >= 0 ? ti::modeProduct(tm) : "ZIGMon radio", version, "", variant, vlabel, sha);
    }
    LOGW(TAG, "the CC2652P to %s%s%s: the image ZIGMon sent", ti::modeId(tm), *variant ? " " : "", variant);
    return 0;
  }
#endif
  if (mode >= 0) {   // (radio modes) the switch: written, then checked as every switch (the NCP's ASH, the RCP's Spinel)
    if (!efr32::switchMode(mode, d, n, "zigmon", err)) {   // frees d when refused
      Lock l;
      said(false, err.c_str());
      return 409;
    }
    // (variants) the page names it as the mode's image: the stack, its version, which build
    // (1.3.2) with its SHA-256 (checked above): a build of the mode is told by it, also when no variant was named
    {
      Guard gd;
      efr32radioRecordSent(mode, efr::modeInfo(mode).product, version, "", variant, vlabel, sha);
    }
    LOGW(TAG, "switching the radio to %s%s%s: the image ZIGMon sent", efr::modeInfo(mode).id, *variant ? " " : "", variant);
    return 0;
  }
  if (!efr32::installFrom(d, n, "zigmon", err)) {   // frees d when refused
    Lock l;
    said(false, err.c_str());
    return 409;
  }
  return 0;
}

// (1.3.2) the offer's "images": the radio modes' images in ZIGMon's repository (none: an older ZIGMon - the list emptied).
// Only those for this radio and board are kept. 0, or 400 with err (nothing changed).
int parseModeOffer(JsonArrayConst im, ModeOffer** outList, size_t* outN, String& err) {
  *outList = nullptr;
  *outN = 0;
  if (im.isNull()) return 0;
  if (im.size() > 4 * MODE_OFFER_MAX) { err = "images: a list of at most 32"; return 400; }
  ModeOffer* list = im.size() ? (ModeOffer*)bigAlloc(MODE_OFFER_MAX * sizeof(ModeOffer)) : nullptr;
  if (im.size() && !list) { err = "no memory for the offer"; return 500; }
  size_t i = 0, at = 0;
  for (JsonVariantConst v : im) {
    const char* bad = nullptr;
    const char* mode = v["mode"] | (const char*)nullptr;
    const char* var = v["variant"] | "";
    const char* lab = v["variant_label"] | "";
    const char* prod = v["product"] | "";
    const char* ver = v["version"] | (const char*)nullptr;
    const char* sha = v["sha256"] | (const char*)nullptr;
    int m = efr::modeFromId(mode ? mode : "");
    if (!v.is<JsonObjectConst>()) bad = "";
    else if (m <= efr::MODE_ZIGMON) bad = "mode";
    else if (!gh::variantOk(var)) bad = "variant";
    else if (strlen(lab) >= sizeof list[0].label) bad = "variant_label";
    else if (strlen(prod) >= sizeof list[0].product) bad = "product";
    else if (!ver || !*ver || strlen(ver) >= sizeof list[0].version || strspn(ver, "0123456789.") != strlen(ver)) bad = "version";
    else if (!v["target"].is<const char*>() || strlen(v["target"].as<const char*>()) > 16) bad = "target";
    else if (!v["size"].is<uint32_t>() || v["size"].as<uint32_t>() < 64 || v["size"].as<uint32_t>() > MAX_SIZE) bad = "size";
    else if (!hex64(sha)) bad = "sha256";
    else if (!v["board"].isNull() && (!v["board"].is<const char*>() || !board::normKey(v["board"].as<const char*>()))) bad = "board";
    if (bad) {
      bigFree(list);
      err = String("images[") + at + "]" + (*bad ? "." : "") + bad + " is not valid";
      return 400;
    }
    at++;
    if (strcmp(v["target"].as<const char*>(), TARGET) != 0) continue;   // another radio's
    if (!v["board"].isNull() && !board::sameBoard(v["board"].as<const char*>(), GW_BOARD_KEY)) continue;   // another board's
    if (i >= MODE_OFFER_MAX) continue;
    ModeOffer& o = list[i];
    memset(&o, 0, sizeof o);
    copyStr(o.mode, sizeof o.mode, efr::modeInfo(m).id);
    copyStr(o.variant, sizeof o.variant, var);
    // the label in words: printable ASCII only
    size_t k = 0;
    for (const char* q = *var ? (*lab ? lab : var) : ""; *q && k + 1 < sizeof o.label; q++)
      if (*q >= 0x20 && *q < 0x7F && *q != '<' && *q != '>') o.label[k++] = *q;
    o.label[k] = 0;
    k = 0;
    for (const char* q = *prod ? prod : efr::modeInfo(m).product; *q && k + 1 < sizeof o.product; q++)
      if (*q >= 0x20 && *q < 0x7F && *q != '<' && *q != '>') o.product[k++] = *q;
    o.product[k] = 0;
    copyStr(o.version, sizeof o.version, ver);
    copyStr(o.board, sizeof o.board, v["board"] | "");
    o.size = v["size"].as<uint32_t>();
    for (int q = 0; q < 64; q++) o.sha[q] = (char)tolower((unsigned char)sha[q]);
    o.sha[64] = 0;
    bool dup = false;   // one per mode and variant
    for (size_t q = 0; q < i; q++) dup = dup || (!strcmp(list[q].mode, o.mode) && !strcmp(list[q].variant, o.variant));
    if (!dup) i++;
  }
  *outList = list;
  *outN = i;
  return 0;
}

int setOffer(JsonArrayConst vs, String& err, size_t* kept, JsonArrayConst images = JsonArrayConst(), size_t* keptImages = nullptr) {
  if (vs.isNull() || vs.size() > OFFER_MAX) { err = "versions: a list of at most 20"; return 400; }
  ModeOffer* mlist = nullptr;
  size_t mn = 0;
  {
    int st = parseModeOffer(images, &mlist, &mn, err);
    if (st) return st;
  }
  size_t n = vs.size();
  Offer* list = n ? (Offer*)bigAlloc(n * sizeof(Offer)) : nullptr;
  if (n && !list) { bigFree(mlist); err = "no memory for the offer"; return 500; }
  size_t i = 0;
  for (JsonVariantConst v : vs) {
    Offer& o = list[i];
    const char* bad = nullptr;
    const char* ver = v["version"] | (const char*)nullptr;
    const char* sha = v["sha256"] | (const char*)nullptr;
    JsonVariantConst notes = v["notes"];
    if (!v.is<JsonObjectConst>()) bad = "";
    else if (!ota::parseVersion(ver, nullptr) || strlen(ver) >= sizeof o.version) bad = "version";
    else if (!v["target"].is<const char*>() || strlen(v["target"].as<const char*>()) > 16) bad = "target";
    else if (!v["size"].is<uint32_t>() || v["size"].as<uint32_t>() == 0 || v["size"].as<uint32_t>() > MAX_SIZE) bad = "size";
    else if (!hex64(sha)) bad = "sha256";
    else if (!notes.isNull() && !notes.is<const char*>()) bad = "notes";
    else if (!v["board"].isNull() && (!v["board"].is<const char*>() || !board::normKey(v["board"].as<const char*>()))) bad = "board";
    if (bad) {
      bigFree(list);
      bigFree(mlist);
      err = String("versions[") + i + "]" + (*bad ? "." : "") + bad + " is not valid";
      return 400;
    }
    if (strcmp(v["target"].as<const char*>(), TARGET) != 0) continue;   // another radio's: not kept
    copyStr(o.version, sizeof o.version, ver);
    copyStr(o.board, sizeof o.board, v["board"] | "");
    o.size = v["size"].as<uint32_t>();
    for (int k = 0; k < 64; k++) o.sha[k] = (char)tolower((unsigned char)sha[k]);
    o.sha[64] = 0;
    const char* nt = notes.isNull() ? "" : notes.as<const char*>();
    size_t nl = strlen(nt);
    if (nl > NOTES_MAX) {
      nl = NOTES_MAX;
      while (nl && ((uint8_t)nt[nl] & 0xC0) == 0x80) nl--;
    }
    memcpy(o.notes, nt, nl);
    o.notes[nl] = 0;
    i++;
  }
  Lock l;
  bigFree(g_offer);
  g_offer = list;
  g_offerN = i;
  if (g_req) {
    bool still = false;
    for (size_t k = 0; k < i; k++) still = still || strcmp(list[k].version, g_reqVersion) == 0;
    if (!still) g_req = false;
  }
  bigFree(g_mOffer);
  g_mOffer = mlist;
  g_mOfferN = mn;
  if (g_mreq) {   // a mode's request for an image ZIGMon no longer offers: forgotten
    bool still = false;
    for (size_t k = 0; k < mn; k++) still = still || (!strcmp(mlist[k].mode, g_mreqMode) && !strcmp(mlist[k].variant, g_mreqVariant));
    if (!still) g_mreq = false;
  }
  if (kept) *kept = i;
  if (keptImages) *keptImages = mn;
  return 0;
}

// (1.3.2) the page asks ZIGMon for a radio mode's image it offers (typed confirm as every switch): an event ZIGMon reads
// ("radio_mode_request"); ZIGMon sends it (begin {mode, variant}, its SHA-256 checked here as always) if it allows install
// requests from gateways
int requestMode(const char* mode, const char* variant, const char* confirm, String& err) {
  char js[220];
  {
    Lock l;
    if (!config::paired()) { err = "not paired with ZIGMon"; return 409; }
    if (g_buf) { err = "not now: ZIGMon is sending an image"; return 409; }
    if (!variant) variant = "";
    int m = efr::modeFromId(mode ? mode : "");
    if (m <= efr::MODE_ZIGMON) { err = "mode: zigbee_ncp, zigbee_router or thread_rcp"; return 400; }
    if (!gh::variantOk(variant)) { err = "variant: a variant's name (64children), or none for the standard build"; return 400; }
    if (strcmp(confirm ? confirm : "", efr::CONFIRM_SWITCH) != 0) {
      err = String("confirm: type ") + efr::CONFIRM_SWITCH + " (this replaces the " + CHIP + "'s firmware)";
      return 400;
    }
    const ModeOffer* hit = nullptr;
    for (size_t k = 0; k < g_mOfferN; k++)
      if (!strcmp(g_mOffer[k].mode, efr::modeInfo(m).id) && !strcmp(g_mOffer[k].variant, variant)) hit = &g_mOffer[k];
    if (!hit) { err = "ZIGMon does not offer that radio mode's image for this board"; return 404; }
    g_mreq = true;
    copyStr(g_mreqMode, sizeof g_mreqMode, hit->mode);
    copyStr(g_mreqVariant, sizeof g_mreqVariant, hit->variant);
    copyStr(g_mreqSha, sizeof g_mreqSha, hit->sha);
    copyStr(g_mreqVersion, sizeof g_mreqVersion, hit->version);
    copyStr(g_mreqLabel, sizeof g_mreqLabel, hit->label);
    g_mreqAt = clockSet() ? nowUnix() : 0;
    g_mreqMono = monoS();
    g_mreqAns = reqans::Answer();
    snprintf(js, sizeof js, "{\"mode\":\"%s\",\"variant\":\"%s\",\"version\":\"%s\",\"sha256\":\"%s\",\"at\":%lu,\"by\":\"web\"}",
             g_mreqMode, g_mreqVariant, g_mreqVersion, g_mreqSha, (unsigned long)g_mreqAt);
    LOGI(TAG, "%s %s%s%s from ZIGMon requested from the web UI: waiting for ZIGMon", hit->product, hit->version, *variant ? " " : "", variant);
  }
  events::emitGateway("radio_mode_request", js);
  return 0;
}

int request(const char* version, String& err) {
  char js[96];
  {
    Lock l;
    if (!config::paired()) { err = "not paired with ZIGMon"; return 409; }
    if (g_buf) { err = "not now: ZIGMon is sending an image"; return 409; }
    const Offer* hit = nullptr;
    for (size_t k = 0; k < g_offerN; k++)
      if (strcmp(g_offer[k].version, version ? version : "") == 0 && board::sameBoard(g_offer[k].board, GW_BOARD_KEY)) hit = &g_offer[k];
    if (!hit) { err = "ZIGMon does not offer that radio firmware for this board"; return 404; }
    g_req = true;
    copyStr(g_reqVersion, sizeof g_reqVersion, hit->version);
    g_reqAt = clockSet() ? nowUnix() : 0;
    g_reqMono = monoS();
    g_reqAns = reqans::Answer();
    snprintf(js, sizeof js, "{\"version\":\"%s\",\"at\":%lu,\"by\":\"web\"}", g_reqVersion, (unsigned long)g_reqAt);
    LOGI(TAG, "install of ZIGMon radio %s requested from the web UI: waiting for ZIGMon", g_reqVersion);
  }
  events::emitGateway("radio_fw_request", js);
  return 0;
}

// (1.3.3) Ask again: the request standing (its typed confirm given when it was made) asked once more, as a new one ZIGMon
// tells from the last (a later "at"); ZIGMon's answer to the last one forgotten.
int askAgain(bool mode, String& err) {
  char js[220];
  const char* what = mode ? "radio_mode_request" : "radio_fw_request";
  {
    Lock l;
    if (!config::paired()) { err = "not paired with ZIGMon"; return 409; }
    if (mode ? !g_mreq : !g_req) { err = "nothing is asked of ZIGMon now"; return 409; }
    if (g_buf) { err = "not now: ZIGMon is sending an image"; return 409; }
    uint32_t& at = mode ? g_mreqAt : g_reqAt;
    uint32_t now = clockSet() ? nowUnix() : 0;
    at = now > at ? now : at + 1;
    (mode ? g_mreqMono : g_reqMono) = monoS();
    (mode ? g_mreqAns : g_reqAns) = reqans::Answer();
    if (mode)
      snprintf(js, sizeof js, "{\"mode\":\"%s\",\"variant\":\"%s\",\"version\":\"%s\",\"sha256\":\"%s\",\"at\":%lu,\"by\":\"web\"}",
               g_mreqMode, g_mreqVariant, g_mreqVersion, g_mreqSha, (unsigned long)at);
    else
      snprintf(js, sizeof js, "{\"version\":\"%s\",\"at\":%lu,\"by\":\"web\"}", g_reqVersion, (unsigned long)at);
    LOGI(TAG, "a request asked of ZIGMon again from the web UI");
  }
  events::emitGateway(what, js);
  return 0;
}

// (1.3.3) A request cancelled (or dismissed) on the page: ZIGMon is told by an event without a request, so it reads
// GET /radio-firmware and lets go of one it keeps for an administrator (an older ZIGMon just reads it).
void cancel(bool alsoVersion) {
  bool had = false;
  {
    Lock l;
    had = g_mreq || (alsoVersion && g_req);
    g_mreq = false;
    if (alsoVersion) g_req = false;
  }
  if (had) events::emitGateway("radio_fw_request", "{}");
}

// (1.3.3) ZIGMon's answers in its offer: kept only for the request each names (core_reqanswer.h). Under the lock.
void takeAnswers(JsonObjectConst in) {
  char what[48];
  if (g_req) {
    reqans::whatOf(what, sizeof what, g_reqVersion);
    if (reqans::fromJson(&g_reqAns, in["request_answer"].as<JsonObjectConst>(), g_reqAt, what))
      LOGI(TAG, "ZIGMon answers the install request of %s: %s%s%s", g_reqVersion, reqans::stateName(g_reqAns.state),
           g_reqAns.code[0] ? " - " : "", g_reqAns.code);
  }
  if (g_mreq) {
    reqans::whatOf(what, sizeof what, g_mreqMode, g_mreqVariant);
    if (reqans::fromJson(&g_mreqAns, in["mode_request_answer"].as<JsonObjectConst>(), g_mreqAt, what))
      LOGI(TAG, "ZIGMon answers the request of %s %s: %s%s%s", g_mreqMode, g_mreqVersion, reqans::stateName(g_mreqAns.state),
           g_mreqAns.code[0] ? " - " : "", g_mreqAns.code);
  }
}

}  // namespace

void loop() {
  Lock l;
  uint32_t now = monoS();
  if (g_buf && now - g_lastMono > IDLE_S) {
    dropUpload();
    said(false, "the upload from ZIGMon stopped: abandoned");
    LOGW(TAG, "the radio image from ZIGMon stopped coming: abandoned");
  }
  // (1.3.3) one ZIGMon keeps for an administrator's "Send now" waits up to 24 h (reqans::KEEP_PENDING_S)
  if (g_req && now - g_reqMono > reqans::keepFor(g_reqAns, REQUEST_S)) g_req = false;
  if (g_mreq && now - g_mreqMono > reqans::keepFor(g_mreqAns, REQUEST_S)) g_mreq = false;
}

bool available() { return hwAvailable(); }

void status(JsonObject o, bool withGithub) {
#if GW_RADIO_TI
  // (1.10.0) the CC2652P: what runs (ZIGMon radio's version once it answers), ZIGMon radio built into this firmware (its
  // pages: ti_zigmon_fw.h), an install going on and its outcome (the tiradio part's)
  tiradio::Status s = tiradio::status();
  o["available"] = hwAvailable();
  o["module_on"] = hwOn();
  o["target"] = TARGET;
  o["board"] = GW_BOARD_KEY;
  JsonObject run = o["running"].to<JsonObject>();
  char v[12];
  hwRunning(v, sizeof v);
  run["firmware"] = v[0] ? "zigmon" : s.haveZnp ? "zstack" : s.haveRcp ? "openthread_rcp" : s.image[0] ? "known" : "unknown";
  run["label"] = v[0] ? "ZIGMon radio" : s.image[0] ? s.image : s.haveZnp ? s.znpText : s.haveRcp ? s.rcpText : "";
  if (v[0]) run["version"] = v;
  else run["version"] = nullptr;
  JsonObject b = o["builtin"].to<JsonObject>();
  b["version"] = TI_ZIGMON_FW_VERSION;
  b["size"] = TI_ZIGMON_FW_SIZE;
  b["sha256"] = TI_ZIGMON_FW_SHA256;
  o["kept"] = nullptr;
  o["chunk"] = CHUNK;
  o["max_size"] = MAX_SIZE;
  o["verify_s"] = 6;
  Lock l;
  bool flashing = s.state == tiradio::S_FLASHING;
  o["state"] = g_buf ? "receiving" : flashing ? (!strcmp(s.flashPhase, "checking") || !strcmp(s.flashPhase, "looking") ? "verifying" : "flashing") : "idle";
  o["efr32_state"] = tiradio::stateName(s.state);
  int progress = 0;
  if (g_buf) progress = g_size ? (int)((uint64_t)g_got * 99 / g_size) : 0;
  else if (flashing) progress = s.flashTotal ? (int)((uint64_t)s.flashSent * 100 / s.flashTotal) : 0;
  o["progress"] = progress;
  if (g_buf) {
    JsonObject u = o["update"].to<JsonObject>();
    u["version"] = g_version;
    u["size"] = g_size;
    u["received"] = g_got;
    u["by"] = "zigmon";
    u["downgrade"] = g_downgrade;
  } else if (flashing) {
    JsonObject u = o["update"].to<JsonObject>();
    u["version"] = s.flashLabel;
    u["size"] = s.flashTotal;
    u["sent"] = s.flashSent;
    u["by"] = s.flashSource;
    u["phase"] = s.flashPhase;
  } else {
    o["update"] = nullptr;
  }
  if (s.flashResult[0] || g_lastMsg[0]) {
    JsonObject la = o["last"].to<JsonObject>();
    bool mine = g_lastMsg[0] && (g_lastAt > s.flashAt || !s.flashResult[0]);
    la["ok"] = mine ? g_lastOk : s.flashOk;
    la["msg"] = mine ? g_lastMsg : s.flashResult;
    la["at"] = mine ? g_lastAt : s.flashAt;
    la["restored"] = false;
    la["by"] = mine ? "zigmon" : s.flashSource;
    la["version"] = mine ? g_version : s.flashLabel;
    la["from"] = "";
  } else {
    o["last"] = nullptr;
  }
  (void)withGithub;   // the CC2652P's GitHub images are its mode's (the page's "mode": github)
#else
  efr32::Status s = efr32::status();
  o["available"] = efr32::available();
  o["module_on"] = efr32::running();
  o["target"] = TARGET;
  o["board"] = GW_BOARD_KEY;
  JsonObject run = o["running"].to<JsonObject>();
  run["firmware"] = efr::firmwareName(s.firmware);
  run["label"] = efr::firmwareLabel(s.firmware);
  char v[12];
  efr32::runningVersion(v, sizeof v);
  if (v[0]) run["version"] = v;
  else run["version"] = nullptr;
  JsonObject b = o["builtin"].to<JsonObject>();
  b["version"] = EFR32_FW_VERSION;
  b["size"] = EFR32_FW_SIZE;
  b["sha256"] = EFR32_FW_SHA256;
  if (s.keptVersion[0]) {
    JsonObject k = o["kept"].to<JsonObject>();
    k["version"] = s.keptVersion;
    k["size"] = s.keptSize;
    k["data_partition"] = s.keptOnData;
  } else {
    o["kept"] = nullptr;
  }
  o["chunk"] = CHUNK;
  o["max_size"] = MAX_SIZE;
  o["verify_s"] = efr::VERIFY_MS / 1000;
  const char* state = "idle";
  Lock l;
  if (g_buf) state = "receiving";
  else if (s.state == efr32::S_FLASHING) state = !strcmp(s.flashPhase, "checking") ? "verifying" : !strcmp(s.flashPhase, "restoring") ? "restoring" : "flashing";
  o["state"] = state;
  o["efr32_state"] = efr32::stateName(s.state);
  int progress = 0;
  if (g_buf) progress = g_size ? (int)((uint64_t)g_got * 99 / g_size) : 0;
  else if (s.state == efr32::S_FLASHING) progress = s.flashTotal ? (int)((uint64_t)s.flashSent * 100 / s.flashTotal) : 0;
  o["progress"] = progress;
  if (g_buf) {
    JsonObject u = o["update"].to<JsonObject>();
    u["version"] = g_version;
    u["size"] = g_size;
    u["received"] = g_got;
    u["by"] = "zigmon";
    u["downgrade"] = g_downgrade;
  } else if (s.state == efr32::S_FLASHING) {
    JsonObject u = o["update"].to<JsonObject>();
    u["version"] = s.flashVersion;
    u["size"] = s.flashTotal;
    u["sent"] = s.flashSent;
    u["by"] = s.flashSource;
    u["phase"] = s.flashPhase;
  } else {
    o["update"] = nullptr;
  }
  // the last outcome: the EFR32's install, or a refusal before it (the newer one)
  if (s.flashResult[0] || g_lastMsg[0]) {
    JsonObject la = o["last"].to<JsonObject>();
    bool mine = g_lastMsg[0] && (g_lastAt > s.flashAt || !s.flashResult[0]);
    la["ok"] = mine ? g_lastOk : s.flashOk;
    la["msg"] = mine ? g_lastMsg : s.flashResult;
    la["at"] = mine ? g_lastAt : s.flashAt;
    la["restored"] = !mine && s.flashRestored;
    la["by"] = mine ? "zigmon" : s.flashSource;
    la["version"] = mine ? g_version : s.flashVersion;
    la["from"] = mine ? "" : s.flashFrom;
  } else {
    o["last"] = nullptr;
  }
#endif
  JsonArray of = o["offer"].to<JsonArray>();
  for (size_t k = 0; k < g_offerN; k++) {
    JsonObject e = of.add<JsonObject>();
    e["version"] = g_offer[k].version;
    e["target"] = TARGET;
    if (g_offer[k].board[0]) e["board"] = g_offer[k].board;
    e["size"] = g_offer[k].size;
    e["sha256"] = g_offer[k].sha;
    if (g_offer[k].notes[0]) e["notes"] = g_offer[k].notes;
  }
  if (g_req) {
    JsonObject r = o["request"].to<JsonObject>();
    r["version"] = g_reqVersion;
    r["at"] = g_reqAt;
    r["by"] = "web";
    reqans::toJson(r, g_reqAns, monoS() - g_reqMono);   // (1.3.3) ZIGMon's answer, or how long it has not answered
  } else {
    o["request"] = nullptr;
  }
  // (1.3.2) the radio modes' images ZIGMon offers, and an install of one asked on the page
  JsonArray mo = o["offer_images"].to<JsonArray>();
  for (size_t k = 0; k < g_mOfferN; k++) {
    const ModeOffer& m = g_mOffer[k];
    JsonObject e = mo.add<JsonObject>();
    e["mode"] = m.mode;
    e["variant"] = m.variant;
    if (m.variant[0]) e["variant_label"] = m.label;
    e["product"] = m.product;
    e["version"] = m.version;
    e["target"] = TARGET;
    if (m.board[0]) e["board"] = m.board;
    e["size"] = m.size;
    e["sha256"] = m.sha;
  }
  if (g_mreq) {
    JsonObject r = o["mode_request"].to<JsonObject>();
    r["mode"] = g_mreqMode;
    r["variant"] = g_mreqVariant;
    if (g_mreqVariant[0]) r["variant_label"] = g_mreqLabel;   // (1.3.3) "64 children", not the id
    r["version"] = g_mreqVersion;
    r["sha256"] = g_mreqSha;
    r["at"] = g_mreqAt;
    r["by"] = "web";
    reqans::toJson(r, g_mreqAns, monoS() - g_mreqMono);
  } else {
    o["mode_request"] = nullptr;
  }
#if !GW_RADIO_TI
  if (withGithub) ghupdate::radioStatus(o["github"].to<JsonObject>());
#endif
}

bool zigmonRoute(const char* sub, bool post, JsonObjectConst in, https::Response& r) {
  String err;
  if (!*sub) {
    if (post) return false;
    JsonDocument d(jsonAlloc());
    status(d.to<JsonObject>(), false);
    json(r, d);
    return true;
  }
  if (!post) return false;
  if (!strcmp(sub, "/begin")) {
    bool needDown = false;
    int st = begin(in, err, &needDown);
    JsonDocument d(jsonAlloc());
    if (st) {
      d["ok"] = false;
      d["error"] = err;
      if (needDown) d["downgrade_required"] = true;
      r.status = st;
    } else {
      d["ok"] = true;
      d["chunk"] = CHUNK;
    }
    json(r, d);
  } else if (!strcmp(sub, "/finish")) {
    int st = finish(err);
    if (st) https::error(r, st, err.c_str());
    else r.body = "{\"ok\":true,\"installing\":true}";
  } else if (!strcmp(sub, "/abort")) {
    Lock l;
    if (g_buf) said(false, "abandoned by ZIGMon");
    dropUpload();
    r.body = "{\"ok\":true}";
  } else if (!strcmp(sub, "/offer")) {
    size_t kept = 0, keptImages = 0;
    int st = setOffer(in["versions"].as<JsonArrayConst>(), err, &kept, in["images"].as<JsonArrayConst>(), &keptImages);
    if (st) { https::error(r, st, err.c_str()); return true; }
    {
      Lock l;
      takeAnswers(in);   // (1.3.3) ZIGMon's answers to the requests asked on the page
    }
    JsonDocument d(jsonAlloc());
    d["ok"] = true;
    d["kept"] = kept;
    d["kept_images"] = keptImages;   // (1.3.2)
    json(r, d);
  } else {
    return false;
  }
  return true;
}

void zigmonChunk(uint32_t offset, const uint8_t* data, size_t len, https::Response& r) {
  JsonDocument d(jsonAlloc());
  Lock l;
  int st = 0;
  const char* err = nullptr;
  bool expect = false;
  if (!g_buf) { st = 409; err = "no radio update is in progress"; }
  else if (offset != g_got) { st = 409; err = "wrong offset"; expect = true; }
  else if (len > CHUNK) { st = 413; err = "more than a chunk"; }
  else if (!len) { st = 400; err = "an empty chunk"; }
  else if (g_got + len > g_size) {
    st = 400;
    err = "more than the size announced: abandoned";
    dropUpload();
    said(false, err);
  }
  if (st) {
    d["ok"] = false;
    d["error"] = err;
    if (expect) d["expect"] = g_got;
    r.status = st;
  } else {
    memcpy(g_buf + g_got, data, len);
    g_hash->update(data, len);
    g_got += (uint32_t)len;
    g_lastMono = monoS();
    d["ok"] = true;
    d["received"] = g_got;
  }
  json(r, d);
}

int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) {
  if (!strcmp(nm, "fw")) { status(out, true); return 200; }
  if (!post) { err = "POST"; return 405; }
  int st = 0;
  if (!strcmp(nm, "fw_request")) st = request(in["version"] | "", err);
  else if (!strcmp(nm, "fw_request_cancel")) cancel(true);
  else if (!strcmp(nm, "fw_request_again")) st = askAgain(false, err);   // (1.3.3)
  // (1.3.2) a radio mode's image from ZIGMon: {mode, variant?, confirm}
  else if (!strcmp(nm, "fw_mode_request")) st = requestMode(in["mode"] | "", in["variant"] | "", in["confirm"] | "", err);
  else if (!strcmp(nm, "fw_mode_request_cancel")) cancel(false);
  else if (!strcmp(nm, "fw_mode_request_again")) st = askAgain(true, err);   // (1.3.3)
#if GW_RADIO_TI
  else if (!strcmp(nm, "fw_github_check")) st = ghupdate::startRadioTi(-1, "", "the web UI", err);   // the CC2652P's pins
#else
  else if (!strcmp(nm, "fw_github_check")) st = ghupdate::startRadio(false, false, "the web UI", err);
#endif
  else if (!strcmp(nm, "fw_github_install")) {
    JsonVariantConst dg = in["downgrade"];
    if (!dg.isNull() && !dg.is<bool>()) { err = "downgrade: true or false"; return 400; }
    st = ghupdate::startRadio(true, dg | false, "the web UI", err);
  } else {
    err = "not found";
    return 404;
  }
  if (st) return st;
  status(out, true);
  return 200;
}

}  // namespace radiofw
}  // namespace gw

#endif  // GW_RADIO_FW
