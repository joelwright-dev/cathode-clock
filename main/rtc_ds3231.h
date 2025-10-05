/**
 * @file rtc_ds3231.h
 * @brief DS3231M RTC driver
 */

#ifndef RTC_DS3231_H
#define RTC_DS3231_H

#include <stdint.h>
#include "esp_err.h"

typedef struct {
    uint8_t second;  // 0-59
    uint8_t minute;  // 0-59
    uint8_t hour;    // 0-23 (24-hour format)
    uint8_t day;     // 1-7 (day of week)
    uint8_t date;    // 1-31
    uint8_t month;   // 1-12
    uint16_t year;   // 2000-2099
} rtc_time_t;

/**
 * @brief Initialize DS3231 RTC
 * @return ESP_OK on success
 */
esp_err_t ds3231_init(void);

/**
 * @brief Get current time from RTC
 * @param time Pointer to time structure
 * @return ESP_OK on success
 */
esp_err_t ds3231_get_time(rtc_time_t *time);

/**
 * @brief Set RTC time
 * @param time Pointer to time structure
 * @return ESP_OK on success
 */
esp_err_t ds3231_set_time(const rtc_time_t *time);

/**
 * @brief Get RTC temperature
 * @param temp_c Pointer to temperature in Celsius
 * @return ESP_OK on success
 */
esp_err_t ds3231_get_temperature(float *temp_c);

/**
 * @brief Force a temperature conversion
 * @note Temperature is normally updated every 64 seconds automatically
 * @return ESP_OK on success
 */
esp_err_t ds3231_force_temp_conversion(void);

#endif // RTC_DS3231_H