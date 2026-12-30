#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

typedef struct {
    char ap_ssid[33];
    char ap_ip[20];
    char hostname[40];
    bool sta_connected;
    char sta_ssid[33];
    char sta_ip[20];
    int rssi;
} wifi_portal_status_t;

esp_err_t wifi_portal_start(void);
void wifi_portal_get_status(wifi_portal_status_t *out);
esp_err_t wifi_portal_connect_sta(const char *ssid, const char *password, char *err_buf, size_t err_len);
esp_err_t wifi_portal_clear_sta(void);
esp_err_t wifi_portal_forget_ssid(const char *ssid);
int wifi_portal_saved_json(char *buf, size_t max_len);
int wifi_portal_scan_json(char *buf, size_t max_len);
void wifi_portal_set_ble_coex(bool ble_active);
void wifi_portal_force_ap_on(void);
bool wifi_portal_is_ap_enabled(void);
