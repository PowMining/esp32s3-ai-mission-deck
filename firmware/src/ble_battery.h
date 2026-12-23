#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

esp_err_t ble_battery_start(void);
void ble_battery_set_enabled(bool enable);
void ble_battery_update(uint8_t percent, uint16_t voltage_mv, bool present);
void ble_battery_get_status(bool *connected, bool *active, char *dev_name, size_t name_len);
