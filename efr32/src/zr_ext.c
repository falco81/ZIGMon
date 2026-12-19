/* ZIGMon radio (1.1.0) - extended advertising and the range test's frames (zr_ext.h). */
#include "zr_ext.h"

#include <string.h>

#include "zr_proto.h"

bool zr_ext_parse(const uint8_t* pdu, uint8_t n, zr_ext_t* o) {
  memset(o, 0, sizeof *o);
  if (n < 3 || (pdu[0] & 0x0F) != ZR_PDU_ADV_EXT) return false;
  uint8_t len = pdu[1];
  if ((unsigned)len + 2u > n || len < 1) return false;
  const uint8_t* p = pdu + 2;
  uint8_t hlen = p[0] & 0x3F;
  o->advMode = (uint8_t)(p[0] >> 6);
  if (o->advMode == 3) return false;           /* reserved */
  if (1u + hlen > len) return false;
  o->addrRandom = (pdu[0] & 0x40) != 0;        /* TxAdd */
  uint8_t k = 1;
  if (hlen) {
    uint8_t f = p[1];
    k = 2;
    uint8_t end = (uint8_t)(1 + hlen);
#define NEED(m) do { if ((unsigned)k + (m) > end) return false; } while (0)
    if (f & 0x01) {
      NEED(6);
      o->hasAdvA = true;
      for (int i = 0; i < 6; i++) o->advA[i] = p[k + 5 - i];   /* least significant byte first on the air */
      k += 6;
    }
    if (f & 0x02) { NEED(6); o->hasTarget = true; k += 6; }
    if (f & 0x04) { NEED(1); k += 1; }          /* CTEInfo */
    if (f & 0x08) {
      NEED(2);
      o->hasAdi = true;
      o->adi = (uint16_t)(p[k] | p[k + 1] << 8);
      k += 2;
    }
    if (f & 0x10) {
      NEED(3);
      uint8_t b0 = p[k];
      uint16_t w = (uint16_t)(p[k + 1] | p[k + 2] << 8);
      uint8_t phy = (uint8_t)(w >> 13);
      if (phy > 2 || (b0 & 0x3F) > 36) return false;
      o->hasAux = true;
      o->auxCh = b0 & 0x3F;
      o->auxUnitUs = (b0 & 0x80) ? 300 : 30;
      o->auxOffsetUs = (uint32_t)(w & 0x1FFF) * o->auxUnitUs;
      o->auxPhy = phy == 0 ? ZR_PHY_1M : phy == 1 ? ZR_PHY_2M : ZR_PHY_CODED;
      k += 3;
    }
    if (f & 0x20) { NEED(18); k += 18; }        /* SyncInfo */
    if (f & 0x40) {
      NEED(1);
      o->hasTx = true;
      o->txPower = (int8_t)p[k];
      k += 1;
    }
#undef NEED
    k = end;                                    /* ACAD to the end of the extended header */
  }
  o->dataOff = (uint8_t)(2 + k);
  o->dataLen = (uint8_t)(len - k);
  return true;
}

uint8_t zr_ble_data_phys(uint8_t chIdx) {
  if (chIdx <= 10) return (uint8_t)(chIdx + 1);    /* 2404 .. 2424 MHz */
  if (chIdx <= 36) return (uint8_t)(chIdx + 2);    /* 2428 .. 2478 MHz */
  return 0xFF;
}

/* FC 0x8841: a data frame, PAN ID compression, short destination and source addresses */
static const uint8_t kMagic[4] = {'Z', 'M', 'R', 'T'};

/* (1.1.4) an IEEE 802.15.4 beacon request: FCF 0x0803 (MAC command, no security, no ack, destination short, no source),
 * the sequence number, destination PAN 0xFFFF and address 0xFFFF, command 0x07. The radio appends the FCS. */
uint8_t zr_beacon_req(uint8_t seq, uint8_t* out, uint8_t cap) {
  if (cap < 8) return 0;
  out[0] = 0x03; out[1] = 0x08;
  out[2] = seq;
  out[3] = 0xFF; out[4] = 0xFF;
  out[5] = 0xFF; out[6] = 0xFF;
  out[7] = 0x07;
  return 8;
}

uint8_t zr_rt_build(const zr_rt_t* r, uint8_t seq, uint8_t* out, uint8_t cap) {
  if (cap < ZR_RT_LEN) return 0;
  uint8_t* p = out;
  *p++ = 0x41; *p++ = 0x88;
  *p++ = seq;
  *p++ = (uint8_t)(ZR_RANGE_PAN & 0xFF); *p++ = (uint8_t)(ZR_RANGE_PAN >> 8);
  *p++ = 0xFF; *p++ = 0xFF;                     /* to all: the answerer is picked by its id */
  *p++ = r->from[3]; *p++ = r->from[2];         /* the source: our id's low bytes */
  memcpy(p, kMagic, 4); p += 4;
  *p++ = 1;                                     /* version */
  *p++ = r->kind;
  memcpy(p, r->from, 4); p += 4;
  memcpy(p, r->to, 4); p += 4;
  *p++ = (uint8_t)r->n; *p++ = (uint8_t)(r->n >> 8);
  *p++ = (uint8_t)r->rssi;
  *p++ = r->lqi;
  *p++ = (uint8_t)r->txDdbm; *p++ = (uint8_t)((uint16_t)r->txDdbm >> 8);
  return (uint8_t)(p - out);
}

bool zr_rt_parse(const uint8_t* p, uint8_t n, zr_rt_t* o) {
  if (n < ZR_RT_LEN || p[0] != 0x41 || p[1] != 0x88) return false;
  if (p[3] != (uint8_t)(ZR_RANGE_PAN & 0xFF) || p[4] != (uint8_t)(ZR_RANGE_PAN >> 8)) return false;
  if (memcmp(p + 9, kMagic, 4) || p[13] != 1) return false;
  o->kind = p[14];
  if (o->kind != ZR_RT_PROBE && o->kind != ZR_RT_ANSWER) return false;
  memcpy(o->from, p + 15, 4);
  memcpy(o->to, p + 19, 4);
  o->n = (uint16_t)(p[23] | p[24] << 8);
  o->rssi = (int8_t)p[25];
  o->lqi = p[26];
  o->txDdbm = (int16_t)(p[27] | p[28] << 8);
  return true;
}

bool zr_rt_id_match(const uint8_t want[4], const uint8_t got[4]) {
  static const uint8_t zero[4] = {0, 0, 0, 0};
  return !memcmp(want, zero, 4) || !memcmp(want, got, 4);
}
