/**
 * @file main.c
 * @brief Main application for ESP32-S3 Nixie Radio Clock
 */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "pin_config.h"
#include "nixie_display.h"
#include "input_handler.h"
#include "rtc_ds3231.h"
#include "audio_controller.h"
#include "fm_radio.h"
#include "bluetooth_audio.h"

static const char *TAG = "MAIN";

// Application state
typedef enum {
    STATE_CLOCK = 0,
    STATE_RADIO,
    STATE_STOPWATCH,
    STATE_SETTINGS
} app_state_t;

typedef enum {
    DISPLAY_MODE_TIME = 0,      // HH:MM:SS
    DISPLAY_MODE_DATE,          // DD-MM-YY
    DISPLAY_MODE_TEMP,          // __XX.XC (temperature in Celsius)
    DISPLAY_MODE_RADIO,         // _XXX.X_ (FM frequency)
    DISPLAY_MODE_MAX
} display_mode_t;

typedef enum {
    SETTING_NONE = 0,
    SETTING_RGB_COLOR,
    SETTING_ALARM,
    SETTING_STOPWATCH,
    SETTING_BRIGHTNESS,
    SETTING_TIME,
    SETTING_MAX
} settings_mode_t;

typedef struct {
    app_state_t state;
    settings_mode_t setting_mode;
    switch_position_t audio_source;
    display_mode_t display_mode;    // Current display mode
    uint8_t rgb_brightness;
    uint8_t rgb_pattern;
    uint8_t volume;
    float fm_frequency;
} app_context_t;

static app_context_t app_ctx = {
    .state = STATE_CLOCK,
    .setting_mode = SETTING_NONE,
    .audio_source = SWITCH_POS_OFF,
    .display_mode = DISPLAY_MODE_TIME,
    .rgb_brightness = 128,
    .rgb_pattern = 1,
    .volume = 50,
    .fm_frequency = 101.5
};

// Task handles
static TaskHandle_t display_task_handle = NULL;
static TaskHandle_t time_sync_task_handle = NULL;

/**
 * @brief Handle input events from encoders and switches
 */
static void input_event_handler(input_event_t event) {
    switch (event) {
        case INPUT_EVENT_SWITCH_RADIO:
            app_ctx.audio_source = SWITCH_POS_RADIO;
            audio_set_source(AUDIO_SOURCE_FM_RADIO);
            fm_radio_power_on();
            ESP_LOGI(TAG, "Switched to FM Radio");
            break;

        case INPUT_EVENT_SWITCH_BT:
            app_ctx.audio_source = SWITCH_POS_BLUETOOTH;
            audio_set_source(AUDIO_SOURCE_BLUETOOTH);
            fm_radio_power_off();
            ESP_LOGI(TAG, "Switched to Bluetooth");
            break;

        case INPUT_EVENT_SWITCH_OFF:
            app_ctx.audio_source = SWITCH_POS_OFF;
            audio_set_source(AUDIO_SOURCE_OFF);
            fm_radio_power_off();
            ESP_LOGI(TAG, "Audio Off");
            break;

        case INPUT_EVENT_ENC1_CW:
            if (app_ctx.setting_mode == SETTING_NONE) {
                if (app_ctx.display_mode == DISPLAY_MODE_RADIO) {
                    // Tune radio up
                    app_ctx.fm_frequency += 0.1;
                    if (app_ctx.fm_frequency > 108.0) app_ctx.fm_frequency = 88.0;
                    fm_radio_set_frequency(app_ctx.fm_frequency);
                } else {
                    // Volume up
                    if (app_ctx.volume < 100) app_ctx.volume++;
                    audio_set_volume(app_ctx.volume);
                }
            }
            break;

        case INPUT_EVENT_ENC1_CCW:
            if (app_ctx.setting_mode == SETTING_NONE) {
                if (app_ctx.display_mode == DISPLAY_MODE_RADIO) {
                    // Tune radio down
                    app_ctx.fm_frequency -= 0.1;
                    if (app_ctx.fm_frequency < 88.0) app_ctx.fm_frequency = 108.0;
                    fm_radio_set_frequency(app_ctx.fm_frequency);
                } else {
                    // Volume down
                    if (app_ctx.volume > 0) app_ctx.volume--;
                    audio_set_volume(app_ctx.volume);
                }
            }
            break;

        case INPUT_EVENT_ENC1_PRESS:
            // Cycle through display modes
            if (app_ctx.audio_source == SWITCH_POS_RADIO) {
                // In radio mode: toggle between TIME and RADIO
                if (app_ctx.display_mode == DISPLAY_MODE_RADIO) {
                    app_ctx.display_mode = DISPLAY_MODE_TIME;
                } else {
                    app_ctx.display_mode = DISPLAY_MODE_RADIO;
                }
            } else {
                // In clock mode: cycle through TIME -> DATE -> TEMP -> TIME
                app_ctx.display_mode = (app_ctx.display_mode + 1) % DISPLAY_MODE_RADIO;
                if (app_ctx.display_mode >= DISPLAY_MODE_RADIO) {
                    app_ctx.display_mode = DISPLAY_MODE_TIME;
                }
            }
            ESP_LOGI(TAG, "Display mode: %d", app_ctx.display_mode);
            break;

        case INPUT_EVENT_ENC2_PRESS:
            // Cycle through settings
            app_ctx.setting_mode = (app_ctx.setting_mode + 1) % SETTING_MAX;
            ESP_LOGI(TAG, "Settings mode: %d", app_ctx.setting_mode);
            
            // Show setting number on leftmost digit
            uint8_t digits[6] = {app_ctx.setting_mode, 0, 0, 0, 0, 0};
            if (app_ctx.setting_mode == SETTING_NONE) {
                // Back to normal mode - will be updated by time sync task
            } else {
                nixie_display_set_digits(digits);
            }
            break;

        case INPUT_EVENT_ENC2_CW:
        case INPUT_EVENT_ENC2_CCW:
            // Adjust current setting
            switch (app_ctx.setting_mode) {
                case SETTING_BRIGHTNESS:
                    if (event == INPUT_EVENT_ENC2_CW) {
                        if (app_ctx.rgb_brightness < 255) app_ctx.rgb_brightness += 5;
                    } else {
                        if (app_ctx.rgb_brightness > 0) app_ctx.rgb_brightness -= 5;
                    }
                    nixie_display_set_rgb_brightness(app_ctx.rgb_brightness);
                    break;
                
                case SETTING_RGB_COLOR:
                    // Cycle through RGB patterns
                    if (event == INPUT_EVENT_ENC2_CW) {
                        app_ctx.rgb_pattern = (app_ctx.rgb_pattern + 1) % 4;
                    } else {
                        app_ctx.rgb_pattern = (app_ctx.rgb_pattern > 0) ? app_ctx.rgb_pattern - 1 : 3;
                    }
                    nixie_display_set_rgb_pattern(app_ctx.rgb_pattern);
                    break;
                
                // Add other settings handlers here
                default:
                    break;
            }
            break;

        default:
            break;
    }
}

/**
 * @brief Task to update display from RTC
 */
static void display_update_task(void *pvParameters) {
    rtc_time_t time;
    float temperature;
    
    while (1) {
        if (app_ctx.setting_mode == SETTING_NONE) {
            switch (app_ctx.display_mode) {
                case DISPLAY_MODE_TIME:
                    // Show time HH:MM:SS
                    if (ds3231_get_time(&time) == ESP_OK) {
                        nixie_display_set_time(time.hour, time.minute, time.second);
                        
                        // Blink separator dots every second
                        uint8_t dot_mask = (time.second % 2) ? 0x0F : 0x00;
                        nixie_display_set_dots(dot_mask);
                    }
                    break;
                
                case DISPLAY_MODE_DATE:
                    // Show date DD-MM-YY
                    if (ds3231_get_time(&time) == ESP_OK) {
                        nixie_display_set_date(time.date, time.month, time.year);
                        
                        // Show dashes with dots (top dots)
                        nixie_display_set_dots(0x05);  // Bits 0 and 2 (top dots)
                    }
                    break;
                
                case DISPLAY_MODE_TEMP:
                    // Show temperature __XX.XC
                    if (ds3231_get_temperature(&temperature) == ESP_OK) {
                        // Convert to format: __XX.X_
                        int16_t temp_int = (int16_t)(temperature * 10);
                        bool is_negative = (temp_int < 0);
                        if (is_negative) temp_int = -temp_int;
                        
                        uint8_t digits[6];
                        digits[0] = 10;  // Blank
                        
                        // Show negative sign if needed
                        if (is_negative) {
                            digits[1] = 11;  // Could use a special segment for minus
                        } else {
                            digits[1] = 10;  // Blank
                        }
                        
                        // Temperature digits
                        digits[2] = (temp_int / 100) % 10;    // Tens
                        digits[3] = (temp_int / 10) % 10;     // Ones
                        digits[4] = temp_int % 10;            // Tenths
                        digits[5] = 10;  // Blank (could show 'C' if you have symbol)
                        
                        nixie_display_set_digits(digits);
                        
                        // Decimal point between digits 3 and 4
                        nixie_display_set_dots(0x08);  // Bit 3 (bottom of second pair)
                    }
                    break;
                
                case DISPLAY_MODE_RADIO:
                    // Show radio frequency _XXX.X_
                    nixie_display_set_frequency(app_ctx.fm_frequency);
                    break;
                
                default:
                    break;
            }
        }
        
        vTaskDelay(pdMS_TO_TICKS(500));  // Update twice per second
    }
}

/**
 * @brief Task for periodic RTC synchronization
 */
static void time_sync_task(void *pvParameters) {
    while (1) {
        // Sync with RTC every minute
        vTaskDelay(pdMS_TO_TICKS(60000));
        
        rtc_time_t time;
        if (ds3231_get_time(&time) == ESP_OK) {
            ESP_LOGI(TAG, "Time: %02d:%02d:%02d", time.hour, time.minute, time.second);
        }
    }
}

/**
 * @brief Initialize all hardware components
 */
static esp_err_t hardware_init(void) {
    esp_err_t ret;
    
    // Initialize NVS for storing settings
    ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    
    // Initialize nixie display
    ESP_LOGI(TAG, "Initializing nixie display...");
    ESP_ERROR_CHECK(nixie_display_init());
    
    // Show startup pattern
    nixie_display_show_pattern(0);
    vTaskDelay(pdMS_TO_TICKS(1000));
    
    // Initialize RTC
    ESP_LOGI(TAG, "Initializing RTC...");
    ESP_ERROR_CHECK(ds3231_init());
    
    // Initialize input handler
    ESP_LOGI(TAG, "Initializing input handler...");
    ESP_ERROR_CHECK(input_handler_init());
    ESP_ERROR_CHECK(input_handler_register_callback(input_event_handler));
    
    // Initialize audio controller
    ESP_LOGI(TAG, "Initializing audio controller...");
    ESP_ERROR_CHECK(audio_controller_init());
    
    // Initialize FM radio
    ESP_LOGI(TAG, "Initializing FM radio...");
    ESP_ERROR_CHECK(fm_radio_init());
    
    // Initialize Bluetooth audio
    ESP_LOGI(TAG, "Initializing Bluetooth...");
    ESP_ERROR_CHECK(bluetooth_audio_init("Nixie Clock"));
    
    // Initialize RGB LEDs
    ESP_LOGI(TAG, "Initializing RGB LEDs...");
    ESP_ERROR_CHECK(nixie_display_set_rgb_pattern(1));
    ESP_ERROR_CHECK(nixie_display_set_rgb_brightness(128));
    
    return ESP_OK;
}

void app_main(void) {
    ESP_LOGI(TAG, "Nixie Radio Clock Starting...");
    ESP_LOGI(TAG, "ESP32-S3 WROOM-1-N8R8");
    
    // Initialize hardware
    ESP_ERROR_CHECK(hardware_init());
    
    // Get initial switch position
    app_ctx.audio_source = input_get_switch_position();
    ESP_LOGI(TAG, "Initial audio source: %d", app_ctx.audio_source);
    
    // Create tasks
    xTaskCreate(display_update_task, "display", 4096, NULL, 5, &display_task_handle);
    xTaskCreate(time_sync_task, "time_sync", 2048, NULL, 3, &time_sync_task_handle);
    
    ESP_LOGI(TAG, "System initialized successfully");
    
    // Main loop (can be used for other periodic tasks)
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}