/**
 * @file pin_config.h
 * @brief GPIO pin definitions for ESP32-S3 Nixie Clock
 */

#ifndef PIN_CONFIG_H
#define PIN_CONFIG_H

// HV5222 Nixie Driver Control
#define PIN_NIXIE_CLK       12  // Clock for shift registers
#define PIN_NIXIE_DATA      10  // Serial data input (DT)
#define PIN_NIXIE_STROBE    13  // Latch/strobe (STR)
#define PIN_NIXIE_OE        11  // Output enable (active low)
#define PIN_NIXIE_ENABLE    48  // Power enable for nixie tubes (active low)

// I2C Bus (RTC, Amplifier, Radio)
#define PIN_I2C_SDA         8
#define PIN_I2C_SCL         9
#define I2C_MASTER_FREQ_HZ  100000

// I2S Audio (PCM5102A DAC)
#define PIN_I2S_BCK         7   // Bit clock
#define PIN_I2S_DIN         6   // Data in
#define PIN_I2S_LRCK        15  // Word select (L/R clock)

// Rotary Encoder 1 (Main control)
#define PIN_ENC1_A          38
#define PIN_ENC1_B          39
#define PIN_ENC1_BTN        37

// Rotary Encoder 2 (Settings)
#define PIN_ENC2_A          35
#define PIN_ENC2_B          36
#define PIN_ENC2_BTN        40

// 3-Position Switch (Audio source)
#define PIN_SWITCH_POS1     45  // Radio
#define PIN_SWITCH_POS2     41  // Bluetooth
#define PIN_SWITCH_POS3     42  // Off

// Audio Source Control (CD4066 analog switches)
#define PIN_AUDIO_SEL_A     46  // Control for radio vs BT
#define PIN_AUDIO_SEL_B     47  // Control for radio vs BT

// WS2812B RGB LED
#define PIN_RGB_LED         21
#define NUM_RGB_LEDS        6

// RTC Signals
#define PIN_RTC_INT         4   // Interrupt/Square wave
#define PIN_RTC_32K         5   // 32kHz output

// I2C Device Addresses
#define DS3231_ADDR         0x68  // RTC
#define TPA2016_ADDR        0x58  // Audio amplifier
#define TEA5767_ADDR        0x60  // FM radio

#endif // PIN_CONFIG_H