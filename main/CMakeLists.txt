idf_component_register(SRCS "nixie_display.c" "bluetooth_audio.c" "fm_radio.c" "rtc_ds3231.c" "audio_controller.c" "input_handler.c" "main.c"
                    INCLUDE_DIRS "."
                    REQUIRES bt)