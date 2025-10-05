/**
 * @file bluetooth_audio.c
 * @brief External Bluetooth module control via UART (CSR8645/BK8000L compatible)
 * 
 * This driver controls an external Bluetooth Classic module that handles A2DP audio.
 * The module outputs I2S audio which goes directly to the PCM5102A DAC.
 * We only need to send UART commands to control pairing, connection, etc.
 */

#include "bluetooth_audio.h"
#include "pin_config.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <string.h>

static const char *TAG = "BT_EXT";

// UART configuration for BT module
#define BT_UART_NUM         UART_NUM_1
#define BT_UART_TX_PIN      17  // TX from ESP32 to BT module RX
#define BT_UART_RX_PIN      18  // RX from BT module TX to ESP32
#define BT_UART_BAUD        9600
#define BT_UART_BUF_SIZE    1024

// AT Commands for common BT modules (adjust for your specific module)
// These work for BK8000L and similar modules
#define BT_CMD_PAIR         "AT+CA\r\n"      // Enter pairing mode
#define BT_CMD_DISCONNECT   "AT+CD\r\n"      // Disconnect
#define BT_CMD_NEXT         "AT+CN\r\n"      // Next track
#define BT_CMD_PREV         "AT+CP\r\n"      // Previous track
#define BT_CMD_PLAY_PAUSE   "AT+MA\r\n"      // Play/Pause toggle
#define BT_CMD_VOLUME_UP    "AT+CK\r\n"      // Volume up
#define BT_CMD_VOLUME_DOWN  "AT+CL\r\n"      // Volume down
#define BT_CMD_GET_STATUS   "AT+MO\r\n"      // Get connection status

// For CSR8645, use these instead:
// #define BT_CMD_PAIR         "PAIR\r\n"
// #define BT_CMD_DISCONNECT   "DISCONNECT\r\n"
// etc.

// Response parsing
#define BT_RESP_CONNECTED   "C1"      // Connected
#define BT_RESP_DISCONNECTED "C0"     // Disconnected
#define BT_RESP_PAIRING     "II"      // Pairing mode

// Bluetooth state
static struct {
    bool initialized;
    bool connected;
    bool pairing_mode;
    char device_name[32];
    TaskHandle_t rx_task_handle;
} bt_state = {
    .initialized = false,
    .connected = false,
    .pairing_mode = false,
    .rx_task_handle = NULL
};

/**
 * @brief Send AT command to BT module
 */
static esp_err_t bt_send_command(const char *cmd) {
    int len = strlen(cmd);
    int written = uart_write_bytes(BT_UART_NUM, cmd, len);
    
    if (written != len) {
        ESP_LOGE(TAG, "Failed to send command: %s", cmd);
        return ESP_FAIL;
    }
    
    ESP_LOGD(TAG, "Sent command: %s", cmd);
    return ESP_OK;
}

/**
 * @brief Parse responses from BT module
 */
static void parse_bt_response(const char *resp, size_t len) {
    ESP_LOGD(TAG, "BT Response: %.*s", len, resp);
    
    // Check for connection status changes
    if (strstr(resp, BT_RESP_CONNECTED) != NULL) {
        if (!bt_state.connected) {
            ESP_LOGI(TAG, "Bluetooth connected");
            bt_state.connected = true;
            bt_state.pairing_mode = false;
        }
    } else if (strstr(resp, BT_RESP_DISCONNECTED) != NULL) {
        if (bt_state.connected) {
            ESP_LOGI(TAG, "Bluetooth disconnected");
            bt_state.connected = false;
        }
    } else if (strstr(resp, BT_RESP_PAIRING) != NULL) {
        ESP_LOGI(TAG, "Bluetooth in pairing mode");
        bt_state.pairing_mode = true;
    }
    
    // Add more response parsing as needed for your specific module
}

/**
 * @brief UART receive task
 */
static void bt_uart_rx_task(void *pvParameters) {
    uint8_t data[BT_UART_BUF_SIZE];
    
    while (1) {
        int len = uart_read_bytes(BT_UART_NUM, data, BT_UART_BUF_SIZE - 1, 
                                  pdMS_TO_TICKS(100));
        
        if (len > 0) {
            data[len] = '\0';  // Null terminate
            parse_bt_response((char *)data, len);
        }
    }
}

esp_err_t bluetooth_audio_init(const char *device_name) {
    if (bt_state.initialized) {
        ESP_LOGW(TAG, "Bluetooth already initialized");
        return ESP_OK;
    }
    
    ESP_LOGI(TAG, "Initializing external Bluetooth module: %s", device_name);
    
    // Store device name
    strncpy(bt_state.device_name, device_name, sizeof(bt_state.device_name) - 1);
    
    // Configure UART for BT module communication
    uart_config_t uart_config = {
        .baud_rate = BT_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    
    esp_err_t ret = uart_param_config(BT_UART_NUM, &uart_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "UART param config failed: %s", esp_err_to_name(ret));
        return ret;
    }
    
    ret = uart_set_pin(BT_UART_NUM, BT_UART_TX_PIN, BT_UART_RX_PIN, 
                       UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "UART set pin failed: %s", esp_err_to_name(ret));
        return ret;
    }
    
    ret = uart_driver_install(BT_UART_NUM, BT_UART_BUF_SIZE, 
                             BT_UART_BUF_SIZE, 0, NULL, 0);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "UART driver install failed: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Give BT module time to boot
    vTaskDelay(pdMS_TO_TICKS(1000));
    
    // Create UART RX task
    xTaskCreate(bt_uart_rx_task, "bt_uart_rx", 4096, NULL, 5, 
                &bt_state.rx_task_handle);
    
    bt_state.initialized = true;
    
    // Query initial status
    bt_send_command(BT_CMD_GET_STATUS);
    
    ESP_LOGI(TAG, "External Bluetooth module initialized");
    return ESP_OK;
}

bool bluetooth_is_connected(void) {
    return bt_state.connected;
}

esp_err_t bluetooth_start_discovery(void) {
    ESP_LOGI(TAG, "Starting Bluetooth pairing mode");
    
    if (!bt_state.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    
    return bt_send_command(BT_CMD_PAIR);
}

esp_err_t bluetooth_stop_discovery(void) {
    ESP_LOGI(TAG, "Stopping Bluetooth discovery");
    
    if (!bt_state.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    
    // Most modules don't have explicit "stop discovery" 
    // They auto-exit pairing mode after timeout or connection
    bt_state.pairing_mode = false;
    
    return ESP_OK;
}

esp_err_t bluetooth_disconnect(void) {
    ESP_LOGI(TAG, "Disconnecting Bluetooth");
    
    if (!bt_state.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    
    return bt_send_command(BT_CMD_DISCONNECT);
}

esp_err_t bluetooth_play_pause(void) {
    ESP_LOGI(TAG, "Play/Pause");
    
    if (!bt_state.initialized || !bt_state.connected) {
        return ESP_ERR_INVALID_STATE;
    }
    
    return bt_send_command(BT_CMD_PLAY_PAUSE);
}

esp_err_t bluetooth_next_track(void) {
    ESP_LOGI(TAG, "Next track");
    
    if (!bt_state.initialized || !bt_state.connected) {
        return ESP_ERR_INVALID_STATE;
    }
    
    return bt_send_command(BT_CMD_NEXT);
}

esp_err_t bluetooth_prev_track(void) {
    ESP_LOGI(TAG, "Previous track");
    
    if (!bt_state.initialized || !bt_state.connected) {
        return ESP_ERR_INVALID_STATE;
    }
    
    return bt_send_command(BT_CMD_PREV);
}

esp_err_t bluetooth_volume_up(void) {
    if (!bt_state.initialized || !bt_state.connected) {
        return ESP_ERR_INVALID_STATE;
    }
    
    return bt_send_command(BT_CMD_VOLUME_UP);
}

esp_err_t bluetooth_volume_down(void) {
    if (!bt_state.initialized || !bt_state.connected) {
        return ESP_ERR_INVALID_STATE;
    }
    
    return bt_send_command(BT_CMD_VOLUME_DOWN);
}