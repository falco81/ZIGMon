// stub: ESP-IDF 5 esp_a2dp_api.h (the parts the audio module uses)
#pragma once
#include <stdint.h>
#include "esp_bt_defs.h"
#include "esp_err.h"
#define ESP_A2D_MCT_SBC (0)
#define ESP_A2D_SBC_CIE_SF_16K (0x8)
#define ESP_A2D_SBC_CIE_SF_32K (0x4)
#define ESP_A2D_SBC_CIE_SF_44K (0x2)
#define ESP_A2D_SBC_CIE_SF_48K (0x1)
typedef uint8_t esp_a2d_mct_t;
typedef struct { uint8_t ch_mode : 4; uint8_t samp_freq : 4; uint8_t alloc_mthd : 2; uint8_t num_subbands : 2; uint8_t block_len : 4; uint8_t min_bitpool; uint8_t max_bitpool; } esp_a2d_cie_sbc_t;
typedef struct { esp_a2d_mct_t type; union { esp_a2d_cie_sbc_t sbc_info; } cie; } esp_a2d_mcc_t;
typedef enum { ESP_A2D_CONNECTION_STATE_DISCONNECTED = 0, ESP_A2D_CONNECTION_STATE_CONNECTING, ESP_A2D_CONNECTION_STATE_CONNECTED, ESP_A2D_CONNECTION_STATE_DISCONNECTING } esp_a2d_connection_state_t;
typedef enum { ESP_A2D_AUDIO_STATE_SUSPEND = 0, ESP_A2D_AUDIO_STATE_STARTED } esp_a2d_audio_state_t;
typedef enum { ESP_A2D_MEDIA_CTRL_ACK_SUCCESS = 0, ESP_A2D_MEDIA_CTRL_ACK_FAILURE, ESP_A2D_MEDIA_CTRL_ACK_BUSY } esp_a2d_media_ctrl_ack_t;
typedef enum { ESP_A2D_MEDIA_CTRL_NONE = 0, ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY, ESP_A2D_MEDIA_CTRL_START, ESP_A2D_MEDIA_CTRL_SUSPEND } esp_a2d_media_ctrl_t;
typedef enum { ESP_A2D_CONNECTION_STATE_EVT = 0, ESP_A2D_AUDIO_STATE_EVT, ESP_A2D_AUDIO_CFG_EVT, ESP_A2D_MEDIA_CTRL_ACK_EVT, ESP_A2D_PROF_STATE_EVT } esp_a2d_cb_event_t;
typedef union {
  struct { esp_a2d_connection_state_t state; esp_bd_addr_t remote_bda; } conn_stat;
  struct { esp_a2d_audio_state_t state; esp_bd_addr_t remote_bda; } audio_stat;
  struct { esp_bd_addr_t remote_bda; esp_a2d_mcc_t mcc; } audio_cfg;
  struct { esp_a2d_media_ctrl_t cmd; esp_a2d_media_ctrl_ack_t status; } media_ctrl_stat;
} esp_a2d_cb_param_t;
typedef void (*esp_a2d_cb_t)(esp_a2d_cb_event_t event, esp_a2d_cb_param_t* param);
esp_err_t esp_a2d_register_callback(esp_a2d_cb_t callback);
esp_err_t esp_a2d_sink_init(void);
esp_err_t esp_a2d_sink_deinit(void);
esp_err_t esp_a2d_sink_disconnect(esp_bd_addr_t remote_bda);
esp_err_t esp_a2d_source_init(void);
esp_err_t esp_a2d_source_deinit(void);
esp_err_t esp_a2d_source_connect(esp_bd_addr_t remote_bda);
esp_err_t esp_a2d_source_disconnect(esp_bd_addr_t remote_bda);
esp_err_t esp_a2d_media_ctrl(esp_a2d_media_ctrl_t ctrl);
