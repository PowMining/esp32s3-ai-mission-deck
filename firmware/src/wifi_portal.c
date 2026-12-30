#include "wifi_portal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mdns.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "wifi_portal";
#define NVS_NS         "zdeck_wifi"
#define WIFI_MAX_SAVED 8
#define BIT_GOT_IP     BIT0
#define BIT_DISCONN    BIT1

typedef struct {
    char ssid[33];
    char pass[65];
} wifi_cred_t;

static EventGroupHandle_t s_ev;
static SemaphoreHandle_t s_lock;
static esp_netif_t *s_sta_netif;
static esp_netif_t *s_ap_netif;
static char s_ap_ssid[33];
static char s_hostname[40];
static char s_sta_ssid[33];
static char s_sta_pass[65];
static wifi_cred_t s_saved[WIFI_MAX_SAVED];
static int s_saved_count;
static volatile bool s_sta_connected;
static volatile bool s_ap_enabled = true;
static volatile bool s_ap_forced = false;
static volatile bool s_busy_connect;
static volatile bool s_scanning;
static int s_last_reason;

static void apply_ap_mode(bool enable)
{
    if (s_ap_enabled == enable) return;
    if (enable) {
        esp_wifi_set_mode(WIFI_MODE_APSTA);
        wifi_config_t ap_cfg = {0};
        strncpy((char *)ap_cfg.ap.ssid, s_ap_ssid, sizeof(ap_cfg.ap.ssid) - 1);
        ap_cfg.ap.ssid_len = (uint8_t)strlen((char *)ap_cfg.ap.ssid);
        ap_cfg.ap.max_connection = 4;
        ap_cfg.ap.authmode = WIFI_AUTH_OPEN;
        ap_cfg.ap.channel = 6;
        esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
        s_ap_enabled = true;
        ESP_LOGI(TAG, "SoftAP re-enabled (http://192.168.4.1/)");
    } else {
        esp_wifi_set_mode(WIFI_MODE_STA);
        s_ap_enabled = false;
        ESP_LOGI(TAG, "STA online -> SoftAP disabled to save RF & RAM");
    }
}

void wifi_portal_force_ap_on(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_ap_forced = true;
    apply_ap_mode(true);
    xSemaphoreGive(s_lock);
}

bool wifi_portal_is_ap_enabled(void)
{
    return s_ap_enabled;
}

void wifi_portal_set_ble_coex(bool ble_active)
{
#ifdef CONFIG_BT_ENABLED
    esp_wifi_set_ps(ble_active ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
#else
    (void)ble_active;
    esp_wifi_set_ps(WIFI_PS_NONE);
#endif
}

static void saved_save_nvs_locked(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "cnt", (uint8_t)s_saved_count);
    if (s_saved_count > 0) {
        nvs_set_blob(h, "list", s_saved, (size_t)s_saved_count * sizeof(wifi_cred_t));
        // Keep legacy keys synced with most recent entry for backwards compatibility
        nvs_set_str(h, "ssid", s_saved[0].ssid);
        nvs_set_str(h, "pass", s_saved[0].pass);
    } else {
        nvs_erase_key(h, "list");
        nvs_erase_key(h, "ssid");
        nvs_erase_key(h, "pass");
    }
    nvs_commit(h);
    nvs_close(h);
}

static void saved_load_nvs_locked(void)
{
    s_saved_count = 0;
    memset(s_saved, 0, sizeof(s_saved));

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;

    uint8_t cnt = 0;
    size_t blob_sz = sizeof(s_saved);
    if (nvs_get_u8(h, "cnt", &cnt) == ESP_OK && cnt > 0 && cnt <= WIFI_MAX_SAVED &&
        nvs_get_blob(h, "list", s_saved, &blob_sz) == ESP_OK &&
        blob_sz >= (size_t)cnt * sizeof(wifi_cred_t)) {
        s_saved_count = cnt;
    } else {
        // Auto-migrate legacy single-network keys ("ssid" / "pass")
        char old_ssid[33] = {0};
        char old_pass[65] = {0};
        size_t l = sizeof(old_ssid);
        if (nvs_get_str(h, "ssid", old_ssid, &l) == ESP_OK && old_ssid[0]) {
            l = sizeof(old_pass);
            nvs_get_str(h, "pass", old_pass, &l);
            snprintf(s_saved[0].ssid, sizeof(s_saved[0].ssid), "%s", old_ssid);
            snprintf(s_saved[0].pass, sizeof(s_saved[0].pass), "%s", old_pass);
            s_saved_count = 1;
        }
    }
    nvs_close(h);

    if (s_saved_count > 0) {
        snprintf(s_sta_ssid, sizeof(s_sta_ssid), "%s", s_saved[0].ssid);
        snprintf(s_sta_pass, sizeof(s_sta_pass), "%s", s_saved[0].pass);
    }
    ESP_LOGI(TAG, "Loaded %d saved Wi-Fi profile(s)", s_saved_count);
}

// Insert or move SSID to index 0 (most recently used) without losing older networks
static void saved_upsert_locked(const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0]) return;
    int idx = -1;
    for (int i = 0; i < s_saved_count; i++) {
        if (strcmp(s_saved[i].ssid, ssid) == 0) {
            idx = i;
            break;
        }
    }
    wifi_cred_t item = {0};
    snprintf(item.ssid, sizeof(item.ssid), "%s", ssid);
    snprintf(item.pass, sizeof(item.pass), "%s", pass ? pass : "");

    if (idx >= 0) {
        for (int i = idx; i > 0; i--) s_saved[i] = s_saved[i - 1];
        s_saved[0] = item;
    } else {
        int move = s_saved_count < WIFI_MAX_SAVED ? s_saved_count : (WIFI_MAX_SAVED - 1);
        for (int i = move; i > 0; i--) s_saved[i] = s_saved[i - 1];
        s_saved[0] = item;
        if (s_saved_count < WIFI_MAX_SAVED) s_saved_count++;
    }
    saved_save_nvs_locked();
}

static int saved_find_locked(const char *ssid)
{
    if (!ssid || !ssid[0]) return -1;
    for (int i = 0; i < s_saved_count; i++) {
        if (strcmp(s_saved[i].ssid, ssid) == 0) return i;
    }
    return -1;
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_DISCONNECTED) {
            const wifi_event_sta_disconnected_t *d = data;
            s_last_reason = d->reason;
            s_sta_connected = false;
            xEventGroupSetBits(s_ev, BIT_DISCONN);
            // Do NOT spam esp_wifi_connect() here — wifi_roam_task handles
            // smart multi-Wi-Fi scanning & reconnection without blocking Scan Wi-Fi!
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        s_sta_connected = true;
        xEventGroupSetBits(s_ev, BIT_GOT_IP);
        ESP_LOGI(TAG, "STA connected to \"%s\", IP " IPSTR, s_sta_ssid, IP2STR(&e->ip_info.ip));
    }
}

static bool try_connect_cred_locked(const char *ssid, const char *pass, uint32_t timeout_ms)
{
    s_busy_connect = true;
    s_sta_connected = false;
    s_last_reason = 0;

    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(80));

    wifi_config_t cfg = {0};
    strncpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid) - 1);
    if (pass) strncpy((char *)cfg.sta.password, pass, sizeof(cfg.sta.password) - 1);
    cfg.sta.threshold.authmode = (pass && pass[0]) ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;

    if (esp_wifi_set_config(WIFI_IF_STA, &cfg) != ESP_OK) {
        s_busy_connect = false;
        return false;
    }

    snprintf(s_sta_ssid, sizeof(s_sta_ssid), "%s", ssid);
    snprintf(s_sta_pass, sizeof(s_sta_pass), "%s", pass ? pass : "");

    xEventGroupClearBits(s_ev, BIT_GOT_IP | BIT_DISCONN);
    if (esp_wifi_connect() != ESP_OK) {
        s_busy_connect = false;
        return false;
    }

    EventBits_t bits = xEventGroupWaitBits(s_ev, BIT_GOT_IP | BIT_DISCONN,
                                           pdTRUE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    s_busy_connect = false;
    if (bits & BIT_GOT_IP) return true;

    // Leave STA idle (not stuck in CONNECTING) so manual Wi-Fi Scan works immediately
    esp_wifi_disconnect();
    return false;
}

// Background Multi-Wi-Fi Auto-Roaming Task:
// On boot or whenever disconnected, scans visible APs and auto-connects to the
// strongest-signal saved Wi-Fi network (up to 8 saved profiles).
static void wifi_roam_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(600));

    for (;;) {
        if (s_sta_connected && s_ap_enabled && !s_ap_forced && !s_busy_connect) {
            // Turn off SoftAP once STA has IP to free RF & RAM for Mimo 720-S
            vTaskDelay(pdMS_TO_TICKS(1500));
            if (s_sta_connected && s_ap_enabled && !s_ap_forced) {
                xSemaphoreTake(s_lock, portMAX_DELAY);
                apply_ap_mode(false);
                xSemaphoreGive(s_lock);
            }
        }
        if (!s_sta_connected && !s_busy_connect && !s_scanning) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            int cnt = s_saved_count;
            if (!s_sta_connected && !s_busy_connect && !s_scanning && cnt > 0) {
                // Scan nearby networks to pick the strongest known Wi-Fi at current location
                s_scanning = true;
                esp_wifi_disconnect();
                vTaskDelay(pdMS_TO_TICKS(60));

                wifi_scan_config_t sc = {.show_hidden = false};
                esp_err_t serr = esp_wifi_scan_start(&sc, true);
                int best_idx = -1;
                int best_rssi = -127;

                if (serr == ESP_OK) {
                    uint16_t n = 20;
                    wifi_ap_record_t *recs = calloc(n, sizeof(wifi_ap_record_t));
                    if (recs) {
                        if (esp_wifi_scan_get_ap_records(&n, recs) == ESP_OK) {
                            for (int i = 0; i < n; i++) {
                                if (!recs[i].ssid[0]) continue;
                                int idx = saved_find_locked((const char *)recs[i].ssid);
                                if (idx >= 0 && recs[i].rssi > best_rssi) {
                                    best_rssi = recs[i].rssi;
                                    best_idx = idx;
                                }
                            }
                        }
                        free(recs);
                    }
                }
                s_scanning = false;

                if (best_idx >= 0) {
                    ESP_LOGI(TAG, "Auto-roam found saved Wi-Fi \"%s\" (%d dBm), connecting...",
                             s_saved[best_idx].ssid, best_rssi);
                    wifi_cred_t target = s_saved[best_idx];
                    if (try_connect_cred_locked(target.ssid, target.pass, 10000)) {
                        // Promote connected network to index 0
                        saved_upsert_locked(target.ssid, target.pass);
                    }
                } else if (cnt > 0) {
                    // Fallback: try most recent saved SSID directly (in case SSID is hidden)
                    wifi_cred_t target = s_saved[0];
                    try_connect_cred_locked(target.ssid, target.pass, 6000);
                }
            }
            if (!s_sta_connected && !s_ap_enabled) {
                // Re-enable SoftAP if STA failed to reconnect so user can still configure Wi-Fi
                apply_ap_mode(true);
            }
            xSemaphoreGive(s_lock);
        }
        vTaskDelay(pdMS_TO_TICKS(s_sta_connected ? 4000 : 8000));
    }
}

esp_err_t wifi_portal_start(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(err, TAG, "nvs");
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event_loop");

    s_ev = xEventGroupCreate();
    s_lock = xSemaphoreCreateMutex();
    s_sta_netif = esp_netif_create_default_wifi_sta();
    s_ap_netif = esp_netif_create_default_wifi_ap();

    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_ap_ssid, sizeof(s_ap_ssid), "Zorin-Deck-%02X%02X", mac[4], mac[5]);
    snprintf(s_hostname, sizeof(s_hostname), "zorin-deck");
    esp_netif_set_hostname(s_sta_netif, s_hostname);

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "wifi_init");
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi_event, NULL);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    saved_load_nvs_locked();
    xSemaphoreGive(s_lock);

    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_APSTA), TAG, "mode");

    wifi_config_t ap_cfg = {0};
    strncpy((char *)ap_cfg.ap.ssid, s_ap_ssid, sizeof(ap_cfg.ap.ssid) - 1);
    ap_cfg.ap.ssid_len = (uint8_t)strlen((char *)ap_cfg.ap.ssid);
    ap_cfg.ap.max_connection = 4;
    ap_cfg.ap.authmode = WIFI_AUTH_OPEN;
    ap_cfg.ap.channel = 6;
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg), TAG, "ap_cfg");

    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "wifi_start");
    // Start with full-speed Wi-Fi (BLE starts paused; wifi_portal_set_ble_coex switches when BLE activates)
    esp_wifi_set_ps(WIFI_PS_NONE);

    if (mdns_init() == ESP_OK) {
        mdns_hostname_set(s_hostname);
        mdns_instance_name_set(s_ap_ssid);
        mdns_service_add(s_ap_ssid, "_http", "_tcp", 80, NULL, 0);
    }

    xTaskCreatePinnedToCore(wifi_roam_task, "wifi_roam", 4096, NULL, 3, NULL, 0);

    ESP_LOGI(TAG, "AP \"%s\" at http://192.168.4.1/ (mDNS http://%s.local/)", s_ap_ssid, s_hostname);
    return ESP_OK;
}

void wifi_portal_get_status(wifi_portal_status_t *out)
{
    memset(out, 0, sizeof(*out));
    snprintf(out->ap_ssid, sizeof(out->ap_ssid), "%s", s_ap_ssid);
    snprintf(out->ap_ip, sizeof(out->ap_ip), "192.168.4.1");
    snprintf(out->hostname, sizeof(out->hostname), "%.30s.local", s_hostname);
    out->sta_connected = s_sta_connected;
    snprintf(out->sta_ssid, sizeof(out->sta_ssid), "%s", s_sta_ssid);
    if (s_sta_connected && s_sta_netif) {
        esp_netif_ip_info_t ip = {0};
        if (esp_netif_get_ip_info(s_sta_netif, &ip) == ESP_OK)
            snprintf(out->sta_ip, sizeof(out->sta_ip), IPSTR, IP2STR(&ip.ip));
        wifi_ap_record_t ap = {0};
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
            out->rssi = ap.rssi;
    }
}

esp_err_t wifi_portal_connect_sta(const char *ssid, const char *password, char *err_buf, size_t err_len)
{
    if (!ssid || !ssid[0]) {
        snprintf(err_buf, err_len, "SSID is empty");
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);

    // If password is omitted for an already-saved SSID, reuse its saved password!
    char eff_pass[65] = {0};
    if (password && password[0]) {
        snprintf(eff_pass, sizeof(eff_pass), "%s", password);
    } else {
        int idx = saved_find_locked(ssid);
        if (idx >= 0) {
            snprintf(eff_pass, sizeof(eff_pass), "%s", s_saved[idx].pass);
        }
    }

    bool ok = try_connect_cred_locked(ssid, eff_pass, 12000);
    if (ok) {
        saved_upsert_locked(ssid, eff_pass);
        xSemaphoreGive(s_lock);
        return ESP_OK;
    }

    snprintf(err_buf, err_len, "Wi-Fi connect failed (reason %d)", s_last_reason);
    xSemaphoreGive(s_lock);
    return ESP_FAIL;
}

esp_err_t wifi_portal_forget_ssid(const char *ssid)
{
    if (!ssid || !ssid[0]) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int idx = saved_find_locked(ssid);
    if (idx >= 0) {
        for (int i = idx; i < s_saved_count - 1; i++) {
            s_saved[i] = s_saved[i + 1];
        }
        s_saved_count--;
        memset(&s_saved[s_saved_count], 0, sizeof(wifi_cred_t));
        saved_save_nvs_locked();
    }
    if (strcmp(s_sta_ssid, ssid) == 0) {
        s_sta_ssid[0] = '\0';
        s_sta_pass[0] = '\0';
        s_sta_connected = false;
        esp_wifi_disconnect();
    }
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

esp_err_t wifi_portal_clear_sta(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_saved_count = 0;
    memset(s_saved, 0, sizeof(s_saved));
    s_sta_ssid[0] = '\0';
    s_sta_pass[0] = '\0';
    s_sta_connected = false;
    esp_wifi_disconnect();
    saved_save_nvs_locked();
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

int wifi_portal_saved_json(char *buf, size_t max_len)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    cJSON *root = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(root, "saved");
    for (int i = 0; i < s_saved_count; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "ssid", s_saved[i].ssid);
        cJSON_AddBoolToObject(o, "active", s_sta_connected && strcmp(s_saved[i].ssid, s_sta_ssid) == 0);
        cJSON_AddItemToArray(arr, o);
    }
    xSemaphoreGive(s_lock);

    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!s) return snprintf(buf, max_len, "{\"saved\":[]}");
    int len = snprintf(buf, max_len, "%s", s);
    free(s);
    return len;
}

int wifi_portal_scan_json(char *buf, size_t max_len)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_scanning = true;

    // Crucial fix: if STA is disconnected (or stuck connecting), explicitly disconnect
    // before esp_wifi_scan_start(), otherwise ESP-IDF returns ESP_ERR_WIFI_STATE!
    if (!s_sta_connected) {
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    wifi_scan_config_t sc = {
        .ssid = NULL,
        .bssid = NULL,
        .channel = 0,
        .show_hidden = false,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time.active.min = 80,
        .scan_time.active.max = 200,
    };

    esp_err_t err = esp_wifi_scan_start(&sc, true);
    if (err != ESP_OK) {
        // Retry once after stopping any in-progress scan/connect
        esp_wifi_scan_stop();
        if (!s_sta_connected) esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(120));
        err = esp_wifi_scan_start(&sc, true);
    }

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_scan_start failed: %s", esp_err_to_name(err));
        s_scanning = false;
        xSemaphoreGive(s_lock);
        return snprintf(buf, max_len, "{\"ok\":false,\"error\":\"%s\",\"networks\":[]}", esp_err_to_name(err));
    }

    uint16_t n = 20;
    wifi_ap_record_t *recs = calloc(n, sizeof(wifi_ap_record_t));
    if (!recs || esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK) {
        n = 0;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON *arr = cJSON_AddArrayToObject(root, "networks");

    // Deduplicate SSIDs (keep strongest RSSI per mesh/multi-AP SSID)
    for (int i = 0; i < n; i++) {
        const char *ssid = (const char *)recs[i].ssid;
        if (!ssid[0]) continue;
        bool dup = false;
        for (int j = 0; j < i; j++) {
            if (strcmp((const char *)recs[j].ssid, ssid) == 0) {
                dup = true;
                break;
            }
        }
        if (dup) continue;
        int best_rssi = recs[i].rssi;
        for (int j = i + 1; j < n; j++) {
            if (strcmp((const char *)recs[j].ssid, ssid) == 0 && recs[j].rssi > best_rssi) {
                best_rssi = recs[j].rssi;
            }
        }
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "ssid", ssid);
        cJSON_AddNumberToObject(o, "rssi", best_rssi);
        cJSON_AddBoolToObject(o, "open", recs[i].authmode == WIFI_AUTH_OPEN);
        cJSON_AddBoolToObject(o, "saved", saved_find_locked(ssid) >= 0);
        cJSON_AddItemToArray(arr, o);
    }

    free(recs);
    s_scanning = false;
    xSemaphoreGive(s_lock);

    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!s) return snprintf(buf, max_len, "{\"ok\":false,\"networks\":[]}");
    int len = snprintf(buf, max_len, "%s", s);
    free(s);
    return len;
}
