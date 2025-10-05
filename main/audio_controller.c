#include "audio_controller.h"
#include "esp_log.h"

static const char *TAG = "AUDIO";

esp_err_t audio_controller_init(void) {
    ESP_LOGI(TAG, "audio_controller_init stub");
    return ESP_OK;
}

esp_err_t audio_set_source(audio_source_t source) {
    return ESP_OK;
}

esp_err_t audio_set_volume(uint8_t volume) {
    return ESP_OK;
}

esp_err_t audio_start_i2s(void) {
    return ESP_OK;
}

esp_err_t audio_stop_i2s(void) {
    return ESP_OK;
}

esp_err_t audio_write_i2s(const uint8_t *data, size_t size) {
    return ESP_OK;
}