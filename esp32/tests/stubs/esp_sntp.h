// stub: ESP-IDF 5 esp_sntp.h (the parts used)
#pragma once
#include <stdint.h>
#include <sys/time.h>
typedef void (*sntp_sync_time_cb_t)(struct timeval* tv);
void sntp_set_time_sync_notification_cb(sntp_sync_time_cb_t callback);
void sntp_set_sync_interval(uint32_t interval_ms);
uint32_t sntp_get_sync_interval(void);
