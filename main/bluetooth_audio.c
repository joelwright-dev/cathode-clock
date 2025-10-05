/**
 * @file bluetooth_audio.c
 * @brief Bluetooth A2DP sink (audio receiver) implementation
 */

#include "bluetooth_audio.h"
#include "audio_controller.h"
#include "esp_log.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_bt_device.h"
#include "esp_gap_bt_api.h"
#include "esp_a2dp_api.h"
#include "esp_avrc_api.h"
#include <string.h>

static const char *TAG = "BT";

// Bluetooth state
static struct {
    bool initialized;
    bool connected;
    char device_name[32];
    esp_bd_addr_t remote_bda;
} bt_state = {
    .initialized = false,
    .connected = false
};

/**
 * @brief A2DP sink data callback (audio samples)
 */
static void bt_a2d_sink_data_cb(const uint8_t *data, uint32_t len) {
    // Forward audio data to I2S/DAC
    audio_write_i2s(data, len);
}

/**
 * @brief A2DP callback for connection state changes
 */
static void bt_a2d_cb(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *param) {
    switch (event) {
        case ESP_A2D_CONNECTION_STATE_EVT: {
            esp_a2d_cb_param_t *a2d = (esp_a2d_cb_param_t *)param;
            
            if (a2d->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
                ESP_LOGI(TAG, "A2DP connected");
                memcpy(bt_state.remote_bda, a2d->conn_stat.remote_bda, ESP_BD_ADDR_LEN);
                bt_state.connected = true;
                
                // Start I2S for audio playback
                audio_start_i2s();
                
            } else if (a2d->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
                ESP_LOGI(TAG, "A2DP disconnected");
                bt_state.connected = false;
                
                // Stop I2S
                audio_stop_i2s();
                
                // Make discoverable again
                bluetooth_start_discovery();
            }
            break;
        }
        
        case ESP_A2D_AUDIO_STATE_EVT: {
            esp_a2d_cb_param_t *a2d = (esp_a2d_cb_param_t *)param;
            
            if (a2d->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED) {
                ESP_LOGI(TAG, "A2DP audio started");
            } else if (a2d->audio_stat.state == ESP_A2D_AUDIO_STATE_STOPPED) {
                ESP_LOGI(TAG, "A2DP audio stopped");
            }
            break;
        }
        
        case ESP_A2D_AUDIO_CFG_EVT: {
            ESP_LOGI(TAG, "A2DP audio config received");
            // Note: Audio configuration details available in param->audio_cfg
            break;
        }
        
        default:
            ESP_LOGD(TAG, "A2DP event: %d", event);
            break;
    }
}

/**
 * @brief AVRC controller callback
 */
static void bt_avrc_ct_cb(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t *param) {
    switch (event) {
        case ESP_AVRC_CT_CONNECTION_STATE_EVT: {
            if (param->conn_stat.connected) {
                ESP_LOGI(TAG, "AVRC connected");
            } else {
                ESP_LOGI(TAG, "AVRC disconnected");
            }
            break;
        }
        
        case ESP_AVRC_CT_PASSTHROUGH_RSP_EVT: {
            ESP_LOGI(TAG, "AVRC passthrough response: key_code=%d, key_state=%d",
                     param->psth_rsp.key_code, param->psth_rsp.key_state);
            break;
        }
        
        case ESP_AVRC_CT_METADATA_RSP_EVT: {
            ESP_LOGI(TAG, "AVRC metadata received");
            break;
        }
        
        case ESP_AVRC_CT_CHANGE_NOTIFY_EVT: {
            ESP_LOGI(TAG, "AVRC change notify: event_id=%d", 
                     param->change_ntf.event_id);
            break;
        }
        
        default:
            ESP_LOGD(TAG, "AVRC event: %d", event);
            break;
    }
}

/**
 * @brief GAP callback for device discovery
 */
static void bt_gap_cb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param) {
    switch (event) {
        case ESP_BT_GAP_AUTH_CMPL_EVT: {
            if (param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
                ESP_LOGI(TAG, "Authentication success: %s", param->auth_cmpl.device_name);
            } else {
                ESP_LOGE(TAG, "Authentication failed, status: %d", param->auth_cmpl.stat);
            }
            break;
        }
        
        case ESP_BT_GAP_PIN_REQ_EVT: {
            ESP_LOGI(TAG, "PIN code request");
            // Auto-accept with PIN 0000
            esp_bt_pin_code_t pin_code = {'0', '0', '0', '0'};
            esp_bt_gap_pin_reply(param->pin_req.bda, true, 4, pin_code);
            break;
        }
        
        case ESP_BT_GAP_MODE_CHG_EVT: {
            ESP_LOGI(TAG, "GAP mode changed to: %d", param->mode_chg.mode);
            break;
        }
        
        default:
            ESP_LOGD(TAG, "GAP event: %d", event);
            break;
    }
}

esp_err_t bluetooth_audio_init(const char *device_name) {
    if (bt_state.initialized) {
        ESP_LOGW(TAG, "Bluetooth already initialized");
        return ESP_OK;
    }
    
    ESP_LOGI(TAG, "Initializing Bluetooth A2DP sink: %s", device_name);
    
    // Store device name
    strncpy(bt_state.device_name, device_name, sizeof(bt_state.device_name) - 1);
    
    // Release classic BT memory (we only need classic BT, not BLE)
    ESP_ERROR_CHECK(esp_bt_controller_mem_release(ESP_BT_MODE_BLE));
    
    // Initialize BT controller
    esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    esp_err_t ret = esp_bt_controller_init(&bt_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "BT controller init failed: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Enable BT controller in classic BT mode
    ret = esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "BT controller enable failed: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Initialize Bluedroid stack
    ret = esp_bluedroid_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Bluedroid init failed: %s", esp_err_to_name(ret));
        return ret;
    }
    
    ret = esp_bluedroid_enable();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Bluedroid enable failed: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Set device name
    esp_bt_gap_set_device_name(device_name);
    
    // Register GAP callback
    esp_bt_gap_register_callback(bt_gap_cb);
    
    // Set discoverable and connectable mode
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
    
    // Initialize AVRCP controller
    esp_avrc_ct_init();
    esp_avrc_ct_register_callback(bt_avrc_ct_cb);
    
    // Initialize A2DP sink
    esp_a2d_register_callback(bt_a2d_cb);
    esp_a2d_sink_register_data_callback(bt_a2d_sink_data_cb);
    esp_a2d_sink_init();
    
    // Set default parameters for legacy pairing (SSP)
    esp_bt_sp_param_t param_type = ESP_BT_SP_IOCAP_MODE;
    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_NONE;  // No input/output capability
    esp_bt_gap_set_security_param(param_type, &iocap, sizeof(uint8_t));
    
    // Auto-accept all pairing requests
    esp_bt_pin_type_t pin_type = ESP_BT_PIN_TYPE_FIXED;
    esp_bt_pin_code_t pin_code = {'0', '0', '0', '0'};
    esp_bt_gap_set_pin(pin_type, 4, pin_code);
    
    bt_state.initialized = true;
    
    ESP_LOGI(TAG, "Bluetooth initialized successfully");
    ESP_LOGI(TAG, "Device name: %s", device_name);
    
    // Get and print BT MAC address
    const uint8_t *bda = esp_bt_dev_get_address();
    ESP_LOGI(TAG, "BT MAC: %02x:%02x:%02x:%02x:%02x:%02x",
             bda[0], bda[1], bda[2], bda[3], bda[4], bda[5]);
    
    return ESP_OK;
}

bool bluetooth_is_connected(void) {
    return bt_state.connected;
}

esp_err_t bluetooth_start_discovery(void) {
    ESP_LOGI(TAG, "Starting discovery mode");
    
    // Set to discoverable and connectable
    esp_err_t ret = esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Set scan mode failed: %s", esp_err_to_name(ret));
        return ret;
    }
    
    return ESP_OK;
}

esp_err_t bluetooth_stop_discovery(void) {
    ESP_LOGI(TAG, "Stopping discovery mode");
    
    // Set to connectable but not discoverable
    esp_err_t ret = esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Set scan mode failed: %s", esp_err_to_name(ret));
        return ret;
    }
    
    return ESP_OK;
}