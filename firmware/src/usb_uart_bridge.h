#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "usb/usb_host.h"

#define UART_MON_RING_SIZE   32768
#define UART_TCP_PORT        2323

typedef enum {
    UART_CHIP_NONE = 0,
    UART_CHIP_CDC_ACM,
    UART_CHIP_CP210X,
    UART_CHIP_CH34X,
    UART_CHIP_FTDI,
    UART_CHIP_PL2303,
} uart_chip_type_t;

typedef struct {
    bool connected;
    uart_chip_type_t chip;
    uint16_t vid;
    uint16_t pid;
    uint32_t baudrate;
    uint32_t rx_bytes;
    uint32_t tx_bytes;
    bool tcp_client_connected;
    char chip_name[24];
} usb_uart_status_t;

esp_err_t usb_uart_bridge_start(void);
bool usb_uart_is_supported_device(const usb_device_desc_t *dd, const usb_config_desc_t *cfg,
                                  uart_chip_type_t *out_chip, uint8_t *out_intf,
                                  uint8_t *out_ep_in, uint8_t *out_ep_out, uint16_t *out_mps);
esp_err_t usb_uart_attach(usb_host_client_handle_t client, usb_device_handle_t dev,
                          uint16_t vid, uint16_t pid, uart_chip_type_t chip,
                          uint8_t intf, uint8_t ep_in, uint8_t ep_out, uint16_t mps);
void usb_uart_detach(usb_device_handle_t dev);
bool usb_uart_owns_device(usb_device_handle_t dev);

esp_err_t usb_uart_set_baudrate(uint32_t baud);
esp_err_t usb_uart_set_dtr_rts(bool dtr, bool rts);
esp_err_t usb_uart_write_sync(const uint8_t *data, size_t len, uint32_t timeout_ms);
void usb_uart_send_raw(const uint8_t *data, size_t len);
void usb_uart_send_line(const char *line);

void usb_uart_clear_log(void);
void usb_uart_set_paused(bool paused);
bool usb_uart_is_paused(void);
uint32_t usb_uart_get_log_version(void);
size_t usb_uart_get_monitor_log(char *out, size_t max_len, uint32_t *seq_out);
void usb_uart_get_status(usb_uart_status_t *out);
