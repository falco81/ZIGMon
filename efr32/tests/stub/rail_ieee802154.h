/* ZIGMon radio - the host tests' stand-in for the SDK's rail_ieee802154.h (see stub/rail.h): only what
 * src/zr_radio.c uses, with the SDK's names, values and argument order. */
#ifndef ZR_STUB_RAIL_IEEE802154_H
#define ZR_STUB_RAIL_IEEE802154_H

#include "rail.h"

#define RAIL_IEEE802154_ACCEPT_BEACON_FRAMES (0x01)
#define RAIL_IEEE802154_ACCEPT_DATA_FRAMES (0x02)
#define RAIL_IEEE802154_ACCEPT_ACK_FRAMES (0x04)
#define RAIL_IEEE802154_ACCEPT_COMMAND_FRAMES (0x08)
#define RAIL_IEEE802154_ACCEPT_MULTIPURPOSE_FRAMES (0x20)
#define RAIL_IEEE802154_ACCEPT_STANDARD_FRAMES \
  (RAIL_IEEE802154_ACCEPT_BEACON_FRAMES | RAIL_IEEE802154_ACCEPT_DATA_FRAMES | RAIL_IEEE802154_ACCEPT_COMMAND_FRAMES)

typedef struct { const void* shortAddr; } RAIL_IEEE802154_AddrConfig_t;
typedef struct {
  bool enable;
  uint16_t ackTimeout;
  RAIL_StateTransitions_t rxTransitions, txTransitions;
} RAIL_AutoAckConfig_t;
typedef struct RAIL_IEEE802154_Config {
  const RAIL_IEEE802154_AddrConfig_t* addresses;
  RAIL_AutoAckConfig_t ackConfig;
  RAIL_StateTiming_t timings;
  uint8_t framesMask;
  bool promiscuousMode;
  bool isPanCoordinator;
  bool defaultFramePendingInOutgoingAcks;
} RAIL_IEEE802154_Config_t;

RAIL_Status_t RAIL_IEEE802154_Init(RAIL_Handle_t h, const RAIL_IEEE802154_Config_t* config);
RAIL_Status_t RAIL_IEEE802154_Config2p4GHzRadio(RAIL_Handle_t h);
RAIL_Status_t RAIL_IEEE802154_Deinit(RAIL_Handle_t h);
bool RAIL_IEEE802154_IsEnabled(RAIL_Handle_t h);

#endif
