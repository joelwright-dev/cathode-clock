#include "fm_radio.h"
#include "esp_log.h"

static const char *TAG = "FM";

esp_err_t fm_radio_init(void) {
    ESP_LOGI(TAG, "fm_radio_init stub");
    return ESP_OK;
}

esp_err_t fm_radio_power_on(void) {
    return ESP_OK;
}

esp_err_t fm_radio_power_off(void) {
    return ESP_OK;
}

esp_err_t fm_radio_set_frequency(float freq_mhz) {
    return ESP_OK;
}

esp_err_t fm_radio_get_frequency(float *freq_mhz) {
    *freq_mhz = 101.5;
    return ESP_OK;
}

esp_err_t fm_radio_seek(bool search_up) {
    return ESP_OK;
}

esp_err_t fm_radio_get_signal_strength(uint8_t *strength) {
    *strength = 10;
    return ESP_OK;
}

esp_err_t fm_radio_set_mute(bool mute) {
    return ESP_OK;
}