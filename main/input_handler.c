#include "input_handler.h"
#include "esp_log.h"

static const char *TAG = "INPUT";

esp_err_t input_handler_init(void) {
    ESP_LOGI(TAG, "input_handler_init stub");
    return ESP_OK;
}

esp_err_t input_handler_register_callback(input_event_cb_t callback) {
    return ESP_OK;
}

switch_position_t input_get_switch_position(void) {
    return SWITCH_POS_OFF;
}

esp_err_t input_encoder_enable(uint8_t enc_num, bool enable) {
    return ESP_OK;
}