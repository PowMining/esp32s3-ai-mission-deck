#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define DECK_FW_VERSION "v3.9.0"

typedef struct {
    bool cloud_mode;          // true = Cloudflare Relay HTTPS, false = Local LAN Direct
    char lan_url[96];         // e.g. 192.168.1.100 or http://192.168.1.100:8787
    char relay_url[128];      // e.g. https://zorin-mission-deck-relay.xxx.workers.dev
    char device_id[48];       // Server/room identifier (switch servers without reflashing)
    char api_token[96];       // Bearer token for Cloudflare Relay
    char server_label[32];    // Display label fallback
    uint32_t poll_ms;         // Cloud polling interval (800..30000 ms)
    bool demo_fallback;       // Show Apple Preview UI when no server is connected
    uint8_t brightness_pct;   // Software RGB565 brightness 10..100%
    uint8_t ui_font;          // 0=Montserrat, 1=Inter, 2=JetBrains Mono, 3=Classic Pixel
    bool touch_flip_x;        // Optional extra X flip
    bool touch_flip_y;        // Optional extra Y flip
    bool touch_swap_xy;       // Optional X/Y axis swap
    float touch_cal[6];       // 2D affine calibration matrix [a, b, c, d, e, f]
    float batt_scale;         // 3S1P divider ratio (100k+10k)/10k = 11.0000 default
    bool ble_enabled;         // User toggle for BLE Battery Service (default false for max display speed)
    uint8_t sleep_min;        // Auto-sleep timeout in minutes: 0=Never, 5, 10, 30
    uint8_t term_mode;        // 0=Flasher Box TCP:2323, 1=Zorin PTY WebSocket
    char flasher_ip[32];      // IP of ESP32-S3 Wi-Fi Flasher Box (empty until user sets)
    char web_pass[32];        // Web dashboard password (default "admin123")
} deck_config_t;

void deck_config_init(void);
void deck_config_get(deck_config_t *out);
esp_err_t deck_config_save(const deck_config_t *cfg);
esp_err_t deck_config_reset(void);
int deck_config_to_json(char *buf, size_t max_len, bool mask_token);
void deck_clear_caches(bool include_uart);
