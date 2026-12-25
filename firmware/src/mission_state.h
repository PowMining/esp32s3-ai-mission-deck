#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MISSION_MAX_SERVICES   10
#define MISSION_MAX_SCHEDULES   6
#define MISSION_MAX_AGENTS      8
#define MISSION_CPU_HIST_LEN   32
#define MISSION_LOG_LINES      24
#define MISSION_LOG_LINE_LEN   96
#define MISSION_ACTION_Q_LEN   16

typedef enum {
    AGENT_IDLE = 0,
    AGENT_THINKING,
    AGENT_BUILDING,
    AGENT_RUNNING,
    AGENT_WAITING_APPROVAL,
    AGENT_DONE,
    AGENT_ERROR
} agent_run_state_t;

typedef struct {
    char name[24];
    char status[16];
    char detail[24];
    bool active;
} zorin_service_t;

typedef struct {
    char time_str[16];
    char title[56];
    char tag[16];
    bool highlight;
    bool enabled;
} zorin_schedule_t;

typedef struct {
    char id[40];
    char source[16];       // "OPENCODE" | "ANTIGRAVITY"
    char title[48];
    char model[24];
    agent_run_state_t state;
    char focus[96];
    uint32_t elapsed_sec;
    char prompt_title[80];
    char prompt_detail[256];
    char approval_id[40];
} ai_agent_info_t;

typedef struct {
    bool connected;
    int64_t last_rx_ms;
    char hostname[32];
    char clock_str[12];
    char date_str[28];
    char uptime_str[28];
    char ip_addr[24];

    float cpu_pct;
    float cpu_temp_c;
    float load_1m;
    uint8_t cpu_hist[MISSION_CPU_HIST_LEN];
    uint8_t cpu_hist_count;

    float ram_used_gb;
    float ram_total_gb;
    float ram_pct;

    float disk_used_gb;
    float disk_total_gb;
    float disk_pct;

    float net_rx_kbps;
    float net_tx_kbps;

    int service_count;
    zorin_service_t services[MISSION_MAX_SERVICES];

    int schedule_count;
    zorin_schedule_t schedules[MISSION_MAX_SCHEDULES];

    int agent_count;
    ai_agent_info_t agents[MISSION_MAX_AGENTS];

    int log_count;
    char logs[MISSION_LOG_LINES][MISSION_LOG_LINE_LEN];

    char svc_log_name[24];
    int svc_log_count;
    char svc_log_lines[8][96];

    uint32_t state_version;
} mission_snapshot_t;

typedef struct {
    uint32_t seq;
    char agent_id[40];
    char source[16];
    char approval_id[40];
    char action[24];       // "approve" | "reject" | "stop" | "focus" | "macro"
    char payload[64];
    int64_t ts_ms;
} mission_action_t;

void mission_state_init(void);
void mission_state_get_snapshot(mission_snapshot_t *out);
void mission_state_build_preview(mission_snapshot_t *out, const char *server_label);
void mission_state_trigger_demo_alert(bool enable);
bool mission_state_has_demo_alert(void);
uint32_t mission_state_get_version(void);
bool mission_state_apply_telemetry_json(const char *json_str, char *err_buf, size_t err_len);
void mission_state_push_log(const char *line);

uint32_t mission_state_enqueue_action(const char *agent_id,
                                      const char *source,
                                      const char *approval_id,
                                      const char *action,
                                      const char *payload);
int mission_state_poll_actions_json(uint32_t since_seq, char *buf, size_t max_len);
int mission_state_to_json(char *buf, size_t max_len);

const char *agent_state_to_str(agent_run_state_t st);
agent_run_state_t agent_state_from_str(const char *s);
