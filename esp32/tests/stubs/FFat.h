// stub: the core's FFat
#pragma once
#include "FS.h"
#define FFAT_WIPE_QUICK 0
#define FFAT_PARTITION_LABEL "ffat"
namespace fs {
class F_Fat : public FS {
 public:
  bool begin(bool formatOnFail = false, const char* basePath = "/ffat", uint8_t maxOpenFiles = 10, const char* partitionLabel = (char*)FFAT_PARTITION_LABEL);
  bool format(bool full_wipe = FFAT_WIPE_QUICK, char* partitionLabel = (char*)FFAT_PARTITION_LABEL);
  size_t totalBytes();
  size_t usedBytes();
  void end();
};
}  // namespace fs
extern fs::F_Fat FFat;
