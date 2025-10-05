/**
 * @file nixie_display.h
 * @brief Nixie tube display driver using HV5222 shift registers
 */

#ifndef NIXIE_DISPLAY_H
#define NIXIE_DISPLAY_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

// Display configuration
#define NUM_NIXIE_DIGITS    6   // HH:MM:SS (6 tubes)
#define NUM_SEPARATOR_DOTS  4   // Separator dots (IN-6 tubes)
#define TOTAL_CATHODES      64  // 2x HV5222 (32 outputs each)

// RGB LED configuration
#define NUM_RGB_LEDS        6

// Brightness levels (0-255)
#define BRIGHTNESS_MIN      0
#define BRIGHTNESS_MAX      255
#define BRIGHTNESS_DEFAULT  128

/**
 * @brief Initialize nixie display driver
 * @return ESP_OK on success
 */
esp_err_t nixie_display_init(void);

/**
 * @brief Set time to display (24-hour format)
 * @param hour Hour (0-23)
 * @param minute Minute (0-59)
 * @param second Second (0-59)
 * @return ESP_OK on success
 */
esp_err_t nixie_display_set_time(uint8_t hour, uint8_t minute, uint8_t second);

/**
 * @brief Set frequency to display (for radio mode)
 * @param freq_mhz Frequency in MHz (e.g., 101.5)
 * @return ESP_OK on success
 */
esp_err_t nixie_display_set_frequency(float freq_mhz);

/**
 * @brief Set date to display (DD-MM-YY format)
 * @param day Day (1-31)
 * @param month Month (1-12)
 * @param year Year (2000-2099)
 * @return ESP_OK on success
 */
esp_err_t nixie_display_set_date(uint8_t day, uint8_t month, uint16_t year);

/**
 * @brief Set custom digits
 * @param digits Array of 6 digits (0-9)
 * @return ESP_OK on success
 */
esp_err_t nixie_display_set_digits(const uint8_t digits[6]);

/**
 * @brief Control separator dots visibility
 * @param dot_mask Bitmask for which dots to light (bit 0-3)
 * @return ESP_OK on success
 */
esp_err_t nixie_display_set_dots(uint8_t dot_mask);

/**
 * @brief Turn display on/off
 * @param enable true to enable, false to disable
 * @return ESP_OK on success
 */
esp_err_t nixie_display_enable(bool enable);

/**
 * @brief Set RGB LED brightness
 * @param brightness Brightness level (0-255)
 * @return ESP_OK on success
 */
esp_err_t nixie_display_set_rgb_brightness(uint8_t brightness);

/**
 * @brief Set RGB LED color for all LEDs
 * @param r Red (0-255)
 * @param g Green (0-255)
 * @param b Blue (0-255)
 * @return ESP_OK on success
 */
esp_err_t nixie_display_set_rgb_color(uint8_t r, uint8_t g, uint8_t b);

/**
 * @brief Set RGB LED pattern/animation
 * @param pattern_id Pattern ID (0=off, 1=solid, 2=rainbow, 3=breathing)
 * @return ESP_OK on success
 */
esp_err_t nixie_display_set_rgb_pattern(uint8_t pattern_id);

/**
 * @brief Show loading animation or pattern
 * @param pattern_id Pattern ID (0-3)
 * @return ESP_OK on success
 */
esp_err_t nixie_display_show_pattern(uint8_t pattern_id);

/**
 * @brief Cycle through all digits (cathode poisoning prevention)
 * @param duration_ms Duration to show each digit
 * @return ESP_OK on success
 */
esp_err_t nixie_display_anti_poison_cycle(uint32_t duration_ms);

#endif // NIXIE_DISPLAY_H