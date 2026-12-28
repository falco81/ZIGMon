// (Pico) The Bluetooth speaker route for the audio module. Off until the module routes to a speaker (gwPicoA2dpRoute).
#include "pico_audio.h"

namespace {
volatile bool g_routed = false;
}
bool gwPicoA2dpRouted() { return g_routed; }
bool gwPicoA2dpOpen(uint32_t, bool) { return false; }
void gwPicoA2dpClose() {}
size_t gwPicoA2dpWrite(const int16_t*, size_t, bool, uint32_t) { return 0; }
