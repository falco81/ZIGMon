// ZIGMon ESP32 Gateway - the Light remotes module's radio diagnostics as JSON (PROTOCOL.md 11.9.5),
// and the nRF24 driver's Arduino port (lr_nrf24.h). Arduino-side; the logic is lr_diag.h.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "gw_config.h"
#include "lr_diag.h"

#if GW_WITH_RF24
#include <SPI.h>
#endif

namespace gw {
namespace lr {
namespace dg {

#if GW_WITH_RF24
// The nRF24 driver's port (lr_nrf24.h) on the Arduino core: SPI mode 0, MSB first, 8 MHz, on the core's SPI
// (FSPI on an S3) begun on the module's own pins; CSN and CE plain GPIOs (pinMode'd by the module at every
// start, so that whatever touched them in between does not leave them as something else).
struct ArduinoPort {
  SPIClass* spi = &SPI;
  int csnPin = -1, cePin = -1;
  void select(bool on) {
    if (on) {
      spi->beginTransaction(SPISettings(nrf::SPI_HZ, MSBFIRST, SPI_MODE0));
      digitalWrite((uint8_t)csnPin, LOW);
    } else {
      digitalWrite((uint8_t)csnPin, HIGH);
      spi->endTransaction();
    }
  }
  uint8_t xfer(uint8_t b) { return spi->transfer(b); }
  void ce(bool high) {
    if (cePin >= 0) digitalWrite((uint8_t)cePin, high ? HIGH : LOW);
  }
  void waitUs(uint32_t us) { delayMicroseconds(us); }
  void breathe() { delay(1); }   // "Test radio" takes ~1.5 s on the loop task: the other tasks run meanwhile
};
typedef nrf::Driver<ArduinoPort> Nrf24Driver;
#endif

// The registers that matter, read back (the loop task, after a set-up)
struct RegDump {
  bool have;
  uint8_t v[0x1E];
  uint8_t p0[5], p1[5];
  int bad;                       // verifyListen
  char why[64];
  uint8_t var, ch, rate;         // the set-up they were read after
};
void regsOut(const RegDump& d, JsonObject o);

void activityOut(const Activity& a, JsonObject o, int ownWifi, uint16_t dwellUs, uint8_t measure);
// "Test radio" (lr_diag.h RadioTest): the steps, what was sent and heard
void testOut(const RadioTest& t, JsonObject o);
// The gateway's own Wi-Fi made to send (the receiver test's RPD needs something on the air): a UDP socket
// to the Wi-Fi gateway's discard port; -1 when the station is not connected.
int kickOpen();
void kickSend(int fd);
void kickClose(int fd);
void countsOut(const VarCounts& c, JsonArray a, bool plus);
// The groups (and the bytes that change between the real ones of a variant), and (all) every raw capture.
void rawOut(const RawRing& r, JsonObject o, uint32_t nowMs, size_t maxRaw);
void burstsOut(const BleBursts& b, JsonArray a, uint32_t nowMs, bool all);
void layoutOut(const Layout& l, JsonObject o);

}  // namespace dg
}  // namespace lr
}  // namespace gw
