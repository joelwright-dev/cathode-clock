/**
 * @file bluetooth_audio.h
 * @brief Bluetooth A2DP sink (audio receiver)
 */

#ifndef BLUETOOTH_AUDIO_H
#define BLUETOOTH_AUDIO_H

#include "esp_err.h"
#include <stdbool.h>

/**
 * @brief Initialize Bluetooth audio (A2DP sink)
 * @param device_name Bluetooth device name
 * @return ESP_OK on success
 */
esp_err_t bluetooth_audio_init(const char *device_name);

/**
 * @brief Check if Bluetooth is connected
 * @return true if connected
 */
bool bluetooth_is_connected(void);

/**
 * @brief Start Bluetooth discovery (make device discoverable)
 * @return ESP_OK on success
 */
esp_err_t bluetooth_start_discovery(void);

/**
 * @brief Stop Bluetooth discovery
 * @return ESP_OK on success
 */
esp_err_t bluetooth_stop_discovery(void);

#endif // BLUETOOTH_AUDIO_H