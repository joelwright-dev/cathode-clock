/**
 * @file fm_radio.c
 * @brief TEA5767 FM radio tuner driver implementation
 */

#include "fm_radio.h"
#include "pin_config.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>

static const char *TAG = "FM";

// TEA5767 uses 5 write bytes and 5 read bytes
#define TEA5767_WRITE_BYTES 5
#define TEA5767_READ_BYTES  5

// Register bit definitions - Write Bytes
// Byte 1
#define TEA5767_MUTE        0x80
#define TEA5767_SEARCH_MODE 0x40

// Byte 2 (PLL low byte)

// Byte 3
#define TEA5767_SEARCH_UP   0x80
#define TEA5767_SEARCH_STOP_LOW   0x20
#define TEA5767_SEARCH_STOP_MED   0x40
#define TEA5767_SEARCH_STOP_HIGH  0x60
#define TEA5767_SIDE_INJ_HIGH     0x10
#define TEA5767_MONO            0x08
#define TEA5767_MUTE_RIGHT      0x04
#define TEA5767_MUTE_LEFT       0x02
#define TEA5767_SWP1            0x01

// Byte 4
#define TEA5767_SWP2            0x80
#define TEA5767_STANDBY         0x40
#define TEA5767_BAND_JAPAN      0x20
#define TEA5767_XTAL_32768      0x10
#define TEA5767_SOFT_MUTE       0x08
#define TEA5767_HCC             0x04
#define TEA5767_SNC             0x02
#define TEA5767_SEARCH_INDICATOR 0x01

// Byte 5
#define TEA5767_PLLREF          0x80
#define TEA5767_DTC             0x40

// Read Bytes
// Byte 1
#define TEA5767_READY_FLAG      0x80
#define TEA5767_BAND_LIMIT_FLAG 0x40

// Byte 3
#define TEA5767_STEREO_FLAG     0x80

// Crystal frequency (32.768 kHz)
#define TEA5767_XTAL_FREQ 32768

// FM band limits (MHz)
#define FM_FREQ_MIN 87.5
#define FM_FREQ_MAX 108.0

// External I2C bus handle (shared with RTC)
extern i2c_master_bus_handle_t i2c_bus_handle;
static i2c_master_dev_handle_t tea5767_handle = NULL;

// Current radio state
static struct {
    float frequency;
    bool muted;
    bool powered;
    uint8_t write_regs[TEA5767_WRITE_BYTES];
} radio_state = {
    .frequency = 101.5,
    .muted = false,
    .powered = false
};

/**
 * @brief Calculate PLL value from frequency
 */
static uint16_t freq_to_pll(float freq_mhz) {
    // PLL = 4 * (freq_MHz * 1000000 + IF) / XTAL_FREQ
    // IF = 225kHz for high-side injection
    uint32_t pll = (uint32_t)(4.0 * (freq_mhz * 1000000.0 + 225000.0) / TEA5767_XTAL_FREQ);
    return (uint16_t)pll;
}

/**
 * @brief Calculate frequency from PLL value
 */
static float pll_to_freq(uint16_t pll) {
    // freq = ((PLL * XTAL_FREQ / 4) - IF) / 1000000
    float freq = ((pll * TEA5767_XTAL_FREQ / 4.0) - 225000.0) / 1000000.0;
    return freq;
}

/**
 * @brief Write registers to TEA5767
 */
static esp_err_t tea5767_write_regs(void) {
    if (tea5767_handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    
    esp_err_t ret = i2c_master_transmit(tea5767_handle, radio_state.write_regs, 
                                        TEA5767_WRITE_BYTES, 1000);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write to TEA5767: %s", esp_err_to_name(ret));
    }
    return ret;
}

/**
 * @brief Read status from TEA5767
 */
static esp_err_t tea5767_read_status(uint8_t *data) {
    if (tea5767_handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    
    esp_err_t ret = i2c_master_receive(tea5767_handle, data, TEA5767_READ_BYTES, 1000);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read from TEA5767: %s", esp_err_to_name(ret));
    }
    return ret;
}

esp_err_t fm_radio_init(void) {
    ESP_LOGI(TAG, "Initializing TEA5767 FM radio");
    
    // Note: I2C bus should already be initialized by DS3231
    if (i2c_bus_handle == NULL) {
        ESP_LOGE(TAG, "I2C bus not initialized");
        return ESP_ERR_INVALID_STATE;
    }
    
    // Add TEA5767 device to bus
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = TEA5767_ADDR,
        .scl_speed_hz = I2C_MASTER_FREQ_HZ,
    };
    
    esp_err_t ret = i2c_master_bus_add_device(i2c_bus_handle, &dev_cfg, &tea5767_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to add TEA5767 device: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Initialize registers to default values
    radio_state.write_regs[0] = TEA5767_MUTE;  // Muted initially
    radio_state.write_regs[1] = 0x00;
    radio_state.write_regs[2] = TEA5767_SIDE_INJ_HIGH;  // High-side injection
    radio_state.write_regs[3] = TEA5767_XTAL_32768 | TEA5767_SOFT_MUTE | TEA5767_HCC;
    radio_state.write_regs[4] = 0x00;
    
    // Set initial frequency
    fm_radio_set_frequency(radio_state.frequency);
    
    ESP_LOGI(TAG, "TEA5767 initialized");
    return ESP_OK;
}

esp_err_t fm_radio_power_on(void) {
    if (radio_state.powered) {
        return ESP_OK;  // Already on
    }
    
    ESP_LOGI(TAG, "Powering on FM radio");
    
    // Clear standby bit
    radio_state.write_regs[3] &= ~TEA5767_STANDBY;
    
    esp_err_t ret = tea5767_write_regs();
    if (ret == ESP_OK) {
        radio_state.powered = true;
        
        // Unmute if not explicitly muted
        if (!radio_state.muted) {
            fm_radio_set_mute(false);
        }
    }
    
    return ret;
}

esp_err_t fm_radio_power_off(void) {
    if (!radio_state.powered) {
        return ESP_OK;  // Already off
    }
    
    ESP_LOGI(TAG, "Powering off FM radio");
    
    // Set standby bit
    radio_state.write_regs[3] |= TEA5767_STANDBY;
    
    esp_err_t ret = tea5767_write_regs();
    if (ret == ESP_OK) {
        radio_state.powered = false;
    }
    
    return ret;
}

esp_err_t fm_radio_set_frequency(float freq_mhz) {
    if (freq_mhz < FM_FREQ_MIN || freq_mhz > FM_FREQ_MAX) {
        ESP_LOGE(TAG, "Frequency %.1f MHz out of range", freq_mhz);
        return ESP_ERR_INVALID_ARG;
    }
    
    ESP_LOGI(TAG, "Setting frequency to %.1f MHz", freq_mhz);
    
    // Calculate PLL value
    uint16_t pll = freq_to_pll(freq_mhz);
    
    // Update frequency bytes (high byte in reg 0, low byte in reg 1)
    // Clear search mode and mute bits, preserve other settings
    radio_state.write_regs[0] &= TEA5767_MUTE;  // Keep only mute bit
    radio_state.write_regs[0] |= (pll >> 8) & 0x3F;
    radio_state.write_regs[1] = pll & 0xFF;
    
    esp_err_t ret = tea5767_write_regs();
    if (ret == ESP_OK) {
        radio_state.frequency = freq_mhz;
    }
    
    return ret;
}

esp_err_t fm_radio_get_frequency(float *freq_mhz) {
    if (freq_mhz == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    
    uint8_t status[TEA5767_READ_BYTES];
    esp_err_t ret = tea5767_read_status(status);
    if (ret != ESP_OK) {
        return ret;
    }
    
    // Extract PLL value from status bytes
    uint16_t pll = ((status[0] & 0x3F) << 8) | status[1];
    *freq_mhz = pll_to_freq(pll);
    
    return ESP_OK;
}

esp_err_t fm_radio_seek(bool search_up) {
    ESP_LOGI(TAG, "Seeking %s", search_up ? "up" : "down");
    
    // Calculate PLL for current frequency
    uint16_t pll = freq_to_pll(radio_state.frequency);
    
    // Set search mode with direction
    radio_state.write_regs[0] = TEA5767_SEARCH_MODE | ((pll >> 8) & 0x3F);
    radio_state.write_regs[1] = pll & 0xFF;
    
    if (search_up) {
        radio_state.write_regs[2] |= TEA5767_SEARCH_UP;
    } else {
        radio_state.write_regs[2] &= ~TEA5767_SEARCH_UP;
    }
    
    // Set search stop level to medium
    radio_state.write_regs[2] &= 0x9F;  // Clear stop level bits
    radio_state.write_regs[2] |= TEA5767_SEARCH_STOP_MED;
    
    esp_err_t ret = tea5767_write_regs();
    if (ret != ESP_OK) {
        return ret;
    }
    
    // Wait for search to complete (poll ready flag)
    uint8_t status[TEA5767_READ_BYTES];
    int timeout = 50;  // 5 seconds max
    
    while (timeout-- > 0) {
        vTaskDelay(pdMS_TO_TICKS(100));
        
        ret = tea5767_read_status(status);
        if (ret != ESP_OK) {
            return ret;
        }
        
        // Check ready flag
        if (status[0] & TEA5767_READY_FLAG) {
            // Extract new frequency
            uint16_t pll = ((status[0] & 0x3F) << 8) | status[1];
            radio_state.frequency = pll_to_freq(pll);
            
            ESP_LOGI(TAG, "Found station at %.1f MHz", radio_state.frequency);
            
            // Exit search mode
            radio_state.write_regs[0] &= ~TEA5767_SEARCH_MODE;
            radio_state.write_regs[0] |= (pll >> 8) & 0x3F;
            radio_state.write_regs[1] = pll & 0xFF;
            tea5767_write_regs();
            
            return ESP_OK;
        }
        
        // Check band limit flag
        if (status[0] & TEA5767_BAND_LIMIT_FLAG) {
            ESP_LOGW(TAG, "Reached band limit");
            
            // Exit search mode
            radio_state.write_regs[0] &= ~TEA5767_SEARCH_MODE;
            tea5767_write_regs();
            
            return ESP_ERR_NOT_FOUND;
        }
    }
    
    ESP_LOGW(TAG, "Search timeout");
    
    // Exit search mode
    radio_state.write_regs[0] &= ~TEA5767_SEARCH_MODE;
    tea5767_write_regs();
    
    return ESP_ERR_TIMEOUT;
}

esp_err_t fm_radio_get_signal_strength(uint8_t *strength) {
    if (strength == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    
    uint8_t status[TEA5767_READ_BYTES];
    esp_err_t ret = tea5767_read_status(status);
    if (ret != ESP_OK) {
        return ret;
    }
    
    // Signal strength is in byte 3, bits 3-0 (ADC level)
    *strength = status[3] >> 4;
    
    return ESP_OK;
}

esp_err_t fm_radio_set_mute(bool mute) {
    radio_state.muted = mute;
    
    if (mute) {
        radio_state.write_regs[0] |= TEA5767_MUTE;
    } else {
        radio_state.write_regs[0] &= ~TEA5767_MUTE;
    }
    
    return tea5767_write_regs();
}

bool fm_radio_is_stereo(void) {
    uint8_t status[TEA5767_READ_BYTES];
    
    if (tea5767_read_status(status) != ESP_OK) {
        return false;
    }
    
    // Check stereo flag in byte 2
    return (status[2] & TEA5767_STEREO_FLAG) != 0;
}