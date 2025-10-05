/**
 * @file audio_controller.c
 * @brief Audio system controller (PCM5102A DAC, TPA2016 amp, CD4066 switching)
 */

#include "audio_controller.h"
#include "pin_config.h"
#include "driver/i2s_std.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "AUDIO";

// TPA2016 I2C registers
#define TPA2016_REG_CONTROL         0x01
#define TPA2016_REG_ATTACK_CONTROL  0x02
#define TPA2016_REG_RELEASE_CONTROL 0x03
#define TPA2016_REG_HOLD_CONTROL    0x04
#define TPA2016_REG_FIXED_GAIN      0x05
#define TPA2016_REG_AGC_CONTROL_1   0x06
#define TPA2016_REG_AGC_CONTROL_2   0x07

// TPA2016 control bits
#define TPA2016_CTRL_SPK_EN_R       0x80
#define TPA2016_CTRL_SPK_EN_L       0x40
#define TPA2016_CTRL_FAULT_R        0x20
#define TPA2016_CTRL_FAULT_L        0x10
#define TPA2016_CTRL_THERMAL        0x08
#define TPA2016_CTRL_NOISE_GATE     0x01

// I2S handle
static i2s_chan_handle_t tx_chan = NULL;

// External I2C bus handle (shared with RTC and FM radio)
extern i2c_master_bus_handle_t i2c_bus_handle;
static i2c_master_dev_handle_t tpa2016_handle = NULL;

// Current audio state
static struct {
    audio_source_t current_source;
    uint8_t volume;
    bool i2s_started;
} audio_state = {
    .current_source = AUDIO_SOURCE_OFF,
    .volume = 50,
    .i2s_started = false
};

/**
 * @brief Write to TPA2016 register
 */
static esp_err_t tpa2016_write_reg(uint8_t reg, uint8_t data) {
    if (tpa2016_handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    
    uint8_t write_buf[2] = {reg, data};
    return i2c_master_transmit(tpa2016_handle, write_buf, 2, 1000);
}

/**
 * @brief Read from TPA2016 register
 */
static esp_err_t tpa2016_read_reg(uint8_t reg, uint8_t *data) {
    if (tpa2016_handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    
    return i2c_master_transmit_receive(tpa2016_handle, &reg, 1, data, 1, 1000);
}

/**
 * @brief Initialize TPA2016 amplifier
 */
static esp_err_t tpa2016_init(void) {
    if (i2c_bus_handle == NULL) {
        ESP_LOGE(TAG, "I2C bus not initialized");
        return ESP_ERR_INVALID_STATE;
    }
    
    // Add TPA2016 device to I2C bus
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = TPA2016_ADDR,
        .scl_speed_hz = I2C_MASTER_FREQ_HZ,
    };
    
    esp_err_t ret = i2c_master_bus_add_device(i2c_bus_handle, &dev_cfg, &tpa2016_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to add TPA2016 device: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Configure TPA2016
    // Enable both speakers, disable noise gate
    ret = tpa2016_write_reg(TPA2016_REG_CONTROL, 
                           TPA2016_CTRL_SPK_EN_R | TPA2016_CTRL_SPK_EN_L);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to enable TPA2016: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Set fixed gain to 0dB initially (register value 0x00 = 0dB)
    ret = tpa2016_write_reg(TPA2016_REG_FIXED_GAIN, 0x00);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set TPA2016 gain: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Configure AGC (optional - disable for fixed gain mode)
    // AGC disabled, max compression ratio
    ret = tpa2016_write_reg(TPA2016_REG_AGC_CONTROL_1, 0x00);
    
    ESP_LOGI(TAG, "TPA2016 amplifier initialized");
    return ESP_OK;
}

esp_err_t audio_controller_init(void) {
    ESP_LOGI(TAG, "Initializing audio controller");
    
    // Configure CD4066 audio switch control pins
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << PIN_AUDIO_SEL_A) | (1ULL << PIN_AUDIO_SEL_B),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&io_conf));
    
    // Initialize to OFF state
    gpio_set_level(PIN_AUDIO_SEL_A, 0);
    gpio_set_level(PIN_AUDIO_SEL_B, 0);
    
    // Initialize I2S for PCM5102A DAC
    i2s_chan_config_t chan_cfg = {
        .id = I2S_NUM_0,
        .role = I2S_ROLE_MASTER,
        .dma_desc_num = 6,
        .dma_frame_num = 240,
        .auto_clear = true,
    };
    
    esp_err_t ret = i2s_new_channel(&chan_cfg, &tx_chan, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create I2S channel: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Configure I2S for PCM5102A (standard I2S format)
    i2s_std_config_t std_cfg = {
        .clk_cfg = {
            .sample_rate_hz = 44100,
            .clk_src = I2S_CLK_SRC_DEFAULT,
            .mclk_multiple = I2S_MCLK_MULTIPLE_256,
        },
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,  // PCM5102A uses BCK for MCLK
            .bclk = PIN_I2S_BCK,
            .ws = PIN_I2S_LRCK,
            .dout = PIN_I2S_DIN,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    
    ret = i2s_channel_init_std_mode(tx_chan, &std_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init I2S std mode: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Initialize TPA2016 amplifier
    ret = tpa2016_init();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Failed to initialize TPA2016, continuing anyway");
        // Don't fail - amp might not be present yet
    }
    
    ESP_LOGI(TAG, "Audio controller initialized");
    return ESP_OK;
}

esp_err_t audio_set_source(audio_source_t source) {
    ESP_LOGI(TAG, "Setting audio source: %d", source);
    
    audio_state.current_source = source;
    
    // Control CD4066 switches
    // SEL_A and SEL_B control which input is routed to the amplifier
    // Assuming: 
    //   00 = Off (no audio)
    //   01 = FM Radio
    //   10 = Bluetooth
    //   11 = Reserved/Off
    
    switch (source) {
        case AUDIO_SOURCE_OFF:
            // Stop I2S to tri-state ESP32 pins
            audio_stop_i2s();
            
            gpio_set_level(PIN_AUDIO_SEL_A, 0);
            gpio_set_level(PIN_AUDIO_SEL_B, 0);
            // Optionally mute amp
            if (tpa2016_handle != NULL) {
                tpa2016_write_reg(TPA2016_REG_CONTROL, 0x00);  // Disable speakers
            }
            break;
            
        case AUDIO_SOURCE_FM_RADIO:
            // Stop I2S to tri-state ESP32 pins (FM is analog, doesn't need I2S)
            audio_stop_i2s();
            
            gpio_set_level(PIN_AUDIO_SEL_A, 1);
            gpio_set_level(PIN_AUDIO_SEL_B, 0);
            // Enable amp
            if (tpa2016_handle != NULL) {
                tpa2016_write_reg(TPA2016_REG_CONTROL, 
                                TPA2016_CTRL_SPK_EN_R | TPA2016_CTRL_SPK_EN_L);
            }
            break;
            
        case AUDIO_SOURCE_BLUETOOTH:
            // CRITICAL: Stop ESP32 I2S to tri-state pins
            // This allows the BT module to drive the PCM5102A
            audio_stop_i2s();
            
            gpio_set_level(PIN_AUDIO_SEL_A, 0);
            gpio_set_level(PIN_AUDIO_SEL_B, 1);
            // Enable amp
            if (tpa2016_handle != NULL) {
                tpa2016_write_reg(TPA2016_REG_CONTROL, 
                                TPA2016_CTRL_SPK_EN_R | TPA2016_CTRL_SPK_EN_L);
            }
            break;
            
        case AUDIO_SOURCE_WIFI_STREAM:
            // Start ESP32 I2S to drive the PCM5102A
            // (BT module should not be active/driving I2S)
            audio_start_i2s();
            
            gpio_set_level(PIN_AUDIO_SEL_A, 0);
            gpio_set_level(PIN_AUDIO_SEL_B, 1);  // Same CD4066 path as BT
            // Enable amp
            if (tpa2016_handle != NULL) {
                tpa2016_write_reg(TPA2016_REG_CONTROL, 
                                TPA2016_CTRL_SPK_EN_R | TPA2016_CTRL_SPK_EN_L);
            }
            break;
            
        default:
            return ESP_ERR_INVALID_ARG;
    }
    
    return ESP_OK;
}

esp_err_t audio_set_volume(uint8_t volume) {
    if (volume > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    
    audio_state.volume = volume;
    
    if (tpa2016_handle == NULL) {
        return ESP_OK;  // No amp, but don't fail
    }
    
    // TPA2016 fixed gain: 0x00 = 0dB, each step is 0.5dB
    // Range: -28dB to +30dB (register values 0x00 to 0x3C)
    // Map volume 0-100 to gain -28dB to +12dB (safe range)
    // 0% = -28dB (mute), 100% = +12dB
    
    int8_t gain_db;
    if (volume == 0) {
        gain_db = -28;
    } else {
        gain_db = -28 + (volume * 40 / 100);  // -28dB to +12dB
    }
    
    // Convert dB to register value (each step = 0.5dB, offset by 28dB)
    uint8_t reg_val = (uint8_t)((gain_db + 28) * 2);
    
    esp_err_t ret = tpa2016_write_reg(TPA2016_REG_FIXED_GAIN, reg_val);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set volume: %s", esp_err_to_name(ret));
        return ret;
    }
    
    ESP_LOGD(TAG, "Volume set to %d%% (gain: %ddB, reg: 0x%02x)", volume, gain_db, reg_val);
    return ESP_OK;
}

esp_err_t audio_start_i2s(void) {
    if (audio_state.i2s_started) {
        return ESP_OK;  // Already started
    }
    
    ESP_LOGI(TAG, "Starting I2S");
    
    esp_err_t ret = i2s_channel_enable(tx_chan);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to enable I2S: %s", esp_err_to_name(ret));
        return ret;
    }
    
    audio_state.i2s_started = true;
    return ESP_OK;
}

esp_err_t audio_stop_i2s(void) {
    if (!audio_state.i2s_started) {
        return ESP_OK;  // Already stopped
    }
    
    ESP_LOGI(TAG, "Stopping I2S");
    
    esp_err_t ret = i2s_channel_disable(tx_chan);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to disable I2S: %s", esp_err_to_name(ret));
        return ret;
    }
    
    audio_state.i2s_started = false;
    return ESP_OK;
}

esp_err_t audio_write_i2s(const uint8_t *data, size_t size) {
    if (!audio_state.i2s_started) {
        ESP_LOGW(TAG, "I2S not started");
        return ESP_ERR_INVALID_STATE;
    }
    
    size_t bytes_written = 0;
    esp_err_t ret = i2s_channel_write(tx_chan, data, size, &bytes_written, 1000);
    
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2S write failed: %s", esp_err_to_name(ret));
        return ret;
    }
    
    if (bytes_written != size) {
        ESP_LOGW(TAG, "I2S partial write: %d/%d bytes", bytes_written, size);
    }
    
    return ESP_OK;
}