// ZIGMon ESP32 Gateway - Tuya BLE locks (firmware 1.4.0): the protocol, portable and unit-tested natively
// (esp32/tests/test_tuyalock.cpp, against vectors made with the Python implementation of the Tuya lock kit).
//
// The Tuya BLE protocol is not published as such; this follows PlusPlus-ua/ha_tuya_ble (MIT) and its forks:
//
//   local_key6  = the first 6 characters of the device's local_key (from the Tuya cloud, once)
//   login key   = md5(local_key6)              security flag 4: DEVICE_INFO only
//   session key = md5(local_key6 + srand)      security flag 5: everything after; srand comes in DEVICE_INFO's answer
//   frame       = seq u32 | response_to u32 | code u16 | len u16 | data | crc16 u16 (all big-endian),
//                 zero-padded to 16, AES-128-CBC with a random IV:  flag(1) | IV(16) | ciphertext
//   on the air  = fragments of at most 20 bytes: varint(n) | [n == 0: varint(total) | version << 4] | chunk
//
// What a lock does with a datapoint (which one opens it) differs per product: TuyaMapping below.
// Nothing here can unbind, reset or update a lock: those codes are not built (frameAllowed()).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace tuyalock {

static const size_t MTU = 20;              // bytes per GATT write / notification
static const size_t MAX_DATA = 200;        // a frame's payload
static const size_t MAX_MSG = 17 + ((12 + MAX_DATA + 2 + 15) / 16) * 16;   // flag + IV + ciphertext
static const size_t MAX_PACKETS = 16;
static const size_t PAIR_LEN = 44;

enum Code : uint16_t {
  DEVICE_INFO = 0x0000,
  PAIR = 0x0001,
  DPS = 0x0002,
  DEVICE_STATUS = 0x0003,
  UNBIND = 0x0005,          // never built
  DEVICE_RESET = 0x0006,    // never built
  DPS_V4 = 0x0027,
  RECEIVE_DP = 0x8001,
  RECEIVE_TIME_DP = 0x8003,
  RECEIVE_SIGN_DP = 0x8004,
  RECEIVE_SIGN_TIME_DP = 0x8005,
  RECEIVE_DP_V4 = 0x8006,
  RECEIVE_TIME_DP_V4 = 0x8007,
  RECEIVE_TIME1_REQ = 0x8011,
  RECEIVE_TIME2_REQ = 0x8012,
};
const char* codeName(uint16_t c);   // "DEVICE_INFO", ..., "0x1234"
// Only these are ever sent: device info, pair, status, datapoints, and the answers to what the lock sends.
bool frameAllowed(uint16_t code);

enum DpType : uint8_t { DT_RAW = 0, DT_BOOL = 1, DT_VALUE = 2, DT_STRING = 3, DT_ENUM = 4, DT_BITMAP = 5 };

// ---- primitives --------------------------------------------------------------------------------------
void md5(const void* data, size_t len, uint8_t out[16]);
uint16_t crc16(const uint8_t* d, size_t n);            // CRC-16/MODBUS
size_t putVarint(uint32_t v, uint8_t* out);            // at most 5 bytes
bool getVarint(const uint8_t* d, size_t n, size_t* pos, uint32_t* v);

// ---- keys ------------------------------------------------------------------------------------------------
struct Keys {
  uint8_t login[16];
  uint8_t session[16];
  bool haveSession;
  bool v2;   // (1.5.8) Security V2: flags 14/15, keys from the whole local_key and the sec_key
};
// local_key: its first 6 characters are used (false when it is shorter).
bool loginKey(const char* localKey, Keys* k);
void sessionKey(const char* localKey, const uint8_t srand[6], Keys* k);
// (1.5.8) Security V2 (TuyaOS firmware that switched it on: FD50 frame control byte 1 bit 0x08): the login key is
// MD5(local_key + sec_key), the session key MD5(local_key + sec_key + srand) - the whole local_key, and the device's
// 16-character sec_key (TuyaOpen ble_cryption.c; ha_tuya_ble security.py). Frames carry flag 14 (device info) and
// 15 (the rest) instead of 4 and 5.
bool validSecKey(const char* s);   // 16 printable characters, no spaces
bool loginKeyV2(const char* localKey, const char* secKey, Keys* k);
void sessionKeyV2(const char* localKey, const char* secKey, const uint8_t srand[6], Keys* k);

// ---- frames --------------------------------------------------------------------------------------------
// The encrypted message (flag | IV | ciphertext) of one frame: DEVICE_INFO with the login key, the rest with the
// session key. 0 when the code is not allowed, the key is missing or it does not fit.
size_t buildMessage(const Keys& k, uint32_t seq, uint32_t respTo, uint16_t code, const uint8_t* data, size_t len,
                    const uint8_t iv[16], uint8_t* out, size_t cap);

// A message cut into GATT writes. Returns the number of packets (0 = too long); lens[i] is each one's length.
size_t fragment(const uint8_t* msg, size_t n, uint8_t protoVersion, uint8_t out[][MTU], size_t lens[], size_t max);

// Notifications put back together into one message.
class Reassembler {
 public:
  void reset() { have_ = false; len_ = 0; want_ = 0; next_ = 0; }
  // 1 = a whole message is ready (message()/length()), 0 = more to come, -1 = a fragment out of order (dropped).
  int feed(const uint8_t* d, size_t n);
  const uint8_t* message() const { return buf_; }
  size_t length() const { return len_; }
  uint8_t version() const { return ver_; }

 private:
  uint8_t buf_[MAX_MSG];
  size_t len_ = 0, want_ = 0;
  uint32_t next_ = 0;
  uint8_t ver_ = 0;
  bool have_ = false;
};

struct Frame {
  uint32_t seq, respTo;
  uint16_t code;
  uint8_t flag;
  bool crcOk;
  size_t len;
  uint8_t data[MAX_DATA];
};
// Decrypts a message with the key its flag names. False: no such key, too short, or the length is wrong
// (usually a wrong local_key). crcOk says whether the CRC matched.
bool openMessage(const Keys& k, const uint8_t* msg, size_t n, Frame* f);

// ---- what goes in a frame ------------------------------------------------------------------------------
// uuid | local_key[0:6] | device_id, zero-padded to 44 bytes. False when it is longer than 44.
bool pairingRequest(const char* uuid, const char* localKey, const char* devId, uint8_t out[PAIR_LEN]);

struct DeviceInfo {
  uint8_t devMajor, devMinor, protoMajor, protoMinor, flags;
  bool bound;
  uint8_t srand[6];
  uint8_t hwMajor, hwMinor;
};
bool parseDeviceInfo(const uint8_t* d, size_t n, DeviceInfo* out);

// The answers to the lock's time requests. unixMs: now; tzHundredths: the offset from UTC in 1/100 h.
size_t time1Answer(uint64_t unixMs, int16_t tzHundredths, uint8_t* out, size_t cap);
// y: years since 2000, wday 0 = Sunday (as Python's tm_wday is not: the lock is told what struct tm says)
size_t time2Answer(uint8_t y, uint8_t mon, uint8_t day, uint8_t h, uint8_t mi, uint8_t s, uint8_t wday,
                   int16_t tzHundredths, uint8_t* out, size_t cap);

struct Dp {
  uint8_t id;
  uint8_t type;
  uint8_t len;
  uint8_t val[32];
  int32_t num() const;          // bool / value / enum as a number
};
// One datapoint set: bool, value (4 bytes signed), enum (1 byte up to 255), raw (bytes).
Dp makeDp(uint8_t id, uint8_t type, int32_t v);
size_t encodeDpsV3(const Dp* dps, size_t n, uint8_t* out, size_t cap);
size_t encodeDpsV4(const Dp* dps, size_t n, uint32_t sn, uint8_t* out, size_t cap);

// A frame the lock sent: the datapoints in it, and the answer it wants (ackCode = the frame's code, the payload in
// ack). Returns the number of datapoints (-1 = not a datapoint report, or malformed).
int readReport(const Frame& f, Dp* out, size_t max, uint8_t* ack, size_t* ackLen);

// ---- advertisements --------------------------------------------------------------------------------------
// A Tuya device's advertisement: service data of 0xA201 (first byte 0, then the product id) and manufacturer data
// of company 0x07D0 (without the company id: flags, protocol version, ..., the encrypted uuid from byte 6).
struct Adv {
  bool tuya;          // both parts present
  bool bound;
  uint8_t proto;
  char uuid[20];      // decrypted ("" when it could not be)
  bool secV2;         // (1.5.8) protocol 4: the firmware supports Security V2
  bool secV2On;       // ... and has it switched on (then only the cloud sec_key opens a session)
};
Adv readAdv(const uint8_t* svcA201, size_t svcLen, const uint8_t* mfr, size_t mfrLen);
// (1.5.8) Protocol 4: the 0xFD50 identity record and the manufacturer data (4-byte header, then the uuid).
Adv readAdvV4(const uint8_t* svcFd50, size_t svcLen, const uint8_t* mfr, size_t mfrLen);
// The same from an advertisement's raw bytes (AD structures [length][type][data], scan response included).
Adv readAdvPayload(const uint8_t* p, size_t n);
// (1.5.8) One advertisement in words, for the debug log when a lock is not found: its name, the companies of its
// manufacturer data, the 16-bit UUIDs of its service data and service lists, "tuya?" when anything of it is Tuya's
// (company 0x07D0, service 0xA201 or 0xFD50), then its raw bytes in hex, as many as fit. Always NUL-terminated.
void describeAdv(const uint8_t* p, size_t n, char* out, size_t cap);

// ---- what opens a lock ---------------------------------------------------------------------------------
enum Preset : uint8_t {
  P_AUTO = 0,          // by what the lock reports: automatic_lock (DP 33/47) when it reports those, else unlock_check
  P_UNLOCK_CHECK = 1,  // ble_unlock_check: DP 71 true opens, the lock locks itself (furniture locks, Raycube)
  P_AUTO_LOCK = 2,     // automatic_lock: DP 33 (reversed) opens and locks, DP 47 lock_motor_state says which
  P_CUSTOM = 3,
};
const char* presetName(uint8_t p);   // "auto", "unlock_check", "automatic_lock", "custom"
int presetFrom(const char* s);       // -1 when unknown

struct Mapping {
  uint8_t unlockDp, unlockType;
  int32_t unlockVal;
  uint8_t lockDp, lockType;        // lockDp 0: the lock can't be locked by a command (it locks itself)
  int32_t lockVal;
  uint8_t stateDp;                 // 0: none
  bool stateReverse;               // the state datapoint true means unlocked
  uint8_t batteryDp;               // 0: none; value 0-100 (or enum 0 low / 1 middle / 2 high)
};
// (1.5.8) What DP 71 (ble_unlock_check, a RAW datapoint) carries to open a furniture lock - as ha_tuya_ble (timlaing,
// lock_check.py, from ha-tuya-ble PRs 315/353/360/361) found on real locks:
//   empty   - no bytes at all (EL605A, C-014S);
//   time    - FF FF | member id (2) | check code (8) | 01 | unix time (4, BE) | 00 01, from the cloud's check (8052F66, CTL20);
//   stored  - the same with the check's own four key bytes instead of the time (CTL20H);
//   bool    - one byte 01, as boolean: what 1.4.0-1.5.7 sent (kept for a lock it worked on).
// auto: time when the lock's cloud check is known, else empty.
enum Unlock71 : uint8_t { U71_AUTO = 0, U71_EMPTY = 1, U71_TIME = 2, U71_STORED = 3, U71_BOOL = 4 };
const char* unlock71Name(uint8_t m);   // "auto", "empty", "time", "stored", "bool"
int unlock71From(const char* s);       // -1 when unknown
// The cloud's ble_unlock_check (base64 of 19 bytes: member id (2) | FF FF | 8 ASCII digits | 01 | key (4) | 00 00)
// decoded and checked. False for anything else (nothing is copied then).
bool decodeUnlockCheck(const char* b64, uint8_t out[19]);
// The DP 71 bytes for a mode (auto resolved by `haveCheck`); -1 when it can't be built (time/stored without a
// check, time without a clock). out: 19 bytes at least.
int buildUnlock71(uint8_t mode, const uint8_t* check, bool haveCheck, uint32_t unixTime, uint8_t* out);

Mapping presetMapping(uint8_t preset);   // P_UNLOCK_CHECK or P_AUTO_LOCK (P_AUTO and P_CUSTOM: P_UNLOCK_CHECK's)
// P_AUTO decided by the datapoints a lock reported: automatic_lock when DP 47 or 33 is among them.
uint8_t decideAuto(const uint8_t* ids, size_t n);

// The lock's state from a report: 1 locked, 0 unlocked, -1 not said.
int stateFrom(const Mapping& m, const Dp& d);
// The battery from a report: 0-100, -1 not said.
int batteryFrom(const Mapping& m, const Dp& d);
// (1.16.2) A reading kept or held: a lock now and then reports 0 % (or a sudden drop to a few %) right after it wakes,
// then its real level - one such reading raised a low-battery alarm. `prev`: the level kept (-1 none); `held`: the
// reading held back last time (-1 none), updated. Returns the level to keep: a low reading that drops 20 points or
// more is taken only when the next one says the same (within 5).
int batteryAccept(int prev, int got, int* held);

// "8=95 47=1 21=…" (at most cap), for the check's message: what the lock reported.
void dpsText(const Dp* dps, size_t n, char* out, size_t cap);

// The lock's uuid, local_key and device id as configured: printable ASCII without spaces, uuid 4-32,
// local_key 6-32, device id 4-32 (uuid + 6 + device id <= 44).
bool validUuid(const char* s);
bool validLocalKey(const char* s);
bool validDevId(const char* s);

// ---- one connection to a lock ------------------------------------------------------------------------
// What a job does over a connection, without the radio: the requests it writes and what it makes of the
// notifications (mod_tuyalock.cpp moves the bytes; the tests play the lock).
struct Packets {
  uint8_t pk[MAX_PACKETS][MTU];
  size_t len[MAX_PACKETS];
  size_t n;
};

struct LocalTime {
  uint8_t y, mon, day, h, mi, s, wday;   // y: years since 2000; wday 0 = Sunday
  int16_t tzHundredths;                 // offset from UTC in 1/100 h
  uint64_t unixMs;
};

struct Got {
  enum Kind : uint8_t { NONE = 0, ANSWER, REPORT, TIME, BAD } kind;
  uint32_t respTo;       // ANSWER: the request it answers
  uint16_t code;
  int result;            // ANSWER: 0 = fine
  Dp dps[12];            // REPORT
  int nDps;
};

class Session {
 public:
  typedef void (*RandFn)(void* out, size_t n);
  // False when a value can't be used (see validUuid etc.). protoFromAdv: the version the advertisement said (2 if none).
  // secKey: the Security V2 key (nullptr or "": the classic login).
  bool begin(const char* uuid, const char* localKey, const char* devId, uint8_t protoFromAdv, RandFn rnd,
             const char* secKey = nullptr);
  void end();   // wipes the keys

  // A request: DEVICE_INFO, PAIR (built from the keys), DEVICE_STATUS, or datapoints (DPS, or DPS_V4 when
  // the lock speaks protocol 4). *seq: the number its answer will name.
  // (1.5.8) app = false: the request by the protocol - empty for 2/3, for 4 the data capacity "00 14" (TuyaOS FD50
  // firmware drops the link otherwise); app = true: what the Tuya app sends (marker 2, "00 f3"), the second try.
  bool info(Packets* out, uint32_t* seq, bool app = false);
  bool pair(Packets* out, uint32_t* seq);
  bool status(Packets* out, uint32_t* seq) { return request(DEVICE_STATUS, nullptr, 0, out, seq); }
  bool setDps(const Dp* dps, size_t n, Packets* out, uint32_t* seq);

  // One notification. reply->n > 0: packets to write back now (a datapoint report's acknowledgement, the time).
  Got feed(const uint8_t* d, size_t n, const LocalTime& now, Packets* reply);

  bool haveSession() const { return keys_.haveSession; }
  uint8_t protocol() const { return proto_; }
  const DeviceInfo& deviceInfo() const { return info_; }

 private:
  bool request(uint16_t code, const uint8_t* data, size_t len, Packets* out, uint32_t* seq);
  bool send(uint16_t code, uint32_t respTo, const uint8_t* data, size_t len, Packets* out, uint8_t marker = 0);
  Keys keys_;
  char uuid_[33], key_[33], dev_[33], sec_[17];
  uint8_t proto_ = 2;
  uint32_t seq_ = 1, dpSn_ = 1;
  DeviceInfo info_;
  Reassembler in_;
  RandFn rnd_ = nullptr;
};

}  // namespace tuyalock
}  // namespace gw
