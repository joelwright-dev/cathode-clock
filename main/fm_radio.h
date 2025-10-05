/**
 * @file fm_radio.h
 * @brief TEA5767 FM radio tuner driver
 */

#ifndef FM_RADIO_H
#define FM_RADIO_H

#include "esp_err.h"
#include <stdint.h>
#include <stdbool.h>

/**
 * @brief Initialize FM radio
 * @return ESP_OK on success
 */
esp_err_t fm_radio_init(void);

/**
 * @brief Power on the radio
 * @return ESP_OK on success
 */
esp_err_t fm_radio_power_on(void);

/**
 * @brief Power off the radio
 * @return ESP_OK on success
 */
esp_err_t fm_radio_power_off(void);

/**
 * @brief Set radio frequency
 * @param freq_mhz Frequency in MHz (87.5 - 108.0)
 * @return ESP_OK on success
 */
esp_err_t fm_radio_set_frequency(float freq_mhz);

/**
 * @brief Get current frequency
 * @param freq_mhz Pointer to store frequency
 * @return ESP_OK on success
 */
esp_err_t fm_radio_get_frequency(float *freq_mhz);

/**
 * @brief Search for next station
 * @param search_up true for up, false for down
 * @return ESP_OK on success, ESP_ERR_NOT_FOUND if band limit reached
 */
esp_err_t fm_radio_seek(bool search_up);

/**
 * @brief Get signal strength
 * @param strength Pointer to signal strength (0-15)
 * @return ESP_OK on success
 */
esp_err_t fm_radio_get_signal_strength(uint8_t *strength);

/**
 * @brief Mute/unmute radio
 * @param mute true to mute
 * @return ESP_OK on success
 */
esp_err_t fm_radio_set_mute(bool mute);

/**
 * @brief Check if current station is stereo
 * @return true if stereo signal detected
 */
bool fm_radio_is_stereo(void);

#endif // FM_RADIO_H