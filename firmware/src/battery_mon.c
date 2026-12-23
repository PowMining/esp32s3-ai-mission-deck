#include "battery_mon.h"

#include <math.h>
#include <string.h>

#include "ble_battery.h"
#include "deck_config.h"
#include "driver/temperature_sensor.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "batt_mon";

// GPIO 2 on ESP32-S3 is ADC_UNIT_1, ADC_CHANNEL_1
// With 100k/10k divider, 12.6V -> 1.145V, so 6dB attenuation (~1.75V FS) gives higher precision!
#define BATT_ADC_UNIT    ADC_UNIT_1
#define BATT_ADC_CHAN    ADC_CHANNEL_1
#define BATT_ADC_ATTEN   ADC_ATTEN_DB_6
#define BATT_SAMPLES     16

static SemaphoreHandle_t s_lock = NULL;
static battery_status_t s_stat = {0};
static adc_oneshot_unit_handle_t s_adc = NULL;
static adc_cali_handle_t s_cali = NULL;
static bool s_cali_ok = false;
static temperature_sensor_handle_t s_tsens = NULL;

// Piece-wise 3S1P 18650 under-load discharge curve (9.00V = 0% .. 12.60V = 100%)
static uint8_t voltage_to_pct_3s(float v)
{
    static const struct {
        float v;
        uint8_t pct;
    } LUT[] = {
        {12.60f, 100},
        {12.30f,  92},
        {12.00f,  84},
        {11.70f,  72},
        {11.40f,  58},
        {11.10f,  44},
        {10.80f,  30},
        {10.50f,  20},
        {10.20f,  13},
        { 9.90f,   8},
        { 9.50f,   4},
        { 9.00f,   0},
    };
    const int n = (int)(sizeof(LUT) / sizeof(LUT[0]));
    if (v >= LUT[0].v) return 100;
    if (v <= LUT[n - 1].v) return 0;
    for (int i = 0; i < n - 1; i++) {
        if (v >= LUT[i + 1].v) {
            float frac = (v - LUT[i + 1].v) / (LUT[i].v - LUT[i + 1].v);
            float p = (float)LUT[i + 1].pct + frac * (float)(LUT[i].pct - LUT[i + 1].pct);
            int ip = (int)(p + 0.5f);
            if (ip < 0) ip = 0;
            if (ip > 100) ip = 100;
            return (uint8_t)ip;
        }
    }
    return 0;
}

static int read_adc_mv_avg(void)
{
    if (!s_adc) return 0;
    int32_t sum = 0;
    int valid = 0;
    for (int i = 0; i < BATT_SAMPLES; i++) {
        int raw = 0;
        if (adc_oneshot_read(s_adc, BATT_ADC_CHAN, &raw) == ESP_OK) {
            int mv = 0;
            if (s_cali_ok && adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK) {
                sum += mv;
            } else {
                // Fallback linear approximation for 6dB attenuation (~1750mV full scale)
                sum += (raw * 1750) / 4095;
            }
            valid++;
        }
    }
    return valid > 0 ? (int)(sum / valid) : 0;
}

static void battery_mon_task(void *arg)
{
    (void)arg;
    float ema_v = 0.0f;
    bool ema_init = false;
    uint8_t last_ble_pct = 255;
    int tick = 0;

    for (;;) {
        deck_config_t cfg;
        deck_config_get(&cfg);
        float scale = (cfg.batt_scale >= 1.0f && cfg.batt_scale <= 25.0f) ? cfg.batt_scale : BATT_DEFAULT_SCALE;

        int mv = read_adc_mv_avg();
        float raw_v = ((float)mv / 1000.0f) * scale;

        // Valid 3S pack range: 5.5V .. 14.8V (below 5.5V means voltage divider not soldered yet)
        bool present = (raw_v >= 5.5f && raw_v <= 14.8f);
        float smooth_v = 0.0f;
        uint8_t pct = 0;

        if (present) {
            if (!ema_init || fabsf(raw_v - ema_v) > 1.2f) {
                ema_v = raw_v;
                ema_init = true;
            } else {
                ema_v = 0.25f * raw_v + 0.75f * ema_v;
            }
            smooth_v = ema_v;
            pct = voltage_to_pct_3s(smooth_v);
        } else {
            ema_init = false;
            smooth_v = 0.0f;
            pct = 0;
        }

        float esp_t = 0.0f;
        bool esp_t_ok = false;
        if (s_tsens && temperature_sensor_get_celsius(s_tsens, &esp_t) == ESP_OK) {
            esp_t = roundf(esp_t * 2.0f) / 2.0f; // 0.5C steps
            esp_t_ok = true;
        }

        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_stat.present = present;
        s_stat.adc_mv = mv;
        s_stat.voltage_v = smooth_v;
        s_stat.percent = pct;
        s_stat.low_warning = present && (pct <= 15);
        s_stat.esp_temp_valid = esp_t_ok;
        s_stat.esp_temp_c = esp_t;
        xSemaphoreGive(s_lock);

        if (pct != last_ble_pct || (tick % 5 == 0)) {
            last_ble_pct = pct;
            ble_battery_update(pct, (uint16_t)(smooth_v * 1000.0f + 0.5f), present);
        }

        if (tick % 30 == 0) {
            ESP_LOGI(TAG, "3S Batt: present=%d adc=%dmV pack=%.2fV (%u%%, scale=%.4f)",
                     present ? 1 : 0, mv, smooth_v, (unsigned)pct, scale);
        }
        tick++;
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

esp_err_t battery_mon_start(void)
{
    s_lock = xSemaphoreCreateMutex();

    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = BATT_ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &s_adc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc_oneshot_new_unit failed: %s", esp_err_to_name(err));
        return err;
    }

    adc_oneshot_chan_cfg_t ch_cfg = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten = BATT_ADC_ATTEN,
    };
    err = adc_oneshot_config_channel(s_adc, BATT_ADC_CHAN, &ch_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc_oneshot_config_channel failed: %s", esp_err_to_name(err));
        return err;
    }

#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cal_cfg = {
        .unit_id = BATT_ADC_UNIT,
        .chan = BATT_ADC_CHAN,
        .atten = BATT_ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_cali_create_scheme_curve_fitting(&cal_cfg, &s_cali) == ESP_OK) {
        s_cali_ok = true;
    }
#endif

    temperature_sensor_config_t tcfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(10, 80);
    if (temperature_sensor_install(&tcfg, &s_tsens) == ESP_OK) {
        if (temperature_sensor_enable(s_tsens) != ESP_OK) {
            temperature_sensor_uninstall(s_tsens);
            s_tsens = NULL;
        }
    }

    xTaskCreatePinnedToCore(battery_mon_task, "batt_mon", 3072, NULL, 3, NULL, 0);
    ESP_LOGI(TAG, "3S1P 18650 Battery + ESP32 Temp Monitor started on GPIO %d (ADC1_CH1, cali=%d, tsens=%d)",
             BATT_ADC_GPIO, s_cali_ok ? 1 : 0, s_tsens ? 1 : 0);
    return ESP_OK;
}

void battery_mon_get_status(battery_status_t *out)
{
    if (!out) return;
    if (!s_lock) {
        memset(out, 0, sizeof(*out));
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(out, &s_stat, sizeof(*out));
    xSemaphoreGive(s_lock);
}
