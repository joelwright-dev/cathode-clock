# Top-level CMakeLists.txt for Nixie Clock project

cmake_minimum_required(VERSION 3.16)

# Set the target to ESP32-S3
set(IDF_TARGET "esp32s3")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(nixie_clock)

# Component CMakeLists.txt (place in /main directory)
# idf_component_register(
#     SRCS 
#         "main.c"
#         "nixie_display.c"
#         "input_handler.c"
#         "rtc_ds3231.c"
#         "audio_controller.c"
#         "fm_radio.c"
#         "bluetooth_audio.c"
#         "rgb_leds.c"
#     INCLUDE_DIRS "."
#     REQUIRES 
#         driver 
#         esp_adc
#         nvs_flash
#         bt
#         led_strip
# )