// stub: the Arduino core 3.x SPI.h, the parts the Light remotes module uses.
#pragma once
#include "Arduino.h"

struct spi_struct_t;
typedef struct spi_struct_t spi_t;

#define SPI_HAS_TRANSACTION
#define SPI_MODE0 0
#define MSBFIRST 1
#define FSPI 0

class SPISettings {
 public:
  SPISettings(uint32_t clock, uint8_t bitOrder, uint8_t dataMode);
};

class SPIClass {
 public:
  explicit SPIClass(uint8_t spi_bus = 0);
  bool begin(int8_t sck = -1, int8_t miso = -1, int8_t mosi = -1, int8_t ss = -1);
  void end();
  spi_t* bus();
  void beginTransaction(SPISettings settings);
  void endTransaction();
  uint8_t transfer(uint8_t data);
};
extern SPIClass SPI;
