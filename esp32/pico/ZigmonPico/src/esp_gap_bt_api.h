// stub: ESP-IDF 5 esp_gap_bt_api.h (the parts the audio module uses)
#pragma once
#include <stdint.h>
#include "esp_bt_defs.h"
#include "esp_err.h"
#define ESP_BT_GAP_MAX_BDNAME_LEN 248
typedef enum { ESP_BT_GAP_DEV_PROP_BDNAME = 1, ESP_BT_GAP_DEV_PROP_COD, ESP_BT_GAP_DEV_PROP_RSSI, ESP_BT_GAP_DEV_PROP_EIR } esp_bt_gap_dev_prop_type_t;
typedef struct { esp_bt_gap_dev_prop_type_t type; int len; void* val; } esp_bt_gap_dev_prop_t;
typedef enum { ESP_BT_GAP_DISCOVERY_STOPPED, ESP_BT_GAP_DISCOVERY_STARTED } esp_bt_gap_discovery_state_t;
typedef enum {
  ESP_BT_GAP_DISC_RES_EVT = 0, ESP_BT_GAP_DISC_STATE_CHANGED_EVT, ESP_BT_GAP_AUTH_CMPL_EVT, ESP_BT_GAP_PIN_REQ_EVT,
  ESP_BT_GAP_CFM_REQ_EVT, ESP_BT_GAP_READ_REMOTE_NAME_EVT, ESP_BT_GAP_MODE_CHG_EVT
} esp_bt_gap_cb_event_t;
typedef union {
  struct { esp_bd_addr_t bda; int num_prop; esp_bt_gap_dev_prop_t* prop; } disc_res;
  struct { esp_bt_gap_discovery_state_t state; } disc_st_chg;
  struct { esp_bd_addr_t bda; esp_bt_status_t stat; uint8_t device_name[ESP_BT_GAP_MAX_BDNAME_LEN + 1]; } auth_cmpl;
  struct { esp_bd_addr_t bda; bool min_16_digit; } pin_req;
  struct { esp_bd_addr_t bda; uint32_t num_val; } cfm_req;
  struct { esp_bd_addr_t bda; esp_bt_status_t stat; uint8_t rmt_name[ESP_BT_GAP_MAX_BDNAME_LEN + 1]; } read_rmt_name;
} esp_bt_gap_cb_param_t;
typedef void (*esp_bt_gap_cb_t)(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t* param);
typedef enum { ESP_BT_NON_CONNECTABLE, ESP_BT_CONNECTABLE } esp_bt_connection_mode_t;
typedef enum { ESP_BT_NON_DISCOVERABLE, ESP_BT_LIMITED_DISCOVERABLE, ESP_BT_GENERAL_DISCOVERABLE } esp_bt_discovery_mode_t;
typedef enum { ESP_BT_INQ_MODE_GENERAL_INQUIRY, ESP_BT_INQ_MODE_LIMITED_INQUIRY } esp_bt_inq_mode_t;
typedef struct { uint32_t reserved_2 : 2; uint32_t minor : 6; uint32_t major : 5; uint32_t service : 11; uint32_t reserved_8 : 8; } esp_bt_cod_t;
typedef enum { ESP_BT_SET_COD_MAJOR_MINOR = 1, ESP_BT_INIT_COD = 0x0a } esp_bt_cod_mode_t;
enum { ESP_BT_COD_SRVC_RENDERING = 0x20, ESP_BT_COD_SRVC_AUDIO = 0x100 };
enum { ESP_BT_COD_MAJOR_DEV_AV = 4 };
typedef uint8_t esp_bt_pin_code_t[16];
typedef enum { ESP_BT_PIN_TYPE_VARIABLE = 0, ESP_BT_PIN_TYPE_FIXED = 1 } esp_bt_pin_type_t;
typedef enum { ESP_BT_SP_IOCAP_MODE = 0 } esp_bt_sp_param_t;
typedef uint8_t esp_bt_io_cap_t;
#define ESP_BT_IO_CAP_NONE 3
typedef uint8_t esp_bt_eir_type_t;
#define ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME 0x08
#define ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME 0x09
esp_err_t esp_bt_gap_register_callback(esp_bt_gap_cb_t callback);
esp_err_t esp_bt_gap_set_scan_mode(esp_bt_connection_mode_t c_mode, esp_bt_discovery_mode_t d_mode);
esp_err_t esp_bt_gap_start_discovery(esp_bt_inq_mode_t mode, uint8_t inq_len, uint8_t num_rsps);
esp_err_t esp_bt_gap_cancel_discovery(void);
uint8_t* esp_bt_gap_resolve_eir_data(uint8_t* eir, esp_bt_eir_type_t type, uint8_t* length);
esp_err_t esp_bt_gap_set_cod(esp_bt_cod_t cod, esp_bt_cod_mode_t mode);
int esp_bt_gap_get_bond_device_num(void);
esp_err_t esp_bt_gap_get_bond_device_list(int* dev_num, esp_bd_addr_t* dev_list);
esp_err_t esp_bt_gap_remove_bond_device(esp_bd_addr_t bd_addr);
esp_err_t esp_bt_gap_set_pin(esp_bt_pin_type_t pin_type, uint8_t pin_code_len, esp_bt_pin_code_t pin_code);
esp_err_t esp_bt_gap_pin_reply(esp_bd_addr_t bd_addr, bool accept, uint8_t pin_code_len, esp_bt_pin_code_t pin_code);
esp_err_t esp_bt_gap_set_security_param(esp_bt_sp_param_t param_type, void* value, uint8_t len);
esp_err_t esp_bt_gap_ssp_confirm_reply(esp_bd_addr_t bd_addr, bool accept);
esp_err_t esp_bt_gap_read_remote_name(esp_bd_addr_t remote_bda);
esp_err_t esp_bt_gap_set_device_name(const char* name);
