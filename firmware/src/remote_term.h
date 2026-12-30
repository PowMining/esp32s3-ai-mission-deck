#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define REMOTE_TERM_MAX_LINES  256
#define REMOTE_TERM_LINE_LEN   112
#define REMOTE_TERM_TCP_PORT   2323

typedef struct {
    bool active;           // true when Mimo display mode enables remote terminal
    uint8_t mode;          // 0=Flasher TCP:2323, 1=Zorin PTY WebSocket
    bool connected;        // true when TCP or WS link is up
    uint32_t rx_bytes;
    uint32_t tx_bytes;
    uint32_t flasher_baud; // last requested Flasher Box baudrate
    char target[64];       // e.g. "192.168.8.155:2323" or "192.168.1.100:8787"
    char state_msg[48];    // e.g. "Connected", "Set Flasher IP", "Connecting..."
} remote_term_status_t;

esp_err_t remote_term_start(void);
void remote_term_set_active(bool active);
void remote_term_reconnect(void);
void remote_term_clear(void);
void remote_term_set_paused(bool paused);
bool remote_term_is_paused(void);
void remote_term_send_raw(const uint8_t *data, size_t len);
void remote_term_send_line(const char *line);
void remote_term_set_flasher_baud(uint32_t baud);
uint32_t remote_term_get_version(void);
int remote_term_copy_recent_lines(char dst[][REMOTE_TERM_LINE_LEN], int max_lines);
void remote_term_get_status(remote_term_status_t *out);
