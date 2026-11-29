// stub: RF24 (TMRh20 / nRF24) 1.4.x RF24.h, the parts the Light remotes module uses (signatures as
// in RF24 1.4.11 with RF24_SPI_PTR, as it builds for the ESP32).
#pragma once
#include "Arduino.h"
#include "SPI.h"

typedef enum { RF24_PA_MIN = 0, RF24_PA_LOW, RF24_PA_HIGH, RF24_PA_MAX, RF24_PA_ERROR } rf24_pa_dbm_e;
typedef enum { RF24_1MBPS = 0, RF24_2MBPS, RF24_250KBPS } rf24_datarate_e;
typedef enum { RF24_CRC_DISABLED = 0, RF24_CRC_8, RF24_CRC_16 } rf24_crclength_e;
typedef uint16_t rf24_gpio_pin_t;

class RF24 {
 public:
  RF24(rf24_gpio_pin_t _cepin, rf24_gpio_pin_t _cspin, uint32_t _spi_speed = 10000000);
  RF24(uint32_t _spi_speed = 10000000);
  bool begin(SPIClass* spiBus, rf24_gpio_pin_t _cepin, rf24_gpio_pin_t _cspin);
  bool isChipConnected();
  bool isPVariant(void);
  void startListening(void);
  void stopListening(void);
  bool available(void);
  void read(void* buf, uint8_t len);
  bool write(const void* buf, uint8_t len, const bool multicast);
  void startFastWrite(const void* buf, uint8_t len, const bool multicast, bool startTx = 1);
  void openWritingPipe(const uint8_t* address);
  void openReadingPipe(uint8_t number, const uint8_t* address);
  void closeReadingPipe(uint8_t pipe);
  void powerDown(void);
  void powerUp(void);
  uint8_t flush_rx(void);
  uint8_t flush_tx(void);
  void setAddressWidth(uint8_t a_width);
  void setChannel(uint8_t channel);
  void setPayloadSize(uint8_t size);
  void setAutoAck(bool enable);
  void setPALevel(uint8_t level, bool lnaEnable = 1);
  bool setDataRate(rf24_datarate_e speed);
  void disableCRC(void);
  void disableDynamicPayloads(void);
  void setRetries(uint8_t delay, uint8_t count);
  bool testRPD(void);
  uint8_t getChannel(void);

 protected:
  // (the diagnostics read the registers back through a subclass, lr_diagjson.h)
  void read_register(uint8_t reg, uint8_t* buf, uint8_t len);
  uint8_t read_register(uint8_t reg);
  void write_register(uint8_t reg, const uint8_t* buf, uint8_t len);
  void write_register(uint8_t reg, uint8_t value);
};
