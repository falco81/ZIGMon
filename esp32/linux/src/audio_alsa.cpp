// (Pi) ESP-IDF's I2S standard-mode channel API (driver/i2s_std.h), as the audio module uses it, over ALSA: a TX
// channel writes its 16-bit samples to the output device(s) gwLinuxAudioRoute() named (the HAT's DAC, a Bluetooth
// speaker through bluez-alsa, or both), an RX channel reads 16-bit mono from the input device and hands it back as
// 32-bit samples (as the I2S microphone's, so the module's >> 14 gives the 16-bit sample back). libasound is loaded
// at run time (dlopen), so the program builds without ALSA's headers and runs where it is missing (no sound then).
#include <driver/i2s_std.h>

#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "linux_audio.h"
#include "linux_pihw.h"

namespace {

// ---- the few libasound calls, by dlopen --------------------------------------------------------------------------
typedef struct _snd_pcm snd_pcm_t;
enum { SND_PCM_STREAM_PLAYBACK = 0, SND_PCM_STREAM_CAPTURE = 1, SND_PCM_FORMAT_S16_LE = 2, SND_PCM_ACCESS_RW_INTERLEAVED = 3 };
struct Alsa {
  bool tried = false, ok = false;
  int (*open)(snd_pcm_t**, const char*, int, int);
  int (*set_params)(snd_pcm_t*, int, int, unsigned, unsigned, int, unsigned);
  long (*writei)(snd_pcm_t*, const void*, unsigned long);
  long (*readi)(snd_pcm_t*, void*, unsigned long);
  int (*recover)(snd_pcm_t*, int, int);
  int (*drain)(snd_pcm_t*);
  int (*close)(snd_pcm_t*);
  const char* (*strerror)(int);
} A;
std::mutex g_mx;
bool alsa() {
  if (A.tried) return A.ok;
  A.tried = true;
  void* h = dlopen("libasound.so.2", RTLD_NOW);
  if (!h) return false;
  A.open = (int (*)(snd_pcm_t**, const char*, int, int))dlsym(h, "snd_pcm_open");
  A.set_params = (int (*)(snd_pcm_t*, int, int, unsigned, unsigned, int, unsigned))dlsym(h, "snd_pcm_set_params");
  A.writei = (long (*)(snd_pcm_t*, const void*, unsigned long))dlsym(h, "snd_pcm_writei");
  A.readi = (long (*)(snd_pcm_t*, void*, unsigned long))dlsym(h, "snd_pcm_readi");
  A.recover = (int (*)(snd_pcm_t*, int, int))dlsym(h, "snd_pcm_recover");
  A.drain = (int (*)(snd_pcm_t*))dlsym(h, "snd_pcm_drain");
  A.close = (int (*)(snd_pcm_t*))dlsym(h, "snd_pcm_close");
  A.strerror = (const char* (*)(int))dlsym(h, "snd_strerror");
  A.ok = A.open && A.set_params && A.writei && A.readi && A.recover && A.drain && A.close && A.strerror;
  return A.ok;
}

std::string g_out = "default", g_in = "default", g_err;

struct Sink {
  std::string dev;
  snd_pcm_t* pcm = nullptr;
  int fd = -1;   // the tests' file
};

std::string sinkDir() { const char* d = getenv("ZGW_AUDIO_SINK"); return d && *d ? d : ""; }
std::string fileFor(const std::string& dev) {
  std::string n;
  for (char c : dev) n += (isalnum((unsigned char)c) || c == '-' || c == '_') ? c : '_';
  return sinkDir() + "/" + n + ".raw";
}

}  // namespace

struct i2s_channel_obj_t {
  bool tx = true;
  unsigned rate = 22050, channels = 2, bits = 16;
  bool enabled = false;
  std::vector<Sink> sinks;
};

void gwLinuxAudioRoute(const char* out, const char* in) {
  std::lock_guard<std::mutex> g(g_mx);
  if (out) g_out = *out ? out : "default";   // nullptr: as it was
  if (in) g_in = *in ? in : "default";
}
const char* gwLinuxAudioLastError() { return g_err.c_str(); }

esp_err_t i2s_new_channel(const i2s_chan_config_t*, i2s_chan_handle_t* tx, i2s_chan_handle_t* rx) {
  if (tx) { *tx = new i2s_channel_obj_t(); (*tx)->tx = true; }
  if (rx) { *rx = new i2s_channel_obj_t(); (*rx)->tx = false; }
  return ESP_OK;
}
esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t h, const i2s_std_config_t* c) {
  if (!h || !c) return ESP_ERR_INVALID_ARG;
  h->rate = c->clk_cfg.sample_rate_hz;
  h->channels = c->slot_cfg.slot_mode == I2S_SLOT_MODE_STEREO ? 2 : 1;
  h->bits = (unsigned)c->slot_cfg.data_bit_width;
  return ESP_OK;
}
esp_err_t i2s_channel_enable(i2s_chan_handle_t h) {
  if (!h) return ESP_ERR_INVALID_ARG;
  if (h->enabled) return ESP_OK;
  std::string route;
  {
    std::lock_guard<std::mutex> g(g_mx);
    route = h->tx ? g_out : g_in;
    g_err.clear();
  }
  std::vector<std::string> devs;
  size_t s = 0;
  while (s <= route.size()) {
    size_t e = route.find('|', s);
    std::string d = route.substr(s, e == std::string::npos ? std::string::npos : e - s);
    if (!d.empty()) devs.push_back(d);
    if (e == std::string::npos) break;
    s = e + 1;
  }
  if (!h->tx && devs.size() > 1) devs.resize(1);
  std::string dir = sinkDir();
  for (auto& d : devs) {
    Sink k;
    k.dev = d;
    if (!dir.empty()) {
      std::string f = h->tx ? fileFor(d) : dir + "/in.raw";
      k.fd = open(f.c_str(), h->tx ? (O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC) : (O_RDONLY | O_CLOEXEC), 0644);
      if (k.fd < 0) { g_err = "cannot open " + f; continue; }
    } else {
      if (!alsa()) { g_err = "no ALSA (libasound.so.2)"; continue; }
      // the stream as the module makes it: 16-bit at its rate; ALSA's plug converts for the card (or bluez-alsa)
      // (Pi) "default" with the Pirate Audio HAT's DAC (dtoverlay=hifiberry-dac): that card, not HDMI
      std::string dev = d;
      if (dev == "default" && h->tx && pihwDacCard()) dev = "plughw:CARD=sndrpihifiberry,DEV=0";
      int rc = A.open(&k.pcm, dev.c_str(), h->tx ? SND_PCM_STREAM_PLAYBACK : SND_PCM_STREAM_CAPTURE, 0);
      if (rc >= 0) rc = A.set_params(k.pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED, h->tx ? h->channels : 1,
                                     h->rate, 1, 200000);
      if (rc < 0) {
        g_err = d + ": " + A.strerror(rc);
        if (k.pcm) A.close(k.pcm);
        continue;
      }
    }
    h->sinks.push_back(k);
  }
  if (h->sinks.empty()) return ESP_FAIL;
  h->enabled = true;
  return ESP_OK;
}
static void closeAll(i2s_chan_handle_t h) {
  for (auto& k : h->sinks) {
    if (k.pcm) { if (h->tx) A.drain(k.pcm); A.close(k.pcm); }
    if (k.fd >= 0) close(k.fd);
  }
  h->sinks.clear();
  h->enabled = false;
}
esp_err_t i2s_channel_disable(i2s_chan_handle_t h) {
  if (!h) return ESP_ERR_INVALID_ARG;
  closeAll(h);
  return ESP_OK;
}
esp_err_t i2s_del_channel(i2s_chan_handle_t h) {
  if (!h) return ESP_ERR_INVALID_ARG;
  closeAll(h);
  delete h;
  return ESP_OK;
}
esp_err_t i2s_channel_write(i2s_chan_handle_t h, const void* src, size_t size, size_t* written, uint32_t) {
  if (written) *written = 0;
  if (!h || !h->enabled || !h->tx) return ESP_ERR_INVALID_STATE;
  size_t frame = h->channels * 2;
  unsigned long frames = size / frame;
  bool any = false;
  for (auto& k : h->sinks) {
    if (k.fd >= 0) {
      if (::write(k.fd, src, frames * frame) == (ssize_t)(frames * frame)) any = true;
      continue;
    }
    const uint8_t* p = (const uint8_t*)src;
    unsigned long left = frames;
    while (left) {
      long n = A.writei(k.pcm, p, left);
      if (n < 0) {
        if (A.recover(k.pcm, (int)n, 1) < 0) break;   // an underrun (or the speaker gone): recover once more
        continue;
      }
      left -= (unsigned long)n;
      p += (size_t)n * frame;
    }
    if (!left) any = true;
  }
  if (!any) return ESP_FAIL;
  if (written) *written = frames * frame;
  // a test file is not paced by a clock: as fast as real time, so the module's timing (progress, stop) holds
  if (h->sinks.size() && h->sinks[0].fd >= 0) usleep((useconds_t)((uint64_t)frames * 1000000ULL / h->rate));
  return ESP_OK;
}
esp_err_t i2s_channel_read(i2s_chan_handle_t h, void* dest, size_t size, size_t* got, uint32_t timeout) {
  if (got) *got = 0;
  if (!h || !h->enabled || h->tx || h->sinks.empty()) return ESP_ERR_INVALID_STATE;
  // the module asks for 32-bit samples: read that many 16-bit ones
  size_t want = size / 4;
  int16_t tmp[1024];
  if (want > 1024) want = 1024;
  long n;
  Sink& k = h->sinks[0];
  if (k.fd >= 0) {
    ssize_t r = ::read(k.fd, tmp, want * 2);
    if (r <= 0) { usleep(timeout * 1000); return ESP_ERR_TIMEOUT; }
    n = r / 2;
    usleep((useconds_t)((uint64_t)n * 1000000ULL / h->rate));
  } else {
    n = A.readi(k.pcm, tmp, want);
    if (n < 0) { A.recover(k.pcm, (int)n, 1); return ESP_ERR_TIMEOUT; }
  }
  int32_t* o = (int32_t*)dest;
  for (long i = 0; i < n; i++) o[i] = (int32_t)tmp[i] << 14;
  if (got) *got = (size_t)n * 4;
  return ESP_OK;
}
