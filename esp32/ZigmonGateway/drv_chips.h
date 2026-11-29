// ZIGMon ESP32 Gateway - the I2C drivers' per-chip entry points (internal to drv_*.cpp; see drv_i2c.h).
#pragma once

#include "drv_i2c.h"

namespace gw {
namespace drv {
namespace chip {

// Each returns as drv::init / start / read do (drv_i2c.cpp dispatches by kind).
bool boschInit(Bus& b, Dev& d, const char** why);
int32_t boschStart(Bus& b, Dev& d);
bool boschRead(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why);

bool sensirionInit(Bus& b, Dev& d, const char** why);
int32_t sensirionStart(Bus& b, Dev& d);
bool sensirionRead(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why);

bool ahtInit(Bus& b, Dev& d, const char** why);
int32_t ahtStart(Bus& b, Dev& d);
bool ahtRead(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why);

bool lightInit(Bus& b, Dev& d, const char** why);
int32_t lightStart(Bus& b, Dev& d);
bool lightRead(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why);

bool inaInit(Bus& b, Dev& d, const char** why);
int32_t inaStart(Bus& b, Dev& d);
bool inaRead(Bus& b, Dev& d, float v[N_Q], uint16_t* mask, const char** why);

// a Sensirion word with its CRC from buf (3 bytes): false on a CRC mismatch
bool word(const uint8_t* buf, uint16_t* out);

}  // namespace chip
}  // namespace drv
}  // namespace gw
