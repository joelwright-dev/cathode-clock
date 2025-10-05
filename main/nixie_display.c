/**
 * @file nixie_display.c
 * @brief Nixie tube display driver implementation
 */

#include "nixie_display.h"
#include "pin_config.h"
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "NIXIE";

// WS2812B timing (in RMT ticks at 10MHz: 1 tick = 0.1us)
#define WS2812_T0H_TICKS    3   // 0 bit high time: 0.3us
#define WS2812_T0L_TICKS    9   // 0 bit low time:  0.9us
#define WS2812_T1H_TICKS    9   // 1 bit high time: 0.9us
#define WS2812_T1L_TICKS    3   // 1 bit low time:  0.3us

// WS2812B RMT encoder structure
typedef struct {
    rmt_encoder_t base;
    rmt_encoder_t *bytes_encoder;
    rmt_encoder_t *copy_encoder;
    rmt_symbol_word_t ws2812_bit0;
    rmt_symbol_word_t ws2812_bit1;
    int state;
} rmt_ws2812_encoder_t;

static size_t rmt_encode_ws2812(rmt_encoder_t *encoder, rmt_channel_handle_t channel,
                                 const void *primary_data, size_t data_size,
                                 rmt_encode_state_t *ret_state) {
    rmt_ws2812_encoder_t *ws2812_encoder = __containerof(encoder, rmt_ws2812_encoder_t, base);
    rmt_encode_state_t session_state = RMT_ENCODING_RESET;
    int state = RMT_ENCODING_RESET;
    size_t encoded_symbols = 0;
    rmt_encoder_handle_t bytes_encoder = ws2812_encoder->bytes_encoder;
    rmt_encoder_handle_t copy_encoder = ws2812_encoder->copy_encoder;
    
    switch (ws2812_encoder->state) {
    case 0: // send RGB data
        encoded_symbols += bytes_encoder->encode(bytes_encoder, channel, primary_data, data_size, &session_state);
        if (session_state & RMT_ENCODING_COMPLETE) {
            ws2812_encoder->state = 1; // switch to next state when current encoding session finished
        }
        if (session_state & RMT_ENCODING_MEM_FULL) {
            state |= RMT_ENCODING_MEM_FULL;
            goto out;
        }
    // fall-through
    case 1: // send reset code
        encoded_symbols += copy_encoder->encode(copy_encoder, channel, &ws2812_encoder->ws2812_bit0, sizeof(rmt_symbol_word_t), &session_state);
        if (session_state & RMT_ENCODING_COMPLETE) {
            ws2812_encoder->state = RMT_ENCODING_RESET; // back to the initial encoding session
            state |= RMT_ENCODING_COMPLETE;
        }
        if (session_state & RMT_ENCODING_MEM_FULL) {
            state |= RMT_ENCODING_MEM_FULL;
            goto out;
        }
    }
out:
    *ret_state = state;
    return encoded_symbols;
}

static esp_err_t rmt_del_ws2812_encoder(rmt_encoder_t *encoder) {
    rmt_ws2812_encoder_t *ws2812_encoder = __containerof(encoder, rmt_ws2812_encoder_t, base);
    rmt_del_encoder(ws2812_encoder->bytes_encoder);
    rmt_del_encoder(ws2812_encoder->copy_encoder);
    free(ws2812_encoder);
    return ESP_OK;
}

static esp_err_t rmt_ws2812_encoder_reset(rmt_encoder_t *encoder) {
    rmt_ws2812_encoder_t *ws2812_encoder = __containerof(encoder, rmt_ws2812_encoder_t, base);
    rmt_encoder_reset(ws2812_encoder->bytes_encoder);
    rmt_encoder_reset(ws2812_encoder->copy_encoder);
    ws2812_encoder->state = RMT_ENCODING_RESET;
    return ESP_OK;
}

static esp_err_t rmt_new_ws2812_encoder(rmt_encoder_handle_t *ret_encoder) {
    esp_err_t ret = ESP_OK;
    rmt_ws2812_encoder_t *ws2812_encoder = NULL;
    
    ws2812_encoder = calloc(1, sizeof(rmt_ws2812_encoder_t));
    if (ws2812_encoder == NULL) {
        ESP_LOGE(TAG, "no mem for ws2812 encoder");
        return ESP_ERR_NO_MEM;
    }
    
    ws2812_encoder->base.encode = rmt_encode_ws2812;
    ws2812_encoder->base.del = rmt_del_ws2812_encoder;
    ws2812_encoder->base.reset = rmt_ws2812_encoder_reset;
    
    // WS2812B bit encoding
    ws2812_encoder->ws2812_bit0.level0 = 1;
    ws2812_encoder->ws2812_bit0.duration0 = WS2812_T0H_TICKS;
    ws2812_encoder->ws2812_bit0.level1 = 0;
    ws2812_encoder->ws2812_bit0.duration1 = WS2812_T0L_TICKS;
    
    ws2812_encoder->ws2812_bit1.level0 = 1;
    ws2812_encoder->ws2812_bit1.duration0 = WS2812_T1H_TICKS;
    ws2812_encoder->ws2812_bit1.level1 = 0;
    ws2812_encoder->ws2812_bit1.duration1 = WS2812_T1L_TICKS;
    
    rmt_bytes_encoder_config_t bytes_encoder_config = {
        .bit0 = ws2812_encoder->ws2812_bit0,
        .bit1 = ws2812_encoder->ws2812_bit1,
        .flags.msb_first = 1
    };
    ret = rmt_new_bytes_encoder(&bytes_encoder_config, &ws2812_encoder->bytes_encoder);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "create bytes encoder failed");
        goto cleanup;
    }
    
    rmt_copy_encoder_config_t copy_encoder_config = {};
    ret = rmt_new_copy_encoder(&copy_encoder_config, &ws2812_encoder->copy_encoder);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "create copy encoder failed");
        goto cleanup;
    }
    
    *ret_encoder = &ws2812_encoder->base;
    return ESP_OK;
    
cleanup:
    if (ws2812_encoder) {
        if (ws2812_encoder->bytes_encoder) {
            rmt_del_encoder(ws2812_encoder->bytes_encoder);
        }
        if (ws2812_encoder->copy_encoder) {
            rmt_del_encoder(ws2812_encoder->copy_encoder);
        }
        free(ws2812_encoder);
    }
    return ret;
}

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
    uint8_t led_buffer[NUM_RGB_LEDS * 3];  // GRB buffer
} rgb_state = {
    .brightness = 128,
    .pattern = 0,
    .led_chan = NULL,
    .led_encoder = NULL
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
        esp_rom_delay_us(1);  // Small delay for setup time
        gpio_set_level(PIN_NIXIE_CLK, 1);
        esp_rom_delay_us(1);  // Small delay for hold time
    }
    
    // Pulse strobe to latch data
    gpio_set_level(PIN_NIXIE_STROBE, 1);
    esp_rom_delay_us(1);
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
        .resolution_hz = 10000000,  // 10MHz resolution
        .trans_queue_depth = 4,
        .flags.invert_out = false,
        .flags.with_dma = false,
    };
    ESP_ERROR_CHECK(rmt_new_tx_channel(&tx_chan_config, &rgb_state.led_chan));
    
    // Create WS2812B encoder
    ESP_ERROR_CHECK(rmt_new_ws2812_encoder(&rgb_state.led_encoder));
    
    // Enable RMT channel
    ESP_ERROR_CHECK(rmt_enable(rgb_state.led_chan));
    
    // Clear all LEDs
    memset(rgb_state.led_buffer, 0, sizeof(rgb_state.led_buffer));
    rmt_transmit_config_t tx_config = {
        .loop_count = 0,
    };
    rmt_transmit(rgb_state.led_chan, rgb_state.led_encoder, 
                 rgb_state.led_buffer, sizeof(rgb_state.led_buffer), &tx_config);
    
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
    
    // Display frequency as _XXX.X_ (e.g., 101.5 as "_101.5_")
    // Layout: [OFF] [hundreds] [OFF] [tens] [ones] [decimal] [tenths] [OFF]
    uint16_t freq_int = (uint16_t)(freq_mhz * 10);
    
    display_state.digits[TUBE_HOUR_TENS] = 10;  // Blank (invalid digit turns off)
    display_state.digits[TUBE_HOUR_ONES] = (freq_int / 1000) % 10;  // Hundreds
    display_state.digits[TUBE_MIN_TENS] = (freq_int / 100) % 10;    // Tens
    display_state.digits[TUBE_MIN_ONES] = (freq_int / 10) % 10;     // Ones
    display_state.digits[TUBE_SEC_TENS] = freq_int % 10;            // Tenths
    display_state.digits[TUBE_SEC_ONES] = 10;  // Blank
    
    // Set dot 3 (bottom of second pair, HV64) as decimal point
    // First pair off, second pair bottom dot only
    display_state.dots = 0x08;  // Bit 3 = dot 3 (HV64, bottom of second pair)
    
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

esp_err_t nixie_display_set_date(uint8_t day, uint8_t month, uint16_t year) {
    if (day < 1 || day > 31 || month < 1 || month > 12 || year < 2000 || year > 2099) {
        return ESP_ERR_INVALID_ARG;
    }
    
    // Display date as DD-MM-YY
    display_state.digits[TUBE_HOUR_TENS] = day / 10;           // Day tens
    display_state.digits[TUBE_HOUR_ONES] = day % 10;           // Day ones
    display_state.digits[TUBE_MIN_TENS] = month / 10;          // Month tens
    display_state.digits[TUBE_MIN_ONES] = month % 10;          // Month ones
    display_state.digits[TUBE_SEC_TENS] = ((year % 100) / 10); // Year tens
    display_state.digits[TUBE_SEC_ONES] = (year % 10);         // Year ones
    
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
    if (rgb_state.led_chan == NULL || rgb_state.led_encoder == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    
    // Scale by brightness
    r = (r * rgb_state.brightness) / 255;
    g = (g * rgb_state.brightness) / 255;
    b = (b * rgb_state.brightness) / 255;
    
    // Set all LEDs to same color (GRB format for WS2812B)
    for (int i = 0; i < NUM_RGB_LEDS; i++) {
        rgb_state.led_buffer[i * 3 + 0] = g;  // Green
        rgb_state.led_buffer[i * 3 + 1] = r;  // Red
        rgb_state.led_buffer[i * 3 + 2] = b;  // Blue
    }
    
    // Transmit to LEDs
    rmt_transmit_config_t tx_config = {
        .loop_count = 0,
    };
    
    ESP_ERROR_CHECK(rmt_transmit(rgb_state.led_chan, rgb_state.led_encoder, 
                                 rgb_state.led_buffer, sizeof(rgb_state.led_buffer), &tx_config));
    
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