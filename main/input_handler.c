/**
 * @file input_handler.c
 * @brief User input handling implementation
 */

#include "input_handler.h"
#include "pin_config.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

static const char *TAG = "INPUT";

// Encoder state tracking
typedef struct {
    uint8_t pin_a;
    uint8_t pin_b;
    uint8_t pin_btn;
    int8_t last_encoded;
    bool enabled;
} encoder_state_t;

static encoder_state_t encoders[2] = {
    {PIN_ENC1_A, PIN_ENC1_B, PIN_ENC1_BTN, 0, true},
    {PIN_ENC2_A, PIN_ENC2_B, PIN_ENC2_BTN, 0, true}
};

// Callback and queue
static input_event_cb_t event_callback = NULL;
static QueueHandle_t input_queue = NULL;

// Task handle
static TaskHandle_t input_task_handle = NULL;

// Debounce timing
#define DEBOUNCE_MS 50
#define ENCODER_DEBOUNCE_MS 5

/**
 * @brief GPIO interrupt handler for encoders
 */
static void IRAM_ATTR encoder_isr_handler(void *arg) {
    int encoder_num = (int)arg;
    encoder_state_t *enc = &encoders[encoder_num];
    
    if (!enc->enabled) {
        return;
    }
    
    // Read current state of A and B
    int a = gpio_get_level(enc->pin_a);
    int b = gpio_get_level(enc->pin_b);
    
    // Encode the state
    int encoded = (a << 1) | b;
    int sum = (enc->last_encoded << 2) | encoded;
    
    input_event_t event = INPUT_EVENT_NONE;
    
    // Determine direction based on state transition
    // Gray code: 00 -> 01 -> 11 -> 10 -> 00 (CW)
    // Gray code: 00 -> 10 -> 11 -> 01 -> 00 (CCW)
    if (sum == 0b1101 || sum == 0b0100 || sum == 0b0010 || sum == 0b1011) {
        // Clockwise
        event = (encoder_num == 0) ? INPUT_EVENT_ENC1_CW : INPUT_EVENT_ENC2_CW;
    } else if (sum == 0b1110 || sum == 0b0111 || sum == 0b0001 || sum == 0b1000) {
        // Counter-clockwise
        event = (encoder_num == 0) ? INPUT_EVENT_ENC1_CCW : INPUT_EVENT_ENC2_CCW;
    }
    
    enc->last_encoded = encoded;
    
    if (event != INPUT_EVENT_NONE && input_queue != NULL) {
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;
        xQueueSendFromISR(input_queue, &event, &xHigherPriorityTaskWoken);
        if (xHigherPriorityTaskWoken) {
            portYIELD_FROM_ISR();
        }
    }
}

/**
 * @brief GPIO interrupt handler for encoder buttons
 */
static void IRAM_ATTR button_isr_handler(void *arg) {
    int encoder_num = (int)arg;
    encoder_state_t *enc = &encoders[encoder_num];
    
    if (!enc->enabled) {
        return;
    }
    
    // Simple button press detection (falling edge)
    if (gpio_get_level(enc->pin_btn) == 0) {
        input_event_t event = (encoder_num == 0) ? INPUT_EVENT_ENC1_PRESS : INPUT_EVENT_ENC2_PRESS;
        
        if (input_queue != NULL) {
            BaseType_t xHigherPriorityTaskWoken = pdFALSE;
            xQueueSendFromISR(input_queue, &event, &xHigherPriorityTaskWoken);
            if (xHigherPriorityTaskWoken) {
                portYIELD_FROM_ISR();
            }
        }
    }
}

/**
 * @brief GPIO interrupt handler for switch
 */
static void IRAM_ATTR switch_isr_handler(void *arg) {
    (void)arg;
    
    // Read switch position
    switch_position_t pos = input_get_switch_position();
    input_event_t event = INPUT_EVENT_NONE;
    
    switch (pos) {
        case SWITCH_POS_RADIO:
            event = INPUT_EVENT_SWITCH_RADIO;
            break;
        case SWITCH_POS_BLUETOOTH:
            event = INPUT_EVENT_SWITCH_BT;
            break;
        case SWITCH_POS_OFF:
            event = INPUT_EVENT_SWITCH_OFF;
            break;
        default:
            break;
    }
    
    if (event != INPUT_EVENT_NONE && input_queue != NULL) {
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;
        xQueueSendFromISR(input_queue, &event, &xHigherPriorityTaskWoken);
        if (xHigherPriorityTaskWoken) {
            portYIELD_FROM_ISR();
        }
    }
}

/**
 * @brief Task to process input events
 */
static void input_task(void *pvParameters) {
    input_event_t event;
    TickType_t last_event_time = 0;
    
    while (1) {
        if (xQueueReceive(input_queue, &event, portMAX_DELAY)) {
            // Simple debouncing
            TickType_t now = xTaskGetTickCount();
            TickType_t debounce_time = pdMS_TO_TICKS(ENCODER_DEBOUNCE_MS);
            
            // Button presses need longer debounce
            if (event == INPUT_EVENT_ENC1_PRESS || event == INPUT_EVENT_ENC2_PRESS ||
                event == INPUT_EVENT_SWITCH_RADIO || event == INPUT_EVENT_SWITCH_BT ||
                event == INPUT_EVENT_SWITCH_OFF) {
                debounce_time = pdMS_TO_TICKS(DEBOUNCE_MS);
            }
            
            if ((now - last_event_time) > debounce_time) {
                last_event_time = now;
                
                // Call registered callback
                if (event_callback != NULL) {
                    event_callback(event);
                }
                
                ESP_LOGD(TAG, "Input event: %d", event);
            }
        }
    }
}

esp_err_t input_handler_init(void) {
    ESP_LOGI(TAG, "Initializing input handler");
    
    // Create input queue
    input_queue = xQueueCreate(16, sizeof(input_event_t));
    if (input_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create input queue");
        return ESP_ERR_NO_MEM;
    }
    
    // Configure encoder 1 pins
    gpio_config_t enc_io_conf = {
        .pin_bit_mask = (1ULL << PIN_ENC1_A) | (1ULL << PIN_ENC1_B),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE
    };
    ESP_ERROR_CHECK(gpio_config(&enc_io_conf));
    
    // Configure encoder 2 pins
    enc_io_conf.pin_bit_mask = (1ULL << PIN_ENC2_A) | (1ULL << PIN_ENC2_B);
    ESP_ERROR_CHECK(gpio_config(&enc_io_conf));
    
    // Configure encoder button pins
    gpio_config_t btn_io_conf = {
        .pin_bit_mask = (1ULL << PIN_ENC1_BTN) | (1ULL << PIN_ENC2_BTN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE  // Trigger on button press
    };
    ESP_ERROR_CHECK(gpio_config(&btn_io_conf));
    
    // Configure 3-position switch pins
    gpio_config_t switch_io_conf = {
        .pin_bit_mask = (1ULL << PIN_SWITCH_POS1) | 
                        (1ULL << PIN_SWITCH_POS2) | 
                        (1ULL << PIN_SWITCH_POS3),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE
    };
    ESP_ERROR_CHECK(gpio_config(&switch_io_conf));
    
    // Install GPIO ISR service
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    
    // Hook ISR handlers for encoder 1
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_ENC1_A, encoder_isr_handler, (void *)0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_ENC1_B, encoder_isr_handler, (void *)0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_ENC1_BTN, button_isr_handler, (void *)0));
    
    // Hook ISR handlers for encoder 2
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_ENC2_A, encoder_isr_handler, (void *)1));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_ENC2_B, encoder_isr_handler, (void *)1));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_ENC2_BTN, button_isr_handler, (void *)1));
    
    // Hook ISR handlers for switch
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_SWITCH_POS1, switch_isr_handler, NULL));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_SWITCH_POS2, switch_isr_handler, NULL));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_SWITCH_POS3, switch_isr_handler, NULL));
    
    // Initialize encoder state
    for (int i = 0; i < 2; i++) {
        int a = gpio_get_level(encoders[i].pin_a);
        int b = gpio_get_level(encoders[i].pin_b);
        encoders[i].last_encoded = (a << 1) | b;
    }
    
    // Create input processing task
    xTaskCreate(input_task, "input", 2048, NULL, 5, &input_task_handle);
    
    ESP_LOGI(TAG, "Input handler initialized");
    return ESP_OK;
}

esp_err_t input_handler_register_callback(input_event_cb_t callback) {
    event_callback = callback;
    return ESP_OK;
}

switch_position_t input_get_switch_position(void) {
    // Read all three switch positions
    // Assuming switch grounds one pin at a time
    int pos1 = gpio_get_level(PIN_SWITCH_POS1);
    int pos2 = gpio_get_level(PIN_SWITCH_POS2);
    int pos3 = gpio_get_level(PIN_SWITCH_POS3);
    
    // Active low logic (switch connects to ground)
    if (pos1 == 0) {
        return SWITCH_POS_RADIO;
    } else if (pos2 == 0) {
        return SWITCH_POS_BLUETOOTH;
    } else if (pos3 == 0) {
        return SWITCH_POS_OFF;
    }
    
    return SWITCH_POS_UNKNOWN;
}

esp_err_t input_encoder_enable(uint8_t enc_num, bool enable) {
    if (enc_num > 1) {
        return ESP_ERR_INVALID_ARG;
    }
    
    encoders[enc_num].enabled = enable;
    ESP_LOGI(TAG, "Encoder %d %s", enc_num + 1, enable ? "enabled" : "disabled");
    
    return ESP_OK;
}