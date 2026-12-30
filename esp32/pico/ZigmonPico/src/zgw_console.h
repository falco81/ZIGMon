// (Pico) The gateway's `Serial`: the USB console with each bare "\n" sent as "\r\n". The ESP32's console goes through a
// monitor that starts each line at the left; a terminal such as PuTTY on the Pico's USB port does not, and the CLI's and
// the log's printf("...\n") lines came out as a staircase. zgw_pico.h names this one Serial for the gateway's files.
#pragma once
#include <Arduino.h>

class ZgwConsole : public Stream {
 public:
  void begin(unsigned long baud = 115200);
  void end();
  int available() override;
  int peek() override;
  int read() override;
  void flush() override;
  size_t write(uint8_t c) override;
  size_t write(const uint8_t* buf, size_t n) override;
  int availableForWrite() override;
  operator bool();
  using Print::write;

 private:
  uint8_t last_ = 0;   // the last byte sent: a "\r" before a "\n" is not doubled
};
extern ZgwConsole gwConsole;
