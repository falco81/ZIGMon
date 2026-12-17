/* ZIGMon radio - the host tests' stand-in for the SDK's rail_ble.h (see stub/rail.h). */
#ifndef ZR_STUB_RAIL_BLE_H
#define ZR_STUB_RAIL_BLE_H

#include "rail.h"

RAIL_Status_t RAIL_BLE_Init(RAIL_Handle_t h);
RAIL_Status_t RAIL_BLE_Deinit(RAIL_Handle_t h);
bool RAIL_BLE_IsEnabled(RAIL_Handle_t h);
RAIL_Status_t RAIL_BLE_ConfigPhy1MbpsViterbi(RAIL_Handle_t h);
/* deprecated: the legacy non-Viterbi PHY, which Series 2 (the xG26) does not have - it refuses */
RAIL_Status_t RAIL_BLE_ConfigPhy1Mbps(RAIL_Handle_t h);
typedef uint8_t RAIL_BLE_Coding_t;
#define RAIL_BLE_Coding_125kbps 0u
#define RAIL_BLE_Coding_125kbps_DSA 1u
#define RAIL_BLE_Coding_500kbps 2u
#define RAIL_BLE_Coding_500kbps_DSA 3u
RAIL_Status_t RAIL_BLE_ConfigPhy2MbpsViterbi(RAIL_Handle_t h);
RAIL_Status_t RAIL_BLE_ConfigPhyCoded(RAIL_Handle_t h, RAIL_BLE_Coding_t coding);
RAIL_Status_t RAIL_BLE_ConfigChannelRadioParams(RAIL_Handle_t h, uint32_t crcInit, uint32_t accessAddress, uint16_t channel,
                                                bool disableWhitening);

#endif
