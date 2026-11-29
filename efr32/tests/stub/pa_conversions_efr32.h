/* ZIGMon radio - the host tests' stand-in for the SDK's pa_conversions_efr32.h (see stub/rail.h). */
#ifndef ZR_STUB_PA_CONVERSIONS_H
#define ZR_STUB_PA_CONVERSIONS_H

#include "rail.h"

void sl_rail_util_pa_init(void);
RAIL_TxPowerConfig_t* sl_rail_util_pa_get_tx_power_config_2p4ghz(void);

#endif
