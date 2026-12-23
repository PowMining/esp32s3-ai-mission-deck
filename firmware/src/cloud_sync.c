#include "cloud_sync.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "deck_config.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mission_state.h"
#include "wifi_portal.h"

static const char *TAG = "cloud_sync";

typedef struct {
    char agent_id[40];
    char source[16];
    char approval_id[40];
    char action[24];
    char payload[64];
} cloud_action_msg_t;

static QueueHandle_t s_act_q = NULL;
static cloud_sync_status_t s_st = {0};

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} http_buf_t;

static esp_err_t http_ev_cb(esp_http_client_event_t *evt)
{
    http_buf_t *hb = (http_buf_t *)evt->user_data;
    if (!hb) return ESP_OK;
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data_len > 0) {
        size_t copy = evt->data_len;
        if (hb->len + copy >= hb->cap) {
            copy = hb->cap - 1 - hb->len;
        }
        if (copy > 0) {
            memcpy(hb->buf + hb->len, evt->data, copy);
            hb->len += copy;
            hb->buf[hb->len] = '\0';
        }
    }
    return ESP_OK;
}

static void build_base_url(const deck_config_t *cfg, char *out, size_t out_sz)
{
    if (cfg->cloud_mode) {
        snprintf(out, out_sz, "%s", cfg->relay_url);
        return;
    }
    const char *raw = cfg->lan_url;
    if (!raw[0]) {
        out[0] = '\0';
        return;
    }
    if (strncmp(raw, "http://", 7) == 0 || strncmp(raw, "https://", 8) == 0) {
        snprintf(out, out_sz, "%s", raw);
    } else if (strchr(raw, ':') != NULL) {
        snprintf(out, out_sz, "http://%s", raw);
    } else {
        snprintf(out, out_sz, "http://%s:8787", raw);
    }
}

static void post_cloud_action(const deck_config_t *cfg, const cloud_action_msg_t *m)
{
    char base[140];
    build_base_url(cfg, base, sizeof(base));
    if (!base[0]) return;
    char url[220];
    snprintf(url, sizeof(url), "%s/api/deck/%s/action", base, cfg->device_id);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "agent_id", m->agent_id);
    cJSON_AddStringToObject(root, "source", m->source);
    cJSON_AddStringToObject(root, "approval_id", m->approval_id);
    cJSON_AddStringToObject(root, "action", m->action);
    cJSON_AddStringToObject(root, "payload", m->payload);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!body) return;

    esp_http_client_config_t hcfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 5000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&hcfg);
    if (cli) {
        esp_http_client_set_header(cli, "Content-Type", "application/json");
        if (cfg->api_token[0]) {
            char auth[120];
            snprintf(auth, sizeof(auth), "Bearer %s", cfg->api_token);
            esp_http_client_set_header(cli, "Authorization", auth);
        }
        esp_http_client_set_post_field(cli, body, strlen(body));
        esp_err_t err = esp_http_client_perform(cli);
        int code = esp_http_client_get_status_code(cli);
        if (err == ESP_OK && code >= 200 && code < 300) {
            ESP_LOGI(TAG, "Cloud action '%s' sent (HTTP %d)", m->action, code);
        } else {
            ESP_LOGW(TAG, "Cloud action failed: %s (HTTP %d)", esp_err_to_name(err), code);
        }
        esp_http_client_cleanup(cli);
    }
    free(body);
}

static esp_http_client_handle_t s_poll_cli = NULL;
static char s_poll_url[220] = {0};
static http_buf_t s_poll_hb = {0};

static void reset_poll_client(void)
{
    if (s_poll_cli) {
        esp_http_client_cleanup(s_poll_cli);
        s_poll_cli = NULL;
    }
    s_poll_url[0] = '\0';
}

static void poll_cloud_telemetry(const deck_config_t *cfg, char *rx_buf, size_t rx_cap)
{
    char base[140];
    build_base_url(cfg, base, sizeof(base));
    if (!base[0]) return;
    char url[220];
    snprintf(url, sizeof(url), "%s/api/deck/%s/telemetry", base, cfg->device_id);

    s_poll_hb.buf = rx_buf;
    s_poll_hb.len = 0;
    s_poll_hb.cap = rx_cap;
    rx_buf[0] = '\0';

    if (!s_poll_cli || strcmp(s_poll_url, url) != 0) {
        reset_poll_client();
        esp_http_client_config_t hcfg = {
            .url = url,
            .method = HTTP_METHOD_GET,
            .timeout_ms = 4000,
            .keep_alive_enable = true,
            .event_handler = http_ev_cb,
            .user_data = &s_poll_hb,
            .crt_bundle_attach = esp_crt_bundle_attach,
        };
        s_poll_cli = esp_http_client_init(&hcfg);
        if (!s_poll_cli) return;
        snprintf(s_poll_url, sizeof(s_poll_url), "%s", url);
    }

    if (cfg->api_token[0]) {
        char auth[120];
        snprintf(auth, sizeof(auth), "Bearer %s", cfg->api_token);
        esp_http_client_set_header(s_poll_cli, "Authorization", auth);
    } else {
        esp_http_client_delete_header(s_poll_cli, "Authorization");
    }

    esp_err_t err = esp_http_client_perform(s_poll_cli);
    int code = esp_http_client_get_status_code(s_poll_cli);
    s_st.last_http_code = code;

    if (err != ESP_OK || code != 200 || s_poll_hb.len == 0) {
        s_st.sync_err_count++;
        s_st.online = false;
        reset_poll_client();
        return;
    }

    cJSON *env = cJSON_Parse(rx_buf);
    if (!env) {
        s_st.sync_err_count++;
        return;
    }

    cJSON *jonline = cJSON_GetObjectItem(env, "online");
    cJSON *jtel = cJSON_GetObjectItem(env, "telemetry");
    if (cJSON_IsTrue(jonline) && cJSON_IsObject(jtel)) {
        char *tel_str = cJSON_PrintUnformatted(jtel);
        if (tel_str) {
            char emsg[64] = {0};
            if (mission_state_apply_telemetry_json(tel_str, emsg, sizeof(emsg))) {
                s_st.online = true;
                s_st.sync_ok_count++;
            }
            free(tel_str);
        }
    } else {
        s_st.online = false;
    }
    cJSON_Delete(env);
}

static void cloud_sync_task(void *arg)
{
    (void)arg;
    const size_t rx_cap = 16384;
    char *rx_buf = malloc(rx_cap);
    if (!rx_buf) {
        vTaskDelete(NULL);
        return;
    }

    int64_t next_poll_tick = 0;

    for (;;) {
        deck_config_t cfg;
        deck_config_get(&cfg);
        wifi_portal_status_t w;
        wifi_portal_get_status(&w);

        bool can_sync = w.sta_connected &&
                        ((cfg.cloud_mode && cfg.relay_url[0]) ||
                         (!cfg.cloud_mode && cfg.lan_url[0]));
        s_st.active = can_sync;

        // Drain any outgoing touch actions immediately
        cloud_action_msg_t msg;
        while (xQueueReceive(s_act_q, &msg, 0) == pdTRUE) {
            if (can_sync) {
                post_cloud_action(&cfg, &msg);
            }
        }

        if (can_sync) {
            int64_t now = xTaskGetTickCount();
            if (now >= next_poll_tick) {
                poll_cloud_telemetry(&cfg, rx_buf, rx_cap);
                next_poll_tick = xTaskGetTickCount() + pdMS_TO_TICKS(cfg.poll_ms);
            }
        } else {
            s_st.online = false;
        }

        vTaskDelay(pdMS_TO_TICKS(150));
    }
}

esp_err_t cloud_sync_start(void)
{
    s_act_q = xQueueCreate(8, sizeof(cloud_action_msg_t));
    xTaskCreatePinnedToCore(cloud_sync_task, "cloud_sync", 8192, NULL, 3, NULL, 0);
    ESP_LOGI(TAG, "Cloudflare Relay sync task started");
    return ESP_OK;
}

void cloud_sync_get_status(cloud_sync_status_t *out)
{
    if (out) *out = s_st;
}

void cloud_sync_notify_action(const char *agent_id,
                              const char *source,
                              const char *approval_id,
                              const char *action,
                              const char *payload)
{
    if (!s_act_q) return;
    cloud_action_msg_t m = {0};
    snprintf(m.agent_id, sizeof(m.agent_id), "%s", agent_id ? agent_id : "");
    snprintf(m.source, sizeof(m.source), "%s", source ? source : "");
    snprintf(m.approval_id, sizeof(m.approval_id), "%s", approval_id ? approval_id : "");
    snprintf(m.action, sizeof(m.action), "%s", action ? action : "");
    snprintf(m.payload, sizeof(m.payload), "%s", payload ? payload : "");
    xQueueSend(s_act_q, &m, 0);
}
