// ZIGMon ESP32 Gateway - the audio module (firmware 1.12.0, PROTOCOL.md 24).
//
// The gateway as a sound output for ZIGMon (doorbells, sirens, notifications, music) and as a sound input (what a TV
// sends to it over Bluetooth, an I2S microphone), recordings and live listening stored on ZIGMon only.
//
//   ESP32-WROOM-32 (GW_WITH_BT_CLASSIC): Bluetooth Classic through ESP-IDF's Bluedroid - role "speaker": an A2DP source
//     that plays to a paired Bluetooth speaker (AVRCP absolute volume when the speaker has it, else a software gain);
//     role "headphones": an A2DP sink a TV or a phone pairs with ("<gateway name> Audio"), its sound captured. One role at
//     a time. Scan, pair and forget from the gateway's own page.
//   ESP32-S3 / ESP32-C5: I2S - an amplifier (MAX98357A: BCLK, LRCLK, DIN, optional SD) and a MEMS microphone (INMP441:
//     SCK, WS, SD), their pins settings (nothing by default: the module does nothing until they are set).
//
// Streams (audio_logic.h): play = an HTTP(S) GET of PCM s16le mono 22 050 Hz from ZIGMon (its TLS certificate pinned
// when ZIGMon gives its SHA-256, the request signed with the device key); capture = chunked POSTs of s16le mono 16 kHz
// to ZIGMon, signed the same way. Priorities, the queue and ducking: audio::Player.
//
// Threading: the Module methods run with the gateway lock. The player, the status and the scan list are guarded by
// g_mx (taken after the gateway lock, never the other way round, and never across I/O). The play task and the capture
// task do the network; Bluedroid's callbacks run on its own tasks and only touch g_mx-guarded state briefly; the A2DP
// data callbacks touch only the lock-free rings below. Entities are emitted from loop() (flags set by the others).
// NVS (namespace m_audio): "cfg" the settings, "pn" the names of the paired devices.
//
// (1.3.0) The M5Stack Core2's microSD card (core_sdcard.h, mounted while this module runs): sounds and recordings in
// /sounds and /rec - listed, played through the player as any sound ("sd:/sounds/x.wav": WAV, PCM 8/16 bit, mono or
// stereo, 8-48 kHz; MP3 with the core's Helix decoder), deleted, renamed, downloaded, uploaded from the page; the
// recordings to ZIGMon, to the card (WAV 16 kHz mono 16 bit) or both ("record_to"); the card formatted (FAT32).
#include "mod_audio.h"

#include "gw_config.h"

#if GW_WITH_AUDIO

#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "audio_logic.h"
#include "core_signal.h"
#include "core_board.h"
#include "core_config.h"
#include "core_crypto.h"
#include "core_events.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_net.h"
#include "core_pins.h"
#include "core_sys.h"
#include "core_util.h"
#include "irrf_common.h"

#if defined(ESP_PLATFORM) || GW_IS_PICO
#  include "esp_heap_caps.h"
#endif

#if GW_WITH_BT_CLASSIC
#  include "esp32-hal-bt.h"
#  include "esp_a2dp_api.h"
#  include "esp_a2dp_legacy_api.h"
#  include "esp_avrc_api.h"
#  include "esp_bt.h"
#  include "esp_bt_main.h"
#  include "esp_gap_bt_api.h"
#  include "nvs.h"
#endif
// (1.14.0) I2S out: the amplifier of an ESP32-S3 / C5, or the M5Stack Core2's built-in speaker beside Bluetooth
#define GW_AUDIO_I2S_OUT (!GW_WITH_BT_CLASSIC || GW_IS_CORE2)
#if GW_AUDIO_I2S_OUT
#  include "driver/i2s_std.h"
#  include "soc/soc_caps.h"
#endif
#if GW_IS_CORE2
#  include "core2_logic.h"
#  include "core_core2.h"
#  include "driver/i2s_pdm.h"
#endif
#include "core_sdcard.h"
#include "sd_logic.h"
#if GW_WITH_SDCARD
#  include <dirent.h>
#  include <sys/stat.h>
#  include "backup_logic.h"
#  include "core_download.h"
#  include "mp3dec.h"
#endif
// (Pi) the Linux build: the I2S calls go to ALSA devices (the headphone DAC, a Bluetooth speaker through bluez-alsa),
// the speaker is paired and connected through BlueZ (esp32/linux/include/linux_audio.h)
#if GW_IS_LINUX
#  include <thread>
#  include "linux_audio.h"
#endif

namespace gw {
namespace {

using namespace audio;
using irrf::attrOut;
using irrf::entityOut;
using irrf::fieldOut;
using irrf::jsonBool;
using irrf::jsonLong;
using irrf::optionOut;

const char* const MOD = "audio";
const uint32_t TASK_STACK = 10240;         // TLS (mbedTLS's handshake) runs on it
const size_t RING_PLAY = 8192;             // samples at 22 050 Hz: 370 ms between the stream and the A2DP source
const size_t RING_CAP = 8192;              // samples at 16 kHz: 512 ms between the source and the uploads
const size_t SCAN_MAX = 24;   // (1.4.0) 12 filled up with phones and laptops first
const size_t NAMES_MAX = 6;
const uint32_t NAME_WAIT_MS = 6000;       // (1.4.0) a name read after the scan: given up on after this
const uint32_t CONNECT_WAIT_MS = 15000;    // a play waits this long for the speaker
const uint32_t IDLE_SUSPEND_MS = 8000;     // the A2DP stream is suspended after this long without sound
const uint32_t RECONNECT_MIN_S = 20, RECONNECT_MAX_S = 120;
const uint32_t MONITOR_MAX_S = 30;         // the web page's capture test
// A TLS session to ZIGMon costs ~37 KB of internal RAM (mbedTLS's 16 KB in and out buffers): on a board without PSRAM
// (the WROOM-32, Bluetooth Classic up) an https:// stream is refused below this, with the reason (an http:// one works)
const size_t TLS_STREAM_MIN = 60 * 1024;

size_t freeInternal() {
#if defined(ESP_PLATFORM)
  return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#else
  return 1u << 20;
#endif
}
// nullptr when a stream to this URL can be opened now, else why (into buf)
const char* streamProblem(const Url& u, char* buf, size_t cap) {
  if (!u.tls || havePsram() || freeInternal() >= TLS_STREAM_MIN) return nullptr;
  snprintf(buf, cap, "not enough internal RAM for a TLS stream on this board (%u KB free, 60 KB needed): give an http:// URL "
           "(the request is signed)", (unsigned)(freeInternal() / 1024 % 100000));
  return buf;
}

enum State : uint8_t { S_IDLE = 0, S_CONNECTING, S_CONNECTED, S_PLAYING, S_CAPTURING, S_ERROR };
const char* const kStates[] = {"idle", "connecting", "connected", "playing", "capturing", "error"};

enum Ent : uint8_t { E_STATE = 0, E_VOLUME, E_PLAYING, E_CAPTURING, E_LEVEL, E_STOP, N_ENT };
const char* const kEnt[N_ENT] = {"audio.state", "audio.volume", "audio.playing", "audio.capturing", "audio.level",
                                 "audio.stop"};

// ---- a single-producer single-consumer ring of samples (lock-free: the A2DP callbacks touch it) ------------------
struct Ring {
  int16_t* buf = nullptr;
  uint32_t cap = 0;
  volatile uint32_t head = 0, tail = 0;     // head: written, tail: read (both only grow)
  volatile uint32_t dropped = 0;
  bool alloc(size_t n) {
    if (buf) return true;
    buf = (int16_t*)bigAlloc(n * sizeof(int16_t));
    cap = buf ? (uint32_t)n : 0;
    head = 0;
    tail = 0;
    return buf != nullptr;
  }
  void release() {
    int16_t* b = buf;
    buf = nullptr;
    cap = 0;
    head = 0;
    tail = 0;
    bigFree(b);
  }
  uint32_t used() const { return head - tail; }
  uint32_t room() const { return cap - used(); }
  void flush() { tail = head; }
  size_t push(const int16_t* s, size_t n) {   // what fits
    if (!buf) return 0;
    uint32_t r = room();
    if (n > r) n = r;
    for (size_t i = 0; i < n; i++) buf[(head + i) % cap] = s[i];
    head += (uint32_t)n;
    return n;
  }
  size_t pop(int16_t* s, size_t n) {
    if (!buf) return 0;
    uint32_t u = used();
    if (n > u) n = u;
    for (size_t i = 0; i < n; i++) s[i] = buf[(tail + i) % cap];
    tail += (uint32_t)n;
    return n;
  }
};

struct Found {
  uint8_t mac[6];
  char name[33];
  int8_t rssi;
  uint32_t cod;
};

struct Named {
  uint8_t mac[6];
  char name[33];
};

struct Capture {
  char id[ID_LEN];
  char url[URL_LEN];
  char pin[65];
  uint32_t seconds;
  bool live;
  bool upload;          // false: the web page's test - the level only
  uint32_t since;       // Unix s (0 when the clock is not set)
  uint32_t startMs;
  bool card;            // (1.3.0) written to the microSD card too (or only: upload false)
  char cardPath[sdlogic::PATH_LEN];
};

// The module's shared state (g_mx)
SemaphoreHandle_t g_mx = nullptr;
struct Lk {
  Lk() { xSemaphoreTake(g_mx, portMAX_DELAY); }
  ~Lk() { xSemaphoreGive(g_mx); }
};

Ring g_play;                  // 22 050 Hz mono: the play task -> the A2DP source callback
Ring g_cap;                   // 16 kHz mono: the A2DP sink callback / the microphone -> the capture task
volatile uint16_t g_gain = 32767;   // the software gain of the A2DP source (Q15)
volatile bool g_capWanted = false;  // the source feeds g_cap
volatile bool g_capFromMic = false; // (1.14.0) the Core2's built-in microphone feeds it: the Bluetooth sink does not
#if GW_IS_CORE2
// (1.4.0) the page's microphone test: "Record 5 s and play it back" - the samples (16 kHz mono) in PSRAM, then played
// ("mem:") to the output once the microphone let go of the I2S port
constexpr uint32_t LOOP_MAX_S = 10;
int16_t* g_loop = nullptr;
volatile uint32_t g_loopN = 0, g_loopCap = 0;
#endif
Up2 g_up;                     // only the A2DP source callback uses it
Down g_down;                  // only the A2DP sink callback / the mic task uses it
Meter g_meter;                // the level (g_mx)

#if GW_WITH_SDCARD
// ---- (1.3.0) the microSD card: the files, an upload, a download --------------------------------------------------
// What a file plays: its length (ms) - read from its head once, kept by its path, size and time
struct LenEnt {
  char path[sdlogic::PATH_LEN];
  uint32_t size, mtime, ms;
};
constexpr size_t LEN_CACHE = 160;
LenEnt* g_lens = nullptr;     // PSRAM, g_mx
size_t g_nLens = 0;

// The length of a sound on the card in ms (0: not known), and why it does not play (nullptr: it does)
const char* soundInfo(const char* path, uint32_t* ms) {
  *ms = 0;
  FILE* f = sdcard::open(path, "rb");
  if (!f) return "not on the card";
  long len = sdcard::size(path);
  uint8_t head[512];
  size_t n = fread(head, 1, sizeof head, f);
  const char* why = nullptr;
  if (sdlogic::kindOf(path) == sdlogic::K_WAV) {
    sdlogic::WavInfo w;
    why = sdlogic::wavParse(head, n, (uint32_t)len, &w);
    if (!why) *ms = sdlogic::wavMs(w);
  } else {
    uint32_t skip = sdlogic::id3Skip(head, n), kbps = 0, rate = 0;
    uint8_t fh[4] = {0, 0, 0, 0};
    if (skip + 4 <= n) memcpy(fh, head + skip, 4);
    else if (fseek(f, (long)skip, SEEK_SET) == 0) fread(fh, 1, 4, f);
    if (!sdlogic::mp3Frame(fh, &kbps, &rate)) why = "not an MP3 file (no MPEG Layer III frame where it starts)";
    else if (kbps) *ms = (uint32_t)((uint64_t)(len - (long)skip) * 8u / kbps);   // a constant bitrate's estimate
  }
  fclose(f);
  return why;
}
uint32_t cachedMs(const char* path, uint32_t size, uint32_t mtime) {
  {
    Lk l;
    for (size_t i = 0; i < g_nLens; i++)
      if (!strcmp(g_lens[i].path, path) && g_lens[i].size == size && g_lens[i].mtime == mtime) return g_lens[i].ms;
  }
  uint32_t ms = 0;
  soundInfo(path, &ms);
  Lk l;
  if (!g_lens) g_lens = (LenEnt*)bigAlloc(sizeof(LenEnt) * LEN_CACHE);
  if (!g_lens) return ms;
  if (g_nLens == LEN_CACHE) {   // full: the oldest goes
    memmove(&g_lens[0], &g_lens[1], sizeof(LenEnt) * (LEN_CACHE - 1));
    g_nLens--;
  }
  LenEnt& e = g_lens[g_nLens++];
  copyStr(e.path, sizeof e.path, path);
  e.size = size;
  e.mtime = mtime;
  e.ms = ms;
  return ms;
}

// The files of /sounds and /rec: [{"path","name","dir","size","ms","mtime","kind"}], the newest first within each
size_t listFiles(JsonArray a, size_t most) {
  sdcard::Hold h;
  if (!h.ok()) return 0;
  size_t n = 0;
  for (sdlogic::Dir d : {sdlogic::D_SOUNDS, sdlogic::D_REC}) {
    char dir[24];
    sdcard::full(sdlogic::dirPath(d), dir, sizeof dir);
    DIR* dp = opendir(dir);
    if (!dp) continue;
    while (struct dirent* e = readdir(dp)) {
      if (n >= most) break;
      if (!sdlogic::validName(e->d_name)) continue;
      char path[sdlogic::PATH_LEN], fullp[sdlogic::PATH_LEN + 8];
      snprintf(path, sizeof path, "%s/%.63s", sdlogic::dirPath(d), e->d_name);
      sdcard::full(path, fullp, sizeof fullp);
      struct stat st;
      if (stat(fullp, &st) != 0 || !S_ISREG(st.st_mode)) continue;
      JsonObject o = a.add<JsonObject>();
      o["path"] = String(path);
      o["name"] = String(e->d_name);
      o["dir"] = d == sdlogic::D_REC ? "rec" : "sounds";
      o["size"] = (uint32_t)st.st_size;
      o["mtime"] = (uint32_t)st.st_mtime;
      o["kind"] = sdlogic::kindOf(e->d_name) == sdlogic::K_MP3 ? "mp3" : "wav";
      o["ms"] = cachedMs(path, (uint32_t)st.st_size, (uint32_t)st.st_mtime);
      n++;
    }
    closedir(dp);
  }
  return n;
}

// One upload at a time from the page: chunks in order, gathered in PSRAM and written 32 KB at a time to
// /sounds/upload.tmp, renamed to its name at the end. Given up when no chunk came for 60 s.
struct Upload {
  sdcard::Hold* hold = nullptr;
  FILE* f = nullptr;
  char name[sdlogic::NAME_LEN];
  uint32_t total = 0, got = 0, at = 0;
  uint8_t* buf = nullptr;
  size_t used = 0;
};
constexpr size_t UP_BUF = 32768;
constexpr char UP_TMP[] = "/sounds/upload.tmp";
Upload g_up2;                 // the web page's task only (the gateway lock round every call)
bool upFlush() {
  if (!g_up2.used) return true;
  bool ok = fwrite(g_up2.buf, 1, g_up2.used, g_up2.f) == g_up2.used;
  g_up2.used = 0;
  if (!ok) sdcard::ioFailed();
  return ok;
}
void upEnd(bool keep, String* err) {
  bool ok = keep;
  if (g_up2.f) {
    ok = upFlush() && ok;
    ok = fclose(g_up2.f) == 0 && ok;
  }
  g_up2.f = nullptr;
  if (keep && ok) {
    char to[sdlogic::PATH_LEN];
    snprintf(to, sizeof to, "/sounds/%s", g_up2.name);
    if (!sdcard::rename(UP_TMP, to)) { ok = false; if (err) *err = "the card refused the new name"; }
  } else if (keep && err) {
    *err = "the card stopped writing (full, or taken out?)";
  }
  if (!ok || !keep) sdcard::remove(UP_TMP);
  if (g_up2.buf) bigFree(g_up2.buf);
  g_up2.buf = nullptr;
  delete g_up2.hold;
  g_up2.hold = nullptr;
  g_up2.used = 0;
  sdcard::changed();
}

// The download of one card file (core_download.h's source "sdfile"): the file picked by the call sd_pick
char g_dlPick[sdlogic::PATH_LEN] = "";
sdcard::Hold* g_dlHold = nullptr;
FILE* g_dlF = nullptr;
bool dlOpen(char* name, size_t cap, uint32_t* len, String& err) {
  if (!g_dlPick[0]) { err = "no file picked"; return false; }
  if (g_dlF) { err = "a download from the card runs"; return false; }
  g_dlHold = new sdcard::Hold();
  long n = g_dlHold->ok() ? sdcard::size(g_dlPick) : -1;
  g_dlF = n >= 0 ? sdcard::open(g_dlPick, "rb") : nullptr;
  if (!g_dlF) {
    delete g_dlHold;
    g_dlHold = nullptr;
    err = "the file is not on the card";
    return false;
  }
  const char* slash = strrchr(g_dlPick, '/');
  copyStr(name, cap, slash ? slash + 1 : g_dlPick);
  *len = (uint32_t)n;
  return true;
}
size_t dlRead(uint32_t off, uint8_t* buf, size_t n) {
  if (!g_dlF || fseek(g_dlF, (long)off, SEEK_SET) != 0) return 0;
  return fread(buf, 1, n, g_dlF);
}
void dlClose() {
  if (g_dlF) fclose(g_dlF);
  g_dlF = nullptr;
  delete g_dlHold;
  g_dlHold = nullptr;
  g_dlPick[0] = 0;
}
const download::Source kSdSource = {"sdfile", false, "application/octet-stream", dlOpen, dlRead, dlClose};
#endif

// ---- the gateway's calls back to ZIGMon -------------------------------------------------------------------------
class Link {
 public:
  ~Link() { close(); }
  // Opens the connection; pin: the SHA-256 (hex) of ZIGMon's certificate, or "" (then not checked: the request is
  // signed, and ZIGMon checks the signature and its one-use token).
  bool open(const Url& u, const char* pin, char* err, size_t cap) {
    close();
    u_ = u;
    if (u.tls) {
      tls_ = new WiFiClientSecure();
      if (!tls_) { snprintf(err, cap, "no memory for TLS"); return false; }
      tls_->setInsecure();
      tls_->setHandshakeTimeout(10);
      c_ = tls_;
    } else {
      plain_ = new WiFiClient();
      if (!plain_) { snprintf(err, cap, "no memory"); return false; }
      c_ = plain_;
    }
    if (!c_->connect(u.host, u.port, 8000)) {
      snprintf(err, cap, "could not connect to %s:%u", u.host, (unsigned)u.port);
      close();
      return false;
    }
    if (u.tls && pin && pin[0] && !tls_->verify(pin, nullptr)) {
      snprintf(err, cap, "ZIGMon's certificate is not the pinned one");
      close();
      return false;
    }
    return true;
  }
  void close() {
    if (c_) c_->stop();
    delete tls_;
    delete plain_;
    tls_ = nullptr;
    plain_ = nullptr;
    c_ = nullptr;
  }
  bool connected() { return c_ && c_->connected(); }
  bool write(const void* p, size_t n) {
    const uint8_t* b = (const uint8_t*)p;
    uint32_t t0 = millis();
    while (n) {
      if (!c_ || !c_->connected()) return false;
      size_t w = c_->write(b, n);
      if (w) { b += w; n -= w; t0 = millis(); }
      else if (millis() - t0 > 10000) return false;
      else delay(5);
    }
    return true;
  }
  // Reads until the head is complete (or timeout): the head and any body bytes after it stay in buf.
  bool readHead(char* buf, size_t cap, size_t* got, int* status, long* clen, bool* chunked, size_t* bodyAt,
                uint32_t timeoutMs) {
    *got = 0;
    uint32_t t0 = millis();
    while (millis() - t0 < timeoutMs && *got + 1 < cap) {
      int a = c_ ? c_->available() : 0;
      if (a > 0) {
        int r = c_->read((uint8_t*)buf + *got, cap - 1 - *got);
        if (r > 0) {
          *got += (size_t)r;
          buf[*got] = 0;
          if (parseHead(buf, *got, status, clen, chunked, bodyAt)) return true;
        }
      } else if (!c_ || !c_->connected()) {
        return false;
      } else {
        delay(5);
      }
    }
    return false;
  }
  // Up to n bytes: >0 read, 0 the end (closed), -1 timeout
  int read(uint8_t* p, size_t n, uint32_t timeoutMs) {
    uint32_t t0 = millis();
    for (;;) {
      int a = c_ ? c_->available() : 0;
      if (a > 0) {
        int r = c_->read(p, n);
        if (r > 0) return r;
      } else if (!c_ || !c_->connected()) {
        return 0;
      }
      if (millis() - t0 > timeoutMs) return -1;
      delay(3);
    }
  }
  const Url& url() const { return u_; }

 private:
  Url u_;
  WiFiClientSecure* tls_ = nullptr;
  WiFiClient* plain_ = nullptr;
  WiFiClient* c_ = nullptr;
};

// "name: value" at p, case-insensitively (not strncasecmp: libc's sits in IRAM on a classic ESP32)
bool headerIs(const char* p, const char* want) {
  for (; *want; p++, want++) {
    char c = *p;
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if (c != *want) return false;
  }
  return true;
}

// The signed headers of one call (PROTOCOL.md 24.5).
void signedHeaders(const uint8_t key[32], const char* method, const char* path, const char* audioId, const char* seq,
                   bool end, const void* body, size_t len, char* out, size_t cap) {
  char ts[16], nonce[33], sig[65];
  snprintf(ts, sizeof ts, "%lu", (unsigned long)(clockSet() ? nowUnix() : 0));
  crypto::randomHex(nonce, 16);
  sign(key, gatewayId(), ts, nonce, method, path, audioId, seq, end, body, len, sig);
  snprintf(out, cap, "X-Gw-Id: %s\r\nX-Gw-Ts: %s\r\nX-Gw-Nonce: %s\r\nX-Gw-Sig: %s\r\nX-Zigmon-Audio-Id: %s\r\n",
           gatewayId(), ts, nonce, sig, audioId);
}

bool keyCopy(uint8_t key[32]) {
  Guard g;
  if (!config::paired()) return false;
  memcpy(key, config::deviceKey(), 32);
  return true;
}

// ---- the module -----------------------------------------------------------------------------------------------------
class Audio;
Audio* g_self = nullptr;

class Audio : public Module {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Audio"; }
  const char* version() const override { return "1.4.0"; }
  const char* icon() const override { return "speaker"; }
  const char* description() const override {
#if GW_IS_LINUX
    return "Audio on the Raspberry Pi: ZIGMon's sounds, sirens and music on a paired Bluetooth speaker or the headphone "
           "DAC (a HAT), recordings from a Bluetooth headset or a USB microphone";
#elif GW_IS_PICO
    return "Bluetooth audio: plays ZIGMon's sounds, sirens and music on a paired Bluetooth speaker (A2DP)";
#elif GW_WITH_BT_CLASSIC
    return "Bluetooth audio: plays ZIGMon's sounds, sirens and music on a paired speaker, or takes a TV's sound for "
           "recordings and live listening";
#else
    return "I2S audio: an amplifier (MAX98357A) plays ZIGMon's sounds and sirens, a MEMS microphone (INMP441) records "
           "and measures the noise";
#endif
  }

  void begin() override {
    g_self = this;
    if (!g_mx) g_mx = xSemaphoreCreateMutex();
    set_ = defaults();
    caps_ = capsFor(GW_WITH_BT_CLASSIC != 0);
#if GW_IS_PICO
    caps_.a2dpSink = false;   // (Pico) BTstack's A2DP source only: a speaker, not a TV's headphones
#endif
#if GW_IS_CORE2
    caps_.i2sOut = true;   // (1.16.0) before load(): its saved settings (with the speaker's pins) passed no check before
#endif
    load();
#if GW_IS_CORE2
    // (1.14.0) the M5Stack Core2's built-in speaker (an NS4168 on BCLK 12, LRCK 0, DATA 2) beside Bluetooth
    caps_.i2sOut = true;
    set_.i2sBclk = 12;
    set_.i2sLrclk = 0;
    set_.i2sDout = 2;
    set_.ampSd = -1;
    {
      Preferences p;
      if (p.begin("m_audio", true)) {
        builtin_ = p.getBool("c2out", true);
        micBuiltin_ = p.getBool("c2in", true);
#if GW_WITH_SDCARD
        recTo_ = p.getUChar("recto", sdlogic::RT_ZIGMON);
        if (recTo_ > sdlogic::RT_BOTH) recTo_ = sdlogic::RT_ZIGMON;
#endif
        p.end();
      }
    }
#endif
#if GW_IS_LINUX
    // ALSA devices stand for the pins: "set" so the I2S paths run; the settings name the devices instead
    caps_.i2sOut = caps_.i2sIn = true;
    // (distinct numbers, as the I2S settings' checks want; no GPIO is touched: pins are not claimed on Linux)
    set_.i2sBclk = 40; set_.i2sLrclk = 41; set_.i2sDout = 42; set_.micSck = 43; set_.micWs = 44; set_.micSd = 45;
    set_.ampSd = -1;
    {
      Preferences p;
      if (p.begin("m_audio", true)) {
        lxOut_ = p.getUChar("lxout", LX_BT);
        lxIn_ = p.getUChar("lxin", LX_IN_BT);
        p.end();
      }
      if (lxOut_ > LX_BOTH) lxOut_ = LX_BT;
      if (lxIn_ > LX_IN_DEVICE) lxIn_ = LX_IN_BT;
    }
#endif
    pl_.clear();
#if GW_WITH_SDCARD
    download::addSource(&kSdSource);   // (1.3.0) a file from the card, downloaded from the page
    sdcard::setInUse(cardInUseThunk);  // (1.4.0) the System page's file manager leaves what plays or records alone
#endif
    LOGI(MOD, "%s; role %s, volume %u%%", GW_IS_LINUX ? "ALSA + BlueZ" : caps_.btClassic ? "Bluetooth Classic" : "I2S", roleName(set_.role),
         (unsigned)set_.volume);
#if GW_WITH_BT_CLASSIC
    {   // (1.3.0) the safety net: Bluetooth found starting at the last boot (the gateway died then) stays off
      uint8_t stored = btTryGet(), now = BTTRY_IDLE;
      bool died = false;
      bool may = btTryBoot(stored, &now, &died);
      if (now != stored) btTrySet(now);
      btBlocked_ = !may;
      if (died) LOGW(MOD, "Bluetooth Classic stopped the gateway last time (out of internal RAM): it stays off until you "
                          "choose it again");
    }
#endif
  }

  bool fitsToStart(char* why, size_t cap) override {
#if GW_WITH_BT_CLASSIC
    size_t freeInt = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    // (1.3.0) with PSRAM (the Core2) Bluetooth starts later and only when wanted (btMaybeStart checks its room)
    if (!havePsram() && freeInt < 90 * 1024) {
      snprintf(why, cap, "not enough internal RAM for Bluetooth Classic: %u KB free, it takes about 70 KB and 20 KB "
               "must stay free", (unsigned)(freeInt / 1024));
      return false;
    }
#endif
    return true;
  }

  bool start() override {
#if GW_WITH_BT_CLASSIC
    // (1.15.9) not here at the start: in loop(), once the network and HTTPS run and only when the settings need it
    btWant_ = btNeeded(set_.role, GW_IS_CORE2 != 0, builtin_, micBuiltin_);
    btTried_ = false;
    // Bluedroid's memory was handed back at boot (btClassicInUse() below read the switch as off, or the settings
    // wanted no Bluetooth): a restart brings it
    if (btWant_ && btMemReleased(BT_MODE_CLASSIC_BT)) return false;
#endif
#if !GW_IS_LINUX
    claimPins();
#endif
#if GW_WITH_SDCARD
    sdcard::want(sdcard::U_AUDIO, true);   // (1.3.0) the card: sounds, recordings
#endif
    started_ = true;
    emitAll_ = true;
    return true;
  }
  bool stop() override { return false; }   // Bluedroid and the I2S drivers are let go by the restart that follows

  void loop() override;

  // ---- entities ------------------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    JsonObject s = entityOut(out, kEnt[E_STATE], MOD, "sensor", "Audio state");
    JsonArray so = s["options"].to<JsonArray>();
    for (const char* x : kStates) so.add(x);
    JsonArray sa = s["attrs"].to<JsonArray>();
    attrOut(sa, "role", "Role", "string", nullptr);
    attrOut(sa, "peer", "Connected to", "string", nullptr);
    attrOut(sa, "error", "Last error", "string", nullptr);
    s["actions"].to<JsonArray>();
    JsonObject v = entityOut(out, kEnt[E_VOLUME], MOD, "number", "Audio volume");
    v["unit"] = "%"; v["min"] = 0; v["max"] = 100; v["step"] = 1;
    v["actions"].to<JsonArray>().add("set");
    JsonObject p = entityOut(out, kEnt[E_PLAYING], MOD, "binary_sensor", "Audio playing");
    JsonArray pa = p["attrs"].to<JsonArray>();
    attrOut(pa, "id", "Sound", "string", nullptr);
    attrOut(pa, "title", "Title", "string", nullptr);
    attrOut(pa, "priority", "Priority", "number", nullptr);
    attrOut(pa, "queue", "Waiting", "number", nullptr);
    p["actions"].to<JsonArray>();
    JsonObject c = entityOut(out, kEnt[E_CAPTURING], MOD, "binary_sensor", "Audio capturing");
    JsonArray ca = c["attrs"].to<JsonArray>();
    attrOut(ca, "id", "Recording", "string", nullptr);
    attrOut(ca, "live", "Live", "bool", nullptr);
    attrOut(ca, "since", "Since", "number", nullptr);
    c["actions"].to<JsonArray>();
    JsonObject l = entityOut(out, kEnt[E_LEVEL], MOD, "sensor", "Sound level");
    l["unit"] = "dBFS";
    l["actions"].to<JsonArray>();
    JsonObject b = entityOut(out, kEnt[E_STOP], MOD, "button", "Stop audio");
    b["actions"].to<JsonArray>().add("press");
  }

  void state(JsonObject out) override {
    for (int i = 0; i < N_ENT; i++) entState(i, out[kEnt[i]].to<JsonObject>());
  }
  bool stateOf(const char* eid, JsonObject out) override {
    for (int i = 0; i < N_ENT; i++)
      if (!strcmp(eid, kEnt[i])) {
        entState(i, out);
        return true;
      }
    return false;
  }
  CommandResult command(const char* eid, const char* action, JsonObjectConst args) override {
    if (!strcmp(eid, kEnt[E_VOLUME])) {
      if (strcmp(action, "set")) return CommandResult::fail(400, "unknown action (set)");
      long v;
      if (!jsonLong(args["value"], &v) || v < 0 || v > 100) return CommandResult::fail(400, "value: 0 to 100");
      setVolume((uint8_t)v, true);
      return CommandResult::accepted(String("audio-vol-") + (unsigned)(++jobN_));
    }
    if (!strcmp(eid, kEnt[E_STOP])) {
      if (strcmp(action, "press")) return CommandResult::fail(400, "unknown action (press)");
      stopAll();
      return CommandResult::accepted(String("audio-stop-") + (unsigned)(++jobN_));
    }
    return CommandResult::fail(404, "unknown entity");
  }

  void overview(JsonObject out) override {
    char t[96];
    Lk l;
    State st = stateNow();
    if (st == S_ERROR) {
      copyStr(t, sizeof t, err_[0] ? err_ : "error");   // (1.4.0) the overview keeps its first 95
      out["level"] = "crit";
    } else if (caps_.btClassic) {
      const char* who = peerName_[0] ? peerName_ : set_.role == R_SPEAKER ? "no speaker" : "no TV";
      snprintf(t, sizeof t, "%s: %s, %s", set_.role == R_SPEAKER ? "Speaker" : set_.role == R_HEADPHONES ? "Headphones" : "Off",
               linkUp_ ? who : macSet(set_.btTarget) || set_.role == R_HEADPHONES ? (set_.role == R_SPEAKER ? "not connected" : "waiting for a TV") : "no speaker paired",
               kStates[st]);
      out["level"] = linkUp_ || set_.role == R_HEADPHONES ? "ok" : "warn";
    }
#if GW_IS_LINUX
    else {
      const char* to = lxOut_ == LX_DAC ? "the DAC" : lxOut_ == LX_BOTH ? "the DAC + Bluetooth" : "Bluetooth";
      snprintf(t, sizeof t, "%s, %s%s, %s", set_.role == R_OFF ? "Off" : "Sounds to", to,
               lxOut_ != LX_DAC ? (lxPeerUp_ ? " (connected)" : macSet(set_.btTarget) ? " (not connected)" : " (no speaker paired)") : "",
               kStates[st]);
      out["level"] = lxOut_ == LX_DAC || lxPeerUp_ ? "ok" : "warn";
    }
#else
    else {
      bool o = i2sOutSet(set_), i = i2sInSet(set_);
      snprintf(t, sizeof t, "%s%s%s, %s", o ? "amplifier" : "", o && i ? " + " : "", i ? "microphone" : (o ? "" : "no pins set"),
               kStates[st]);
      out["level"] = (o || i) ? "ok" : "warn";
    }
#endif
    out["text"] = t;
  }

  // ---- settings ---------------------------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    JsonObject r = fieldOut(f, "role", "Role", "select",
                            caps_.btClassic
                                ? "Speaker: the gateway plays to a paired Bluetooth speaker. Headphones: a TV or a phone pairs "
                                  "with the gateway and it captures that sound (recordings, live listening). One at a time."
                                : "Speaker: the amplifier plays. Microphone: the microphone records. Both: both.");
    JsonArray ro = r["options"].to<JsonArray>();
    optionOut(ro, "speaker", caps_.btClassic ? "Speaker (plays to a Bluetooth speaker)" : "Speaker (the amplifier)");
    optionOut(ro, "headphones", caps_.btClassic ? "Headphones (a TV sends its sound here)" : "Microphone");
    if (!caps_.btClassic) optionOut(ro, "both", "Both");
    optionOut(ro, "off", "Off (nothing plays, nothing records)");
    if (caps_.btClassic) {
      JsonObject t = fieldOut(f, "bt_target", "Speaker", "text", "The paired speaker's address: Scan and Pair on this page.");
      t["max_len"] = 17;
      t["web"] = false;
      JsonObject n = fieldOut(f, "bt_name", "Name for TVs", "text",
                              "What a TV or a phone shows when it looks for Bluetooth devices (headphones role). Empty: "
                              "the gateway's name and \"Audio\".");
      n["max_len"] = 32;
      JsonObject pin = fieldOut(f, "bt_pin", "Legacy PIN", "text",
                                "Asked only by old devices without Secure Simple Pairing (most pair with \"just works\").");
      pin["max_len"] = 16;
    }
#if GW_IS_CORE2
    {
      JsonObject o = fieldOut(f, "output", "Sounds to", "select",
                              "The Core2's built-in speaker, or the Bluetooth speaker paired on this page (speaker role).");
      JsonArray oo = o["options"].to<JsonArray>();
      optionOut(oo, "builtin", "The built-in speaker");
      optionOut(oo, "bluetooth", "The Bluetooth speaker");
      JsonObject r2 = fieldOut(f, "record_from", "Record from", "select",
                               "The Core2's built-in microphone (any role but off; the built-in speaker is quiet while it "
                               "records), or the Bluetooth link (headphones role: a TV or a phone sends its sound).");
      JsonArray ro2 = r2["options"].to<JsonArray>();
      optionOut(ro2, "builtin", "The built-in microphone");
      optionOut(ro2, "bluetooth", "The Bluetooth link (headphones role)");
    }
#endif
#if GW_WITH_SDCARD
    {
      JsonObject r3 = fieldOut(f, "record_to", "Recordings to", "select",
                               "Where ZIGMon's recordings go: uploaded to ZIGMon (as before), written to the microSD card "
                               "(WAV, 16 kHz mono, in /rec) or both. Live listening always goes to ZIGMon. Without a card "
                               "they go to ZIGMon. The card must be FAT32 (exFAT is not read: Format it on this page).");
      JsonArray ro3 = r3["options"].to<JsonArray>();
      optionOut(ro3, "zigmon", "ZIGMon");
      optionOut(ro3, "sd", "The microSD card");
      optionOut(ro3, "both", "Both");
    }
#endif
#if GW_IS_LINUX
    {
      JsonObject o = fieldOut(f, "output", "Sounds to", "select",
                              "The Bluetooth speaker paired on this page, the headphone / line-out DAC (a HAT, as the "
                              "Pimoroni Pirate Audio), or both at once.");
      JsonArray oo = o["options"].to<JsonArray>();
      optionOut(oo, "bluetooth", "The Bluetooth speaker");
      optionOut(oo, "dac", "The headphone / line-out DAC");
      optionOut(oo, "both", "Both");
      JsonObject r2 = fieldOut(f, "record_from", "Record from", "select",
                               "A paired Bluetooth headset's microphone (the speaker's sound pauses while it records), or "
                               "the Pi's own sound card (a USB microphone).");
      JsonArray ro2 = r2["options"].to<JsonArray>();
      optionOut(ro2, "bluetooth", "The Bluetooth headset");
      optionOut(ro2, "device", "The sound card (a USB microphone)");
      JsonObject t = fieldOut(f, "bt_target", "Speaker", "text", "The paired speaker's address: Scan and Pair on this page.");
      t["max_len"] = 17;
      t["web"] = false;
    }
#endif
    JsonObject v = fieldOut(f, "volume", "Volume", "number", "0-100. ZIGMon and the page's slider change it.");
    v["min"] = 0; v["max"] = 100; v["unit"] = "%"; v["web"] = false;
    JsonObject mv = fieldOut(f, "max_volume", "Highest volume", "number",
                             "No sound plays louder: also a siren (which plays at this level unless ZIGMon names a volume).");
    mv["min"] = 0; mv["max"] = 100; mv["unit"] = "%";
    fieldOut(f, "ducking", "Pause music for alerts", "bool",
             "Music (priority 0-1) pauses while a doorbell or a siren (priority 2-3) plays, then goes on where it was.");
    if (!caps_.btClassic && !GW_IS_LINUX) {
      pinField(f, "i2s_bclk", "Amplifier BCLK", "MAX98357A BCLK. -1 = none");
      pinField(f, "i2s_lrclk", "Amplifier LRCLK", "MAX98357A LRC (word select)");
      pinField(f, "i2s_dout", "Amplifier DIN", "MAX98357A DIN (the gateway's data out)");
      pinField(f, "amp_sd", "Amplifier SD", "Optional: MAX98357A SD - high while it plays, low (silent, 2 uA) otherwise");
      pinField(f, "mic_sck", "Microphone SCK", "INMP441 SCK. -1 = none");
      pinField(f, "mic_ws", "Microphone WS", "INMP441 WS");
      pinField(f, "mic_sd", "Microphone SD", "INMP441 SD (the gateway's data in); its L/R pin to GND");
    }
    JsonObject rm = fieldOut(f, "record_max_s", "Longest recording", "number", "A recording ZIGMon asks for stops after this.");
    rm["min"] = 1; rm["max"] = 3600; rm["unit"] = "s";
    JsonObject lm = fieldOut(f, "live_max_s", "Longest live listening", "number", "Live listening stops after this.");
    lm["min"] = 1; lm["max"] = 7200; lm["unit"] = "s";
  }

  void settingsGet(JsonObject v) override {
    char m[18];
    v["role"] = roleName(set_.role);
#if GW_IS_CORE2
    v["output"] = builtin_ ? "builtin" : "bluetooth";
    v["record_from"] = core2::recordFromName(micBuiltin_ ? core2::REC_BUILTIN : core2::REC_BLUETOOTH);
    v["mode"] = core2::audioModeOf(roleName(set_.role), builtin_, micBuiltin_);   // (1.4.0)
#endif
#if GW_WITH_SDCARD
    v["record_to"] = sdlogic::recToName((sdlogic::RecTo)recTo_);
#endif
#if GW_IS_LINUX
    v["output"] = lxOut_ == LX_DAC ? "dac" : lxOut_ == LX_BOTH ? "both" : "bluetooth";
    v["record_from"] = lxIn_ == LX_IN_DEVICE ? "device" : "bluetooth";
    macText(set_.btTarget, m);
    v["bt_target"] = macSet(set_.btTarget) ? m : "";
#endif
    if (caps_.btClassic) {
      macText(set_.btTarget, m);
      v["bt_target"] = macSet(set_.btTarget) ? m : "";
      v["bt_name"] = set_.btName;
      v["bt_pin"] = set_.btPin;
    }
    v["volume"] = set_.volume;
    v["max_volume"] = set_.maxVolume;
    v["ducking"] = set_.ducking != 0;
    if (!caps_.btClassic && !GW_IS_LINUX) {
      v["i2s_bclk"] = set_.i2sBclk; v["i2s_lrclk"] = set_.i2sLrclk; v["i2s_dout"] = set_.i2sDout; v["amp_sd"] = set_.ampSd;
      v["mic_sck"] = set_.micSck; v["mic_ws"] = set_.micWs; v["mic_sd"] = set_.micSd;
    }
    v["record_max_s"] = set_.recordMaxS;
    v["live_max_s"] = set_.liveMaxS;
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
#if GW_IS_CORE2
    if (!in["mode"].isNull()) {   // (1.4.0) the page's one choice: the role, the output and the recording's source
      core2::AudioMode m;
      if (!core2::audioModeSettings(in["mode"] | "", &m)) { err = "mode: builtin, bluetooth, tv or off"; return false; }
      JsonDocument d(jsonAlloc());
      for (JsonPairConst kv : in)
        if (strcmp(kv.key().c_str(), "mode")) d[kv.key().c_str()] = kv.value();
      d["role"] = m.role;
      d["output"] = m.output;
      d["record_from"] = m.recordFrom;
      return settingsSet(d.as<JsonObjectConst>(), err);
    }
    if (!in["output"].isNull()) {
      const char* o = in["output"] | "";
      if (strcmp(o, "builtin") && strcmp(o, "bluetooth")) { err = "output: builtin or bluetooth"; return false; }
      bool bi = !strcmp(o, "builtin");
      Preferences p;
      if (p.begin("m_audio", false)) {
        p.putBool("c2out", bi);
        p.end();
      }
      Lk l;
      builtin_ = bi;
    }
    if (!in["record_from"].isNull()) {
      int rf = core2::recordFromOf(in["record_from"] | "");
      if (rf < 0) { err = "record_from: builtin or bluetooth"; return false; }
      Preferences p;
      if (p.begin("m_audio", false)) {
        p.putBool("c2in", rf == core2::REC_BUILTIN);
        p.end();
      }
      Lk l;
      micBuiltin_ = rf == core2::REC_BUILTIN;
    }
#endif
#if GW_WITH_BT_CLASSIC
    {   // (1.3.0) Bluetooth chosen again (its output, its recording source, the role): the safety net re-armed
      bool chosen = (!in["output"].isNull() || !in["record_from"].isNull() || !in["role"].isNull());
      int rr = in["role"].isNull() ? set_.role : parseRole(in["role"] | "");
      if (chosen && rr >= 0 && btNeeded((uint8_t)rr, GW_IS_CORE2 != 0, builtin_, micBuiltin_)) {
        uint8_t st = btTryGet(), nx = btTryAfterSettings(st, true);
        if (nx != st) {
          btTrySet(nx);
          LOGI(MOD, "Bluetooth Classic chosen again: it may start (a restart may be needed)");
        }
        if (btBlocked_) { btBlocked_ = false; btTried_ = false; }
      }
    }
#endif
#if GW_WITH_SDCARD
    if (!in["record_to"].isNull()) {
      int rt = sdlogic::recToOf(in["record_to"] | "");
      if (rt < 0) { err = "record_to: zigmon, sd or both"; return false; }
      Preferences p;
      if (p.begin("m_audio", false)) {
        p.putUChar("recto", (uint8_t)rt);
        p.end();
      }
      Lk l;
      recTo_ = (uint8_t)rt;
    }
#endif
#if GW_IS_LINUX
    if (!in["output"].isNull()) {
      const char* o = in["output"] | "";
      int v = !strcmp(o, "dac") ? LX_DAC : !strcmp(o, "bluetooth") ? LX_BT : !strcmp(o, "both") ? LX_BOTH : -1;
      if (v < 0) { err = "output: bluetooth, dac or both"; return false; }
      Preferences p;
      if (p.begin("m_audio", false)) {
        p.putUChar("lxout", (uint8_t)v);
        p.end();
      }
      Lk l;
      lxOut_ = (uint8_t)v;
    }
    if (!in["record_from"].isNull()) {
      const char* o = in["record_from"] | "";
      int v = !strcmp(o, "bluetooth") ? LX_IN_BT : !strcmp(o, "device") ? LX_IN_DEVICE : -1;
      if (v < 0) { err = "record_from: bluetooth or device"; return false; }
      Preferences p;
      if (p.begin("m_audio", false)) {
        p.putUChar("lxin", (uint8_t)v);
        p.end();
      }
      Lk l;
      lxIn_ = (uint8_t)v;
      pinsChange_ = true;   // the microphone's task opens the new device
    }
#endif
    Settings s = set_;
    long x;
    bool b;
    if (!in["role"].isNull()) {
      int r = parseRole(in["role"].as<const char*>());
      if (r < 0) { err = "role: speaker, headphones, both or off"; return false; }
      s.role = (uint8_t)r;
    }
    if (!in["bt_target"].isNull()) {
      if (!parseMac(in["bt_target"].as<const char*>(), s.btTarget)) { err = "bt_target: aa:bb:cc:dd:ee:ff or empty"; return false; }
    }
    if (!in["bt_name"].isNull()) {
      const char* n = in["bt_name"].as<const char*>();
      if (!n || strlen(n) >= sizeof s.btName) { err = "bt_name: up to 32 characters"; return false; }
      copyStr(s.btName, sizeof s.btName, n);
    }
    if (!in["bt_pin"].isNull()) {
      const char* n = in["bt_pin"].as<const char*>();
      if (!n || strlen(n) >= sizeof s.btPin) { err = "bt_pin: 4 to 16 digits"; return false; }
      copyStr(s.btPin, sizeof s.btPin, n);
    }
    struct { const char* k; uint8_t* d; } u8s[] = {{"volume", &s.volume}, {"max_volume", &s.maxVolume}};
    for (auto& k : u8s) {
      if (in[k.k].isNull()) continue;
      if (!jsonLong(in[k.k], &x) || x < 0 || x > 100) { err = String(k.k) + ": 0 to 100"; return false; }
      *k.d = (uint8_t)x;
    }
    if (!in["ducking"].isNull()) {
      if (!jsonBool(in["ducking"], &b)) { err = "ducking: true or false"; return false; }
      s.ducking = b ? 1 : 0;
    }
    struct { const char* k; int8_t* d; } pk[] = {{"i2s_bclk", &s.i2sBclk}, {"i2s_lrclk", &s.i2sLrclk}, {"i2s_dout", &s.i2sDout},
                                               {"amp_sd", &s.ampSd},       {"mic_sck", &s.micSck},     {"mic_ws", &s.micWs},
                                               {"mic_sd", &s.micSd}};
    for (auto& k : pk) {
      if (in[k.k].isNull()) continue;
      if (!jsonLong(in[k.k], &x) || x < -1 || x > 48) { err = String(k.k) + ": -1 to 48"; return false; }
      *k.d = (int8_t)x;
    }
    struct { const char* k; uint16_t* d; long mx; } u16s[] = {{"record_max_s", &s.recordMaxS, 3600}, {"live_max_s", &s.liveMaxS, 7200}};
    for (auto& k : u16s) {
      if (in[k.k].isNull()) continue;
      if (!jsonLong(in[k.k], &x) || x < 1 || x > k.mx) { err = String(k.k) + ": 1 to " + k.mx; return false; }
      *k.d = (uint16_t)x;
    }
    char buf[96];
    const char* why = check(s, caps_, buf, sizeof buf);
    if (why) { err = why; return false; }
    // (1.16.0) not on a Core2: its speaker's pins are the board's (12, 0, 2 - strapping pins, wired so), not chosen here;
    // its settings failed to save with "GPIO 12: a strapping pin"
    if (!GW_IS_LINUX && !GW_IS_CORE2 && !pinsFree(s, err)) return false;
    bool roleChanged = s.role != set_.role;
    bool pinsChanged = s.i2sBclk != set_.i2sBclk || s.i2sLrclk != set_.i2sLrclk || s.i2sDout != set_.i2sDout ||
                       s.ampSd != set_.ampSd || s.micSck != set_.micSck || s.micWs != set_.micWs || s.micSd != set_.micSd;
    bool nameChanged = strcmp(s.btName, set_.btName) != 0 || strcmp(s.btPin, set_.btPin) != 0;
    bool volChanged = s.volume != set_.volume || s.maxVolume != set_.maxVolume;
    {
      Lk l;
      set_ = s;
    }
    save();
    claimPins();
    if (roleChanged) roleChange_ = true;
    if (pinsChanged) pinsChange_ = true;
    if (nameChanged) nameChange_ = true;
    if (volChanged) applyVolume();
    emitAll_ = true;
    return true;
  }

  // ---- web calls: the web UI (x/<name>) and ZIGMon (/zigmon/v1/m/audio/<name>) -----------------------------------
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    return call(nm, post, in, out, err, true);
  }
  int zigmonCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    return call(nm, post, in, out, err, false);
  }

  // ---- CLI --------------------------------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("audio info                      role, state, the peer, volume, what plays");
    p.println("audio test                      the test sound (three beeps)");
    p.println("audio stop                      stop everything, clear the queue");
    p.println("audio volume <0-100>            the volume");
#if GW_WITH_BT_CLASSIC
    p.println("audio scan                      look for Bluetooth speakers (10 s), then `audio info`");
    p.println("audio pair <mac>                pair the speaker and play to it");
    p.println("audio forget <mac>              forget a paired device");
#endif
  }
  bool cliCommand(Print& p, int argc, char** argv) override;
  void secretsReadable(JsonArray out) override {
    if (!caps_.btClassic) return;
    JsonObject o = out.add<JsonObject>();
    o["item"] = "Bluetooth legacy PIN";
    o["bt_pin"] = set_.btPin;
  }

  // ---- for the tasks and callbacks (g_mx unless said otherwise) -----------------------------------------------------
  void playTask();
  void capTask();
#if GW_WITH_BT_CLASSIC
  void onGap(esp_bt_gap_cb_event_t ev, esp_bt_gap_cb_param_t* p);
  void onA2d(esp_a2d_cb_event_t ev, esp_a2d_cb_param_t* p);
  void onAvrc(esp_avrc_ct_cb_event_t ev, esp_avrc_ct_cb_param_t* p);
  void onSink(const uint8_t* buf, uint32_t len);   // no lock (the ring)
#else
  void micTask();
#endif

 private:
  int call(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err, bool web);
  void statusOut(JsonObject o);
  int playReq(JsonObjectConst in, JsonObject out, String& err, bool test);
  // cardOnly (1.3.0): the page's "Record to the card" - no ZIGMon, the card only
  int captureReq(JsonObjectConst in, JsonObject out, String& err, bool monitor, bool cardOnly = false);
  void captureStop(const char* id);
  void stopAll();
  void setVolume(uint8_t v, bool save);
  void applyVolume();
  uint8_t effectiveVolume(const Item* it) const;
  State stateNow() const;
  void entState(int i, JsonObject o);
  void lastError(const char* e, bool bt = false) {
    Lk l;
    errBt_ = bt;
    copyStr(err_, sizeof err_, e);
    errAt_ = nowUnix();
    dirty_ = true;
  }
  bool ensurePlayTask();
  bool startCapTask();
  // pins (I2S)
  static void pinField(JsonArray f, const char* key, const char* label, const char* help) {
    JsonObject o = fieldOut(f, key, label, "number", help);
    o["min"] = -1; o["max"] = 48;
  }
  bool pinsFree(const Settings& s, String& err) {
    char buf[96];
    struct { int8_t p; bool in; } ps[] = {{s.i2sBclk, false}, {s.i2sLrclk, false}, {s.i2sDout, false}, {s.ampSd, false},
                                          {s.micSck, false},  {s.micWs, false},    {s.micSd, true}};
    for (auto& x : ps) {
      if (x.p < 0) continue;
      const char* why = pins::problem(x.p, x.in, MOD, buf, sizeof buf);
      if (why) { err = why; return false; }
    }
    return true;
  }
  void claimPins() {
    pins::Claim c[7] = {{set_.i2sBclk, false, "amplifier BCLK"}, {set_.i2sLrclk, false, "amplifier LRCLK"},
                        {set_.i2sDout, false, "amplifier DIN"},  {set_.ampSd, false, "amplifier SD"},
                        {set_.micSck, false, "microphone SCK"},  {set_.micWs, false, "microphone WS"},
                        {set_.micSd, true, "microphone SD"}};
    pins::set(MOD, c, 7);
  }
  void load() {
    Preferences p;
    if (!p.begin("m_audio", true)) return;
    Settings s;
    if (p.getBytesLength("cfg") == sizeof s && p.getBytes("cfg", &s, sizeof s) == sizeof s && s.ver == 1) {
      s.btName[sizeof s.btName - 1] = 0;
      s.btPin[sizeof s.btPin - 1] = 0;
      char buf[96];
      if (!check(s, caps_, buf, sizeof buf)) set_ = s;
    }
    if (p.getBytesLength("pn") == sizeof names_) p.getBytes("pn", names_, sizeof names_);
    p.end();
  }
  void save() {
    Preferences p;
    if (!p.begin("m_audio", false)) return;
    p.putBytes("cfg", &set_, sizeof set_);
    p.end();
  }
  void saveNames(const Named* n) {
    Preferences p;
    if (!p.begin("m_audio", false)) return;
    p.putBytes("pn", n, sizeof names_);
    p.end();
  }
  const char* nameOf(const uint8_t mac[6]) const {
    for (const Named& n : names_)
      if (!memcmp(n.mac, mac, 6) && n.name[0]) return n.name;
    for (size_t i = 0; i < nFound_; i++)
      if (!memcmp(found_[i].mac, mac, 6) && found_[i].name[0]) return found_[i].name;
    return "";
  }
  void rememberName(const uint8_t mac[6], const char* name) {   // g_mx held
    if (!name || !*name) return;
    int slot = -1;
    for (size_t i = 0; i < NAMES_MAX; i++)
      if (!memcmp(names_[i].mac, mac, 6)) slot = (int)i;
    if (slot < 0)
      for (size_t i = 0; i < NAMES_MAX; i++)
        if (!macSet(names_[i].mac)) { slot = (int)i; break; }
    if (slot < 0) {   // full: the oldest goes
      memmove(&names_[0], &names_[1], sizeof(Named) * (NAMES_MAX - 1));
      slot = NAMES_MAX - 1;
    }
    memcpy(names_[slot].mac, mac, 6);
    copyStr(names_[slot].name, sizeof names_[slot].name, name);
    namesDirty_ = true;
  }
#if GW_WITH_BT_CLASSIC
  bool btUp();
  void btApplyRole(bool first);
  void btName();
  void btConnect();
  void btMedia(bool on);
  void pairedOut(JsonArray a);
#else
  bool startMicTask();
#endif
#if GW_AUDIO_I2S_OUT
  bool i2sOutOpen();
  void i2sOutClose();
#endif
  // (1.14.0) the M5Stack Core2: sounds to its built-in speaker (true) or to the paired Bluetooth speaker
  bool builtin_ = false;
  // (1.14.0) the M5Stack Core2: recordings from its built-in microphone (true) or from the Bluetooth link
  bool micBuiltin_ = false;
#if GW_WITH_SDCARD
  uint8_t recTo_ = sdlogic::RT_ZIGMON;   // (1.3.0) where ZIGMon's recordings go (sdlogic::RecTo)
  int sdCall(const char* n, bool post, JsonObjectConst in, JsonObject out, String& err, bool web);
  static bool cardInUseThunk(const char* path);
 public:
  // (1.4.0) a card file (or a folder holding one) the player or a recording has open now
  bool cardInUse(const char* path) {
    Lk l;
    const Item* cur = pl_.current();
    if (cur && !strncmp(cur->url, "sd:", 3) && sdlogic::fmInside(path, cur->url + 3)) return true;
    return capOn_ && cap_.card && sdlogic::fmInside(path, cap_.cardPath);
  }
  template <class D>
  bool playCard(const Item& it, uint32_t gen, D& deliver, char* why, size_t cap);
 private:
  uint32_t upAt_ = 0;   // the last upload chunk (ms)
#endif
  int sirenReq(JsonObjectConst in, JsonObject out, String& err);
  const char* playProblem() const;   // nullptr when a sound may play now (g_mx held), else why
#if GW_IS_CORE2
  volatile bool loopReady_ = false;   // (1.4.0) the microphone test recorded: played back from the loop
  int loopPlay(String& err);
  TaskHandle_t c2mic_ = nullptr;
  volatile bool c2micWant_ = false;   // a recording wants the built-in microphone: the built-in speaker gives way
  bool c2micStart();
 public:
  void c2micTask();
 private:
#endif

 public:
  // the shared state (g_mx)
  Settings set_;
  Caps caps_;
  Player pl_;
  Capture cap_ = {};
  bool capOn_ = false, capStop_ = false;
  uint32_t capSent_ = 0, capChunks_ = 0;
  char err_[240] = "";   // (1.4.0) 96 cut the longer reasons ("... restar")
  uint32_t errAt_ = 0;
  bool dirty_ = false, emitAll_ = false, volDirty_ = false, levelDirty_ = false;
  bool roleChange_ = false, pinsChange_ = false, nameChange_ = false, namesDirty_ = false;
  bool started_ = false;
  TaskHandle_t playTask_ = nullptr, capTask_ = nullptr;
  uint32_t lastSoundMs_ = 0;
  int16_t levelDb10_ = -960;
  uint32_t levelAt_ = 0;
  uint32_t jobN_ = 0;
  // Bluetooth
  bool btOk_ = false;
  bool btWant_ = false, btTried_ = false;   // (1.15.9) Bluetooth Classic wanted by the settings; its start tried once
  bool errBt_ = false;   // (1.4.0) err_ is Bluetooth's (it did not start): cleared once Bluetooth is no longer wanted
  // (1.3.0) the safety net (NVS "bt_try", audio::BtTry) and what Bluetooth took (logged once it is up / connected)
  bool btBlocked_ = false, btConnLogged_ = false;
#if GW_WITH_BT_CLASSIC
  uint32_t btUpAt_ = 0;
  size_t btBeforeInt_ = 0, btBeforePs_ = 0;
  static uint8_t btTryGet() {
    Preferences p;
    uint8_t v = BTTRY_IDLE;
    if (p.begin("m_audio", true)) {
      v = p.getUChar("bt_try", BTTRY_IDLE);
      p.end();
    }
    return v;
  }
  static void btTrySet(uint8_t v) {
    Preferences p;
    if (p.begin("m_audio", false)) {
      p.putUChar("bt_try", v);
      p.end();
    }
  }
  static void memLine(const char* what, size_t* intOut = nullptr, size_t* psOut = nullptr) {
    size_t fi = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t li = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t fp = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    LOGI(MOD, "%s: internal %u KB free (largest %u KB), PSRAM %u KB free", what, (unsigned)(fi / 1024), (unsigned)(li / 1024),
         (unsigned)(fp / 1024));
    if (intOut) *intOut = fi;
    if (psOut) *psOut = fp;
  }
#endif
  void btMaybeStart();
  bool srcInit_ = false, sinkInit_ = false;
  bool linkUp_ = false, linking_ = false, mediaUp_ = false, mediaAsk_ = false, absVol_ = false, avrcUp_ = false;
  uint8_t peer_[6] = {0};
  char peerName_[33] = "";
  uint32_t sinkRate_ = 44100;
  bool scanning_ = false;
  uint32_t scanAt_ = 0;
  // (1.4.0) after the inquiry the names not heard in it are read one by one (naming_; nameIdx_ asked at nameAskMs_)
  bool naming_ = false;
  size_t nameIdx_ = 0;
  uint32_t scanStartMs_ = 0, nameAskMs_ = 0;
#if GW_WITH_BT_CLASSIC
  void nameNext(size_t from);   // g_mx held
#endif
  Found found_[SCAN_MAX];
  size_t nFound_ = 0;
  Named names_[NAMES_MAX] = {};
  uint32_t nextConnectMs_ = 0, connectGapS_ = RECONNECT_MIN_S;
  uint8_t avrcVolSent_ = 0xFF;
  uint8_t pendingAvrc_ = 0xFF;
  // I2S
#if GW_AUDIO_I2S_OUT
  i2s_chan_handle_t tx_ = nullptr;
#endif
#if !GW_WITH_BT_CLASSIC
  TaskHandle_t micTask_ = nullptr;
  volatile bool micStop_ = false, micPause_ = false, micClosed_ = true;
#endif
#if GW_IS_LINUX
  enum { LX_DAC = 0, LX_BT = 1, LX_BOTH = 2 };
  enum { LX_IN_BT = 0, LX_IN_DEVICE = 1 };
  uint8_t lxOut_ = LX_BT, lxIn_ = LX_IN_BT;
  volatile bool lxPeerUp_ = false, lxRefreshing_ = false, lxPairing_ = false;
  char lxPeerName_[64] = "";
  uint32_t lxScanAt_ = 0, lxRefreshMs_ = 0;
  // (1.15.1) the Audio page's Connect now / Disconnect on a paired device: which one and what, while it runs (g_mx)
  char lxBusyMac_[18] = "", lxBusyWhat_[12] = "", lxBusyErr_[96] = "", lxBusyErrMac_[18] = "";
 public:
  // the output's ALSA devices for the next sound; false (and why) when the Bluetooth speaker cannot be had
  bool lxRouteOut(char* why, size_t cap);
  void lxRouteIn();
#endif
};

// ---- the state ------------------------------------------------------------------------------------------------------
State Audio::stateNow() const {
  if (!started_ && enabled()) return S_IDLE;
  if (caps_.btClassic && btWant_ && !btOk_ && started_ && btTried_) return S_ERROR;
  if (capOn_ && cap_.upload) return S_CAPTURING;
  if (pl_.playing()) return (caps_.btClassic && !mediaUp_) ? S_CONNECTING : S_PLAYING;
  if (capOn_) return S_CAPTURING;
  if (caps_.btClassic) {
    if (linkUp_) return S_CONNECTED;
    if (linking_) return S_CONNECTING;
  }
  return S_IDLE;
}

uint8_t Audio::effectiveVolume(const Item* it) const {
  // (1.15.3) a play's own volume (ZIGMon's cue) is relative to this output's volume: ZIGMon's faders (this gateway's
  // strip, the Master) used to do nothing to what ZIGMon played, the play's volume replaced the gateway's
  return it ? playVolume(set_.volume, it->volume, it->priority, set_.maxVolume) : (set_.volume > set_.maxVolume ? set_.maxVolume : set_.volume);
}

// The output's volume now: AVRCP absolute volume on a speaker that has it (the gain then unity), else the gain. (g_mx)
void Audio::applyVolume() {
  const Item* it = pl_.current();
  uint8_t v = effectiveVolume(it);
  if (caps_.btClassic && absVol_) {
    g_gain = 32767;
    pendingAvrc_ = avrcpOf(v);
  } else {
    g_gain = gainQ15(v, set_.maxVolume);
  }
  volDirty_ = true;
}

void Audio::setVolume(uint8_t v, bool persist) {
  {
    Lk l;
    set_.volume = v > 100 ? 100 : v;
    applyVolume();   // (1.15.3) what plays follows at once: its level is this volume times its own (effectiveVolume)
  }
  if (persist) save();
}

void Audio::entState(int i, JsonObject o) {
  Lk l;
  o["available"] = enabled() && started_;
  switch (i) {
    case E_STATE: {
      o["value"] = kStates[stateNow()];
      JsonObject a = o["attrs"].to<JsonObject>();
      a["role"] = roleName(set_.role);
      a["peer"] = linkUp_ ? (peerName_[0] ? peerName_ : "connected") : "";
      a["error"] = err_;
      break;
    }
    case E_VOLUME: o["value"] = set_.volume; break;
    case E_PLAYING: {
      const Item* c = pl_.current();
      o["value"] = c != nullptr;
      JsonObject a = o["attrs"].to<JsonObject>();
      a["id"] = c ? c->id : "";
      a["title"] = c ? c->title : "";
      a["priority"] = c ? c->priority : 0;
      a["queue"] = (unsigned)pl_.queued();
      break;
    }
    case E_CAPTURING: {
      o["value"] = capOn_ && cap_.upload;
      JsonObject a = o["attrs"].to<JsonObject>();
      a["id"] = capOn_ ? cap_.id : "";
      a["live"] = capOn_ && cap_.live;
      a["since"] = capOn_ ? cap_.since : 0;
      break;
    }
    case E_LEVEL:
      if (levelDb10_ <= -960) o["value"] = nullptr;
      else o["value"] = levelDb10_ / 10.0;
      break;
    case E_STOP: o["value"] = nullptr; break;
  }
}

// ---- the calls ----------------------------------------------------------------------------------------------------
void Audio::statusOut(JsonObject o) {
  Lk l;
  JsonObject c = o["caps"].to<JsonObject>();
  c["bt_classic"] = caps_.btClassic;
  c["a2dp_source"] = caps_.a2dpSource;
  c["a2dp_sink"] = caps_.a2dpSink;
  c["i2s_out"] = caps_.i2sOut && i2sOutSet(set_);
  c["i2s_in"] = caps_.i2sIn && i2sInSet(set_);
#if GW_IS_LINUX
  c["bluez"] = true;
  o["output"] = lxOut_ == LX_DAC ? "dac" : lxOut_ == LX_BOTH ? "both" : "bluetooth";
  o["record_from"] = lxIn_ == LX_IN_DEVICE ? "device" : "bluetooth";
  {
    char m[18];
    macText(set_.btTarget, m);
    o["bt_target"] = macSet(set_.btTarget) ? m : "";
    o["bt_target_name"] = macSet(set_.btTarget) ? lxPeerName_ : "";
    o["scanning"] = lbtScanning();
    o["bt_error"] = lbtLastError();   // (Pi) why Bluetooth does not work (blocked, no permission, not powered): the page shows it
    o["pairing"] = (bool)lxPairing_;
    // (1.15.1) a Connect now / Disconnect running on a paired device, and how the last one ended if it failed
    if (lxBusyMac_[0]) {
      JsonObject b = o["bt_busy"].to<JsonObject>();
      b["mac"] = lxBusyMac_;
      b["what"] = lxBusyWhat_;
    } else {
      o["bt_busy"] = nullptr;
    }
    if (lxBusyErr_[0]) {
      JsonObject e = o["bt_busy_error"].to<JsonObject>();
      e["mac"] = lxBusyErrMac_;
      e["error"] = lxBusyErr_;
    }
  }
#endif
#if GW_IS_CORE2
  o["output"] = builtin_ ? "builtin" : "bluetooth";   // (1.14.0) where a sound goes
  o["record_from"] = core2::recordFromName(micBuiltin_ ? core2::REC_BUILTIN : core2::REC_BLUETOOTH);
  o["mode"] = core2::audioModeOf(roleName(set_.role), builtin_, micBuiltin_);   // (1.4.0) the page's one choice
  c["mic_test"] = true;                                                          // (1.4.0) record 5 s, play it back
  if (loopReady_ || (capOn_ && !strcmp(cap_.id, "mictest"))) o["mic_test"] = loopReady_ ? "playback" : "recording";
#endif
#if GW_WITH_BT_CLASSIC
  {   // (1.4.0) Bluetooth: wanted by the settings, running, or waiting for a restart (its memory given back at the start)
    bool want = btNeeded(set_.role, GW_IS_CORE2 != 0, builtin_, micBuiltin_);
    o["bt_wanted"] = want;
    o["bt_running"] = btOk_;
    o["bt_restart"] = want && !btOk_ && btMemReleased(BT_MODE_CLASSIC_BT);
    o["bt_blocked"] = want && !btOk_ && btBlocked_;
  }
#endif
  c["psram"] = havePsram();
  c["tls_stream"] = havePsram() || freeInternal() >= TLS_STREAM_MIN;   // an https:// play or capture fits now
  o["role"] = roleName(set_.role);
  o["state"] = kStates[stateNow()];
  if (caps_.btClassic && (linkUp_ || linking_)) {
    JsonObject p = o["peer"].to<JsonObject>();
    char m[18];
    macText(peer_, m);
    p["mac"] = m;
    p["name"] = peerName_;
    p["rssi"] = nullptr;
    for (size_t i = 0; i < nFound_; i++)
      if (!memcmp(found_[i].mac, peer_, 6)) p["rssi"] = found_[i].rssi;
    p["connected"] = linkUp_;
  } else {
    o["peer"] = nullptr;
  }
#if GW_IS_LINUX
  if (macSet(set_.btTarget)) {
    JsonObject p = o["peer"].to<JsonObject>();
    char m[18];
    macText(set_.btTarget, m);
    p["mac"] = m;
    p["name"] = lxPeerName_;
    p["rssi"] = nullptr;
    p["connected"] = (bool)lxPeerUp_;
  }
#endif
  o["volume"] = set_.volume;
  o["max_volume"] = set_.maxVolume;
  o["abs_volume"] = absVol_;
  o["ducking"] = set_.ducking != 0;
  const Item* cur = pl_.current();
  if (cur) {
    JsonObject p = o["playing"].to<JsonObject>();
    p["id"] = cur->id;
    p["title"] = cur->title;
    p["priority"] = cur->priority;
    p["pos_ms"] = (uint32_t)((uint64_t)cur->offset * 1000u / (PLAY_RATE * 2u));
    p["len_ms"] = cur->lenMs;
    p["loop"] = cur->loop;
    p["played"] = cur->played;
  } else {
    o["playing"] = nullptr;
  }
  JsonArray q = o["queue"].to<JsonArray>();
  for (size_t i = 0; i < pl_.queued(); i++) {
    JsonObject e = q.add<JsonObject>();
    e["id"] = pl_.queuedAt(i).id;
    e["title"] = pl_.queuedAt(i).title;
    e["priority"] = pl_.queuedAt(i).priority;
  }
  if (const Item* d = pl_.ducked()) {
    JsonObject e = o["ducked"].to<JsonObject>();
    e["id"] = d->id;
    e["title"] = d->title;
    e["priority"] = d->priority;
  }
  if (capOn_) {
    JsonObject k = o["capturing"].to<JsonObject>();
    k["id"] = cap_.id;
    k["since"] = cap_.since;
    k["live"] = cap_.live;
    k["upload"] = cap_.upload;
    k["seconds"] = cap_.seconds;
    k["elapsed_ms"] = (uint32_t)(millis() - cap_.startMs);
    k["sent"] = capSent_;
    k["chunks"] = capChunks_;
    k["dropped"] = (uint32_t)g_cap.dropped;
    if (cap_.card) k["file"] = cap_.cardPath;   // (1.3.0) onto the microSD card
  } else {
    o["capturing"] = nullptr;
  }
  if (levelDb10_ > -960) o["level_db"] = levelDb10_ / 10.0;
  else o["level_db"] = nullptr;
  o["last_error"] = err_;
  o["last_error_at"] = errAt_;
  o["record_max_s"] = set_.recordMaxS;
  o["live_max_s"] = set_.liveMaxS;
  if (!caps_.btClassic && !GW_IS_LINUX) {
    JsonObject p = o["pins"].to<JsonObject>();
    p["i2s_bclk"] = set_.i2sBclk; p["i2s_lrclk"] = set_.i2sLrclk; p["i2s_dout"] = set_.i2sDout; p["amp_sd"] = set_.ampSd;
    p["mic_sck"] = set_.micSck; p["mic_ws"] = set_.micWs; p["mic_sd"] = set_.micSd;
  }
  if (caps_.btClassic) {
    o["bt_name"] = set_.btName[0] ? set_.btName : "";
    char m[18];
    macText(set_.btTarget, m);
    o["bt_target"] = macSet(set_.btTarget) ? m : "";
    o["bt_target_name"] = macSet(set_.btTarget) ? nameOf(set_.btTarget) : "";
    o["scanning"] = scanning_ || naming_;   // (1.4.0) the names after the inquiry are part of the scan
  }
#if defined(ESP_PLATFORM)
  o["heap_internal"] = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#endif
#if GW_WITH_SDCARD
  {   // (1.3.0) the microSD card: its state (no file list: sd / sd_files has it, asked when "rev" changes)
    c["sd"] = true;
    JsonObject d = o["sd"].to<JsonObject>();
    sdcard::status(d);
    d["record_to"] = sdlogic::recToName((sdlogic::RecTo)recTo_);
  }
#endif
}

int Audio::call(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err, bool web) {
  // ZIGMon's names have '/' (bt/scan, capture/stop); the web UI's have '_'
  char n[24];
  copyStr(n, sizeof n, nm);
  for (char* p = n; *p; p++)
    if (*p == '/') *p = '_';
  if (!started_ && strcmp(n, "status")) { err = "the audio module is off: switch it on first"; return 409; }
  if (!strcmp(n, "status")) {
    statusOut(out);
    return 200;
  }
#if GW_WITH_SDCARD
  if (!strncmp(n, "sd", 2) && (!n[2] || n[2] == '_')) return sdCall(n, post, in, out, err, web);   // (1.3.0)
#endif
  if (!post && strcmp(n, "bt_scan") && strcmp(n, "bt_paired")) { err = "POST"; return 405; }
  if (!strcmp(n, "play")) return playReq(in, out, err, false);
  if (!strcmp(n, "test")) return playReq(in, out, err, true);    // the web page's test sound (also ZIGMon's)
  if (!strcmp(n, "siren")) return sirenReq(in, out, err);        // (1.14.0) {"on": true|false}: the screen holds it
  if (!strcmp(n, "stop")) {
    const char* id = in["id"] | "";
    bool any;
    {
      Lk l;
      any = pl_.stop(id, millis());
      dirty_ = true;
      applyVolume();
      if (!pl_.playing()) g_play.flush();
    }
    out["ok"] = true;
    out["stopped"] = any;
    return 200;
  }
  if (!strcmp(n, "volume")) {
    long v;
    JsonVariantConst vv = in["volume"];
    if (vv.isNull()) vv = in["value"];
    if (!jsonLong(vv, &v) || v < 0 || v > 100) { err = "volume: 0 to 100"; return 400; }
    setVolume((uint8_t)v, true);
    out["ok"] = true;
    out["volume"] = set_.volume;
    out["abs_volume"] = absVol_;
    return 200;
  }
  if (!strcmp(n, "capture")) return captureReq(in, out, err, false);
  if (!strcmp(n, "monitor")) return captureReq(in, out, err, true);   // the web page's capture test: the level only
#if GW_IS_CORE2
  if (!strcmp(n, "mic_test")) {   // (1.4.0) the built-in microphone for a few seconds, then played back to the output
    long secs = 5;
    if (!in["seconds"].isNull() && (!jsonLong(in["seconds"], &secs) || secs < 1 || secs > (long)LOOP_MAX_S)) {
      err = "seconds: 1 to 10";
      return 400;
    }
    {
      Lk l;
      if (!micBuiltin_) { err = "recordings come from the Bluetooth link: choose the built-in microphone"; return 409; }
      if (!roleWantsOut(set_.role)) { err = "nothing plays now: choose the built-in speaker or a Bluetooth speaker"; return 409; }
      if (!builtin_ && !btOk_) { err = "Bluetooth is not running: the playback has nowhere to go"; return 409; }
    }
    if (!g_loop) g_loop = (int16_t*)bigAlloc(LOOP_MAX_S * CAPTURE_RATE * 2);
    if (!g_loop) { err = "no memory for the test (320 KB of PSRAM)"; return 503; }
    g_loopN = 0;
    g_loopCap = (uint32_t)secs * CAPTURE_RATE;
    loopReady_ = false;
    JsonDocument d(jsonAlloc());
    d["id"] = "mictest";
    d["seconds"] = secs;
    int st = captureReq(d.as<JsonObjectConst>(), out, err, true);
    if (st == 200) out["playback"] = true;
    return st;
  }
#endif
  if (!strcmp(n, "capture_stop")) {
    captureStop(in["id"] | "");
    out["ok"] = true;
    return 200;
  }
#if GW_WITH_BT_CLASSIC
  if (!strcmp(n, "bt_scan")) {
    if (post) {
      Lk l;
      if (!btOk_) { err = "Bluetooth is not running"; return 409; }
      if (!scanning_) {
        naming_ = false;   // (1.4.0) a new scan: the names of the last one let go
        nFound_ = 0;
        // 8 x 1.28 s = 10.24 s, as many answers as come (0 = unlimited)
        esp_err_t e = esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 8, 0);
        if (e != ESP_OK) { err = "the scan did not start"; return 409; }
        scanning_ = true;
        scanAt_ = nowUnix();
        scanStartMs_ = millis();
      }
    }
    // the bonded ones, to mark them
    int nb = esp_bt_gap_get_bond_device_num();
    esp_bd_addr_t bonded[8];
    if (nb > 8) nb = 8;
    if (nb < 0 || esp_bt_gap_get_bond_device_list(&nb, bonded) != ESP_OK) nb = 0;
    Lk l;
    out["running"] = scanning_ || naming_;
    out["at"] = scanAt_;
    // (1.4.0) where the scan is: the inquiry (10.24 s), then the names read one by one, then done
    out["phase"] = scanning_ ? "inquiry" : naming_ ? "names" : "done";
    out["inquiry_ms"] = 10240;
    out["elapsed_ms"] = scanStartMs_ && (scanning_ || naming_) ? millis() - scanStartMs_ : 0;
    {
      uint32_t left = 0;
      for (size_t i = 0; i < nFound_; i++) left += !found_[i].name[0];
      out["names_left"] = left;
    }
    JsonArray a = out["found"].to<JsonArray>();
    char m[18];
    for (size_t i = 0; i < nFound_; i++) {
      JsonObject f = a.add<JsonObject>();
      macText(found_[i].mac, m);
      f["mac"] = m;
      f["name"] = found_[i].name;
      f["rssi"] = found_[i].rssi;
      f["cod"] = found_[i].cod;
      // (1.4.0) a speaker, headphones or another audio sink: the Audio/Video major class (audio::codAudio)
      f["audio"] = codAudio(found_[i].cod);
      f["major"] = codMajorName(found_[i].cod);
      bool pd = false;
      for (int k = 0; k < nb; k++) pd = pd || !memcmp(bonded[k], found_[i].mac, 6);
      f["paired"] = pd;
    }
    return 200;
  }
  if (!strcmp(n, "bt_pair")) {
    uint8_t mac[6];
    if (!parseMac(in["mac"] | "", mac) || !macSet(mac)) { err = "mac: aa:bb:cc:dd:ee:ff"; return 400; }
    {
      Lk l;
      if (!btOk_) { err = "Bluetooth is not running"; return 409; }
      if (scanning_) esp_bt_gap_cancel_discovery();
      memcpy(set_.btTarget, mac, 6);
      if (set_.role != R_SPEAKER) { set_.role = R_SPEAKER; roleChange_ = true; }
      for (size_t i = 0; i < nFound_; i++)
        if (!memcmp(found_[i].mac, mac, 6)) rememberName(mac, found_[i].name);
      nextConnectMs_ = 0;
      connectGapS_ = RECONNECT_MIN_S;
      if (linkUp_ && memcmp(peer_, mac, 6)) esp_a2d_source_disconnect(peer_);
    }
    save();
    if (!roleChange_) btConnect();
    out["ok"] = true;
    return 202;
  }
  if (!strcmp(n, "bt_forget")) {
    uint8_t mac[6];
    if (!parseMac(in["mac"] | "", mac) || !macSet(mac)) { err = "mac: aa:bb:cc:dd:ee:ff"; return 400; }
    {
      Lk l;
      if (!btOk_) { err = "Bluetooth is not running"; return 409; }
      if (linkUp_ && !memcmp(peer_, mac, 6)) {
        if (set_.role == R_SPEAKER) esp_a2d_source_disconnect(peer_);
        else esp_a2d_sink_disconnect(peer_);
      }
      esp_bt_gap_remove_bond_device(mac);
      if (!memcmp(set_.btTarget, mac, 6)) memset(set_.btTarget, 0, 6);
      for (Named& x : names_)
        if (!memcmp(x.mac, mac, 6)) memset(&x, 0, sizeof x);
      namesDirty_ = true;
    }
    save();
    out["ok"] = true;
    return 200;
  }
  if (!strcmp(n, "bt_paired")) {
    pairedOut(out["paired"].to<JsonArray>());
    return 200;
  }
  // (1.15.1) the page's Connect now / Disconnect on a paired device, as on the Raspberry Pi: Connect makes it the
  // speaker and connects at once (no back-off wait); Disconnect lets the link go (the speaker role then waits for Connect)
  if (!strcmp(n, "bt_connect") || !strcmp(n, "bt_disconnect")) {
    uint8_t mac[6];
    if (!parseMac(in["mac"] | "", mac) || !macSet(mac)) { err = "mac: aa:bb:cc:dd:ee:ff"; return 400; }
    bool conn = !strcmp(n, "bt_connect");
    bool doConnect = false;
    {
      Lk l;
      if (!btOk_) { err = "Bluetooth is not running"; return 409; }
      if (conn) {
        if (memcmp(set_.btTarget, mac, 6)) {
          if (linkUp_ && set_.role == R_SPEAKER) esp_a2d_source_disconnect(peer_);
          memcpy(set_.btTarget, mac, 6);
        }
        if (set_.role != R_SPEAKER) { set_.role = R_SPEAKER; roleChange_ = true; }
        nextConnectMs_ = 0;
        connectGapS_ = RECONNECT_MIN_S;
        doConnect = !roleChange_ && !linkUp_;
      } else if (linkUp_ && !memcmp(peer_, mac, 6)) {
        if (set_.role == R_SPEAKER) esp_a2d_source_disconnect(peer_);
        else esp_a2d_sink_disconnect(peer_);
        nextConnectMs_ = millis() + RECONNECT_MAX_S * 1000UL;   // not straight back
      }
      dirty_ = true;
    }
    if (conn) save();
    if (doConnect) btConnect();
    out["ok"] = true;
    return 202;
  }
#elif GW_IS_LINUX
  if (!strcmp(n, "bt_scan")) {
    if (post) {
      if (!lbtUp()) { err = "Bluetooth is not running (bluetoothctl: no controller)"; return 409; }
      lbtScanStart(10);
      Lk l;
      lxScanAt_ = nowUnix();
    }
    LbtDev f[24];   // (1.15.0) not static: two page polls run at once now the lock is let go
    int nf = lbtFound(f, 24);
    out["running"] = lbtScanning();
    out["at"] = lxScanAt_;
    JsonArray a = out["found"].to<JsonArray>();
    for (int i = 0; i < nf; i++) {
      JsonObject x = a.add<JsonObject>();
      x["mac"] = f[i].mac;
      x["name"] = f[i].name;
      x["rssi"] = f[i].rssi ? f[i].rssi : -127;
      x["cod"] = f[i].cod;
      x["audio"] = ((f[i].cod >> 8) & 0x1F) == 4 || (f[i].cod & (0x40000u | 0x200000u)) != 0 || f[i].audioUuid;
      x["kind_known"] = f[i].kindKnown;   // (Pi) not yet: shown under "audio only" too, marked
      x["paired"] = f[i].paired;
      x["random"] = f[i].randomAddr;      // (1.15.1) a changing LE address: never a speaker, off under "audio only"
      x["icon"] = f[i].icon;
      if (f[i].vendor[0]) x["vendor"] = f[i].vendor;   // (1.15.2) who made one with no name
    }
    return 200;
  }
  if (!strcmp(n, "bt_pair")) {
    uint8_t mac[6];
    if (!parseMac(in["mac"] | "", mac) || !macSet(mac)) { err = "mac: aa:bb:cc:dd:ee:ff"; return 400; }
    char m[18];
    macText(mac, m);
    {
      Lk l;
      if (lxPairing_) { err = "a pairing runs: wait for it"; return 409; }
      memcpy(set_.btTarget, mac, 6);
      if (set_.role == R_HEADPHONES || set_.role == R_OFF) set_.role = R_SPEAKER;
      lxPairing_ = true;
      lxPeerUp_ = false;
      dirty_ = true;
    }
    save();
    std::string sm = m;
    std::thread([this, sm] {
      char why[96] = "";
      bool okp = lbtPair(sm.c_str(), why, sizeof why);
      LbtDev d;
      bool got = lbtInfo(sm.c_str(), &d);
      Lk l;
      lxPairing_ = false;
      lxPeerUp_ = okp && got && d.connected;
      if (got) copyStr(lxPeerName_, sizeof lxPeerName_, d.name);
      if (!okp) { copyStr(err_, sizeof err_, why); errAt_ = nowUnix(); }
      // (1.15.1) remembered here too: listed on the page while it is off, even if BlueZ loses the pairing
      if (okp || (got && d.paired)) {
        uint8_t mb[6];
        if (parseMac(sm.c_str(), mb)) rememberName(mb, got && d.name[0] ? d.name : sm.c_str());
      }
      dirty_ = true;
    }).detach();
    out["ok"] = true;
    return 202;
  }
  if (!strcmp(n, "bt_forget")) {
    uint8_t mac[6];
    if (!parseMac(in["mac"] | "", mac) || !macSet(mac)) { err = "mac: aa:bb:cc:dd:ee:ff"; return 400; }
    char m[18];
    macText(mac, m);
    lbtForget(m);
    {
      Lk l;
      if (!memcmp(set_.btTarget, mac, 6)) {
        memset(set_.btTarget, 0, 6);
        lxPeerUp_ = false;
        lxPeerName_[0] = 0;
      }
      for (Named& x : names_)   // (1.15.1) off the page's list too
        if (!memcmp(x.mac, mac, 6)) { memset(&x, 0, sizeof x); namesDirty_ = true; }
      dirty_ = true;
    }
    save();
    out["ok"] = true;
    return 200;
  }
  if (!strcmp(n, "bt_paired")) {
    // (1.15.1) every device paired here, on or off: BlueZ's paired and trusted ones, plus the ones this module paired
    // (remembered, so one BlueZ lost - a bond not kept - still shows, as "pairing lost", to pair again or remove),
    // plus the speaker it plays to
    LbtDev pd[16];
    bool stale = false;
    int np = lbtPaired(pd, 16, &stale);
    LbtDev sc[24];
    int ns = lbtFound(sc, 24);   // the last scan: in range, its signal
    JsonArray a = out["paired"].to<JsonArray>();
    out["stale"] = stale;        // BlueZ did not answer in time: the last list
    char tm[18];
    Named rem[NAMES_MAX];
    char pn[64];
    {
      Lk l;
      macText(set_.btTarget, tm);
      memcpy(rem, names_, sizeof rem);
      copyStr(pn, sizeof pn, lxPeerName_);
    }
    for (char* c = tm; *c; c++) *c = (char)toupper((unsigned char)*c);   // BlueZ's form: AA:BB:...
    bool tset = tm[0] && strcmp(tm, "00:00:00:00:00:00") != 0;
    auto rssiOf = [&](const char* m) { for (int k = 0; k < ns; k++) if (!strcasecmp(sc[k].mac, m)) return sc[k].rssi; return 0; };
    auto addOne = [&](const LbtDev* d, const char* mac, const char* name, bool bluez) {
      JsonObject x = a.add<JsonObject>();
      x["mac"] = mac;
      x["name"] = name;
      x["target"] = tset && !strcasecmp(mac, tm);
      bool conn = d && d->connected;
      x["connected"] = conn;
      // (1.15.3) the speaker's flag (the module's dot, ZIGMon's strip) follows a fresh answer here too: the card and
      // the dot never disagree
      if (d && bluez && !stale && tset && !strcasecmp(mac, tm)) {
        Lk l;
        if (lxPeerUp_ != conn) { lxPeerUp_ = conn; dirty_ = true; }
      }
      x["bluez"] = bluez;   // BlueZ holds the pairing (false: remembered here only, pair it again)
      x["state"] = conn ? "connected" : bluez ? "paired" : "lost";
      x["trusted"] = d && d->trusted;
      x["cod"] = d ? d->cod : 0;
      x["icon"] = d ? d->icon : "";
      x["audio"] = d && (((d->cod >> 8) & 0x1F) == 4 || (d->cod & (0x40000u | 0x200000u)) != 0 || d->audioUuid);
      if (d && d->battery >= 0) x["battery"] = d->battery;
      else x["battery"] = nullptr;
      int r = rssiOf(mac);
      x["rssi"] = r ? r : -127;
      x["in_range"] = r != 0;
    };
    for (int i = 0; i < np; i++) {
      const char* nm = pd[i].name;
      if (!nm[0]) {   // no name from BlueZ: the one remembered
        uint8_t mb[6];
        if (parseMac(pd[i].mac, mb)) for (const Named& r : rem) if (!memcmp(r.mac, mb, 6) && r.name[0]) nm = r.name;
      }
      addOne(&pd[i], pd[i].mac, nm, true);
    }
    auto listed = [&](const char* m) { for (int i = 0; i < np; i++) if (!strcasecmp(pd[i].mac, m)) return true; return false; };
    for (const Named& r : rem) {
      if (!macSet(r.mac)) continue;
      char m[18];
      macText(r.mac, m);
      for (char* c = m; *c; c++) *c = (char)toupper((unsigned char)*c);
      if (listed(m)) continue;
      addOne(nullptr, m, strcasecmp(r.name, m) ? r.name : "", false);
    }
    if (tset && !listed(tm)) {
      bool inRem = false;
      for (const Named& r : rem) { char m[18]; macText(r.mac, m); inRem = inRem || (macSet(r.mac) && !strcasecmp(m, tm)); }
      if (!inRem) addOne(nullptr, tm, pn, false);
    }
    return 200;
  }
  // (1.15.1) Connect now on a paired device (the speaker off and on again, BlueZ not reconnecting by itself), in the
  // background: the status says which one is connecting and how it ended. A device BlueZ lost the pairing of is paired
  // again (it must be in pairing mode).
  if (!strcmp(n, "bt_connect") || !strcmp(n, "bt_disconnect")) {
    uint8_t mac[6];
    if (!parseMac(in["mac"] | "", mac) || !macSet(mac)) { err = "mac: aa:bb:cc:dd:ee:ff"; return 400; }
    char m[18];
    macText(mac, m);
    for (char* c = m; *c; c++) *c = (char)toupper((unsigned char)*c);   // as BlueZ and the paired list write it
    bool conn = !strcmp(n, "bt_connect");
    bool saveTarget = false;
    {
      Lk l;
      if (lxPairing_) { err = "a pairing runs: wait for it"; return 409; }
      if (lxBusyMac_[0]) { err = "a connect runs: wait for it"; return 409; }
      copyStr(lxBusyMac_, sizeof lxBusyMac_, m);
      copyStr(lxBusyWhat_, sizeof lxBusyWhat_, conn ? "connect" : "disconnect");
      // no speaker chosen yet (paired before, by a phone's app or bluetoothctl): the one connected is the one played to
      if (conn && !macSet(set_.btTarget)) {
        memcpy(set_.btTarget, mac, 6);
        lxPeerUp_ = false;
        lxPeerName_[0] = 0;
        saveTarget = true;
      }
      lxBusyErr_[0] = 0;
      lxBusyErrMac_[0] = 0;
      dirty_ = true;
    }
    if (saveTarget) save();
    std::string sm = m;
    std::thread([this, sm, conn] {
      char why[96] = "";
      bool ok;
      LbtDev d;
      bool known = lbtInfo(sm.c_str(), &d);
      if (conn) {
        if (known && d.paired) {
          ok = lbtConnect(sm.c_str(), 20);
          if (!ok) snprintf(why, sizeof why, "it did not connect: is it on, in range, not connected to a phone?");
        } else {
          ok = lbtPair(sm.c_str(), why, sizeof why);   // the pairing was lost: paired again
        }
      } else {
        ok = lbtDisconnect(sm.c_str());
        if (!ok) snprintf(why, sizeof why, "it is still connected");
      }
      bool got = lbtInfo(sm.c_str(), &d);
      LOGI(MOD, "Bluetooth: %s %s: %s", conn ? "connect" : "disconnect", sm.c_str(), ok ? "done" : why);
      Lk l;
      char tm[18];
      macText(set_.btTarget, tm);
      if (!strcasecmp(tm, sm.c_str())) {
        if (got) lxPeerUp_ = d.connected;
        if (got && d.name[0]) copyStr(lxPeerName_, sizeof lxPeerName_, d.name);
      }
      if (!ok) { copyStr(lxBusyErr_, sizeof lxBusyErr_, why); copyStr(lxBusyErrMac_, sizeof lxBusyErrMac_, sm.c_str()); }
      lxBusyMac_[0] = 0;
      lxBusyWhat_[0] = 0;
      dirty_ = true;
    }).detach();
    out["ok"] = true;
    return 202;
  }
#else
  if (!strncmp(n, "bt_", 3)) { err = "this board has no Bluetooth Classic (I2S audio)"; return 404; }
#endif
  (void)web;
  err = "not found";
  return 404;
}

int Audio::playReq(JsonObjectConst in, JsonObject out, String& err, bool test) {
  Item it;
  memset(&it, 0, sizeof it);
  const char* id = in["id"] | (test ? "test" : "");
  if (!id[0] || strlen(id) >= sizeof it.id) { err = "id: 1-31 characters"; return 400; }
  copyStr(it.id, sizeof it.id, id);
  copyStr(it.title, sizeof it.title, in["title"] | (test ? "Test sound" : ""));
  bool card = false;
  if (!test) {
    const char* url = in["url"] | "";
#if GW_WITH_SDCARD
    if (!strncmp(url, "sd:", 3)) {   // (1.3.0) a file on the microSD card: "sd:/sounds/x.wav"
      char path[sdlogic::PATH_LEN];
      if (!sdlogic::cleanPath(url, path, sizeof path)) { err = "url: sd:/sounds/<name> or sd:/rec/<name> (.wav, .mp3)"; return 400; }
      sdcard::Hold h;
      if (!h.ok()) { err = "no microSD card in the gateway (or it is not FAT32)"; return 409; }
      uint32_t ms = 0;
      const char* bad = soundInfo(path, &ms);
      if (bad) { err = String(path) + ": " + bad; return strcmp(bad, "not on the card") ? 400 : 404; }
      snprintf(it.url, sizeof it.url, "sd:%s", path);
      if (ms && in["len_ms"].isNull()) it.lenMs = ms;
      if (!it.title[0]) copyStr(it.title, sizeof it.title, strrchr(path, '/') + 1);
      card = true;
    }
#endif
    if (!card) {
      Url u;
      const char* why = parseUrl(url, &u);
      if (why) { err = why; return 400; }
      copyStr(it.url, sizeof it.url, url);
      if (!in["tls_sha256"].isNull() && !parsePin(in["tls_sha256"] | "", it.pin)) { err = "tls_sha256: 64 hex digits"; return 400; }
      char rb[224];
      if ((why = streamProblem(u, rb, sizeof rb))) { err = why; return 409; }
    }
  }
  long x;
  it.priority = test ? 1 : 0;
  if (!in["priority"].isNull()) {
    if (!jsonLong(in["priority"], &x) || x < 0 || x > PRIO_MAX) { err = "priority: 0 to 3"; return 400; }
    it.priority = (uint8_t)x;
  }
  it.volume = -1;
  if (!in["volume"].isNull()) {
    if (!jsonLong(in["volume"], &x) || x < 0 || x > 100) { err = "volume: 0 to 100"; return 400; }
    it.volume = (int16_t)x;
  }
  it.loop = 1;
  if (!in["loop"].isNull()) {
    if (!jsonLong(in["loop"], &x) || x == 0 || x < -1 || x > 1000) { err = "loop: 1-1000 plays, or -1 until stopped"; return 400; }
    it.loop = (int32_t)x;
  }
  if (!in["len_ms"].isNull()) {
    if (!jsonLong(in["len_ms"], &x) || x < 0) { err = "len_ms: milliseconds"; return 400; }
    it.lenMs = (uint32_t)x;
  }
  if (test) it.lenMs = testSoundSamples() * 1000u / PLAY_RATE;
  if (!in["until_ms"].isNull()) {
    if (!jsonLong(in["until_ms"], &x) || x < 0 || x > 86400000L) { err = "until_ms: 0 to 86400000"; return 400; }
    it.untilMs = (uint32_t)x;
  }
  if (it.loop == -1 && !it.untilMs) it.untilMs = 600000;   // a sound looping "until stopped" stops after 10 min at most
  {
    Lk l;
    if (const char* pp = playProblem()) { err = pp; return 409; }
    uint8_t at = 0;
    PlayResult r = pl_.play(it, set_.ducking != 0, millis(), &at);
    if (r == P_FULL) { err = "the queue is full (8 waiting)"; return 409; }
    if (r == P_BAD) { err = "bad sound"; return 400; }
    out["ok"] = true;
    out["queued_at"] = at;
    out["state"] = r == P_STARTED ? "playing" : "queued";
    if (r == P_STARTED) {
      g_play.flush();
      applyVolume();
    }
    dirty_ = true;
  }
  if (!ensurePlayTask()) {
    Lk l;
    pl_.stop(it.id, millis());
    err = "no memory for the play task";
    return 503;
  }
  return 200;
}

const char* Audio::playProblem() const {
  if (!roleWantsOut(set_.role)) return "the role does not play (speaker or both)";
#if GW_IS_CORE2
  if (builtin_ && c2micWant_) return "the built-in microphone records now: the built-in speaker waits until it ends";
  if (!builtin_ && !btOk_) return "Bluetooth is not running";
  if (!builtin_ && !macSet(set_.btTarget)) return "no speaker paired: Scan and Pair on the gateway's Audio page";
#elif GW_WITH_BT_CLASSIC
  if (!btOk_) return "Bluetooth is not running";
  if (!macSet(set_.btTarget)) return "no speaker paired: Scan and Pair on the gateway's Audio page";
#else
  if (!i2sOutSet(set_)) return "no amplifier: set its I2S pins (BCLK, LRCLK, DIN) first";
#endif
  return nullptr;
}

#if GW_IS_CORE2
// (1.4.0) The microphone test's recording (g_loop, 16 kHz mono) through the player: "mem:" is never from a request
int Audio::loopPlay(String& err) {
  Item it;
  memset(&it, 0, sizeof it);
  copyStr(it.id, sizeof it.id, "mictest");
  copyStr(it.title, sizeof it.title, "Microphone test");
  copyStr(it.url, sizeof it.url, "mem:");
  it.priority = 1;
  it.volume = -1;
  it.loop = 1;
  it.lenMs = (uint32_t)((uint64_t)g_loopN * 1000u / CAPTURE_RATE);
  {
    Lk l;
    if (const char* pp = playProblem()) { err = pp; return 409; }
    uint8_t at = 0;
    PlayResult r = pl_.play(it, set_.ducking != 0, millis(), &at);
    if (r != P_STARTED && r != P_QUEUED) { err = "the queue is full"; return 409; }
    if (r == P_STARTED) {
      g_play.flush();
      applyVolume();
    }
    dirty_ = true;
  }
  if (!ensurePlayTask()) { err = "no memory for the play task"; return 503; }
  return 0;
}
#endif

// (1.14.0) The siren the M5Stack Core2's screen holds: {"on": true} starts it (priority 3, the highest volume
// allowed, until let go and 10 min at most), {"on": false} stops it.
int Audio::sirenReq(JsonObjectConst in, JsonObject out, String& err) {
  if (!in["on"].isNull() && !in["on"].is<bool>()) { err = "on: true or false"; return 400; }
  bool on = in["on"] | true;
  if (!on) {
    Lk l;
    bool any = pl_.stop("siren", millis());
    dirty_ = true;
    applyVolume();
    if (!pl_.playing()) g_play.flush();
    out["ok"] = true;
    out["stopped"] = any;
    return 200;
  }
  Item it;
  memset(&it, 0, sizeof it);
  copyStr(it.id, sizeof it.id, "siren");
  copyStr(it.title, sizeof it.title, "Siren");
  copyStr(it.url, sizeof it.url, "siren:");   // never from a request: playReq takes only http(s):// URLs
  it.priority = PRIO_MAX;
  it.volume = -1;
  it.loop = -1;
  it.untilMs = 600000;
  {
    Lk l;
    if (const char* pp = playProblem()) { err = pp; return 409; }
    uint8_t at = 0;
    PlayResult r = pl_.play(it, set_.ducking != 0, millis(), &at);
    if (r != P_STARTED && r != P_QUEUED) { err = "the siren could not start"; return 409; }
    if (r == P_STARTED) {
      g_play.flush();
      applyVolume();
    }
    out["ok"] = true;
    out["state"] = r == P_STARTED ? "playing" : "queued";
    dirty_ = true;
  }
  if (!ensurePlayTask()) {
    Lk l;
    pl_.stop(it.id, millis());
    err = "no memory for the play task";
    return 503;
  }
  return 200;
}

int Audio::captureReq(JsonObjectConst in, JsonObject out, String& err, bool monitor, bool cardOnly) {
  Capture c;
  memset(&c, 0, sizeof c);
  long x;
  copyStr(c.id, sizeof c.id, in["id"] | (monitor ? "monitor" : ""));
  if (!c.id[0] || strlen(in["id"] | (monitor ? "monitor" : "")) >= sizeof c.id) { err = "id: 1-31 characters"; return 400; }
  c.live = in["live"] | false;
  c.upload = !monitor && !cardOnly;
#if GW_WITH_SDCARD
  if (!monitor) {   // (1.3.0) to ZIGMon, onto the card, or both (record_to); live listening always to ZIGMon
    sdlogic::RecPlan plan = sdlogic::recPlan((sdlogic::RecTo)recTo_, c.live, cardOnly, sdcard::mounted());
    if (plan.card && sdlogic::cardFull(sdcard::freeBytes(), CAPTURE_RATE * 2)) {
      if (!plan.upload) { err = "the microSD card is full"; return 507; }
      plan.card = false;
      LOGW(MOD, "the microSD card is full: the recording goes to ZIGMon only");
    }
    if (cardOnly && !plan.card) { err = "no microSD card in the gateway (or it is not FAT32)"; return 409; }
    c.upload = plan.upload;
    c.card = plan.card;
    if (c.card) {
      char nm[40];
      sdlogic::recName(nm, sizeof nm, clockSet() ? (int64_t)nowUnix() : 0, (uint32_t)(millis() / 1000));
      snprintf(c.cardPath, sizeof c.cardPath, "/rec/%s", nm);
    }
  }
#else
  (void)cardOnly;
#endif
  if (c.upload) {
    const char* url = in["url"] | "";
    Url u;
    const char* why = parseUrl(url, &u);
    if (why) { err = why; return 400; }
    copyStr(c.url, sizeof c.url, url);
    if (!in["tls_sha256"].isNull() && !parsePin(in["tls_sha256"] | "", c.pin)) { err = "tls_sha256: 64 hex digits"; return 400; }
    char rb[224];
    if ((why = streamProblem(u, rb, sizeof rb))) { err = why; return 409; }
  }
  uint32_t mx = monitor ? MONITOR_MAX_S : c.live ? set_.liveMaxS : set_.recordMaxS;
  c.seconds = monitor ? 10 : cardOnly ? 60 : 30;
  if (!in["seconds"].isNull()) {
    if (!jsonLong(in["seconds"], &x) || x < 1) { err = "seconds: 1 or more"; return 400; }
    c.seconds = (uint32_t)x;
  }
  if (c.seconds > mx) c.seconds = mx;
  bool fromMic = false;
  (void)fromMic;
  {
    Lk l;
#if GW_IS_CORE2
    fromMic = micBuiltin_;
    const char* rp = core2::recordProblem(fromMic ? core2::REC_BUILTIN : core2::REC_BLUETOOTH, set_.role == R_OFF,
                                          roleWantsIn(set_.role), btOk_);
    if (rp) { err = rp; return 409; }
#else
    if (!roleWantsIn(set_.role)) {
      err = caps_.btClassic ? "the role does not listen: set it to headphones (a TV sends its sound here)" : "the role does not record (microphone or both)";
      return 409;
    }
#endif
#if GW_IS_CORE2
#elif GW_WITH_BT_CLASSIC
    if (!btOk_) { err = "Bluetooth is not running"; return 409; }
#else
    if (!i2sInSet(set_)) { err = "no microphone: set its I2S pins (SCK, WS, SD) first"; return 409; }
#endif
    if (capOn_) {
      if (!cap_.upload && !monitor) {
        capStop_ = true;   // a test that runs gives way to ZIGMon's recording
      } else {
        err = "a capture runs already: stop it first";
        return 409;
      }
    }
  }
  if (capTask_) {   // a test that was just told to stop: give it a moment
    for (int i = 0; i < 100 && capTask_; i++) delay(10);
    if (capTask_) { err = "busy: try again"; return 409; }
  }
#if GW_IS_CORE2
  for (int i = 0; i < 100 && c2mic_; i++) delay(10);   // the last recording's microphone lets go of the port
  if (c2mic_) { err = "busy: try again"; return 409; }
#endif
  {
    Lk l;
    c.since = clockSet() ? nowUnix() : 0;
    c.startMs = millis();
    cap_ = c;
    capOn_ = true;
    capStop_ = false;
    capSent_ = capChunks_ = 0;
    g_cap.dropped = 0;
    dirty_ = true;
  }
  if (!startCapTask()) {
    Lk l;
    capOn_ = false;
    err = "no memory for the capture task";
    return 503;
  }
#if GW_IS_CORE2
  if (fromMic && !c2micStart()) {
    captureStop(c.id);
    err = "no memory for the microphone's task";
    return 503;
  }
  out["source"] = fromMic ? "builtin" : "bluetooth";
#endif
  out["ok"] = true;
  out["seconds"] = c.seconds;
  out["rate"] = CAPTURE_RATE;
  if (!monitor) out["to"] = c.upload && c.card ? "both" : c.card ? "sd" : "zigmon";   // (1.3.0)
  if (c.card) out["file"] = c.cardPath;
  return 200;
}

void Audio::captureStop(const char* id) {
  Lk l;
  if (capOn_ && (!id || !*id || !strcmp(id, cap_.id))) capStop_ = true;
}

#if GW_WITH_SDCARD
bool Audio::cardInUseThunk(const char* path) { return g_self && g_self->cardInUse(path); }

// ---- (1.3.0) the microSD card's calls ---------------------------------------------------------------------------
//   GET  sd (the page) / sd_files (ZIGMon): the card's state and its files
//   POST sd_play {path, volume?, priority?}   the file through the player (the module's output)
//   POST sd_delete {path} / sd_rename {path, name}
//   POST sd_upload {name, offset, total, data (base64, at most 4 KB a piece), replace?}; sd_upload_abort
//   POST sd_record {seconds}                  (the page) the microphone onto the card, no ZIGMon
//   POST sd_pick {path}                       (the page) the file the next download ("what": "sdfile") sends
//   POST sd_format {confirm: "FORMAT"}        (the page only) the whole card as FAT32
int Audio::sdCall(const char* n, bool post, JsonObjectConst in, JsonObject out, String& err, bool web) {
  if (!strcmp(n, "sd") || !strcmp(n, "sd_files")) {
    JsonObject c = out["card"].to<JsonObject>();
    sdcard::status(c);
    out["record_to"] = sdlogic::recToName((sdlogic::RecTo)recTo_);
    out["formats"].to<JsonArray>().add("wav");
    out["formats"].as<JsonArray>().add("mp3");
    if (g_up2.f) {
      JsonObject u = out["upload"].to<JsonObject>();
      u["name"] = g_up2.name;
      u["got"] = g_up2.got;
      u["total"] = g_up2.total;
    }
    JsonArray a = out["files"].to<JsonArray>();
    size_t k = listFiles(a, 400);
    out["count"] = (uint32_t)k;
    return 200;
  }
  if (!post) { err = "POST"; return 405; }
  char path[sdlogic::PATH_LEN];
  auto needPath = [&]() -> bool {
    if (sdlogic::cleanPath(in["path"] | "", path, sizeof path)) return true;
    err = "path: /sounds/<name> or /rec/<name> - letters, digits, space - _ . ( ) +, ending .wav or .mp3";
    return false;
  };
  // a file the player or a recording has open is not changed under it
  auto inUse = [&](const char* p) -> bool {
    Lk l;
    const Item* cur = pl_.current();
    if (cur && !strncmp(cur->url, "sd:", 3) && !strcmp(cur->url + 3, p)) return true;
    return capOn_ && cap_.card && !strcmp(cap_.cardPath, p);
  };
  if (!strcmp(n, "sd_play")) {
    if (!needPath()) return 400;
    JsonDocument d(jsonAlloc());
    char id[ID_LEN];
    snprintf(id, sizeof id, "sd-%lu", (unsigned long)(++jobN_));
    d["id"] = id;
    d["url"] = String("sd:") + path;
    d["title"] = String(strrchr(path, '/') + 1);
    for (const char* k : {"volume", "priority", "loop"})
      if (!in[k].isNull()) d[k] = in[k];
    int st = playReq(d.as<JsonObjectConst>(), out, err, false);
    if (st == 200) out["id"] = id;
    return st;
  }
  if (!strcmp(n, "sd_delete")) {
    if (!needPath()) return 400;
    if (inUse(path)) { err = "it plays or records now: stop it first"; return 409; }
    sdcard::Hold h;
    if (!h.ok()) { err = "no microSD card"; return 409; }
    if (!sdcard::remove(path)) { err = "not on the card"; return 404; }
    LOGI(MOD, "%s deleted from the card (%s)", path, web ? "web UI" : "ZIGMon");
    out["ok"] = true;
    return 200;
  }
  if (!strcmp(n, "sd_rename")) {
    if (!needPath()) return 400;
    const char* nn = in["name"] | "";
    if (!sdlogic::validName(nn)) { err = "name: 1-63 letters, digits, space - _ . ( ) +, ending .wav or .mp3"; return 400; }
    if (sdlogic::kindOf(nn) != sdlogic::kindOf(path)) { err = "name: keep its ending (.wav or .mp3)"; return 400; }
    if (inUse(path)) { err = "it plays or records now: stop it first"; return 409; }
    char to[sdlogic::PATH_LEN];
    snprintf(to, sizeof to, "%s/%s", strncmp(path, "/rec/", 5) ? "/sounds" : "/rec", nn);
    sdcard::Hold h;
    if (!h.ok()) { err = "no microSD card"; return 409; }
    if (!strcmp(to, path)) { out["ok"] = true; return 200; }
    if (sdcard::size(to) >= 0) { err = "a file of that name is there already"; return 409; }
    if (sdcard::size(path) < 0) { err = "not on the card"; return 404; }
    if (!sdcard::rename(path, to)) { err = "the card refused the new name"; return 500; }
    out["ok"] = true;
    out["path"] = to;
    return 200;
  }
  if (!strcmp(n, "sd_upload_abort")) {
    if (g_up2.f) upEnd(false, nullptr);
    out["ok"] = true;
    return 200;
  }
  if (!strcmp(n, "sd_upload")) {
    long off = -1, total = -1;
    if (!jsonLong(in["offset"], &off) || off < 0 || !jsonLong(in["total"], &total) || total < 1) {
      err = "offset, total: numbers";
      return 400;
    }
    const char* b64 = in["data"] | "";
    size_t bl = strlen(b64);
    if (bl > 5600) { err = "data: at most 4 KB a piece"; return 413; }
    if (off == 0) {   // a new upload (one at a time: a new one replaces one left half way)
      const char* nm = in["name"] | "";
      if (!sdlogic::validName(nm)) { err = "name: 1-63 letters, digits, space - _ . ( ) +, ending .wav or .mp3"; return 400; }
      if (g_up2.f) upEnd(false, nullptr);
      char to[sdlogic::PATH_LEN];
      snprintf(to, sizeof to, "/sounds/%s", nm);
      sdcard::Hold* h = new sdcard::Hold();
      if (!h->ok()) { delete h; err = "no microSD card in the gateway (or it is not FAT32)"; return 409; }
      if (sdcard::size(to) >= 0 && !(in["replace"] | false)) { delete h; err = "a file of that name is there already"; return 409; }
      if (inUse(to)) { delete h; err = "that file plays now: stop it first"; return 409; }
      if (sdlogic::cardFull(sdcard::freeBytes(), (uint32_t)total)) { delete h; err = "the microSD card has no room for it"; return 507; }
      g_up2.buf = (uint8_t*)bigAlloc(UP_BUF);
      g_up2.f = g_up2.buf ? sdcard::open(UP_TMP, "wb") : nullptr;
      if (!g_up2.f) {
        if (g_up2.buf) bigFree(g_up2.buf);
        g_up2.buf = nullptr;
        delete h;
        err = "the card did not take a new file";
        return 500;
      }
      g_up2.hold = h;
      copyStr(g_up2.name, sizeof g_up2.name, nm);
      g_up2.total = (uint32_t)total;
      g_up2.got = 0;
      g_up2.used = 0;
    }
    if (!g_up2.f) { err = "no upload runs: start again at offset 0"; return 409; }
    if ((uint32_t)off != g_up2.got || (uint32_t)total != g_up2.total) { err = "a piece out of order: start again at offset 0"; return 409; }
    uint8_t* piece = bigScratch<uint8_t, 4200>();   // the gateway lock serialises the calls
    size_t len = 0;
    if (!piece) { err = "no memory"; return 503; }
    if (!backup::b64Decode(b64, bl, piece, 4200, &len) || g_up2.got + len > g_up2.total) {
      upEnd(false, nullptr);
      err = "data: base64 of at most the bytes left";
      return 400;
    }
    if (g_up2.used + len > UP_BUF && !upFlush()) {
      upEnd(false, nullptr);
      err = "the card stopped writing (full, or taken out?)";
      return 500;
    }
    memcpy(g_up2.buf + g_up2.used, piece, len);
    g_up2.used += len;
    g_up2.got += (uint32_t)len;
    upAt_ = millis();
    out["ok"] = true;
    out["got"] = g_up2.got;
    if (g_up2.got == g_up2.total) {
      String e;
      char to[sdlogic::PATH_LEN];
      snprintf(to, sizeof to, "/sounds/%s", g_up2.name);
      upEnd(true, &e);
      if (e.length()) { err = e; return 500; }
      LOGI(MOD, "%s uploaded to the card (%lu bytes)", to, (unsigned long)total);
      uint32_t ms = 0;
      const char* bad = soundInfo(to, &ms);
      out["done"] = true;
      out["path"] = to;
      out["ms"] = ms;
      if (bad) out["warning"] = bad;   // kept, but it will not play: said
    }
    return 200;
  }
  if (!web) { err = "not found"; return 404; }   // the rest: the gateway's own page only
  if (!strcmp(n, "sd_record")) {
    JsonDocument d(jsonAlloc());
    d["id"] = "card";
    if (!in["seconds"].isNull()) d["seconds"] = in["seconds"];
    return captureReq(d.as<JsonObjectConst>(), out, err, false, true);
  }
  if (!strcmp(n, "sd_pick")) {
    if (!needPath()) return 400;
    sdcard::Hold h;
    if (!h.ok() || sdcard::size(path) < 0) { err = "not on the card"; return 404; }
    download::dropUnfetched(&kSdSource);   // an earlier pick's link never fetched: its close() would clear this pick
    copyStr(g_dlPick, sizeof g_dlPick, path);
    out["ok"] = true;
    return 200;
  }
  if (!strcmp(n, "sd_format")) {
    if (!sdlogic::formatConfirmed(in["confirm"] | "")) { err = "confirm: type FORMAT (every file on the card is lost)"; return 400; }
    if (g_up2.f) upEnd(false, nullptr);
    int st = sdcard::format(err);
    if (st) return st;
    LOGW(MOD, "the microSD card is being formatted (FAT32) from the web UI");
    out["ok"] = true;
    out["busy"] = "formatting";
    return 200;
  }
  err = "not found";
  return 404;
}
#endif

void Audio::stopAll() {
  Lk l;
  pl_.stop(nullptr, millis());
  g_play.flush();
  if (capOn_) capStop_ = true;
  applyVolume();
  dirty_ = true;
}

// ---- the play task ----------------------------------------------------------------------------------------------
void playThunk(void*) {
  g_self->playTask();
  vTaskDelete(nullptr);
}

bool Audio::ensurePlayTask() {
  Lk l;
  if (playTask_) return true;
  if (xTaskCreate(playThunk, "gw_audio", TASK_STACK, nullptr, 3, &playTask_) != pdPASS) {
    playTask_ = nullptr;
    return false;
  }
  return true;
}

#if GW_WITH_SDCARD
// (1.3.0) A sound from the microSD card through deliver(samples, n) at PLAY_RATE mono; false (why) when it cannot
// play or a read fails part way (the card taken out), true when it ended or was stopped.
template <class D>
bool Audio::playCard(const Item& it, uint32_t gen, D& deliver, char* why, size_t cap) {
  char path[sdlogic::PATH_LEN];
  if (!sdlogic::cleanPath(it.url, path, sizeof path)) { snprintf(why, cap, "a bad card path"); return false; }
  sdcard::Hold hold;
  if (!hold.ok()) { snprintf(why, cap, "no microSD card in the gateway"); return false; }
  long flen = sdcard::size(path);
  FILE* f = flen >= 0 ? sdcard::open(path, "rb") : nullptr;
  if (!f) { snprintf(why, cap, "%.60s is not on the card", path); return false; }
  constexpr size_t RAW = 4608, MONO = 2304;
  constexpr size_t OUTCAP = MONO * PLAY_RATE / 8000 + 16;   // the most an 8 kHz block becomes at PLAY_RATE
  uint8_t* raw = (uint8_t*)bigAlloc(RAW);
  int16_t* mono = (int16_t*)bigAlloc(MONO * 2);
  int16_t* outb = (int16_t*)bigAlloc(OUTCAP * 2);
  bool ok = raw && mono && outb, stop = false;
  if (!ok) snprintf(why, cap, "no memory for the card's sound");
  Down rs;
  bool same = false;
  uint64_t skipOut = it.offset / 2;   // output samples already played (a ducked play goes on there)
  // n mono samples at the file's rate: resampled, the part played before skipped, out; false = stop
  auto emit = [&](const int16_t* m, size_t n) -> bool {
    const int16_t* p = m;
    size_t k = n;
    if (!same) {
      k = rs.runMono(m, n, outb, OUTCAP);
      p = outb;
    }
    if (skipOut) {
      size_t d = k < skipOut ? k : (size_t)skipOut;
      p += d;
      k -= d;
      skipOut -= d;
    }
    if (!k) return true;
    if (!deliver(p, k)) return false;
    Lk l;
    if (pl_.generation() == gen) pl_.progress((uint32_t)k * 2);
    if (pl_.expired(millis())) {
      pl_.stop(it.id, millis());
      return false;
    }
    return true;
  };
  if (ok && sdlogic::kindOf(path) == sdlogic::K_WAV) {
    size_t n = fread(raw, 1, 512, f);
    sdlogic::WavInfo w;
    const char* bad = sdlogic::wavParse(raw, n, (uint32_t)flen, &w);
    if (bad) {
      ok = false;
      snprintf(why, cap, "%.40s: %.50s", path, bad);
    } else {
      same = w.rate == PLAY_RATE;
      rs.reset(w.rate, PLAY_RATE);
      uint64_t fromFrame = skipOut * w.rate / PLAY_RATE;   // straight to where it stopped
      if (fromFrame * w.align >= w.dataLen) fromFrame = 0;
      skipOut = 0;
      uint32_t left = w.dataLen - (uint32_t)(fromFrame * w.align);
      if (fseek(f, (long)(w.dataAt + fromFrame * w.align), SEEK_SET) != 0) { ok = false; snprintf(why, cap, "the card did not seek"); }
      size_t per = (RAW / w.align < MONO ? RAW / w.align : MONO);
      while (ok && !stop && left) {
        size_t want = per * w.align;
        if (want > left) want = left;
        size_t got = fread(raw, 1, want, f);
        if (got < w.align) {
          ok = false;
          snprintf(why, cap, "the card stopped answering (taken out?)");
          sdcard::ioFailed();
          break;
        }
        size_t frames = got / w.align;
        left -= (uint32_t)(frames * w.align);
        sdlogic::toMono(raw, frames, w, mono);
        stop = !emit(mono, frames);
      }
    }
  } else if (ok) {   // MP3: the core's Helix decoder
    HMP3Decoder dec = MP3InitDecoder();
    int16_t* pcm = (int16_t*)bigAlloc(MAX_NCHAN * MAX_NGRAN * MAX_NSAMP * 2);
    if (!dec || !pcm) {
      ok = false;
      snprintf(why, cap, "no memory for the MP3 decoder");
    } else {
      size_t n = fread(raw, 1, 512, f);
      uint32_t skip = sdlogic::id3Skip(raw, n);
      fseek(f, (long)skip, SEEK_SET);
      size_t have = 0;
      uint8_t* rp = raw;
      bool eof = false, rateSet = false;
      int bad = 0;
      while (ok && !stop) {
        if (have < MAINBUF_SIZE && !eof) {   // the buffer topped up
          memmove(raw, rp, have);
          rp = raw;
          size_t r = fread(raw + have, 1, RAW - have, f);
          if (!r) {
            if (ferror(f)) { ok = false; snprintf(why, cap, "the card stopped answering (taken out?)"); sdcard::ioFailed(); break; }
            eof = true;
          }
          have += r;
        }
        if (!have) break;
        int off = MP3FindSyncWord(rp, (int)have);
        if (off < 0) {
          have = 0;
          if (eof) break;
          continue;
        }
        rp += off;
        have -= (size_t)off;
        unsigned char* ip = rp;
        int left = (int)have;
        int e = MP3Decode(dec, &ip, &left, pcm, 0);
        if (e == ERR_MP3_INDATA_UNDERFLOW || e == ERR_MP3_MAINDATA_UNDERFLOW) {
          if (eof) break;
          if (e == ERR_MP3_MAINDATA_UNDERFLOW) { rp = ip; have = (size_t)left; }
          else if (have >= MAINBUF_SIZE) { rp++; have--; }   // never stuck on a broken frame
          continue;
        }
        if (e < 0) {   // a broken frame: on to the next sync word
          rp++;
          have--;
          if (++bad > 200) { ok = false; snprintf(why, cap, "%.60s: not a playable MP3", path); }
          continue;
        }
        rp = ip;
        have = (size_t)left;
        MP3FrameInfo fi;
        MP3GetLastFrameInfo(dec, &fi);
        if (fi.nChans < 1 || fi.samprate < 8000) continue;
        if (!rateSet) {
          rateSet = true;
          same = (uint32_t)fi.samprate == PLAY_RATE;
          rs.reset((uint32_t)fi.samprate, PLAY_RATE);
        }
        size_t frames = (size_t)(fi.outputSamps / fi.nChans);
        if (frames > MONO) frames = MONO;
        for (size_t i = 0; i < frames; i++)
          mono[i] = fi.nChans == 2 ? (int16_t)(((int32_t)pcm[2 * i] + pcm[2 * i + 1]) / 2) : pcm[i];
        stop = !emit(mono, frames);
      }
    }
    if (dec) MP3FreeDecoder(dec);
    if (pcm) bigFree(pcm);
  }
  fclose(f);
  if (raw) bigFree(raw);
  if (mono) bigFree(mono);
  if (outb) bigFree(outb);
  return ok;
}
#endif

// One sound: its samples to the output, until it ends, fails or what plays changes.
namespace {
// what the stream task hands the output: block until it took them all (or the generation changed)
struct Out {
  Audio* a;
  uint32_t gen;
  bool alive() {
    Lk l;
    return a->pl_.generation() == gen && a->pl_.playing();
  }
};
}  // namespace

#if GW_IS_CORE2
// (1.3.0) the Core2's CPU at full speed while a sound plays or a recording runs (the screen lowers it while dark)
struct CpuBoost {
  CpuBoost() { core2hw::cpuBoost(true); }
  ~CpuBoost() { core2hw::cpuBoost(false); }
};
#endif

void Audio::playTask() {
#if GW_IS_CORE2
  CpuBoost boost;
#endif
  static int16_t* buf = nullptr;     // 1024 samples (2 KB), kept
  if (!buf) buf = (int16_t*)bigAlloc(2048 + 2);
#if GW_WITH_BT_CLASSIC
  g_play.alloc(RING_PLAY);
#endif
  for (;;) {
    Item it;
    uint32_t gen;
    {
      Lk l;
      if (!pl_.playing() || !buf
#if GW_WITH_BT_CLASSIC
          || !g_play.buf
#endif
      ) {
        if (pl_.playing()) { pl_.clear(); copyStr(err_, sizeof err_, "no memory for the sound's buffer"); }
        playTask_ = nullptr;
        dirty_ = true;
        return;
      }
      it = *pl_.current();
      gen = pl_.generation();
      applyVolume();
      dirty_ = true;
    }
    Out o{this, gen};
    char why[96] = "";
    bool ok = true;
#if GW_WITH_BT_CLASSIC
    bool builtin;   // (1.14.0) the Core2's built-in speaker instead of the Bluetooth one
    {
      Lk l;
      builtin = builtin_;
    }
#else
    const bool builtin = true;
#endif
#if GW_IS_LINUX
    if (ok && !lxRouteOut(why, sizeof why)) ok = false;
#endif
#if GW_AUDIO_I2S_OUT
    static int16_t st[2 * 512];
    if (builtin && ok && !i2sOutOpen()) {
      ok = false;
#if GW_IS_LINUX
      snprintf(why, sizeof why, "the sound device did not open: %s", gwLinuxAudioLastError());
#else
      snprintf(why, sizeof why, "the amplifier's I2S did not start");
#endif
    }
#endif
#if GW_WITH_BT_CLASSIC
    if (!builtin) {
      // the speaker: connected and its stream started
      {
        Lk l;
        mediaAsk_ = true;
        nextConnectMs_ = 0;
      }
      uint32_t t0 = millis();
      for (;;) {
        bool up;
        {
          Lk l;
          up = mediaUp_;
        }
        if (up) break;
        if (!o.alive()) break;
        if (millis() - t0 > CONNECT_WAIT_MS) {
          ok = false;
          snprintf(why, sizeof why, "the speaker did not connect (is it on, in range, not connected elsewhere?)");
          break;
        }
        delay(50);
      }
    }
#endif
    auto deliver = [&](const int16_t* s, size_t n) -> bool {
#if GW_AUDIO_I2S_OUT
      if (builtin) {
#if GW_IS_CORE2
        if (c2micWant_) {   // a recording took the I2S port (the microphone's clock is the speaker's WS pin)
          snprintf(why, sizeof why, "a recording took the built-in speaker (it plays again when the recording ends)");
          return false;
        }
#endif
        uint16_t g = g_gain;
        while (n) {
          size_t k = n > 512 ? 512 : n;
          for (size_t i = 0; i < k; i++) st[2 * i] = st[2 * i + 1] = applyGain(s[i], g);
          size_t w = 0;
          if (i2s_channel_write(tx_, st, k * 4, &w, 1000) != ESP_OK) return false;
          s += k;
          n -= k;
          if (!o.alive()) return false;
        }
        return true;
      }
#endif
#if GW_WITH_BT_CLASSIC
      while (n) {
        size_t k = g_play.push(s, n);
        s += k;
        n -= k;
        if (n) {
          if (!o.alive()) return false;
          delay(8);
        }
      }
#endif
      return true;
    };
    if (ok && o.alive()) {
      if (!strcmp(it.url, "siren:")) {
        // (1.14.0) the screen's siren, generated: until it is let go (stopped), 10 min at most
        uint32_t pos = 0, t0 = millis();
        while (o.alive() && millis() - t0 < (it.untilMs ? it.untilMs : 600000u)) {
          size_t k = sirenSound(buf, 1024, pos);
          if (!deliver(buf, k)) break;
          pos += (uint32_t)k;
        }
      } else if (!it.url[0]) {
        // the test sound, generated
        uint32_t pos = 0, total = testSoundSamples();
        while (pos < total && o.alive()) {
          size_t k = testSound(buf, 1024, pos);
          if (!k || !deliver(buf, k)) break;
          pos += (uint32_t)k;
          Lk l;
          if (pl_.generation() == gen) pl_.progress((uint32_t)k * 2);
        }
#if GW_IS_CORE2
      } else if (!strcmp(it.url, "mem:")) {
        // (1.4.0) the microphone test's recording, 16 kHz -> PLAY_RATE
        static int16_t lb[512 * PLAY_RATE / CAPTURE_RATE + 16];
        Down rs;
        rs.reset(CAPTURE_RATE, PLAY_RATE);
        uint32_t pos = 0, total = g_loopN;
        while (pos < total && o.alive() && g_loop) {
          uint32_t n = total - pos > 512 ? 512 : total - pos;
          size_t k = rs.runMono(g_loop + pos, n, lb, sizeof lb / sizeof lb[0]);
          pos += n;
          if (k && !deliver(lb, k)) break;
          Lk l;
          if (pl_.generation() == gen) pl_.progress((uint32_t)k * 2);
        }
#endif
#if GW_WITH_SDCARD
      } else if (!strncmp(it.url, "sd:", 3)) {
        // (1.3.0) a file on the microSD card: WAV or MP3, mono'd and resampled to PLAY_RATE (audio::Down), from where
        // a ducked play stopped (its offset: the bytes at PLAY_RATE already played)
        ok = playCard(it, gen, deliver, why, sizeof why);
#endif
      } else {
        Url u;
        parseUrl(it.url, &u);
        uint8_t key[32];
        Link link;
        if (!keyCopy(key)) {
          ok = false;
          snprintf(why, sizeof why, "not paired with ZIGMon");
        } else if (!link.open(u, it.pin, why, sizeof why)) {
          ok = false;
        } else {
          char sh[400], head[900];
          signedHeaders(key, "GET", u.path, it.id, "", false, nullptr, 0, sh, sizeof sh);
          char range[48] = "";
          if (it.offset) snprintf(range, sizeof range, "Range: bytes=%lu-\r\n", (unsigned long)it.offset);
          int hn = snprintf(head, sizeof head,
                            "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: ZIGMon-Gateway/" GW_FW_VERSION
                            "\r\nAccept: audio/L16;rate=22050;channels=1\r\n%s%sConnection: close\r\n\r\n",
                            u.path, u.host, range, sh);
          secureZero(key, sizeof key);
          char hb[1024];
          size_t got = 0, at = 0;
          int stc = 0;
          long clen = -1;
          bool chunked = false;
          if (hn <= 0 || (size_t)hn >= sizeof head || !link.write(head, (size_t)hn)) {
            ok = false;
            snprintf(why, sizeof why, "could not send the request");
          } else if (!link.readHead(hb, sizeof hb, &got, &stc, &clen, &chunked, &at, 10000)) {
            ok = false;
            snprintf(why, sizeof why, "no answer from ZIGMon");
          } else if (stc != 200 && stc != 206) {
            ok = false;
            snprintf(why, sizeof why, "ZIGMon answered HTTP %d", stc);
          } else {
            // 200 with an offset asked: ZIGMon took no Range - the bytes already played are skipped here
            uint32_t skip = (stc == 200) ? it.offset : 0;
            uint8_t carry = 0;
            bool hasCarry = false;
            auto feed = [&](const uint8_t* p, size_t n) -> bool {
              if (skip) {
                size_t k = n < skip ? n : skip;
                p += k;
                n -= k;
                skip -= (uint32_t)k;
              }
              size_t m = 0;
              uint8_t* dst = (uint8_t*)buf;
              if (hasCarry && n) {
                dst[m++] = carry;
                dst[m++] = *p++;
                n--;
                hasCarry = false;
              }
              memcpy(dst + m, p, n);   // n <= 2046 (the read size)
              m += n;
              if (m & 1) {
                carry = dst[m - 1];
                hasCarry = true;
                m--;
              }
              if (!m) return true;
              if (!deliver(buf, m / 2)) return false;
              Lk l;
              if (pl_.generation() == gen) pl_.progress((uint32_t)m);
              return true;
            };
            bool alive = true;
            // (1.15.3) the body counted against its Content-Length: all of it come is the end of the sound, whether
            // the server then closes cleanly, late or without TLS's close_notify - that read used to fail and the
            // whole sound, played to its end, was reported as "the stream from ZIGMon stalled"
            uint64_t body = 0;
            auto whole = [&]() { return clen >= 0 && !chunked && body >= (uint64_t)clen; };
            if (got > at) { body += got - at; alive = feed((const uint8_t*)hb + at, got - at); }
            uint8_t rb[1536];
            while (alive && o.alive() && !whole()) {
              {
                Lk l;
                if (pl_.expired(millis())) { pl_.stop(it.id, millis()); break; }
              }
              int r = link.read(rb, sizeof rb, 10000);
              if (r == 0) break;   // the end of the sound
              if (r < 0) {
                if (whole()) break;
                ok = false;
                snprintf(why, sizeof why, "the stream from ZIGMon stalled");
                break;
              }
              body += (uint64_t)r;
              alive = feed(rb, (size_t)r);
            }
          }
        }
        link.close();
      }
#if GW_WITH_BT_CLASSIC
      // the end: let the ring drain to the speaker (unless something else plays now)
      if (!builtin) while (g_play.used() && o.alive()) delay(10);
#endif
    }
#if GW_AUDIO_I2S_OUT
    if (builtin) i2sOutClose();
#endif
    {
      Lk l;
      lastSoundMs_ = millis();
      if (pl_.generation() == gen) {
        if (ok) {
          pl_.finished(millis());
          // (1.15.3) a sound from ZIGMon played to its end: an earlier problem with that is over (it stayed on the
          // page as "Last problem" while everything worked)
          if (it.url[0] && err_[0]) { err_[0] = 0; errAt_ = 0; }
        } else {
          pl_.failed(millis());
          copyStr(err_, sizeof err_, why);
          errAt_ = nowUnix();
          LOGW(MOD, "%s: %s", it.id, why);
        }
      }
      applyVolume();
      dirty_ = true;
    }
  }
}

// ---- the capture task --------------------------------------------------------------------------------------------
void capThunk(void*) {
  g_self->capTask();
  vTaskDelete(nullptr);
}

bool Audio::startCapTask() {
  if (!g_cap.alloc(RING_CAP)) return false;
  Lk l;
  if (capTask_) return false;
  g_cap.flush();
  g_capWanted = true;
  if (xTaskCreate(capThunk, "gw_acap", TASK_STACK, nullptr, 3, &capTask_) != pdPASS) {
    capTask_ = nullptr;
    g_capWanted = false;
    return false;
  }
  return true;
}

void Audio::capTask() {
#if GW_IS_CORE2
  CpuBoost boost;
#endif
  Capture c;
  {
    Lk l;
    c = cap_;
  }
  Framer* fr = c.upload ? bigNew<Framer>() : nullptr;
  char why[96] = "";
  bool ok = true;
  uint8_t key[32];
  Link link;
  Url u;
  if (c.upload) {
    parseUrl(c.url, &u);
    if (!fr) { ok = false; snprintf(why, sizeof why, "no memory for the chunks"); }
    else if (!keyCopy(key)) { ok = false; snprintf(why, sizeof why, "not paired with ZIGMon"); }
    else fr->reset();
  }
  int16_t tmp[256];
  Meter meter;
  uint32_t lastLevel = millis();
#if GW_IS_CORE2
  const bool loopRec = !c.upload && !c.card && !strcmp(c.id, "mictest");
#endif
  bool stopByZigmon = false;
#if GW_WITH_SDCARD
  // (1.3.0) onto the card: WAV 16 kHz mono 16 bit, gathered 16 KB at a time, its header patched at the end
  sdcard::Hold* cardHold = nullptr;
  FILE* cf = nullptr;
  uint8_t* cbuf = nullptr;
  size_t cused = 0;
  uint32_t cbytes = 0;
  uint64_t cfree = 0;
  char cwhy[80] = "";
  constexpr size_t CBUF = 16384;
  if (c.card) {
    cardHold = new sdcard::Hold();
    cbuf = cardHold->ok() ? (uint8_t*)bigAlloc(CBUF) : nullptr;
    cf = cbuf ? sdcard::open(c.cardPath, "wb") : nullptr;
    uint8_t hd[sdlogic::WAV_HEAD];
    sdlogic::wavHeader(hd, CAPTURE_RATE, 1, 16, 0);
    if (cf && fwrite(hd, 1, sizeof hd, cf) != sizeof hd) { fclose(cf); cf = nullptr; }
    cfree = sdcard::freeBytes();
    if (!cf) {
      snprintf(cwhy, sizeof cwhy, "could not write %.40s on the microSD card", c.cardPath);
      if (!c.upload) { ok = false; snprintf(why, sizeof why, "%s", cwhy); }
    }
  }
  // the card's part ends (full, or a write failed): said; a recording to the card only stops
  auto cardStop = [&](const char* w) {
    snprintf(cwhy, sizeof cwhy, "%s", w);
    LOGW(MOD, "recording %s: %s", c.id, w);
    if (!c.upload) { ok = false; snprintf(why, sizeof why, "%s", w); }
    if (cf) {
      if (cused) fwrite(cbuf, 1, cused, cf);
      cused = 0;
    }
  };
  bool cardOn = cf != nullptr;
#endif
  // one chunk out: POST, keep-alive, the answer read (it may say stop)
  auto post = [&](bool end) -> bool {
    for (int attempt = 0; attempt < 2; attempt++) {
      if (!link.connected() && !link.open(u, c.pin, why, sizeof why)) continue;
      char seq[12], sh[400], head[900];
      snprintf(seq, sizeof seq, "%lu", (unsigned long)fr->seq());
      signedHeaders(key, "POST", u.path, c.id, seq, end, fr->data(), fr->bytes(), sh, sizeof sh);
      int hn = snprintf(head, sizeof head,
                        "POST %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: ZIGMon-Gateway/" GW_FW_VERSION
                        "\r\nContent-Type: audio/L16;rate=16000;channels=1\r\nContent-Length: %u\r\n%sX-Zigmon-Seq: %s\r\n%s"
                        "X-Zigmon-Live: %s\r\nConnection: keep-alive\r\n\r\n",
                        u.path, u.host, (unsigned)fr->bytes(), sh, seq, end ? "X-Zigmon-End: 1\r\n" : "", c.live ? "1" : "0");
      if (hn <= 0 || (size_t)hn >= sizeof head) { snprintf(why, sizeof why, "the request does not fit"); return false; }
      if (!link.write(head, (size_t)hn) || (fr->bytes() && !link.write(fr->data(), fr->bytes()))) {
        link.close();
        snprintf(why, sizeof why, "the connection to ZIGMon broke");
        continue;
      }
      char hb[768];
      size_t got = 0, at = 0;
      int st = 0;
      long clen = -1;
      bool chunked = false;
      if (!link.readHead(hb, sizeof hb, &got, &st, &clen, &chunked, &at, 10000)) {
        link.close();
        snprintf(why, sizeof why, "no answer from ZIGMon");
        continue;
      }
      // the answer's body: small JSON (Content-Length), read whole; anything else closes the connection afterwards
      size_t have = got - at;
      if (clen >= 0 && (size_t)clen > have && clen < (long)sizeof hb - 1) {
        while (have < (size_t)clen && at + have < sizeof hb - 1) {
          int r = link.read((uint8_t*)hb + at + have, (size_t)clen - have, 5000);
          if (r <= 0) break;
          have += (size_t)r;
        }
        hb[at + have] = 0;
      }
      bool keep = clen >= 0 && !chunked;
      for (size_t i = 0; i + 17 < at; i++)
        if (headerIs(hb + i, "connection: close")) keep = false;
      if (!keep) link.close();
      if (st >= 300) {
        snprintf(why, sizeof why, "ZIGMon refused the recording (HTTP %d)", st);
        return false;
      }
      if (strstr(hb + at, "\"stop\":true") || strstr(hb + at, "\"stop\": true")) stopByZigmon = true;
      capSent_ += (uint32_t)fr->bytes();
      capChunks_++;
      fr->sent();
      return true;
    }
    return false;
  };
  for (;;) {
    bool stop;
    {
      Lk l;
      stop = capStop_ || !started_;
    }
    if (stop || stopByZigmon || !ok) break;
    if (millis() - c.startMs >= c.seconds * 1000u) break;
    size_t n = g_cap.pop(tmp, sizeof tmp / sizeof tmp[0]);
    if (!n) {
      delay(10);
      continue;
    }
    meter.feed(tmp, n);
#if GW_IS_CORE2
    if (loopRec && g_loop && g_loopN < g_loopCap) {   // (1.4.0) the microphone test: kept for the playback
      uint32_t room = g_loopCap - g_loopN, k = n < room ? (uint32_t)n : room;
      memcpy(g_loop + g_loopN, tmp, k * 2);
      g_loopN = g_loopN + k;
    }
#endif
    if (millis() - lastLevel >= 250) {
      Lk l;
      g_meter.peakDb10 = meter.take();
      levelDb10_ = g_meter.peakDb10;
      levelAt_ = millis();
      levelDirty_ = true;
      lastLevel = millis();
    }
#if GW_WITH_SDCARD
    if (cardOn) {
      size_t nb = n * 2;
      if (cused + nb > CBUF) {
        if (fwrite(cbuf, 1, cused, cf) != cused) {
          sdcard::ioFailed();
          cardOn = false;
          cardStop("the microSD card stopped writing (taken out?)");
        }
        cused = 0;
      }
      if (cardOn) {
        memcpy(cbuf + cused, tmp, nb);
        cused += nb;
        cbytes += (uint32_t)nb;
        if (sdlogic::cardFull(cfree > cbytes ? cfree - cbytes : 0, (uint32_t)CBUF)) {
          cardOn = false;
          cardStop("the microSD card is full: the recording on it stopped");
        }
      }
    }
#endif
    if (!c.upload) continue;
    size_t off = 0;
    while (off < n && ok) {
      off += fr->add(tmp + off, n - off);
      if (fr->ready() && !post(false)) ok = false;
    }
  }
  if (c.upload && ok && fr) {
    if (!post(true)) ok = false;   // the last one: the rest, X-Zigmon-End: 1
  }
  link.close();
  if (c.upload) secureZero(key, sizeof key);
#if GW_WITH_SDCARD
  if (cf) {   // the rest, the header's lengths, closed: a whole WAV
    if (cused && fwrite(cbuf, 1, cused, cf) != cused) cbytes -= (uint32_t)cused;
    uint8_t hd[sdlogic::WAV_HEAD];
    sdlogic::wavHeader(hd, CAPTURE_RATE, 1, 16, cbytes);
    bool w = fseek(cf, 0, SEEK_SET) == 0 && fwrite(hd, 1, sizeof hd, cf) == sizeof hd;
    w = fclose(cf) == 0 && w;
    if (!w) sdcard::ioFailed();
    sdcard::changed();
    LOGI(MOD, "recording %s: %s on the card, %lu s", c.id, c.cardPath, (unsigned long)(cbytes / (CAPTURE_RATE * 2)));
  }
  if (cbuf) bigFree(cbuf);
  delete cardHold;
  if (cwhy[0] && c.upload) {
    Lk l;
    copyStr(err_, sizeof err_, cwhy);
    errAt_ = nowUnix();
  }
#endif
  if (fr) {
    fr->~Framer();
    bigFree(fr);
  }
  {
    Lk l;
    g_capWanted = false;
    capOn_ = false;
    capTask_ = nullptr;
    dirty_ = true;
#if GW_IS_CORE2
    if (loopRec && ok && g_loopN >= CAPTURE_RATE / 10) loopReady_ = true;   // played back once the microphone let go
#endif
    if (!ok) {
      copyStr(err_, sizeof err_, why);
      errAt_ = nowUnix();
      LOGW(MOD, "recording %s: %s", c.id, why);
    } else if (c.upload) {
      LOGI(MOD, "recording %s: %lu bytes in %lu chunks", c.id, (unsigned long)capSent_, (unsigned long)capChunks_);
    }
  }
}

// ---- loop: the entities, the reconnects, the role, the pins -----------------------------------------------------------
// (1.15.9) Bluetooth Classic started when the settings want it, after the network and HTTPS have taken their internal
// RAM, and only when there is room left for it - else the audio runs without it and says why (it used to start at
// the module's start and, on a Core2, the network then ran out of RAM: abort, a restart loop)
void Audio::btMaybeStart() {
#if GW_WITH_BT_CLASSIC
  bool want = btNeeded(set_.role, GW_IS_CORE2 != 0, builtin_, micBuiltin_);   // the settings may have changed
  if (want && !btWant_) btTried_ = false;                                     // newly wanted: tried again
  btWant_ = want;
  if (!want && errBt_) {   // (1.4.0) why Bluetooth did not start no longer applies: not shown as the last problem
    Lk l;
    err_[0] = 0;
    errAt_ = 0;
    errBt_ = false;
    dirty_ = true;
  }
  if (btOk_ && btUpAt_ && btTrySettled(btUpAt_, millis())) {   // (1.3.0) 90 s up, alive: the net cleared
    btUpAt_ = 0;
    btTrySet(BTTRY_IDLE);
    memLine("Bluetooth Classic ran 90 s");
  }
  if (!btWant_ || btOk_ || btTried_ || !signal::httpsUp() || millis() < 8000) return;
  btTried_ = true;
  if (btBlocked_) {
    const char* t = "Bluetooth Classic stopped the gateway last time (out of internal RAM): it stays off until you choose "
                    "it again (the Bluetooth speaker or the Bluetooth link in the settings)";
    LOGW(MOD, "%s", t);
    lastError(t, true);
    return;
  }
  if (btMemReleased(BT_MODE_CLASSIC_BT)) {   // (1.15.10) its memory given back at the start (no Bluetooth wanted then)
    const char* t = "Bluetooth needs a restart: its memory was given to the gateway at the start (nothing wanted "
                    "Bluetooth then) - restart the gateway to use it";
    LOGW(MOD, "%s", t);
    lastError(t, true);
    return;
  }
  size_t fr = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  size_t lb = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  bool ps = havePsram();
  if (!btRoom(fr, lb, ps)) {
    char t[220];
    size_t need = ps ? btNeedPsram().total() : BT_CLASSIC_NEED, blk = ps ? btNeedPsram().block() : BT_CLASSIC_BLOCK;
    snprintf(t, sizeof t, "not enough internal RAM for Bluetooth Classic: %u KB free (largest %u KB), it needs %u KB (a "
             "piece of %u KB) - the built-in speaker and microphone work without it", (unsigned)(fr / 1024),
             (unsigned)(lb / 1024), (unsigned)(need / 1024), (unsigned)(blk / 1024));
    LOGW(MOD, "%s", t);
    lastError(t, true);
    return;
  }
  // (1.3.0) what Bluetooth takes, measured: before, after it came up, after the first A2DP connection
  memLine("before Bluetooth Classic", &btBeforeInt_, &btBeforePs_);
  btTrySet(BTTRY_RUNNING);   // cleared 90 s after it came up with the gateway alive
  if (!btUp()) {
    btTrySet(BTTRY_IDLE);    // it failed without taking the gateway down: no reason to keep it off
    lastError("Bluetooth did not start (see the log)", true);
    return;
  }
  btUpAt_ = millis() | 1;
  {
    size_t ai, ap;
    memLine("after Bluetooth Classic", &ai, &ap);
    LOGI(MOD, "Bluetooth Classic up: took %d KB internal, %d KB PSRAM", (int)((long)(btBeforeInt_ - ai) / 1024),
         (int)((long)(btBeforePs_ - ap) / 1024));
  }
#endif
}

void Audio::loop() {
  if (!started_) return;
  btMaybeStart();
  const uint32_t now = millis();
#if GW_IS_CORE2
  if (loopReady_ && !c2mic_ && !capTask_) {   // (1.4.0) the microphone test: its recording played back
    loopReady_ = false;
    String e;
    if (loopPlay(e)) lastError((String("the microphone test's playback: ") + e).c_str());
  }
#endif
#if GW_WITH_SDCARD
  if (g_up2.f && now - upAt_ > 60000) {   // (1.3.0) an upload the page left: its piece of the card freed
    LOGW(MOD, "the upload of %s stopped coming: dropped", g_up2.name);
    upEnd(false, nullptr);
  }
#endif
  bool emit[N_ENT] = {false};
  bool saveN = false;
  Named namesOut[NAMES_MAX];
  {
    Lk l;
    if (emitAll_) {
      for (bool& e : emit) e = true;
      emitAll_ = false;
    }
    if (dirty_) {
      emit[E_STATE] = emit[E_PLAYING] = emit[E_CAPTURING] = true;
      dirty_ = false;
    }
    if (volDirty_) {
      emit[E_VOLUME] = true;
      volDirty_ = false;
    }
    if (levelDirty_ && now - levelAt_ < 2000) {
      static uint32_t lastEmit = 0;
      static int16_t lastDb = -960;
      // the entity at most every 5 s (every second while recording), and only when it moved by 1 dB
      if ((now - lastEmit >= (capOn_ ? 1000u : 5000u)) && abs(levelDb10_ - lastDb) >= 10) {
        emit[E_LEVEL] = true;
        lastEmit = now;
        lastDb = levelDb10_;
      }
      levelDirty_ = false;
    }
    if (namesDirty_) {
      namesDirty_ = false;
      memcpy(namesOut, names_, sizeof names_);
      saveN = true;
    }
  }
  if (saveN) saveNames(namesOut);
#if GW_WITH_BT_CLASSIC
  if (btOk_) {
    if (roleChange_) {
      roleChange_ = false;
      btApplyRole(false);
    }
    if (nameChange_) {
      nameChange_ = false;
      btName();
    }
    bool wantConnect = false, wantMedia = false, wantSuspend = false;
    uint8_t avrc = 0xFF;
    {
      Lk l;
      // (1.16.3) an inquiry whose end never came (the Pico's radio busy with BLE scans): ended here, its names read -
      // the page waited at "1 s" for good
      if (scanning_ && scanStartMs_ && now - scanStartMs_ > 10240 + 6000) {
        LOGW(MOD, "the Bluetooth scan did not end by itself: ended after %lu s", (unsigned long)((now - scanStartMs_) / 1000));
        esp_bt_gap_cancel_discovery();
        scanning_ = false;
        nameNext(0);
        dirty_ = true;
      }
      if (naming_ && now - nameAskMs_ > NAME_WAIT_MS) {   // (1.4.0) a device that never answered: the next one
        if (nameIdx_ < nFound_ && !found_[nameIdx_].name[0]) copyStr(found_[nameIdx_].name, sizeof found_[nameIdx_].name, "(no name)");
        nameNext(nameIdx_ + 1);
        dirty_ = true;
      }
      if (set_.role == R_SPEAKER && macSet(set_.btTarget) && !linkUp_ && !linking_ && !scanning_ && !naming_ &&
          (int32_t)(now - nextConnectMs_) >= 0) {
        wantConnect = true;
      }
      if (set_.role == R_SPEAKER && linkUp_ && mediaAsk_ && !mediaUp_) wantMedia = true;
      if (set_.role == R_SPEAKER && linkUp_ && mediaUp_ && !pl_.playing() && now - lastSoundMs_ > IDLE_SUSPEND_MS) wantSuspend = true;
      if (pendingAvrc_ != 0xFF && avrcUp_ && absVol_ && pendingAvrc_ != avrcVolSent_) avrc = pendingAvrc_;
      pendingAvrc_ = 0xFF;
    }
    if (wantConnect) btConnect();
    if (wantMedia) btMedia(true);
    if (wantSuspend) btMedia(false);
    if (avrc != 0xFF) {
      static uint8_t tl = 0;
      tl = (uint8_t)((tl + 1) & 0x0F);
      if (esp_avrc_ct_send_set_absolute_volume_cmd(tl, avrc) == ESP_OK) avrcVolSent_ = avrc;
    }
  }
#else
#if GW_IS_LINUX
  // the speaker's state from BlueZ every 15 s, off the loop (bluetoothctl takes a moment)
  if (macSet(set_.btTarget) && !lxRefreshing_ && !lxPairing_ && (!lxRefreshMs_ || now - lxRefreshMs_ > 15000)) {
    lxRefreshMs_ = now;
    lxRefreshing_ = true;
    char m[18];
    macText(set_.btTarget, m);
    std::string sm = m;
    std::thread([this, sm] {
      LbtDev d;
      bool got = lbtInfo(sm.c_str(), &d);
      Lk l;
      bool was = lxPeerUp_;
      // (1.15.1) only an answer changes it: a look that timed out (a busy chip) said nothing about the speaker - it
      // used to read as "not connected" while the speaker played (the module's dot amber, ZIGMon's strip wrong)
      if (got) lxPeerUp_ = d.connected;
      else LOGD(MOD, "Bluetooth: the speaker's state did not come in time: kept (%s)", was ? "connected" : "not connected");
      if (got && d.name[0]) copyStr(lxPeerName_, sizeof lxPeerName_, d.name);
      if (was != lxPeerUp_) dirty_ = true;
      lxRefreshing_ = false;
    }).detach();
  }
#endif
  if (pinsChange_ || roleChange_) {
    pinsChange_ = roleChange_ = false;
    // the microphone's task follows the pins and the role
    if (micTask_) {
      micStop_ = true;
      for (int i = 0; i < 100 && micTask_; i++) delay(10);
    }
  }
  bool wantMic;
  {
    Lk l;
    wantMic = roleWantsIn(set_.role) && i2sInSet(set_);
  }
  if (wantMic && !micTask_) {
    static uint32_t lastTry = 0;
    if (!lastTry || now - lastTry > 10000) {
      lastTry = now;
      startMicTask();
    }
  }
#endif
  // an entity's event only when what it says changed (its state as JSON), never more than every 250 ms: a play tick
  // marks several dirty at once, many times a second (all at once on a start: emitAll)
  static uint32_t lastSig[N_ENT] = {0};
  static uint32_t lastAt[N_ENT] = {0};
  static bool held[N_ENT] = {false};
  for (int i = 0; i < N_ENT; i++) {
    if (i == E_STOP) continue;
    if (!emit[i] && !held[i]) continue;
    if (now - lastAt[i] < 250 && lastAt[i]) { held[i] = true; continue; }   // sent again once the 250 ms are over
    held[i] = false;
    JsonDocument d(jsonAlloc());
    {
      Guard g;
      stateOf(kEnt[i], d.to<JsonObject>());
    }
    String body;
    serializeJson(d, body);
    uint32_t sig = 2166136261u;
    for (size_t k = 0; k < body.length(); k++) sig = (sig ^ (uint8_t)body[k]) * 16777619u;
    if (sig == lastSig[i] && lastAt[i]) continue;
    lastSig[i] = sig;
    lastAt[i] = now ? now : 1;
    events::emitEntity(kEnt[i], "state");
  }
}

bool Audio::cliCommand(Print& p, int argc, char** argv) {
  const char* sub = argc >= 2 ? argv[1] : "info";
  if (!strcmp(sub, "info")) {
    JsonDocument d(jsonAlloc());
    statusOut(d.to<JsonObject>());
    serializeJsonPretty(d, p);
    p.println();
#if GW_WITH_BT_CLASSIC
    Lk l;
    char m[18];
    for (size_t i = 0; i < nFound_; i++) {
      macText(found_[i].mac, m);
      p.printf("  found %s  %4d dBm  cod %06lx  %s\n", m, found_[i].rssi, (unsigned long)found_[i].cod, found_[i].name);
    }
#endif
    return true;
  }
  JsonDocument in(jsonAlloc()), out(jsonAlloc());
  String err;
  int st = 404;
  if (!strcmp(sub, "test")) st = call("test", true, in.as<JsonObjectConst>(), out.to<JsonObject>(), err, true);
  else if (!strcmp(sub, "stop")) st = call("stop", true, in.as<JsonObjectConst>(), out.to<JsonObject>(), err, true);
  else if (!strcmp(sub, "volume") && argc == 3) {
    in["volume"] = atoi(argv[2]);
    st = call("volume", true, in.as<JsonObjectConst>(), out.to<JsonObject>(), err, true);
  }
#if GW_WITH_BT_CLASSIC
  else if (!strcmp(sub, "scan")) st = call("bt_scan", true, in.as<JsonObjectConst>(), out.to<JsonObject>(), err, true);
  else if ((!strcmp(sub, "pair") || !strcmp(sub, "forget")) && argc == 3) {
    in["mac"] = argv[2];
    st = call(!strcmp(sub, "pair") ? "bt_pair" : "bt_forget", true, in.as<JsonObjectConst>(), out.to<JsonObject>(), err, true);
  }
#endif
  else return false;
  if (st >= 400) p.println(err);
  else {
    serializeJson(out, p);
    p.println();
  }
  return true;
}

// =================================================================================================================
#if GW_WITH_BT_CLASSIC
// ---- Bluetooth Classic (Bluedroid) --------------------------------------------------------------------------------
void gapCb(esp_bt_gap_cb_event_t ev, esp_bt_gap_cb_param_t* p) { if (g_self) g_self->onGap(ev, p); }
void a2dCb(esp_a2d_cb_event_t ev, esp_a2d_cb_param_t* p) { if (g_self) g_self->onA2d(ev, p); }
void avrcCb(esp_avrc_ct_cb_event_t ev, esp_avrc_ct_cb_param_t* p) { if (g_self) g_self->onAvrc(ev, p); }
void sinkCb(const uint8_t* buf, uint32_t len) { if (g_self) g_self->onSink(buf, len); }

// The A2DP source asks for len bytes of 44.1 kHz stereo s16 (on Bluedroid's task, every few ms): from the ring,
// upsampled; silence when it runs dry. No lock.
int32_t srcCb(uint8_t* data, int32_t len) {
  if (!data || len <= 0) return 0;
  int16_t* out = (int16_t*)data;
  size_t frames = (size_t)len / 4;
  size_t want = frames / 2;               // 2 output frames per input sample
  static int16_t in[256];
  size_t done = 0;                         // frames written
  uint16_t g = g_gain;
  while (want) {
    size_t k = want > 256 ? 256 : want;
    size_t got = g_play.pop(in, k);
    if (!got) break;
    g_up.run(in, got, out + done * 2, g);
    done += 2 * got;
    want -= got;
  }
  if (done < frames) memset(out + done * 2, 0, (frames - done) * 4);
  return (int32_t)(frames * 4);
}

void Audio::onSink(const uint8_t* buf, uint32_t len) {
  // the TV's sound: 16-bit stereo at sinkRate_ -> 16 kHz mono into the capture ring, and the level
  static int16_t tmp[512];
  const int16_t* st = (const int16_t*)buf;
  size_t frames = len / 4;
  static uint32_t lastLevel = 0;
  static Meter m;
  while (frames) {
    size_t k = frames > 1024 ? 1024 : frames;    // 1024 frames at 44.1 kHz give 372 samples
    size_t n = g_down.run(st, k, tmp, sizeof tmp / sizeof tmp[0]);
    st += 2 * k;
    frames -= k;
    m.feed(tmp, n);
    if (g_capWanted && !g_capFromMic) {
      size_t w = g_cap.push(tmp, n);
      if (w < n) g_cap.dropped = g_cap.dropped + (uint32_t)(n - w);
    }
  }
  uint32_t now = millis();
  if (now - lastLevel >= 250 && !g_capWanted) {
    // nobody records: the level of the TV's sound still updates the meter (the capture task does it while it runs)
    lastLevel = now;
    if (xSemaphoreTake(g_mx, 0) == pdTRUE) {
      levelDb10_ = m.take();
      levelAt_ = now;
      levelDirty_ = true;
      xSemaphoreGive(g_mx);
    }
  }
}

bool Audio::btUp() {
  if (btOk_) return true;
  net::bleStarting();   // Wi-Fi modem sleep: the radio is shared (coexistence)
  btMemRelease(BT_MODE_BLE);   // only Classic here: BLE's controller memory back to the heap (a no-op when done at boot)
  esp_err_t e;
  if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE) {
    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    cfg.mode = ESP_BT_MODE_CLASSIC_BT;
    if ((e = esp_bt_controller_init(&cfg)) != ESP_OK) { LOGE(MOD, "BT controller init: %s", esp_err_to_name(e)); return false; }
  }
  if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED &&
      (e = esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT)) != ESP_OK) {
    LOGE(MOD, "BT controller enable: %s", esp_err_to_name(e));
    return false;
  }
  if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_UNINITIALIZED && (e = esp_bluedroid_init()) != ESP_OK) {
    LOGE(MOD, "Bluedroid init: %s", esp_err_to_name(e));
    return false;
  }
  if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_INITIALIZED && (e = esp_bluedroid_enable()) != ESP_OK) {
    LOGE(MOD, "Bluedroid enable: %s", esp_err_to_name(e));
    return false;
  }
  esp_bt_gap_register_callback(gapCb);
  // Secure Simple Pairing, "just works" (no display, no keyboard); legacy devices get the PIN
  esp_bt_sp_param_t pt = ESP_BT_SP_IOCAP_MODE;
  esp_bt_io_cap_t io = ESP_BT_IO_CAP_NONE;
  esp_bt_gap_set_security_param(pt, &io, sizeof io);
  btName();
  // AVRCP first (the A2DP profiles look for it), then the role's A2DP
  esp_avrc_ct_init();
  esp_avrc_ct_register_callback(avrcCb);
  esp_a2d_register_callback(a2dCb);
  btOk_ = true;
  btApplyRole(true);
  LOGI(MOD, "Bluetooth Classic up (%u KB of internal RAM free)",
       (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024));
  return true;
}

void Audio::btName() {
  char n[48];
  {
    Lk l;
    if (set_.btName[0]) copyStr(n, sizeof n, set_.btName);
    else snprintf(n, sizeof n, "%.32s Audio", config::net().name);
    n[32] = 0;
  }
  esp_bt_gap_set_device_name(n);
  esp_bt_pin_code_t pin;
  uint8_t pl;
  {
    Lk l;
    pl = (uint8_t)strlen(set_.btPin);
    memcpy(pin, set_.btPin, pl);
  }
  esp_bt_gap_set_pin(ESP_BT_PIN_TYPE_FIXED, pl, pin);
}

// The role's A2DP profile: the source (a speaker) or the sink (a TV sends here); the other one let go.
void Audio::btApplyRole(bool first) {
  uint8_t role;
  {
    Lk l;
    role = set_.role;
    if (linkUp_) {
      if (srcInit_) esp_a2d_source_disconnect(peer_);
      if (sinkInit_) esp_a2d_sink_disconnect(peer_);
    }
  }
  if (!first && (linkUp_ || linking_)) delay(600);
  if (srcInit_ && role != R_SPEAKER) {
    esp_a2d_source_deinit();
    srcInit_ = false;
    delay(200);
  }
  if (sinkInit_ && role != R_HEADPHONES) {
    esp_a2d_sink_deinit();
    sinkInit_ = false;
    delay(200);
  }
  if (role == R_SPEAKER && !srcInit_) {
    esp_a2d_source_register_data_callback(srcCb);
    if (esp_a2d_source_init() == ESP_OK) srcInit_ = true;
    else lastError("the A2DP source did not start");
    // connectable for the paired speaker reconnecting by itself; not visible to others
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
  } else if (role == R_HEADPHONES && !sinkInit_) {
    esp_a2d_sink_register_data_callback(sinkCb);
    if (esp_a2d_sink_init() == ESP_OK) sinkInit_ = true;
    else lastError("the A2DP sink did not start");
    // a pair of headphones, visible to a TV's Bluetooth list
    esp_bt_cod_t cod;
    memset(&cod, 0, sizeof cod);
    cod.major = ESP_BT_COD_MAJOR_DEV_AV;
    cod.minor = 0x06;   // headphones
    cod.service = ESP_BT_COD_SRVC_AUDIO | ESP_BT_COD_SRVC_RENDERING;
    esp_bt_gap_set_cod(cod, ESP_BT_INIT_COD);
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
  } else if (role == R_OFF) {
    esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
  }
  g_down.reset(sinkRate_);
  g_up.reset();
  {
    Lk l;
    nextConnectMs_ = millis() + 1500;
    connectGapS_ = RECONNECT_MIN_S;
    dirty_ = true;
  }
  if (!first) LOGI(MOD, "role: %s", roleName(role));
}

void Audio::btConnect() {
  uint8_t mac[6];
  {
    Lk l;
    if (!srcInit_ || !macSet(set_.btTarget) || linkUp_ || linking_) return;
    memcpy(mac, set_.btTarget, 6);
    memcpy(peer_, mac, 6);
    copyStr(peerName_, sizeof peerName_, nameOf(mac));
    linking_ = true;
    // the next try: later and later while the speaker stays off (a play asks again at once)
    nextConnectMs_ = millis() + connectGapS_ * 1000u;
    connectGapS_ = connectGapS_ * 2 > RECONNECT_MAX_S ? RECONNECT_MAX_S : connectGapS_ * 2;
    dirty_ = true;
  }
  if (esp_a2d_source_connect(mac) != ESP_OK) {
    Lk l;
    linking_ = false;
  }
}

void Audio::btMedia(bool on) {
  {
    Lk l;
    if (on) mediaAsk_ = false;
    else lastSoundMs_ = millis();   // asked once: wait another idle period before asking again
  }
  esp_a2d_media_ctrl(on ? ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY : ESP_A2D_MEDIA_CTRL_SUSPEND);
}

void Audio::pairedOut(JsonArray a) {
  int n = esp_bt_gap_get_bond_device_num();
  if (n <= 0) return;
  if (n > 16) n = 16;
  esp_bd_addr_t list[16];
  if (esp_bt_gap_get_bond_device_list(&n, list) != ESP_OK) return;
  Lk l;
  char m[18];
  for (int i = 0; i < n; i++) {
    JsonObject o = a.add<JsonObject>();
    macText(list[i], m);
    o["mac"] = m;
    o["name"] = nameOf(list[i]);
    o["target"] = !memcmp(list[i], set_.btTarget, 6);
    bool conn = linkUp_ && !memcmp(list[i], peer_, 6);
    o["connected"] = conn;
    // (1.15.1) as the Raspberry Pi's list: its state, the bond kept here, its kind from the last scan
    o["bluez"] = true;
    o["state"] = conn ? "connected" : (linking_ && !memcmp(list[i], peer_, 6)) ? "connecting" : "paired";
    o["battery"] = nullptr;
    o["rssi"] = -127;
    o["in_range"] = false;
    o["cod"] = 0;
    for (size_t k = 0; k < nFound_; k++)
      if (!memcmp(found_[k].mac, list[i], 6)) {
        o["rssi"] = found_[k].rssi;
        o["in_range"] = true;
        o["cod"] = found_[k].cod;
        o["audio"] = codAudio(found_[k].cod);
      }
  }
}

// (1.4.0) The next name to read after the inquiry, from `from` on: one at a time (the controller pages each device);
// a device that does not answer within NAME_WAIT_MS is "(no name)" (loop()). g_mx held.
void Audio::nameNext(size_t from) {
  for (size_t i = from; i < nFound_; i++) {
    if (found_[i].name[0]) continue;
    if (esp_bt_gap_read_remote_name(found_[i].mac) == ESP_OK) {
      naming_ = true;
      nameIdx_ = i;
      nameAskMs_ = millis() | 1;
      return;
    }
    copyStr(found_[i].name, sizeof found_[i].name, "(no name)");
  }
  naming_ = false;
}

void Audio::onGap(esp_bt_gap_cb_event_t ev, esp_bt_gap_cb_param_t* p) {
  switch (ev) {
    case ESP_BT_GAP_DISC_RES_EVT: {
      Found f;
      memset(&f, 0, sizeof f);
      memcpy(f.mac, p->disc_res.bda, 6);
      f.rssi = -127;
      for (int i = 0; i < p->disc_res.num_prop; i++) {
        esp_bt_gap_dev_prop_t& pr = p->disc_res.prop[i];
        if (pr.type == ESP_BT_GAP_DEV_PROP_COD && pr.len >= 4) memcpy(&f.cod, pr.val, 4);
        else if (pr.type == ESP_BT_GAP_DEV_PROP_RSSI && pr.len >= 1) f.rssi = *(int8_t*)pr.val;
        else if (pr.type == ESP_BT_GAP_DEV_PROP_BDNAME && pr.len > 0) {
          size_t k = (size_t)pr.len < sizeof f.name - 1 ? (size_t)pr.len : sizeof f.name - 1;
          memcpy(f.name, pr.val, k);
          f.name[k] = 0;
        } else if (pr.type == ESP_BT_GAP_DEV_PROP_EIR && !f.name[0]) {
          uint8_t l = 0;
          uint8_t* nm = esp_bt_gap_resolve_eir_data((uint8_t*)pr.val, ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &l);
          if (!nm) nm = esp_bt_gap_resolve_eir_data((uint8_t*)pr.val, ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &l);
          if (nm && l) {
            size_t k = l < sizeof f.name - 1 ? l : sizeof f.name - 1;
            memcpy(f.name, nm, k);
            f.name[k] = 0;
          }
        }
      }
      for (char* c = f.name; *c; c++)
        if ((unsigned char)*c < 0x20 || *c == '"' || *c == '\\') *c = '?';
      Lk l;
      for (size_t i = 0; i < nFound_; i++)
        if (!memcmp(found_[i].mac, f.mac, 6)) {
          if (f.name[0]) copyStr(found_[i].name, sizeof found_[i].name, f.name);
          if (f.rssi != -127) found_[i].rssi = f.rssi;
          if (f.cod) found_[i].cod = f.cod;
          return;
        }
      if (nFound_ < SCAN_MAX) found_[nFound_++] = f;
      break;
    }
    case ESP_BT_GAP_DISC_STATE_CHANGED_EVT: {
      Lk l;
      bool was = scanning_;
      scanning_ = p->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STARTED;
      // names not heard in the scan: asked one by one (the answers come as READ_REMOTE_NAME)
      if (!scanning_ && was) nameNext(0);
      dirty_ = true;
      break;
    }
    case ESP_BT_GAP_READ_REMOTE_NAME_EVT: {
      Lk l;
      size_t at = SIZE_MAX;
      for (size_t i = 0; i < nFound_; i++)
        if (!memcmp(found_[i].mac, p->read_rmt_name.bda, 6)) {
          at = i;
          if (p->read_rmt_name.stat == ESP_BT_STATUS_SUCCESS && p->read_rmt_name.rmt_name[0]) {
            copyStr(found_[i].name, sizeof found_[i].name, (const char*)p->read_rmt_name.rmt_name);
            for (char* c = found_[i].name; *c; c++)
              if ((unsigned char)*c < 0x20 || *c == '"' || *c == '\\') *c = '?';
          } else {
            copyStr(found_[i].name, sizeof found_[i].name, "(no name)");
          }
        }
      // (1.4.0) the next one, also when this answer was not the one asked (a page's own read)
      if (naming_ && !scanning_) nameNext(at == SIZE_MAX ? nameIdx_ : at + 1);
      dirty_ = true;
      break;
    }
    case ESP_BT_GAP_AUTH_CMPL_EVT: {
      Lk l;
      if (p->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
        rememberName(p->auth_cmpl.bda, (const char*)p->auth_cmpl.device_name);
        if (!memcmp(p->auth_cmpl.bda, peer_, 6) || !linkUp_)
          copyStr(peerName_, sizeof peerName_, (const char*)p->auth_cmpl.device_name);
        LOGI(MOD, "paired with %s", (const char*)p->auth_cmpl.device_name);
      } else {
        copyStr(err_, sizeof err_, "pairing failed (wrong PIN, or the device refused)");
        errAt_ = nowUnix();
      }
      dirty_ = true;
      break;
    }
    case ESP_BT_GAP_PIN_REQ_EVT: {
      esp_bt_pin_code_t pin;
      uint8_t pl;
      {
        Lk l;
        pl = (uint8_t)strlen(set_.btPin);
        memcpy(pin, set_.btPin, pl);
      }
      esp_bt_gap_pin_reply(p->pin_req.bda, true, pl, pin);
      break;
    }
    case ESP_BT_GAP_CFM_REQ_EVT:
      esp_bt_gap_ssp_confirm_reply(p->cfm_req.bda, true);   // "just works"
      break;
    default: break;
  }
}

void Audio::onA2d(esp_a2d_cb_event_t ev, esp_a2d_cb_param_t* p) {
  switch (ev) {
    case ESP_A2D_CONNECTION_STATE_EVT: {
      Lk l;
      esp_a2d_connection_state_t s = p->conn_stat.state;
      if (s == ESP_A2D_CONNECTION_STATE_CONNECTED) {
        if (!btConnLogged_) {   // (1.3.0) what the first connection took on top
          btConnLogged_ = true;
          size_t fi = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), fp = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
          LOGI(MOD, "the first A2DP connection: since before Bluetooth %d KB internal, %d KB PSRAM taken (%u KB internal free)",
               (int)((long)(btBeforeInt_ - fi) / 1024), (int)((long)(btBeforePs_ - fp) / 1024), (unsigned)(fi / 1024));
        }
        linkUp_ = true;
        linking_ = false;
        memcpy(peer_, p->conn_stat.remote_bda, 6);
        const char* nm = nameOf(peer_);
        if (nm[0]) copyStr(peerName_, sizeof peerName_, nm);
        connectGapS_ = RECONNECT_MIN_S;
        if (pl_.playing()) mediaAsk_ = true;
        // the sink role: the TV connected - keep it out of sight of others meanwhile
        if (set_.role == R_HEADPHONES) esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
        LOGI(MOD, "connected: %s", peerName_[0] ? peerName_ : "a device");
      } else if (s == ESP_A2D_CONNECTION_STATE_CONNECTING) {
        linking_ = true;
      } else if (s == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
        if (linkUp_) LOGI(MOD, "disconnected: %s", peerName_[0] ? peerName_ : "the device");
        linkUp_ = linking_ = mediaUp_ = false;
        absVol_ = avrcUp_ = false;
        avrcVolSent_ = 0xFF;
        g_play.flush();
        if (set_.role == R_HEADPHONES) {
          peerName_[0] = 0;
          esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
        }
      }
      dirty_ = true;
      break;
    }
    case ESP_A2D_AUDIO_STATE_EVT: {
      Lk l;
      mediaUp_ = p->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED;
      if (mediaUp_) lastSoundMs_ = millis();
      dirty_ = true;
      break;
    }
    case ESP_A2D_AUDIO_CFG_EVT: {
      if (p->audio_cfg.mcc.type == ESP_A2D_MCT_SBC) {
        uint8_t sf = p->audio_cfg.mcc.cie.sbc_info.samp_freq;
        uint32_t r = (sf & ESP_A2D_SBC_CIE_SF_48K) ? 48000 : (sf & ESP_A2D_SBC_CIE_SF_32K) ? 32000
                     : (sf & ESP_A2D_SBC_CIE_SF_16K) ? 16000 : 44100;
        sinkRate_ = r;
        g_down.reset(r);
      }
      break;
    }
    case ESP_A2D_MEDIA_CTRL_ACK_EVT: {
      if (p->media_ctrl_stat.cmd == ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY) {
        if (p->media_ctrl_stat.status == ESP_A2D_MEDIA_CTRL_ACK_SUCCESS) esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_START);
        else {
          Lk l;
          mediaAsk_ = true;   // asked again from loop()
        }
      } else if (p->media_ctrl_stat.cmd == ESP_A2D_MEDIA_CTRL_START &&
                 p->media_ctrl_stat.status != ESP_A2D_MEDIA_CTRL_ACK_SUCCESS) {
        Lk l;
        mediaAsk_ = true;
      }
      break;
    }
    default: break;
  }
}

void Audio::onAvrc(esp_avrc_ct_cb_event_t ev, esp_avrc_ct_cb_param_t* p) {
  switch (ev) {
    case ESP_AVRC_CT_CONNECTION_STATE_EVT: {
      {
        Lk l;
        avrcUp_ = p->conn_stat.connected;
        if (!avrcUp_) absVol_ = false;
      }
      if (p->conn_stat.connected) esp_avrc_ct_send_get_rn_capabilities_cmd(1);
      break;
    }
    case ESP_AVRC_CT_GET_RN_CAPABILITIES_RSP_EVT: {
      esp_avrc_rn_evt_cap_mask_t m = p->get_rn_caps_rsp.evt_set;
      bool abs = esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_TEST, &m, ESP_AVRC_RN_VOLUME_CHANGE);
      {
        Lk l;
        absVol_ = abs && set_.role == R_SPEAKER;
        avrcVolSent_ = 0xFF;
        applyVolume();
      }
      if (abs) esp_avrc_ct_send_register_notification_cmd(2, ESP_AVRC_RN_VOLUME_CHANGE, 0);
      break;
    }
    case ESP_AVRC_CT_CHANGE_NOTIFY_EVT: {
      if (p->change_ntf.event_id == ESP_AVRC_RN_VOLUME_CHANGE) {
        uint8_t a = p->change_ntf.event_parameter.volume;
        {
          Lk l;
          avrcVolSent_ = a;
          // turned on the speaker itself: that is the volume now (unless a sound plays at its own level)
          if (!pl_.playing() || effectiveVolume(pl_.current()) == set_.volume) {
            set_.volume = volumeOfAvrcp(a);
            if (set_.volume > set_.maxVolume) set_.volume = set_.maxVolume;
            volDirty_ = true;
          }
        }
        esp_avrc_ct_send_register_notification_cmd(2, ESP_AVRC_RN_VOLUME_CHANGE, 0);   // notifications are one-shot
      }
      break;
    }
    case ESP_AVRC_CT_SET_ABSOLUTE_VOLUME_RSP_EVT: {
      Lk l;
      avrcVolSent_ = p->set_volume_rsp.volume;
      break;
    }
    default: break;
  }
}

#else  // GW_WITH_BT_CLASSIC
// ---- I2S (ESP32-S3, ESP32-C5) ---------------------------------------------------------------------------------------
void micThunk(void*) {
  g_self->micTask();
  vTaskDelete(nullptr);
}

bool Audio::startMicTask() {
  if (!g_cap.alloc(RING_CAP)) return false;
  micStop_ = false;
  micPause_ = false;
  if (xTaskCreate(micThunk, "gw_amic", 4096, nullptr, 4, &micTask_) != pdPASS) {
    micTask_ = nullptr;
    return false;
  }
  return true;
}

// The microphone runs while the role and the pins say so: 16 kHz, its level always (the noise sensor audio.level),
// its samples into the capture ring while a capture runs.
void Audio::micTask() {
  Settings s;
  {
    Lk l;
    s = set_;
  }
  static int32_t raw[256];
  static int16_t pcm[256];
  Meter m;
  uint32_t lastLevel = millis();
  i2s_chan_handle_t rx = nullptr;
  while (!micStop_) {
    if (micPause_) {
      if (rx) {
        i2s_channel_disable(rx);
        i2s_del_channel(rx);
        rx = nullptr;
      }
      micClosed_ = true;
      delay(20);
      continue;
    }
    if (!rx) {
#if GW_IS_LINUX
      lxRouteIn();
#endif
      i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
      if (i2s_new_channel(&cc, nullptr, &rx) != ESP_OK) {
        rx = nullptr;
        delay(500);
        continue;
      }
      i2s_std_config_t sc = {};
      sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(CAPTURE_RATE);
      sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO);
      sc.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;   // the INMP441's L/R pin to GND
      sc.gpio_cfg.mclk = I2S_GPIO_UNUSED;
      sc.gpio_cfg.bclk = (gpio_num_t)s.micSck;
      sc.gpio_cfg.ws = (gpio_num_t)s.micWs;
      sc.gpio_cfg.dout = I2S_GPIO_UNUSED;
      sc.gpio_cfg.din = (gpio_num_t)s.micSd;
      if (i2s_channel_init_std_mode(rx, &sc) != ESP_OK || i2s_channel_enable(rx) != ESP_OK) {
        i2s_del_channel(rx);
        rx = nullptr;
        LOGW(MOD, "the microphone's I2S did not start");
        delay(5000);
        continue;
      }
      micClosed_ = false;
    }
    size_t got = 0;
    if (i2s_channel_read(rx, raw, sizeof raw, &got, 200) != ESP_OK || !got) continue;
    size_t n = got / 4;
    for (size_t i = 0; i < n; i++) {
      int32_t v = raw[i] >> 14;   // 24 bits in the top of 32; >> 14 is 12 dB above the plain 16-bit cut (an INMP441 is quiet)
      pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    m.feed(pcm, n);
    if (g_capWanted) {
      size_t w = g_cap.push(pcm, n);
      if (w < n) g_cap.dropped = g_cap.dropped + (uint32_t)(n - w);
    }
    if (millis() - lastLevel >= 250 && !g_capWanted) {
      lastLevel = millis();
      Lk l;
      levelDb10_ = m.take();
      levelAt_ = millis();
      levelDirty_ = true;
    }
  }
  if (rx) {
    i2s_channel_disable(rx);
    i2s_del_channel(rx);
  }
  micClosed_ = true;
  Lk l;
  micTask_ = nullptr;
}
#endif  // GW_WITH_BT_CLASSIC

#if GW_IS_LINUX
// ---- (Pi) where the sound goes: ALSA devices -----------------------------------------------------------------------
bool Audio::lxRouteOut(char* why, size_t cap) {
  uint8_t to;
  uint8_t mac[6];
  {
    Lk l;
    to = lxOut_;
    memcpy(mac, set_.btTarget, 6);
  }
  std::string out;
  if (to == LX_DAC || to == LX_BOTH) out = "default";
  if (to == LX_BT || to == LX_BOTH) {
    if (!macSet(mac)) {
      if (to == LX_BT) { snprintf(why, cap, "no Bluetooth speaker paired (Scan and Pair on the gateway's Audio page)"); return false; }
    } else {
      char m[18];
      macText(mac, m);
      for (char* p = m; *p; p++) *p = (char)toupper((unsigned char)*p);
      if (!lbtConnect(m, 12)) {
        if (to == LX_BT) { snprintf(why, cap, "the speaker did not connect (is it on, in range, not connected elsewhere?)"); return false; }
      } else {
        if (!out.empty()) out += "|";
        out += std::string("bluealsa:DEV=") + m + ",PROFILE=a2dp";
        Lk l;
        lxPeerUp_ = true;
      }
    }
  }
  if (out.empty()) out = "default";
  gwLinuxAudioRoute(out.c_str(), nullptr);
  return true;
}
void Audio::lxRouteIn() {
  uint8_t from;
  uint8_t mac[6];
  {
    Lk l;
    from = lxIn_;
    memcpy(mac, set_.btTarget, 6);
  }
  std::string in = "default";
  if (from == LX_IN_BT && macSet(mac)) {
    char m[18];
    macText(mac, m);
    for (char* p = m; *p; p++) *p = (char)toupper((unsigned char)*p);
    in = std::string("bluealsa:DEV=") + m + ",PROFILE=sco";
  }
  gwLinuxAudioRoute(nullptr, in.c_str());
}
#endif

#if GW_AUDIO_I2S_OUT
// ---- I2S out: the amplifier (ESP32-S3, ESP32-C5) or (1.14.0) the M5Stack Core2's built-in speaker ---------------
bool Audio::i2sOutOpen() {
  Settings s;
  {
    Lk l;
    s = set_;
  }
  if (tx_) return true;
#if SOC_I2S_NUM < 2 && !GW_WITH_BT_CLASSIC
  // one I2S controller (the ESP32-C5): the microphone gives it up while a sound plays
  if (micTask_) {
    micPause_ = true;
    for (int i = 0; i < 100 && !micClosed_; i++) delay(10);
  }
#endif
  i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
  cc.auto_clear = true;   // silence when the DMA runs dry (no buzz between pieces)
  if (i2s_new_channel(&cc, &tx_, nullptr) != ESP_OK) { tx_ = nullptr; return false; }
  i2s_std_config_t sc = {};
  sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(PLAY_RATE);
  sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  sc.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  sc.gpio_cfg.bclk = (gpio_num_t)s.i2sBclk;
  sc.gpio_cfg.ws = (gpio_num_t)s.i2sLrclk;
  sc.gpio_cfg.dout = (gpio_num_t)s.i2sDout;
  sc.gpio_cfg.din = I2S_GPIO_UNUSED;
  if (i2s_channel_init_std_mode(tx_, &sc) != ESP_OK || i2s_channel_enable(tx_) != ESP_OK) {
    i2s_del_channel(tx_);
    tx_ = nullptr;
    return false;
  }
  if (s.ampSd >= 0) {
    pinMode((uint8_t)s.ampSd, OUTPUT);
    digitalWrite((uint8_t)s.ampSd, HIGH);   // the amplifier on
  }
#if GW_IS_CORE2
  core2hw::speaker(true);                    // the NS4168's enable: the power chip
#endif
  return true;
}

void Audio::i2sOutClose() {
  if (!tx_) return;
  int8_t sd;
  {
    Lk l;
    sd = set_.ampSd;
  }
  if (sd >= 0) digitalWrite((uint8_t)sd, LOW);   // shut down: no hiss, 2 uA
#if GW_IS_CORE2
  core2hw::speaker(false);
#endif
  i2s_channel_disable(tx_);
  i2s_del_channel(tx_);
  tx_ = nullptr;
#if !GW_WITH_BT_CLASSIC
  micPause_ = false;
#endif
}

#endif  // GW_AUDIO_I2S_OUT

#if GW_IS_CORE2
// ---- (1.14.0) the M5Stack Core2's built-in microphone (SPM1423, PDM) -------------------------------------------------
// Its clock is the speaker's WS pin (GPIO 0) and PDM reception is I2S port 0's alone: while it records, the built-in
// speaker gives the port up (the play task closes it at its next piece) and new sounds to it are refused.
void c2micThunk(void*) {
  g_self->c2micTask();
  vTaskDelete(nullptr);
}

bool Audio::c2micStart() {
  {
    Lk l;
    if (c2mic_) return true;
    c2micWant_ = true;
    g_capFromMic = true;
  }
  if (xTaskCreate(c2micThunk, "gw_amic", 4096, nullptr, 4, &c2mic_) != pdPASS) {
    Lk l;
    c2mic_ = nullptr;
    c2micWant_ = false;
    g_capFromMic = false;
    return false;
  }
  return true;
}

void Audio::c2micTask() {
  static int16_t pcm[256];
  // the speaker lets go of the port first (the play task sees c2micWant_ and closes it)
  for (int i = 0; i < 300 && tx_; i++) delay(10);
  i2s_chan_handle_t rx = nullptr;
  bool ok = !tx_;
  if (ok) {
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ok = i2s_new_channel(&cc, nullptr, &rx) == ESP_OK;
  }
  if (ok) {
    i2s_pdm_rx_config_t pc = {};
    pc.clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(CAPTURE_RATE);
    pc.slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    pc.gpio_cfg.clk = (gpio_num_t)core2::MIC_PDM_CLK;
    pc.gpio_cfg.din = (gpio_num_t)core2::MIC_PDM_DATA;
    if (i2s_channel_init_pdm_rx_mode(rx, &pc) != ESP_OK || i2s_channel_enable(rx) != ESP_OK) {
      i2s_del_channel(rx);
      rx = nullptr;
      ok = false;
    }
  }
  if (!ok) {
    LOGW(MOD, "the built-in microphone did not start%s", tx_ ? " (the speaker kept the I2S port)" : "");
    captureStop(nullptr);
  } else {
    LOGI(MOD, "the built-in microphone records");
    core2::MicFilter f;
    while (g_capWanted) {
      size_t got = 0;
      if (i2s_channel_read(rx, pcm, sizeof pcm, &got, 200) != ESP_OK || !got) continue;
      size_t n = got / 2;
      for (size_t i = 0; i < n; i++) pcm[i] = f.step(pcm[i]);
      size_t w = g_cap.push(pcm, n);
      if (w < n) g_cap.dropped = g_cap.dropped + (uint32_t)(n - w);
    }
    i2s_channel_disable(rx);
    i2s_del_channel(rx);
  }
  Lk l;
  g_capFromMic = false;
  c2micWant_ = false;   // the built-in speaker may play again
  c2mic_ = nullptr;
}
#endif  // GW_IS_CORE2

}  // namespace

Module* audioModule() { return bigStatic<Audio>(); }

}  // namespace gw

#if GW_WITH_BT_CLASSIC
// (1.12.0) The Arduino core hands Bluetooth Classic's controller memory back to the heap at boot unless this says it is
// used: so only while the audio module is switched on (its switch read from NVS; switched on later, the module asks
// for a restart). BLE's memory is always handed back (bleInUse() stays false: no BLE in this image).
// (1.15.10) ... and only when its settings want Bluetooth (gw::audio::btNeeded): an M5Stack Core2 playing to its built-in
// speaker and recording from its built-in microphone gets the controller's memory back - tens of KB of internal RAM
extern "C" bool btClassicInUse(void) {
  nvs_handle_t h;
  uint8_t on = 0, role = gw::audio::R_SPEAKER, out = 1, in = 1;
  if (nvs_open("m_audio", NVS_READONLY, &h) == ESP_OK) {
    if (nvs_get_u8(h, "enabled", &on) != ESP_OK) on = 0;
    gw::audio::Settings st;
    size_t n = sizeof st;
    if (nvs_get_blob(h, "cfg", &st, &n) == ESP_OK && n == sizeof st && st.ver == 1) role = st.role;
    if (nvs_get_u8(h, "c2out", &out) != ESP_OK) out = 1;
    if (nvs_get_u8(h, "c2in", &in) != ESP_OK) in = 1;
    uint8_t tr = 0;   // (1.3.0) the safety net: Bluetooth killed the gateway (or was kept off since): its memory back
    if (nvs_get_u8(h, "bt_try", &tr) == ESP_OK && tr != gw::audio::BTTRY_IDLE) on = 0;
    nvs_close(h);
  }
  return on != 0 && gw::audio::btNeeded(role, GW_IS_CORE2 != 0, out != 0, in != 0);
}
#endif

#else  // GW_WITH_AUDIO

namespace gw {
Module* audioModule() { return nullptr; }
}  // namespace gw

#endif  // GW_WITH_AUDIO
