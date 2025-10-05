#include "bluetooth_audio.h"
#include "esp_log.h"

static const char *TAG = "BT";

esp_err_t bluetooth_audio_init(const char *device_name) {
    ESP_LOGI(TAG, "bluetooth_audio_init stub: %s", device_name);
    return ESP_OK;
}

bool bluetooth_is_connected(void) {
    return false;
}

esp_err_t bluetooth_start_discovery(void) {
    return ESP_OK;
}

esp_err_t bluetooth_stop_discovery(void) {
    return ESP_OK;
}