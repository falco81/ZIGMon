/* ZIGMon radio - the host tests' stand-in for the Simplicity SDK's rail.h (RAIL 2.x of v2025.6.2): only what
 * src/zr_radio.c uses, with the SDK's names, values and argument order. tests/rail_stub.c implements it as a
 * recording radio that enforces the order the RAIL documentation asks for (tests/rail_stub.h). */
#ifndef ZR_STUB_RAIL_H
#define ZR_STUB_RAIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* RAIL_Status_t is an sl_status_t (rail_types.h) */
typedef uint32_t RAIL_Status_t;
#define RAIL_STATUS_NO_ERROR 0x0000u
#define RAIL_STATUS_INVALID_PARAMETER 0x0021u
#define RAIL_STATUS_INVALID_STATE 0x0002u
#define RAIL_STATUS_INVALID_CALL 0x000Eu
#define RAIL_STATUS_SUSPENDED 0x0005u
#define RAIL_STATUS_SCHED_ERROR 0x0006u

typedef void* RAIL_Handle_t;
typedef uint64_t RAIL_Events_t;
#define RAIL_EVENTS_ALL 0xFFFFFFFFFFFFFFFFULL
#define RAIL_EVENT_RX_PACKET_RECEIVED (1ULL << 3)
#define RAIL_EVENT_TX_PACKET_SENT (1ULL << 24)
#define RAIL_EVENT_TX_ABORTED (1ULL << 25)
#define RAIL_EVENT_TX_BLOCKED (1ULL << 27)
#define RAIL_EVENT_TX_UNDERFLOW (1ULL << 28)
#define RAIL_EVENT_CAL_NEEDED (1ULL << 46)
#define RAIL_EVENT_RX_SCHEDULED_RX_END (1ULL << 17)

typedef struct RAIL_Config {
  void (*eventsCallback)(RAIL_Handle_t railHandle, RAIL_Events_t events);
  void* rfHandle;
} RAIL_Config_t;

typedef uint32_t RAIL_RadioState_t;
#define RAIL_RF_STATE_INACTIVE 0u
#define RAIL_RF_STATE_ACTIVE 1u
#define RAIL_RF_STATE_RX 2u
#define RAIL_RF_STATE_TX 4u
#define RAIL_RF_STATE_IDLE RAIL_RF_STATE_ACTIVE

typedef struct { RAIL_RadioState_t success, error; } RAIL_StateTransitions_t;
typedef uint32_t RAIL_TransitionTime_t;
typedef struct RAIL_StateTiming {
  RAIL_TransitionTime_t idleToRx, txToRx, idleToTx, rxToTx, rxSearchTimeout, txToRxSearchTimeout, txToTx;
} RAIL_StateTiming_t;

typedef uint32_t RAIL_Calibration_t;
#define RAIL_CAL_ALL 0xFFFFFFFFu
#define RAIL_CAL_ALL_PENDING 0x00000000u
typedef uint32_t RAIL_CalValues_t;

typedef enum { RAIL_IDLE = 0, RAIL_IDLE_ABORT = 1, RAIL_IDLE_FORCE_SHUTDOWN = 2 } RAIL_IdleMode_t;

typedef uint32_t RAIL_RxOptions_t;
#define RAIL_RX_OPTIONS_ALL 0xFFFFFFFFu
#define RAIL_RX_OPTIONS_DEFAULT 0u
#define RAIL_RX_OPTION_IGNORE_CRC_ERRORS (1u << 1)
typedef uint32_t RAIL_TxOptions_t;
#define RAIL_TX_OPTIONS_DEFAULT 0u
#define RAIL_TX_OPTION_REMOVE_CRC (1u << 2)
#define RAIL_TX_OPTION_ALT_PREAMBLE_LEN (1u << 5)
#define RAIL_SETFIXEDLENGTH_INVALID 0xFFFFu

typedef int16_t RAIL_TxPower_t;
#define RAIL_TX_POWER_MIN ((RAIL_TxPower_t)0x8000)
#define RAIL_TX_POWER_MAX ((RAIL_TxPower_t)0x7FFF)
typedef uint8_t RAIL_TxPowerMode_t;
#define RAIL_TX_POWER_MODE_2P4GIG_HP 1u
#define RAIL_TX_POWER_MODE_2P4GIG_HIGHEST 254u
typedef struct { RAIL_TxPowerMode_t mode; uint16_t voltage, rampTime; } RAIL_TxPowerConfig_t;

typedef struct { uint8_t defaultPath; bool ant0PinEn, ant1PinEn; } RAIL_AntennaConfig_t;

typedef struct { uint8_t syncWordBits; uint32_t syncWord1, syncWord2; } RAIL_SyncWordConfig_t;

/* a channel configuration: its channels and their frequencies (the SDK's has entries; ours have one each) */
typedef struct RAIL_ChannelConfig {
  uint32_t baseFrequency, channelSpacing;
  uint16_t channelNumberStart, channelNumberEnd;
} RAIL_ChannelConfig_t;
typedef void (*RAIL_RadioConfigChangedCallback_t)(RAIL_Handle_t railHandle, const void* entry);

typedef enum {
  RAIL_RX_PACKET_NONE = 0,
  RAIL_RX_PACKET_ABORT_FORMAT,
  RAIL_RX_PACKET_ABORT_FILTERED,
  RAIL_RX_PACKET_ABORT_ABORTED,
  RAIL_RX_PACKET_ABORT_OVERFLOW,
  RAIL_RX_PACKET_ABORT_CRC_ERROR,
  RAIL_RX_PACKET_READY_CRC_ERROR,
  RAIL_RX_PACKET_READY_SUCCESS,
  RAIL_RX_PACKET_RECEIVING,
} RAIL_RxPacketStatus_t;
typedef void* RAIL_RxPacketHandle_t;
#define RAIL_RX_PACKET_HANDLE_INVALID ((RAIL_RxPacketHandle_t)0)
#define RAIL_RX_PACKET_HANDLE_NEWEST ((RAIL_RxPacketHandle_t)2)
typedef struct {
  RAIL_RxPacketStatus_t packetStatus;
  uint16_t packetBytes, firstPortionBytes;
  uint8_t* firstPortionData;
  uint8_t* lastPortionData;
} RAIL_RxPacketInfo_t;
typedef uint32_t RAIL_Time_t;
typedef uint8_t RAIL_PacketTimePosition_t;
#define RAIL_PACKET_TIME_DEFAULT 1u
#define RAIL_PACKET_TIME_AT_PREAMBLE_START 2u
typedef struct {
  RAIL_Time_t packetTime;
  uint16_t totalPacketBytes;
  RAIL_PacketTimePosition_t timePosition;
  RAIL_Time_t packetDurationUs;
} RAIL_PacketTimeStamp_t;
typedef struct { RAIL_PacketTimeStamp_t timeReceived; bool crcPassed, isAck; int8_t rssi; uint8_t lqi, syncWordId, subPhyId, antennaId; } RAIL_RxPacketDetails_t;
typedef uint8_t RAIL_TimeMode_t;
#define RAIL_TIME_ABSOLUTE 0u
#define RAIL_TIME_DELAY 1u
#define RAIL_TIME_DISABLED 2u
typedef struct RAIL_ScheduleRxConfig {
  RAIL_Time_t start;
  RAIL_TimeMode_t startMode;
  RAIL_Time_t end;
  RAIL_TimeMode_t endMode;
  uint8_t rxTransitionEndSchedule;
  uint8_t hardWindowEnd;
} RAIL_ScheduleRxConfig_t;
#define RAIL_RSSI_INVALID ((int16_t)(-128 * 4))

RAIL_Handle_t RAIL_Init(RAIL_Config_t* railCfg, void (*cb)(RAIL_Handle_t));
RAIL_Status_t RAIL_ConfigCal(RAIL_Handle_t h, RAIL_Calibration_t enable);
RAIL_Status_t RAIL_Calibrate(RAIL_Handle_t h, RAIL_CalValues_t* values, RAIL_Calibration_t force);
RAIL_Status_t RAIL_ConfigEvents(RAIL_Handle_t h, RAIL_Events_t mask, RAIL_Events_t events);
RAIL_Status_t RAIL_ConfigAntenna(RAIL_Handle_t h, const RAIL_AntennaConfig_t* config);
uint16_t RAIL_SetTxFifo(RAIL_Handle_t h, uint8_t* addr, uint16_t initLength, uint16_t size);
RAIL_Status_t RAIL_SetRxTransitions(RAIL_Handle_t h, const RAIL_StateTransitions_t* transitions);
RAIL_Status_t RAIL_SetTxTransitions(RAIL_Handle_t h, const RAIL_StateTransitions_t* transitions);
RAIL_Status_t RAIL_SetStateTiming(RAIL_Handle_t h, RAIL_StateTiming_t* timings);
RAIL_Status_t RAIL_ConfigTxPower(RAIL_Handle_t h, const RAIL_TxPowerConfig_t* config);
RAIL_Status_t RAIL_SetTxPowerDbm(RAIL_Handle_t h, RAIL_TxPower_t power);
RAIL_TxPower_t RAIL_GetTxPowerDbm(RAIL_Handle_t h);
void RAIL_Idle(RAIL_Handle_t h, RAIL_IdleMode_t mode, bool wait);
RAIL_Status_t RAIL_ConfigRxOptions(RAIL_Handle_t h, RAIL_RxOptions_t mask, RAIL_RxOptions_t options);
uint16_t RAIL_SetFixedLength(RAIL_Handle_t h, uint16_t length);
uint16_t RAIL_ConfigChannels(RAIL_Handle_t h, const RAIL_ChannelConfig_t* config, RAIL_RadioConfigChangedCallback_t cb);
RAIL_Status_t RAIL_IsValidChannel(RAIL_Handle_t h, uint16_t channel);
RAIL_Status_t RAIL_ConfigSyncWords(RAIL_Handle_t h, const RAIL_SyncWordConfig_t* syncWordConfig);
RAIL_Status_t RAIL_SetTxAltPreambleLength(RAIL_Handle_t h, uint16_t length);
RAIL_Status_t RAIL_StartRx(RAIL_Handle_t h, uint16_t channel, const void* schedulerInfo);
RAIL_Status_t RAIL_StartTx(RAIL_Handle_t h, uint16_t channel, RAIL_TxOptions_t options, const void* schedulerInfo);
uint16_t RAIL_WriteTxFifo(RAIL_Handle_t h, const uint8_t* dataPtr, uint16_t writeLength, bool reset);
int16_t RAIL_GetRssi(RAIL_Handle_t h, bool wait);
RAIL_RadioState_t RAIL_GetRadioState(RAIL_Handle_t h);
RAIL_RxPacketHandle_t RAIL_GetRxPacketInfo(RAIL_Handle_t h, RAIL_RxPacketHandle_t ph, RAIL_RxPacketInfo_t* info);
RAIL_Status_t RAIL_GetRxPacketDetailsAlt(RAIL_Handle_t h, RAIL_RxPacketHandle_t ph, RAIL_RxPacketDetails_t* details);
void RAIL_CopyRxPacket(uint8_t* pDest, const RAIL_RxPacketInfo_t* info);
RAIL_Status_t RAIL_GetRxTimePreambleStartAlt(RAIL_Handle_t h, RAIL_RxPacketDetails_t* details);
RAIL_Status_t RAIL_ScheduleRx(RAIL_Handle_t h, uint16_t channel, const RAIL_ScheduleRxConfig_t* cfg, const void* schedulerInfo);
RAIL_Time_t RAIL_GetTime(void);

#endif
