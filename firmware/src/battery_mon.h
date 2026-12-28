#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

// Hardware pin for 3S1P 18650 voltage divider:
// 100k Ohm (+12V 3S pack) -> GPIO 2 (ADC1_CH1) -> 10k Ohm (GND)
// Theoretical ratio = (100 + 10) / 10 = 11.0000; calibrated against multimeter (12.40V / 12.09V) = 11.2820
#define BATT_ADC_GPIO          2
#define BATT_DEFAULT_SCALE     11.2820f

typedef struct {
    bool present;        // true when valid 3S pack voltage (5.5V..14.8V) is detected
    float voltage_v;     // Smoothed pack voltage in Volts (e.g. 11.82V)
    int adc_mv;          // Raw calibrated ADC pin voltage in mV
    uint8_t percent;     // 0..100% mapped from 3S Li-ion discharge curve
    bool low_warning;    // true when present && percent <= 15
    bool esp_temp_valid; // true when ESP32-S3 internal die temp sensor is active
    float esp_temp_c;    // ESP32-S3 internal CPU temperature in Celsius
} battery_status_t;

esp_err_t battery_mon_start(void);
void battery_mon_get_status(battery_status_t *out);
