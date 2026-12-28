// (Pico) What the Raspberry Pi Pico 2 W's platform layer (esp32/pico/ZigmonPico) asks of the gateway itself.
#include "gw_config.h"

#if GW_IS_PICO
#include "pico_platform.h"

const char* gwPicoFwVersion() { return GW_FW_VERSION; }
#endif
