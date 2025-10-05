/**
 * @file nixie_display.c
 * @brief Nixie tube display driver implementation
 */

#include "nixie_display.h"
#include "pin_config.h"
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "led_strip_encoder.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "NIXIE";

// Nixie tube positions (indices into digits array)
// We'll display: HH:MM:SS format
#define TUBE_HOUR_TENS      0
#define TUBE_HOUR_ONES      1
#define TUBE_MIN_TENS       2
#define TUBE_MIN_ONES       3
#define TUBE_SEC_TENS       4
#define TUBE_SEC_ONES       5

// HV5222 bit mappings (0-indexed)
// Hour tens:   HV1-10   = bits 0-9
// Hour ones:   HV11-20  = bits 10-19
// Minute tens: HV21-30  = bits 20-29
// Minute ones: HV31-40  = bits 30-39
// Second tens: HV41-50  = bits 40-49
// Second ones: HV51-60  = bits 50-59
// Dots 1-2:    HV61-62  = bits 60-61 (62 is bottom)
// Dots 3-4:    HV63-64  = bits 62-63 (64 is bottom)

// Display state
static struct {
    uint8_t digits[6];      // HH:MM:SS (6 digits)
    uint8_t dots;           // Dot mask (4 bits for 4 separator dots)
    bool enabled;           // Display on/off
    uint64_t shift_data;    // 64-bit data for two HV5222 chips
} display_state = {
    .digits = {0, 0, 0, 0, 0, 0},
    .dots = 0x00,
    .enabled = true,
    .shift_data = 0
};

// WS2812B RGB LED state
static struct {
    uint8_t brightness;
    uint8_t pattern;
    rmt_channel_handle_t led_chan;
    rmt_encoder_handle_t led_encoder;
} rgb_state = {
    .brightness = 128,
    .pattern = 0
};

/**
 * @brief Write data to HV5222 shift registers via bit-banging
 */
static void hv5222_write(uint64_t data) {
    // Pull strobe low during data transfer
    gpio_set_level(PIN_NIXIE_STROBE, 0);
    
    // Shift out 64 bits (MSB first) for two cascaded HV5222s
    for (int i = 63; i >= 0; i--) {
        gpio_set_level(PIN_NIXIE_CLK, 0);
        gpio_set_level(PIN_NIXIE_DATA, (data >> i) & 0x01);
        ets_delay_us(1);  // Small delay for setup time
        gpio_set_level(PIN_NIXIE_CLK, 1);
        ets_delay_us(1);  // Small delay for hold time
    }
    
    // Pulse strobe to latch data
    gpio_set_level(PIN_NIXIE_STROBE, 1);
    ets_delay_us(1);
    gpio_set_level(PIN_NIXIE_STROBE, 0);
}

/**
 * @brief Update the shift register data based on current digits
 */
static void update_shift_data(void) {
    uint64_t data = 0;
    
    // Map each digit to its corresponding HV5222 outputs
    // Each tube uses 10 consecutive bits (one for each cathode 0-9)
    
    // Hour tens: HV1-10 (bits 0-9)
    if (display_state.digits[TUBE_HOUR_TENS] < 10) {
        data |= (1ULL << (0 + display_state.digits[TUBE_HOUR_TENS]));
    }
    
    // Hour ones: HV11-20 (bits 10-19)
    if (display_state.digits[TUBE_HOUR_ONES] < 10) {
        data |= (1ULL << (10 + display_state.digits[TUBE_HOUR_ONES]));
    }
    
    // Minute tens: HV21-30 (bits 20-29)
    if (display_state.digits[TUBE_MIN_TENS] < 10) {
        data |= (1ULL << (20 + display_state.digits[TUBE_MIN_TENS]));
    }
    
    // Minute ones: HV31-40 (bits 30-39)
    if (display_state.digits[TUBE_MIN_ONES] < 10) {
        data |= (1ULL << (30 + display_state.digits[TUBE_MIN_ONES]));
    }
    
    // Second tens: HV41-50 (bits 40-49)
    if (display_state.digits[TUBE_SEC_TENS] < 10) {
        data |= (1ULL << (40 + display_state.digits[TUBE_SEC_TENS]));
    }
    
    // Second ones: HV51-60 (bits 50-59)
    if (display_state.digits[TUBE_SEC_ONES] < 10) {
        data |= (1ULL << (50 + display_state.digits[TUBE_SEC_ONES]));
    }
    
    // Dots: HV61-64 (bits 60-63)
    // Dot 0 (top of first pair): HV61 = bit 60
    // Dot 1 (bottom of first pair): HV62 = bit 61
    // Dot 2 (top of second pair): HV63 = bit 62
    // Dot 3 (bottom of second pair): HV64 = bit 63
    if (display_state.dots & 0x01) data |= (1ULL << 60);  // Dot 0
    if (display_state.dots & 0x02) data |= (1ULL << 61);  // Dot 1
    if (display_state.dots & 0x04) data |= (1ULL << 62);  // Dot 2
    if (display_state.dots & 0x08) data |= (1ULL << 63);  // Dot 3
    
    display_state.shift_data = data;
}

esp_err_t nixie_display_init(void) {
    ESP_LOGI(TAG, "Initializing nixie display");
    
    // Configure GPIO pins for HV5222 control
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << PIN_NIXIE_CLK) | 
                        (1ULL << PIN_NIXIE_DATA) | 
                        (1ULL << PIN_NIXIE_STROBE) | 
                        (1ULL << PIN_NIXIE_OE) |
                        (1ULL << PIN_NIXIE_ENABLE),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&io_conf));
    
    // Initialize pins to safe state
    gpio_set_level(PIN_NIXIE_CLK, 0);
    gpio_set_level(PIN_NIXIE_DATA, 0);
    gpio_set_level(PIN_NIXIE_STROBE, 0);
    gpio_set_level(PIN_NIXIE_OE, 1);        // Output disabled (active low)
    gpio_set_level(PIN_NIXIE_ENABLE, 0);    // Enable nixie power (active low)
    
    // Clear shift registers
    hv5222_write(0);
    
    // Enable outputs
    gpio_set_level(PIN_NIXIE_OE, 0);
    
    // Initialize WS2812B RMT channel
    rmt_tx_channel_config_t tx_chan_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .gpio_num = PIN_RGB_LED,
        .mem_block_symbols = 64,
        .resolution_hz = 10000000,  // 10MHz
        .trans_queue_depth = 4,
    };
    ESP_ERROR_CHECK(rmt_new_tx_channel(&tx_chan_config, &rgb_state.led_chan));
    
    led_strip_encoder_config_t encoder_config = {
        .resolution = 10000000,
    };
    ESP_ERROR_CHECK(rmt_new_led_strip_encoder(&encoder_config, &rgb_state.led_encoder));
    
    ESP_ERROR_CHECK(rmt_enable(rgb_state.led_chan));
    
    ESP_LOGI(TAG, "Nixie display initialized");
    return ESP_OK;
}

esp_err_t nixie_display_set_time(uint8_t hour, uint8_t minute, uint8_t second) {
    if (hour > 23 || minute > 59 || second > 59) {
        return ESP_ERR_INVALID_ARG;
    }
    
    display_state.digits[TUBE_HOUR_TENS] = hour / 10;
    display_state.digits[TUBE_HOUR_ONES] = hour % 10;
    display_state.digits[TUBE_MIN_TENS] = minute / 10;
    display_state.digits[TUBE_MIN_ONES] = minute % 10;
    display_state.digits[TUBE_SEC_TENS] = second / 10;
    display_state.digits[TUBE_SEC_ONES] = second % 10;
    
    update_shift_data();
    hv5222_write(display_state.shift_data);
    
    return ESP_OK;
}

esp_err_t nixie_display_set_frequency(float freq_mhz) {
    if (freq_mhz < 88.0 || freq_mhz > 108.0) {
        return ESP_ERR_INVALID_ARG;
    }
    
    // Display frequency as XXX.X (e.g., 101.5 as "101 5")
    // Using first 4 digits: HH:MM positions
    uint16_t freq_int = (uint16_t)(freq_mhz * 10);
    
    display_state.digits[TUBE_HOUR_TENS] = (freq_int / 1000) % 10;
    display_state.digits[TUBE_HOUR_ONES] = (freq_int / 100) % 10;
    display_state.digits[TUBE_MIN_TENS] = (freq_int / 10) % 10;
    display_state.digits[TUBE_MIN_ONES] = freq_int % 10;
    display_state.digits[TUBE_SEC_TENS] = 0;  // Clear seconds
    display_state.digits[TUBE_SEC_ONES] = 0;
    
    update_shift_data();
    hv5222_write(display_state.shift_data);
    
    return ESP_OK;
}

esp_err_t nixie_display_set_digits(const uint8_t digits[6]) {
    for (int i = 0; i < 6; i++) {
        if (digits[i] > 9) {
            return ESP_ERR_INVALID_ARG;
        }
        display_state.digits[i] = digits[i];
    }
    
    update_shift_data();
    hv5222_write(display_state.shift_data);
    
    return ESP_OK;
}

esp_err_t nixie_display_set_dots(uint8_t dot_mask) {
    display_state.dots = dot_mask & 0x0F;
    
    update_shift_data();
    hv5222_write(display_state.shift_data);
    
    return ESP_OK;
}

esp_err_t nixie_display_enable(bool enable) {
    display_state.enabled = enable;
    
    if (enable) {
        gpio_set_level(PIN_NIXIE_ENABLE, 0);  // Active low
        gpio_set_level(PIN_NIXIE_OE, 0);
    } else {
        gpio_set_level(PIN_NIXIE_OE, 1);
        gpio_set_level(PIN_NIXIE_ENABLE, 1);
    }
    
    return ESP_OK;
}

esp_err_t nixie_display_set_rgb_brightness(uint8_t brightness) {
    rgb_state.brightness = brightness;
    // Re-apply current pattern with new brightness
    return nixie_display_set_rgb_pattern(rgb_state.pattern);
}

esp_err_t nixie_display_set_rgb_color(uint8_t r, uint8_t g, uint8_t b) {
    // Scale by brightness
    r = (r * rgb_state.brightness) / 255;
    g = (g * rgb_state.brightness) / 255;
    b = (b * rgb_state.brightness) / 255;
    
    // Set all 6 LEDs to same color
    uint8_t led_data[NUM_RGB_LEDS * 3];
    for (int i = 0; i < NUM_RGB_LEDS; i++) {
        led_data[i * 3 + 0] = g;  // WS2812B order is GRB
        led_data[i * 3 + 1] = r;
        led_data[i * 3 + 2] = b;
    }
    
    rmt_transmit_config_t tx_config = {
        .loop_count = 0,
    };
    
    ESP_ERROR_CHECK(rmt_transmit(rgb_state.led_chan, rgb_state.led_encoder, 
                                 led_data, sizeof(led_data), &tx_config));
    
    return ESP_OK;
}

esp_err_t nixie_display_set_rgb_pattern(uint8_t pattern_id) {
    rgb_state.pattern = pattern_id;
    
    switch (pattern_id) {
        case 0:  // Off
            return nixie_display_set_rgb_color(0, 0, 0);
        
        case 1:  // Warm white
            return nixie_display_set_rgb_color(255, 147, 41);
        
        case 2:  // Cool blue
            return nixie_display_set_rgb_color(41, 128, 255);
        
        case 3:  // Purple
            return nixie_display_set_rgb_color(128, 0, 255);
        
        default:
            return ESP_ERR_INVALID_ARG;
    }
}

esp_err_t nixie_display_show_pattern(uint8_t pattern_id) {
    // Simple test pattern - count up on all tubes
    for (int i = 0; i < 10; i++) {
        uint8_t digits[6] = {i, i, i, i, i, i};
        nixie_display_set_digits(digits);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    
    return ESP_OK;
}

esp_err_t nixie_display_anti_poison_cycle(uint32_t duration_ms) {
    // Cycle through all digits to prevent cathode poisoning
    for (int digit = 0; digit < 10; digit++) {
        uint8_t digits[6] = {digit, digit, digit, digit, digit, digit};
        nixie_display_set_digits(digits);
        vTaskDelay(pdMS_TO_TICKS(duration_ms));
    }
    
    return ESP_OK;
}