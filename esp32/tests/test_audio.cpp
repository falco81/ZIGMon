// Native unit tests of the audio module's portable logic (firmware 1.12.0, PROTOCOL.md 24, audio_logic.h): the
// 22 050 Hz mono -> 44 100 Hz stereo upsampler, the stereo 44.1/48 kHz -> 16 kHz mono downmix and decimation, the
// level meter, the test tone, the player's queue with its priorities, loops and ducking, the settings' checks, the
// URLs and certificate pins, the capture's chunks and the signature of the calls back to ZIGMon (the vectors are in
// PROTOCOL.md 24.5: ZIGMon checks the same ones). Run with esp32/tests/run.sh.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/audio_logic.h"

using namespace gw::audio;

static int g_fail = 0, g_pass = 0;

#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

#define CHECK_STR(a, b)                                                                   \
  do {                                                                                    \
    std::string _a = (a), _b = (b);                                                       \
    if (_a == _b) g_pass++;                                                               \
    else { g_fail++; printf("  FAIL %s:%d: %s\n    got  %s\n    want %s\n", __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); } \
  } while (0)

static Item item(const char* id, uint8_t prio, int32_t loop = 1) {
  Item it;
  memset(&it, 0, sizeof it);
  snprintf(it.id, sizeof it.id, "%s", id);
  snprintf(it.title, sizeof it.title, "%s", id);
  snprintf(it.url, sizeof it.url, "https://zigmon.example/a?t=%s", id);
  it.priority = prio;
  it.volume = -1;
  it.loop = loop;
  return it;
}

static void testGain() {
  CHECK(gainQ15(0, 100) == 0);
  CHECK(gainQ15(100, 100) == 32767);
  CHECK(gainQ15(50, 100) == 8192);           // (1/2)^2: -12 dB
  CHECK(gainQ15(80, 50) == gainQ15(50, 100));   // capped at max_volume
  CHECK(gainQ15(10, 100) < gainQ15(11, 100));
  CHECK(applyGain(30000, 32767) == 29999);
  CHECK(applyGain(-32768, 32767) == -32767);
  CHECK(applyGain(20000, 16384) == 10000);
  CHECK(avrcpOf(0) == 0 && avrcpOf(100) == 127 && avrcpOf(50) == 64);
  CHECK(volumeOfAvrcp(127) == 100 && volumeOfAvrcp(0) == 0 && volumeOfAvrcp(64) == 50);
  for (int v = 0; v <= 100; v++) CHECK(abs((int)volumeOfAvrcp(avrcpOf((uint8_t)v)) - v) <= 1);
}

// (1.15.3) a play's own volume is relative to the output's: the gateway's fader works on what ZIGMon plays
static void testLiveVolume() {
  CHECK(playVolume(50, 85, 1, 100) == 43);    // 85 % of a gateway at 50 %
  CHECK(playVolume(100, 31, 1, 100) == 31);
  CHECK(playVolume(20, 31, 1, 100) == 6);      // the fader down: the cue follows
  CHECK(playVolume(60, -1, 1, 100) == 60);     // no own volume: the gateway's
  CHECK(playVolume(60, -1, PRIO_MAX, 80) == 80);   // a siren: as loud as allowed
  CHECK(playVolume(10, 90, PRIO_MAX, 100) == 90);  // a siren is not turned down by the fader
  CHECK(playVolume(100, 100, 1, 70) == 70);    // never above the maximum
  CHECK(playVolume(0, 100, 1, 100) == 0);
}

static void testUp2() {
  // 22050 mono -> 44100 stereo: 2 frames per sample, both channels alike, midpoints between samples
  Up2 u;
  u.reset();
  const int16_t in[4] = {100, 300, -100, -32768};
  int16_t out[16];
  CHECK(u.run(in, 4, out, 32767) == 8);
  // the first sample has no predecessor: its midpoint is itself
  CHECK(out[0] == 99 && out[1] == 99 && out[2] == 99 && out[3] == 99);
  CHECK(out[4] == 199 && out[5] == 199);     // (100 + 300) / 2, at unity (32767/32768)
  CHECK(out[6] == 299 && out[7] == 299);
  CHECK(out[8] == 99 && out[10] == -100);    // (300 - 100) / 2
  CHECK(out[14] == -32767);                  // clipped symmetric at unity gain
  // in two pieces exactly as in one
  const int N = 1000;
  std::vector<int16_t> src(N), a(4 * N), b(4 * N);
  for (int i = 0; i < N; i++) src[i] = (int16_t)(10000 * sin(i * 0.05));
  Up2 x, y;
  x.reset();
  y.reset();
  x.run(src.data(), N, a.data(), 20000);
  y.run(src.data(), 333, b.data(), 20000);
  y.run(src.data() + 333, N - 333, b.data() + 4 * 333, 20000);
  CHECK(a == b);
  // a 1 kHz tone keeps its frequency: zero crossings per second stay ~2000 at either rate
  const uint32_t R = 22050;
  std::vector<int16_t> t(R), o(4 * R);
  for (uint32_t i = 0; i < R; i++) t[i] = (int16_t)(16000 * sin(2 * M_PI * 1000.0 * i / R));
  Up2 z;
  z.reset();
  CHECK(z.run(t.data(), R, o.data(), 32767) == 2 * R);
  int zc = 0;
  for (uint32_t i = 1; i < 2 * R; i++) zc += (o[2 * i] >= 0) != (o[2 * (i - 1)] >= 0);   // the left channel
  CHECK(zc > 1990 && zc < 2010);
  // gain 0 is silence
  Up2 s;
  s.reset();
  int16_t q[8];
  s.run(in, 2, q, 0);
  for (int i = 0; i < 8; i++) CHECK(q[i] == 0);
}

static int crossings(const int16_t* s, size_t n) {
  int zc = 0;
  for (size_t i = 1; i < n; i++) zc += (s[i] >= 0) != (s[i - 1] >= 0);
  return zc;
}

static void testDown() {
  // 44.1 kHz stereo (a TV over A2DP) -> 16 kHz mono: the count, the frequency, the level
  for (uint32_t rate : {44100u, 48000u}) {
    Down d;
    d.reset(rate);
    std::vector<int16_t> st(2 * rate), out(17000);
    for (uint32_t i = 0; i < rate; i++) {
      int16_t v = (int16_t)(12000 * sin(2 * M_PI * 440.0 * i / rate));
      st[2 * i] = v;
      st[2 * i + 1] = v;
    }
    size_t n = d.run(st.data(), rate, out.data(), out.size());
    CHECK(n >= 15999 && n <= 16001);         // one second in, one second out
    int zc = crossings(out.data(), n);
    CHECK(zc >= 876 && zc <= 884);           // 440 Hz: 880 crossings a second
    int16_t db = levelDb10(out.data() + 100, n - 200);
    CHECK(db > -125 && db < -110);           // 12000 peak = -8.7 dBFS peak, -11.7 dBFS RMS (in tenths: about -117)
  }
  // L and R are averaged: opposite channels cancel
  Down c;
  c.reset(44100);
  std::vector<int16_t> st(2 * 4410), out(2000);
  for (int i = 0; i < 4410; i++) {
    st[2 * i] = (int16_t)(8000 * sin(i * 0.1));
    st[2 * i + 1] = (int16_t)-st[2 * i];
  }
  size_t n = c.run(st.data(), 4410, out.data(), out.size());
  CHECK(n >= 1599 && n <= 1601);
  bool quiet = true;
  for (size_t i = 0; i < n; i++) quiet = quiet && abs(out[i]) <= 1;
  CHECK(quiet);
  // in pieces exactly as in one
  Down a, b;
  a.reset(44100);
  b.reset(44100);
  std::vector<int16_t> src(2 * 9000), oa(4000), ob(4000);
  for (int i = 0; i < 9000; i++) src[2 * i] = src[2 * i + 1] = (int16_t)(9000 * sin(i * 0.031) + 3000 * sin(i * 0.4));
  size_t na = a.run(src.data(), 9000, oa.data(), oa.size());
  size_t nb = b.run(src.data(), 1234, ob.data(), ob.size());
  nb += b.run(src.data() + 2 * 1234, 9000 - 1234, ob.data() + nb, ob.size() - nb);
  CHECK(na == nb);
  CHECK(memcmp(oa.data(), ob.data(), na * 2) == 0);
  // the filter takes the input's Nyquist away (a 22 kHz tone would alias into the 16 kHz stream)
  Down f;
  f.reset(44100);
  std::vector<int16_t> hi(2 * 4410), ho(2000);
  for (int i = 0; i < 4410; i++) hi[2 * i] = hi[2 * i + 1] = (int16_t)((i & 1) ? 16000 : -16000);
  size_t hn = f.run(hi.data(), 4410, ho.data(), ho.size());
  CHECK(levelDb10(ho.data() + 10, hn - 20) < -500);
  // the output never overruns the caller's room
  Down r;
  r.reset(48000);
  int16_t small[10];
  CHECK(r.run(st.data(), 4410, small, 10) == 10);
  // mono input (an I2S microphone at 22050) works the same
  Down m;
  m.reset(22050);
  std::vector<int16_t> mi(22050), mo(17000);
  for (int i = 0; i < 22050; i++) mi[i] = (int16_t)(10000 * sin(2 * M_PI * 300.0 * i / 22050));
  size_t mn = m.runMono(mi.data(), 22050, mo.data(), mo.size());
  CHECK(mn >= 15999 && mn <= 16001);
  CHECK(crossings(mo.data(), mn) >= 596 && crossings(mo.data(), mn) <= 604);
}

static void testLevel() {
  int16_t z[100] = {0};
  CHECK(levelDb10(z, 100) == -960);
  CHECK(levelDb10(z, 0) == -960);
  int16_t full[100];
  for (int i = 0; i < 100; i++) full[i] = (i & 1) ? 32767 : -32768;
  CHECK(levelDb10(full, 100) == 0);
  int16_t half[100];
  for (int i = 0; i < 100; i++) half[i] = (i & 1) ? 16384 : -16384;
  CHECK(levelDb10(half, 100) == -60);          // -6.0 dBFS
  Meter m;
  m.feed(half, 100);
  m.feed(z, 100);
  CHECK(m.lastDb10 == -960);
  CHECK(m.take() == -60);
  CHECK(m.take() == -960);                     // a new window
}

static void testTone() {
  const uint32_t n = testSoundSamples();
  CHECK(n == 3 * 3307 + 2 * 1323);
  std::vector<int16_t> s(n + 10);
  size_t got = 0;
  while (got < n) {
    size_t k = testSound(s.data() + got, 777, (uint32_t)got);
    CHECK(k > 0);
    got += k;
  }
  CHECK(got == n);
  CHECK(testSound(s.data(), 10, n) == 0);
  CHECK(s[0] == 0);                            // faded in
  int peak = 0;
  for (size_t i = 0; i < n; i++) peak = abs(s[i]) > peak ? abs(s[i]) : peak;
  CHECK(peak > 11000 && peak <= 12000);
  // the gaps are silent; the first beep is 880 Hz
  bool gap = true;
  for (size_t i = 3307 + 10; i < 3307 + 1300; i++) gap = gap && s[i] == 0;
  CHECK(gap);
  int zc = crossings(s.data(), 3307);
  CHECK(zc >= 258 && zc <= 270);               // 880 Hz for 150 ms: 264 crossings
  int16_t t[50];
  CHECK(tone(t, 50, 1000, 16000, 0, 20, 1000) == 20);
  CHECK(tone(t, 50, 1000, 16000, 20, 20, 1000) == 0);
}

static void testPlayer() {
  Player p;
  p.clear();
  uint8_t at = 9;
  // nothing plays: it starts
  CHECK(p.play(item("music", 0), true, 1000, &at) == P_STARTED && at == 0);
  CHECK(p.playing() && !strcmp(p.current()->id, "music"));
  uint32_t g = p.generation();
  p.progress(44100);
  // equal priority queues
  CHECK(p.play(item("song2", 0), true, 1100, &at) == P_QUEUED && at == 1);
  CHECK(p.generation() == g);
  // a doorbell (priority 2) preempts the music and ducks it (paused at its place)
  CHECK(p.play(item("bell", 2), true, 1200, &at) == P_STARTED);
  CHECK(!strcmp(p.current()->id, "bell") && p.generation() != g);
  CHECK(p.ducked() && !strcmp(p.ducked()->id, "music") && p.ducked()->offset == 44100);
  // a siren (3) preempts the doorbell; the doorbell is not music: it is stopped, not ducked
  CHECK(p.play(item("siren", 3, -1), true, 1300, &at) == P_STARTED);
  CHECK(!strcmp(p.current()->id, "siren") && !strcmp(p.ducked()->id, "music"));
  // another siren (equal) waits; lower ones wait behind it
  CHECK(p.play(item("siren2", 3), true, 1400, &at) == P_QUEUED && at == 1);
  CHECK(p.play(item("note", 1), true, 1500, &at) == P_QUEUED && at == 2);   // behind siren2, ahead of song2 (0)
  CHECK(!strcmp(p.queuedAt(0).id, "siren2") && !strcmp(p.queuedAt(1).id, "note") && !strcmp(p.queuedAt(2).id, "song2"));
  // a siren looping until stopped loops
  uint32_t g2 = p.generation();
  CHECK(p.finished(2000) && !strcmp(p.current()->id, "siren") && p.generation() != g2 && p.current()->offset == 0);
  CHECK(p.finished(2500) && !strcmp(p.current()->id, "siren"));
  // stopped by id: the next priority sound (siren2) plays, the ducked music still waits
  CHECK(p.stop("siren", 3000));
  CHECK(!strcmp(p.current()->id, "siren2") && p.ducked());
  // siren2 ends: what waits above the ducked music's priority plays first (note, 1), then the music resumes where it was,
  // before what waits at its own priority or below (song2, 0)
  CHECK(p.finished(3100));
  CHECK(!strcmp(p.current()->id, "note") && p.ducked());
  CHECK(p.finished(4000));
  CHECK(!strcmp(p.current()->id, "music") && p.current()->offset == 44100 && !p.ducked());
  CHECK(p.current()->startedMs == 1000);       // its own start kept
  CHECK(p.finished(4100) && !strcmp(p.current()->id, "song2"));
  CHECK(!p.finished(4200) && !p.playing());
  // without ducking the music is stopped, not paused
  p.clear();
  p.play(item("music", 0), false, 1, &at);
  p.play(item("bell", 2), false, 2, &at);
  CHECK(!p.ducked());
  CHECK(!p.finished(3) && !p.playing());
  // a priority-1 sound over music does not duck it (only >= 2 ducks)
  p.clear();
  p.play(item("music", 0), true, 1, &at);
  p.play(item("ping", 1), true, 2, &at);
  CHECK(!p.ducked() && !strcmp(p.current()->id, "ping"));
  // the queue holds 8
  p.clear();
  p.play(item("a", 3), true, 1, &at);
  char id[16];
  for (int i = 0; i < 8; i++) {
    snprintf(id, sizeof id, "q%d", i);
    CHECK(p.play(item(id, 1), true, 2, &at) == P_QUEUED);
  }
  CHECK(p.play(item("q9", 1), true, 2, &at) == P_FULL);
  CHECK(p.queued() == 8);
  // the same id again replaces the waiting one (no duplicates)
  CHECK(p.play(item("q3", 2), true, 3, &at) == P_QUEUED && at == 1 && p.queued() == 8);
  // stop one that waits; stop all
  CHECK(p.stop("q5", 4) && p.queued() == 7);
  CHECK(!p.stop("nope", 4));
  CHECK(p.stop(nullptr, 5) && !p.playing() && p.queued() == 0);
  CHECK(!p.stop("", 6));
  // loops: 3 plays in all
  p.clear();
  p.play(item("x", 1, 3), true, 10, &at);
  CHECK(p.finished(11) && p.current()->played == 1);
  CHECK(p.finished(12) && p.current()->played == 2);
  CHECK(!p.finished(13));
  // a looping one with a time limit
  Item s = item("siren", 3, -1);
  s.untilMs = 5000;
  p.play(s, true, 100, &at);
  CHECK(!p.expired(5000) && p.expired(5100));
  CHECK(p.finished(4000));
  CHECK(!p.finished(5200));
  // bad requests
  CHECK(p.play(item("", 1), true, 1, &at) == P_BAD);
  CHECK(p.play(item("b", 4), true, 1, &at) == P_BAD);
  CHECK(p.play(item("b", 1, 0), true, 1, &at) == P_BAD);
  CHECK(p.play(item("b", 1, 1001), true, 1, &at) == P_BAD);
  // a failed stream: the next one
  p.clear();
  p.play(item("a", 1), true, 1, &at);
  p.play(item("b", 1), true, 1, &at);
  CHECK(p.failed(2) && !strcmp(p.current()->id, "b"));
}

static void testSettings() {
  char buf[96];
  Settings s = defaults();
  Caps bt = capsFor(true), i2s = capsFor(false);
  CHECK(bt.btClassic && bt.a2dpSource && bt.a2dpSink && !bt.i2sOut && !bt.i2sIn);
  CHECK(!i2s.btClassic && i2s.i2sOut && i2s.i2sIn);
  CHECK(s.volume == 60 && s.maxVolume == 100 && s.ducking == 1 && s.recordMaxS == 120 && s.liveMaxS == 600);
  CHECK(!strcmp(s.btPin, "0000") && s.role == R_SPEAKER && !i2sOutSet(s) && !i2sInSet(s));
  CHECK(check(s, bt, buf, sizeof buf) == nullptr);
  CHECK(check(s, i2s, buf, sizeof buf) == nullptr);
  Settings b = s;
  b.role = R_BOTH;
  CHECK(check(b, bt, buf, sizeof buf) != nullptr);   // one Bluetooth role at a time
  CHECK(check(b, i2s, buf, sizeof buf) == nullptr);
  b = s; b.volume = 101;
  CHECK(check(b, bt, buf, sizeof buf) != nullptr);
  b = s; snprintf(b.btPin, sizeof b.btPin, "12a4");
  CHECK(check(b, bt, buf, sizeof buf) != nullptr);
  b = s; snprintf(b.btPin, sizeof b.btPin, "123");
  CHECK(check(b, bt, buf, sizeof buf) != nullptr);
  b = s; snprintf(b.btName, sizeof b.btName, "Bad \"name\"");
  CHECK(check(b, bt, buf, sizeof buf) != nullptr);
  b = s; b.recordMaxS = 0;
  CHECK(check(b, bt, buf, sizeof buf) != nullptr);
  // (1.15.10) the M5Stack Core2: Bluetooth AND its built-in speaker on fixed I2S pins - its settings save
  {
    Caps c2 = capsFor(true);
    c2.i2sOut = true;
    Settings k = s;
    k.i2sBclk = 12; k.i2sLrclk = 0; k.i2sDout = 2;
    CHECK(check(k, c2, buf, sizeof buf) == nullptr);
    CHECK(check(k, bt, buf, sizeof buf) != nullptr);      // a Bluetooth board without I2S: still refused
    k.micSck = 5; k.micWs = 6; k.micSd = 7;
    CHECK(check(k, c2, buf, sizeof buf) != nullptr);      // no I2S microphone on it
  }
  // I2S: all three or none; no pin twice; none on the Bluetooth board
  b = s; b.i2sBclk = 26; b.i2sLrclk = 25;
  CHECK(check(b, i2s, buf, sizeof buf) != nullptr);
  b.i2sDout = 22;
  CHECK(check(b, i2s, buf, sizeof buf) == nullptr && i2sOutSet(b));
  CHECK(check(b, bt, buf, sizeof buf) != nullptr);
  b.micSck = 26; b.micWs = 33; b.micSd = 34;
  CHECK(check(b, i2s, buf, sizeof buf) != nullptr && strstr(buf, "the same GPIO 26"));
  b.micSck = 32;
  CHECK(check(b, i2s, buf, sizeof buf) == nullptr && i2sInSet(b));
  b = s; b.ampSd = 4;
  CHECK(check(b, i2s, buf, sizeof buf) != nullptr);
  b = s; b.micSd = 49;
  CHECK(check(b, i2s, buf, sizeof buf) != nullptr);
  // roles
  CHECK(parseRole("speaker") == R_SPEAKER && parseRole("headphones") == R_HEADPHONES && parseRole("microphone") == R_HEADPHONES);
  CHECK(parseRole("both") == R_BOTH && parseRole("off") == R_OFF && parseRole("loud") == -1 && parseRole(nullptr) == -1);
  CHECK(!strcmp(roleName(R_HEADPHONES), "headphones") && !strcmp(roleName(9), "off"));
  CHECK(roleWantsOut(R_SPEAKER) && roleWantsOut(R_BOTH) && !roleWantsOut(R_HEADPHONES));
  CHECK(roleWantsIn(R_HEADPHONES) && roleWantsIn(R_BOTH) && !roleWantsIn(R_SPEAKER));
  // MACs
  uint8_t m[6];
  char t[18];
  CHECK(parseMac("A0:b1:c2:D3:e4:05", m) && m[0] == 0xa0 && m[5] == 0x05 && macSet(m));
  macText(m, t);
  CHECK_STR(t, "a0:b1:c2:d3:e4:05");
  CHECK(parseMac("a0-b1-c2-d3-e4-05", m));
  CHECK(parseMac("", m) && !macSet(m));
  CHECK(!parseMac("a0:b1:c2:d3:e4", m) && !parseMac("a0:b1:c2:d3:e4:0g", m) && !parseMac("a0b1c2d3e4f5a0b1c", m));
}

static void testUrl() {
  Url u;
  CHECK(parseUrl("https://zigmon.local/index.php?api=esp-audio&t=abc", &u) == nullptr);
  CHECK(u.tls && u.port == 443 && !strcmp(u.host, "zigmon.local") && !strcmp(u.path, "/index.php?api=esp-audio&t=abc"));
  CHECK(parseUrl("http://192.0.2.10:8080/a", &u) == nullptr && !u.tls && u.port == 8080 && !strcmp(u.host, "192.0.2.10"));
  CHECK(parseUrl("https://host", &u) == nullptr && !strcmp(u.path, "/"));
  CHECK(parseUrl("ftp://x/y", &u) != nullptr);
  CHECK(parseUrl("https://user@x/y", &u) != nullptr);
  CHECK(parseUrl("https://x:0/y", &u) != nullptr);
  CHECK(parseUrl("https://x:70000/y", &u) != nullptr);
  CHECK(parseUrl("https://x y/z", &u) != nullptr);
  CHECK(parseUrl("https://[::1]/z", &u) != nullptr);
  CHECK(parseUrl("", &u) != nullptr && parseUrl(nullptr, &u) != nullptr);
  char pin[65];
  CHECK(parsePin("AB:CD:EF:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89", pin));
  CHECK_STR(pin, "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
  CHECK(!parsePin("abcd", pin) && !parsePin("zz", pin));
  CHECK(!parsePin("abcdef0123456789abcdef0123456789abcdef0123456789abcdef012345678900", pin));
}

static void testChunks() {
  Framer f;
  f.reset();
  std::vector<int16_t> s(10000);
  for (size_t i = 0; i < s.size(); i++) s[i] = (int16_t)i;
  size_t took = f.add(s.data(), s.size());
  CHECK(took == CHUNK_MAX / 2 && f.ready() && f.bytes() == 8192 && f.seq() == 0);
  CHECK(f.data()[0] == 0 && f.data()[2] == 1 && f.data()[3] == 0);   // little endian on the wire
  CHECK(f.add(s.data(), 5) == 0);                 // full: nothing more until sent
  f.sent();
  CHECK(f.seq() == 1 && f.bytes() == 0 && !f.ready());
  CHECK(f.add(s.data() + took, 100) == 100 && f.bytes() == 200 && !f.ready());
  // one second at 16 kHz is 32000 bytes: 4 chunks (3 full, the 4th the rest)
  CHECK(CHUNK_MAX == 8192);
  // the signature (PROTOCOL.md 24.5's vectors)
  uint8_t key[32];
  for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
  const uint8_t body[4] = {1, 0, 2, 0};
  char sig[65];
  sign(key, "gw-test-01", "1767225600", "00112233445566778899aabbccddeeff", "POST", "/index.php?api=esp-audio-up&t=abc",
       "rec-1", "3", true, body, 4, sig);
  CHECK_STR(sig, "c44558cdfe7d1a8788985c4073d375b3ea89878e7b8b510325916e37e1f4aea6");
  sign(key, "gw-test-01", "1767225600", "00112233445566778899aabbccddeeff", "GET", "/index.php?api=esp-audio&t=xyz",
       "snd-7", "", false, nullptr, 0, sig);
  CHECK_STR(sig, "69e0d373c1ba6ecace6f793d801dd3c60a3a438df30d221a2063adf3237e0133");
  // the HTTP answer's head
  const char* h = "HTTP/1.1 206 Partial Content\r\nContent-Type: audio/L16\r\ncontent-length: 1234\r\n"
                  "Content-Range: bytes 4096-5329/9000\r\n\r\nDATA";
  int st;
  long cl;
  bool ch;
  size_t at;
  CHECK(parseHead(h, strlen(h), &st, &cl, &ch, &at) && st == 206 && cl == 1234 && !ch && !strcmp(h + at, "DATA"));
  CHECK(rangeStart(h, at) == 4096);
  const char* c = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
  CHECK(parseHead(c, strlen(c), &st, &cl, &ch, &at) && st == 200 && cl == -1 && ch);
  CHECK(rangeStart(c, strlen(c)) == -1);
  CHECK(!parseHead("HTTP/1.1 200 OK\r\nX: y\r\n", 23, &st, &cl, &ch, &at));   // not complete yet
  CHECK(!parseHead("SSH-2.0\r\n\r\n", 11, &st, &cl, &ch, &at));
}

// (1.14.0) the screen's siren: a continuous wail, the same samples however it is cut into pieces
static void testSiren() {
  const uint32_t per = sirenPeriodSamples();
  CHECK(per == 2 * 13230);
  std::vector<int16_t> a(3 * per), b(3 * per);
  sirenSound(a.data(), a.size(), 0);
  for (size_t got = 0; got < b.size();) {
    size_t k = b.size() - got < 333 ? b.size() - got : 333;
    CHECK(sirenSound(b.data() + got, k, (uint32_t)got) == k);
    got += k;
  }
  CHECK(a == b);
  int peak = 0, jump = 0;
  for (size_t i = 0; i < a.size(); i++) {
    peak = abs(a[i]) > peak ? abs(a[i]) : peak;
    if (i) jump = abs(a[i] - a[i - 1]) > jump ? abs(a[i] - a[i - 1]) : jump;
  }
  CHECK(peak > 13000 && peak <= 14000);
  CHECK(jump < 6500);   // 1500 Hz at 22 050 Hz moves ~0.43 rad a sample: no clicks at the turns
  // zero crossings: slow at the bottom of the sweep (~650 Hz), fast at the top (~1500 Hz)
  auto zc = [&](size_t from, size_t len) {
    int z = 0;
    for (size_t i = from + 1; i < from + len; i++) z += (a[i - 1] < 0) != (a[i] < 0);
    return z;
  };
  int lo = zc(0, 1102), hi = zc(per / 2 - 551, 1102);   // 50 ms each
  CHECK(lo > 55 && lo < 85 && hi > 135 && hi < 165);
}

// (1.15.9) Bluetooth Classic only when the settings need it, and only with room for it: a Core2 started it always, and
// then ran out of internal RAM with Wi-Fi and HTTPS (abort, a restart loop)
static void testBtNeeded() {
  CHECK(!btNeeded(R_OFF, true, false, false) && !btNeeded(R_OFF, false, false, false));   // off: never
  CHECK(btNeeded(R_SPEAKER, false, true, true));                                           // not a Core2: its role
  CHECK(!btNeeded(R_SPEAKER, true, true, true));                                           // Core2, built-in speaker + mic
  CHECK(btNeeded(R_SPEAKER, true, false, true));                                           // ... the Bluetooth speaker
  CHECK(btNeeded(R_SPEAKER, true, true, false));                                           // ... recording from the link
  CHECK(btNeeded(R_HEADPHONES, true, true, true));                                         // headphones: a TV sends
  CHECK(!btNeeded(R_BOTH, true, true, true) && btNeeded(R_BOTH, true, false, true));
  CHECK(!btRoom(81 * 1024, 79 * 1024));                                                    // the Core2 after HTTPS
  CHECK(!btRoom(150 * 1024, 20 * 1024));                                                   // no large enough block
  CHECK(btRoom(120 * 1024, 64 * 1024));
  // (audio 1.3.0) with PSRAM: the internal need is the tasks' stacks, their TCBs, the small allocations, a margin
  BtNeed n = btNeedPsram();
  CHECK(n.stacks == 8192 + 8192 + 2048 + 3584 && n.stacks == 22016);
  CHECK(n.total() == 22016 + 1600 + 8192 + 16384 && n.total() == 48192 && n.block() == 9216);
  CHECK(btRoom(81 * 1024, 79 * 1024, true));                                               // the Core2 after HTTPS: room now
  CHECK(!btRoom(81 * 1024, 79 * 1024, false));                                             // ... not without PSRAM
  CHECK(!btRoom(47 * 1024, 40 * 1024, true) && btRoom(48 * 1024, 9 * 1024, true) && !btRoom(80 * 1024, 8 * 1024, true));
  // the safety net: found RUNNING at a boot -> off and kept off (BLOCKED) until chosen again
  uint8_t now = 9;
  bool died = true;
  CHECK(btTryBoot(BTTRY_IDLE, &now, &died) && now == BTTRY_IDLE && !died);
  CHECK(!btTryBoot(BTTRY_RUNNING, &now, &died) && now == BTTRY_BLOCKED && died);
  CHECK(!btTryBoot(BTTRY_BLOCKED, &now, &died) && now == BTTRY_BLOCKED && !died);           // the next boot: still off
  CHECK(btTryBoot(77, &now, &died) && now == BTTRY_IDLE);                                   // garbage: as none
  CHECK(!btTrySettled(0, 500000) && !btTrySettled(1000, 90999) && btTrySettled(1000, 91000));
  CHECK(btTrySettled(0xFFFFF000u, 0xFFFFF000u + 90000u));                                   // across millis()'s wrap
  CHECK(btTryAfterSettings(BTTRY_BLOCKED, true) == BTTRY_IDLE && btTryAfterSettings(BTTRY_BLOCKED, false) == BTTRY_BLOCKED);
  CHECK(btTryAfterSettings(BTTRY_RUNNING, false) == BTTRY_RUNNING);
}

// (1.4.0) the scan's "Audio devices only": by the Class of Device's major class, not the Rendering bit (printers)
static void testCod() {
  CHECK(codMajor(0x240404) == 0x04 && codAudio(0x240404));        // a loudspeaker (Audio/Video, wearable headset 0x0404)
  CHECK(codAudio(0x200414));                                       // Audio/Video, loudspeaker
  CHECK(!codAudio(0x5A020C));                                      // a smartphone (Phone major, Audio service bit set)
  CHECK(!codAudio(0x3C010C));                                      // a laptop
  CHECK(!codAudio(0x040680));                                      // a printer: the Rendering bit alone is not audio
  CHECK(!codAudio(0x000000) && !strcmp(codMajorName(0x000000), "other"));
  CHECK(codAudio(0x201F00) && !codAudio(0x001F00));                // uncategorised: only with the Audio service
  CHECK(!strcmp(codMajorName(0x5A020C), "phone") && !strcmp(codMajorName(0x240404), "audio"));
}

int main() {
  testCod();
  testBtNeeded();
  testLiveVolume();
  testGain();
  testUp2();
  testDown();
  testLevel();
  testTone();
  testSiren();
  testPlayer();
  testSettings();
  testUrl();
  testChunks();
  printf("audio: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
