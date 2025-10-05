/**
 * @file rtc_ds3231.c
 * @brief DS3231M RTC driver implementation
 */

#include "rtc_ds3231.h"
#include "pin_config.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "DS3231";

// DS3231 Register addresses
#define DS3231_REG_SECONDS      0x00
#define DS3231_REG_MINUTES      0x01
#define DS3231_REG_HOURS        0x02
#define DS3231_REG_DAY          0x03
#define DS3231_REG_DATE         0x04
#define DS3231_REG_MONTH        0x05
#define DS3231_REG_YEAR         0x06
#define DS3231_REG_ALARM1_SEC   0x07
#define DS3231_REG_ALARM1_MIN   0x08
#define DS3231_REG_ALARM1_HOUR  0x09
#define DS3231_REG_ALARM1_DAY   0x0A
#define DS3231_REG_ALARM2_MIN   0x0B
#define DS3231_REG_ALARM2_HOUR  0x0C
#define DS3231_REG_ALARM2_DAY   0x0D
#define DS3231_REG_CONTROL      0x0E
#define DS3231_REG_STATUS       0x0F
#define DS3231_REG_TEMP_MSB     0x11
#define DS3231_REG_TEMP_LSB     0x12

// Control register bits
#define DS3231_CTRL_EOSC        0x80
#define DS3231_CTRL_BBSQW       0x40
#define DS3231_CTRL_CONV        0x20
#define DS3231_CTRL_RS2         0x10
#define DS3231_CTRL_RS1         0x08
#define DS3231_CTRL_INTCN       0x04
#define DS3231_CTRL_A2IE        0x02
#define DS3231_CTRL_A1IE        0x01

// Status register bits
#define DS3231_STAT_OSF         0x80
#define DS3231_STAT_32KHZ       0x08
#define DS3231_STAT_BSY         0x04
#define DS3231_STAT_A2F         0x02
#define DS3231_STAT_A1F         0x01

// I2C handle
i2c_master_bus_handle_t i2c_bus_handle = NULL;
static i2c_master_dev_handle_t ds3231_handle = NULL;

/**
 * @brief Convert BCD to decimal
 */
static uint8_t bcd_to_dec(uint8_t bcd) {
    return (bcd >> 4) * 10 + (bcd & 0x0F);
}

/**
 * @brief Convert decimal to BCD
 */
static uint8_t dec_to_bcd(uint8_t dec) {
    return ((dec / 10) << 4) | (dec % 10);
}

/**
 * @brief Write a byte to DS3231 register
 */
static esp_err_t ds3231_write_reg(uint8_t reg, uint8_t data) {
    uint8_t write_buf[2] = {reg, data};
    return i2c_master_transmit(ds3231_handle, write_buf, 2, 1000);
}

/**
 * @brief Read bytes from DS3231 registers
 */
static esp_err_t ds3231_read_regs(uint8_t reg, uint8_t *data, size_t len) {
    return i2c_master_transmit_receive(ds3231_handle, &reg, 1, data, len, 1000);
}

esp_err_t ds3231_init(void) {
    esp_err_t ret;
    
    ESP_LOGI(TAG, "Initializing DS3231 RTC");
    
    // Configure I2C master bus
    i2c_master_bus_config_t i2c_bus_config = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = PIN_I2C_SCL,
        .sda_io_num = PIN_I2C_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    
    ret = i2c_new_master_bus(&i2c_bus_config, &i2c_bus_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create I2C bus: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Add DS3231 device to bus
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DS3231_ADDR,
        .scl_speed_hz = I2C_MASTER_FREQ_HZ,
    };
    
    ret = i2c_master_bus_add_device(i2c_bus_handle, &dev_cfg, &ds3231_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to add DS3231 device: %s", esp_err_to_name(ret));
        i2c_del_master_bus(i2c_bus_handle);
        return ret;
    }
    
    // Read status register to check oscillator
    uint8_t status;
    ret = ds3231_read_regs(DS3231_REG_STATUS, &status, 1);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read status register: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Check if oscillator has stopped (power loss)
    if (status & DS3231_STAT_OSF) {
        ESP_LOGW(TAG, "Oscillator stop flag set - RTC may have lost time");
        
        // Clear the oscillator stop flag
        status &= ~DS3231_STAT_OSF;
        ret = ds3231_write_reg(DS3231_REG_STATUS, status);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to clear OSF: %s", esp_err_to_name(ret));
            return ret;
        }
    }
    
    // Configure control register
    // - Enable oscillator (EOSC=0)
    // - Disable square wave on battery (BBSQW=0)
    // - Disable interrupts (INTCN=0, A1IE=0, A2IE=0)
    // - Set square wave to 1Hz (RS2=0, RS1=0)
    uint8_t control = 0x00;
    ret = ds3231_write_reg(DS3231_REG_CONTROL, control);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write control register: %s", esp_err_to_name(ret));
        return ret;
    }
    
    ESP_LOGI(TAG, "DS3231 initialized successfully");
    return ESP_OK;
}

esp_err_t ds3231_get_time(rtc_time_t *time) {
    if (time == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    
    uint8_t data[7];
    esp_err_t ret = ds3231_read_regs(DS3231_REG_SECONDS, data, 7);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read time: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Convert BCD to decimal
    time->second = bcd_to_dec(data[0] & 0x7F);  // Mask out CH bit
    time->minute = bcd_to_dec(data[1] & 0x7F);
    time->hour = bcd_to_dec(data[2] & 0x3F);    // 24-hour format, mask out 12/24 and AM/PM bits
    time->day = bcd_to_dec(data[3] & 0x07);     // Day of week (1-7)
    time->date = bcd_to_dec(data[4] & 0x3F);
    time->month = bcd_to_dec(data[5] & 0x1F);   // Mask out century bit
    time->year = 2000 + bcd_to_dec(data[6]);
    
    return ESP_OK;
}

esp_err_t ds3231_set_time(const rtc_time_t *time) {
    if (time == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    
    // Validate input
    if (time->second > 59 || time->minute > 59 || time->hour > 23 ||
        time->day < 1 || time->day > 7 || 
        time->date < 1 || time->date > 31 ||
        time->month < 1 || time->month > 12 ||
        time->year < 2000 || time->year > 2099) {
        ESP_LOGE(TAG, "Invalid time values");
        return ESP_ERR_INVALID_ARG;
    }
    
    uint8_t data[8];
    data[0] = DS3231_REG_SECONDS;  // Starting register
    data[1] = dec_to_bcd(time->second);
    data[2] = dec_to_bcd(time->minute);
    data[3] = dec_to_bcd(time->hour);       // 24-hour format
    data[4] = dec_to_bcd(time->day);        // Day of week
    data[5] = dec_to_bcd(time->date);
    data[6] = dec_to_bcd(time->month);
    data[7] = dec_to_bcd(time->year - 2000);
    
    esp_err_t ret = i2c_master_transmit(ds3231_handle, data, 8, 1000);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set time: %s", esp_err_to_name(ret));
        return ret;
    }
    
    ESP_LOGI(TAG, "Time set: %04d-%02d-%02d %02d:%02d:%02d", 
             time->year, time->month, time->date,
             time->hour, time->minute, time->second);
    
    return ESP_OK;
}

esp_err_t ds3231_get_temperature(float *temp_c) {
    if (temp_c == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    
    uint8_t data[2];
    esp_err_t ret = ds3231_read_regs(DS3231_REG_TEMP_MSB, data, 2);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read temperature: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Temperature is 10-bit: MSB (8 bits) + LSB (upper 2 bits)
    // Resolution is 0.25°C per LSB
    int16_t temp_raw = (int16_t)((data[0] << 8) | data[1]) >> 6;
    *temp_c = temp_raw * 0.25f;
    
    return ESP_OK;
}

/**
 * @brief Force a temperature conversion
 * @note Temperature is normally updated every 64 seconds automatically
 * @return ESP_OK on success
 */
esp_err_t ds3231_force_temp_conversion(void);