#include "mission_state.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "cloud_sync.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static SemaphoreHandle_t s_lock;
static mission_snapshot_t s_state;
static mission_action_t s_actions[MISSION_ACTION_Q_LEN];
static int s_action_head = 0;
static int s_action_count = 0;
static uint32_t s_action_seq = 0;

#define DISMISSED_CACHE_LEN  8
#define DISMISSED_TTL_MS     20000

typedef struct {
    char key[48];
    char action[16];
    int64_t ts_ms;
} dismissed_approval_t;

static dismissed_approval_t s_dismissed[DISMISSED_CACHE_LEN];
static int s_dismissed_head = 0;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void record_dismissed_locked(const char *approval_id, const char *agent_id, const char *action)
{
    const char *k = (approval_id && approval_id[0]) ? approval_id : agent_id;
    if (!k || !k[0]) return;
    dismissed_approval_t *slot = &s_dismissed[s_dismissed_head];
    s_dismissed_head = (s_dismissed_head + 1) % DISMISSED_CACHE_LEN;
    snprintf(slot->key, sizeof(slot->key), "%s", k);
    snprintf(slot->action, sizeof(slot->action), "%s", action ? action : "approve");
    slot->ts_ms = now_ms();
}

static const dismissed_approval_t *find_dismissed_locked(const char *approval_id, const char *agent_id)
{
    int64_t now = now_ms();
    for (int i = 0; i < DISMISSED_CACHE_LEN; i++) {
        if (!s_dismissed[i].key[0]) continue;
        if ((now - s_dismissed[i].ts_ms) > DISMISSED_TTL_MS) continue;
        if (approval_id && approval_id[0] && strcmp(s_dismissed[i].key, approval_id) == 0) {
            return &s_dismissed[i];
        }
        if ((!approval_id || !approval_id[0]) && agent_id && agent_id[0] &&
            strcmp(s_dismissed[i].key, agent_id) == 0) {
            return &s_dismissed[i];
        }
    }
    return NULL;
}

static void str_copy(char *dst, size_t dst_sz, const char *src)
{
    if (!dst || dst_sz == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, dst_sz, "%s", src);
}

const char *agent_state_to_str(agent_run_state_t st)
{
    switch (st) {
    case AGENT_THINKING:         return "THINKING";
    case AGENT_BUILDING:         return "BUILDING";
    case AGENT_RUNNING:          return "RUNNING";
    case AGENT_WAITING_APPROVAL: return "WAITING_APPROVAL";
    case AGENT_DONE:             return "DONE";
    case AGENT_ERROR:            return "ERROR";
    default:                     return "IDLE";
    }
}

agent_run_state_t agent_state_from_str(const char *s)
{
    if (!s) return AGENT_IDLE;
    char up[32] = {0};
    for (size_t i = 0; i < sizeof(up) - 1 && s[i]; i++) {
        up[i] = (char)toupper((unsigned char)s[i]);
    }
    if (strstr(up, "WAIT") || strstr(up, "APPROV") || strstr(up, "CONFIRM")) return AGENT_WAITING_APPROVAL;
    if (strstr(up, "THINK")) return AGENT_THINKING;
    if (strstr(up, "BUILD")) return AGENT_BUILDING;
    if (strstr(up, "RUN"))   return AGENT_RUNNING;
    if (strstr(up, "DONE") || strstr(up, "COMPLET")) return AGENT_DONE;
    if (strstr(up, "ERR") || strstr(up, "FAIL")) return AGENT_ERROR;
    return AGENT_IDLE;
}

static void push_log_locked(const char *line)
{
    if (!line || !line[0]) return;
    if (s_state.log_count < MISSION_LOG_LINES) {
        str_copy(s_state.logs[s_state.log_count++], MISSION_LOG_LINE_LEN, line);
    } else {
        memmove(s_state.logs[0], s_state.logs[1],
                (MISSION_LOG_LINES - 1) * MISSION_LOG_LINE_LEN);
        str_copy(s_state.logs[MISSION_LOG_LINES - 1], MISSION_LOG_LINE_LEN, line);
    }
    s_state.state_version++;
}

void mission_state_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    memset(&s_state, 0, sizeof(s_state));
    str_copy(s_state.hostname, sizeof(s_state.hostname), "ZORIN-SERVER");
    str_copy(s_state.clock_str, sizeof(s_state.clock_str), "09:41");
    str_copy(s_state.date_str, sizeof(s_state.date_str), "Waiting for Server...");
    str_copy(s_state.uptime_str, sizeof(s_state.uptime_str), "0m");
    s_state.state_version = 1;
    push_log_locked("[DECK] Zorin AI Mission Deck v3.7.2 initialized");
    push_log_locked("[DECK] Waiting for Zorin Bridge telemetry...");
}

void mission_state_push_log(const char *line)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    push_log_locked(line);
    xSemaphoreGive(s_lock);
}

void mission_state_clear_logs(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state.log_count = 0;
    s_state.svc_log_count = 0;
    s_state.state_version++;
    xSemaphoreGive(s_lock);
}

uint32_t mission_state_get_version(void)
{
    return s_state.state_version;
}

void mission_state_get_snapshot(mission_snapshot_t *out)
{
    if (!out) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(out, &s_state, sizeof(*out));
    int64_t age = now_ms() - s_state.last_rx_ms;
    if (s_state.last_rx_ms == 0 || age > 15000) {
        out->connected = false;
    }
    xSemaphoreGive(s_lock);
}

bool mission_state_apply_telemetry_json(const char *json_str, char *err_buf, size_t err_len)
{
    cJSON *root = cJSON_Parse(json_str);
    if (!root) {
        str_copy(err_buf, err_len, "Invalid JSON");
        return false;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state.connected = true;
    s_state.last_rx_ms = now_ms();

    cJSON *sys = cJSON_GetObjectItem(root, "system");
    if (cJSON_IsObject(sys)) {
        cJSON *it;
        if ((it = cJSON_GetObjectItem(sys, "hostname")) && cJSON_IsString(it))
            str_copy(s_state.hostname, sizeof(s_state.hostname), it->valuestring);
        if ((it = cJSON_GetObjectItem(sys, "clock")) && cJSON_IsString(it))
            str_copy(s_state.clock_str, sizeof(s_state.clock_str), it->valuestring);
        if ((it = cJSON_GetObjectItem(sys, "date")) && cJSON_IsString(it))
            str_copy(s_state.date_str, sizeof(s_state.date_str), it->valuestring);
        if ((it = cJSON_GetObjectItem(sys, "uptime")) && cJSON_IsString(it))
            str_copy(s_state.uptime_str, sizeof(s_state.uptime_str), it->valuestring);
        if ((it = cJSON_GetObjectItem(sys, "ip")) && cJSON_IsString(it))
            str_copy(s_state.ip_addr, sizeof(s_state.ip_addr), it->valuestring);

        if ((it = cJSON_GetObjectItem(sys, "cpu_pct")) && cJSON_IsNumber(it)) {
            s_state.cpu_pct = (float)it->valuedouble;
            int v = (int)(s_state.cpu_pct + 0.5f);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            if (s_state.cpu_hist_count < MISSION_CPU_HIST_LEN) {
                s_state.cpu_hist[s_state.cpu_hist_count++] = (uint8_t)v;
            } else {
                memmove(&s_state.cpu_hist[0], &s_state.cpu_hist[1], MISSION_CPU_HIST_LEN - 1);
                s_state.cpu_hist[MISSION_CPU_HIST_LEN - 1] = (uint8_t)v;
            }
        }
        if ((it = cJSON_GetObjectItem(sys, "cpu_temp")) && cJSON_IsNumber(it))
            s_state.cpu_temp_c = (float)it->valuedouble;
        if ((it = cJSON_GetObjectItem(sys, "load_1m")) && cJSON_IsNumber(it))
            s_state.load_1m = (float)it->valuedouble;
        if ((it = cJSON_GetObjectItem(sys, "ram_used_gb")) && cJSON_IsNumber(it))
            s_state.ram_used_gb = (float)it->valuedouble;
        if ((it = cJSON_GetObjectItem(sys, "ram_total_gb")) && cJSON_IsNumber(it))
            s_state.ram_total_gb = (float)it->valuedouble;
        if ((it = cJSON_GetObjectItem(sys, "ram_pct")) && cJSON_IsNumber(it))
            s_state.ram_pct = (float)it->valuedouble;
        if ((it = cJSON_GetObjectItem(sys, "disk_used_gb")) && cJSON_IsNumber(it))
            s_state.disk_used_gb = (float)it->valuedouble;
        if ((it = cJSON_GetObjectItem(sys, "disk_total_gb")) && cJSON_IsNumber(it))
            s_state.disk_total_gb = (float)it->valuedouble;
        if ((it = cJSON_GetObjectItem(sys, "disk_pct")) && cJSON_IsNumber(it))
            s_state.disk_pct = (float)it->valuedouble;
        if ((it = cJSON_GetObjectItem(sys, "net_rx_kbps")) && cJSON_IsNumber(it))
            s_state.net_rx_kbps = (float)it->valuedouble;
        if ((it = cJSON_GetObjectItem(sys, "net_tx_kbps")) && cJSON_IsNumber(it))
            s_state.net_tx_kbps = (float)it->valuedouble;
    }

    cJSON *svcs = cJSON_GetObjectItem(root, "services");
    if (cJSON_IsArray(svcs)) {
        int n = 0;
        cJSON *el = NULL;
        cJSON_ArrayForEach(el, svcs) {
            if (n >= MISSION_MAX_SERVICES) break;
            if (!cJSON_IsObject(el)) continue;
            zorin_service_t *dst = &s_state.services[n++];
            memset(dst, 0, sizeof(*dst));
            cJSON *it;
            if ((it = cJSON_GetObjectItem(el, "name")) && cJSON_IsString(it))
                str_copy(dst->name, sizeof(dst->name), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "status")) && cJSON_IsString(it))
                str_copy(dst->status, sizeof(dst->status), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "detail")) && cJSON_IsString(it))
                str_copy(dst->detail, sizeof(dst->detail), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "active")) && cJSON_IsBool(it))
                dst->active = cJSON_IsTrue(it);
        }
        s_state.service_count = n;
    }

    cJSON *scheds = cJSON_GetObjectItem(root, "schedule");
    if (cJSON_IsArray(scheds)) {
        int n = 0;
        cJSON *el = NULL;
        cJSON_ArrayForEach(el, scheds) {
            if (n >= MISSION_MAX_SCHEDULES) break;
            if (!cJSON_IsObject(el)) continue;
            zorin_schedule_t *dst = &s_state.schedules[n++];
            memset(dst, 0, sizeof(*dst));
            cJSON *it;
            if ((it = cJSON_GetObjectItem(el, "time")) && cJSON_IsString(it))
                str_copy(dst->time_str, sizeof(dst->time_str), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "title")) && cJSON_IsString(it))
                str_copy(dst->title, sizeof(dst->title), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "tag")) && cJSON_IsString(it))
                str_copy(dst->tag, sizeof(dst->tag), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "highlight")) && cJSON_IsBool(it))
                dst->highlight = cJSON_IsTrue(it);
            dst->enabled = true;
            if ((it = cJSON_GetObjectItem(el, "enabled")) && cJSON_IsBool(it))
                dst->enabled = cJSON_IsTrue(it);
        }
        s_state.schedule_count = n;
    }

    cJSON *agents = cJSON_GetObjectItem(root, "agents");
    if (cJSON_IsArray(agents)) {
        int n = 0;
        cJSON *el = NULL;
        cJSON_ArrayForEach(el, agents) {
            if (n >= MISSION_MAX_AGENTS) break;
            if (!cJSON_IsObject(el)) continue;
            ai_agent_info_t *dst = &s_state.agents[n++];
            memset(dst, 0, sizeof(*dst));
            cJSON *it;
            if ((it = cJSON_GetObjectItem(el, "id")) && cJSON_IsString(it))
                str_copy(dst->id, sizeof(dst->id), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "source")) && cJSON_IsString(it))
                str_copy(dst->source, sizeof(dst->source), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "title")) && cJSON_IsString(it))
                str_copy(dst->title, sizeof(dst->title), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "model")) && cJSON_IsString(it))
                str_copy(dst->model, sizeof(dst->model), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "state")) && cJSON_IsString(it))
                dst->state = agent_state_from_str(it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "focus")) && cJSON_IsString(it))
                str_copy(dst->focus, sizeof(dst->focus), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "elapsed_sec")) && cJSON_IsNumber(it))
                dst->elapsed_sec = (uint32_t)it->valuedouble;
            if ((it = cJSON_GetObjectItem(el, "prompt_title")) && cJSON_IsString(it))
                str_copy(dst->prompt_title, sizeof(dst->prompt_title), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "prompt_detail")) && cJSON_IsString(it))
                str_copy(dst->prompt_detail, sizeof(dst->prompt_detail), it->valuestring);
            if ((it = cJSON_GetObjectItem(el, "approval_id")) && cJSON_IsString(it))
                str_copy(dst->approval_id, sizeof(dst->approval_id), it->valuestring);

            // Prevent double-popup: suppress recently acted-on approval_id for 20s
            if (dst->state == AGENT_WAITING_APPROVAL) {
                const dismissed_approval_t *dm = find_dismissed_locked(dst->approval_id, dst->id);
                if (dm) {
                    dst->state = (strcmp(dm->action, "approve") == 0) ? AGENT_RUNNING : AGENT_IDLE;
                    dst->prompt_title[0] = '\0';
                    dst->prompt_detail[0] = '\0';
                }
            }
        }
        s_state.agent_count = n;
    }

    cJSON *logs = cJSON_GetObjectItem(root, "logs");
    if (cJSON_IsArray(logs)) {
        cJSON *el = NULL;
        cJSON_ArrayForEach(el, logs) {
            if (cJSON_IsString(el)) push_log_locked(el->valuestring);
        }
    }

    cJSON *slog = cJSON_GetObjectItem(root, "service_log");
    if (cJSON_IsObject(slog)) {
        cJSON *sn = cJSON_GetObjectItem(slog, "name");
        cJSON *sl = cJSON_GetObjectItem(slog, "lines");
        if (sn && cJSON_IsString(sn)) {
            str_copy(s_state.svc_log_name, sizeof(s_state.svc_log_name), sn->valuestring);
            s_state.svc_log_count = 0;
            if (sl && cJSON_IsArray(sl)) {
                cJSON *el = NULL;
                cJSON_ArrayForEach(el, sl) {
                    if (s_state.svc_log_count >= 8) break;
                    if (cJSON_IsString(el)) {
                        str_copy(s_state.svc_log_lines[s_state.svc_log_count++], 96, el->valuestring);
                    }
                }
            }
        }
    }

    s_state.state_version++;
    xSemaphoreGive(s_lock);
    cJSON_Delete(root);
    return true;
}

uint32_t mission_state_enqueue_action(const char *agent_id,
                                      const char *source,
                                      const char *approval_id,
                                      const char *action,
                                      const char *payload)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_action_seq++;
    mission_action_t *slot = &s_actions[s_action_head];
    s_action_head = (s_action_head + 1) % MISSION_ACTION_Q_LEN;
    if (s_action_count < MISSION_ACTION_Q_LEN) s_action_count++;

    memset(slot, 0, sizeof(*slot));
    slot->seq = s_action_seq;
    str_copy(slot->agent_id, sizeof(slot->agent_id), agent_id);
    str_copy(slot->source, sizeof(slot->source), source);
    str_copy(slot->approval_id, sizeof(slot->approval_id), approval_id);
    str_copy(slot->action, sizeof(slot->action), action);
    str_copy(slot->payload, sizeof(slot->payload), payload);
    slot->ts_ms = now_ms();

    // Record approval_id in 20s dismissed cache so next telemetry poll never re-triggers popup
    if (action && (strcmp(action, "approve") == 0 || strcmp(action, "reject") == 0 || strcmp(action, "stop") == 0)) {
        record_dismissed_locked(approval_id, agent_id, action);
    }

    // Optimistically toggle schedule item locally so UI responds immediately
    if (action && strcmp(action, "sched_toggle") == 0 && payload && payload[0]) {
        int sidx = atoi(payload);
        if (sidx >= 0 && sidx < s_state.schedule_count) {
            s_state.schedules[sidx].enabled = !s_state.schedules[sidx].enabled;
        }
    }

    // Optimistically clear waiting state locally so UI responds instantly
    if (agent_id && agent_id[0]) {
        for (int i = 0; i < s_state.agent_count; i++) {
            if (strcmp(s_state.agents[i].id, agent_id) == 0) {
                if (strcmp(action, "approve") == 0) {
                    s_state.agents[i].state = AGENT_RUNNING;
                    str_copy(s_state.agents[i].focus, sizeof(s_state.agents[i].focus), "Approved from Mimo 720s Deck");
                } else if (strcmp(action, "reject") == 0) {
                    s_state.agents[i].state = AGENT_IDLE;
                    str_copy(s_state.agents[i].focus, sizeof(s_state.agents[i].focus), "Rejected from Mimo 720s Deck");
                } else if (strcmp(action, "stop") == 0) {
                    s_state.agents[i].state = AGENT_IDLE;
                    str_copy(s_state.agents[i].focus, sizeof(s_state.agents[i].focus), "Stop command sent");
                }
                s_state.agents[i].prompt_title[0] = '\0';
                s_state.agents[i].prompt_detail[0] = '\0';
                break;
            }
        }
    }

    char log_msg[96];
    snprintf(log_msg, sizeof(log_msg), "[ACTION #%lu] %s -> %s (%s)",
             (unsigned long)slot->seq,
             slot->action,
             slot->source[0] ? slot->source : "DECK",
             slot->agent_id[0] ? slot->agent_id : "-");
    push_log_locked(log_msg);

    uint32_t seq = slot->seq;
    xSemaphoreGive(s_lock);

    // Also forward over Cloudflare Relay if Cloud Mode is enabled
    cloud_sync_notify_action(agent_id, source, approval_id, action, payload);
    return seq;
}

int mission_state_poll_actions_json(uint32_t since_seq, char *buf, size_t max_len)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(root, "actions");

    xSemaphoreTake(s_lock, portMAX_DELAY);
    cJSON_AddNumberToObject(root, "latest_seq", s_action_seq);
    int start = (s_action_head - s_action_count + MISSION_ACTION_Q_LEN) % MISSION_ACTION_Q_LEN;
    for (int i = 0; i < s_action_count; i++) {
        int idx = (start + i) % MISSION_ACTION_Q_LEN;
        const mission_action_t *a = &s_actions[idx];
        if (a->seq <= since_seq) continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "seq", a->seq);
        cJSON_AddStringToObject(o, "agent_id", a->agent_id);
        cJSON_AddStringToObject(o, "source", a->source);
        cJSON_AddStringToObject(o, "approval_id", a->approval_id);
        cJSON_AddStringToObject(o, "action", a->action);
        cJSON_AddStringToObject(o, "payload", a->payload);
        cJSON_AddItemToArray(arr, o);
    }
    xSemaphoreGive(s_lock);

    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!s) return -1;
    int len = snprintf(buf, max_len, "%s", s);
    free(s);
    return len;
}

int mission_state_to_json(char *buf, size_t max_len)
{
    mission_snapshot_t *snap = calloc(1, sizeof(mission_snapshot_t));
    if (!snap) return -1;
    mission_state_get_snapshot(snap);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "connected", snap->connected);
    cJSON_AddNumberToObject(root, "version", snap->state_version);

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
    cJSON_AddNumberToObject(sys, "net_rx_kbps", snap->net_rx_kbps);
    cJSON_AddNumberToObject(sys, "net_tx_kbps", snap->net_tx_kbps);

    cJSON *svcs = cJSON_AddArrayToObject(root, "services");
    for (int i = 0; i < snap->service_count; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", snap->services[i].name);
        cJSON_AddStringToObject(o, "status", snap->services[i].status);
        cJSON_AddStringToObject(o, "detail", snap->services[i].detail);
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
        cJSON_AddBoolToObject(o, "enabled", snap->schedules[i].enabled);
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
        cJSON_AddNumberToObject(o, "elapsed_sec", snap->agents[i].elapsed_sec);
        cJSON_AddStringToObject(o, "prompt_title", snap->agents[i].prompt_title);
        cJSON_AddStringToObject(o, "prompt_detail", snap->agents[i].prompt_detail);
        cJSON_AddStringToObject(o, "approval_id", snap->agents[i].approval_id);
        cJSON_AddItemToArray(agents, o);
    }

    cJSON *logs = cJSON_AddArrayToObject(root, "logs");
    for (int i = 0; i < snap->log_count; i++) {
        cJSON_AddItemToArray(logs, cJSON_CreateString(snap->logs[i]));
    }

    free(snap);
    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!s) return -1;
    int len = snprintf(buf, max_len, "%s", s);
    free(s);
    return len;
}
