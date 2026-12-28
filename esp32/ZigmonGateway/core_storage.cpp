// ZIGMon ESP32 Gateway - the flash and its partitions (see core_storage.h).
#include "core_storage.h"
#include "gw_config.h"

#include <Arduino.h>

#include "esp_ota_ops.h"
#include "esp_flash.h"
#include "esp_partition.h"
#include "nvs.h"

#include "core_datafs.h"
#include "core_ota.h"
#include "core_partlogic.h"
#include "core_sys.h"

namespace gw {
namespace storage {

namespace {

bool readPart(void* ctx, uint32_t offset, void* buf, size_t n) {
  return esp_partition_read(static_cast<const esp_partition_t*>(ctx), offset, buf, n) == ESP_OK;
}

void appJson(JsonObject x, const esp_partition_t* p, const esp_partition_t* run, const esp_partition_t* boot,
             const esp_partition_t* next) {
  x["running"] = p == run;
  x["boot"] = p == boot;
  x["next"] = p == next && p != run;
  ota::Slot s;
  ota::slot(p->label, &s);
  long idf = -1;     // the OTA data's state (with or without the bootloader's rollback)
  esp_ota_img_states_t st;
  if (esp_ota_get_state_partition(p, &st) == ESP_OK) idf = (long)st;
  uint32_t img = s.image ? part::imageSize(readPart, const_cast<esp_partition_t*>(p), p->size) : 0;
  x["version"] = s.version;
  x["image"] = img;
  x["state"] = part::appState(s.image && img, p == run, s.pending, s.valid, idf);
}

}  // namespace

void toJson(JsonObject o) {
  Guard gd;
  JsonObject f = o["flash"].to<JsonObject>();
  f["size"] = (uint32_t)ESP.getFlashChipSize();
  // (1.3.0) the mode and clock the bootloader set up, from its own image header: what runs (a board whose
  // bootloader is not ours - the SLZB's - may differ from what our image was built for)
  uint8_t bh[4] = {0};
#if defined(CONFIG_IDF_TARGET_ESP32) || defined(CONFIG_IDF_TARGET_ESP32S2)
  const uint32_t blAt = 0x1000;
#else
  const uint32_t blAt = 0x0;
#endif
  part::FlashHeader fh = {false, 0, 0, 0};
  if (esp_flash_read(nullptr, bh, blAt, sizeof bh) == ESP_OK) fh = part::flashHeader(bh);
  if (fh.ok) {
    f["mode"] = part::flashModeName(fh.mode);
    f["speed"] = fh.speedHz;
    f["source"] = "bootloader";
    f["header_size"] = fh.sizeBytes;
  } else {
    f["mode"] = part::flashModeName((uint8_t)ESP.getFlashChipMode());
    f["speed"] = (uint32_t)ESP.getFlashChipSpeed();
    f["source"] = "register";
  }

  const esp_partition_t* run = esp_ota_get_running_partition();
  const esp_partition_t* boot = esp_ota_get_boot_partition();
  const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
  JsonArray t = o["partitions"].to<JsonArray>();
  esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
  for (; it; it = esp_partition_next(it)) {
    const esp_partition_t* p = esp_partition_get(it);
    if (!p) continue;
    const uint8_t ty = (uint8_t)p->type, sub = (uint8_t)p->subtype;
    char tn[8], sn[12];
    part::typeName(ty, tn, sizeof tn);
    part::subtypeName(ty, sub, sn, sizeof sn);
    const part::Kind k = part::kind(ty, sub);
    JsonObject x = t.add<JsonObject>();
    x["label"] = p->label;
    x["type"] = tn;
    x["subtype"] = sn;
    x["kind"] = part::kindName(k);
    x["offset"] = p->address;
    x["size"] = p->size;
    if (p->encrypted) x["encrypted"] = true;
    if (k == part::Kind::App) appJson(x, p, run, boot, next);
    if (k == part::Kind::Fs) {
      x["fs"] = part::fsName(sub);
      // (1.3.0) the data partition when it is switched on (core_datafs.h), else nothing mounts it
      const bool ours = datafs::mounted() && strcmp(datafs::label(), p->label) == 0;
      x["mounted"] = ours;
      if (ours) x["used_as"] = datafs::fsName();
    }
  }
  esp_partition_iterator_release(it);   // NULL is fine

  datafs::toJson(o["data"].to<JsonObject>());   // (1.3.0) the data partition: off, or what it holds

  nvs_stats_t ns;
  if (nvs_get_stats(nullptr, &ns) == ESP_OK) {
    JsonObject n = o["nvs"].to<JsonObject>();
    n["label"] = "nvs";        // NVS_DEFAULT_PART_NAME
    n["used"] = (uint32_t)ns.used_entries;
    n["free"] = (uint32_t)ns.free_entries;
    n["available"] = (uint32_t)ns.available_entries;
    n["total"] = (uint32_t)ns.total_entries;
    n["namespaces"] = (uint32_t)ns.namespace_count;
    n["used_pct"] = part::percent(ns.used_entries, ns.total_entries);
  } else {
    o["nvs"] = nullptr;
  }
}

}  // namespace storage
}  // namespace gw
