/**
 * @file audio_controller.h
 * @brief Audio system controller (PCM5102A DAC, TPA2016 amp, CD4066 switching)
 */

#ifndef AUDIO_CONTROLLER_H
#define AUDIO_CONTROLLER_H

#include "esp_err.h"
#include <stdint.h>

typedef enum {
    AUDIO_SOURCE_OFF = 0,
    AUDIO_SOURCE_FM_RADIO,
    AUDIO_SOURCE_BLUETOOTH
} audio_source_t;

/**
 * @brief Initialize audio controller
 * @return ESP_OK on success
 */
esp_err_t audio_controller_init(void);

/**
 * @brief Set audio source (controls CD4066 switches)
 * @param source Audio source to select
 * @return ESP_OK on success
 */
esp_err_t audio_set_source(audio_source_t source);

/**
 * @brief Set volume (TPA2016 amplifier)
 * @param volume Volume level 0-100
 * @return ESP_OK on success
 */
esp_err_t audio_set_volume(uint8_t volume);

/**
 * @brief Start I2S for Bluetooth audio playback
 * @return ESP_OK on success
 */
esp_err_t audio_start_i2s(void);

/**
 * @brief Stop I2S
 * @return ESP_OK on success
 */
esp_err_t audio_stop_i2s(void);

/**
 * @brief Write audio data to I2S (for Bluetooth A2DP)
 * @param data Audio data buffer
 * @param size Data size in bytes
 * @return ESP_OK on success
 */
esp_err_t audio_write_i2s(const uint8_t *data, size_t size);

#endif // AUDIO_CONTROLLER_H