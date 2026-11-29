/* ZIGMon radio - the host tests' stand-in for radio/rail_config.h: our four PHYs' channel configurations
 * (tests/rail_stub.c: 2400 + n MHz, n 0..83, as radio/rail_config.c). */
#ifndef ZR_STUB_RAIL_CONFIG_H
#define ZR_STUB_RAIL_CONFIG_H

#include "rail.h"

extern const RAIL_ChannelConfig_t* channelConfigs[];

#endif
