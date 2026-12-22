#pragma once
#include "esp_err.h"
typedef enum { ESP_BLE_PWR_TYPE_ADV = 9 } esp_ble_power_type_t;
typedef enum { ESP_PWR_LVL_N24, ESP_PWR_LVL_P20 = 15 } esp_power_level_t;
esp_err_t esp_ble_tx_power_set(esp_ble_power_type_t, esp_power_level_t);
