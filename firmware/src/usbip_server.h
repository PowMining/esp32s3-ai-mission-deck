#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "usb/usb_host.h"

#define USBIP_TCP_PORT 3240

typedef struct {
    bool device_exported;
    bool client_attached;
    bool remote_tunnel_online;
    uint16_t vid;
    uint16_t pid;
    uint8_t dev_addr;
    uint32_t urbs_handled;
} usbip_status_t;

esp_err_t usbip_server_start(void);
esp_err_t usbip_attach_device(usb_host_client_handle_t client, usb_device_handle_t dev,
                              uint8_t dev_addr, const usb_device_desc_t *dd,
                              const usb_config_desc_t *cfg);
void usbip_detach_device(usb_device_handle_t dev);
bool usbip_owns_device(usb_device_handle_t dev);
void usbip_get_status(usbip_status_t *out);
