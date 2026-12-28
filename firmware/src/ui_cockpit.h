#pragma once

#include <stdbool.h>
#include "ble_battery.h"

typedef enum {
    UI_TAB_OVERVIEW = 0,
    UI_TAB_AGENTS,
    UI_TAB_SERVICES,
    UI_TAB_UART,
    UI_TAB_SETTINGS
} ui_tab_t;

void ui_cockpit_init(void);
void ui_cockpit_render(void);
void ui_cockpit_handle_touch(int x, int y);
void ui_cockpit_handle_hid(const ble_hid_event_t *ev);
void ui_cockpit_set_hub_uart_fullscreen(bool enable);
bool ui_cockpit_is_uart_fullscreen(void);
void ui_cockpit_handle_boot_btn(int event_type); // 1=click(tab), 2=2s(mode), 3=6s(web_on)
bool ui_cockpit_consume_full_redraw(void);
bool ui_cockpit_is_dimmed(void);
bool ui_cockpit_web_forced(void);
