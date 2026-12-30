// ZIGMon ESP32 Gateway - the audio module's portable logic (see audio_logic.h). Portable, unit-tested.
#include "audio_logic.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "core_crypto.h"
#include "core_proto.h"
#include "core_util.h"

namespace gw {
namespace audio {

namespace {

void copyText(char* dst, size_t cap, const char* src) {
  if (!cap) return;
  size_t n = src ? strlen(src) : 0;
  if (n >= cap) n = cap - 1;
  if (n) memcpy(dst, src, n);
  dst[n] = 0;
}

bool pinOk(int8_t p) { return p >= -1 && p <= 48; }

// 0 when the first n characters match, case-insensitively (ASCII)
int strncasecmpN(const char* a, const char* b, size_t n) {
  for (size_t i = 0; i < n; i++) {
    char x = a[i], y = b[i];
    if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
    if (x != y) return x < y ? -1 : 1;
    if (!x) return 0;
  }
  return 0;
}

}  // namespace

// ---- volume ------------------------------------------------------------------------------------------------------
uint16_t gainQ15(uint8_t volume, uint8_t maxVolume) {
  if (maxVolume > 100) maxVolume = 100;
  if (volume > maxVolume) volume = maxVolume;
  if (volume == 0) return 0;
  // (v / 100)^2 in Q15: 100 -> 32768 does not fit 16 bits, so unity is 32767
  uint32_t g = (uint32_t)volume * volume * 32768u / 10000u;
  return (uint16_t)(g > 32767 ? 32767 : g);
}

uint8_t avrcpOf(uint8_t volume) {
  if (volume > 100) volume = 100;
  return (uint8_t)(((uint32_t)volume * 127u + 50u) / 100u);
}

uint8_t volumeOfAvrcp(uint8_t a) {
  if (a > 127) a = 127;
  return (uint8_t)(((uint32_t)a * 100u + 63u) / 127u);
}

// ---- Up2 ----------------------------------------------------------------------------------------------------------
size_t Up2::run(const int16_t* in, size_t n, int16_t* out, uint16_t g) {
  for (size_t i = 0; i < n; i++) {
    int32_t x = in[i];
    int32_t prev = have_ ? last_ : x;
    int16_t mid = applyGain((prev + x) / 2, g);
    int16_t cur = applyGain(x, g);
    out[4 * i + 0] = mid;
    out[4 * i + 1] = mid;
    out[4 * i + 2] = cur;
    out[4 * i + 3] = cur;
    last_ = (int16_t)x;
    have_ = true;
  }
  return 2 * n;
}

// ---- Down --------------------------------------------------------------------------------------------------------
void Down::reset(uint32_t inRate, uint32_t outRate) {
  in_ = inRate ? inRate : 44100;
  outR_ = outRate ? outRate : CAPTURE_RATE;
  step_ = (uint32_t)(((uint64_t)in_ << 16) / outR_);
  pos_ = 0;
  f1_ = f2_ = prev_ = 0;
  have_ = false;
}

size_t Down::push(int32_t m, int16_t* out, size_t cap, size_t at) {
  // the [1 2 1] / 4 low-pass (the first sample primes the history)
  if (!have_) {
    f1_ = f2_ = prev_ = m;
    have_ = true;
    pos_ = 65536;          // the first output is this very sample
  }
  int32_t y = (f2_ + 2 * f1_ + m) / 4;
  f2_ = f1_;
  f1_ = m;
  // outputs between prev_ (0) and y (65536)
  while (pos_ <= 65536) {
    int32_t v = prev_ + (int32_t)(((int64_t)(y - prev_) * (int64_t)pos_) >> 16);
    if (at < cap) out[at++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    pos_ += step_;
  }
  pos_ -= 65536;
  prev_ = y;
  return at;
}

size_t Down::run(const int16_t* st, size_t frames, int16_t* out, size_t cap) {
  size_t at = 0;
  for (size_t i = 0; i < frames; i++) at = push(((int32_t)st[2 * i] + (int32_t)st[2 * i + 1]) / 2, out, cap, at);
  return at;
}

size_t Down::runMono(const int16_t* mono, size_t n, int16_t* out, size_t cap) {
  size_t at = 0;
  for (size_t i = 0; i < n; i++) at = push(mono[i], out, cap, at);
  return at;
}

// ---- the level ----------------------------------------------------------------------------------------------------
int16_t levelDb10(const int16_t* s, size_t n) {
  if (!n) return -960;
  double acc = 0;
  for (size_t i = 0; i < n; i++) acc += (double)s[i] * (double)s[i];
  double rms = sqrt(acc / (double)n);
  if (rms < 0.5) return -960;
  double db = 20.0 * log10(rms / 32768.0);
  if (db < -96.0) db = -96.0;
  if (db > 0.0) db = 0.0;
  return (int16_t)lround(db * 10.0);
}

void Meter::feed(const int16_t* s, size_t n) {
  lastDb10 = levelDb10(s, n);
  if (lastDb10 > peakDb10) peakDb10 = lastDb10;
}

int16_t Meter::take() {
  int16_t v = peakDb10;
  peakDb10 = -960;
  return v;
}

// ---- the test tone ------------------------------------------------------------------------------------------------
size_t tone(int16_t* out, size_t n, uint32_t freq, uint32_t rate, uint32_t pos, uint32_t total, int16_t amp) {
  if (pos >= total || !rate) return 0;
  size_t k = 0;
  const uint32_t fade = rate * 8 / 1000;   // 8 ms
  for (; k < n && pos < total; k++, pos++) {
    double env = 1.0;
    if (fade) {
      if (pos < fade) env = (double)pos / fade;
      else if (total - pos <= fade) env = (double)(total - pos - 1) / fade;
    }
    double v = sin(2.0 * 3.14159265358979323846 * (double)freq * (double)pos / (double)rate) * amp * env;
    out[k] = (int16_t)lround(v);
  }
  return k;
}

namespace {
const uint32_t kBeepHz[3] = {880, 1175, 1568};
const uint32_t kBeepS = PLAY_RATE * 150 / 1000;   // 150 ms
const uint32_t kGapS = PLAY_RATE * 60 / 1000;     // 60 ms
}  // namespace

uint32_t testSoundSamples() { return 3 * kBeepS + 2 * kGapS; }

size_t testSound(int16_t* out, size_t n, uint32_t pos) {
  size_t k = 0;
  const uint32_t total = testSoundSamples();
  while (k < n && pos < total) {
    uint32_t seg = pos / (kBeepS + kGapS), in = pos % (kBeepS + kGapS);
    if (in < kBeepS) {
      size_t m = tone(out + k, n - k < kBeepS - in ? n - k : kBeepS - in, kBeepHz[seg], PLAY_RATE, in, kBeepS, 12000);
      k += m;
      pos += (uint32_t)m;
    } else {
      size_t m = kBeepS + kGapS - in;
      if (m > n - k) m = n - k;
      memset(out + k, 0, m * sizeof(int16_t));
      k += m;
      pos += (uint32_t)m;
    }
  }
  return k;
}

namespace {
const double kSirenLo = 650.0, kSirenHi = 1500.0;
const uint32_t kSirenHalf = PLAY_RATE * 600 / 1000;   // 0.6 s up, 0.6 s down
// the phase (in cycles) at sample u of the sweep: the integral of its frequency
double sirenCycles(uint32_t pos) {
  const double H = kSirenHalf, rate = PLAY_RATE;
  uint32_t per = pos / (2 * kSirenHalf);
  double u = (double)(pos % (2 * kSirenHalf));
  double whole = (kSirenLo + kSirenHi) * H * per;   // a full period: (lo + hi) * H
  double part;
  if (u <= H) part = kSirenLo * u + (kSirenHi - kSirenLo) * u * u / (2 * H);
  else {
    double w = u - H;
    part = (kSirenLo + kSirenHi) * H / 2 + kSirenHi * w - (kSirenHi - kSirenLo) * w * w / (2 * H);
  }
  return (whole + part) / rate;
}
}  // namespace

uint32_t sirenPeriodSamples() { return 2 * kSirenHalf; }

size_t sirenSound(int16_t* out, size_t n, uint32_t pos) {
  for (size_t k = 0; k < n; k++, pos++) {
    double c = sirenCycles(pos);
    c -= floor(c);
    out[k] = (int16_t)lround(sin(2.0 * 3.14159265358979323846 * c) * 14000.0);
  }
  return n;
}

// ---- the player ---------------------------------------------------------------------------------------------------
void Player::clear() {
  n_ = 0;
  has_ = hasDucked_ = false;
  gen_++;
}

void Player::begin(const Item& it, uint32_t nowMs) {
  cur_ = it;
  if (!cur_.startedMs) cur_.startedMs = nowMs ? nowMs : 1;
  has_ = true;
  gen_++;
}

PlayResult Player::play(const Item& in, bool ducking, uint32_t nowMs, uint8_t* queuedAt) {
  if (queuedAt) *queuedAt = 0;
  if (!in.id[0] || in.priority > PRIO_MAX || in.loop == 0 || in.loop < -1 || in.loop > 1000) return P_BAD;
  Item it = in;
  it.offset = 0;
  it.played = 0;
  it.startedMs = 0;
  // the same id again: the old one goes (a sound restarted, not twice)
  if (has_ && strcmp(cur_.id, it.id) == 0) has_ = false;
  for (size_t i = 0; i < n_;)
    if (strcmp(q_[i].id, it.id) == 0) {
      memmove(&q_[i], &q_[i + 1], (n_ - i - 1) * sizeof(Item));
      n_--;
    } else {
      i++;
    }
  if (hasDucked_ && strcmp(ducked_.id, it.id) == 0) hasDucked_ = false;
  if (!has_) {
    begin(it, nowMs);
    return P_STARTED;
  }
  if (it.priority > cur_.priority) {
    if (ducking && cur_.priority < PRIO_DUCK && it.priority >= PRIO_DUCK && !hasDucked_) {
      ducked_ = cur_;          // paused where it is: resumed from cur_.offset
      hasDucked_ = true;
    }
    begin(it, nowMs);
    return P_STARTED;
  }
  if (n_ >= QUEUE_MAX) return P_FULL;
  size_t at = n_;
  while (at > 0 && q_[at - 1].priority < it.priority) at--;   // behind its equals, ahead of the lower ones
  memmove(&q_[at + 1], &q_[at], (n_ - at) * sizeof(Item));
  q_[at] = it;
  n_++;
  if (queuedAt) *queuedAt = (uint8_t)(at + 1);
  return P_QUEUED;
}

void Player::startNext(uint32_t nowMs) {
  has_ = false;
  // a sound that ducked music: the next priority sound first, else the music again, else whatever waits
  if (n_ && (!hasDucked_ || q_[0].priority >= PRIO_DUCK || q_[0].priority > ducked_.priority)) {
    Item it = q_[0];
    memmove(&q_[0], &q_[1], (n_ - 1) * sizeof(Item));
    n_--;
    begin(it, nowMs);
    return;
  }
  if (hasDucked_) {
    hasDucked_ = false;
    begin(ducked_, nowMs);    // resumes at its offset, its own start time kept
    return;
  }
  gen_++;
}

bool Player::finished(uint32_t nowMs) {
  if (!has_) return false;
  cur_.played++;
  bool again = cur_.loop == -1 || (int32_t)cur_.played < cur_.loop;
  if (again && !expired(nowMs)) {
    cur_.offset = 0;
    gen_++;
    return true;
  }
  startNext(nowMs);
  return has_;
}

bool Player::failed(uint32_t nowMs) {
  if (!has_) return false;
  startNext(nowMs);
  return has_;
}

bool Player::expired(uint32_t nowMs) const {
  return has_ && cur_.untilMs && cur_.startedMs && nowMs - cur_.startedMs >= cur_.untilMs;
}

bool Player::stop(const char* id, uint32_t nowMs) {
  if (!id || !*id) {
    bool any = has_ || n_ || hasDucked_;
    n_ = 0;
    hasDucked_ = false;
    if (has_) {
      has_ = false;
      gen_++;
    }
    return any;
  }
  bool found = false;
  for (size_t i = 0; i < n_;)
    if (strcmp(q_[i].id, id) == 0) {
      memmove(&q_[i], &q_[i + 1], (n_ - i - 1) * sizeof(Item));
      n_--;
      found = true;
    } else {
      i++;
    }
  if (hasDucked_ && strcmp(ducked_.id, id) == 0) {
    hasDucked_ = false;
    found = true;
  }
  if (has_ && strcmp(cur_.id, id) == 0) {
    startNext(nowMs);
    found = true;
  }
  return found;
}

// ---- the settings -------------------------------------------------------------------------------------------------
const char* roleName(uint8_t r) {
  switch (r) {
    case R_SPEAKER: return "speaker";
    case R_HEADPHONES: return "headphones";
    case R_BOTH: return "both";
    default: return "off";
  }
}

int parseRole(const char* s) {
  if (!s) return -1;
  if (!strcmp(s, "off")) return R_OFF;
  if (!strcmp(s, "speaker")) return R_SPEAKER;
  if (!strcmp(s, "headphones") || !strcmp(s, "microphone")) return R_HEADPHONES;
  if (!strcmp(s, "both")) return R_BOTH;
  return -1;
}

Caps capsFor(bool bt) {
  Caps c;
  c.btClassic = bt;
  c.a2dpSource = bt;
  c.a2dpSink = bt;
  c.i2sOut = !bt;
  c.i2sIn = !bt;
  return c;
}

Settings defaults() {
  Settings s;
  memset(&s, 0, sizeof s);
  s.ver = 1;
  s.role = R_SPEAKER;
  copyText(s.btPin, sizeof s.btPin, "0000");
  s.volume = 60;
  s.maxVolume = 100;
  s.ducking = 1;
  s.i2sBclk = s.i2sLrclk = s.i2sDout = s.ampSd = s.micSck = s.micWs = s.micSd = -1;
  s.recordMaxS = 120;
  s.liveMaxS = 600;
  return s;
}

bool i2sOutSet(const Settings& s) { return s.i2sBclk >= 0 && s.i2sLrclk >= 0 && s.i2sDout >= 0; }
bool i2sInSet(const Settings& s) { return s.micSck >= 0 && s.micWs >= 0 && s.micSd >= 0; }
bool roleWantsOut(uint8_t r) { return r == R_SPEAKER || r == R_BOTH; }
bool roleWantsIn(uint8_t r) { return r == R_HEADPHONES || r == R_BOTH; }

const char* check(const Settings& s, const Caps& c, char* buf, size_t cap) {
  if (s.role > R_BOTH) return "role: off, speaker, headphones or both";
  if (s.role == R_BOTH && c.btClassic) return "role: Bluetooth plays to a speaker OR takes a TV's sound, one at a time";
  // (Pico) a board whose Bluetooth only plays (an A2DP source, no sink): no TV's sound to take
  if (s.role == R_HEADPHONES && c.btClassic && !c.a2dpSink) return "role: this board's Bluetooth plays to a speaker only (no A2DP sink)";
  if (s.volume > 100) return "volume: 0 to 100";
  if (s.maxVolume > 100) return "max_volume: 0 to 100";
  if (s.ducking > 1) return "ducking: true or false";
  size_t pl = strlen(s.btPin);
  if (pl < 4 || pl > 16) return "bt_pin: 4 to 16 digits";
  for (size_t i = 0; i < pl; i++)
    if (s.btPin[i] < '0' || s.btPin[i] > '9') return "bt_pin: digits only";
  for (const char* p = s.btName; *p; p++)
    if ((unsigned char)*p < 0x20 || *p == '"' || *p == '\\') return "bt_name: no quotes, backslashes or control characters";
  if (s.recordMaxS < 1 || s.recordMaxS > 3600) return "record_max_s: 1 to 3600";
  if (s.liveMaxS < 1 || s.liveMaxS > 7200) return "live_max_s: 1 to 7200";
  // (1.15.10) a Bluetooth board may still have I2S of its own (the M5Stack Core2's built-in speaker: i2sOut): only the
  // side it lacks refuses pins - saving the Core2's settings failed on its own fixed speaker pins
  struct One {
    int8_t pin;
    const char* key;
    bool out;
  } pins[] = {{s.i2sBclk, "i2s_bclk", true}, {s.i2sLrclk, "i2s_lrclk", true}, {s.i2sDout, "i2s_dout", true},
              {s.ampSd, "amp_sd", true},     {s.micSck, "mic_sck", false},    {s.micWs, "mic_ws", false},
              {s.micSd, "mic_sd", false}};
  const size_t np = sizeof pins / sizeof pins[0];
  for (size_t i = 0; i < np; i++) {
    if (!pinOk(pins[i].pin)) {
      snprintf(buf, cap, "%s: -1 (none) or a GPIO 0-48", pins[i].key);
      return buf;
    }
    if (pins[i].pin >= 0 && c.btClassic && !(pins[i].out ? c.i2sOut : c.i2sIn)) {
      snprintf(buf, cap, "%s: this board plays and listens over Bluetooth (no I2S pins)", pins[i].key);
      return buf;
    }
  }
  for (size_t i = 0; i < np; i++)
    for (size_t j = i + 1; j < np; j++)
      if (pins[i].pin >= 0 && pins[i].pin == pins[j].pin) {
        snprintf(buf, cap, "%s and %s: the same GPIO %d", pins[i].key, pins[j].key, pins[i].pin);
        return buf;
      }
  // a partial set of pins is a typo waiting to happen: all three or none
  int out = (s.i2sBclk >= 0) + (s.i2sLrclk >= 0) + (s.i2sDout >= 0);
  if (out && out < 3) return "i2s_bclk, i2s_lrclk, i2s_dout: all three (the amplifier) or none";
  if (s.ampSd >= 0 && out == 0) return "amp_sd: set the amplifier's I2S pins too";
  int in = (s.micSck >= 0) + (s.micWs >= 0) + (s.micSd >= 0);
  if (in && in < 3) return "mic_sck, mic_ws, mic_sd: all three (the microphone) or none";
  return nullptr;
}

bool parseMac(const char* s, uint8_t out[6]) {
  if (!s) return false;
  if (!*s) {
    memset(out, 0, 6);
    return true;
  }
  if (strlen(s) != 17) return false;
  uint8_t m[6];
  for (int i = 0; i < 6; i++) {
    if (i < 5 && s[i * 3 + 2] != ':' && s[i * 3 + 2] != '-') return false;
    if (!fromHex(s + i * 3, 2, &m[i], 1)) return false;
  }
  memcpy(out, m, 6);
  return true;
}

void macText(const uint8_t m[6], char out[18]) {
  snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
}

bool macSet(const uint8_t m[6]) {
  for (int i = 0; i < 6; i++)
    if (m[i]) return true;
  return false;
}

// ---- URLs -----------------------------------------------------------------------------------------------------
const char* parseUrl(const char* t, Url* u) {
  memset(u, 0, sizeof *u);
  if (!t || !*t) return "url: missing";
  size_t tl = strlen(t);
  if (tl >= URL_LEN) return "url: too long";
  for (size_t i = 0; i < tl; i++)
    if ((unsigned char)t[i] <= 0x20 || (unsigned char)t[i] >= 0x7f) return "url: no spaces or control characters";
  const char* p;
  if (!strncmp(t, "https://", 8)) { u->tls = true; p = t + 8; u->port = 443; }
  else if (!strncmp(t, "http://", 7)) { u->tls = false; p = t + 7; u->port = 80; }
  else return "url: http:// or https://";
  const char* slash = strchr(p, '/');
  const char* hostEnd = slash ? slash : p + strlen(p);
  if (memchr(p, '@', (size_t)(hostEnd - p))) return "url: no user in it";
  const char* colon = nullptr;
  if (*p == '[') return "url: an IPv6 address is not supported";
  for (const char* q = p; q < hostEnd; q++)
    if (*q == ':') colon = q;
  const char* he = colon ? colon : hostEnd;
  size_t hl = (size_t)(he - p);
  if (!hl || hl >= sizeof u->host) return "url: a host of 1-63 characters";
  memcpy(u->host, p, hl);
  for (size_t i = 0; i < hl; i++) {
    char c = u->host[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_'))
      return "url: the host has a character it may not have";
  }
  if (colon) {
    long port = 0;
    const char* q = colon + 1;
    if (q == hostEnd) return "url: a port after ':'";
    for (; q < hostEnd; q++) {
      if (*q < '0' || *q > '9') return "url: the port is a number";
      port = port * 10 + (*q - '0');
      if (port > 65535) return "url: the port is 1-65535";
    }
    if (port < 1) return "url: the port is 1-65535";
    u->port = (uint16_t)port;
  }
  const char* path = slash ? slash : "/";
  if (strlen(path) >= sizeof u->path) return "url: the path is too long";
  copyText(u->path, sizeof u->path, path);
  return nullptr;
}

bool parsePin(const char* t, char out[65]) {
  if (!t) return false;
  size_t k = 0;
  for (const char* p = t; *p; p++) {
    char c = *p;
    if (c == ':' || c == ' ') continue;
    if (c >= 'A' && c <= 'F') c = (char)(c - 'A' + 'a');
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    if (k >= 64) return false;
    out[k++] = c;
  }
  if (k != 64) return false;
  out[64] = 0;
  return true;
}

// ---- chunks -----------------------------------------------------------------------------------------------------
size_t Framer::add(const int16_t* s, size_t n) {
  size_t room = CHUNK_MAX / 2 - n_;
  if (n > room) n = room;
  if (n) memcpy(buf_ + n_, s, n * sizeof(int16_t));
  n_ += n;
  return n;
}

void sign(const uint8_t key[32], const char* gwId, const char* ts, const char* nonce, const char* method,
          const char* path, const char* audioId, const char* seq, bool end, const void* body, size_t len, char out[65]) {
  char bh[65];
  proto::bodyHash(body, len, bh);
  crypto::HmacSha256 m;
  m.begin(key, 32);
  m.update("zigmon-gw-audio-v1\n");
  const char* parts[] = {gwId, ts, nonce, method, path, audioId, seq, end ? "1" : "0"};
  for (const char* x : parts) {
    m.update(x ? x : "");
    m.update("\n");
  }
  m.update(bh);
  uint8_t mac[crypto::SHA256_LEN];
  m.finish(mac);
  toHex(mac, sizeof mac, out);
}

bool parseHead(const char* buf, size_t len, int* status, long* contentLength, bool* chunked, size_t* bodyAt) {
  *status = 0;
  *contentLength = -1;
  *chunked = false;
  *bodyAt = 0;
  size_t end = 0;
  for (size_t i = 0; i + 3 < len; i++)
    if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') {
      end = i + 4;
      break;
    }
  if (!end) return false;
  if (len < 12 || strncmp(buf, "HTTP/1.", 7) != 0 || buf[8] != ' ') return false;
  int st = 0;
  for (int i = 9; i < 12; i++) {
    if (buf[i] < '0' || buf[i] > '9') return false;
    st = st * 10 + (buf[i] - '0');
  }
  *status = st;
  // the header lines, case-insensitively
  size_t i = 0;
  while (i < end && buf[i] != '\n') i++;
  i++;
  while (i < end) {
    size_t j = i;
    while (j < end && buf[j] != '\r' && buf[j] != '\n') j++;
    size_t ll = j - i;
    const char* l = buf + i;
    if (ll > 15 && !strncasecmpN(l, "content-length:", 15)) {
      long v = 0;
      size_t k = 15;
      while (k < ll && l[k] == ' ') k++;
      bool any = false;
      for (; k < ll && l[k] >= '0' && l[k] <= '9'; k++) {
        v = v * 10 + (l[k] - '0');
        any = true;
        if (v > 0x7fffffffL / 10) break;
      }
      if (any) *contentLength = v;
    } else if (ll > 18 && !strncasecmpN(l, "transfer-encoding:", 18)) {
      for (size_t k = 18; k + 7 <= ll; k++)
        if (!strncasecmpN(l + k, "chunked", 7)) *chunked = true;
    }
    i = j;
    while (i < end && (buf[i] == '\r' || buf[i] == '\n')) i++;
  }
  *bodyAt = end;
  return true;
}

long rangeStart(const char* head, size_t len) {
  for (size_t i = 0; i + 20 < len; i++) {
    if (head[i] != '\n') continue;
    if (strncasecmpN(head + i + 1, "content-range:", 14) != 0) continue;
    size_t k = i + 15;
    while (k < len && head[k] == ' ') k++;
    if (k + 6 > len || strncasecmpN(head + k, "bytes", 5) != 0) return -1;
    k += 5;
    while (k < len && head[k] == ' ') k++;
    long v = 0;
    bool any = false;
    for (; k < len && head[k] >= '0' && head[k] <= '9'; k++) {
      v = v * 10 + (head[k] - '0');
      any = true;
      if (v > 0x7fffffffL / 10) return -1;
    }
    return any ? v : -1;
  }
  return -1;
}

}  // namespace audio
}  // namespace gw
