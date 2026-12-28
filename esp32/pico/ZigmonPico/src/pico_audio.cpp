// (Pico) ESP-IDF's I2S standard-mode channels (driver/i2s_std.h) as the audio module uses them, on arduino-pico's PIO
// I2S: an amplifier (MAX98357A and the like) on DOUT/BCLK/LRCLK, an I2S MEMS microphone (INMP441) on DIN/SCK/WS.
// The RP2350's PIO program puts LRCLK (WS) on the pin after BCLK (SCK): other pairs are refused with a reason.
// When a Bluetooth speaker is the audio route (pico_a2dp.cpp: gwPicoAudioRoute), the output channel's samples go to
// BTstack's A2DP source instead of the pins.
#include <Arduino.h>
#include <I2S.h>
#include <driver/i2s_std.h>

#include <string.h>

#include "pico_audio.h"

struct i2s_channel_obj_t {
  bool tx;
  bool enabled;
  i2s_std_config_t cfg;
  I2S* dev;
  bool toBt;   // this output goes to the Bluetooth speaker
};

namespace {
char g_err[96] = "";
}

const char* gwPicoI2sLastError() { return g_err; }

esp_err_t i2s_new_channel(const i2s_chan_config_t*, i2s_chan_handle_t* tx, i2s_chan_handle_t* rx) {
  if (tx) {
    *tx = new i2s_channel_obj_t();
    (*tx)->tx = true;
  }
  if (rx) {
    *rx = new i2s_channel_obj_t();
    (*rx)->tx = false;
  }
  return ESP_OK;
}
esp_err_t i2s_del_channel(i2s_chan_handle_t h) {
  if (!h) return ESP_ERR_INVALID_ARG;
  if (h->enabled) i2s_channel_disable(h);
  delete h;
  return ESP_OK;
}
esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t h, const i2s_std_config_t* c) {
  if (!h || !c) return ESP_ERR_INVALID_ARG;
  h->cfg = *c;
  return ESP_OK;
}
esp_err_t i2s_channel_enable(i2s_chan_handle_t h) {
  if (!h) return ESP_ERR_INVALID_ARG;
  if (h->enabled) return ESP_ERR_INVALID_STATE;
  const i2s_std_config_t& c = h->cfg;
  int bits = c.slot_cfg.data_bit_width;
  if (h->tx && gwPicoA2dpRouted()) {   // the Bluetooth speaker
    if (!gwPicoA2dpOpen(c.clk_cfg.sample_rate_hz, c.slot_cfg.slot_mode == I2S_SLOT_MODE_STEREO)) {
      snprintf(g_err, sizeof g_err, "the Bluetooth speaker is not connected");
      return ESP_FAIL;
    }
    h->toBt = true;
    h->enabled = true;
    return ESP_OK;
  }
  int bclk = c.gpio_cfg.bclk, ws = c.gpio_cfg.ws, data = h->tx ? c.gpio_cfg.dout : c.gpio_cfg.din;
  if (bclk < 0 || data < 0 || bclk > 29 || data > 29) {
    snprintf(g_err, sizeof g_err, "I2S: no pins set");
    return ESP_ERR_INVALID_ARG;
  }
  if (ws != bclk + 1) {
    snprintf(g_err, sizeof g_err, "on the Pico, WS/LRCLK must be the GPIO right after BCLK/SCK (GPIO %d)", bclk + 1);
    return ESP_ERR_INVALID_ARG;
  }
  I2S* d = new I2S(h->tx ? OUTPUT : INPUT);
  d->setBCLK((pin_size_t)bclk);
  d->setDATA((pin_size_t)data);
  d->setBitsPerSample(bits == 8 ? 16 : bits);
  d->setBuffers(6, 256);
  d->setFrequency((int)c.clk_cfg.sample_rate_hz);
  if (!d->begin()) {
    delete d;
    snprintf(g_err, sizeof g_err, "I2S did not start (no free PIO state machine?)");
    return ESP_FAIL;
  }
  h->dev = d;
  h->enabled = true;
  g_err[0] = 0;
  return ESP_OK;
}
esp_err_t i2s_channel_disable(i2s_chan_handle_t h) {
  if (!h || !h->enabled) return ESP_ERR_INVALID_STATE;
  if (h->toBt) gwPicoA2dpClose();
  if (h->dev) {
    h->dev->end();
    delete h->dev;
    h->dev = nullptr;
  }
  h->toBt = false;
  h->enabled = false;
  return ESP_OK;
}
esp_err_t i2s_channel_write(i2s_chan_handle_t h, const void* src, size_t size, size_t* written, uint32_t timeoutMs) {
  if (written) *written = 0;
  if (!h || !h->enabled || !h->tx) return ESP_ERR_INVALID_STATE;
  bool mono = h->cfg.slot_cfg.slot_mode == I2S_SLOT_MODE_MONO;
  int bits = h->cfg.slot_cfg.data_bit_width;
  if (h->toBt) {
    size_t n = gwPicoA2dpWrite((const int16_t*)src, size / 2, mono, timeoutMs);
    if (written) *written = n * 2;
    return n ? ESP_OK : ESP_ERR_TIMEOUT;
  }
  uint32_t t0 = millis();
  size_t done = 0;
  const uint8_t* b = (const uint8_t*)src;
  if (bits == 16 && mono) {   // one 16-bit sample per frame: the same on both sides (the PIO sends stereo words)
    const int16_t* s = (const int16_t*)src;
    size_t n = size / 2, i = 0;
    while (i < n) {
      if (h->dev->availableForWrite() >= 4) {
        h->dev->write16(s[i], s[i]);
        i++;
      } else if (millis() - t0 >= timeoutMs) {
        break;
      } else {
        delay(1);
      }
    }
    done = i * 2;
  } else {
    size &= ~(size_t)3;
    while (done < size) {
      size_t w = h->dev->write(b + done, size - done);
      done += w;
      if (done >= size) break;
      if (millis() - t0 >= timeoutMs) break;
      if (!w) delay(1);
    }
  }
  if (written) *written = done;
  return done == size ? ESP_OK : ESP_ERR_TIMEOUT;
}
esp_err_t i2s_channel_read(i2s_chan_handle_t h, void* dst, size_t size, size_t* got, uint32_t timeoutMs) {
  if (got) *got = 0;
  if (!h || !h->enabled || h->tx || !h->dev) return ESP_ERR_INVALID_STATE;
  uint32_t t0 = millis();
  size_t done = 0;
  bool mono = h->cfg.slot_cfg.slot_mode == I2S_SLOT_MODE_MONO;
  int bits = h->cfg.slot_cfg.data_bit_width;
  uint8_t* out = (uint8_t*)dst;
  while (done < size) {
    if (mono && bits == 32) {   // a 32-bit slot microphone: the left channel's words
      int32_t l, r;
      if (h->dev->read32(&l, &r)) {
        memcpy(out + done, &l, 4);
        done += 4;
        continue;
      }
    } else if (mono && bits == 16) {
      int16_t l, r;
      if (h->dev->read16(&l, &r)) {
        memcpy(out + done, &l, 2);
        done += 2;
        continue;
      }
    } else {
      size_t n = h->dev->read(out + done, size - done);
      done += n;
      if (n) continue;
    }
    if (millis() - t0 >= timeoutMs) break;
    delay(1);
  }
  if (got) *got = done;
  return done ? ESP_OK : ESP_ERR_TIMEOUT;
}
