/* ZIGMon radio (EFR32 firmware) - the serial protocol between the ESP32 and the EFR32
 * (esp32/PROTOCOL.md section 14). Portable C: compiled for the EFR32 and, in the tests, for x86.
 *
 * Link: UART 8N1 at ZR_BAUD. Each frame on the wire is COBS-encoded and ends with a 0x00 byte.
 * Decoded, a frame is  type(1) seq(1) payload(0..ZR_MAX_PAYLOAD) crc16(2, little-endian), the CRC
 * being CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection, no final xor) over type, seq
 * and payload.
 *   - A request (type 0x01..0x7F) is sent by the ESP32 with its own sequence number. The EFR32
 *     answers it with type | 0x80 and the same seq; the first payload byte is a ZR_ST_* status.
 *     The answer is the acknowledgement: no answer within ZR_TIMEOUT_MS means "send it again" (the
 *     same seq). The EFR32 keeps its last answer, so a repeated seq is answered again without
 *     running the request twice.
 *   - An event (type 0xC0..0xFF) is sent by the EFR32 unasked, with its own counting seq; a gap
 *     in it tells the ESP32 how many were lost. Events are not acknowledged.
 * All integers are little-endian. A MAC address is in its printed order ("A4:C1:38:..": A4 first).
 */
#ifndef ZR_PROTO_H
#define ZR_PROTO_H

#include <stddef.h>
#include <stdint.h>

#define ZR_PROTO_VERSION 1
#define ZR_BAUD 460800u
#define ZR_TIMEOUT_MS 120u
#define ZR_MAX_PAYLOAD 250u
#define ZR_MAX_RAW (2u + ZR_MAX_PAYLOAD + 2u)
/* COBS adds one byte per 254 and one in front; the 0x00 delimiter after it. */
#define ZR_MAX_WIRE (ZR_MAX_RAW + ZR_MAX_RAW / 254u + 2u)

/* ---- requests (ESP32 -> EFR32) and their answers (type | 0x80) ---------------------------------- */
#define ZR_PING 0x01        /* any bytes (<= 64)            -> status, the same bytes                */
#define ZR_INFO 0x02        /* -                            -> status, zr_info (see ZR_INFO_LEN)      */
#define ZR_SET_RADIO 0x03   /* i16 tx_ddbm, u8 antenna      -> status, i16 the power set             */
#define ZR_STOP 0x04        /* -                            -> status (every receive and send stops) */
#define ZR_UART 0x05        /* u8 flow (0 off, 1 RTS/CTS)   -> status, sent before the switch        */
#define ZR_BLE_SCAN 0x10    /* u8 on, u8 chmask, u16 dwell_ms, i8 rssi_min, u16 dedup_ms,
                               u8 nfilters, nfilters x (u8 len 1..6, len bytes of the MAC's prefix) */
#define ZR_BLE_ADV 0x11     /* u8 slot, u8 chmask, u16 interval_ms, u16 count (0 = until stopped),
                               u8 addr_type, u8 mac[6], u8 pdu_type, u8 n, n bytes of AdvData (<=31) */
#define ZR_BLE_ADV_STOP 0x12 /* u8 slot (0xFF = all)                                                  */
#define ZR_GFSK_CFG 0x20    /* u8 rate, u32 deviation_hz, u8 sync_bits (8..32), u32 sync, u8 len,
                               u8 flags, u16 preamble_bits -> status, u8 phy, u32 deviation used     */
#define ZR_GFSK_RX 0x21     /* u16 dwell_ms, u8 n, n channels (0..83 = 2400 + ch MHz); n = 0 stops   */
#define ZR_GFSK_TX 0x22     /* u16 repeats, u16 gap_us, u8 nch, nch channels, u8 n, n bytes          */
#define ZR_ENERGY 0x30      /* u8 on, u8 start, u8 stop, u8 step (channels as above), u16 dwell_us,
                               u16 period_ms (0 = one sweep)                                          */
#define ZR_SELFTEST 0x31    /* (1.0.1) u8 ch (0..83), u16 rx_ms (<= 1500) -> status, zr_selftest (see
                               ZR_SELFTEST_LEN): RX on ch for rx_ms, RSSI min/max/valid samples, then
                               one BLE advertisement on 37 and its TX done. It blocks for rx_ms + ~20 ms. */

/* ---- events (EFR32 -> ESP32) -------------------------------------------------------------------- */
#define ZR_EV_BOOT 0xC0     /* u8 proto, u8 ver[3], u8 reset_cause, u8 pins[4]                      */
#define ZR_EV_ADV 0xC1      /* u8 ch (37..39), i8 rssi, u8 pdu (type | txadd << 6), u8 mac[6], u8 n,
                               n bytes of AdvData                                                      */
#define ZR_EV_TXDONE 0xC2   /* u8 kind (1 BLE slot 0, 2 BLE slot 1, 3 GFSK), u16 sent, u8 status    */
#define ZR_EV_GFSK 0xC3     /* u8 ch, i8 rssi, u8 n, n bytes                                         */
#define ZR_EV_ENERGY 0xC4   /* u8 start, u8 step, u8 n, n x (i8 average dBm, i8 peak dBm)            */
#define ZR_EV_LOG 0xC5      /* text                                                                   */

#define ZR_ANSWER(t) ((uint8_t)((t) | 0x80u))
#define ZR_IS_EVENT(t) ((t) >= 0xC0u)

/* ---- status --------------------------------------------------------------------------------------- */
#define ZR_ST_OK 0
#define ZR_ST_BAD_LEN 1
#define ZR_ST_BAD_ARG 2
#define ZR_ST_UNSUPPORTED 3
#define ZR_ST_BUSY 4
#define ZR_ST_RADIO 5
#define ZR_ST_UNKNOWN 6

/* ---- values ---------------------------------------------------------------------------------------- */
#define ZR_RATE_250K 0
#define ZR_RATE_1M 1
#define ZR_RATE_2M 2
#define ZR_GFSK_LSB_FIRST 0x01   /* flags: the payload and sync word go least significant bit first   */
#define ZR_CH_MAX 83             /* 2400 + 83 = 2483 MHz                                              */
#define ZR_CHMASK_37 0x01
#define ZR_CHMASK_38 0x02
#define ZR_CHMASK_39 0x04
#define ZR_MAX_FILTERS 8
#define ZR_MAX_GFSK_CH 16
#define ZR_MAX_GFSK_LEN 64
#define ZR_MAX_ADV_DATA 31
#define ZR_ADV_SLOTS 2
#define ZR_PIN_NONE 0xFF         /* pins: port << 4 | pin (PA05 = 0x05, PC03 = 0x23)                  */

/* capabilities (INFO) */
#define ZR_CAP_BLE_RX 0x0001
#define ZR_CAP_BLE_TX 0x0002
#define ZR_CAP_GFSK 0x0004
#define ZR_CAP_ENERGY 0x0008
#define ZR_CAP_250K 0x0010
#define ZR_CAP_2M 0x0020
#define ZR_CAP_FLOW 0x0040
#define ZR_CAP_TEMP 0x0080

/* active (INFO) */
#define ZR_ACT_BLE_SCAN 0x01
#define ZR_ACT_GFSK_RX 0x02
#define ZR_ACT_ENERGY 0x04
#define ZR_ACT_ADV 0x08

/* INFO answer after the status byte:
 *   u8 proto, u8 ver[3], u16 caps, u32 uptime_s, i16 temp_c10 (0x7FFF unknown), i16 tx_ddbm,
 *   u8 antenna, u8 active, u32 rx_adv, u32 rx_gfsk, u32 tx, u32 dropped, u32 bad_frames,
 *   u8 radio_err, u8 pins[4] (rx, tx, rts, cts), u8 flow, u8 reset_cause, u32 part (DEVINFO), u16 flash_kb */
#define ZR_INFO_BASE_LEN (1 + 3 + 2 + 4 + 2 + 2 + 1 + 1 + 4 * 5 + 1 + 4 + 1 + 1 + 4 + 2)
/* (1.0.1) then, additive (an older reader stops at the base):
 *   u8 ext (1), u8 rail_init (0: RAIL up, else the step that failed), u8 cal_status, u8 pa_status
 *   (RAIL_ConfigTxPower), u8 power_status (RAIL_SetTxPowerDbm), u8 ant_status (RAIL_ConfigAntenna),
 *   u8 rf_path, u8 rx_status (the last RAIL_StartRx), u8 radio_state (RAIL_GetRadioState), u8 hfxo (bit 0
 *   ready, bit 1 the system clock), u8 cpu_mhz, u8 boot_basepri, u8 boot_primask (as the bootloader left
 *   them), u32 rx_starts, u32 rx_packets (good CRC), u32 rx_crc (CRC failed), u32 rx_lost (queue full),
 *   u32 rssi_valid (energy samples), u32 rail_events, u32 filtered, u32 dupes, u32 not_adv, u32 last_error
 *   (step << 24 | the RAIL status), i16 tx_ddbm_actual (0x7FFF: not set)
 * tx_ddbm of the base is 0x7FFF until a power was set that the radio took. */
#define ZR_INFO_EXT_LEN (13 + 4 * 10 + 2)
#define ZR_INFO_LEN (ZR_INFO_BASE_LEN + ZR_INFO_EXT_LEN)
#define ZR_TX_UNSET 0x7FFF
/* SELFTEST answer after the status byte: u8 rx_status, u8 radio_state, u16 rssi_valid, u16 rssi_invalid,
 * i8 rssi_min, i8 rssi_max, i8 rssi_avg (dBm; -128 none), u8 tx_status, u8 tx_done (0 no event, 1 sent,
 * 2 failed), u16 tx_ms, u32 rail_events (during the test), u32 rx_packets (during the test), u8 rf_path */
#define ZR_SELFTEST_LEN (1 + 1 + 2 + 2 + 1 + 1 + 1 + 1 + 1 + 2 + 4 + 4 + 1)
/* (1.0.2) then, additive: u8 rx_step, u8 tx_step - the ZR_STEP_* that kept the receive / the send from starting
 * (0: none); rx_status is then 0xFF ("no PHY"), as tx_status */
#define ZR_SELFTEST_EXT_LEN 2

/* ---- the radio set-up's steps (INFO's rail_init, the step of last_error, SELFTEST's rx_step / tx_step) ----
 * A RAIL status (RAIL_Status_t) is an sl_status_t: 0x0000 ok, 0x0002 invalid state, 0x0005 in progress (RAIL:
 * suspended), 0x0006 abort (RAIL: scheduler error), 0x000E not available (RAIL: invalid call), 0x0021 invalid
 * parameter (e.g. a channel the PHY loaded does not have). */
#define ZR_STEP_CONFIG_CAL 1         /* RAIL_ConfigCal */
#define ZR_STEP_CONFIG_EVENTS 2      /* RAIL_ConfigEvents */
#define ZR_STEP_CONFIG_TX_POWER 3    /* RAIL_ConfigTxPower */
#define ZR_STEP_BLE_INIT 4           /* RAIL_BLE_Init */
#define ZR_STEP_CONFIG_CHANNELS 5    /* RAIL_ConfigChannels (our GFSK PHY: channels 0..83 not all valid after it) */
#define ZR_STEP_SET_TX_POWER 6       /* RAIL_SetTxPowerDbm */
#define ZR_STEP_CONFIG_ANTENNA 7     /* RAIL_ConfigAntenna */
#define ZR_STEP_START_RX 8           /* RAIL_StartRx */
#define ZR_STEP_START_TX 9           /* RAIL_StartTx */
#define ZR_STEP_BLE_PHY 10           /* (1.0.2) RAIL_BLE_ConfigPhy1MbpsViterbi */
#define ZR_STEP_STATE_TIMING 11      /* (1.0.2) RAIL_SetStateTiming */
#define ZR_STEP_BLE_PARAMS 12        /* (1.0.2) RAIL_BLE_ConfigChannelRadioParams */
#define ZR_STEP_SYNC_WORDS 13        /* (1.0.2) RAIL_ConfigSyncWords */
#define ZR_STEP_RAIL_INIT 14         /* (1.0.2) RAIL_Init (no handle) */
#define ZR_STEP_BLE_DEINIT 15        /* (1.0.2) RAIL_BLE_Deinit */

/* ---- pin discovery (before the UART starts; esp32/PROTOCOL.md 14.2) ------------------------------
 * The ESP32 drives square waves on the lines it may drive; the EFR32 (all its free pins inputs)
 * counts the edges on each pin and so learns which of its pins is which line. Frequencies (Hz): */
#define ZR_DISC_HZ_RX 1000u      /* ESP TX  -> EFR RX  */
#define ZR_DISC_HZ_TX 2000u      /* ESP RX  <- EFR TX  (driven by the ESP only when the line floats) */
#define ZR_DISC_HZ_CTS 4000u     /* ESP RTS -> EFR CTS */
#define ZR_DISC_HZ_RTS 8000u     /* ESP CTS <- EFR RTS (as TX) */
#define ZR_DISC_WINDOW_MS 40u

#endif
