// stub: the Arduino core's FS (the parts used)
#pragma once
#include <stddef.h>
#include <stdint.h>
namespace fs {
class File {
 public:
  explicit operator bool() const;
  size_t size() const;
  bool seek(uint32_t pos);
  size_t read(uint8_t* buf, size_t n);
  size_t write(const uint8_t* buf, size_t n);
  void close();
};
class FS {
 public:
  File open(const char* path, const char* mode = "r");
  bool exists(const char* path);
  bool remove(const char* path);
  bool rename(const char* from, const char* to);
  bool mkdir(const char* path);
};
}  // namespace fs
using fs::File;
