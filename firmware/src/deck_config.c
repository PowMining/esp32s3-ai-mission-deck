#include "deck_config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

static const char *TAG = "deck_cfg";
#define NVS_NS "zdeck_cfg"

// Measured 5-point affine calibration for Mimo 720-S (e2i 1ac7:0001, 180-deg rotated, +-1-2px)
static const float MIMO_DEFAULT_CAL[6] = {
    -1.042016f, -0.001464f, 1.023403f,
    -0.008374f, -1.038281f, 1.022043f
};

static SemaphoreHandle_t s_lock;
static deck_config_t s_cfg;

static void set_defaults(deck_config_t *c)
{
    memset(c, 0, sizeof(*c));
    c->cloud_mode = false;
    snprintf(c->lan_url, sizeof(c->lan_url), "%s", "");
    snprintf(c->relay_url, sizeof(c->relay_url), "%s", "");
    snprintf(c->device_id, sizeof(c->device_id), "%s", "zorin-main");
    snprintf(c->api_token, sizeof(c->api_token), "%s", "");
    snprintf(c->server_label, sizeof(c->server_label), "%s", "Zorin Server");
    c->poll_ms = 2000;
    c->demo_fallback = true;
    c->brightness_pct = 100;
    c->ui_font = 0; // Default: Montserrat Anti-Aliased
    c->touch_flip_x = false;
    c->touch_flip_y = false;
    c->touch_swap_xy = false;
    memcpy(c->touch_cal, MIMO_DEFAULT_CAL, sizeof(c->touch_cal));
    c->batt_scale = 11.2820f; // Calibrated 100k + 10k divider on GPIO 2 (12.40V / 12.09V * 11.0)
    c->ble_enabled = false;   // Default OFF: 100% display priority, 1-tap toggle in Settings
    c->sleep_min = 10;        // Default 10 min auto-sleep to save 3S battery
    c->term_mode = 0;         // 0=Flasher Box TCP:2323, 1=Zorin PTY Shell
    snprintf(c->flasher_ip, sizeof(c->flasher_ip), "%s", "");
    snprintf(c->web_pass, sizeof(c->web_pass), "%s", "admin123");
}

static void trim_trailing_slash(char *s)
{
    size_t len = strlen(s);
    while (len > 0 && s[len - 1] == '/') {
        s[--len] = '\0';
    }
}

void deck_config_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    set_defaults(&s_cfg);

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t u8 = 0;
        if (nvs_get_u8(h, "cloud_mode", &u8) == ESP_OK) s_cfg.cloud_mode = (u8 != 0);
        if (nvs_get_u8(h, "demo_fb", &u8) == ESP_OK) s_cfg.demo_fallback = (u8 != 0);
        if (nvs_get_u8(h, "bright", &u8) == ESP_OK && u8 >= 10 && u8 <= 100) s_cfg.brightness_pct = u8;
        if (nvs_get_u8(h, "ui_font", &u8) == ESP_OK && u8 <= 3) s_cfg.ui_font = u8;
        if (nvs_get_u8(h, "t_flip_x", &u8) == ESP_OK) s_cfg.touch_flip_x = (u8 != 0);
        if (nvs_get_u8(h, "t_flip_y", &u8) == ESP_OK) s_cfg.touch_flip_y = (u8 != 0);
        if (nvs_get_u8(h, "t_swap_xy", &u8) == ESP_OK) s_cfg.touch_swap_xy = (u8 != 0);
        if (nvs_get_u8(h, "ble_en", &u8) == ESP_OK) s_cfg.ble_enabled = (u8 != 0);
        if (nvs_get_u8(h, "term_mode", &u8) == ESP_OK && u8 <= 1) s_cfg.term_mode = u8;
        if (nvs_get_u8(h, "sleep_m", &u8) == ESP_OK &&
            (u8 == 0 || u8 == 5 || u8 == 10 || u8 == 30)) {
            s_cfg.sleep_min = u8;
        }

        uint32_t u32 = 2000;
        if (nvs_get_u32(h, "poll_ms", &u32) == ESP_OK && u32 >= 800 && u32 <= 30000) {
            s_cfg.poll_ms = u32;
        }

        size_t cal_sz = sizeof(s_cfg.touch_cal);
        if (nvs_get_blob(h, "t_cal6", s_cfg.touch_cal, &cal_sz) != ESP_OK ||
            cal_sz != sizeof(s_cfg.touch_cal)) {
            memcpy(s_cfg.touch_cal, MIMO_DEFAULT_CAL, sizeof(s_cfg.touch_cal));
        }

        size_t bs_sz = sizeof(s_cfg.batt_scale);
        if (nvs_get_blob(h, "batt_sc2", &s_cfg.batt_scale, &bs_sz) != ESP_OK ||
            bs_sz != sizeof(s_cfg.batt_scale) ||
            s_cfg.batt_scale < 1.0f || s_cfg.batt_scale > 25.0f ||
            (s_cfg.batt_scale >= 10.99f && s_cfg.batt_scale <= 11.01f)) {
            s_cfg.batt_scale = 11.2820f;
        }

        size_t l = sizeof(s_cfg.lan_url);
        nvs_get_str(h, "lan_url", s_cfg.lan_url, &l);
        trim_trailing_slash(s_cfg.lan_url);

        l = sizeof(s_cfg.relay_url);
        nvs_get_str(h, "relay_url", s_cfg.relay_url, &l);
        trim_trailing_slash(s_cfg.relay_url);

        l = sizeof(s_cfg.device_id);
        nvs_get_str(h, "device_id", s_cfg.device_id, &l);
        if (!s_cfg.device_id[0]) snprintf(s_cfg.device_id, sizeof(s_cfg.device_id), "zorin-main");

        l = sizeof(s_cfg.api_token);
        nvs_get_str(h, "api_token", s_cfg.api_token, &l);

        l = sizeof(s_cfg.server_label);
        nvs_get_str(h, "srv_label", s_cfg.server_label, &l);
        if (!s_cfg.server_label[0]) snprintf(s_cfg.server_label, sizeof(s_cfg.server_label), "Zorin Server");

        l = sizeof(s_cfg.flasher_ip);
        nvs_get_str(h, "flash_ip", s_cfg.flasher_ip, &l);

        l = sizeof(s_cfg.web_pass);
        if (nvs_get_str(h, "web_pass", s_cfg.web_pass, &l) != ESP_OK || !s_cfg.web_pass[0]) {
            snprintf(s_cfg.web_pass, sizeof(s_cfg.web_pass), "%s", "admin123");
        }

        nvs_close(h);
    }

    ESP_LOGI(TAG, "Loaded config: mode=%s device_id=%s bright=%u%% poll=%lums demo=%d",
             s_cfg.cloud_mode ? "CLOUD" : "LAN",
             s_cfg.device_id,
             (unsigned)s_cfg.brightness_pct,
             (unsigned long)s_cfg.poll_ms,
             s_cfg.demo_fallback ? 1 : 0);
}

void deck_config_get(deck_config_t *out)
{
    if (!out) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(out, &s_cfg, sizeof(*out));
    xSemaphoreGive(s_lock);
}

esp_err_t deck_config_save(const deck_config_t *cfg)
{
    if (!cfg) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(&s_cfg, cfg, sizeof(s_cfg));
    trim_trailing_slash(s_cfg.lan_url);
    trim_trailing_slash(s_cfg.relay_url);
    if (!s_cfg.device_id[0]) snprintf(s_cfg.device_id, sizeof(s_cfg.device_id), "zorin-main");
    if (!s_cfg.server_label[0]) snprintf(s_cfg.server_label, sizeof(s_cfg.server_label), "Zorin Server");
    if (s_cfg.poll_ms < 800) s_cfg.poll_ms = 800;
    if (s_cfg.poll_ms > 30000) s_cfg.poll_ms = 30000;
    if (s_cfg.brightness_pct < 10) s_cfg.brightness_pct = 10;
    if (s_cfg.brightness_pct > 100) s_cfg.brightness_pct = 100;
    if (s_cfg.ui_font > 3) s_cfg.ui_font = 0;
    if (s_cfg.term_mode > 1) s_cfg.term_mode = 0;
    if (!s_cfg.web_pass[0]) snprintf(s_cfg.web_pass, sizeof(s_cfg.web_pass), "%s", "admin123");
    if (s_cfg.batt_scale < 1.0f || s_cfg.batt_scale > 25.0f) s_cfg.batt_scale = 11.2820f;
    if (s_cfg.sleep_min != 0 && s_cfg.sleep_min != 5 && s_cfg.sleep_min != 10 && s_cfg.sleep_min != 30) {
        s_cfg.sleep_min = 10;
    }

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        nvs_set_u8(h, "cloud_mode", s_cfg.cloud_mode ? 1 : 0);
        nvs_set_u8(h, "demo_fb", s_cfg.demo_fallback ? 1 : 0);
        nvs_set_u8(h, "bright", s_cfg.brightness_pct);
        nvs_set_u8(h, "ui_font", s_cfg.ui_font);
        nvs_set_u8(h, "t_flip_x", s_cfg.touch_flip_x ? 1 : 0);
        nvs_set_u8(h, "t_flip_y", s_cfg.touch_flip_y ? 1 : 0);
        nvs_set_u8(h, "t_swap_xy", s_cfg.touch_swap_xy ? 1 : 0);
        nvs_set_u8(h, "ble_en", s_cfg.ble_enabled ? 1 : 0);
        nvs_set_u8(h, "term_mode", s_cfg.term_mode);
        nvs_set_u8(h, "sleep_m", s_cfg.sleep_min);
        nvs_set_u32(h, "poll_ms", s_cfg.poll_ms);
        nvs_set_blob(h, "t_cal6", s_cfg.touch_cal, sizeof(s_cfg.touch_cal));
        nvs_set_blob(h, "batt_sc2", &s_cfg.batt_scale, sizeof(s_cfg.batt_scale));
        nvs_set_str(h, "lan_url", s_cfg.lan_url);
        nvs_set_str(h, "relay_url", s_cfg.relay_url);
        nvs_set_str(h, "device_id", s_cfg.device_id);
        nvs_set_str(h, "api_token", s_cfg.api_token);
        nvs_set_str(h, "srv_label", s_cfg.server_label);
        nvs_set_str(h, "flash_ip", s_cfg.flasher_ip);
        nvs_set_str(h, "web_pass", s_cfg.web_pass);
        err = nvs_commit(h);
        nvs_close(h);
    }
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t deck_config_reset(void)
{
    deck_config_t def;
    set_defaults(&def);
    return deck_config_save(&def);
}

int deck_config_to_json(char *buf, size_t max_len, bool mask_token)
{
    deck_config_t c;
    deck_config_get(&c);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "cloud_mode", c.cloud_mode);
    cJSON_AddStringToObject(root, "lan_url", c.lan_url);
    cJSON_AddStringToObject(root, "relay_url", c.relay_url);
    cJSON_AddStringToObject(root, "device_id", c.device_id);
    cJSON_AddStringToObject(root, "server_label", c.server_label);
    cJSON_AddNumberToObject(root, "poll_ms", c.poll_ms);
    cJSON_AddBoolToObject(root, "demo_fallback", c.demo_fallback);
    cJSON_AddNumberToObject(root, "brightness_pct", c.brightness_pct);
    cJSON_AddNumberToObject(root, "ui_font", c.ui_font);
    cJSON_AddBoolToObject(root, "touch_flip_x", c.touch_flip_x);
    cJSON_AddBoolToObject(root, "touch_flip_y", c.touch_flip_y);
    cJSON_AddBoolToObject(root, "touch_swap_xy", c.touch_swap_xy);
    cJSON *cal = cJSON_AddArrayToObject(root, "touch_cal");
    for (int i = 0; i < 6; i++) {
        cJSON_AddItemToArray(cal, cJSON_CreateNumber(c.touch_cal[i]));
    }
    cJSON_AddNumberToObject(root, "batt_scale", c.batt_scale);
    cJSON_AddBoolToObject(root, "ble_enabled", c.ble_enabled);
    cJSON_AddNumberToObject(root, "term_mode", c.term_mode);
    cJSON_AddStringToObject(root, "flasher_ip", c.flasher_ip);
    cJSON_AddBoolToObject(root, "has_web_pass", c.web_pass[0] != '\0');
    cJSON_AddNumberToObject(root, "sleep_min", c.sleep_min);
    cJSON_AddBoolToObject(root, "has_token", c.api_token[0] != '\0');
    if (!mask_token) {
        cJSON_AddStringToObject(root, "api_token", c.api_token);
    }
    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!s) return -1;
    int len = snprintf(buf, max_len, "%s", s);
    free(s);
    return len;
}
