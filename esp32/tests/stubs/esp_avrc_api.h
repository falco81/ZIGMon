// stub: ESP-IDF 5 esp_avrc_api.h (the controller's absolute volume)
#pragma once
#include <stdint.h>
#include "esp_bt_defs.h"
#include "esp_err.h"
typedef enum { ESP_AVRC_CT_CONNECTION_STATE_EVT = 0, ESP_AVRC_CT_CHANGE_NOTIFY_EVT = 4, ESP_AVRC_CT_GET_RN_CAPABILITIES_RSP_EVT = 6, ESP_AVRC_CT_SET_ABSOLUTE_VOLUME_RSP_EVT = 7 } esp_avrc_ct_cb_event_t;
typedef struct { uint16_t bits; } esp_avrc_rn_evt_cap_mask_t;
typedef union { uint8_t volume; } esp_avrc_rn_param_t;
typedef union {
  struct { bool connected; esp_bd_addr_t remote_bda; } conn_stat;
  struct { uint8_t event_id; esp_avrc_rn_param_t event_parameter; } change_ntf;
  struct { uint8_t cap_count; esp_avrc_rn_evt_cap_mask_t evt_set; } get_rn_caps_rsp;
  struct { uint8_t volume; } set_volume_rsp;
} esp_avrc_ct_cb_param_t;
typedef void (*esp_avrc_ct_cb_t)(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t* param);
typedef enum { ESP_AVRC_BIT_MASK_OP_TEST = 0 } esp_avrc_bit_mask_op_t;
#define ESP_AVRC_RN_VOLUME_CHANGE 0x0d
esp_err_t esp_avrc_ct_register_callback(esp_avrc_ct_cb_t callback);
esp_err_t esp_avrc_ct_init(void);
esp_err_t esp_avrc_ct_send_get_rn_capabilities_cmd(uint8_t tl);
esp_err_t esp_avrc_ct_send_register_notification_cmd(uint8_t tl, uint8_t event_id, uint32_t event_parameter);
esp_err_t esp_avrc_ct_send_set_absolute_volume_cmd(uint8_t tl, uint8_t volume);
bool esp_avrc_rn_evt_bit_mask_operation(esp_avrc_bit_mask_op_t op, esp_avrc_rn_evt_cap_mask_t* events, uint8_t event_id);
