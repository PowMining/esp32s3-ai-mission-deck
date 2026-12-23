#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    bool display_connected;
    bool touch_connected;
    bool display_blanked;
    uint16_t display_pid;
    uint16_t touch_pid;
    uint32_t frames_sent;
    uint32_t touch_events;
} mimo_usb_status_t;

esp_err_t mimo_usb_host_start(void);
void mimo_usb_set_ui_task(void *task_handle);
bool mimo_usb_pop_touch(int *x, int *y);
void mimo_usb_get_status(mimo_usb_status_t *out);
void mimo_usb_set_blank(bool blank);
void mimo_usb_flush_framebuffer(bool force_full);
