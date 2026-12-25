#pragma once

#include <stdbool.h>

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
bool ui_cockpit_is_dimmed(void);
bool ui_cockpit_web_forced(void);
