#include "web_server.h"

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
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mimo_usb_host.h"
#include "mission_state.h"
#include "ui_cockpit.h"
#include "usb_uart_bridge.h"
#include "usbip_server.h"
#include "web_ui.h"
#include "wifi_portal.h"

static const char *TAG = "web_srv";
static httpd_handle_t s_srv = NULL;

static esp_err_t send_json(httpd_req_t *req, const char *json)
{
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_sendstr(req, json);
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

static esp_err_t h_index(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, WEB_UI_HTML, strlen(WEB_UI_HTML));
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
    deck_config_t cfg;
    deck_config_get(&cfg);
    mission_snapshot_t *snap = calloc(1, sizeof(mission_snapshot_t));
    if (!snap) return httpd_resp_send_500(req);
    mission_state_get_snapshot(snap);
    bool is_preview = false;

    cJSON *root = snapshot_to_cjson(snap, is_preview);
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
    cJSON_AddNumberToObject(jb, "heap_int_free", (double)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(jb, "heap_psram_free", (double)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    usbip_status_t ip = {0};
    usbip_get_status(&ip);
    cJSON *jip = cJSON_AddObjectToObject(root, "usbip");
    cJSON_AddBoolToObject(jip, "exported", ip.device_exported);
    cJSON_AddBoolToObject(jip, "attached", ip.client_attached);
    cJSON_AddBoolToObject(jip, "remote_online", ip.remote_tunnel_online);
    cJSON_AddBoolToObject(jip, "usbip_force", cfg.usbip_force);
    char hexbuf[16];
    snprintf(hexbuf, sizeof(hexbuf), "%04X:%04X", ip.vid, ip.pid);
    cJSON_AddStringToObject(jip, "vidpid", ip.device_exported ? hexbuf : "");
    snprintf(hexbuf, sizeof(hexbuf), "1-%u", (unsigned)ip.dev_addr);
    cJSON_AddStringToObject(jip, "busid", ip.device_exported ? hexbuf : "");
    cJSON_AddNumberToObject(jip, "vid", ip.vid);
    cJSON_AddNumberToObject(jip, "pid", ip.pid);
    cJSON_AddNumberToObject(jip, "urbs", ip.urbs_handled);

    usb_uart_status_t us = {0};
    usb_uart_get_status(&us);
    cJSON *ju = cJSON_AddObjectToObject(root, "uart");
    cJSON_AddBoolToObject(ju, "connected", us.connected);
    cJSON_AddStringToObject(ju, "chip", us.chip_name);
    snprintf(hexbuf, sizeof(hexbuf), "%04X:%04X", us.vid, us.pid);
    cJSON_AddStringToObject(ju, "vidpid", us.connected ? hexbuf : "");
    cJSON_AddNumberToObject(ju, "baudrate", us.baudrate);
    cJSON_AddNumberToObject(ju, "rx_bytes", us.rx_bytes);
    cJSON_AddNumberToObject(ju, "tx_bytes", us.tx_bytes);
    cJSON_AddBoolToObject(ju, "paused", usb_uart_is_paused());
    cJSON_AddBoolToObject(ju, "tcp_client", us.tcp_client_connected);
    cJSON *ulines = cJSON_AddArrayToObject(ju, "lines");
    char (*uvis)[UART_LOG_LINE_LEN] = heap_caps_malloc(24 * UART_LOG_LINE_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (uvis) {
        int n = usb_uart_copy_recent_lines(uvis, 24);
        for (int i = 0; i < n; i++) {
            cJSON_AddItemToArray(ulines, cJSON_CreateString(uvis[i]));
        }
        free(uvis);
    }

    char cfg_buf[768];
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
    mimo_usb_status_t m = {0};
    mimo_usb_get_status(&m);
    battery_status_t b = {0};
    battery_mon_get_status(&b);
    bool ble_conn = false, ble_act = false;
    char ble_name[32] = {0};
    ble_battery_get_status(&ble_conn, &ble_act, ble_name, sizeof(ble_name));
    char buf[256];
    snprintf(buf, sizeof(buf),
             "{\"ver\":\"%s\",\"dl\":%d,\"tch\":%d,\"blk\":%d,\"fr\":%lu,\"int\":%u,\"psram\":%u,\"batt\":%d,\"mv\":%d,\"esp_t\":%.1f,\"ble_on\":%d,\"ble\":\"%s\"}",
             DECK_FW_VERSION,
             m.display_connected ? 1 : 0,
             m.touch_connected ? 1 : 0,
             m.display_blanked ? 1 : 0,
             (unsigned long)m.frames_sent,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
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
    char buf[768];
    deck_config_to_json(buf, sizeof(buf), true);
    return send_json(req, buf);
}

static esp_err_t h_config_post(httpd_req_t *req)
{
    char *body = read_body(req, 2048);
    if (!body) return send_json(req, "{\"ok\":false,\"error\":\"Empty\"}");
    cJSON *j = cJSON_Parse(body);
    free(body);
    if (!j) return send_json(req, "{\"ok\":false,\"error\":\"Bad JSON\"}");

    deck_config_t cfg;
    deck_config_get(&cfg);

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
    if ((it = cJSON_GetObjectItem(j, "usbip_force")) && cJSON_IsBool(it))
        cfg.usbip_force = cJSON_IsTrue(it);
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
    return send_json(req, err == ESP_OK ? "{\"ok\":true}" : "{\"ok\":false}");
}

static esp_err_t h_demo_alert(httpd_req_t *req)
{
    return send_json(req, "{\"ok\":true}");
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
    wifi_portal_clear_sta();
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_wifi_saved(httpd_req_t *req)
{
    char buf[1024];
    int n = wifi_portal_saved_json(buf, sizeof(buf));
    return send_json(req, n > 0 ? buf : "{\"saved\":[]}");
}

static esp_err_t h_wifi_forget(httpd_req_t *req)
{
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

static esp_err_t h_uart_tx(httpd_req_t *req)
{
    char *body = read_body(req, 256);
    if (body) {
        cJSON *j = cJSON_Parse(body);
        free(body);
        if (j) {
            cJSON *it = cJSON_GetObjectItem(j, "line");
            if (it && cJSON_IsString(it)) {
                usb_uart_send_line(it->valuestring);
            }
            cJSON_Delete(j);
        }
    }
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_uart_ctrl(httpd_req_t *req)
{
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

static esp_err_t h_usb_mode(httpd_req_t *req)
{
    char *body = read_body(req, 128);
    deck_config_t cfg;
    deck_config_get(&cfg);
    if (body) {
        cJSON *j = cJSON_Parse(body);
        free(body);
        if (j) {
            cJSON *it = cJSON_GetObjectItem(j, "usbip_force");
            if (it && cJSON_IsBool(it)) cfg.usbip_force = cJSON_IsTrue(it);
            else cfg.usbip_force = !cfg.usbip_force;
            cJSON_Delete(j);
        }
    } else {
        cfg.usbip_force = !cfg.usbip_force;
    }
    deck_config_save(&cfg);
    return send_json(req, cfg.usbip_force ? "{\"ok\":true,\"usbip_force\":true}" : "{\"ok\":true,\"usbip_force\":false}");
}

esp_err_t web_server_start(void)
{
    if (s_srv) return ESP_OK;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 24;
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
        { .uri = "/api/diag",         .method = HTTP_GET,  .handler = h_diag },
        { .uri = "/api/state",        .method = HTTP_GET,  .handler = h_state },
        { .uri = "/api/config",       .method = HTTP_GET,  .handler = h_config_get },
        { .uri = "/api/config",       .method = HTTP_POST, .handler = h_config_post },
        { .uri = "/api/demo/alert",   .method = HTTP_POST, .handler = h_demo_alert },
        { .uri = "/api/telemetry",    .method = HTTP_POST, .handler = h_telemetry },
        { .uri = "/api/actions",      .method = HTTP_GET,  .handler = h_actions_poll },
        { .uri = "/api/action",       .method = HTTP_POST, .handler = h_action_post },
        { .uri = "/api/touch",        .method = HTTP_POST, .handler = h_touch_inject },
        { .uri = "/api/uart/tx",      .method = HTTP_POST, .handler = h_uart_tx },
        { .uri = "/api/uart/ctrl",    .method = HTTP_POST, .handler = h_uart_ctrl },
        { .uri = "/api/usb/mode",     .method = HTTP_POST, .handler = h_usb_mode },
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
    ESP_LOGI(TAG, "Web server started on port 80");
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
