// ZIGMon ESP32 Gateway - the Light remotes module's 2.4 GHz radio interface (see lr_radio.h).
#include "lr_radio.h"

#include <string.h>

#include "lr_model.h"

namespace gw {
namespace lr {

bool operator==(const GfskCfg& a, const GfskCfg& b) {
  return a.rate == b.rate && a.dev == b.dev && a.syncBits == b.syncBits && a.sync == b.sync && a.len == b.len &&
         a.flags == b.flags && a.preamble == b.preamble;
}

bool nrfAsGfsk(uint8_t rate, uint8_t aw, const uint8_t* addr, uint8_t len, GfskCfg* c, uint8_t* lead, uint8_t* extra) {
  if (aw < 2 || aw > 5 || !len) return false;
  memset(c, 0, sizeof *c);
  // the nRF24L01+'s deviations: 160 kHz at 250 kbps and 1 Mbps, 320 kHz at 2 Mbps (the EFR32 picks
  // its nearest PHY: 200 / 400 kHz, the lowest modulation index its 2FSK demodulator takes)
  if (rate == RATE_2M) { c->rate = 2; c->dev = 320000; }
  else if (rate == RATE_250K) { c->rate = 0; c->dev = 160000; }
  else { c->rate = 1; c->dev = 160000; }
  uint8_t syncBytes = aw > 4 ? 4 : aw;
  // on the air: addr[aw-1] first
  uint32_t s = 0;
  for (uint8_t i = 0; i < syncBytes; i++) s = (s << 8) | addr[aw - 1 - i];
  c->sync = s;
  c->syncBits = (uint8_t)(8 * syncBytes);
  *extra = aw > 4 ? 1 : 0;
  *lead = aw > 4 ? addr[0] : 0;
  if (len + *extra > 63) return false;
  c->len = (uint8_t)(len + *extra);
  c->flags = 0;
  c->preamble = 8;   // one byte, as an nRF24
  return true;
}

bool EfrRadio::start(const Settings& s, char* problem, size_t cap) {
  (void)s;
  listening_ = false;
  if (!link_ || !link_->ready()) {
    const char* p = link_ ? link_->problem() : "no EFR32 on this board";
    if (cap) {
      strncpy(problem, p && *p ? p : "the EFR32 is not ready", cap - 1);
      problem[cap - 1] = 0;
    }
    return false;
  }
  if (cap) problem[0] = 0;
  return true;
}

void EfrRadio::stop() {
  if (link_ && listening_) link_->stopListen();
  listening_ = false;
}

void EfrRadio::listen(uint8_t ch, uint8_t rate, uint8_t aw, const uint8_t* addr, uint8_t len) {
  GfskCfg c;
  uint8_t lead, extra;
  if (!link_ || !nrfAsGfsk(rate, aw, addr, len, &c, &lead, &extra)) return;
  cfg_ = c;
  lead_ = lead;
  extra_ = extra;
  len_ = len;
  listening_ = true;
  link_->listen(c, ch);
}

bool EfrRadio::poll(uint8_t* buf, uint8_t len) {
  if (!link_ || !listening_) return false;
  uint8_t ch, n, d[64];
  int8_t rssi;
  while (link_->poll(&ch, &rssi, d, sizeof d, &n)) {
    if (n != (uint8_t)(len + extra_) || len != len_ || (extra_ && d[0] != lead_)) {
      dropped_++;
      continue;
    }
    memcpy(buf, d + extra_, len);
    return true;
  }
  return false;
}

void EfrRadio::send(const uint8_t* chs, uint8_t nch, uint8_t rate, uint8_t aw, const uint8_t* addr, const uint8_t* data,
                    uint8_t len, uint16_t repeats) {
  GfskCfg c;
  uint8_t lead, extra;
  if (!link_ || !nrfAsGfsk(rate, aw, addr, len, &c, &lead, &extra)) return;
  uint8_t d[64];
  d[0] = lead;
  memcpy(d + extra, data, len);
  link_->send(c, chs, nch, d, (uint8_t)(len + extra), repeats ? repeats : 1);
  // the receive configuration of the caller is set again by its next listen() (as with the nRF24)
  listening_ = false;
}

}  // namespace lr
}  // namespace gw
