/**
 * @file input_handler.h
 * @brief User input handling (encoders and switch)
 */

#ifndef INPUT_HANDLER_H
#define INPUT_HANDLER_H

#include "esp_err.h"
#include <stdbool.h>

// Input event types
typedef enum {
    INPUT_EVENT_NONE = 0,
    INPUT_EVENT_ENC1_CW,        // Encoder 1 clockwise
    INPUT_EVENT_ENC1_CCW,       // Encoder 1 counter-clockwise
    INPUT_EVENT_ENC1_PRESS,     // Encoder 1 button press
    INPUT_EVENT_ENC2_CW,        // Encoder 2 clockwise
    INPUT_EVENT_ENC2_CCW,       // Encoder 2 counter-clockwise
    INPUT_EVENT_ENC2_PRESS,     // Encoder 2 button press
    INPUT_EVENT_SWITCH_RADIO,   // Switch to radio position
    INPUT_EVENT_SWITCH_BT,      // Switch to bluetooth position
    INPUT_EVENT_SWITCH_OFF      // Switch to off position
} input_event_t;

// Switch positions
typedef enum {
    SWITCH_POS_RADIO = 0,
    SWITCH_POS_BLUETOOTH,
    SWITCH_POS_OFF,
    SWITCH_POS_UNKNOWN
} switch_position_t;

// Input event callback
typedef void (*input_event_cb_t)(input_event_t event);

/**
 * @brief Initialize input handler
 * @return ESP_OK on success
 */
esp_err_t input_handler_init(void);

/**
 * @brief Register callback for input events
 * @param callback Function to call on input events
 * @return ESP_OK on success
 */
esp_err_t input_handler_register_callback(input_event_cb_t callback);

/**
 * @brief Get current switch position
 * @return Current switch position
 */
switch_position_t input_get_switch_position(void);

/**
 * @brief Enable/disable encoder input
 * @param enc_num Encoder number (1 or 2)
 * @param enable true to enable, false to disable
 * @return ESP_OK on success
 */
esp_err_t input_encoder_enable(uint8_t enc_num, bool enable);

#endif // INPUT_HANDLER_H