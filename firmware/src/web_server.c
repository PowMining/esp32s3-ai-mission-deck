#include "web_server.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "battery_mon.h"
#include "ble_battery.h"
#include "cJSON.h"
#include "cloud_sync.h"
#include "deck_config.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mimo_usb_host.h"
#include "mission_state.h"
#include "remote_term.h"
#include "ui_cockpit.h"
#include "usb_uart_bridge.h"
#include "web_ui.h"
#include "wifi_portal.h"

static const char *TAG = "web_srv";
static httpd_handle_t s_srv = NULL;

#define MAX_SESSIONS 4
typedef struct {
    char sid[33];
    int64_t last_seen_ms;
} web_session_t;

static web_session_t s_sessions[MAX_SESSIONS];

static void make_sid(char out[33])
{
    uint32_t r[4] = { esp_random(), esp_random(), esp_random(), esp_random() };
    snprintf(out, 33, "%08lx%08lx%08lx%08lx",
             (unsigned long)r[0], (unsigned long)r[1],
             (unsigned long)r[2], (unsigned long)r[3]);
}

static bool extract_cookie_sid(httpd_req_t *req, char out[33])
{
    out[0] = '\0';
    size_t len = httpd_req_get_hdr_value_len(req, "Cookie");
    if (len == 0 || len > 512) return false;
    char *hdr = malloc(len + 1);
    if (!hdr) return false;
    bool ok = false;
    if (httpd_req_get_hdr_value_str(req, "Cookie", hdr, len + 1) == ESP_OK) {
        const char *p = strstr(hdr, "zdeck_sid=");
        if (p) {
            p += 10;
            int i = 0;
            while (i < 32 && p[i] && p[i] != ';' && p[i] != ' ') {
                out[i] = p[i];
                i++;
            }
            out[i] = '\0';
            ok = (i == 32);
        }
    }
    free(hdr);
    return ok;
}

static bool is_authenticated(httpd_req_t *req)
{
    // 1. Check session cookie
    char sid[33];
    if (extract_cookie_sid(req, sid)) {
        int64_t now = esp_timer_get_time() / 1000;
        for (int i = 0; i < MAX_SESSIONS; i++) {
            if (s_sessions[i].sid[0] && strcmp(s_sessions[i].sid, sid) == 0) {
                s_sessions[i].last_seen_ms = now;
                return true;
            }
        }
    }
    // 2. Allow API Bearer token (for scripts / Zorin Bridge / OTA CLI)
    deck_config_t cfg;
    deck_config_get(&cfg);
    size_t alen = httpd_req_get_hdr_value_len(req, "Authorization");
    if (alen > 7 && alen < 160) {
        char ahdr[160];
        if (httpd_req_get_hdr_value_str(req, "Authorization", ahdr, sizeof(ahdr)) == ESP_OK &&
            strncmp(ahdr, "Bearer ", 7) == 0) {
            const char *tok = ahdr + 7;
            if ((cfg.api_token[0] && strcmp(tok, cfg.api_token) == 0) ||
                (cfg.web_pass[0] && strcmp(tok, cfg.web_pass) == 0)) {
                return true;
            }
        }
    }
    return false;
}

static esp_err_t send_json(httpd_req_t *req, const char *json)
{
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_sendstr(req, json);
}

static bool require_auth(httpd_req_t *req)
{
    if (is_authenticated(req)) return true;
    httpd_resp_set_status(req, "401 Unauthorized");
    send_json(req, "{\"ok\":false,\"auth_required\":true}");
    return false;
}

void web_server_clear_sessions(void)
{
    int64_t now = esp_timer_get_time() / 1000;
    for (int i = 0; i < MAX_SESSIONS; i++) {
        // Expire sessions idle > 30 minutes
        if (s_sessions[i].sid[0] && (now - s_sessions[i].last_seen_ms) > 1800000LL) {
            s_sessions[i].sid[0] = '\0';
        }
    }
}

static char *read_body(httpd_req_t *req, size_t max_len)
{
    if (req->content_len <= 0 || (size_t)req->content_len > max_len) return NULL;
    char *buf = calloc(1, (size_t)req->content_len + 1);
    if (!buf) return NULL;
    size_t got = 0;
    while (got < (size_t)req->content_len) {
        int r = httpd_req_recv(req, buf + got, (size_t)req->content_len - got);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            free(buf);
            return NULL;
        }
        got += (size_t)r;
    }
    return buf;
}

static const char *reset_reason_str(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:  return "PowerOn";
    case ESP_RST_SW:       return "Software";
    case ESP_RST_PANIC:    return "Panic";
    case ESP_RST_INT_WDT:  return "IntWDT";
    case ESP_RST_TASK_WDT: return "TaskWDT";
    case ESP_RST_BROWNOUT: return "Brownout";
    default:               return "Other";
    }
}

static esp_err_t h_index(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, WEB_UI_HTML, strlen(WEB_UI_HTML));
}

static esp_err_t h_auth_login(httpd_req_t *req)
{
    char *body = read_body(req, 256);
    if (!body) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"ok\":false,\"error\":\"Empty\"}");
    }
    cJSON *j = cJSON_Parse(body);
    free(body);
    if (!j) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"ok\":false,\"error\":\"Bad JSON\"}");
    }

    const char *pw = cJSON_GetStringValue(cJSON_GetObjectItem(j, "password"));
    deck_config_t cfg;
    deck_config_get(&cfg);
    bool match = (pw && strcmp(pw, cfg.web_pass) == 0);
    cJSON_Delete(j);

    if (!match) {
        httpd_resp_set_status(req, "401 Unauthorized");
        return send_json(req, "{\"ok\":false,\"error\":\"Invalid password\"}");
    }

    int slot = 0;
    int64_t oldest = INT64_MAX;
    for (int i = 0; i < MAX_SESSIONS; i++) {
        if (!s_sessions[i].sid[0]) { slot = i; break; }
        if (s_sessions[i].last_seen_ms < oldest) {
            oldest = s_sessions[i].last_seen_ms;
            slot = i;
        }
    }
    make_sid(s_sessions[slot].sid);
    s_sessions[slot].last_seen_ms = esp_timer_get_time() / 1000;

    char cookie[128];
    snprintf(cookie, sizeof(cookie), "zdeck_sid=%s; Path=/; HttpOnly; SameSite=Lax; Max-Age=86400",
             s_sessions[slot].sid);
    httpd_resp_set_hdr(req, "Set-Cookie", cookie);
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_auth_logout(httpd_req_t *req)
{
    char sid[33];
    if (extract_cookie_sid(req, sid)) {
        for (int i = 0; i < MAX_SESSIONS; i++) {
            if (strcmp(s_sessions[i].sid, sid) == 0) {
                s_sessions[i].sid[0] = '\0';
            }
        }
    }
    httpd_resp_set_hdr(req, "Set-Cookie", "zdeck_sid=; Path=/; HttpOnly; SameSite=Lax; Max-Age=0");
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_cache_clear(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    deck_clear_caches(true);
    char buf[160];
    snprintf(buf, sizeof(buf),
             "{\"ok\":true,\"heap_int_free\":%u,\"psram_free\":%u}",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    return send_json(req, buf);
}

static cJSON *snapshot_to_cjson(const mission_snapshot_t *snap, bool is_preview)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "connected", snap->connected);
    cJSON_AddBoolToObject(root, "preview", is_preview);

    cJSON *sys = cJSON_AddObjectToObject(root, "system");
    cJSON_AddStringToObject(sys, "hostname", snap->hostname);
    cJSON_AddStringToObject(sys, "clock", snap->clock_str);
    cJSON_AddStringToObject(sys, "date", snap->date_str);
    cJSON_AddStringToObject(sys, "uptime", snap->uptime_str);
    cJSON_AddStringToObject(sys, "ip", snap->ip_addr);
    cJSON_AddNumberToObject(sys, "cpu_pct", snap->cpu_pct);
    cJSON_AddNumberToObject(sys, "cpu_temp", snap->cpu_temp_c);
    cJSON_AddNumberToObject(sys, "load_1m", snap->load_1m);
    cJSON_AddNumberToObject(sys, "ram_used_gb", snap->ram_used_gb);
    cJSON_AddNumberToObject(sys, "ram_total_gb", snap->ram_total_gb);
    cJSON_AddNumberToObject(sys, "ram_pct", snap->ram_pct);
    cJSON_AddNumberToObject(sys, "disk_used_gb", snap->disk_used_gb);
    cJSON_AddNumberToObject(sys, "disk_total_gb", snap->disk_total_gb);
    cJSON_AddNumberToObject(sys, "disk_pct", snap->disk_pct);

    cJSON *svcs = cJSON_AddArrayToObject(root, "services");
    for (int i = 0; i < snap->service_count; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", snap->services[i].name);
        cJSON_AddStringToObject(o, "status", snap->services[i].status);
        cJSON_AddBoolToObject(o, "active", snap->services[i].active);
        cJSON_AddItemToArray(svcs, o);
    }

    cJSON *sched = cJSON_AddArrayToObject(root, "schedule");
    for (int i = 0; i < snap->schedule_count; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "time", snap->schedules[i].time_str);
        cJSON_AddStringToObject(o, "title", snap->schedules[i].title);
        cJSON_AddStringToObject(o, "tag", snap->schedules[i].tag);
        cJSON_AddBoolToObject(o, "highlight", snap->schedules[i].highlight);
        cJSON_AddItemToArray(sched, o);
    }

    cJSON *agents = cJSON_AddArrayToObject(root, "agents");
    for (int i = 0; i < snap->agent_count; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", snap->agents[i].id);
        cJSON_AddStringToObject(o, "source", snap->agents[i].source);
        cJSON_AddStringToObject(o, "title", snap->agents[i].title);
        cJSON_AddStringToObject(o, "model", snap->agents[i].model);
        cJSON_AddStringToObject(o, "state", agent_state_to_str(snap->agents[i].state));
        cJSON_AddStringToObject(o, "focus", snap->agents[i].focus);
        cJSON_AddStringToObject(o, "prompt_title", snap->agents[i].prompt_title);
        cJSON_AddStringToObject(o, "prompt_detail", snap->agents[i].prompt_detail);
        cJSON_AddStringToObject(o, "approval_id", snap->agents[i].approval_id);
        cJSON_AddItemToArray(agents, o);
    }

    cJSON *logs = cJSON_AddArrayToObject(root, "logs");
    for (int i = 0; i < snap->log_count; i++) {
        cJSON_AddItemToArray(logs, cJSON_CreateString(snap->logs[i]));
    }
    return root;
}

static esp_err_t h_state(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;

    deck_config_t cfg;
    deck_config_get(&cfg);
    mission_snapshot_t *snap = calloc(1, sizeof(mission_snapshot_t));
    if (!snap) return httpd_resp_send_500(req);
    mission_state_get_snapshot(snap);

    cJSON *root = snapshot_to_cjson(snap, false);
    free(snap);
    if (!root) return httpd_resp_send_500(req);

    wifi_portal_status_t w = {0};
    wifi_portal_get_status(&w);
    cJSON *jw = cJSON_AddObjectToObject(root, "wifi");
    cJSON_AddStringToObject(jw, "ap_ssid", w.ap_ssid);
    cJSON_AddStringToObject(jw, "ap_ip", w.ap_ip);
    cJSON_AddStringToObject(jw, "hostname", w.hostname);
    cJSON_AddBoolToObject(jw, "sta_connected", w.sta_connected);
    cJSON_AddStringToObject(jw, "sta_ssid", w.sta_ssid);
    cJSON_AddStringToObject(jw, "sta_ip", w.sta_ip);
    cJSON_AddBoolToObject(jw, "ap_enabled", wifi_portal_is_ap_enabled());

    mimo_usb_status_t m = {0};
    mimo_usb_get_status(&m);
    cJSON *jm = cJSON_AddObjectToObject(root, "mimo");
    cJSON_AddBoolToObject(jm, "display_connected", m.display_connected);
    cJSON_AddBoolToObject(jm, "touch_connected", m.touch_connected);
    cJSON_AddNumberToObject(jm, "frames_sent", m.frames_sent);
    cJSON_AddNumberToObject(jm, "touch_events", m.touch_events);

    cloud_sync_status_t cs = {0};
    cloud_sync_get_status(&cs);
    cJSON *jc = cJSON_AddObjectToObject(root, "cloud");
    cJSON_AddBoolToObject(jc, "active", cs.active);
    cJSON_AddBoolToObject(jc, "online", cs.online);
    cJSON_AddNumberToObject(jc, "sync_ok", cs.sync_ok_count);
    cJSON_AddNumberToObject(jc, "sync_err", cs.sync_err_count);

    battery_status_t batt = {0};
    battery_mon_get_status(&batt);
    bool ble_conn = false, ble_act = false;
    char ble_name[32] = {0};
    ble_battery_get_status(&ble_conn, &ble_act, ble_name, sizeof(ble_name));
    cJSON_AddStringToObject(root, "fw_version", DECK_FW_VERSION);

    cJSON *jb = cJSON_AddObjectToObject(root, "battery");
    cJSON_AddBoolToObject(jb, "present", batt.present);
    cJSON_AddNumberToObject(jb, "voltage_v", batt.voltage_v);
    cJSON_AddNumberToObject(jb, "percent", batt.percent);
    cJSON_AddNumberToObject(jb, "adc_mv", batt.adc_mv);
    cJSON_AddBoolToObject(jb, "low_warning", batt.low_warning);
    cJSON_AddBoolToObject(jb, "ble_active", ble_act);
    cJSON_AddBoolToObject(jb, "ble_connected", ble_conn);
    cJSON_AddStringToObject(jb, "ble_name", ble_name);
    cJSON_AddBoolToObject(jb, "esp_temp_valid", batt.esp_temp_valid);
    cJSON_AddNumberToObject(jb, "esp_temp_c", batt.esp_temp_c);

    cJSON *jh = cJSON_AddObjectToObject(root, "health");
    cJSON_AddNumberToObject(jh, "heap_int_free", (double)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(jh, "min_free_heap", (double)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(jh, "psram_free", (double)heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(jh, "uptime_s", (double)(esp_timer_get_time() / 1000000LL));
    cJSON_AddStringToObject(jh, "reset_reason", reset_reason_str(esp_reset_reason()));

    remote_term_status_t rt = {0};
    remote_term_get_status(&rt);
    cJSON *jrt = cJSON_AddObjectToObject(root, "remote_term");
    cJSON_AddBoolToObject(jrt, "active", rt.active);
    cJSON_AddNumberToObject(jrt, "mode", rt.mode);
    cJSON_AddBoolToObject(jrt, "connected", rt.connected);
    cJSON_AddStringToObject(jrt, "target", rt.target);
    cJSON_AddStringToObject(jrt, "state_msg", rt.state_msg);
    cJSON_AddNumberToObject(jrt, "rx_bytes", rt.rx_bytes);
    cJSON_AddNumberToObject(jrt, "tx_bytes", rt.tx_bytes);
    cJSON_AddNumberToObject(jrt, "flasher_baud", rt.flasher_baud);

    usb_uart_status_t us = {0};
    usb_uart_get_status(&us);
    cJSON *ju = cJSON_AddObjectToObject(root, "uart");
    cJSON_AddBoolToObject(ju, "connected", us.connected);
    cJSON_AddStringToObject(ju, "chip", us.chip_name);
    char hexbuf[16];
    snprintf(hexbuf, sizeof(hexbuf), "%04X:%04X", us.vid, us.pid);
    cJSON_AddStringToObject(ju, "vidpid", us.connected ? hexbuf : "");
    cJSON_AddNumberToObject(ju, "baudrate", us.baudrate);
    cJSON_AddNumberToObject(ju, "rx_bytes", us.rx_bytes);
    cJSON_AddNumberToObject(ju, "tx_bytes", us.tx_bytes);
    cJSON_AddBoolToObject(ju, "paused", usb_uart_is_paused());
    cJSON_AddBoolToObject(ju, "tcp_client", us.tcp_client_connected);
    cJSON_AddNumberToObject(ju, "seq", usb_uart_get_log_version());

    char cfg_buf[1024];
    if (deck_config_to_json(cfg_buf, sizeof(cfg_buf), true) > 0) {
        cJSON *jcfg = cJSON_Parse(cfg_buf);
        if (jcfg) cJSON_AddItemToObject(root, "config", jcfg);
    }

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    esp_err_t err = send_json(req, out);
    free(out);
    return err;
}

static esp_err_t h_diag(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    mimo_usb_status_t m = {0};
    mimo_usb_get_status(&m);
    battery_status_t b = {0};
    battery_mon_get_status(&b);
    bool ble_conn = false, ble_act = false;
    char ble_name[32] = {0};
    ble_battery_get_status(&ble_conn, &ble_act, ble_name, sizeof(ble_name));
    char buf[280];
    snprintf(buf, sizeof(buf),
             "{\"ver\":\"%s\",\"dl\":%d,\"tch\":%d,\"blk\":%d,\"fr\":%lu,\"int\":%u,\"min\":%u,\"psram\":%u,\"batt\":%d,\"mv\":%d,\"esp_t\":%.1f,\"ble_on\":%d,\"ble\":\"%s\"}",
             DECK_FW_VERSION,
             m.display_connected ? 1 : 0,
             m.touch_connected ? 1 : 0,
             m.display_blanked ? 1 : 0,
             (unsigned long)m.frames_sent,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             b.present ? (int)b.percent : -1,
             b.adc_mv,
             b.esp_temp_c,
             ble_act ? 1 : 0,
             ble_name);
    return send_json(req, buf);
}

static esp_err_t h_config_get(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char buf[1024];
    deck_config_to_json(buf, sizeof(buf), true);
    return send_json(req, buf);
}

static esp_err_t h_config_post(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char *body = read_body(req, 2048);
    if (!body) return send_json(req, "{\"ok\":false,\"error\":\"Empty\"}");
    cJSON *j = cJSON_Parse(body);
    free(body);
    if (!j) return send_json(req, "{\"ok\":false,\"error\":\"Bad JSON\"}");

    deck_config_t cfg;
    deck_config_get(&cfg);
    bool term_changed = false;

    cJSON *it;
    if ((it = cJSON_GetObjectItem(j, "cloud_mode")) && cJSON_IsBool(it))
        cfg.cloud_mode = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(j, "demo_fallback")) && cJSON_IsBool(it))
        cfg.demo_fallback = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(j, "brightness_pct")) && cJSON_IsNumber(it))
        cfg.brightness_pct = (uint8_t)it->valuedouble;
    if ((it = cJSON_GetObjectItem(j, "ui_font")) && cJSON_IsNumber(it))
        cfg.ui_font = (uint8_t)it->valuedouble;
    if ((it = cJSON_GetObjectItem(j, "touch_flip_x")) && cJSON_IsBool(it))
        cfg.touch_flip_x = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(j, "touch_flip_y")) && cJSON_IsBool(it))
        cfg.touch_flip_y = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(j, "touch_swap_xy")) && cJSON_IsBool(it))
        cfg.touch_swap_xy = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(j, "touch_cal")) && cJSON_IsArray(it) && cJSON_GetArraySize(it) == 6) {
        for (int i = 0; i < 6; i++) {
            cJSON *v = cJSON_GetArrayItem(it, i);
            if (cJSON_IsNumber(v)) cfg.touch_cal[i] = (float)v->valuedouble;
        }
    }
    if ((it = cJSON_GetObjectItem(j, "batt_scale")) && cJSON_IsNumber(it))
        cfg.batt_scale = (float)it->valuedouble;
    if ((it = cJSON_GetObjectItem(j, "ble_enabled")) && cJSON_IsBool(it)) {
        cfg.ble_enabled = cJSON_IsTrue(it);
        ble_battery_set_enabled(cfg.ble_enabled);
    }
    if ((it = cJSON_GetObjectItem(j, "sleep_min")) && cJSON_IsNumber(it))
        cfg.sleep_min = (uint8_t)it->valuedouble;
    if ((it = cJSON_GetObjectItem(j, "term_mode")) && cJSON_IsNumber(it)) {
        uint8_t nm = (uint8_t)it->valuedouble;
        if (nm <= 1 && nm != cfg.term_mode) { cfg.term_mode = nm; term_changed = true; }
    }
    if ((it = cJSON_GetObjectItem(j, "flasher_ip")) && cJSON_IsString(it)) {
        if (strcmp(cfg.flasher_ip, it->valuestring) != 0) term_changed = true;
        snprintf(cfg.flasher_ip, sizeof(cfg.flasher_ip), "%s", it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(j, "web_pass")) && cJSON_IsString(it) && it->valuestring[0]) {
        snprintf(cfg.web_pass, sizeof(cfg.web_pass), "%s", it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(j, "poll_ms")) && cJSON_IsNumber(it))
        cfg.poll_ms = (uint32_t)it->valuedouble;
    if ((it = cJSON_GetObjectItem(j, "lan_url")) && cJSON_IsString(it))
        snprintf(cfg.lan_url, sizeof(cfg.lan_url), "%s", it->valuestring);
    if ((it = cJSON_GetObjectItem(j, "relay_url")) && cJSON_IsString(it))
        snprintf(cfg.relay_url, sizeof(cfg.relay_url), "%s", it->valuestring);
    if ((it = cJSON_GetObjectItem(j, "device_id")) && cJSON_IsString(it))
        snprintf(cfg.device_id, sizeof(cfg.device_id), "%s", it->valuestring);
    if ((it = cJSON_GetObjectItem(j, "server_label")) && cJSON_IsString(it))
        snprintf(cfg.server_label, sizeof(cfg.server_label), "%s", it->valuestring);
    if ((it = cJSON_GetObjectItem(j, "api_token")) && cJSON_IsString(it) && it->valuestring[0])
        snprintf(cfg.api_token, sizeof(cfg.api_token), "%s", it->valuestring);

    cJSON_Delete(j);
    esp_err_t err = deck_config_save(&cfg);
    if (term_changed) remote_term_reconnect();
    return send_json(req, err == ESP_OK ? "{\"ok\":true}" : "{\"ok\":false}");
}

static esp_err_t h_telemetry(httpd_req_t *req)
{
    char *body = read_body(req, 16384);
    if (!body) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"ok\":false,\"error\":\"Empty or oversized body\"}");
    }
    char err_msg[64] = {0};
    bool ok = mission_state_apply_telemetry_json(body, err_msg, sizeof(err_msg));
    free(body);
    if (!ok) {
        httpd_resp_set_status(req, "400 Bad Request");
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"ok\":false,\"error\":\"%s\"}", err_msg);
        return send_json(req, resp);
    }
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_actions_poll(httpd_req_t *req)
{
    uint32_t since = 0;
    char q[64] = {0};
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        char val[24] = {0};
        if (httpd_query_key_value(q, "since", val, sizeof(val)) == ESP_OK) {
            since = (uint32_t)strtoul(val, NULL, 10);
        }
    }
    char *buf = malloc(4096);
    if (!buf) return httpd_resp_send_500(req);
    mission_state_poll_actions_json(since, buf, 4096);
    esp_err_t err = send_json(req, buf);
    free(buf);
    return err;
}

static esp_err_t h_action_post(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char *body = read_body(req, 2048);
    if (!body) return send_json(req, "{\"ok\":false}");
    cJSON *j = cJSON_Parse(body);
    free(body);
    if (!j) return send_json(req, "{\"ok\":false}");

    const char *agent_id = cJSON_GetStringValue(cJSON_GetObjectItem(j, "agent_id"));
    const char *source = cJSON_GetStringValue(cJSON_GetObjectItem(j, "source"));
    const char *approval_id = cJSON_GetStringValue(cJSON_GetObjectItem(j, "approval_id"));
    const char *action = cJSON_GetStringValue(cJSON_GetObjectItem(j, "action"));
    const char *payload = cJSON_GetStringValue(cJSON_GetObjectItem(j, "payload"));
    uint32_t seq = mission_state_enqueue_action(
        agent_id ? agent_id : "",
        source ? source : "",
        approval_id ? approval_id : "",
        action ? action : "ping",
        payload ? payload : "");
    cJSON_Delete(j);

    char resp[64];
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"seq\":%lu}", (unsigned long)seq);
    return send_json(req, resp);
}

static esp_err_t h_touch_inject(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char *body = read_body(req, 256);
    if (!body) return send_json(req, "{\"ok\":false}");
    cJSON *j = cJSON_Parse(body);
    free(body);
    if (j) {
        cJSON *jx = cJSON_GetObjectItem(j, "x");
        cJSON *jy = cJSON_GetObjectItem(j, "y");
        if (cJSON_IsNumber(jx) && cJSON_IsNumber(jy)) {
            ui_cockpit_handle_touch((int)jx->valuedouble, (int)jy->valuedouble);
        }
        cJSON_Delete(j);
    }
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_wifi_connect(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char *body = read_body(req, 512);
    if (!body) return send_json(req, "{\"ok\":false,\"error\":\"Empty\"}");
    cJSON *j = cJSON_Parse(body);
    free(body);
    if (!j) return send_json(req, "{\"ok\":false,\"error\":\"JSON\"}");
    const char *ssid = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ssid"));
    const char *pass = cJSON_GetStringValue(cJSON_GetObjectItem(j, "password"));
    char err_msg[64] = {0};
    esp_err_t err = wifi_portal_connect_sta(ssid, pass, err_msg, sizeof(err_msg));
    cJSON_Delete(j);

    if (err == ESP_OK) {
        wifi_portal_status_t w = {0};
        wifi_portal_get_status(&w);
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"ok\":true,\"ip\":\"%s\"}", w.sta_ip);
        return send_json(req, resp);
    }
    char resp[128];
    snprintf(resp, sizeof(resp), "{\"ok\":false,\"error\":\"%s\"}", err_msg);
    return send_json(req, resp);
}

static esp_err_t h_wifi_clear(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    wifi_portal_clear_sta();
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_wifi_saved(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char buf[1024];
    int n = wifi_portal_saved_json(buf, sizeof(buf));
    return send_json(req, n > 0 ? buf : "{\"saved\":[]}");
}

static esp_err_t h_wifi_forget(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char *body = read_body(req, 256);
    if (!body) return send_json(req, "{\"ok\":false}");
    cJSON *j = cJSON_Parse(body);
    free(body);
    if (!j) return send_json(req, "{\"ok\":false}");
    const char *ssid = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ssid"));
    esp_err_t err = wifi_portal_forget_ssid(ssid);
    cJSON_Delete(j);
    return send_json(req, err == ESP_OK ? "{\"ok\":true}" : "{\"ok\":false}");
}

static esp_err_t h_wifi_scan(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char *buf = malloc(4096);
    if (!buf) return httpd_resp_send_500(req);
    int n = wifi_portal_scan_json(buf, 4096);
    esp_err_t err = send_json(req, n > 0 ? buf : "{\"ok\":false,\"networks\":[]}");
    free(buf);
    return err;
}

static void ota_reboot_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(800));
    esp_restart();
}

static esp_err_t h_ota_upload(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    int total = req->content_len;
    if (total <= 65536 || total > 3500000) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"ok\":false,\"error\":\"Invalid firmware size\"}");
    }

    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"ok\":false,\"error\":\"No OTA partition\"}");
    }

    esp_ota_handle_t ota_hdl = 0;
    esp_err_t err = esp_ota_begin(part, total, &ota_hdl);
    if (err != ESP_OK) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"ok\":false,\"error\":\"esp_ota_begin failed\"}");
    }

    uint8_t *buf = malloc(4096);
    if (!buf) {
        esp_ota_abort(ota_hdl);
        return httpd_resp_send_500(req);
    }

    int rem = total;
    bool first = true;
    while (rem > 0) {
        int r = httpd_req_recv(req, (char *)buf, rem > 4096 ? 4096 : rem);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            free(buf);
            esp_ota_abort(ota_hdl);
            httpd_resp_set_status(req, "400 Bad Request");
            return send_json(req, "{\"ok\":false,\"error\":\"Upload interrupted\"}");
        }
        if (first) {
            first = false;
            if (buf[0] != 0xE9) {
                free(buf);
                esp_ota_abort(ota_hdl);
                httpd_resp_set_status(req, "400 Bad Request");
                return send_json(req, "{\"ok\":false,\"error\":\"Not a valid ESP32 .bin (bad magic)\"}");
            }
        }
        err = esp_ota_write(ota_hdl, buf, r);
        if (err != ESP_OK) {
            free(buf);
            esp_ota_abort(ota_hdl);
            httpd_resp_set_status(req, "500 Internal Server Error");
            return send_json(req, "{\"ok\":false,\"error\":\"esp_ota_write failed\"}");
        }
        rem -= r;
    }
    free(buf);

    err = esp_ota_end(ota_hdl);
    if (err != ESP_OK) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"ok\":false,\"error\":\"Firmware verify failed\"}");
    }
    err = esp_ota_set_boot_partition(part);
    if (err != ESP_OK) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"ok\":false,\"error\":\"Set boot partition failed\"}");
    }

    ESP_LOGI(TAG, "Wi-Fi OTA update OK (%d bytes) -> rebooting into %s", total, part->label);
    send_json(req, "{\"ok\":true,\"message\":\"OTA updated, rebooting...\"}");
    if (xTaskCreate(ota_reboot_task, "ota_reb", 2048, NULL, 5, NULL) != pdPASS) {
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }
    return ESP_OK;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static esp_err_t h_serial_get(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    const size_t cap = UART_MON_RING_SIZE;
    char *logbuf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!logbuf) logbuf = malloc(cap);
    if (!logbuf) return httpd_resp_send_500(req);

    uint32_t seq = 0;
    usb_uart_get_monitor_log(logbuf, cap, &seq);
    usb_uart_status_t us = {0};
    usb_uart_get_status(&us);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "seq", seq);
    cJSON_AddBoolToObject(root, "connected", us.connected);
    cJSON_AddStringToObject(root, "chip", us.chip_name);
    char vp[16];
    snprintf(vp, sizeof(vp), "%04X:%04X", us.vid, us.pid);
    cJSON_AddStringToObject(root, "vidpid", us.connected ? vp : "");
    cJSON_AddNumberToObject(root, "baud", us.baudrate);
    cJSON_AddNumberToObject(root, "rx", us.rx_bytes);
    cJSON_AddNumberToObject(root, "tx", us.tx_bytes);
    cJSON_AddBoolToObject(root, "paused", usb_uart_is_paused());
    cJSON_AddBoolToObject(root, "tcp_client", us.tcp_client_connected);
    cJSON_AddStringToObject(root, "log", logbuf);
    free(logbuf);

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    esp_err_t err = send_json(req, out ? out : "{\"seq\":0,\"log\":\"\"}");
    free(out);
    return err;
}

static esp_err_t h_serial_clear(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    usb_uart_clear_log();
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_serial_dtr_rts(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char *body = read_body(req, 128);
    if (body) {
        cJSON *j = cJSON_Parse(body);
        free(body);
        if (j) {
            cJSON *jd = cJSON_GetObjectItem(j, "dtr");
            cJSON *jr = cJSON_GetObjectItem(j, "rts");
            cJSON *jrst = cJSON_GetObjectItem(j, "pulse_reset");
            if (jrst && cJSON_IsTrue(jrst)) {
                usb_uart_set_dtr_rts(false, true);
                vTaskDelay(pdMS_TO_TICKS(100));
                usb_uart_set_dtr_rts(false, false);
            } else {
                usb_uart_set_dtr_rts(jd && cJSON_IsTrue(jd), jr && cJSON_IsTrue(jr));
            }
            cJSON_Delete(j);
        }
    }
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_uart_tx(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char *body = read_body(req, 16384);
    if (!body) return send_json(req, "{\"ok\":false,\"error\":\"Empty body\"}");
    cJSON *j = cJSON_Parse(body);
    free(body);
    if (!j) return send_json(req, "{\"ok\":false,\"error\":\"Bad JSON\"}");

    // 1) Raw hex control key mode (Ctrl+C/D/Z/L/O/X, Tab, Esc, Arrows, Enter)
    cJSON *rh = cJSON_GetObjectItem(j, "raw_hex");
    if (rh && cJSON_IsString(rh) && rh->valuestring[0]) {
        uint8_t raw[64];
        size_t n = 0;
        const char *p = rh->valuestring;
        while (p[0] && p[1] && n < sizeof(raw)) {
            int hi = hex_nibble(p[0]);
            int lo = hex_nibble(p[1]);
            if (hi >= 0 && lo >= 0) {
                raw[n++] = (uint8_t)((hi << 4) | lo);
                p += 2;
            } else {
                p++;
            }
        }
        cJSON_Delete(j);
        if (n == 0) return send_json(req, "{\"ok\":false,\"error\":\"Invalid raw_hex\"}");
        esp_err_t e = usb_uart_write_sync(raw, n, 1500);
        return send_json(req, e == ESP_OK ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"USB TX failed\"}");
    }

    // 2) Single or multi-line command batch mode (exact Flasher Box v1.5.0 PuTTY paste engine)
    cJSON *jt = cJSON_GetObjectItem(j, "text");
    if (!jt || !cJSON_IsString(jt)) jt = cJSON_GetObjectItem(j, "line");
    cJSON *jnl = cJSON_GetObjectItem(j, "newline");
    cJSON *jd = cJSON_GetObjectItem(j, "delay_ms");
    bool nl = !jnl || cJSON_IsTrue(jnl);
    int delay_ms = (jd && cJSON_IsNumber(jd)) ? jd->valueint : 80;
    if (delay_ms < 0) delay_ms = 0;
    if (delay_ms > 2000) delay_ms = 2000;

    if (!jt || !cJSON_IsString(jt)) {
        cJSON_Delete(j);
        return send_json(req, "{\"ok\":false,\"error\":\"Missing text\"}");
    }

    const char *src = jt->valuestring;
    size_t total = strlen(src);
    int sent_lines = 0;
    esp_err_t e = ESP_OK;

    if (total == 0 && nl) {
        e = usb_uart_write_sync((const uint8_t *)"\r\n", 2, 1000);
        sent_lines = 1;
    } else {
        size_t pos = 0;
        bool is_multiline = (strchr(src, '\n') != NULL);
        while (pos < total && e == ESP_OK) {
            size_t end = pos;
            while (end < total && src[end] != '\n') end++;
            size_t lstart = pos, lend = end;
            if (lend > lstart && src[lend - 1] == '\r') lend--;
            size_t llen = lend - lstart;
            if (llen > 0 || !is_multiline) {
                if (sent_lines > 0 && delay_ms > 0) vTaskDelay(pdMS_TO_TICKS((uint32_t)delay_ms));
                if (llen > 0) e = usb_uart_write_sync((const uint8_t *)(src + lstart), llen, 2000);
                if (e == ESP_OK && nl) e = usb_uart_write_sync((const uint8_t *)"\r\n", 2, 1000);
                sent_lines++;
            }
            pos = (end < total) ? end + 1 : total;
        }
    }
    cJSON_Delete(j);
    char resp[64];
    snprintf(resp, sizeof(resp), "{\"ok\":%s,\"lines\":%d}", e == ESP_OK ? "true" : "false", sent_lines);
    return send_json(req, resp);
}

static esp_err_t h_uart_ctrl(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char *body = read_body(req, 256);
    if (body) {
        cJSON *j = cJSON_Parse(body);
        free(body);
        if (j) {
            cJSON *op = cJSON_GetObjectItem(j, "op");
            if (op && cJSON_IsString(op)) {
                if (strcmp(op->valuestring, "clear") == 0) usb_uart_clear_log();
                else if (strcmp(op->valuestring, "pause") == 0) usb_uart_set_paused(!usb_uart_is_paused());
                else if (strcmp(op->valuestring, "baud") == 0) {
                    cJSON *b = cJSON_GetObjectItem(j, "baud");
                    if (b && cJSON_IsNumber(b)) usb_uart_set_baudrate((uint32_t)b->valuedouble);
                }
            }
            cJSON_Delete(j);
        }
    }
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_serial_baud(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_OK;
    char *body = read_body(req, 128);
    if (body) {
        cJSON *j = cJSON_Parse(body);
        free(body);
        if (j) {
            cJSON *b = cJSON_GetObjectItem(j, "baud");
            if (b && cJSON_IsNumber(b)) usb_uart_set_baudrate((uint32_t)b->valuedouble);
            cJSON_Delete(j);
        }
    }
    return send_json(req, "{\"ok\":true}");
}

esp_err_t web_server_start(void)
{
    if (s_srv) return ESP_OK;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 26;
    cfg.stack_size = 10240;
    cfg.lru_purge_enable = true;

    esp_err_t err = httpd_start(&s_srv, &cfg);
    if (err != ESP_OK) {
        s_srv = NULL;
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
        return err;
    }

    const httpd_uri_t uris[] = {
        { .uri = "/",                 .method = HTTP_GET,  .handler = h_index },
        { .uri = "/api/auth/login",   .method = HTTP_POST, .handler = h_auth_login },
        { .uri = "/api/auth/logout",  .method = HTTP_POST, .handler = h_auth_logout },
        { .uri = "/api/cache/clear",  .method = HTTP_POST, .handler = h_cache_clear },
        { .uri = "/api/diag",         .method = HTTP_GET,  .handler = h_diag },
        { .uri = "/api/state",        .method = HTTP_GET,  .handler = h_state },
        { .uri = "/api/config",       .method = HTTP_GET,  .handler = h_config_get },
        { .uri = "/api/config",       .method = HTTP_POST, .handler = h_config_post },
        { .uri = "/api/telemetry",    .method = HTTP_POST, .handler = h_telemetry },
        { .uri = "/api/actions",      .method = HTTP_GET,  .handler = h_actions_poll },
        { .uri = "/api/action",       .method = HTTP_POST, .handler = h_action_post },
        { .uri = "/api/touch",        .method = HTTP_POST, .handler = h_touch_inject },
        { .uri = "/api/serial",       .method = HTTP_GET,  .handler = h_serial_get },
        { .uri = "/api/serial/send",  .method = HTTP_POST, .handler = h_uart_tx },
        { .uri = "/api/serial/clear", .method = HTTP_POST, .handler = h_serial_clear },
        { .uri = "/api/serial/baud",  .method = HTTP_POST, .handler = h_serial_baud },
        { .uri = "/api/serial/dtr_rts", .method = HTTP_POST, .handler = h_serial_dtr_rts },
        { .uri = "/api/uart/tx",      .method = HTTP_POST, .handler = h_uart_tx },
        { .uri = "/api/uart/ctrl",    .method = HTTP_POST, .handler = h_uart_ctrl },
        { .uri = "/api/wifi/connect", .method = HTTP_POST, .handler = h_wifi_connect },
        { .uri = "/api/wifi/clear",   .method = HTTP_POST, .handler = h_wifi_clear },
        { .uri = "/api/wifi/saved",   .method = HTTP_GET,  .handler = h_wifi_saved },
        { .uri = "/api/wifi/forget",  .method = HTTP_POST, .handler = h_wifi_forget },
        { .uri = "/api/wifi/scan",    .method = HTTP_GET,  .handler = h_wifi_scan },
        { .uri = "/api/ota/upload",   .method = HTTP_POST, .handler = h_ota_upload },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(s_srv, &uris[i]);
    }
    ESP_LOGI(TAG, "Web server started on port 80 (Auth enabled)");
    return ESP_OK;
}

void web_server_stop(void)
{
    if (!s_srv) return;
    httpd_stop(s_srv);
    s_srv = NULL;
    ESP_LOGI(TAG, "Web server stopped (Display-first RAM saving)");
}

bool web_server_is_running(void)
{
    return s_srv != NULL;
}
