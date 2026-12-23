#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    bool active;
    bool online;
    int last_http_code;
    uint32_t sync_ok_count;
    uint32_t sync_err_count;
} cloud_sync_status_t;

esp_err_t cloud_sync_start(void);
void cloud_sync_get_status(cloud_sync_status_t *out);
void cloud_sync_notify_action(const char *agent_id,
                              const char *source,
                              const char *approval_id,
                              const char *action,
                              const char *payload);
