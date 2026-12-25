// Syntax-check stub of the Arduino core for ESP32 3.x (declarations only, never linked).
// Signatures follow cores/esp32 (WString.h, Print.h, HardwareSerial.h, Esp.h, IPAddress.h).
#pragma once

#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
// (1.1.1) the core pulls in newlib's <limits.h>, whose NAME_MAX is a macro: a constant of that
// name in the sketch breaks the real build, so the stubs define it too
#include <limits.h>
#ifndef NAME_MAX
#define NAME_MAX 255
#endif

#include <string>
#include <vector>

#include "esp_err.h"
#include "esp_idf_version.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

#define PROGMEM
// the real Arduino.h has these as function-like macros: a function named cli() or sei() breaks
#define sei() ((void)0)
#define cli() ((void)0)
typedef uint8_t byte;

unsigned long millis();
unsigned long micros();
void delay(uint32_t ms);
#define INPUT 0x01
#define OUTPUT 0x03
#define INPUT_PULLUP 0x05
// (1.3) esp32-hal-gpio.h: the GPIO module, 1-Wire
#define INPUT_PULLDOWN 0x09
#define OUTPUT_OPEN_DRAIN 0x13
#define RISING 0x01
#define FALLING 0x02
#define CHANGE 0x03
#ifndef IRAM_ATTR
#define IRAM_ATTR
#endif
void attachInterruptArg(uint8_t pin, void (*userFunc)(void*), void* arg, int mode);
void detachInterrupt(uint8_t pin);
// esp32-hal-adc.h, esp32-hal-ledc.h (core 3.x: the LEDC API by pin)
uint32_t analogReadMilliVolts(uint8_t pin);
bool ledcAttach(uint8_t pin, uint32_t freq, uint8_t resolution);
bool ledcWrite(uint8_t pin, uint32_t duty);
bool ledcDetach(uint8_t pin);
float temperatureRead();
#define HIGH 0x1
#define LOW 0x0
void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t val);
int digitalRead(uint8_t pin);
// (1.1.0) esp32-hal-gpio.h: what rc-switch's enableReceive() takes on the ESP32
#define digitalPinToInterrupt(p) ((int)(p))
void delayMicroseconds(uint32_t us);
// The RGB LED (esp32-hal-rgb-led.h). Strict on purpose: only the API of the core version
// being stubbed exists, so the firmware's compile-time choice is checked.
#include "esp_arduino_version.h"
#if ESP_ARDUINO_VERSION_MAJOR > 3 || (ESP_ARDUINO_VERSION_MAJOR == 3 && ESP_ARDUINO_VERSION_MINOR >= 1)
void rgbLedWrite(uint8_t pin, uint8_t red_val, uint8_t green_val, uint8_t blue_val);
#else
void neopixelWrite(uint8_t pin, uint8_t red_val, uint8_t green_val, uint8_t blue_val);
#endif
void configTime(long gmtOffset_sec, int daylightOffset_sec, const char* server1,
                const char* server2 = nullptr, const char* server3 = nullptr);

void configTzTime(const char* tz, const char* server1, const char* server2 = nullptr,
                  const char* server3 = nullptr);

class StringSumHelper;

class String {
 public:
  String(const char* cstr = "");
  String(const String& str);
  String(String&& rval);
  explicit String(char c);
  explicit String(unsigned char, unsigned char base = 10);
  explicit String(int, unsigned char base = 10);
  explicit String(unsigned int, unsigned char base = 10);
  explicit String(long, unsigned char base = 10);
  explicit String(unsigned long, unsigned char base = 10);
  explicit String(float, unsigned int decimalPlaces = 2);
  explicit String(double, unsigned int decimalPlaces = 2);
  explicit String(long long, unsigned char base = 10);
  explicit String(unsigned long long, unsigned char base = 10);
  ~String();

  bool reserve(unsigned int size);
  inline unsigned int length() const { return 0; }
  String& operator=(const String& rhs);
  String& operator=(const char* cstr);
  String& operator=(String&& rval);
  String& operator=(StringSumHelper&& rval);

  bool concat(const String& str);
  bool concat(const char* cstr);
  bool concat(const char* cstr, unsigned int length);
  bool concat(char c);
  bool concat(unsigned char c);
  bool concat(int num);
  bool concat(unsigned int num);
  bool concat(long num);
  bool concat(unsigned long num);

  String& operator+=(const String& rhs) { concat(rhs); return *this; }
  String& operator+=(const char* cstr) { concat(cstr); return *this; }
  String& operator+=(char c) { concat(c); return *this; }
  String& operator+=(int num) { concat(num); return *this; }
  String& operator+=(unsigned int num) { concat(num); return *this; }
  String& operator+=(long num) { concat(num); return *this; }
  String& operator+=(unsigned long num) { concat(num); return *this; }

  friend StringSumHelper& operator+(const StringSumHelper& lhs, const String& rhs);
  friend StringSumHelper& operator+(const StringSumHelper& lhs, const char* cstr);
  friend StringSumHelper& operator+(const StringSumHelper& lhs, char c);
  friend StringSumHelper& operator+(const StringSumHelper& lhs, unsigned char num);
  friend StringSumHelper& operator+(const StringSumHelper& lhs, int num);
  friend StringSumHelper& operator+(const StringSumHelper& lhs, unsigned int num);
  friend StringSumHelper& operator+(const StringSumHelper& lhs, long num);
  friend StringSumHelper& operator+(const StringSumHelper& lhs, unsigned long num);
  friend StringSumHelper& operator+(const StringSumHelper& lhs, float num);
  friend StringSumHelper& operator+(const StringSumHelper& lhs, double num);

  explicit operator bool() const;
  int compareTo(const String& s) const;
  bool equals(const String& s) const;
  bool equals(const char* cstr) const;
  bool operator==(const String& rhs) const { return equals(rhs); }
  bool operator==(const char* cstr) const { return equals(cstr); }
  bool operator!=(const String& rhs) const { return !equals(rhs); }
  bool operator!=(const char* cstr) const { return !equals(cstr); }
  bool equalsIgnoreCase(const String& s) const;
  bool startsWith(const String& prefix) const;
  bool endsWith(const String& suffix) const;

  char charAt(unsigned int index) const;
  void setCharAt(unsigned int index, char c);
  char operator[](unsigned int index) const;
  char& operator[](unsigned int index);
  const char* c_str() const { return buffer_; }

  int indexOf(char ch) const;
  int indexOf(const String& str) const;
  String substring(unsigned int beginIndex) const;
  String substring(unsigned int beginIndex, unsigned int endIndex) const;
  void replace(const String& find, const String& replace);
  void remove(unsigned int index);
  void toLowerCase();
  void toUpperCase();
  void trim();
  long toInt() const;

 private:
  char* buffer_;
};

class StringSumHelper : public String {
 public:
  StringSumHelper(const String& s) : String(s) {}
  StringSumHelper(const char* p) : String(p) {}
  StringSumHelper(char c) : String(c) {}
  StringSumHelper(unsigned char num) : String(num) {}
  StringSumHelper(int num) : String(num) {}
  StringSumHelper(unsigned int num) : String(num) {}
  StringSumHelper(long num) : String(num) {}
  StringSumHelper(unsigned long num) : String(num) {}
  StringSumHelper(float num) : String(num) {}
  StringSumHelper(double num) : String(num) {}
};

inline bool operator==(const char* a, const String& b) { return b == a; }

class Printable;

class Print {
 public:
  virtual ~Print() {}
  virtual size_t write(uint8_t) = 0;
  virtual size_t write(const uint8_t* buffer, size_t size);
  size_t write(const char* str);
  size_t write(const char* buffer, size_t size);
  size_t printf(const char* format, ...) __attribute__((format(printf, 2, 3)));
  size_t print(const String&);
  size_t print(const char[]);
  size_t print(char);
  size_t print(unsigned char, int = 10);
  size_t print(int, int = 10);
  size_t print(unsigned int, int = 10);
  size_t print(long, int = 10);
  size_t print(unsigned long, int = 10);
  size_t print(double, int = 2);
  size_t println(const String& s);
  size_t println(const char[]);
  size_t println(char);
  size_t println(unsigned char, int = 10);
  size_t println(int, int = 10);
  size_t println(unsigned int, int = 10);
  size_t println(long, int = 10);
  size_t println(unsigned long, int = 10);
  size_t println(double, int = 2);
  size_t println(void);
  virtual void flush() {}
};

class Stream : public Print {
 public:
  virtual int available() = 0;
  virtual int read() = 0;
  virtual int peek() = 0;
};

// HardwareSerial and HWCDC/USBCDC (USB CDC On Boot) share this shape.
class HardwareSerial : public Stream {
 public:
  void begin(unsigned long baud);
  int available() override;
  int read() override;
  int peek() override;
  void flush() override;
  size_t write(uint8_t) override;
  size_t write(const uint8_t* buffer, size_t size) override;
  using Print::write;
  operator bool() const;
  bool setPins(int8_t rxPin, int8_t txPin, int8_t ctsPin = -1, int8_t rtsPin = -1);   // UART only (1.12.0: the WROOM-32's LED)
};
extern HardwareSerial Serial;

class IPAddress {
 public:
  IPAddress();
  IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d);
  IPAddress(uint32_t address);
  String toString() const;
  operator uint32_t() const;
  bool operator==(const IPAddress& addr) const;
  bool operator!=(const IPAddress& addr) const { return !(*this == addr); }
};

typedef enum { FM_QIO = 0x00, FM_QOUT = 0x01, FM_DIO = 0x02, FM_DOUT = 0x03, FM_FAST_READ = 0x04, FM_SLOW_READ = 0x05, FM_UNKNOWN = 0xff } FlashMode_t;
class EspClass {
 public:
  void restart();
  uint32_t getFreeHeap();
  uint32_t getMinFreeHeap();
  uint32_t getFlashChipSize();
  uint32_t getFlashChipSpeed();
  FlashMode_t getFlashChipMode();
  uint32_t getPsramSize();
  const char* getSdkVersion();
  uint64_t getEfuseMac();
};
extern EspClass ESP;
