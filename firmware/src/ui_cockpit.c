#include "ui_cockpit.h"

#include <stdio.h>
#include <string.h>

#include "battery_mon.h"
#include "ble_battery.h"
#include "cloud_sync.h"
#include "deck_config.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "mimo_usb_host.h"
#include "mission_state.h"
#include "remote_term.h"
#include "ui_framebuffer.h"
#include "usb_uart_bridge.h"
#include "web_server.h"
#include "wifi_portal.h"

static const char *TAG = "ui_cockpit";

static ui_tab_t s_tab = UI_TAB_OVERVIEW;
static bool s_dimmed = false;
static bool s_font_menu_open = false;
static bool s_web_forced = false;
static bool s_term_hide_dock = true;
static bool s_vkbd_open = false;
static bool s_vkbd_shift = false;
static bool s_ip_modal_open = false;
static char s_ip_edit[32] = {0};
static volatile bool s_force_full_redraw = false;
static int s_selected_svc = -1;
static int64_t s_last_activity_ms = 0;
static char s_boot_toast[80] = {0};
static int64_t s_boot_toast_until_ms = 0;
static int s_mouse_x = UI_WIDTH / 2;
static int s_mouse_y = UI_HEIGHT / 2;
static uint8_t s_mouse_prev_btn = 0;
static int64_t s_mouse_active_until_ms = 0;
// Allocated in PSRAM in ui_cockpit_init() to free +12 KB of internal DRAM!
static mission_snapshot_t *s_render_snap_p = NULL;
static mission_snapshot_t *s_touch_snap_p = NULL;
static char (*s_term_vis)[REMOTE_TERM_LINE_LEN] = NULL;
#define s_render_snap (*s_render_snap_p)
#define s_touch_snap  (*s_touch_snap_p)

static bool hit(int tx, int ty, int x, int y, int w, int h)
{
    return tx >= x && tx < (x + w) && ty >= y && ty < (y + h);
}

static void state_colors(agent_run_state_t st, uint16_t *bg, uint16_t *fg, const char **lbl)
{
    switch (st) {
    case AGENT_WAITING_APPROVAL:
        *bg = COL_ORANGE_DK; *fg = COL_ORANGE; *lbl = "APPROVAL"; break;
    case AGENT_THINKING:
        *bg = COL_PURPLE_DK; *fg = COL_PURPLE; *lbl = "THINKING"; break;
    case AGENT_BUILDING:
        *bg = COL_BLUE_DK; *fg = COL_BLUE; *lbl = "BUILDING"; break;
    case AGENT_RUNNING:
        *bg = COL_GREEN_DK; *fg = COL_GREEN; *lbl = "RUNNING"; break;
    case AGENT_DONE:
        *bg = COL_SURFACE2; *fg = COL_GREEN; *lbl = "DONE"; break;
    case AGENT_ERROR:
        *bg = COL_RED_DK; *fg = COL_RED; *lbl = "ERROR"; break;
    default:
        *bg = COL_SURFACE2; *fg = COL_MUTED; *lbl = "IDLE"; break;
    }
}

static const ai_agent_info_t *find_waiting_agent(const mission_snapshot_t *snap)
{
    for (int i = 0; i < snap->agent_count; i++) {
        if (snap->agents[i].state == AGENT_WAITING_APPROVAL) {
            return &snap->agents[i];
        }
    }
    return NULL;
}

static void get_effective_snapshot(mission_snapshot_t *snap, bool *is_preview)
{
    mission_state_get_snapshot(snap);
    if (is_preview) *is_preview = false;
}

void ui_cockpit_init(void)
{
    if (!s_render_snap_p) {
        s_render_snap_p = heap_caps_calloc(1, sizeof(mission_snapshot_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_render_snap_p) s_render_snap_p = calloc(1, sizeof(mission_snapshot_t));
    }
    if (!s_touch_snap_p) {
        s_touch_snap_p = heap_caps_calloc(1, sizeof(mission_snapshot_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_touch_snap_p) s_touch_snap_p = calloc(1, sizeof(mission_snapshot_t));
    }
    if (!s_term_vis) {
        s_term_vis = heap_caps_calloc(20, REMOTE_TERM_LINE_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_term_vis) s_term_vis = calloc(20, REMOTE_TERM_LINE_LEN);
    }
    s_tab = UI_TAB_OVERVIEW;
    s_dimmed = false;
    s_term_hide_dock = true;
    s_vkbd_open = false;
    s_vkbd_shift = false;
    s_last_activity_ms = esp_timer_get_time() / 1000;
}

bool ui_cockpit_is_dimmed(void)
{
    return s_dimmed;
}

bool ui_cockpit_web_forced(void)
{
    return s_web_forced;
}

bool ui_cockpit_is_term_tab(void)
{
    return (s_tab == UI_TAB_UART);
}

bool ui_cockpit_consume_full_redraw(void)
{
    bool v = s_force_full_redraw;
    s_force_full_redraw = false;
    return v;
}

static void show_boot_toast(const char *msg, int dur_ms)
{
    snprintf(s_boot_toast, sizeof(s_boot_toast), "%s", msg ? msg : "");
    s_boot_toast_until_ms = (esp_timer_get_time() / 1000) + dur_ms;
}

void ui_cockpit_handle_boot_btn(int event_type)
{
    s_last_activity_ms = esp_timer_get_time() / 1000;
    if (s_dimmed) {
        s_dimmed = false;
        mimo_usb_set_blank(false);
        s_force_full_redraw = true;
        show_boot_toast("Display Awake", 1500);
        return;
    }

    if (event_type == 1) {
        s_selected_svc = -1;
        s_font_menu_open = false;
        s_ip_modal_open = false;
        s_vkbd_open = false;
        s_tab = (ui_tab_t)(((int)s_tab + 1) % 5);
        if (s_tab == UI_TAB_UART) s_term_hide_dock = true;
        static const char *TNAME[5] = {"Overview", "Agents", "Services", "Terminal", "Settings"};
        char msg[48];
        snprintf(msg, sizeof(msg), "BOOT -> Tab: %s", TNAME[(int)s_tab]);
        show_boot_toast(msg, 1800);
        ESP_LOGI(TAG, "BOOT short click -> tab %s", TNAME[(int)s_tab]);
    } else if (event_type == 2) {
        s_web_forced = true;
        if (!web_server_is_running()) {
            web_server_start();
        }
        wifi_portal_status_t w;
        wifi_portal_get_status(&w);
        char msg[64];
        snprintf(msg, sizeof(msg), "BOOT 5s -> Web: ON (%s)", w.sta_connected ? w.sta_ip : w.ap_ip);
        show_boot_toast(msg, 5000);
        ESP_LOGI(TAG, "BOOT 5s hold -> Web Server forced ON");
    } else if (event_type == 3) {
        wifi_portal_force_ap_on();
        s_web_forced = true;
        if (!web_server_is_running()) {
            web_server_start();
        }
        wifi_portal_status_t w;
        wifi_portal_get_status(&w);
        char msg[80];
        snprintf(msg, sizeof(msg), "BOOT 10s -> AP ON: %.24s (192.168.4.1)", w.ap_ssid);
        show_boot_toast(msg, 6000);
        ESP_LOGI(TAG, "BOOT 10s hold -> SoftAP forced ON + Web ON");
    }
}

static void draw_battery_widget(int x, int y, const battery_status_t *b)
{
    if (!b || !b->present) return;
    uint16_t col = COL_GREEN;
    if (b->percent <= 15) col = COL_RED;
    else if (b->percent <= 30) col = COL_ORANGE;

    // Apple-style battery outline (26x14) + positive nub
    ui_fb_draw_round_rect(x, y + 1, 26, 14, 3, COL_MUTED);
    ui_fb_fill_rect(x + 26, y + 5, 2, 6, COL_MUTED);
    int fill_w = (22 * (int)b->percent) / 100;
    if (fill_w < 2 && b->percent > 0) fill_w = 2;
    if (fill_w > 0) {
        ui_fb_fill_round_rect(x + 2, y + 3, fill_w, 10, 2, col);
    }
    char pct[8];
    snprintf(pct, sizeof(pct), "%u%%", (unsigned)b->percent);
    ui_fb_draw_text(x + 32, y + 2, pct, col, 1, 5);
}

static void draw_top_bar(const mission_snapshot_t *snap, bool is_preview,
                         const wifi_portal_status_t *wifi, const deck_config_t *cfg)
{
    ui_fb_fill_rect(0, 0, UI_WIDTH, 44, COL_SURFACE);
    ui_fb_fill_rect(0, 43, UI_WIDTH, 1, COL_BORDER);

    // Cloud or LAN icon + Hostname
    ui_fb_draw_icon16(14, 14, cfg->cloud_mode ? ICON_CLOUD : ICON_SERVER,
                      snap->connected ? COL_GREEN : COL_BLUE);
    ui_fb_draw_text(38, 14, snap->hostname[0] ? snap->hostname : "Mission Deck", COL_TEXT, 2, 13);

    // LIVE / PREVIEW / OFFLINE status pill
    if (snap->connected) {
        ui_fb_fill_round_rect(256, 10, 68, 24, 12, COL_GREEN_DK);
        ui_fb_fill_circle(268, 22, 4, COL_GREEN);
        ui_fb_draw_text_centered(274, 10, 48, 24, "LIVE", COL_GREEN, 1);
    } else if (is_preview) {
        ui_fb_fill_round_rect(256, 10, 86, 24, 12, COL_BLUE_DK);
        ui_fb_fill_circle(268, 22, 4, COL_BLUE);
        ui_fb_draw_text_centered(274, 10, 66, 24, "PREVIEW", COL_BLUE, 1);
    } else {
        ui_fb_fill_round_rect(256, 10, 86, 24, 12, COL_RED_DK);
        ui_fb_fill_circle(268, 22, 4, COL_RED);
        ui_fb_draw_text_centered(274, 10, 66, 24, "OFFLINE", COL_RED, 1);
    }

    // Active AI count pill
    int run_cnt = 0, wait_cnt = 0;
    for (int i = 0; i < snap->agent_count; i++) {
        agent_run_state_t st = snap->agents[i].state;
        if (st == AGENT_WAITING_APPROVAL) wait_cnt++;
        else if (st == AGENT_RUNNING || st == AGENT_THINKING || st == AGENT_BUILDING) run_cnt++;
    }
    char pill[24];
    snprintf(pill, sizeof(pill), "AI %d", run_cnt);
    ui_fb_draw_button(350, 10, 74, 24, 12,
                      run_cnt > 0 ? COL_PURPLE_DK : COL_SURFACE2,
                      run_cnt > 0 ? COL_PURPLE : COL_BORDER,
                      ICON_SPARKLE, run_cnt > 0 ? COL_PURPLE : COL_MUTED,
                      pill, run_cnt > 0 ? COL_TEXT : COL_MUTED, 1);

    if (wait_cnt > 0) {
        snprintf(pill, sizeof(pill), "%d", wait_cnt);
        ui_fb_draw_button(430, 10, 48, 24, 12,
                          COL_ORANGE_DK, COL_ORANGE,
                          ICON_BELL, COL_ORANGE,
                          pill, COL_ORANGE, 1);
    }

    battery_status_t batt = {0};
    battery_mon_get_status(&batt);

    // Wi-Fi icon + IP + optional 3S Battery + Clock (Apple SF-like right alignment)
    if (batt.present) {
        ui_fb_draw_icon16(486, 14, ICON_WIFI, wifi->sta_connected ? COL_TEXT : COL_ORANGE);
        const char *ip = wifi->sta_connected ? wifi->sta_ip : wifi->ap_ip;
        ui_fb_draw_text(506, 16, ip, COL_MUTED, 1, 15);
        draw_battery_widget(632, 14, &batt);
        ui_fb_draw_text(712, 14, snap->clock_str, COL_TEXT, 2, 5);
    } else {
        ui_fb_draw_icon16(526, 14, ICON_WIFI, wifi->sta_connected ? COL_TEXT : COL_ORANGE);
        const char *ip = wifi->sta_connected ? wifi->sta_ip : wifi->ap_ip;
        ui_fb_draw_text(548, 16, ip, COL_MUTED, 1, 15);
        ui_fb_draw_text(692, 14, snap->clock_str, COL_TEXT, 2, 5);
    }
}

static void draw_bottom_dock(void)
{
    ui_fb_fill_rect(0, 422, UI_WIDTH, 58, COL_SURFACE);
    ui_fb_fill_rect(0, 422, UI_WIDTH, 1, COL_BORDER);

    const char *labels[5] = {"Overview", "Agents", "Services", "Term", "Settings"};
    const ui_icon_id_t icons[5] = {ICON_CPU, ICON_SPARKLE, ICON_SERVER, ICON_CLOUD, ICON_GEAR};

    for (int i = 0; i < 5; i++) {
        int x = 12 + i * 144;
        bool on = ((int)s_tab == i);
        ui_fb_draw_button(x, 430, 136, 42, 12,
                          on ? COL_BLUE_DK : COL_SURFACE2,
                          on ? COL_BLUE : COL_BORDER,
                          icons[i], on ? COL_BLUE : COL_MUTED,
                          labels[i], on ? COL_TEXT : COL_MUTED, 1);
    }

    // Sleep / Dim button
    ui_fb_draw_button(732, 430, 56, 42, 12,
                      COL_SURFACE2, COL_BORDER,
                      ICON_MOON, COL_MUTED,
                      NULL, COL_MUTED, 1);
}

static void draw_progress_bar(int x, int y, int w, int h, float pct, uint16_t fg)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    ui_fb_fill_round_rect(x, y, w, h, 4, COL_BG);
    int fw = (int)((w * pct) / 100.0f);
    if (fw > 3) ui_fb_fill_round_rect(x, y, fw, h, 4, fg);
}

static void draw_tab_overview(const mission_snapshot_t *snap)
{
    // LEFT TOP: Server Telemetry Card
    ui_fb_fill_round_rect(14, 54, 380, 196, 16, COL_SURFACE);
    ui_fb_draw_round_rect(14, 54, 380, 196, 16, COL_BORDER);
    ui_fb_draw_icon16(28, 66, ICON_CPU, COL_BLUE);
    ui_fb_draw_text(52, 66, "SYSTEM", COL_MUTED, 2, 10);
    battery_status_t eb = {0};
    battery_mon_get_status(&eb);
    if (eb.esp_temp_valid) {
        char et[20];
        snprintf(et, sizeof(et), "ESP %.0fC", eb.esp_temp_c);
        ui_fb_draw_text(176, 70, et, eb.esp_temp_c >= 75.0f ? COL_RED : (eb.esp_temp_c >= 65.0f ? COL_ORANGE : COL_BLUE), 1, 10);
    }
    ui_fb_draw_text(286, 70, snap->uptime_str, COL_MUTED, 1, 12);

    char buf[48];
    snprintf(buf, sizeof(buf), "%2.0f%%", snap->cpu_pct);
    ui_fb_draw_text(28, 94, "CPU", COL_MUTED, 1, 4);
    ui_fb_draw_text(28, 106, buf, snap->cpu_pct > 85 ? COL_RED : COL_GREEN, 3, 4);

    snprintf(buf, sizeof(buf), "%2.0fC", snap->cpu_temp_c);
    ui_fb_draw_text(132, 94, "TEMP", COL_MUTED, 1, 5);
    ui_fb_draw_text(132, 106, buf, snap->cpu_temp_c > 75 ? COL_RED : COL_ORANGE, 3, 4);

    // Sparkline chart
    int sx = 230, sy = 94, sw = 150, sh = 46;
    ui_fb_fill_round_rect(sx, sy, sw, sh, 10, COL_BG);
    ui_fb_draw_round_rect(sx, sy, sw, sh, 10, COL_BORDER);
    if (snap->cpu_hist_count > 1) {
        int n = snap->cpu_hist_count;
        for (int i = 1; i < n; i++) {
            int x0 = sx + 6 + ((i - 1) * (sw - 12)) / (MISSION_CPU_HIST_LEN - 1);
            int x1 = sx + 6 + (i * (sw - 12)) / (MISSION_CPU_HIST_LEN - 1);
            int y0 = sy + sh - 5 - (snap->cpu_hist[i - 1] * (sh - 10)) / 100;
            int y1 = sy + sh - 5 - (snap->cpu_hist[i] * (sh - 10)) / 100;
            ui_fb_draw_line(x0, y0, x1, y1, COL_BLUE);
            ui_fb_draw_line(x0, y0 + 1, x1, y1 + 1, COL_BLUE);
        }
    }

    snprintf(buf, sizeof(buf), "Memory  %.1f / %.1f GB (%.0f%%)", snap->ram_used_gb, snap->ram_total_gb, snap->ram_pct);
    ui_fb_draw_text(28, 154, buf, COL_TEXT, 1, 38);
    draw_progress_bar(28, 168, 352, 10, snap->ram_pct, COL_BLUE);

    snprintf(buf, sizeof(buf), "Storage %.0f / %.0f GB (%.0f%%)  Load %.2f",
             snap->disk_used_gb, snap->disk_total_gb, snap->disk_pct, snap->load_1m);
    ui_fb_draw_text(28, 190, buf, COL_TEXT, 1, 42);
    draw_progress_bar(28, 204, 352, 10, snap->disk_pct, COL_ORANGE);

    snprintf(buf, sizeof(buf), "Network  RX %.0f KB/s   TX %.0f KB/s", snap->net_rx_kbps, snap->net_tx_kbps);
    ui_fb_draw_text(28, 226, buf, COL_MUTED, 1, 42);

    // LEFT BOTTOM: Services & Calendar Card
    ui_fb_fill_round_rect(14, 260, 380, 152, 16, COL_SURFACE);
    ui_fb_draw_round_rect(14, 260, 380, 152, 16, COL_BORDER);
    ui_fb_draw_icon16(28, 272, ICON_CALENDAR, COL_ORANGE);
    ui_fb_draw_text(52, 272, "SERVICES & SCHEDULE", COL_MUTED, 2, 19);

    int max_svc = snap->service_count < 4 ? snap->service_count : 4;
    for (int i = 0; i < max_svc; i++) {
        int col = i % 2;
        int row = i / 2;
        int x = 28 + col * 180;
        int y = 300 + row * 20;
        ui_fb_fill_circle(x + 4, y + 4, 4, snap->services[i].active ? COL_GREEN : COL_RED);
        ui_fb_draw_text(x + 14, y, snap->services[i].name, COL_TEXT, 1, 18);
    }
    ui_fb_fill_rect(28, 344, 352, 1, COL_BORDER);
    int max_sc = snap->schedule_count < 3 ? snap->schedule_count : 3;
    if (max_sc == 0) {
        ui_fb_draw_text(28, 360, "No upcoming events", COL_MUTED, 1, 24);
    } else {
        for (int i = 0; i < max_sc; i++) {
            int y = 354 + i * 18;
            ui_fb_draw_text(28, y, snap->schedules[i].time_str,
                            snap->schedules[i].highlight ? COL_ORANGE : COL_BLUE, 1, 8);
            ui_fb_draw_text(92, y, snap->schedules[i].title, COL_TEXT, 1, 35);
        }
    }

    // RIGHT PANEL: AI Agents (OpenCode & Antigravity)
    ui_fb_fill_round_rect(406, 54, 380, 358, 16, COL_SURFACE);
    ui_fb_draw_round_rect(406, 54, 380, 358, 16, COL_BORDER);
    ui_fb_draw_icon16(420, 66, ICON_SPARKLE, COL_PURPLE);
    ui_fb_draw_text(444, 66, "AI AGENTS", COL_MUTED, 2, 14);

    if (snap->agent_count == 0) {
        ui_fb_draw_text(422, 130, "No Active Agents", COL_MUTED, 2, 20);
        ui_fb_draw_text_wrap(422, 162, 346, 4,
                             "Start zorin-deck-bridge on your server to stream OpenCode and Antigravity agents.",
                             COL_DIM, 1);
    } else {
        int show = snap->agent_count < 4 ? snap->agent_count : 4;
        for (int i = 0; i < show; i++) {
            const ai_agent_info_t *a = &snap->agents[i];
            int cy = 96 + i * 76;
            uint16_t sbg, sfg;
            const char *slbl;
            state_colors(a->state, &sbg, &sfg, &slbl);

            ui_fb_fill_round_rect(418, cy, 356, 68, 12, COL_SURFACE2);
            ui_fb_draw_round_rect(418, cy, 356, 68, 12,
                                  a->state == AGENT_WAITING_APPROVAL ? COL_ORANGE : COL_BORDER);

            bool is_oc = (strstr(a->source, "OPEN") != NULL);
            ui_fb_fill_round_rect(428, cy + 8, 96, 18, 9, is_oc ? COL_ORANGE_DK : COL_BLUE_DK);
            ui_fb_draw_text(436, cy + 13, is_oc ? "OPENCODE" : "ANTIGRAVITY",
                            is_oc ? COL_ORANGE : COL_BLUE, 1, 11);

            ui_fb_fill_round_rect(676, cy + 8, 88, 18, 9, sbg);
            ui_fb_draw_text(684, cy + 13, slbl, sfg, 1, 9);

            ui_fb_draw_text(428, cy + 32, a->title, COL_TEXT, 1, 41);
            ui_fb_draw_text(428, cy + 48, a->focus[0] ? a->focus : a->model, COL_MUTED, 1, 41);
        }
    }
}

static void draw_tab_agents(const mission_snapshot_t *snap)
{
    ui_fb_fill_round_rect(14, 54, 772, 248, 16, COL_SURFACE);
    ui_fb_draw_round_rect(14, 54, 772, 248, 16, COL_BORDER);
    ui_fb_draw_icon16(28, 66, ICON_SPARKLE, COL_PURPLE);
    ui_fb_draw_text(52, 66, "ACTIVE AI AGENTS (OPENCODE & ANTIGRAVITY)", COL_MUTED, 2, 42);

    int show = snap->agent_count < 4 ? snap->agent_count : 4;
    for (int i = 0; i < show; i++) {
        const ai_agent_info_t *a = &snap->agents[i];
        int cy = 96 + i * 50;
        uint16_t sbg, sfg;
        const char *slbl;
        state_colors(a->state, &sbg, &sfg, &slbl);

        ui_fb_fill_round_rect(26, cy, 748, 44, 10, COL_SURFACE2);
        ui_fb_draw_text(36, cy + 8, a->source, COL_BLUE, 1, 12);
        ui_fb_draw_text(142, cy + 8, a->title, COL_TEXT, 1, 36);
        ui_fb_draw_text(142, cy + 24, a->focus, COL_MUTED, 1, 50);

        ui_fb_fill_round_rect(572, cy + 10, 92, 24, 12, sbg);
        ui_fb_draw_text_centered(572, cy + 10, 92, 24, slbl, sfg, 1);

        ui_fb_draw_button(676, cy + 8, 88, 28, 10,
                          COL_RED_DK, COL_RED,
                          ICON_STOP, COL_RED,
                          "STOP", COL_RED, 1);
    }

    // Activity Log
    ui_fb_fill_round_rect(14, 312, 772, 100, 16, COL_SURFACE);
    ui_fb_draw_round_rect(14, 312, 772, 100, 16, COL_BORDER);
    ui_fb_draw_text(28, 322, "ACTIVITY LOG", COL_MUTED, 1, 16);
    int start = snap->log_count > 5 ? snap->log_count - 5 : 0;
    for (int i = start; i < snap->log_count; i++) {
        ui_fb_draw_text(28, 338 + (i - start) * 14, snap->logs[i], COL_TEXT, 1, 92);
    }
}

static void draw_tab_services(const mission_snapshot_t *snap)
{
    ui_fb_fill_round_rect(14, 54, 380, 358, 16, COL_SURFACE);
    ui_fb_draw_round_rect(14, 54, 380, 358, 16, COL_BORDER);
    ui_fb_draw_icon16(28, 66, ICON_SERVER, COL_GREEN);
    ui_fb_draw_text(52, 66, "SERVER SERVICES", COL_MUTED, 2, 18);
    ui_fb_draw_text(294, 70, "Tap to manage", COL_DIM, 1, 14);

    for (int i = 0; i < snap->service_count && i < 10; i++) {
        int y = 98 + i * 30;
        ui_fb_fill_circle(36, y + 8, 5, snap->services[i].active ? COL_GREEN : COL_RED);
        ui_fb_draw_text(50, y + 2, snap->services[i].name, COL_TEXT, 1, 20);
        ui_fb_draw_text(266, y + 2, snap->services[i].status,
                        snap->services[i].active ? COL_GREEN : COL_RED, 1, 10);
        ui_fb_draw_text(366, y + 2, ">", COL_MUTED, 1, 2);
        ui_fb_fill_rect(28, y + 24, 352, 1, COL_SURFACE2);
    }

    ui_fb_fill_round_rect(406, 54, 380, 358, 16, COL_SURFACE);
    ui_fb_draw_round_rect(406, 54, 380, 358, 16, COL_BORDER);
    ui_fb_draw_icon16(420, 66, ICON_CALENDAR, COL_ORANGE);
    ui_fb_draw_text(444, 66, "SCHEDULE", COL_MUTED, 2, 14);
    ui_fb_draw_text(678, 70, "Tap ON/OFF", COL_DIM, 1, 12);

    for (int i = 0; i < snap->schedule_count && i < 6; i++) {
        int y = 100 + i * 48;
        bool on = snap->schedules[i].enabled;
        uint16_t row_bg = on ? (snap->schedules[i].highlight ? COL_ORANGE_DK : COL_SURFACE2) : COL_BG;
        ui_fb_fill_round_rect(418, y, 356, 40, 10, row_bg);
        ui_fb_draw_round_rect(418, y, 356, 40, 10, on ? COL_BORDER : COL_SURFACE2);
        ui_fb_draw_text(428, y + 6, snap->schedules[i].time_str, on ? COL_ORANGE : COL_DIM, 1, 10);
        ui_fb_draw_text(428, y + 22, snap->schedules[i].title, on ? COL_TEXT : COL_MUTED, 1, 32);

        // Apple-style ON / OFF Toggle Pill
        ui_fb_fill_round_rect(714, y + 8, 52, 24, 12, on ? COL_GREEN_DK : COL_SURFACE2);
        ui_fb_draw_round_rect(714, y + 8, 52, 24, 12, on ? COL_GREEN : COL_BORDER);
        ui_fb_draw_text_centered(714, y + 8, 52, 24, on ? "ON" : "OFF", on ? COL_GREEN : COL_MUTED, 1);
    }
}

static void draw_service_sheet(const mission_snapshot_t *snap, int idx)
{
    if (idx < 0 || idx >= snap->service_count) return;
    const zorin_service_t *svc = &snap->services[idx];

    ui_fb_fill_round_rect(36, 32, 728, 412, 20, COL_SURFACE);
    ui_fb_draw_round_rect(36, 32, 728, 412, 20, svc->active ? COL_BLUE : COL_ORANGE);
    ui_fb_draw_round_rect(37, 33, 726, 410, 19, svc->active ? COL_BLUE : COL_ORANGE);

    // Header
    ui_fb_fill_round_rect(54, 48, 692, 40, 12, COL_SURFACE2);
    ui_fb_fill_circle(74, 68, 6, svc->active ? COL_GREEN : COL_RED);
    ui_fb_draw_text(90, 58, svc->name, COL_TEXT, 2, 24);

    ui_fb_fill_round_rect(632, 56, 102, 24, 12, svc->active ? COL_GREEN_DK : COL_RED_DK);
    ui_fb_draw_round_rect(632, 56, 102, 24, 12, svc->active ? COL_GREEN : COL_RED);
    ui_fb_draw_text_centered(632, 56, 102, 24, svc->active ? "ACTIVE" : "STOPPED",
                             svc->active ? COL_GREEN : COL_RED, 1);

    // Log Output Box
    ui_fb_fill_round_rect(54, 98, 692, 232, 14, COL_BLACK);
    ui_fb_draw_round_rect(54, 98, 692, 232, 14, COL_BORDER);
    ui_fb_draw_text(68, 108, "SERVICE LOGS (LIVE FROM ZORIN)", COL_MUTED, 1, 36);
    ui_fb_fill_rect(68, 128, 664, 1, COL_BORDER);

    if (strcmp(snap->svc_log_name, svc->name) == 0 && snap->svc_log_count > 0) {
        for (int i = 0; i < snap->svc_log_count && i < 8; i++) {
            uint16_t col = COL_TEXT;
            if (strstr(snap->svc_log_lines[i], "ERR") || strstr(snap->svc_log_lines[i], "fail")) col = COL_RED;
            else if (strstr(snap->svc_log_lines[i], "WARN") || strstr(snap->svc_log_lines[i], "warn")) col = COL_ORANGE;
            ui_fb_draw_text(68, 136 + i * 22, snap->svc_log_lines[i], col, 1, 78);
        }
    } else {
        ui_fb_draw_text(68, 152, "Fetching recent logs from Zorin...", COL_DIM, 1, 48);
        ui_fb_draw_text(68, 178, "Tap 'View Log' to refresh, or Restart / Stop service below.", COL_DIM, 1, 64);
    }

    // 4 Action Buttons (y=346, h=72) — pixel-perfect centered
    ui_fb_draw_button(54, 346, 164, 72, 14, COL_BLUE_DK, COL_BLUE,
                      ICON_COUNT, COL_BLUE, "View Log", COL_BLUE, 2);
    ui_fb_draw_button(230, 346, 164, 72, 14, COL_ORANGE_DK, COL_ORANGE,
                      ICON_COUNT, COL_ORANGE, "Restart", COL_ORANGE, 2);
    ui_fb_draw_button(406, 346, 164, 72, 14,
                      svc->active ? COL_RED_DK : COL_GREEN_DK,
                      svc->active ? COL_RED : COL_GREEN,
                      ICON_COUNT, svc->active ? COL_RED : COL_GREEN,
                      svc->active ? "Stop" : "Start",
                      svc->active ? COL_RED : COL_GREEN, 2);
    ui_fb_draw_button(582, 346, 164, 72, 14, COL_SURFACE2, COL_BORDER,
                      ICON_COUNT, COL_TEXT, "Close", COL_TEXT, 2);
}

static void draw_ip_keypad_modal(void)
{
    // Apple-style numeric IP keypad modal (x=210, y=62, w=380, h=356)
    ui_fb_fill_round_rect(210, 62, 380, 356, 18, COL_SURFACE);
    ui_fb_draw_round_rect(210, 62, 380, 356, 18, COL_BLUE);
    ui_fb_draw_round_rect(211, 63, 378, 354, 17, COL_BLUE);

    ui_fb_draw_text_centered(210, 72, 380, 22, "SET FLASHER BOX IP (:2323)", COL_BLUE, 1);

    // IP display field
    ui_fb_fill_round_rect(228, 100, 344, 40, 10, COL_BLACK);
    ui_fb_draw_round_rect(228, 100, 344, 40, 10, COL_BORDER);
    char disp[40];
    snprintf(disp, sizeof(disp), "%s_", s_ip_edit);
    ui_fb_draw_text_centered(228, 100, 344, 40, disp, COL_TEXT, 2);

    // 4x3 Keypad: 1 2 3 / 4 5 6 / 7 8 9 / . 0 <-
    static const char *KEYS[4][3] = {
        {"1", "2", "3"},
        {"4", "5", "6"},
        {"7", "8", "9"},
        {".", "0", "DEL"}
    };
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 3; c++) {
            int kx = 228 + c * 118;
            int ky = 150 + r * 52;
            bool is_del = (r == 3 && c == 2);
            ui_fb_draw_button(kx, ky, 108, 44, 10,
                              COL_SURFACE2, COL_BORDER,
                              ICON_COUNT, is_del ? COL_MUTED : COL_TEXT,
                              KEYS[r][c], is_del ? COL_MUTED : COL_TEXT, is_del ? 1 : 2);
        }
    }

    // Bottom Action Row: [Clear] [Cancel] [Save]
    ui_fb_draw_button(228, 362, 108, 42, 10, COL_SURFACE2, COL_BORDER,
                      ICON_COUNT, COL_MUTED, "Clear", COL_MUTED, 1);
    ui_fb_draw_button(346, 362, 108, 42, 10, COL_SURFACE2, COL_BORDER,
                      ICON_COUNT, COL_TEXT, "Cancel", COL_TEXT, 1);
    ui_fb_draw_button(464, 362, 108, 42, 10, COL_BLUE_DK, COL_BLUE,
                      ICON_COUNT, COL_BLUE, "Save", COL_BLUE, 1);
}

// Compact 5-row Virtual QWERTY Keyboard for Mimo 720-S touch (y=252..474)
static const char *VKBD_R0[12]   = {"1","2","3","4","5","6","7","8","9","0","-","/"};
static const char *VKBD_R0S[12]  = {"!","@","#","$","%","^","&","*","(",")","_","?"};
static const char *VKBD_R1[10]   = {"q","w","e","r","t","y","u","i","o","p"};
static const char *VKBD_R1S[10]  = {"Q","W","E","R","T","Y","U","I","O","P"};
static const char *VKBD_R2[10]   = {"a","s","d","f","g","h","j","k","l","."};
static const char *VKBD_R2S[10]  = {"A","S","D","F","G","H","J","K","L",","};
static const char *VKBD_R3[10]   = {"Sh","z","x","c","v","b","n","m",":","DEL"};
static const char *VKBD_R3S[10]  = {"SH","Z","X","C","V","B","N","M",";","DEL"};

static void draw_virtual_keyboard(void)
{
    ui_fb_fill_round_rect(10, 250, 780, 224, 12, COL_SURFACE);
    ui_fb_draw_round_rect(10, 250, 780, 224, 12, COL_BORDER);

    const char **r0 = s_vkbd_shift ? VKBD_R0S : VKBD_R0;
    for (int i = 0; i < 12; i++) {
        ui_fb_draw_button(16 + i * 64, 256, 60, 38, 8, COL_SURFACE2, COL_BORDER, ICON_COUNT, COL_TEXT, r0[i], COL_TEXT, 1);
    }
    const char **r1 = s_vkbd_shift ? VKBD_R1S : VKBD_R1;
    for (int i = 0; i < 10; i++) {
        ui_fb_draw_button(16 + i * 77, 299, 73, 38, 8, COL_SURFACE2, COL_BORDER, ICON_COUNT, COL_TEXT, r1[i], COL_TEXT, 1);
    }
    const char **r2 = s_vkbd_shift ? VKBD_R2S : VKBD_R2;
    for (int i = 0; i < 10; i++) {
        ui_fb_draw_button(16 + i * 77, 342, 73, 38, 8, COL_SURFACE2, COL_BORDER, ICON_COUNT, COL_TEXT, r2[i], COL_TEXT, 1);
    }
    const char **r3 = s_vkbd_shift ? VKBD_R3S : VKBD_R3;
    for (int i = 0; i < 10; i++) {
        bool is_sh = (i == 0 && s_vkbd_shift);
        ui_fb_draw_button(16 + i * 77, 385, 73, 38, 8,
                          is_sh ? COL_GREEN_DK : COL_SURFACE2,
                          is_sh ? COL_GREEN : COL_BORDER,
                          ICON_COUNT, is_sh ? COL_GREEN : COL_TEXT,
                          r3[i], is_sh ? COL_GREEN : COL_TEXT, 1);
    }
    ui_fb_draw_button(16,  428, 66,  40, 8, COL_SURFACE2, COL_BORDER, ICON_COUNT, COL_TEXT, "^C",    COL_TEXT, 1);
    ui_fb_draw_button(88,  428, 66,  40, 8, COL_SURFACE2, COL_BORDER, ICON_COUNT, COL_TEXT, "Tab",   COL_TEXT, 1);
    ui_fb_draw_button(160, 428, 66,  40, 8, COL_SURFACE2, COL_BORDER, ICON_COUNT, COL_TEXT, "Esc",   COL_TEXT, 1);
    ui_fb_draw_button(232, 428, 290, 40, 8, COL_SURFACE2, COL_BORDER, ICON_COUNT, COL_MUTED,"SPACE", COL_MUTED, 1);
    ui_fb_draw_button(528, 428, 62,  40, 8, COL_SURFACE2, COL_BORDER, ICON_COUNT, COL_TEXT, "~",     COL_TEXT, 1);
    ui_fb_draw_button(596, 428, 62,  40, 8, COL_SURFACE2, COL_BORDER, ICON_COUNT, COL_TEXT, "@",     COL_TEXT, 1);
    ui_fb_draw_button(664, 428, 118, 40, 8, COL_BLUE_DK,  COL_BLUE,   ICON_COUNT, COL_BLUE, "Enter", COL_BLUE, 1);
}

static bool handle_virtual_keyboard_touch(int x, int y)
{
    if (y < 250) return false;
    if (y >= 254 && y < 296) {
        int i = (x - 16) / 64;
        if (i >= 0 && i < 12) {
            uint8_t ch = (uint8_t)(s_vkbd_shift ? VKBD_R0S[i][0] : VKBD_R0[i][0]);
            remote_term_send_raw(&ch, 1);
            s_vkbd_shift = false;
            return true;
        }
    }
    if (y >= 297 && y < 339) {
        int i = (x - 16) / 77;
        if (i >= 0 && i < 10) {
            uint8_t ch = (uint8_t)(s_vkbd_shift ? VKBD_R1S[i][0] : VKBD_R1[i][0]);
            remote_term_send_raw(&ch, 1);
            s_vkbd_shift = false;
            return true;
        }
    }
    if (y >= 340 && y < 382) {
        int i = (x - 16) / 77;
        if (i >= 0 && i < 10) {
            uint8_t ch = (uint8_t)(s_vkbd_shift ? VKBD_R2S[i][0] : VKBD_R2[i][0]);
            remote_term_send_raw(&ch, 1);
            s_vkbd_shift = false;
            return true;
        }
    }
    if (y >= 383 && y < 425) {
        int i = (x - 16) / 77;
        if (i == 0) { s_vkbd_shift = !s_vkbd_shift; return true; }
        if (i == 9) { uint8_t b = 0x7F; remote_term_send_raw(&b, 1); return true; }
        if (i >= 1 && i <= 8) {
            uint8_t ch = (uint8_t)(s_vkbd_shift ? VKBD_R3S[i][0] : VKBD_R3[i][0]);
            remote_term_send_raw(&ch, 1);
            s_vkbd_shift = false;
            return true;
        }
    }
    if (y >= 426 && y < 474) {
        if (hit(x, y, 16,  426, 66,  46)) { uint8_t b = 0x03; remote_term_send_raw(&b, 1); return true; }
        if (hit(x, y, 88,  426, 66,  46)) { uint8_t b = 0x09; remote_term_send_raw(&b, 1); return true; }
        if (hit(x, y, 160, 426, 66,  46)) { uint8_t b = 0x1B; remote_term_send_raw(&b, 1); return true; }
        if (hit(x, y, 232, 426, 290, 46)) { uint8_t b = ' ';  remote_term_send_raw(&b, 1); return true; }
        if (hit(x, y, 528, 426, 62,  46)) { uint8_t b = '~';  remote_term_send_raw(&b, 1); return true; }
        if (hit(x, y, 596, 426, 62,  46)) { uint8_t b = '@';  remote_term_send_raw(&b, 1); return true; }
        if (hit(x, y, 664, 426, 118, 46)) { uint8_t b = '\r'; remote_term_send_raw(&b, 1); return true; }
    }
    return true;
}

static void draw_tab_uart(const wifi_portal_status_t *wifi, const deck_config_t *cfg, bool fullscreen)
{
    (void)wifi;
    remote_term_status_t rt = {0};
    remote_term_get_status(&rt);
    bool is_zorin = (cfg->term_mode == 1);

    ui_fb_fill_round_rect(14, 50, 772, 38, 10, COL_SURFACE);
    ui_fb_draw_round_rect(14, 50, 772, 38, 10, COL_BORDER);

    uint16_t dot_col = rt.connected ? COL_GREEN : (rt.active ? COL_ORANGE : COL_MUTED);
    ui_fb_fill_circle(28, 69, 5, dot_col);

    if (!is_zorin) {
        ui_fb_draw_text(40, 61, "FLASHER", COL_BLUE, 1, 8);
        ui_fb_fill_round_rect(112, 54, 224, 30, 8, COL_BG);
        ui_fb_draw_round_rect(112, 54, 224, 30, 8, cfg->flasher_ip[0] ? COL_BORDER : COL_ORANGE);
        char ip_lbl[44];
        if (cfg->flasher_ip[0]) snprintf(ip_lbl, sizeof(ip_lbl), "IP: %s", cfg->flasher_ip);
        else snprintf(ip_lbl, sizeof(ip_lbl), "IP: Tap to set...");
        ui_fb_draw_text(122, 61, ip_lbl, cfg->flasher_ip[0] ? COL_TEXT : COL_ORANGE, 1, 23);

        char b_lbl[20];
        snprintf(b_lbl, sizeof(b_lbl), "%lu bps", (unsigned long)(rt.flasher_baud ? rt.flasher_baud : 115200));
        ui_fb_draw_button(342, 54, 112, 30, 8, COL_SURFACE2, COL_BORDER,
                          ICON_COUNT, COL_TEXT, b_lbl, COL_TEXT, 1);
    } else {
        char zhdr[96];
        snprintf(zhdr, sizeof(zhdr), "ZORIN SHELL - %.42s",
                 rt.connected ? rt.target : rt.state_msg);
        ui_fb_draw_text(40, 61, zhdr, rt.connected ? COL_GREEN : COL_TEXT, 1, 48);
    }

    ui_fb_draw_button(462, 54, 136, 30, 8,
                      COL_SURFACE2, COL_BORDER, ICON_COUNT, COL_TEXT,
                      is_zorin ? "Zorin PTY" : "Flasher", COL_TEXT, 1);

    ui_fb_draw_button(604, 54, 72, 30, 8,
                      s_vkbd_open ? COL_GREEN_DK : COL_SURFACE2,
                      s_vkbd_open ? COL_GREEN : COL_BORDER,
                      ICON_COUNT, s_vkbd_open ? COL_GREEN : COL_TEXT,
                      "KB", s_vkbd_open ? COL_GREEN : COL_TEXT, 1);

    ui_fb_draw_button(682, 54, 96, 30, 8,
                      fullscreen ? COL_GREEN_DK : COL_SURFACE2,
                      fullscreen ? COL_GREEN : COL_BORDER,
                      ICON_COUNT, fullscreen ? COL_GREEN : COL_TEXT,
                      fullscreen ? "Menu" : "Full", fullscreen ? COL_GREEN : COL_TEXT, 1);

    const int term_h = s_vkbd_open ? 150 : (fullscreen ? 328 : 272);
    const int max_lines = s_vkbd_open ? 9 : (fullscreen ? 20 : 16);
    const int btn_y = fullscreen ? 428 : 372;

    ui_fb_fill_round_rect(14, 94, 772, term_h, 12, COL_BLACK);
    ui_fb_draw_round_rect(14, 94, 772, term_h, 12, COL_BORDER);

    bool cursor_on = ((esp_timer_get_time() / 500000LL) & 1) == 0;
    int n = s_term_vis ? remote_term_copy_recent_lines(s_term_vis, max_lines) : 0;
    if (n == 0) {
        if (!is_zorin) {
            ui_fb_draw_text(28, 114, "FLASHER BOX TERMINAL (Wi-Fi TCP :2323)", COL_BLUE, 1, 56);
            ui_fb_draw_text(28, 138, cfg->flasher_ip[0] ? rt.state_msg : "Tap IP box above to enter Flasher Box IP.", COL_TEXT, 1, 78);
        } else {
            ui_fb_draw_text(28, 114, "ZORIN INTERACTIVE SHELL (PTY / SSH)", COL_TEXT, 1, 56);
            ui_fb_draw_text(28, 138, rt.state_msg, COL_MUTED, 1, 78);
        }
        if (cursor_on) {
            ui_fb_fill_rect(28, 162, 8, 13, COL_GREEN);
        }
    } else {
        for (int i = 0; i < n; i++) {
            uint16_t col = COL_TEXT;
            if (strstr(s_term_vis[i], "E (") || strstr(s_term_vis[i], "ERROR") || strstr(s_term_vis[i], "FAIL")) {
                col = COL_RED;
            } else if (strstr(s_term_vis[i], "W (") || strstr(s_term_vis[i], "WARN")) {
                col = COL_ORANGE;
            } else if (strstr(s_term_vis[i], "[Flasher]") || strstr(s_term_vis[i], "[Zorin")) {
                col = COL_BLUE;
            } else if (strstr(s_term_vis[i], "I (")) {
                col = COL_GREEN;
            }
            ui_fb_draw_text(24, 100 + i * 16, s_term_vis[i], col, 1, 92);
        }
        if (cursor_on) {
            int last_y = 100 + (n - 1) * 16;
            int cw = ui_fb_measure_text(s_term_vis[n - 1], 1);
            int cx = 24 + cw + 2;
            if (cx > 770) cx = 770;
            ui_fb_fill_rect(cx, last_y + 1, 8, 13, COL_GREEN);
        }
    }

    if (s_vkbd_open) {
        draw_virtual_keyboard();
    } else {
        bool paused = remote_term_is_paused();
        const char *q_lbl[8] = {"^C", "^D", "^L", "Tab", "Esc", "Enter", paused ? "Paused" : "Pause", "Clear"};
        for (int i = 0; i < 8; i++) {
            int bx = 14 + i * 97;
            bool is_paused_on = (i == 6 && paused);
            uint16_t bg = is_paused_on ? COL_ORANGE_DK : COL_SURFACE2;
            uint16_t bd = is_paused_on ? COL_ORANGE : COL_BORDER;
            uint16_t fg = is_paused_on ? COL_ORANGE : COL_TEXT;
            ui_fb_draw_button(bx, btn_y, 91, 40, 10, bg, bd, ICON_COUNT, fg, q_lbl[i], fg, 1);
        }
    }
}

static void draw_tab_settings(const wifi_portal_status_t *wifi, const deck_config_t *cfg)
{
    cloud_sync_status_t cs = {0};
    cloud_sync_get_status(&cs);

    // Left Card: Connection & Server Profile
    ui_fb_fill_round_rect(14, 54, 440, 358, 16, COL_SURFACE);
    ui_fb_draw_round_rect(14, 54, 440, 358, 16, COL_BORDER);
    ui_fb_draw_icon16(28, 66, ICON_GEAR, COL_BLUE);
    ui_fb_draw_text(52, 66, "SETTINGS & RELAY", COL_MUTED, 2, 20);
    ui_fb_fill_round_rect(368, 63, 72, 24, 10, COL_BLUE_DK);
    ui_fb_draw_round_rect(368, 63, 72, 24, 10, COL_BLUE);
    ui_fb_draw_text_centered(368, 63, 72, 24, DECK_FW_VERSION, COL_BLUE, 1);

    char line[160];
    snprintf(line, sizeof(line), "Mode:       %s", cfg->cloud_mode ? "Cloudflare Relay (HTTPS)" : "Local LAN Direct");
    ui_fb_draw_text(28, 104, line, COL_TEXT, 1, 50);

    snprintf(line, sizeof(line), "Device ID:  %s", cfg->device_id);
    ui_fb_draw_text(28, 126, line, COL_BLUE, 1, 50);

    if (cfg->cloud_mode) {
        snprintf(line, sizeof(line), "Relay URL:  %s", cfg->relay_url[0] ? cfg->relay_url : "(Not configured)");
    } else {
        snprintf(line, sizeof(line), "LAN Server: %s", cfg->lan_url[0] ? cfg->lan_url : "(Not configured)");
    }
    ui_fb_draw_text(28, 148, line, COL_MUTED, 1, 50);

    snprintf(line, sizeof(line), "API Token:  %s", cfg->api_token[0] ? "Configured (Hidden)" : "None");
    ui_fb_draw_text(28, 170, line, COL_MUTED, 1, 50);

    snprintf(line, sizeof(line), "Wi-Fi LAN:  %s (%s)",
             wifi->sta_connected ? wifi->sta_ssid : "AP Only",
             wifi->sta_connected ? wifi->sta_ip : wifi->ap_ip);
    ui_fb_draw_text(28, 198, line, wifi->sta_connected ? COL_GREEN : COL_ORANGE, 1, 50);

    snprintf(line, sizeof(line), "Cloud Sync: %s (OK:%lu ERR:%lu)",
             cs.online ? "ONLINE" : (cs.active ? "POLLING" : "IDLE"),
             (unsigned long)cs.sync_ok_count, (unsigned long)cs.sync_err_count);
    ui_fb_draw_text(28, 220, line, cs.online ? COL_GREEN : COL_MUTED, 1, 50);

    battery_status_t batt = {0};
    battery_mon_get_status(&batt);
    ble_hid_status_t hs = {0};
    ble_hid_get_status(&hs);

    const char *ble_lbl = !cfg->ble_enabled ? "OFF (Quiet)"
                        : (hs.hid_connected ? hs.hid_peer_name
                        : (hs.hid_scanning ? "Scanning HID..."
                        : (hs.hid_has_bonded ? "Standby" : "No KB Paired")));
    if (batt.present) {
        if (batt.esp_temp_valid) {
            snprintf(line, sizeof(line), "3S: %.2fV (%u%%)  ESP32: %.1fC  KB: %s",
                     batt.voltage_v, (unsigned)batt.percent, batt.esp_temp_c, ble_lbl);
        } else {
            snprintf(line, sizeof(line), "3S: %.2fV (%u%%)  KB: %s",
                     batt.voltage_v, (unsigned)batt.percent, ble_lbl);
        }
    } else {
        if (batt.esp_temp_valid) {
            snprintf(line, sizeof(line), "ESP32 CPU: %.1fC  KB: %s", batt.esp_temp_c, ble_lbl);
        } else {
            snprintf(line, sizeof(line), "3S Battery: Standby (GPIO2)  KB: %s", ble_lbl);
        }
    }
    ui_fb_draw_text(28, 240, line, batt.low_warning ? COL_RED : COL_MUTED, 1, 56);

    static const char *FONT_NAMES[4] = {"Tahoma Crisp (1-bit)", "Monaco Pixel (Apple)", "Geneva Pixel (Mac)", "Classic Pixel (8x8)"};
    const char *fname = FONT_NAMES[cfg->ui_font <= 3 ? cfg->ui_font : 0];
    ui_fb_fill_round_rect(28, 258, 412, 28, 8, s_font_menu_open ? COL_BLUE_DK : COL_SURFACE2);
    ui_fb_draw_round_rect(28, 258, 412, 28, 8, s_font_menu_open ? COL_BLUE : COL_BORDER);
    snprintf(line, sizeof(line), "Display Font: %s", fname);
    ui_fb_draw_text(40, 265, line, COL_TEXT, 1, 44);
    ui_fb_draw_text(416, 265, s_font_menu_open ? "^" : "v", COL_BLUE, 1, 2);

    ui_fb_fill_round_rect(28, 294, 412, 102, 12, COL_SURFACE2);
    ui_fb_draw_text(42, 306, "Edit URL, Server ID, API Token & Wi-Fi:", COL_TEXT, 1, 46);
    snprintf(line, sizeof(line), "http://%s/  or  http://zorin-deck.local/",
             wifi->sta_connected ? wifi->sta_ip : wifi->ap_ip);
    ui_fb_draw_text(42, 332, line, COL_BLUE, 1, 46);
    size_t int_kb = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024;
    snprintf(line, sizeof(line), "Free DRAM: %u KB  |  BOOT: Click/5s Web/10s AP", (unsigned)int_kb);
    ui_fb_draw_text(42, 358, line, COL_MUTED, 1, 48);

    // Floating Apple-style Dropdown Menu when Font selector is open
    if (s_font_menu_open) {
        ui_fb_fill_round_rect(28, 288, 300, 124, 12, COL_SURFACE);
        ui_fb_draw_round_rect(28, 288, 300, 124, 12, COL_BLUE);
        for (int i = 0; i < 4; i++) {
            int iy = 292 + i * 29;
            bool sel = (cfg->ui_font == (uint8_t)i);
            if (sel) {
                ui_fb_fill_round_rect(34, iy, 288, 26, 8, COL_BLUE_DK);
            }
            ui_fb_draw_text(46, iy + 6, FONT_NAMES[i], sel ? COL_TEXT : COL_MUTED, 1, 28);
            if (sel) {
                ui_fb_draw_icon16(296, iy + 5, ICON_CHECK, COL_BLUE);
            }
        }
    }

    // Right Card: Quick Touch Controls (Brightness + Mode + Preview + Test + Sleep)
    ui_fb_fill_round_rect(468, 54, 318, 358, 16, COL_SURFACE);
    ui_fb_draw_round_rect(468, 54, 318, 358, 16, COL_BORDER);
    ui_fb_draw_text(486, 66, "DISPLAY & CONTROLS", COL_MUTED, 2, 18);

    // Brightness - / [PCT%] / + row (y=100, h=48)
    ui_fb_draw_button(486, 100, 64, 48, 12, COL_SURFACE2, COL_BORDER,
                      ICON_COUNT, COL_TEXT, "-", COL_TEXT, 2);

    char bstr[16];
    snprintf(bstr, sizeof(bstr), "%u%%", (unsigned)cfg->brightness_pct);
    ui_fb_fill_round_rect(558, 100, 138, 48, 12, COL_BG);
    ui_fb_draw_round_rect(558, 100, 138, 48, 12, COL_BORDER);
    ui_fb_draw_text_centered(558, 102, 138, 18, "BRIGHTNESS", COL_MUTED, 1);
    ui_fb_draw_text_centered(558, 120, 138, 26, bstr, COL_ORANGE, 2);

    ui_fb_draw_button(704, 100, 64, 48, 12, COL_SURFACE2, COL_BORDER,
                      ICON_COUNT, COL_TEXT, "+", COL_TEXT, 2);

    // Button 1: Toggle Cloud / LAN (y=160, h=50) — clean neutral button
    ui_fb_draw_button(486, 160, 282, 50, 12,
                      COL_SURFACE2, COL_BORDER,
                      ICON_CLOUD, cfg->cloud_mode ? COL_GREEN : COL_MUTED,
                      cfg->cloud_mode ? "Mode: Cloud Relay" : "Mode: Local LAN",
                      COL_TEXT, 1);

    // Row 2 (y=220, h=50): Strict Toggle Rule — Green = ON, Gray = OFF
    ui_fb_draw_button(486, 220, 136, 50, 12,
                      cfg->ble_enabled ? COL_GREEN_DK : COL_SURFACE2,
                      cfg->ble_enabled ? COL_GREEN : COL_BORDER,
                      ICON_COUNT, cfg->ble_enabled ? COL_GREEN : COL_MUTED,
                      cfg->ble_enabled ? "BLE KB: ON" : "BLE KB: OFF",
                      cfg->ble_enabled ? COL_GREEN : COL_MUTED, 1);

    bool web_on = web_server_is_running();
    ui_fb_draw_button(632, 220, 136, 50, 12,
                      web_on ? COL_GREEN_DK : COL_SURFACE2,
                      web_on ? COL_GREEN : COL_BORDER,
                      ICON_COUNT, web_on ? COL_GREEN : COL_MUTED,
                      web_on ? "Web: ON" : "Web: OFF",
                      web_on ? COL_GREEN : COL_MUTED, 1);

    // Row 3 (y=280, h=50): [KB Pair] (Green=Linked, Gray=Idle) + [Auto-Sleep] (Green=ON, Gray=Off)
    const char *kb_btn = hs.hid_scanning ? "Scanning..."
                       : (hs.hid_connected ? "KB: Linked" : "Pair KB/Ms");
    uint16_t kb_bg = hs.hid_connected ? COL_GREEN_DK : COL_SURFACE2;
    uint16_t kb_bd = hs.hid_connected ? COL_GREEN : (hs.hid_scanning ? COL_BLUE : COL_BORDER);
    uint16_t kb_fg = hs.hid_connected ? COL_GREEN : (hs.hid_scanning ? COL_BLUE : COL_TEXT);
    ui_fb_draw_button(486, 280, 136, 50, 12, kb_bg, kb_bd,
                      ICON_COUNT, kb_fg, kb_btn, kb_fg, 1);

    char slp_lbl[16];
    if (cfg->sleep_min == 0) snprintf(slp_lbl, sizeof(slp_lbl), "Auto: Off");
    else snprintf(slp_lbl, sizeof(slp_lbl), "Auto: %um", (unsigned)cfg->sleep_min);
    ui_fb_draw_button(632, 280, 136, 50, 12,
                      cfg->sleep_min > 0 ? COL_GREEN_DK : COL_SURFACE2,
                      cfg->sleep_min > 0 ? COL_GREEN : COL_BORDER,
                      ICON_COUNT, cfg->sleep_min > 0 ? COL_GREEN : COL_MUTED,
                      slp_lbl, cfg->sleep_min > 0 ? COL_GREEN : COL_MUTED, 1);

    // Row 4 (y=340, h=50): Neutral Action buttons [Clear Cache] + [Sleep]
    ui_fb_draw_button(486, 340, 136, 50, 12,
                      COL_SURFACE2, COL_BORDER,
                      ICON_COUNT, COL_TEXT,
                      "Clear Cache", COL_TEXT, 1);
    ui_fb_draw_button(632, 340, 136, 50, 12,
                      COL_SURFACE2, COL_BORDER,
                      ICON_MOON, COL_MUTED,
                      "Sleep", COL_TEXT, 1);
}

static void draw_approval_sheet(const ai_agent_info_t *a)
{
    // Apple-style elevated sheet with refined orange accent border
    ui_fb_fill_round_rect(36, 30, 728, 416, 20, COL_SURFACE);
    ui_fb_draw_round_rect(36, 30, 728, 416, 20, COL_ORANGE);
    ui_fb_draw_round_rect(37, 31, 726, 414, 19, COL_ORANGE);

    // Compact Header Pill Bar
    ui_fb_fill_round_rect(54, 46, 692, 36, 10, COL_ORANGE_DK);
    ui_fb_draw_icon16(66, 56, ICON_BELL, COL_ORANGE);
    char hdr[72];
    snprintf(hdr, sizeof(hdr), "APPROVAL REQUIRED  -  %s", a->source[0] ? a->source : "AI AGENT");
    ui_fb_draw_text(90, 56, hdr, COL_ORANGE, 1, 56);

    // Model badge on right side of header
    const char *mdl = a->model[0] ? a->model : "Local";
    int mw = ui_fb_measure_text(mdl, 1);
    if (mw > 180) mw = 180;
    ui_fb_fill_round_rect(734 - mw - 20, 51, mw + 16, 26, 8, COL_SURFACE2);
    ui_fb_draw_text(734 - mw - 12, 56, mdl, COL_MUTED, 1, 22);

    // Session / Task Title (clean medium size)
    ui_fb_draw_text(58, 92, a->title[0] ? a->title : "Agent Request", COL_TEXT, 2, 46);

    // Enlarged Request Detail Box (crisp smaller font scale=1 for full readable content!)
    ui_fb_fill_round_rect(54, 122, 692, 210, 14, COL_BG);
    ui_fb_draw_round_rect(54, 122, 692, 210, 14, COL_BORDER);

    // Action / Permission summary header
    ui_fb_draw_text(68, 132,
                    a->prompt_title[0] ? a->prompt_title : "Agent is requesting permission:",
                    COL_ORANGE, 1, 72);
    ui_fb_fill_rect(68, 154, 664, 1, COL_BORDER);

    // Full command / path / prompt detail in refined small AA font (up to 9 wrapped lines)
    const char *detail = a->prompt_detail[0] ? a->prompt_detail
                       : (a->focus[0] ? a->focus : "Confirm to proceed with this action.");
    ui_fb_draw_text_wrap(68, 162, 664, 9, detail, COL_TEXT, 1);

    // 3 Sleek Apple Pill Buttons with SF Icons — pixel-perfect centered
    ui_fb_draw_button(54, 348, 216, 72, 16, COL_GREEN_DK, COL_GREEN,
                      ICON_CHECK, COL_GREEN, "Approve", COL_GREEN, 2);
    ui_fb_draw_button(292, 348, 216, 72, 16, COL_RED_DK, COL_RED,
                      ICON_CROSS, COL_RED, "Reject", COL_RED, 2);
    ui_fb_draw_button(530, 348, 216, 72, 16, COL_SURFACE2, COL_ORANGE,
                      ICON_STOP, COL_ORANGE, "Stop", COL_ORANGE, 2);
}

void ui_cockpit_render(void)
{
    bool is_preview = false;
    get_effective_snapshot(&s_render_snap, &is_preview);

    wifi_portal_status_t wifi;
    wifi_portal_get_status(&wifi);
    deck_config_t cfg;
    deck_config_get(&cfg);
    ui_fb_set_font(cfg.ui_font);

    const ai_agent_info_t *waiting = find_waiting_agent(&s_render_snap);
    int64_t now_ms = esp_timer_get_time() / 1000;
    if (waiting) {
        // Wake display automatically on approval request
        s_last_activity_ms = now_ms;
        if (s_dimmed) {
            s_dimmed = false;
            mimo_usb_set_blank(false);
            s_force_full_redraw = true;
        }
    } else if (!s_dimmed && cfg.sleep_min > 0 && s_last_activity_ms > 0) {
        int64_t idle_ms = now_ms - s_last_activity_ms;
        if (idle_ms >= (int64_t)cfg.sleep_min * 60000LL) {
            s_dimmed = true;
            mimo_usb_set_blank(true);
            ESP_LOGI(TAG, "Auto-sleep triggered after %u min idle", (unsigned)cfg.sleep_min);
        }
    }

    if (s_dimmed) {
        ui_fb_clear(COL_BLACK);
        ui_fb_draw_icon16(392, 160, ICON_MOON, COL_DIM);
        ui_fb_draw_text(310, 196, s_render_snap.clock_str, COL_MUTED, 3, 5);
        ui_fb_draw_text(272, 248, "Tap anywhere to wake display", COL_DIM, 1, 32);
        return;
    }

    ui_fb_clear(COL_BG);
    draw_top_bar(&s_render_snap, is_preview, &wifi, &cfg);

    bool hide_dock = (s_tab == UI_TAB_UART && (s_term_hide_dock || s_vkbd_open));

    switch (s_tab) {
    case UI_TAB_AGENTS:   draw_tab_agents(&s_render_snap); break;
    case UI_TAB_SERVICES: draw_tab_services(&s_render_snap); break;
    case UI_TAB_UART:     draw_tab_uart(&wifi, &cfg, hide_dock); break;
    case UI_TAB_SETTINGS: draw_tab_settings(&wifi, &cfg); break;
    default:              draw_tab_overview(&s_render_snap); break;
    }

    if (!hide_dock) {
        draw_bottom_dock();
    }

    if (s_boot_toast[0] && now_ms < s_boot_toast_until_ms) {
        ui_fb_fill_round_rect(180, 50, 440, 32, 16, COL_BLUE_DK);
        ui_fb_draw_round_rect(180, 50, 440, 32, 16, COL_BLUE);
        ui_fb_draw_text_centered(180, 50, 440, 32, s_boot_toast, COL_TEXT, 1);
    }

    if (waiting) {
        draw_approval_sheet(waiting);
    } else if (s_ip_modal_open && s_tab == UI_TAB_UART) {
        draw_ip_keypad_modal();
    } else if (s_selected_svc >= 0 && s_selected_svc < s_render_snap.service_count) {
        draw_service_sheet(&s_render_snap, s_selected_svc);
    }

    // Crisp Apple-style virtual cursor when BLE Mouse is active
    if (now_ms < s_mouse_active_until_ms) {
        ui_fb_fill_circle(s_mouse_x, s_mouse_y, 6, COL_BLACK);
        ui_fb_fill_circle(s_mouse_x, s_mouse_y, 4, COL_TEXT);
        ui_fb_fill_circle(s_mouse_x, s_mouse_y, 2, COL_BLUE);
    }
}

void ui_cockpit_handle_hid(const ble_hid_event_t *ev)
{
    if (!ev) return;
    int64_t now = esp_timer_get_time() / 1000;
    s_last_activity_ms = now;

    if (s_dimmed) {
        s_dimmed = false;
        mimo_usb_set_blank(false);
        return;
    }

    if (ev->type == BLE_HID_EV_MOUSE) {
        s_mouse_x += (int)ev->dx * 2;
        s_mouse_y += (int)ev->dy * 2;
        if (s_mouse_x < 0) s_mouse_x = 0;
        if (s_mouse_x >= UI_WIDTH) s_mouse_x = UI_WIDTH - 1;
        if (s_mouse_y < 0) s_mouse_y = 0;
        if (s_mouse_y >= UI_HEIGHT) s_mouse_y = UI_HEIGHT - 1;
        s_mouse_active_until_ms = now + 8000;

        bool left_down = (ev->buttons & 0x01) != 0;
        bool prev_left = (s_mouse_prev_btn & 0x01) != 0;
        s_mouse_prev_btn = ev->buttons;
        if (left_down && !prev_left) {
            ui_cockpit_handle_touch(s_mouse_x, s_mouse_y);
        }
        return;
    }

    if (ev->type != BLE_HID_EV_KEY) return;
    uint8_t k = ev->key;

    // Approval Popup shortcuts: Enter / Y = Approve, Esc / N = Reject
    get_effective_snapshot(&s_touch_snap, NULL);
    const ai_agent_info_t *waiting = find_waiting_agent(&s_touch_snap);
    if (waiting) {
        if (k == BLE_KEY_ENTER || k == 'y' || k == 'Y') {
            mission_state_enqueue_action(waiting->id, waiting->source, waiting->approval_id, "approve", "");
        } else if (k == BLE_KEY_ESC || k == 'n' || k == 'N') {
            mission_state_enqueue_action(waiting->id, waiting->source, waiting->approval_id, "reject", "");
        }
        return;
    }

    // Global Function / Control hotkeys
    if (k >= BLE_KEY_F1 && k <= BLE_KEY_F5) {
        s_selected_svc = -1;
        s_font_menu_open = false;
        s_ip_modal_open = false;
        s_tab = (ui_tab_t)(k - BLE_KEY_F1);
        return;
    }

    // Interactive Terminal key passthrough when on Term tab (and IP modal closed)
    if (s_tab == UI_TAB_UART && !s_ip_modal_open) {
        if (k == BLE_KEY_ENTER) {
            const uint8_t cr = '\r';
            remote_term_send_raw(&cr, 1);
            return;
        }
        if (k == BLE_KEY_BACKSPACE) {
            const uint8_t bs = 0x7F;
            remote_term_send_raw(&bs, 1);
            return;
        }
        if (k == BLE_KEY_ESC) {
            const uint8_t esc = 0x1B;
            remote_term_send_raw(&esc, 1);
            return;
        }
        if (k == BLE_KEY_CTRL_L) {
            const uint8_t cl = 0x0C;
            remote_term_send_raw(&cl, 1);
            remote_term_clear();
            return;
        }
        if (k == BLE_KEY_CTRL_P) {
            remote_term_set_paused(!remote_term_is_paused());
            return;
        }
        if (k == BLE_KEY_CTRL_W) {
            ui_cockpit_handle_boot_btn(2);
            return;
        }
        if (k >= 0x20 && k <= 0x7E) {
            remote_term_send_raw(&k, 1);
            return;
        }
        return;
    }

    if (k == BLE_KEY_ESC) {
        s_selected_svc = -1;
        s_font_menu_open = false;
        s_ip_modal_open = false;
        return;
    }
    if (k == BLE_KEY_CTRL_W) { ui_cockpit_handle_boot_btn(2); return; }
}

void ui_cockpit_handle_touch(int x, int y)
{
    ESP_LOGI(TAG, "Touch (%d, %d)", x, y);
    s_last_activity_ms = esp_timer_get_time() / 1000;
    if (s_dimmed) {
        s_dimmed = false;
        mimo_usb_set_blank(false);
        return;
    }

    get_effective_snapshot(&s_touch_snap, NULL);
    const ai_agent_info_t *waiting = find_waiting_agent(&s_touch_snap);

    if (waiting) {
        if (hit(x, y, 58, 342, 212, 74)) {
            mission_state_enqueue_action(waiting->id, waiting->source, waiting->approval_id, "approve", "");
            return;
        }
        if (hit(x, y, 294, 342, 212, 74)) {
            mission_state_enqueue_action(waiting->id, waiting->source, waiting->approval_id, "reject", "");
            return;
        }
        if (hit(x, y, 530, 342, 212, 74)) {
            mission_state_enqueue_action(waiting->id, waiting->source, waiting->approval_id, "stop", "");
            return;
        }
        return;
    }

    // Service Detail Modal (View Log / Restart / Stop-Start / Close)
    if (s_selected_svc >= 0 && s_selected_svc < s_touch_snap.service_count) {
        const zorin_service_t *svc = &s_touch_snap.services[s_selected_svc];
        if (hit(x, y, 54, 346, 164, 72)) {
            mission_state_enqueue_action(svc->name, "SERVICE", "", "svc_logs", svc->name);
            return;
        }
        if (hit(x, y, 230, 346, 164, 72)) {
            mission_state_enqueue_action(svc->name, "SERVICE", "", "svc_restart", svc->name);
            return;
        }
        if (hit(x, y, 406, 346, 164, 72)) {
            mission_state_enqueue_action(svc->name, "SERVICE", "",
                                         svc->active ? "svc_stop" : "svc_start", svc->name);
            return;
        }
        if (hit(x, y, 582, 346, 164, 72) || !hit(x, y, 36, 32, 728, 412)) {
            s_selected_svc = -1;
            return;
        }
        return;
    }

    // IP Keypad Modal (when open on Term tab)
    if (s_ip_modal_open && s_tab == UI_TAB_UART) {
        static const char KCH[4][3] = {
            {'1', '2', '3'},
            {'4', '5', '6'},
            {'7', '8', '9'},
            {'.', '0', '\b'}
        };
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 3; c++) {
                int kx = 228 + c * 118;
                int ky = 150 + r * 52;
                if (hit(x, y, kx, ky, 108, 44)) {
                    size_t len = strlen(s_ip_edit);
                    if (KCH[r][c] == '\b') {
                        if (len > 0) s_ip_edit[len - 1] = '\0';
                    } else if (len < sizeof(s_ip_edit) - 1) {
                        s_ip_edit[len] = KCH[r][c];
                        s_ip_edit[len + 1] = '\0';
                    }
                    return;
                }
            }
        }
        if (hit(x, y, 228, 362, 108, 42)) {
            s_ip_edit[0] = '\0';
            return;
        }
        if (hit(x, y, 346, 362, 108, 42) || !hit(x, y, 210, 62, 380, 356)) {
            s_ip_modal_open = false;
            return;
        }
        if (hit(x, y, 464, 362, 108, 42)) {
            deck_config_t cfg;
            deck_config_get(&cfg);
            snprintf(cfg.flasher_ip, sizeof(cfg.flasher_ip), "%s", s_ip_edit);
            deck_config_save(&cfg);
            s_ip_modal_open = false;
            remote_term_reconnect();
            show_boot_toast(cfg.flasher_ip[0] ? "Saved Flasher IP -> Connecting..." : "Cleared Flasher IP", 2500);
            return;
        }
        return;
    }

    // Bottom Dock (5 tabs + Sleep) — only active when not hidden in Term Full-Screen / Virtual KB
    bool hide_dock = (s_tab == UI_TAB_UART && (s_term_hide_dock || s_vkbd_open));
    if (!hide_dock && y >= 422) {
        s_font_menu_open = false;
        s_selected_svc = -1;
        s_ip_modal_open = false;
        s_vkbd_open = false;
        if (hit(x, y, 12, 430, 136, 42))  { s_tab = UI_TAB_OVERVIEW; return; }
        if (hit(x, y, 156, 430, 136, 42)) { s_tab = UI_TAB_AGENTS; return; }
        if (hit(x, y, 300, 430, 136, 42)) { s_tab = UI_TAB_SERVICES; return; }
        if (hit(x, y, 444, 430, 136, 42)) { s_tab = UI_TAB_UART; s_term_hide_dock = true; return; }
        if (hit(x, y, 588, 430, 136, 42)) { s_tab = UI_TAB_SETTINGS; return; }
        if (hit(x, y, 732, 430, 56, 42))  { s_dimmed = true; mimo_usb_set_blank(true); return; }
    }

    // Term Tab Controls (Flasher TCP:2323 / Zorin PTY)
    if (s_tab == UI_TAB_UART) {
        deck_config_t cfg;
        deck_config_get(&cfg);
        bool is_zorin = (cfg.term_mode == 1);

        if (!is_zorin && hit(x, y, 112, 52, 224, 34)) {
            snprintf(s_ip_edit, sizeof(s_ip_edit), "%s", cfg.flasher_ip);
            s_vkbd_open = false;
            s_ip_modal_open = true;
            return;
        }
        if (!is_zorin && hit(x, y, 342, 52, 112, 34)) {
            remote_term_status_t rt = {0};
            remote_term_get_status(&rt);
            uint32_t next_b = (rt.flasher_baud == 115200) ? 921600 : (rt.flasher_baud == 921600 ? 9600 : 115200);
            remote_term_set_flasher_baud(next_b);
            return;
        }
        if (hit(x, y, 462, 52, 136, 34)) {
            cfg.term_mode = is_zorin ? 0 : 1;
            deck_config_save(&cfg);
            remote_term_clear();
            remote_term_reconnect();
            show_boot_toast(cfg.term_mode == 1 ? "Mode: Zorin PTY Shell" : "Mode: Flasher Box :2323", 2000);
            return;
        }
        if (hit(x, y, 604, 52, 72, 34)) {
            s_vkbd_open = !s_vkbd_open;
            if (s_vkbd_open) s_term_hide_dock = true;
            s_force_full_redraw = true;
            return;
        }
        if (hit(x, y, 682, 52, 96, 34)) {
            s_vkbd_open = false;
            s_term_hide_dock = !s_term_hide_dock;
            s_force_full_redraw = true;
            return;
        }

        if (s_vkbd_open && handle_virtual_keyboard_touch(x, y)) {
            return;
        }

        const int btn_y = hide_dock ? 428 : 372;
        if (!s_vkbd_open && y >= btn_y && y < btn_y + 44) {
            for (int i = 0; i < 8; i++) {
                int bx = 14 + i * 97;
                if (hit(x, y, bx, btn_y, 91, 42)) {
                    if (i == 0) { uint8_t b = 0x03; remote_term_send_raw(&b, 1); }      // ^C
                    else if (i == 1) { uint8_t b = 0x04; remote_term_send_raw(&b, 1); } // ^D
                    else if (i == 2) { uint8_t b = 0x0C; remote_term_send_raw(&b, 1); } // ^L
                    else if (i == 3) { uint8_t b = 0x09; remote_term_send_raw(&b, 1); } // Tab
                    else if (i == 4) { uint8_t b = 0x1B; remote_term_send_raw(&b, 1); } // Esc
                    else if (i == 5) { uint8_t b = '\r'; remote_term_send_raw(&b, 1); } // Enter
                    else if (i == 6) { remote_term_set_paused(!remote_term_is_paused()); }
                    else if (i == 7) { remote_term_clear(); }
                    return;
                }
            }
        }
    }

    // Services & Schedule Tab Controls
    if (s_tab == UI_TAB_SERVICES) {
        // Left card: Services rows (tap to open Log / Restart / Stop modal)
        if (x >= 20 && x <= 388 && y >= 94 && y < 400) {
            int idx = (y - 94) / 30;
            if (idx >= 0 && idx < s_touch_snap.service_count && idx < 10) {
                s_selected_svc = idx;
                mission_state_enqueue_action(s_touch_snap.services[idx].name, "SERVICE", "",
                                             "svc_logs", s_touch_snap.services[idx].name);
                return;
            }
        }
        // Right card: Schedule rows (tap to toggle ON / OFF)
        if (x >= 414 && x <= 780 && y >= 96 && y < 392) {
            int idx = (y - 96) / 48;
            if (idx >= 0 && idx < s_touch_snap.schedule_count && idx < 6) {
                char p[8];
                snprintf(p, sizeof(p), "%d", idx);
                mission_state_enqueue_action("", "SCHEDULE", "", "sched_toggle", p);
                return;
            }
        }
    }

    // Agents Tab STOP buttons
    if (s_tab == UI_TAB_AGENTS) {
        int show = s_touch_snap.agent_count < 4 ? s_touch_snap.agent_count : 4;
        for (int i = 0; i < show; i++) {
            int cy = 96 + i * 50;
            if (hit(x, y, 676, cy + 8, 88, 28)) {
                mission_state_enqueue_action(s_touch_snap.agents[i].id, s_touch_snap.agents[i].source,
                                             s_touch_snap.agents[i].approval_id, "stop", "");
                return;
            }
        }
    }

    // Settings Tab Quick Controls
    if (s_tab == UI_TAB_SETTINGS) {
        deck_config_t cfg;
        deck_config_get(&cfg);
        // Handle open Font Dropdown first
        if (s_font_menu_open) {
            if (hit(x, y, 28, 288, 300, 124)) {
                int idx = (y - 292) / 29;
                if (idx >= 0 && idx < 4) {
                    cfg.ui_font = (uint8_t)idx;
                    deck_config_save(&cfg);
                }
            }
            s_font_menu_open = false;
            return;
        }
        // Toggle Font Dropdown on left card (x=28, y=258, w=412, h=28)
        if (hit(x, y, 24, 252, 420, 38)) {
            s_font_menu_open = true;
            return;
        }
        if (hit(x, y, 486, 100, 64, 48)) {
            cfg.brightness_pct = cfg.brightness_pct > 20 ? (uint8_t)(cfg.brightness_pct - 10) : 10;
            deck_config_save(&cfg);
            return;
        }
        if (hit(x, y, 704, 100, 64, 48)) {
            cfg.brightness_pct = cfg.brightness_pct < 90 ? (uint8_t)(cfg.brightness_pct + 10) : 100;
            deck_config_save(&cfg);
            return;
        }
        if (hit(x, y, 486, 160, 282, 50)) {
            cfg.cloud_mode = !cfg.cloud_mode;
            deck_config_save(&cfg);
            return;
        }
        if (hit(x, y, 486, 220, 136, 50)) {
            cfg.ble_enabled = !cfg.ble_enabled;
            deck_config_save(&cfg);
            if (!cfg.ble_enabled) {
                ble_set_auto_mode(BLE_MODE_OFF);
                show_boot_toast("BLE Keyboard: OFF (No Scanning)", 2000);
            } else {
                ble_set_auto_mode(BLE_MODE_HID_HOST);
                show_boot_toast("BLE Keyboard: ON", 2000);
            }
            return;
        }
        if (hit(x, y, 632, 220, 136, 50)) {
            if (web_server_is_running()) {
                s_web_forced = false;
                web_server_stop();
            } else {
                s_web_forced = true;
                web_server_start();
            }
            return;
        }
        if (hit(x, y, 486, 280, 136, 50)) {
            if (!cfg.ble_enabled) {
                cfg.ble_enabled = true;
                deck_config_save(&cfg);
            }
            ble_hid_status_t hs = {0};
            ble_hid_get_status(&hs);
            if (hs.hid_connected || hs.hid_has_bonded) {
                ble_hid_forget_and_pair();
                show_boot_toast("BLE: Re-pairing Keyboard/Mouse (20s)...", 4000);
            } else {
                ble_hid_start_pair_scan();
                show_boot_toast("BLE: Scanning Keyboard/Mouse (20s)...", 4000);
            }
            return;
        }
        if (hit(x, y, 632, 280, 136, 50)) {
            if (cfg.sleep_min == 5) cfg.sleep_min = 10;
            else if (cfg.sleep_min == 10) cfg.sleep_min = 30;
            else if (cfg.sleep_min == 30) cfg.sleep_min = 0;
            else cfg.sleep_min = 5;
            deck_config_save(&cfg);
            return;
        }
        if (hit(x, y, 486, 340, 136, 50)) {
            deck_clear_caches(true);
            size_t int_kb = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024;
            char msg[56];
            snprintf(msg, sizeof(msg), "Cache Cleared! Free DRAM: %u KB", (unsigned)int_kb);
            show_boot_toast(msg, 3000);
            return;
        }
        if (hit(x, y, 632, 340, 136, 50)) {
            s_dimmed = true;
            mimo_usb_set_blank(true);
            return;
        }
    }
}
