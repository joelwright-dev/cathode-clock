#include "rtc_ds3231.h"
#include "esp_log.h"

static const char *TAG = "DS3231";

esp_err_t ds3231_init(void) {  // Changed
    ESP_LOGI(TAG, "ds3231_init stub");
    return ESP_OK;
}

esp_err_t ds3231_get_time(rtc_time_t *time) {  // Changed
    time->hour = 12;
    time->minute = 34;
    time->second = 56;
    return ESP_OK;
}

esp_err_t ds3231_set_time(const rtc_time_t *time) {  // Changed
    return ESP_OK;
}

esp_err_t ds3231_get_temperature(float *temp_c) {  // Changed
    *temp_c = 25.0;
    return ESP_OK;
}