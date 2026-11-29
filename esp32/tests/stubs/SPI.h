// stub: the Arduino core 3.x SPI.h, the parts the Light remotes module uses.
#pragma once
#include "Arduino.h"

struct spi_struct_t;
typedef struct spi_struct_t spi_t;

class SPIClass {
 public:
  explicit SPIClass(uint8_t spi_bus = 0);
  bool begin(int8_t sck = -1, int8_t miso = -1, int8_t mosi = -1, int8_t ss = -1);
  void end();
  spi_t* bus();
};
extern SPIClass SPI;
