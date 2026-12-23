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
/* A request's type is below 0x40: its answer (0x80..0xBF) is then never read as an event (0xC0..0xFF). 1.1.0 and 1.1.1 had
 * ZB_RX at 0x40 and RANGE at 0x41, answered as 0xC0 (EV_BOOT) and 0xC1 (EV_ADV): the gateway never saw those answers and
 * reset the radio. From 1.1.2 they are 0x38 and 0x39, under capability bits of their own (0x0100 and 0x1000 are retired, so
 * a 1.5.0 / 1.5.1 gateway never sends 0x40 / 0x41 to a newer radio); a request at 0x40 or above gets no answer. */
#define ZR_REQ_MAX 0x3Fu
#define ZR_IS_REQUEST(t) ((t) <= ZR_REQ_MAX)
#define ZR_PING 0x01        /* any bytes (<= 64)            -> status, the same bytes                */
#define ZR_INFO 0x02        /* -                            -> status, zr_info (see ZR_INFO_LEN)      */
#define ZR_SET_RADIO 0x03   /* i16 tx_ddbm, u8 antenna      -> status, i16 the power set             */
#define ZR_STOP 0x04        /* -                            -> status (every receive and send stops) */
#define ZR_UART 0x05        /* u8 flow (0 off, 1 RTS/CTS)   -> status, sent before the switch        */
#define ZR_BLE_SCAN 0x10    /* u8 on, u8 chmask, u16 dwell_ms, i8 rssi_min, u16 dedup_ms,
                               u8 nfilters, nfilters x (u8 len 1..6, len bytes of the MAC's prefix),
                               (1.1.0) [u8 ext: bit 0 follow extended advertising (AuxPtr, 1M / 2M / coded secondary),
                               bit 1 also the coded PHY (long range) on the primary channels, every other dwell]      */
#define ZR_BLE_ADV 0x11     /* u8 slot, u8 chmask, u16 interval_ms, u16 count (0 = until stopped),
                               u8 addr_type, u8 mac[6], u8 pdu_type, u8 n, n bytes of AdvData (<=31) */
#define ZR_BLE_ADV_STOP 0x12 /* u8 slot (0xFF = all)                                                  */
#define ZR_GFSK_CFG 0x20    /* u8 rate, u32 deviation_hz, u8 sync_bits (8..32), u32 sync, u8 len,
                               u8 flags, u16 preamble_bits -> status, u8 phy, u32 deviation used     */
#define ZR_GFSK_RX 0x21     /* u16 dwell_ms, u8 n, n channels (0..83 = 2400 + ch MHz); n = 0 stops   */
#define ZR_GFSK_TX 0x22     /* u16 repeats, u16 gap_us, u8 nch, nch channels, u8 n, n bytes          */
#define ZR_ENERGY 0x30      /* u8 on, u8 start, u8 stop, u8 step (channels as above), u16 dwell_us,
                               u16 period_ms (0 = one sweep), (1.1.0) [i8 busy_dbm: a sample at or above it
                               counts as busy; 0 off] -> EV_ENERGY then carries n bytes of busy % after the bins   */
#define ZR_SELFTEST 0x31    /* (1.0.1) u8 ch (0..83), u16 rx_ms (<= 1500) -> status, zr_selftest (see
                               ZR_SELFTEST_LEN): RX on ch for rx_ms, RSSI min/max/valid samples, then
                               one BLE advertisement on 37 and its TX done. It blocks for rx_ms + ~20 ms. */

/* (1.1.0) the Zigbee band (IEEE 802.15.4, 2.4 GHz O-QPSK), received promiscuously - nothing is acknowledged, nothing sent:
 *   ZR_ZB_RX: u8 on, u16 dwell_ms, u8 n, n channels (11..26), [u8 flags: bit 0 also frames whose FCS failed]
 * It shares the radio with BLE and GFSK receive in slices (dwell_ms x n each turn), as they share it with each other. */
#define ZR_ZB_RX 0x38       /* (1.1.2; 0x40 in 1.1.0 and 1.1.1) */
/* (1.1.0) the range test, on an 802.15.4 channel (11..26) with frames of our own (PAN 0x5A47, never a Zigbee network's):
 *   ZR_RANGE: u8 mode (0 off, 1 send probes, 2 answer probes, 3 listen), u8 ch, u16 count, u16 interval_ms, u8 id[4] (ours),
 *             u8 peer[4] (send / listen: only this peer's; 0.0.0.0 any)
 * Sending: each probe is followed by up to ZR_RANGE_WAIT_MS of receive for the answer. Answering and listening share the
 * radio with the other receivers (a slice on ch). */
#define ZR_RANGE 0x39       /* (1.1.2; 0x41 in 1.1.0 and 1.1.1) */
/* (1.1.4) the active survey: one standard IEEE 802.15.4 beacon request (a MAC command, 0x07, to PAN 0xFFFF / 0xFFFF, no
 * source address) on ch (11..26) - the question a new Zigbee device asks; every coordinator and router in range answers with
 * a beacon, which ZB_RX receives as usual. At most one per ZR_BEACON_GAP_MS; the receivers go on after it.
 *   ZR_ZB_BEACON: u8 ch -> status */
#define ZR_ZB_BEACON 0x3A
#define ZR_BEACON_GAP_MS 250u

/* ---- events (EFR32 -> ESP32) -------------------------------------------------------------------- */
#define ZR_EV_BOOT 0xC0     /* u8 proto, u8 ver[3], u8 reset_cause, u8 pins[4]                      */
#define ZR_EV_ADV 0xC1      /* u8 ch (37..39), i8 rssi, u8 pdu (type | txadd << 6), u8 mac[6], u8 n,
                               n bytes of AdvData                                                      */
#define ZR_EV_TXDONE 0xC2   /* u8 kind (1 BLE slot 0, 2 BLE slot 1, 3 GFSK), u16 sent, u8 status    */
#define ZR_EV_GFSK 0xC3     /* u8 ch, i8 rssi, u8 n, n bytes                                         */
#define ZR_EV_ENERGY 0xC4   /* u8 start, u8 step, u8 n, n x (i8 average dBm, i8 peak dBm),
                               (1.1.0) n x u8 busy % when a busy threshold was asked                  */
#define ZR_EV_LOG 0xC5      /* text                                                                   */
/* (1.1.0) an 802.15.4 frame: u8 ch, i8 rssi, u8 lqi, u8 flags (bit 0 FCS good), u32 time_us (the radio's clock at the
   frame's start), u8 n, n bytes of the MPDU without its FCS (<= 125)                                                  */
#define ZR_EV_ZB 0xC6
/* (1.1.0) an extended advertisement, its chain put together: u8 ch (37..39, where its ADV_EXT_IND was), u8 phys (primary
   << 4 | secondary: 1 1M, 2 2M, 3 coded), i8 rssi (the last PDU's), u8 props (bit 0 connectable, 1 scannable, 2 directed,
   6 the chain ended early, 7 the data was cut to fit), u8 addr_type (0 public, 1 random, 0xFF anonymous), u8 mac[6],
   u16 adi (0xFFFF none), i8 tx_power (127 none), u8 n, n bytes of AdvData (<= ZR_MAX_EXT_DATA)                     */
#define ZR_EV_ADV_EXT 0xC7
/* (1.1.0) the range test: u8 kind (1 a probe heard, 2 an answer heard, 3 a probe sent, 4 the run ended), u16 n (the
   probe's number), i8 rssi, u8 lqi (here), i8 rssi_far, u8 lqi_far (what the answerer heard of the probe; 127/0 none),
   u8 id[4] (the other side's), i16 tx_ddbm_far (0x7FFF none)                                                          */
#define ZR_EV_RANGE 0xC8
/* (1.1.1) the busy % of a sweep whose bins and busy % do not fit one EV_ENERGY (more than 82 bins: 3 + 3 x 84 > 250):
   u8 start, u8 step, u8 n, n x u8 busy % - right after that sweep's EV_ENERGY (sent then without them)              */
#define ZR_EV_BUSY 0xC9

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
#define ZR_ZB_CH_MIN 11          /* (1.1.0) 802.15.4 channel k: 2405 + 5 (k - 11) MHz                  */
#define ZR_ZB_CH_MAX 26
#define ZR_MAX_ZB_CH 16
#define ZR_MAX_ZB_FRAME 125      /* an MPDU without its 2-byte FCS                                   */
#define ZR_MAX_EXT_DATA 229      /* (1.1.0) an extended advertisement's data in one event            */
#define ZR_EXT_HOPS 4            /* the AUX_ADV_IND and up to 3 AUX_CHAIN_IND followed               */
#define ZR_RANGE_PAN 0x5A47u     /* "ZG": no Zigbee network's PAN takes these frames                 */
#define ZR_RANGE_WAIT_MS 12u
#define ZR_PHY_1M 1
#define ZR_PHY_2M 2
#define ZR_PHY_CODED 3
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
/* 0x0100: retired (1.1.0 / 1.1.1's ZB_RX at 0x40) */
#define ZR_CAP_ZB_RX 0x2000      /* (1.1.2) ZB_RX at 0x38, EV_ZB                                        */
#define ZR_CAP_OCCUPANCY 0x0200  /* (1.1.0) ENERGY's busy threshold, EV_ENERGY's busy % per bin       */
#define ZR_CAP_BLE_EXT 0x0400    /* (1.1.0) BLE_SCAN's ext flags: extended advertising (AuxPtr), EV_ADV_EXT */
#define ZR_CAP_BLE_CODED 0x0800  /* (1.1.0) ... and the coded PHY (long range) on the primary channels */
/* 0x1000: retired (1.1.0 / 1.1.1's RANGE at 0x41) */
#define ZR_CAP_RANGE 0x4000      /* (1.1.2) RANGE at 0x39, EV_RANGE                                     */
#define ZR_CAP_BEACON_REQ 0x8000 /* (1.1.4) ZB_BEACON at 0x3A                                              */

/* active (INFO) */
#define ZR_ACT_BLE_SCAN 0x01
#define ZR_ACT_GFSK_RX 0x02
#define ZR_ACT_ENERGY 0x04
#define ZR_ACT_ADV 0x08
#define ZR_ACT_ZB_RX 0x10        /* (1.1.0) */
#define ZR_ACT_RANGE 0x20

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
/* (1.1.0) then, additive: u8 ext2 (2), u32 rx_zb (802.15.4 frames forwarded), u32 zb_fcs_bad (802.15.4 frames whose FCS
 * failed), u32 rx_ext (extended advertisements forwarded), u32 ext_partial (... whose chain ended early), u32
 * aux_scheduled (AuxPtrs followed), u32 aux_missed (AuxPtrs the radio could not follow in time), u32 rt_sent (range
 * probes sent), u8 ble_phy (the PHY the BLE receiver is on now: ZR_PHY_*, 0 none) */
#define ZR_INFO_EXT2_LEN (1 + 4 * 7 + 1)
/* (1.1.1) then, additive: u8 ext3 (3), u8 crash_kind (ZR_CRASH_*: what ended the run before this one, 0 nothing of
 * the kind), u32 pc, u32 lr (where: for the watchdog, where the main loop was when its warning came), u32 cfsr, u32 hfsr,
 * u32 addr (the fault's address, MMFAR or BFAR, when valid; else 0), u32 crumb (ZR_CRUMB_*: what the main loop was
 * doing), u32 count (crashes since the backup RAM was last cleared). BOOT carries the same 1 + 7 x 4 bytes after its pins. */
#define ZR_INFO_EXT3_LEN (1 + 1 + 4 * 7)
#define ZR_CRASH_NONE 0
#define ZR_CRASH_HARD 1
#define ZR_CRASH_MEM 2
#define ZR_CRASH_BUS 3
#define ZR_CRASH_USAGE 4
#define ZR_CRASH_SECURE 5
#define ZR_CRASH_WATCHDOG 6       /* the main loop did not come round for 0.75 s (the watchdog's warning, then its reset) */
/* the crumbs: 0x01xx a request of type xx being handled; the main loop's steps below */
#define ZR_CRUMB_UART 0x0001u
#define ZR_CRUMB_DRAIN 0x0002u
#define ZR_CRUMB_ADVERTISE 0x0010u
#define ZR_CRUMB_GFSK_TX 0x0011u
#define ZR_CRUMB_SWEEP 0x0012u
#define ZR_CRUMB_RANGE 0x0013u
#define ZR_CRUMB_EXT 0x0014u
#define ZR_CRUMB_SCHEDULE 0x0015u
#define ZR_CRUMB_INIT 0x0020u
#define ZR_CRUMB_REQUEST 0x0100u
/* (1.1.5) then, additive: u8 ext4 (4), u16 ram_kb (the chip's RAM), u32 ram_used (bytes the program keeps: its data, its
 * bss, its heap and its stack), u32 stack_size, u32 stack_free (the stack's bytes never touched since the start: painted at
 * boot), u32 image_bytes (the program in the flash, 0 when not known) */
#define ZR_INFO_EXT4_LEN (1 + 2 + 4 * 4)
#define ZR_INFO_LEN (ZR_INFO_BASE_LEN + ZR_INFO_EXT_LEN + ZR_INFO_EXT2_LEN + ZR_INFO_EXT3_LEN + ZR_INFO_EXT4_LEN)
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
#define ZR_STEP_154_INIT 16          /* (1.1.0) RAIL_IEEE802154_Config2p4GHzRadio / RAIL_IEEE802154_Init */
#define ZR_STEP_154_DEINIT 17        /* (1.1.0) RAIL_IEEE802154_Deinit */
#define ZR_STEP_BLE_CODED 18         /* (1.1.0) RAIL_BLE_ConfigPhyCoded / RAIL_BLE_ConfigPhy2MbpsViterbi */
#define ZR_STEP_SCHEDULE_RX 19       /* (1.1.0) RAIL_ScheduleRx (an AuxPtr followed) */

/* ---- pin discovery (before the UART starts; esp32/PROTOCOL.md 14.2) ------------------------------
 * The ESP32 drives square waves on the lines it may drive; the EFR32 (all its free pins inputs)
 * counts the edges on each pin and so learns which of its pins is which line. Frequencies (Hz): */
#define ZR_DISC_HZ_RX 1000u      /* ESP TX  -> EFR RX  */
#define ZR_DISC_HZ_TX 2000u      /* ESP RX  <- EFR TX  (driven by the ESP only when the line floats) */
#define ZR_DISC_HZ_CTS 4000u     /* ESP RTS -> EFR CTS */
#define ZR_DISC_HZ_RTS 8000u     /* ESP CTS <- EFR RTS (as TX) */
#define ZR_DISC_WINDOW_MS 40u

#endif
