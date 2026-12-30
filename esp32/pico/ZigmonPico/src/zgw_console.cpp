// (Pico) zgw_console.h: the core's SerialUSB underneath.
#include "zgw_console.h"

#ifdef Serial
#undef Serial
#endif

ZgwConsole gwConsole;

void ZgwConsole::begin(unsigned long baud) { Serial.begin(baud); }
void ZgwConsole::end() { Serial.end(); }
int ZgwConsole::available() { return Serial.available(); }
int ZgwConsole::peek() { return Serial.peek(); }
int ZgwConsole::read() { return Serial.read(); }
void ZgwConsole::flush() { Serial.flush(); }
int ZgwConsole::availableForWrite() { return Serial.availableForWrite(); }
ZgwConsole::operator bool() { return (bool)Serial; }
size_t ZgwConsole::write(uint8_t c) { return write(&c, 1); }
size_t ZgwConsole::write(const uint8_t* buf, size_t n) {
  size_t from = 0;
  for (size_t i = 0; i < n; i++) {
    if (buf[i] == '\n' && (i ? buf[i - 1] : last_) != '\r') {
      if (i > from) Serial.write(buf + from, i - from);
      Serial.write((const uint8_t*)"\r\n", 2);
      from = i + 1;
    }
  }
  if (n > from) Serial.write(buf + from, n - from);
  if (n) last_ = buf[n - 1];
  return n;   // as asked: the "\r" added is the console's own
}
