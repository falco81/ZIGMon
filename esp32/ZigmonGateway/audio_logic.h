// ZIGMon ESP32 Gateway - the audio module's portable logic (firmware 1.12.0, PROTOCOL.md 24), unit-tested in
// esp32/tests/test_audio.cpp: the sample-rate converters, the level meter, the generated test tone, the player's
// queue with its priorities and ducking, the settings and their checks, ZIGMon's URLs, the capture chunks and the
// signatures of the gateway's calls back to ZIGMon.
//
// The formats on the wire (PROTOCOL.md 24.3):
//   play     ZIGMon -> gateway: raw PCM s16le, mono, 22 050 Hz (audio/L16;rate=22050;channels=1)
//   capture  gateway -> ZIGMon: raw PCM s16le, mono, 16 000 Hz, POSTed in chunks of at most 8 KB
// A2DP (Bluetooth Classic) wants 44 100 Hz stereo and a TV sends 44 100 or 48 000 Hz stereo: Up2 and Down convert.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace audio {

static const uint32_t PLAY_RATE = 22050;          // what ZIGMon streams
static const uint32_t A2DP_RATE = 44100;          // what the A2DP source sends (SBC, stereo)
static const uint32_t CAPTURE_RATE = 16000;       // what ZIGMon gets
static const size_t CHUNK_MAX = 8192;             // bytes of PCM in one capture POST
static const size_t QUEUE_MAX = 8;                // sounds waiting behind the one that plays
static const uint8_t PRIO_MAX = 3;                // 3 = a siren: it interrupts everything below it
static const uint8_t PRIO_DUCK = 2;               // priority >= 2 pauses (ducks) music (priority < 2) when ducking is on
static const size_t ID_LEN = 32;                  // a sound's id, with its NUL
static const size_t TITLE_LEN = 64;
static const size_t URL_LEN = 320;

// ---- volume --------------------------------------------------------------------------------------------------
// The software gain for a volume 0-100 (capped at maxVolume), Q15 (32768 = unity): a square law, so the slider feels
// even (50 % is about -12 dB). 0 is silence.
uint16_t gainQ15(uint8_t volume, uint8_t maxVolume);
// AVRCP absolute volume 0-127 of a volume 0-100, and back.
uint8_t avrcpOf(uint8_t volume);
uint8_t volumeOfAvrcp(uint8_t avrcp);
inline int16_t applyGain(int32_t s, uint16_t q15) {
  int32_t v = (s * (int32_t)q15) >> 15;
  return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

// ---- 22 050 Hz mono -> 44 100 Hz stereo (the A2DP source) -------------------------------------------------------
// Linear interpolation: each input sample x gives two frames, (previous + x) / 2 and x, both channels alike. It keeps
// the last sample between calls, so a stream cut into any pieces converts exactly as in one piece.
class Up2 {
 public:
  void reset() { last_ = 0; have_ = false; }
  // n mono samples -> 2n stereo frames (4n int16 in `out`), gain applied (Q15). Returns the frames written.
  size_t run(const int16_t* in, size_t n, int16_t* out, uint16_t gainQ15);

 private:
  int16_t last_ = 0;
  bool have_ = false;
};

// ---- stereo at 44 100 / 48 000 Hz (or any rate) -> 16 000 Hz mono (capture from the A2DP sink) ---------------------
// (L + R) / 2, a [1 2 1] / 4 low-pass (its zero at the input's Nyquist), then linear interpolation at a fixed step.
// Streaming as Up2: the filter's and the interpolator's state are kept between calls.
class Down {
 public:
  void reset(uint32_t inRate, uint32_t outRate = CAPTURE_RATE);
  // `frames` stereo frames (2 * frames int16) -> mono samples into out (at most cap). Returns how many were written;
  // what did not fit is lost (cap >= frames * outRate / inRate + 2 never loses any).
  size_t run(const int16_t* stereo, size_t frames, int16_t* out, size_t cap);
  // the same from mono input (an I2S microphone at another rate)
  size_t runMono(const int16_t* mono, size_t n, int16_t* out, size_t cap);
  uint32_t inRate() const { return in_; }

 private:
  size_t push(int32_t m, int16_t* out, size_t cap, size_t at);
  uint32_t in_ = 44100, outR_ = CAPTURE_RATE;
  uint32_t step_ = 0;       // input samples per output sample, Q16
  uint32_t pos_ = 0;        // the next output's place after prev_, Q16 (0 .. 65536]
  int32_t f1_ = 0, f2_ = 0; // the low-pass's history
  int32_t prev_ = 0;        // the filtered sample before the current one
  bool have_ = false;
};

// ---- the level -------------------------------------------------------------------------------------------------
// dBFS of a block (RMS against full scale), -96 .. 0, in tenths of a dB (-960 = silence).
int16_t levelDb10(const int16_t* s, size_t n);
// A meter that keeps the loudest block's level of a window (the entity audio.level, the web page's meter).
struct Meter {
  int16_t peakDb10 = -960;   // the loudest block since take()
  int16_t lastDb10 = -960;   // the last block's
  void feed(const int16_t* s, size_t n);
  int16_t take();            // the window's level, and a new window
};

// ---- the test tone (no file: the web page's "Test sound") -----------------------------------------------------------
// A beep of `freq` Hz at `rate`, faded in and out over 8 ms; pos is the sample since its start, total its length.
// Fills n samples, returns the samples written (0 once pos >= total).
size_t tone(int16_t* out, size_t n, uint32_t freq, uint32_t rate, uint32_t pos, uint32_t total, int16_t amplitude);
// The test sound: three short rising beeps (880, 1175, 1568 Hz, 150 ms each, 60 ms apart) at PLAY_RATE: its sample i.
size_t testSound(int16_t* out, size_t n, uint32_t pos);
uint32_t testSoundSamples();
// (1.14.0) A siren (the M5Stack Core2's screen holds it): a wail rising 650 -> 1500 Hz over 0.6 s and falling back,
// over and over, its phase continuous across calls. Fills n samples of its sample pos at PLAY_RATE.
size_t sirenSound(int16_t* out, size_t n, uint32_t pos);
uint32_t sirenPeriodSamples();

// ---- the player: what plays, what waits, what was ducked ------------------------------------------------------------
struct Item {
  char id[ID_LEN];
  char title[TITLE_LEN];
  char url[URL_LEN];          // "" = the built-in test sound
  char pin[65];               // (24.4) the SHA-256 of ZIGMon's TLS certificate (hex) or ""
  uint8_t priority;           // 0-3
  int16_t volume;             // 0-100, or -1: the module's volume
  int32_t loop;               // plays in all: 1 (the default) .. 1000; -1 until stopped
  uint32_t lenMs;             // its length when ZIGMon knows it, else 0
  uint32_t untilMs;           // (looping) stop after this long, 0 = no limit
  uint32_t offset;            // bytes already played (a ducked item resumes there)
  uint32_t played;            // plays finished
  uint32_t startedMs;         // when its first play began (0 = not yet)
};

enum PlayResult : uint8_t {
  P_STARTED = 0,    // it plays now
  P_QUEUED = 1,     // it waits (queued_at: its place, 1 = next)
  P_FULL = 2,       // the queue is full (409)
  P_BAD = 3,        // a bad request (400)
};

// (1.15.3) The level a play sounds at: the output's volume times the play's own (ZIGMon's cue volume, relative, as a
// channel's level on a mixing desk), or the output's volume when the play has none (own < 0); a siren (prio >=
// PRIO_MAX) at its own volume, else as loud as allowed - no fader turns it down; never above max.
inline uint8_t playVolume(uint8_t gw, int16_t own, uint8_t prio, uint8_t max) {
  uint32_t v = gw;
  if (prio >= PRIO_MAX) v = own >= 0 ? (uint32_t)own : max;   // a siren is not turned down by a fader
  else if (own >= 0) v = (gw * (uint32_t)(own > 100 ? 100 : own) + 50) / 100;
  return (uint8_t)(v > max ? max : v);
}

class Player {
 public:
  void clear();
  // A new sound. Higher priority than what plays preempts it: the one that played is ducked (paused, resumed later
  // from where it was) when ducking is on, it is music (priority < PRIO_DUCK) and the new one is >= PRIO_DUCK; else it
  // is stopped. Equal or lower priority waits in the queue (highest priority first, then in order). `nowMs` starts it.
  PlayResult play(const Item& it, bool ducking, uint32_t nowMs, uint8_t* queuedAt);
  // The one that plays finished one play (its stream ended). Loops it again, or the next one plays (a ducked one when
  // nothing of priority >= PRIO_DUCK waits). True when something plays after.
  bool finished(uint32_t nowMs);
  // It failed (its stream could not be read): dropped, the next one plays.
  bool failed(uint32_t nowMs);
  // Stop one (by id: the one that plays, a waiting or a ducked one) or, id null/"", all of them. True when it found one.
  bool stop(const char* id, uint32_t nowMs);
  // The one that plays has played `bytes` more of its stream (its resume point when ducked).
  void progress(uint32_t bytes) { if (has_) cur_.offset += bytes; }
  // A looping one with untilMs: time to stop it (called as it plays).
  bool expired(uint32_t nowMs) const;

  bool playing() const { return has_; }
  const Item* current() const { return has_ ? &cur_ : nullptr; }
  const Item* ducked() const { return hasDucked_ ? &ducked_ : nullptr; }
  size_t queued() const { return n_; }
  const Item& queuedAt(size_t i) const { return q_[i]; }
  // Changes each time what plays changes (a new one, a loop's next play, a resume): the streaming task (re)starts then.
  uint32_t generation() const { return gen_; }

 private:
  void startNext(uint32_t nowMs);
  void begin(const Item& it, uint32_t nowMs);
  Item cur_;
  Item ducked_;
  Item q_[QUEUE_MAX];
  size_t n_ = 0;
  bool has_ = false, hasDucked_ = false;
  uint32_t gen_ = 0;
};

// ---- the settings -------------------------------------------------------------------------------------------------
enum Role : uint8_t { R_OFF = 0, R_SPEAKER = 1, R_HEADPHONES = 2, R_BOTH = 3 };

// (1.15.9) Whether Bluetooth Classic (Bluedroid, ~70 KB of internal RAM) is to start at all: never for the role "off",
// and on an M5Stack Core2 only when the sound goes to the Bluetooth speaker, a recording comes from the Bluetooth link
// or the role is headphones - its built-in speaker and microphone need none. A Core2 started it always, at its start,
// and with Wi-Fi and HTTPS after it ran out of internal RAM (abort, a restart loop).
// (1.4.0) A found device's Class of Device: its major class (bits 8-12) and whether it is an audio device - the
// Audio/Video major class (0x04: speakers, headphones, TVs, car kits), or a wearable / uncategorised one that says it
// offers the Audio service (bit 21). Phones, computers, printers (the Rendering bit) and "other" are not.
inline uint8_t codMajor(uint32_t cod) { return (uint8_t)((cod >> 8) & 0x1F); }
inline bool codAudio(uint32_t cod) {
  uint8_t m = codMajor(cod);
  if (m == 0x04) return true;
  return (m == 0x07 || m == 0x1F) && (cod & 0x200000u) != 0;
}
inline const char* codMajorName(uint32_t cod) {
  switch (codMajor(cod)) {
    case 0x01: return "computer";
    case 0x02: return "phone";
    case 0x03: return "network";
    case 0x04: return "audio";
    case 0x05: return "peripheral";
    case 0x06: return "imaging";
    case 0x07: return "wearable";
    case 0x08: return "toy";
    case 0x09: return "health";
    default: return "other";
  }
}
inline bool btNeeded(uint8_t role, bool core2, bool outBuiltin, bool inBuiltin) {
  if (role == R_OFF) return false;
  if (!core2) return true;
  if (role == R_HEADPHONES) return true;
  bool plays = role == R_SPEAKER || role == R_BOTH;
  return (plays && !outBuiltin) || !inBuiltin;
}
// ... and whether there is room for it now (after the network and HTTPS took theirs). Without PSRAM (the WROOM-32)
// all of Bluedroid is internal: about 70 KB in pieces of up to ~32 KB, and 20 KB must stay free for the rest.
const size_t BT_CLASSIC_NEED = 90 * 1024, BT_CLASSIC_BLOCK = 32 * 1024;
// (audio 1.3.0) With PSRAM (the M5Stack Core2) Bluedroid's allocations are plain malloc() (the core's sdkconfig has no
// CONFIG_BT_ALLOCATION_FROM_SPIRAM_FIRST, so osi_malloc is malloc), and the gateway sends every malloc() over its
// threshold to PSRAM: what must be internal is its tasks' stacks (a classic ESP32 cannot run a task on a PSRAM stack
// here), their control blocks, the allocations under the threshold and a margin. From the core's sdkconfig (ESP-IDF
// 5.5): CONFIG_BT_BTC_TASK_STACK_SIZE 8192 (the A2DP source and sink run on the BTC task), CONFIG_BT_BTU_TASK_STACK_SIZE
// 8192, the HCI host task 2048 (HCI_HOST_TASK_STACK_SIZE), the controller's task 3584 (ESP_TASK_BT_CONTROLLER_STACK);
// the controller's own memory is its static region (kept at boot when Bluetooth is wanted, not heap).
struct BtNeed {
  size_t stacks, tcbs, small, margin;
  size_t total() const { return stacks + tcbs + small + margin; }
  size_t block() const { return 8192 + 1024; }   // the largest single piece: an 8 KB task stack (and its header)
};
constexpr size_t BT_STACK_BTC = 8192, BT_STACK_BTU = 8192, BT_STACK_HCI = 2048, BT_STACK_CTRL = 3584;
inline BtNeed btNeedPsram() {
  BtNeed n;
  n.stacks = BT_STACK_BTC + BT_STACK_BTU + BT_STACK_HCI + BT_STACK_CTRL;   // 22 016
  n.tcbs = 4 * 400;                     // FreeRTOS's TCB (~350 B on the ESP32) of each task, rounded up
  n.small = 8 * 1024;                   // Bluedroid's control blocks, timers and queues under the malloc threshold
  n.margin = 16 * 1024;                 // what the rest of the gateway keeps (Wi-Fi bursts, a TLS record)
  return n;                             // 48 192 bytes, the largest piece 9 KB
}
inline bool btRoom(size_t freeInternal, size_t largestBlock, bool psram = false) {
  if (psram) {
    BtNeed n = btNeedPsram();
    return freeInternal >= n.total() && largestBlock >= n.block();
  }
  return freeInternal >= BT_CLASSIC_NEED && largestBlock >= BT_CLASSIC_BLOCK;
}
// (audio 1.3.0) The safety net: NVS "bt_try" is RUNNING from just before Bluetooth starts until it ran 90 s with the
// gateway alive. Found RUNNING at a boot, the gateway died while or after starting it: it stays off (BLOCKED, kept)
// until the settings choose Bluetooth again - a failed start never becomes a restart loop.
enum BtTry : uint8_t { BTTRY_IDLE = 0, BTTRY_RUNNING = 1, BTTRY_BLOCKED = 2 };
constexpr uint32_t BTTRY_SETTLE_MS = 90000;
// At boot: may Bluetooth start, and what to store now (*now); *died: it was found RUNNING (say why)
inline bool btTryBoot(uint8_t stored, uint8_t* now, bool* died) {
  *died = stored == BTTRY_RUNNING;
  if (stored == BTTRY_IDLE || stored > BTTRY_BLOCKED) { *now = BTTRY_IDLE; return true; }
  *now = BTTRY_BLOCKED;
  return false;
}
// Up since upMs and still alive at nowMs: the net cleared
inline bool btTrySettled(uint32_t upMs, uint32_t nowMs) { return upMs != 0 && nowMs - upMs >= BTTRY_SETTLE_MS; }
// A settings change: Bluetooth chosen again (the output, the recording's source or the role given and they want it)
// re-arms it; anything else keeps what is stored
inline uint8_t btTryAfterSettings(uint8_t stored, bool btChosen) { return btChosen ? (uint8_t)BTTRY_IDLE : stored; }
const char* roleName(uint8_t r);           // "off" | "speaker" | "headphones" | "both"
int parseRole(const char* s);              // -1 if unknown ("microphone" is taken as "headphones")

struct Caps {
  bool btClassic, a2dpSource, a2dpSink, i2sOut, i2sIn;
};
Caps capsFor(bool btClassicBoard);         // GW_WITH_BT_CLASSIC: Bluetooth Classic; otherwise I2S

struct Settings {
  uint8_t ver;                // 1
  uint8_t role;               // Role
  uint8_t btTarget[6];        // the speaker's address (all 0 = none)
  char btName[33];            // the name a TV sees ("" = "<gateway name> Audio")
  char btPin[17];             // legacy PIN, digits, 4-16 ("0000")
  uint8_t volume, maxVolume;  // 0-100
  uint8_t ducking;            // 0/1
  int8_t i2sBclk, i2sLrclk, i2sDout, ampSd, micSck, micWs, micSd;   // -1 = none
  uint16_t recordMaxS, liveMaxS;
};
Settings defaults();
// nullptr when the settings are fine for these caps, else why (into buf). Pin rules are the caller's (core_pins).
const char* check(const Settings& s, const Caps& c, char* buf, size_t cap);
bool i2sOutSet(const Settings& s);         // BCLK, LRCLK and DOUT all set
bool i2sInSet(const Settings& s);          // SCK, WS and SD all set
bool roleWantsOut(uint8_t role);           // speaker | both
bool roleWantsIn(uint8_t role);            // headphones | both

// "aa:bb:cc:dd:ee:ff" (or with '-') <-> 6 bytes; all zero = none.
bool parseMac(const char* s, uint8_t out[6]);
void macText(const uint8_t m[6], char out[18]);
bool macSet(const uint8_t m[6]);

// ---- ZIGMon's URLs (play and capture) ---------------------------------------------------------------------------
struct Url {
  bool tls;
  char host[64];
  uint16_t port;
  char path[256];             // with its query ("/index.php?api=esp-audio&t=...")
};
// "https://host[:port]/path?query" or "http://..."; nullptr, or why.
const char* parseUrl(const char* text, Url* u);
// 64 hex digits (a SHA-256), ':' and spaces allowed between the bytes; lower-cased into out. False otherwise.
bool parsePin(const char* text, char out[65]);

// ---- the capture's chunks ----------------------------------------------------------------------------------------
// Collects 16 kHz samples into chunks of CHUNK_MAX bytes; each chunk goes out with its sequence number (0, 1, ...).
class Framer {
 public:
  void reset() { n_ = 0; seq_ = 0; }
  // Adds samples; returns how many were taken (it stops when the chunk is full: ready() then).
  size_t add(const int16_t* s, size_t n);
  bool ready() const { return n_ * 2 >= CHUNK_MAX; }
  size_t bytes() const { return n_ * 2; }
  const uint8_t* data() const { return (const uint8_t*)buf_; }
  uint32_t seq() const { return seq_; }
  void sent() { n_ = 0; seq_++; }   // the chunk went out: the next one
 private:
  int16_t buf_[CHUNK_MAX / 2];
  size_t n_ = 0;
  uint32_t seq_ = 0;
};

// The signature of a gateway -> ZIGMon audio call (PROTOCOL.md 24.5), X-Gw-Sig =
//   hex(HMAC-SHA256(device key, "zigmon-gw-audio-v1\n" + gateway id + "\n" + ts + "\n" + nonce + "\n" + method + "\n" +
//                   path + "\n" + audio id + "\n" + seq + "\n" + end + "\n" + hex(SHA256(body))))
// with seq "" and end "0" for the play GET, end "1" on a capture's last chunk.
void sign(const uint8_t key[32], const char* gwId, const char* ts, const char* nonce, const char* method,
          const char* path, const char* audioId, const char* seq, bool end, const void* body, size_t len, char out[65]);

// An HTTP answer's head as read off the socket: its status, Content-Length (-1 = none), chunked, and where the
// body starts. False when it is not (yet) one.
bool parseHead(const char* buf, size_t len, int* status, long* contentLength, bool* chunked, size_t* bodyAt);
// A 206 answer's Content-Range start ("bytes 1234-...") or -1.
long rangeStart(const char* head, size_t len);

}  // namespace audio
}  // namespace gw
