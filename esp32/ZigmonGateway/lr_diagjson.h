// ZIGMon ESP32 Gateway - the Light remotes module's radio diagnostics as JSON (PROTOCOL.md 11.9.5),
// and the nRF24 driver with the registers readable (RF24Diag). Arduino-side; the logic is lr_diag.h.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "gw_config.h"
#include "lr_diag.h"

#if GW_WITH_RF24
#include <RF24.h>
#endif

namespace gw {
namespace lr {
namespace dg {

#if GW_WITH_RF24
// RF24 with what the diagnostics need: its registers read back (RF24's read_register is protected),
// the data rate by our Rate, and CE driven directly for the RPD sweep (RF24's ce() is private; it
// is a digitalWrite of the same pin). SPI at 4 MHz: breadboard wires and a clone's MISO are
// happier there than at RF24's 10 MHz, and a 32-byte payload still reads in under 0.1 ms.
class RF24Diag : public RF24 {
 public:
  RF24Diag() : RF24(4000000) {}
  int cePin = -1;
  uint8_t reg(uint8_t r) { return read_register(r); }
  void regs(uint8_t r, uint8_t* b, uint8_t n) { read_register(r, b, n); }
  void setRate(uint8_t r) { setDataRate(r == RATE_2M ? RF24_2MBPS : r == RATE_250K ? RF24_250KBPS : RF24_1MBPS); }
  void ceWrite(bool on) {
    if (cePin >= 0) digitalWrite((uint8_t)cePin, on ? HIGH : LOW);
  }
  void waitUs(uint32_t us) { delayMicroseconds(us); }
  void clearStatus() { bool a, b, c; whatHappened(a, b, c); }   // write_register is private in RF24 1.4.11
  void breathe() { delay(1); }   // "Test radio" takes ~1.5 s on the loop task: the other tasks run meanwhile
};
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
