// (Pico) The audio module's output to a Bluetooth speaker (BTstack's A2DP source, pico_a2dp.cpp) and the I2S layer's
// last error (pico_audio.cpp).
#pragma once
#include <stddef.h>
#include <stdint.h>

const char* gwPicoI2sLastError();
// the output channel goes to the Bluetooth speaker (set by the audio module's route)
bool gwPicoA2dpRouted();
bool gwPicoA2dpOpen(uint32_t rate, bool stereo);
void gwPicoA2dpClose();
size_t gwPicoA2dpWrite(const int16_t* samples, size_t n, bool mono, uint32_t timeoutMs);   // samples taken
