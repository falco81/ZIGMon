// ZIGMon ESP32 Gateway - Tuya locks: the portable half of "Import from my Tuya cloud project" and of
// "Import a key file" (tested off-device in esp32/tests/test_tuyalock.cpp).
//
// The cloud is Tuya's documented OpenAPI (developer.tuya.com, "Sign requests for cloud authorization"):
// a cloud project at iot.tuya.com gives an Access ID and an Access Secret; the Smart Life account is
// linked to the project by scanning its QR code in the app. The gateway then reads the linked
// account's devices - with their local_key and uuid - in two or three signed GET requests.
//
//   sign = HMAC-SHA256(secret, client_id [+ access_token] + t + stringToSign), upper-case hex
//   stringToSign = METHOD "\n" sha256hex(body) "\n" (signed headers: none) "\n" path?sorted&query
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace tuyalock {

// The data centre's API host, by the short names Tuya's own tools use (eu = Central Europe,
// we = Western Europe, us, ue = Eastern America, in, cn, sg); nullptr for anything else.
const char* cloudHost(const char* region);

bool validAccessId(const char* s);       // letters and digits, 10 to 64
bool validAccessSecret(const char* s);   // letters and digits, 16 to 64

// The request signature (64 upper-case hex characters + NUL). token may be null or "" (the token
// request itself). path is the URL from the first '/' on, with its query in alphabetical order and
// not URL-encoded (as it is signed).
void cloudSign(const char* clientId, const char* secret, const char* token, const char* tMs,
               const char* method, const char* body, const char* path, char out[65]);

// Tuya's lock categories (ms, jtmspro, jtmsbh, gyms, bxx, mk, videolock, hotelms, ...).
bool isLockCategory(const char* cat);

static const size_t CLOUD_MAX = 30;   // devices kept from one fetch or one file

struct CloudDevice {
  char name[41];
  char id[33];        // device_id
  char key[33];       // local_key ("" = the source had none)
  char uuid[33];      // "" = not known (Scan finds it)
  char category[17];
  char mac[18];       // (1.5.7) the lock's Bluetooth address, "aa:bb:cc:dd:ee:ff" ("" = not known)
  char check[29];     // (1.5.8) its ble_unlock_check (base64, checked; "" = not known): a secret like the key
  char sec[17];       // (1.5.9) its Security V2 key, when the source has one (16 characters; "" = none): a secret
  bool lock;          // a lock category
};

// (1.5.7) A Bluetooth address as the cloud or a key file writes it ("AABBCCDDEEFF", "aa:bb:..", "aa-bb-..")
// to NimBLE's form "aa:bb:cc:dd:ee:ff". False for anything else, and for all zeros or all ones.
bool normMac(const char* in, char out[18]);

// One device from the cloud or a file, checked: false when its id is unusable. A bad local_key or
// uuid is dropped (left ""), a name that is empty or not clean text becomes "Tuya <last 4 of id>".
// (1.5.8) check: the lock's ble_unlock_check, kept only when it decodes as one.
bool cloudDevice(const char* name, const char* id, const char* key, const char* uuid, const char* category,
                 CloudDevice* out, const char* mac = nullptr, const char* check = nullptr);
// (1.5.8) The lock's check into a device, when it decodes as a ble_unlock_check. False otherwise (nothing changed).
bool cloudCheck(CloudDevice* d, const char* check);

// "last_row_key=...&size=20" etc.: the associated-users device list's path for one page.
// rowKey may be null or "". Returns false when it does not fit (or rowKey is not a plain token).
bool devicesPath(const char* rowKey, char* out, size_t cap);

}  // namespace tuyalock
}  // namespace gw
