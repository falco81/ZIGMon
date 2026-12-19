/* ZIGMon radio (1.1.0) - the frames the new receivers read, portable C (tested natively, tests/test_zr.c):
 *   - BLE extended advertising (Core 5.x, Vol 6 Part B 2.3.4): the Common Extended Advertising Payload of ADV_EXT_IND /
 *     AUX_ADV_IND / AUX_CHAIN_IND, its AuxPtr turned into a time and a channel, the data channel index into RAIL's
 *     physical BLE channel;
 *   - the range test's frames: 802.15.4 data frames of our own PAN (ZR_RANGE_PAN), never a Zigbee network's. */
#ifndef ZR_EXT_H
#define ZR_EXT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZR_PDU_ADV_EXT 7   /* ADV_EXT_IND on a primary channel; AUX_ADV_IND / AUX_CHAIN_IND on a secondary one */

typedef struct {
  uint8_t advMode;         /* 0 non-connectable non-scannable, 1 connectable, 2 scannable */
  bool hasAdvA, addrRandom;
  uint8_t advA[6];         /* printed order */
  bool hasTarget;
  bool hasAdi;
  uint16_t adi;            /* DID (12 bits) | SID << 12 */
  bool hasAux;
  uint8_t auxCh;           /* the secondary channel's index, 0..36 */
  uint8_t auxPhy;          /* ZR_PHY_1M / 2M / CODED */
  uint32_t auxOffsetUs;    /* from the start of this PDU's packet */
  uint16_t auxUnitUs;      /* 30 or 300: the offset's precision */
  bool hasTx;
  int8_t txPower;
  uint8_t dataOff, dataLen;   /* AdvData within the PDU (header first) */
} zr_ext_t;

/* pdu: the BLE PDU, its 2-byte header first. False when it is not an extended advertising PDU or does not hold
 * together (a length past the PDU, a reserved PHY). */
bool zr_ext_parse(const uint8_t* pdu, uint8_t n, zr_ext_t* o);

/* RAIL's BLE channel for a data channel index 0..36 (RAIL numbers BLE's channels physically: 2402 + 2 n MHz); 0xFF
 * for another index */
uint8_t zr_ble_data_phys(uint8_t chIdx);

/* ---- the range test's frames (MPDU without the FCS) ---- */
#define ZR_RT_PROBE 1
#define ZR_RT_ANSWER 2
#define ZR_RT_LEN 29

typedef struct {
  uint8_t kind;            /* ZR_RT_* */
  uint8_t from[4], to[4];
  uint16_t n;
  int8_t rssi;             /* an answer: what the answerer heard of the probe (127 none) */
  uint8_t lqi;
  int16_t txDdbm;          /* the sender's power (0x7FFF none) */
} zr_rt_t;

uint8_t zr_beacon_req(uint8_t seq, uint8_t* out, uint8_t cap);   /* (1.1.4) 8 bytes, the FCS is the radio's */
uint8_t zr_rt_build(const zr_rt_t* r, uint8_t seq, uint8_t* out, uint8_t cap);
/* false: not one of ours */
bool zr_rt_parse(const uint8_t* p, uint8_t n, zr_rt_t* out);
/* id 0.0.0.0 matches every peer */
bool zr_rt_id_match(const uint8_t want[4], const uint8_t got[4]);

#ifdef __cplusplus
}
#endif
#endif
